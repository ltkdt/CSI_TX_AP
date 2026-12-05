/*
 * csi_tx_ap - one ESP32-C5 acting as Wi-Fi access point AND CSI traffic
 * generator for an ESPectre RX node running in "external" traffic mode.
 *
 * This file composes; it holds no policy of its own.
 *
 * Boot sequence:
 *   0. Optional I2C bus scan (CSI_TX_DISPLAY_PROBE_ONLY): a bring-up aid that
 *      runs before anything else and changes nothing else.
 *   1. NVS (Wi-Fi calibration data lives there; a stale partition is erased).
 *   2. tx_ap_start(): SoftAP on 2.4 GHz, 11b/g/n, 20 MHz, fixed channel,
 *      with the target table filled from DHCP leases (filtered by MAC).
 *   3. tx_gen_start(): paced unicast traffic to every current target.
 */
#include "esp_log.h"
#include "nvs_flash.h"

#include "display.h"
#include "i2c_scan.h"
#include "tx_gen.h"
#include "wifi_ap.h"

static const char *TAG = "main";

static esp_err_t nvs_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    return err;
}

#if CONFIG_CSI_TX_DISPLAY_PROBE_ONLY
/*
 * Bring-up aid: scan the I2C bus once and keep running normally. The result is
 * a log, never a decision: a scan that finds nothing must not stop the AP, since
 * the point of the scan is to report wiring, not to gate the firmware.
 */
static void probe_i2c_once(void)
{
    i2c_scan_result_t result = {0};
    esp_err_t err = i2c_scan_bus(CONFIG_CSI_TX_DISPLAY_SDA,
                                 CONFIG_CSI_TX_DISPLAY_SCL,
                                 CONFIG_CSI_TX_DISPLAY_I2C_HZ, &result, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C scan could not run: %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "I2C scan done: %u device(s), SH1106 at 0x3C %s",
             (unsigned)result.hit_count,
             i2c_scan_found(&result, 0x3C) ? "FOUND" : "not found");
}
#endif

void app_main(void)
{
#if CONFIG_CSI_TX_DISPLAY_PROBE_ONLY
    probe_i2c_once();
#endif

#if CONFIG_CSI_TX_DISPLAY_ENABLE
    /* A screen is a peripheral, not a dependency: an absent panel logs once and
     * the firmware continues (PLAN.md R18). Brought up before the AP so the
     * frame is visible while the radio settles. */
    if (display_init() == ESP_OK) {
#if CONFIG_CSI_TX_DISPLAY_SELFTEST
        /* A panel that has not been used before: the band pattern proves the
         * whole visible window instead of one line of text. */
        display_show_selftest();
#else
        display_show_hello();
#endif
    }
#endif

    ESP_ERROR_CHECK(nvs_init());
    ESP_ERROR_CHECK(tx_ap_start());
    ESP_ERROR_CHECK(tx_gen_start());

#if CONFIG_CSI_TX_DISPLAY_ENABLE
    /* After the AP, so the layout can show the address it was given. A screen
     * that failed to init is already logged; display_start() then does nothing. */
    (void)display_start();
#endif

    ESP_LOGI(TAG, "TX AP up; generator running (see 'gen:' lines)");
    /* app_main may return: all work happens in the generator task, the event
     * loop task and the esp_timer task. */
}
