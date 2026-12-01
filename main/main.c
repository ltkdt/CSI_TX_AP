/*
 * csi_tx_ap - one ESP32-C5 acting as Wi-Fi access point AND CSI traffic
 * generator for an ESPectre RX node running in "external" traffic mode.
 *
 * This file composes; it holds no policy of its own.
 *
 * Boot sequence:
 *   1. NVS (Wi-Fi calibration data lives there; a stale partition is erased).
 *   2. tx_ap_start(): SoftAP on 2.4 GHz, 11b/g/n, 20 MHz, fixed channel,
 *      with the target table filled from DHCP leases (filtered by MAC).
 *   3. tx_gen_start(): paced unicast traffic to every current target.
 */
#include "esp_log.h"
#include "nvs_flash.h"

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

void app_main(void)
{
    ESP_ERROR_CHECK(nvs_init());
    ESP_ERROR_CHECK(tx_ap_start());
    ESP_ERROR_CHECK(tx_gen_start());

    ESP_LOGI(TAG, "TX AP up; generator running (see 'gen:' lines)");
    /* app_main may return: all work happens in the generator task, the event
     * loop task and the esp_timer task. */
}
