/*
 * tx_board - chip and radio policy for the CSI traffic generator.
 *
 * This module owns every target-specific decision in the component: the band,
 * the 802.11 protocol set, the channel width and (optionally) a fixed TX rate.
 * Nothing else in the firmware branches on the chip or on the band.
 *
 * Two branches, selected by CONFIG_CSI_TX_AP_BAND_2G / _5G (PLAN.md D19):
 *
 *   2.4 GHz  WIFI_BAND_MODE_2G_ONLY, 11b|11g|11n, HT20, ch 1..13
 *            Validated by ESPectre (docs/CSI.md:9-11) and by this board's
 *            boot log.
 *   5 GHz    WIFI_BAND_MODE_5G_ONLY, 11a|11n|11ac,  HT20, ch 36..165
 *            Supported by the C5 and by ESPectre's dual-band path, but
 *            *unvalidated* for CSI quality (docs/CSI.md:79). The RX must be
 *            built with ESPECTRE_WIFI_BAND_5G or it pins itself to 2.4 GHz and
 *            never associates.
 *
 * Both branches share one rule: 802.11ax stays off. On a C5 the default
 * protocol set includes AX, and an RX that associates as HE has its CSI
 * rejected, so a surviving AX bit is a boot failure, never a warning.
 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"
#include "esp_wifi.h"
#include "esp_wifi_types.h"

/* Compile-time guard: this firmware is meaningless on another radio. */
#if !CONFIG_IDF_TARGET_ESP32C5
#error "csi_tx_ap targets the ESP32-C5 only (PLAN.md D1)"
#endif

#define TX_BOARD_MACSTR "%02x:%02x:%02x:%02x:%02x:%02x"
#define TX_BOARD_MAC2STR(mac) \
    (mac)[0], (mac)[1], (mac)[2], (mac)[3], (mac)[4], (mac)[5]

/* Protocol bitmaps the sensing link is allowed to use, per band. */
#define TX_BOARD_PROTOCOLS_2G \
    (WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N)
#define TX_BOARD_PROTOCOLS_5G \
    (WIFI_PROTOCOL_11A | WIFI_PROTOCOL_11N | WIFI_PROTOCOL_11AC)

/* The band this build serves. Exactly one branch is compiled in. */
#if CONFIG_CSI_TX_AP_BAND_5G
#define TX_BOARD_BAND_IS_5G 1
#define TX_BOARD_BAND_NAME "5g"
#else
#define TX_BOARD_BAND_IS_5G 0
#define TX_BOARD_BAND_NAME "2g"
#endif

/*
 * Apply the sensing radio policy for the configured band, then read it back.
 * Must run after esp_wifi_start(): band mode, protocol and bandwidth all return
 * ESP_ERR_WIFI_NOT_STARTED on a stopped driver. Idempotent.
 *
 * Returns ESP_ERR_INVALID_STATE when 802.11ax survives the pin or the band mode
 * did not take, because either one silently invalidates every RX sample.
 */
esp_err_t tx_board_apply_radio_policy(void);

/*
 * Apply CONFIG_CSI_TX_RATE. "auto" is a no-op; a fixed rate that the driver
 * rejects logs an error and leaves automatic selection in place, so a PHY
 * mismatch degrades instead of bricking the AP. Call after esp_wifi_start().
 */
esp_err_t tx_board_apply_tx_rate(void);

/* Log band mode, protocol bitmap, bandwidth and rate actually in effect. */
void tx_board_log_effective(void);
