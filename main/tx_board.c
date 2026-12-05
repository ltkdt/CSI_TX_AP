/*
 * tx_board - chip and radio policy.
 *
 * Order matters: esp_wifi_set_protocols()/set_bandwidths() are only valid once
 * a band mode exists, so band -> protocols -> bandwidth. ESPectre applies the
 * same three calls in the same order on the station side
 * (espectre src/cpp/runtime/esp_idf/wifi_lifecycle.cpp:143-192).
 */
#include "tx_board.h"

#include <stdint.h>

#include "esp_log.h"
#include "esp_wifi.h"

static const char *TAG = "tx_board";

/* Protocol bit that must never survive: 802.11ax would let the RX join as HE. */
#define TX_BOARD_PROTOCOL_FORBIDDEN (WIFI_PROTOCOL_11AX)

static bool s_radio_applied;

esp_err_t tx_board_apply_radio_policy(void)
{
    if (s_radio_applied) {
        return ESP_OK;
    }

    /* Dual-band part: the band mode decides which of the two branches is even
     * addressable, so it is pinned before the per-band setters are used. */
#if TX_BOARD_BAND_IS_5G
    const wifi_band_mode_t band_mode = WIFI_BAND_MODE_5G_ONLY;
    const char *band_name = "5G_ONLY";
#else
    const wifi_band_mode_t band_mode = WIFI_BAND_MODE_2G_ONLY;
    const char *band_name = "2G_ONLY";
#endif

    esp_err_t err = esp_wifi_set_band_mode(band_mode);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set_band_mode(%s) failed: %s", band_name,
                 esp_err_to_name(err));
        return err;
    }

    /* Only the configured band gets a protocol mask; the other one stays empty
     * so the AP cannot be joined on a band this build did not validate. */
#if TX_BOARD_BAND_IS_5G
    wifi_protocols_t protocols = {.ghz_2g = 0, .ghz_5g = TX_BOARD_PROTOCOLS_5G};
    const char *proto_name = "11a/n/ac";
#else
    wifi_protocols_t protocols = {.ghz_2g = TX_BOARD_PROTOCOLS_2G, .ghz_5g = 0};
    const char *proto_name = "11b/g/n";
#endif
    err = esp_wifi_set_protocols(WIFI_IF_AP, &protocols);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set_protocols(%s) failed: %s", proto_name,
                 esp_err_to_name(err));
        return err;
    }

    /* 20 MHz on both entries: only the active band is honoured, and keeping the
     * struct symmetric costs nothing while making the intent obvious. */
    wifi_bandwidths_t bandwidths = {.ghz_2g = WIFI_BW20, .ghz_5g = WIFI_BW20};
    err = esp_wifi_set_bandwidths(WIFI_IF_AP, &bandwidths);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set_bandwidths(20MHz) failed: %s", esp_err_to_name(err));
        return err;
    }

    /* Read back before declaring success: a driver that ignored the protocol
     * request is the one failure mode that silently ruins every sample. */
    wifi_band_mode_t actual_mode = WIFI_BAND_MODE_AUTO;
    err = esp_wifi_get_band_mode(&actual_mode);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "get_band_mode failed: %s", esp_err_to_name(err));
        return err;
    }
    if (actual_mode != band_mode) {
        ESP_LOGE(TAG, "band mode did not take: wanted %s, driver reports %d",
                 band_name, (int)actual_mode);
        return ESP_ERR_INVALID_STATE;
    }

    wifi_protocols_t current = {0};
    err = esp_wifi_get_protocols(WIFI_IF_AP, &current);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "get_protocols failed: %s", esp_err_to_name(err));
        return err;
    }

    const uint16_t active = TX_BOARD_BAND_IS_5G ? current.ghz_5g : current.ghz_2g;
    if ((active & TX_BOARD_PROTOCOL_FORBIDDEN) != 0U) {
        ESP_LOGE(TAG, "802.11ax is still enabled on %s (bitmap=0x%04x); the RX "
                      "would associate as HE and ESPectre would reject its CSI. "
                      "Fix the protocol pin before capturing.",
                 TX_BOARD_BAND_NAME, (unsigned)active);
        return ESP_ERR_INVALID_STATE;
    }
    if (active != (TX_BOARD_BAND_IS_5G ? TX_BOARD_PROTOCOLS_5G
                                      : TX_BOARD_PROTOCOLS_2G)) {
        ESP_LOGE(TAG, "%s protocol bitmap is 0x%04x, expected 0x%04x",
                 TX_BOARD_BAND_NAME, (unsigned)active,
                 (unsigned)(TX_BOARD_BAND_IS_5G ? TX_BOARD_PROTOCOLS_5G
                                                : TX_BOARD_PROTOCOLS_2G));
        return ESP_ERR_INVALID_STATE;
    }

    s_radio_applied = true;
    return ESP_OK;
}

esp_err_t tx_board_apply_tx_rate(void)
{
#if !defined(CONFIG_CSI_TX_RATE_6M) && !defined(CONFIG_CSI_TX_RATE_MCS0)
    ESP_LOGI(TAG, "TX rate: automatic");
    return ESP_OK;
#else
    /* Declared outside the #if branches so the code after them compiles the
     * same way whichever rate was selected. */
#if defined(CONFIG_CSI_TX_RATE_6M)
    const char *rate = "6";
    wifi_tx_rate_config_t cfg = {
        .phymode = WIFI_PHY_MODE_11G,      /* legacy OFDM 6 Mbps */
        .rate = WIFI_PHY_RATE_6M,
    };
#else
    const char *rate = "6.5";
    wifi_tx_rate_config_t cfg = {
        .phymode = WIFI_PHY_MODE_HT20,     /* HT20 MCS0, long GI */
        .rate = WIFI_PHY_RATE_MCS0_LGI,
    };
#endif

    /* ESP-IDF 6.1 replaced esp_wifi_internal_set_fix_rate() (which only accepts
     * the legacy 11B/11G rate enum) with this phymode+rate pair. There is no
     * "auto" argument: automatic selection simply means never calling it. */
    const esp_err_t err = esp_wifi_config_80211_tx(WIFI_IF_AP, &cfg);
    if (err != ESP_OK) {
        /* Keep the AP up: a PHY the RX does not share is a quality problem,
         * an AP that refuses to start is a blocker. */
        ESP_LOGW(TAG, "fixed TX rate %s Mbps rejected: %s; keeping automatic rate",
                 rate, esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "TX rate: fixed %s Mbps", rate);
    return ESP_OK;
#endif  /* neither fixed rate selected */
}

void tx_board_read_effective(tx_board_radio_t *out)
{
    if (out == NULL) {
        return;
    }

    wifi_band_mode_t band_mode = WIFI_BAND_MODE_AUTO;
    wifi_protocols_t protocols = {0};
    wifi_bandwidths_t bandwidths = {0};
    uint8_t primary = 0;
    wifi_second_chan_t second = WIFI_SECOND_CHAN_NONE;

    (void)esp_wifi_get_band_mode(&band_mode);
    (void)esp_wifi_get_protocols(WIFI_IF_AP, &protocols);
    (void)esp_wifi_get_bandwidths(WIFI_IF_AP, &bandwidths);
    (void)esp_wifi_get_channel(&primary, &second);

    const wifi_bandwidth_t bw = TX_BOARD_BAND_IS_5G ? bandwidths.ghz_5g
                                                    : bandwidths.ghz_2g;

    out->band      = band_mode == WIFI_BAND_MODE_2G_ONLY ? "2g" :
                     band_mode == WIFI_BAND_MODE_5G_ONLY ? "5g" : "auto";
    out->proto     = TX_BOARD_BAND_IS_5G ? protocols.ghz_5g : protocols.ghz_2g;
    out->bandwidth = bw == WIFI_BW20 ? 20 : 0;
    out->channel   = primary;
}

void tx_board_log_effective(void)
{
    tx_board_radio_t radio;
    tx_board_read_effective(&radio);

    /* One line, the acceptance gate: band, protocol bitmap and width of the
     * band that is actually in use. 0x40 anywhere means AX survived. */
    ESP_LOGI(TAG, "band=%s proto=0x%02x bw=%dMHz ch=%d",
             radio.band, (unsigned)radio.proto, radio.bandwidth, radio.channel);

    wifi_band_mode_t band_mode = WIFI_BAND_MODE_AUTO;
    (void)esp_wifi_get_band_mode(&band_mode);
    if (band_mode != (TX_BOARD_BAND_IS_5G ? WIFI_BAND_MODE_5G_ONLY
                                          : WIFI_BAND_MODE_2G_ONLY)) {
        ESP_LOGW(TAG, "band mode %s does not match the built band %s",
                 radio.band, TX_BOARD_BAND_NAME);
    }
}
