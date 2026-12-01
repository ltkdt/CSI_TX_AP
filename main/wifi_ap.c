/*
 * wifi_ap - SoftAP bring-up and target tracking.
 *
 * Target discovery uses IP_EVENT_ASSIGNED_IP_TO_CLIENT, which fires only for DHCP
 * clients; a station with a static IP never becomes a target (documented in
 * docs_EN/wifi_ap.md). The event can fire more than once per lease, so the
 * handler is an upsert.
 */
#include "wifi_ap.h"

#include <stdio.h>
#include <string.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "tx_board.h"

static const char *TAG = "tx_ap";

static SemaphoreHandle_t s_lock;
static tx_ap_target_t    s_targets[TX_AP_MAX_TARGETS];
static bool              s_used[TX_AP_MAX_TARGETS];

/* ---- optional MAC allowlist (CONFIG_CSI_TX_TARGET_MACS) ------------------ */

static uint8_t s_allow[TX_AP_MAX_TARGETS][6];
static size_t  s_allow_n;

static void parse_allowlist(void)
{
    char buf[sizeof(CONFIG_CSI_TX_TARGET_MACS) + 1];
    strlcpy(buf, CONFIG_CSI_TX_TARGET_MACS, sizeof(buf));

    char *save = NULL;
    for (char *tok = strtok_r(buf, ", ", &save);
         tok != NULL && s_allow_n < TX_AP_MAX_TARGETS;
         tok = strtok_r(NULL, ", ", &save)) {
        unsigned v[6];
        if (sscanf(tok, "%x:%x:%x:%x:%x:%x",
                   &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) == 6) {
            for (int i = 0; i < 6; i++) {
                s_allow[s_allow_n][i] = (uint8_t)v[i];
            }
            s_allow_n++;
        } else {
            ESP_LOGW(TAG, "ignoring malformed MAC in allowlist: '%s'", tok);
        }
    }
    if (s_allow_n == 0) {
        ESP_LOGW(TAG, "no target MAC allowlist: EVERY station gets CSI traffic "
                      "(including the collection machine). "
                      "Set CONFIG_CSI_TX_TARGET_MACS.");
    }
}

static bool mac_allowed(const uint8_t mac[6])
{
    if (s_allow_n == 0) {
        return true;
    }
    for (size_t i = 0; i < s_allow_n; i++) {
        if (memcmp(s_allow[i], mac, 6) == 0) {
            return true;
        }
    }
    return false;
}

/* ---- target table -------------------------------------------------------- */

static void target_upsert(const uint8_t mac[6], esp_ip4_addr_t ip)
{
    int slot = -1;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < TX_AP_MAX_TARGETS; i++) {
        if (s_used[i] && memcmp(s_targets[i].mac, mac, 6) == 0) {
            slot = i;                      /* same MAC: refresh IP */
            break;
        }
        if (!s_used[i] && slot < 0) {
            slot = i;                      /* first free slot */
        }
    }
    if (slot >= 0) {
        memcpy(s_targets[slot].mac, mac, 6);
        s_targets[slot].ip = ip;
        s_used[slot] = true;
    }
    xSemaphoreGive(s_lock);

    if (slot >= 0) {
        ESP_LOGI(TAG, "target " TX_BOARD_MACSTR " -> " IPSTR,
                 TX_BOARD_MAC2STR(mac), IP2STR(&ip));
    } else {
        ESP_LOGW(TAG, "target table full, " TX_BOARD_MACSTR " ignored",
                 TX_BOARD_MAC2STR(mac));
    }
}

static void target_remove(const uint8_t mac[6])
{
    bool removed = false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < TX_AP_MAX_TARGETS; i++) {
        if (s_used[i] && memcmp(s_targets[i].mac, mac, 6) == 0) {
            s_used[i] = false;
            removed = true;
        }
    }
    xSemaphoreGive(s_lock);
    if (removed) {
        ESP_LOGI(TAG, "target " TX_BOARD_MACSTR " removed", TX_BOARD_MAC2STR(mac));
    }
}

size_t tx_ap_get_targets(tx_ap_target_t *out, size_t max)
{
    size_t n = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < TX_AP_MAX_TARGETS && n < max; i++) {
        if (s_used[i]) {
            out[n++] = s_targets[i];
        }
    }
    xSemaphoreGive(s_lock);
    return n;
}

size_t tx_ap_target_count(void)
{
    size_t n = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < TX_AP_MAX_TARGETS; i++) {
        if (s_used[i]) {
            n++;
        }
    }
    xSemaphoreGive(s_lock);
    return n;
}

/* ---- events -------------------------------------------------------------- */

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        switch (id) {
        case WIFI_EVENT_AP_START:
            ESP_LOGI(TAG, "AP started");
            break;
        case WIFI_EVENT_AP_STACONNECTED: {
            const wifi_event_ap_staconnected_t *e = data;
            ESP_LOGI(TAG, "station " TX_BOARD_MACSTR " joined (aid=%d)",
                     TX_BOARD_MAC2STR(e->mac), e->aid);
            break;
        }
        case WIFI_EVENT_AP_STADISCONNECTED: {
            const wifi_event_ap_stadisconnected_t *e = data;
            ESP_LOGI(TAG, "station " TX_BOARD_MACSTR " left (aid=%d)",
                     TX_BOARD_MAC2STR(e->mac), e->aid);
            target_remove(e->mac);
            break;
        }
        default:
            break;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_ASSIGNED_IP_TO_CLIENT) {
        const ip_event_assigned_ip_to_client_t *e = data;
        /* Log every lease unconditionally: without this, "no target" and "no
         * DHCP event" look identical in the serial log. */
        ESP_LOGI(TAG, "lease " TX_BOARD_MACSTR " -> " IPSTR " (allowed=%d)",
                 TX_BOARD_MAC2STR(e->mac), IP2STR(&e->ip),
                 (int)mac_allowed(e->mac));
        if (mac_allowed(e->mac)) {
            target_upsert(e->mac, e->ip);
        }
    }
}

/* ---- AP bring-up --------------------------------------------------------- */

esp_err_t tx_ap_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock, ESP_ERR_NO_MEM, TAG, "mutex");
    parse_allowlist();

    const size_t pw_len = strlen(CONFIG_CSI_TX_AP_PASSWORD);
    ESP_RETURN_ON_FALSE(pw_len == 0 || (pw_len >= 8 && pw_len <= 63),
                        ESP_ERR_INVALID_ARG, TAG,
                        "AP password must be empty or 8..63 characters");

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif init");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");

    /* Default AP netif: 192.168.4.1/24 with the DHCP server running. */
    esp_netif_t *ap_netif = esp_netif_create_default_wifi_ap();
    ESP_RETURN_ON_FALSE(ap_netif, ESP_FAIL, TAG, "create AP netif");

    /* Exactly once: a second esp_wifi_init() returns ESP_ERR_INVALID_STATE. */
    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init_cfg), TAG, "wifi init");

    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                   on_event, NULL), TAG, "reg wifi evt");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_ASSIGNED_IP_TO_CLIENT,
                                                   on_event, NULL), TAG, "reg ip evt");

    /* RAM-only storage: the AP config is the image, never a saved override. */
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "storage");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), TAG, "mode");

    wifi_config_t ap = {0};
    strlcpy((char *)ap.ap.ssid, CONFIG_CSI_TX_AP_SSID, sizeof(ap.ap.ssid));
    ap.ap.ssid_len        = strlen(CONFIG_CSI_TX_AP_SSID);
    strlcpy((char *)ap.ap.password, CONFIG_CSI_TX_AP_PASSWORD, sizeof(ap.ap.password));
    ap.ap.channel         = CONFIG_CSI_TX_AP_CHANNEL;
    ap.ap.max_connection  = CONFIG_CSI_TX_AP_MAX_STA;
    ap.ap.beacon_interval = 100;                       /* ms, the default */
    ap.ap.authmode        = (pw_len == 0) ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    ap.ap.pmf_cfg.required = false;                    /* plain WPA2 for the RX */
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &ap), TAG, "ap config");

    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "wifi start");

    /* Band mode, protocol and bandwidth only accept calls once the driver is
     * started; before that they return ESP_ERR_WIFI_NOT_STARTED. */
    ESP_RETURN_ON_ERROR(tx_board_apply_radio_policy(), TAG, "radio policy");

#if CONFIG_CSI_TX_POWER_DBM > 0
    /* Units are 0.25 dBm. A fixed cap keeps the RSSI at the RX comparable
     * between recordings. */
    ESP_RETURN_ON_ERROR(esp_wifi_set_max_tx_power(CONFIG_CSI_TX_POWER_DBM * 4),
                        TAG, "tx power");
#endif

    (void)tx_board_apply_tx_rate();
    tx_board_log_effective();

    ESP_LOGI(TAG, "SoftAP '%s' ch%d auth=%s max_sta=%d",
             CONFIG_CSI_TX_AP_SSID, CONFIG_CSI_TX_AP_CHANNEL,
             pw_len ? "WPA2-PSK" : "open", CONFIG_CSI_TX_AP_MAX_STA);
    return ESP_OK;
}
