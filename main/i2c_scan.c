/*
 * i2c_scan - probe an I2C bus for devices.
 */
#include "i2c_scan.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"

#define TAG "i2c_scan"

/* A dead bus times out; a live one answers or nacks in well under this. */
#define I2C_SCAN_PROBE_TIMEOUT_MS 20

static void log_result(int sda, int scl, uint32_t hz,
                       const i2c_scan_result_t *r)
{
    ESP_LOGI(TAG, "scan %d..%d on SDA=%d SCL=%d at %u Hz: %u responded",
             I2C_SCAN_ADDR_FIRST, I2C_SCAN_ADDR_LAST, sda, scl, (unsigned)hz,
             (unsigned)r->hit_count);

    for (size_t i = 0; i < r->hit_count; i++) {
        const uint8_t a = r->hits[i].addr;
        /* Belt and braces: 0x3C is the 7-bit form of the SH1106 module's 0x78. */
        if (a == 0x3C) {
            ESP_LOGI(TAG, "  0x%02X  (7-bit) / 0x%02X (8-bit)  <- SH1106 candidate",
                     a, (unsigned)(a << 1));
        } else {
            ESP_LOGI(TAG, "  0x%02X  (7-bit) / 0x%02X (8-bit)", a, (unsigned)(a << 1));
        }
    }

    if (r->hit_count == 0) {
        /* The two failure modes look identical unless this is spelled out. */
        if (r->timed_out == r->probed) {
            ESP_LOGW(TAG, "nothing answered and EVERY probe timed out: the bus "
                          "itself is dead (SDA/SCL not connected, swapped, or "
                          "no pull-ups). Check wiring before the panel.");
        } else {
            ESP_LOGW(TAG, "bus is alive (probes were nacked, not timed out) but "
                          "no device answered: check the panel's power and that "
                          "SDA/SCL are on the pins above, not swapped.");
        }
    }
}

esp_err_t i2c_scan_existing(i2c_master_bus_handle_t bus, i2c_scan_result_t *out)
{
    if (bus == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(out, 0, sizeof(*out));

    for (uint8_t addr = I2C_SCAN_ADDR_FIRST; addr <= I2C_SCAN_ADDR_LAST; addr++) {
        esp_err_t err = i2c_master_probe(bus, addr, I2C_SCAN_PROBE_TIMEOUT_MS);
        out->probed++;

        if (err == ESP_ERR_TIMEOUT) {
            out->timed_out++;
            continue;
        }
        if (err != ESP_OK) {
            continue; /* nack: empty address, which is the normal case */
        }

        if (out->hit_count < sizeof(out->hits) / sizeof(out->hits[0])) {
            out->hits[out->hit_count].addr = addr;
            out->hits[out->hit_count].result = err;
            out->hit_count++;
        }
    }
    return ESP_OK;
}

esp_err_t i2c_scan_bus(int sda, int scl, uint32_t hz,
                       i2c_scan_result_t *out,
                       i2c_master_bus_handle_t *out_bus)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    i2c_master_bus_config_t cfg = {
        .i2c_port          = I2C_NUM_0, /* the C5 has one HP I2C controller */
        .sda_io_num        = sda,
        .scl_io_num        = scl,
        .clk_source        = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };

    i2c_master_bus_handle_t bus = NULL;
    esp_err_t err = i2c_new_master_bus(&cfg, &bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_new_master_bus(SDA=%d, SCL=%d) failed: %s", sda, scl,
                 esp_err_to_name(err));
        return err;
    }

    err = i2c_scan_existing(bus, out);
    log_result(sda, scl, hz, out);

    if (out_bus != NULL) {
        *out_bus = bus; /* caller keeps the bus */
    } else {
        esp_err_t del = i2c_del_master_bus(bus);
        if (del != ESP_OK) {
            ESP_LOGW(TAG, "i2c_del_master_bus failed: %s", esp_err_to_name(del));
        }
    }
    return err;
}

bool i2c_scan_found(const i2c_scan_result_t *result, uint8_t addr)
{
    if (result == NULL) {
        return false;
    }
    for (size_t i = 0; i < result->hit_count; i++) {
        if (result->hits[i].addr == addr) {
            return true;
        }
    }
    return false;
}
