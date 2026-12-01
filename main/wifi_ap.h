/*
 * wifi_ap - SoftAP bring-up and the target table.
 *
 * One job: bring the AP up and answer "which stations get traffic, right now".
 * It never builds a packet and never decides when to send.
 *
 * The RX is tracked by MAC, not by "whoever connected": the same AP is also
 * joined by the collection machine, which must not be fed CSI traffic
 * (PLAN.md D9).
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_netif_ip_addr.h"

/* Upper bound on stations that receive traffic; also the allowlist size. */
#define TX_AP_MAX_TARGETS 4

/* One station that should receive CSI traffic. */
typedef struct {
    uint8_t        mac[6];
    esp_ip4_addr_t ip;      /* network byte order, as lwIP stores it */
} tx_ap_target_t;

/*
 * netif + default event loop + SoftAP, then the radio policy from tx_board.
 * Call once, after nvs_flash_init(). Fails when the radio would keep 802.11ax
 * enabled, because the RX would then associate as HE and lose every sample.
 */
esp_err_t tx_ap_start(void);

/*
 * Copy up to `max` currently valid targets into `out`; returns the count.
 * Thread-safe and cheap: the generator calls it on every tick.
 */
size_t tx_ap_get_targets(tx_ap_target_t *out, size_t max);

/* Number of stations currently receiving traffic. */
size_t tx_ap_target_count(void);
