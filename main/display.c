/*
 * display - read-only status screen (SH1106 128x64 over I2C).
 *
 * One job: render text into a page buffer and push it to the panel. It never
 * touches Wi-Fi policy, never decides to send, and never blocks the generator.
 *
 * Rules from PLAN.md §5 that this file exists to honour:
 *
 *   1. Nothing here runs in the generator task. At 400 kHz a full frame is
 *      ~25 ms of bus time; a caller that can block the Wi-Fi task must not
 *      render.
 *   2. An absent panel is not fatal: the bus is probed first and every esp_lcd
 *      call returns esp_err_t, so a board without a screen logs once and runs.
 *
 * PHASE 1 SCOPE: bring-up and a static hello frame. Partial-update rendering and
 * the live receiver block arrive in phase 2.
 */
#include "display.h"

#include <assert.h>
#include <string.h>

#if CONFIG_CSI_TX_DISPLAY_ENABLE

#include <stdio.h>

#include "esp_log.h"
#include "esp_netif.h"
#include "driver/i2c_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_sh1106.h"
#include "freertos/FreeRTOS.h"

#include "display_font5x7.h"
#include "wifi_ap.h"
#include "tx_board.h"

#define TAG "display"

#define DISPLAY_W 128
#define DISPLAY_H 64
#define DISPLAY_PAGES (DISPLAY_H / 8)

/* The module's 7-bit address; its 8-bit form is the familiar 0x78. */
#define DISPLAY_I2C_ADDR_7BIT 0x3C

#define DISPLAY_PROBE_TIMEOUT_MS 50

/*
 * The controller cannot be read back, so the driver only accepts whole 8-row
 * pages. A 128-chars-wide line is DISPLAY_W / DISPLAY_FONT_ADVANCE = 21 chars.
 */
#define DISPLAY_COLS (DISPLAY_W / DISPLAY_FONT_ADVANCE)
#define DISPLAY_ROWS (DISPLAY_H / 8)

/*
 * Framebuffer in the controller's own layout: one byte is a column of eight
 * rows, bit 0 the topmost. This is what esp_lcd_panel_draw_bitmap() expects, so
 * no conversion happens on the way out.
 */
static uint8_t s_fb[DISPLAY_W * DISPLAY_PAGES];

static i2c_master_bus_handle_t   s_bus;
static esp_lcd_panel_io_handle_t s_io;
static esp_lcd_panel_handle_t    s_panel;
static bool                      s_present;

/* --- framebuffer ------------------------------------------------------- */

static void fb_clear(void)
{
    memset(s_fb, 0, sizeof(s_fb));
}

static void fb_pixel(int x, int y)
{
    if (x < 0 || y < 0 || x >= DISPLAY_W || y >= DISPLAY_H) {
        return;
    }
    s_fb[(y / 8) * DISPLAY_W + x] |= (uint8_t)(1u << (y % 8));
}

/*
 * Draw `text` at character cell (col, row): col is in characters, row in
 * 8-pixel pages. A cell is DISPLAY_FONT_ADVANCE wide, so characters never
 * straddle a page boundary in y and the bit-7-clear font rule keeps a glyph
 * inside its own page.
 */
static void fb_text(unsigned row, unsigned col, const char *text)
{
    if (text == NULL || row >= DISPLAY_ROWS || col >= DISPLAY_COLS) {
        return;
    }

    const int y0 = (int)(row * 8);
    int x = (int)(col * DISPLAY_FONT_ADVANCE);

    for (const char *p = text; *p != '\0' && x + DISPLAY_FONT_W <= DISPLAY_W; p++) {
        const uint8_t *glyph = display_font_glyph(*p);
        for (int gx = 0; gx < DISPLAY_FONT_W; gx++) {
            const uint8_t col_bits = glyph[gx];
            for (int gy = 0; gy < DISPLAY_FONT_H; gy++) {
                if (col_bits & (uint8_t)(1u << gy)) {
                    fb_pixel(x + gx, y0 + gy);
                }
            }
        }
        x += DISPLAY_FONT_ADVANCE;
    }
}

/*
 * Draw `text` centred on `row`. Sub-character centring is not possible with a
 * 6 px cell, so the offset is rounded down to a whole cell; that keeps every
 * glyph on the same pixel grid as left-aligned text.
 */
static void fb_text_centre(unsigned row, const char *text)
{
    const size_t len = strlen(text);
    const unsigned cols = DISPLAY_COLS;
    if (len == 0 || len >= cols) {
        fb_text(row, 0, text);
        return;
    }
    fb_text(row, (unsigned)((cols - len) / 2), text);
}

/* Push the whole buffer, one 8-row page at a time. */
static esp_err_t fb_flush(void)
{
    for (unsigned page = 0; page < DISPLAY_PAGES; page++) {
        const uint8_t *src = &s_fb[page * DISPLAY_W];
        esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, 0, (int)(page * 8),
                                                  DISPLAY_W, (int)(page * 8 + 8),
                                                  src);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

/* --- bring-up ---------------------------------------------------------- */

static esp_err_t panel_bringup(void)
{
    esp_lcd_panel_io_i2c_config_t io_cfg = {
        .dev_addr            = DISPLAY_I2C_ADDR_7BIT,
        .scl_speed_hz        = CONFIG_CSI_TX_DISPLAY_I2C_HZ,
        .control_phase_bytes = 1,
        .dc_bit_offset       = 6, /* the SH1106 puts the Co/D# bit in bit 6 */
        .lcd_cmd_bits        = 8,
        .lcd_param_bits      = 8,
    };

    esp_err_t err = esp_lcd_new_panel_io_i2c(s_bus, &io_cfg, &s_io);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_lcd_new_panel_io_i2c failed: %s", esp_err_to_name(err));
        return err;
    }

    esp_lcd_panel_sh1106_config_t sh1106_cfg = {
        .height        = DISPLAY_H,
        .contrast      = 128,
        .column_offset = 2, /* a 128-pixel module uses controller columns 2..129 */
    };
    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = -1, /* the module has no reset pin on the header */
        .bits_per_pixel = 1,
        .vendor_config  = &sh1106_cfg,
    };

    err = esp_lcd_new_panel_sh1106(s_io, &panel_cfg, &s_panel);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_lcd_new_panel_sh1106 failed: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_lcd_panel_init(s_panel);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_lcd_panel_init failed: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_lcd_panel_disp_on_off(s_panel, true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "disp_on_off(true) failed: %s", esp_err_to_name(err));
    }
    return ESP_OK;
}

esp_err_t display_init(void)
{
    if (s_present) {
        return ESP_OK;
    }

    i2c_master_bus_config_t bus_cfg = {
        .i2c_port          = I2C_NUM_0, /* the C5 has one HP I2C controller */
        .sda_io_num        = CONFIG_CSI_TX_DISPLAY_SDA,
        .scl_io_num        = CONFIG_CSI_TX_DISPLAY_SCL,
        .clk_source        = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };

    esp_err_t err = i2c_new_master_bus(&bus_cfg, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_new_master_bus(SDA=%d, SCL=%d) failed: %s",
                 CONFIG_CSI_TX_DISPLAY_SDA, CONFIG_CSI_TX_DISPLAY_SCL,
                 esp_err_to_name(err));
        s_bus = NULL;
        return err;
    }

    err = i2c_master_probe(s_bus, DISPLAY_I2C_ADDR_7BIT, DISPLAY_PROBE_TIMEOUT_MS);
    if (err != ESP_OK) {
        ESP_LOGW(TAG,
                 "display absent (no ack at 0x%02x on SDA=%d SCL=%d); running without a screen",
                 DISPLAY_I2C_ADDR_7BIT, CONFIG_CSI_TX_DISPLAY_SDA,
                 CONFIG_CSI_TX_DISPLAY_SCL);
        i2c_del_master_bus(s_bus);
        s_bus = NULL;
        return err;
    }

    err = panel_bringup();
    if (err != ESP_OK) {
        if (s_panel != NULL) {
            esp_lcd_panel_del(s_panel);
            s_panel = NULL;
        }
        if (s_io != NULL) {
            esp_lcd_panel_io_del(s_io);
            s_io = NULL;
        }
        i2c_del_master_bus(s_bus);
        s_bus = NULL;
        return err;
    }

    s_present = true;
    ESP_LOGI(TAG, "sh1106 128x64 at 0x%02x, SDA=%d SCL=%d, %d Hz, %dx%d",
             DISPLAY_I2C_ADDR_7BIT, CONFIG_CSI_TX_DISPLAY_SDA,
             CONFIG_CSI_TX_DISPLAY_SCL, CONFIG_CSI_TX_DISPLAY_I2C_HZ,
             DISPLAY_W, DISPLAY_H);
    return ESP_OK;
}

void display_show_hello(void)
{
    if (!s_present) {
        return;
    }

    fb_clear();
    fb_text(0, 0, "csi-tx-ap");
    fb_text(2, 0, "display OK");
    fb_text(3, 0, "sh1106 0x78");
    fb_text(6, 0, "SDA=8 SCL=9");

    /* One line that exercises every glyph class in the set: digits, upper and
     * lower case, and the punctuation the layout uses. */
    fb_text(5, 0, "Az09 .-/: %_");

    esp_err_t err = fb_flush();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "hello frame failed: %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "hello frame rendered");
}


/*
 * Panel self-test (CONFIG_CSI_TX_DISPLAY_SELFTEST): one labelled band per
 * controller page, so the module reports its own vertical mapping. Each band
 * carries its page number and a bar whose length and indent are unique to that
 * page, which makes an off-spec glass window or a mis-sequenced page visible at
 * a glance without a logic analyser.
 */
void display_show_selftest(void)
{
    if (!s_present) {
        return;
    }

    static const char *const labels[DISPLAY_PAGES] = {
        "P0", "P1", "P2", "P3", "P4", "P5", "P6", "P7",
    };
    static_assert(sizeof(labels) / sizeof(labels[0]) == DISPLAY_PAGES,
                  "one label per controller page");

    fb_clear();
    for (unsigned page = 0; page < DISPLAY_PAGES; page++) {
        fb_text(page, 0, labels[page]);
        /* A run of set pixels whose length is unique per page, starting at a
         * column offset that is also unique per page: two independent cues. */
        const int run   = 4 + (int)page * 5;
        const int x0    = 24 + (int)page * 3;
        for (int i = 0; i < run; i++) {
            fb_pixel(x0 + i, (int)(page * 8) + 3);
        }
    }

    esp_err_t err = fb_flush();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "self-test failed: %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "self-test rendered: bands P0..P7, one per controller page");
}

/* --- phase 2: live status frame ---------------------------------------- */

/*
 * Shadow of the last frame pushed. The controller cannot be read back, so this
 * is the only way to know which pages actually changed and skip the rest: at
 * 2 Hz most refreshes touch nothing, and an unchanged page costs 128 bytes of
 * I2C anyway.
 */
static uint8_t s_shadow[DISPLAY_W * DISPLAY_PAGES];

/* Leases are keyed by address, so the same receiver keeps the same row. */
static int cmp_target_addr(const void *a, const void *b)
{
    const tx_ap_target_t *ta = a;
    const tx_ap_target_t *tb = b;
    const uint32_t ia = ntohl(ta->ip.addr);
    const uint32_t ib = ntohl(tb->ip.addr);
    return (ia > ib) - (ia < ib);
}

/*
 * Build the agreed layout (PLAN.md §4) and push the pages that changed.
 *
 * Every row except the receiver block is a boot constant, so a steady state
 * sends nothing at all until a station joins or leaves.
 */
static void render_status(void)
{
    /* Row 1-2: title, split because the joined string is 162 px wide. */
    fb_text_centre(0, "WiFi Sensing TX");
    fb_text_centre(1, "SPARC Lab");

    /* Row 3: radio truth, read back from the driver, plus the configured rate. */
    tx_board_radio_t radio;
    tx_board_read_effective(&radio);
    char line[DISPLAY_COLS + 1u];
    snprintf(line, sizeof(line), "%s %d VHT 0x%02x %d/s",
             radio.band, radio.channel, (unsigned)radio.proto,
             CONFIG_CSI_TX_PPS);
    fb_text(2, 0, line);

    /* Row 4: the TX's own address, which every RX and the laptop target. */
    esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    esp_netif_ip_info_t ip = {0};
    if (ap != NULL && esp_netif_get_ip_info(ap, &ip) == ESP_OK && ip.ip.addr != 0) {
        snprintf(line, sizeof(line), "AP " IPSTR, IP2STR(&ip.ip));
    } else {
        snprintf(line, sizeof(line), "AP -");
    }
    fb_text(3, 0, line);

    /* Rows 5-8: at most TX_AP_MAX_TARGETS (4) receivers, ascending by address.
     * A station that is not allowed is not in this list, so it is not shown. */
    tx_ap_target_t targets[TX_AP_MAX_TARGETS];
    const size_t n = tx_ap_get_targets(targets, TX_AP_MAX_TARGETS);
    qsort(targets, n, sizeof(targets[0]), cmp_target_addr);
    for (size_t i = 0; i < TX_AP_MAX_TARGETS; i++) {
        const unsigned row = 4u + (unsigned)i;
        if (i < n) {
            snprintf(line, sizeof(line), IPSTR " RX", IP2STR(&targets[i].ip));
            fb_text(row, 0, line);
        }
    }
}

/*
 * Copy the buffer into the shadow and push only the pages that differ. Returns
 * the number of pages actually sent.
 */
static int fb_flush_changed(void)
{
    int sent = 0;
    for (unsigned page = 0; page < DISPLAY_PAGES; page++) {
        const size_t off = (size_t)page * DISPLAY_W;
        if (memcmp(&s_fb[off], &s_shadow[off], DISPLAY_W) == 0) {
            continue;
        }
        esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, 0, (int)(page * 8),
                                                  DISPLAY_W, (int)(page * 8 + 8),
                                                  &s_fb[off]);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "page %u flush failed: %s", page, esp_err_to_name(err));
            return sent;
        }
        memcpy(&s_shadow[off], &s_fb[off], DISPLAY_W);
        sent++;
    }
    return sent;
}

/*
 * Slow, low-priority refresh. Nothing here is on the transmit path: the task
 * reads the target table (cheap, already thread-safe) and writes I2C. Priority
 * 4 is below the generator's 10 so a refresh can never delay a tick.
 */
static void display_task(void *arg)
{
    (void)arg;
    for (;;) {
        fb_clear();
        render_status();
        /* Mark every page dirty on the first pass, then only real changes. */
        (void)fb_flush_changed();
        vTaskDelay(pdMS_TO_TICKS(CONFIG_CSI_TX_DISPLAY_PERIOD_MS));
    }
}

esp_err_t display_start(void)
{
    if (!s_present) {
        return ESP_ERR_INVALID_STATE;
    }

    /* Force the first refresh to paint every page: the panel has nothing yet. */
    memset(s_shadow, 0xFF, sizeof(s_shadow));

    if (xTaskCreate(display_task, "display", 3072, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "display task create failed; screen stays on the boot frame");
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "status refresh every %d ms", CONFIG_CSI_TX_DISPLAY_PERIOD_MS);
    return ESP_OK;
}

#else /* !CONFIG_CSI_TX_DISPLAY_ENABLE: the whole module compiles to nothing */

esp_err_t display_init(void) { return ESP_OK; }
esp_err_t display_start(void) { return ESP_ERR_NOT_SUPPORTED; }
void      display_show_hello(void) {}
void      display_show_selftest(void) {}

#endif /* CONFIG_CSI_TX_DISPLAY_ENABLE */
