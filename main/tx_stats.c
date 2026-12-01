/*
 * tx_stats - counters, rates and logging.
 */
#include "tx_stats.h"

#include <stdint.h>

#include "esp_log.h"
#include "esp_timer.h"

#define STATS_PERIOD_US ((int64_t)CONFIG_CSI_TX_STATS_PERIOD_S * 1000000)

static const char *TAG = "gen";

typedef struct {
    uint32_t tx_ok;
    uint32_t tx_err;
    uint32_t replies;
    uint32_t coalesced;
} gen_stats_t;

static gen_stats_t s_stats;
static gen_stats_t s_last;
static int64_t     s_last_us;

void tx_stats_init(void)
{
    s_stats = (gen_stats_t){0};
    s_last = (gen_stats_t){0};
    s_last_us = esp_timer_get_time();
}

void tx_stats_bump(tx_stat_t which)
{
    switch (which) {
    case TX_STAT_TX_OK:
        s_stats.tx_ok++;
        break;
    case TX_STAT_TX_ERR:
        s_stats.tx_err++;
        break;
    case TX_STAT_REPLY:
        s_stats.replies++;
        break;
    case TX_STAT_COALESCED:
        s_stats.coalesced++;
        break;
    }
}

unsigned tx_stats_get(tx_stat_t which)
{
    switch (which) {
    case TX_STAT_TX_OK:
        return s_stats.tx_ok;
    case TX_STAT_TX_ERR:
        return s_stats.tx_err;
    case TX_STAT_REPLY:
        return s_stats.replies;
    case TX_STAT_COALESCED:
        return s_stats.coalesced;
    }
    return 0;
}

/* Events per second x 10, as an integer, so the log can print one decimal
 * without floating point. */
static uint32_t rate_x10(uint32_t delta, int64_t dt_us)
{
    if (dt_us <= 0) {
        return 0;
    }
    return (uint32_t)((int64_t)delta * 10000000 / dt_us);
}

void tx_stats_maybe_log(size_t targets)
{
    const int64_t now = esp_timer_get_time();
    const int64_t dt = now - s_last_us;
    if (dt < STATS_PERIOD_US) {
        return;
    }

    const uint32_t tx10 = rate_x10(s_stats.tx_ok - s_last.tx_ok, dt);
    const uint32_t rx10 = rate_x10(s_stats.replies - s_last.replies, dt);

    ESP_LOGI(TAG, "targets=%u tx=%u.%u/s (want %d x targets) err=%u "
                  "coalesced=%u replies=%u.%u/s",
             (unsigned)targets, (unsigned)(tx10 / 10), (unsigned)(tx10 % 10),
             CONFIG_CSI_TX_PPS,
             (unsigned)(s_stats.tx_err - s_last.tx_err),
             (unsigned)(s_stats.coalesced - s_last.coalesced),
             (unsigned)(rx10 / 10), (unsigned)(rx10 % 10));

    s_last = s_stats;
    s_last_us = now;
}
