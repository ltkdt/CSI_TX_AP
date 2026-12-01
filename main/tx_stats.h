/*
 * tx_stats - counters, rates and logging.
 *
 * One job: count, compute, print. It never decides to send.
 *
 * Rates are computed with integer math only: ESP-IDF 6 defaults to Picolibc,
 * where %f in a log call is not available per task (PLAN.md D11).
 */
#pragma once

#include <stddef.h>

typedef enum {
    TX_STAT_TX_OK,      /* packets handed to lwIP successfully */
    TX_STAT_TX_ERR,     /* sendto() failures (no mbuf, queue full, ...) */
    TX_STAT_REPLY,      /* echo replies seen (ICMP mode only) */
    TX_STAT_COALESCED,  /* ticks merged because the generator was late */
} tx_stat_t;

/* Reset all counters and the log deadline. Call once, before the task runs. */
void tx_stats_init(void);

/* Increment one counter. Called only from the generator task. */
void tx_stats_bump(tx_stat_t which);

/* Read one counter (diagnostics, future runtime console). */
unsigned tx_stats_get(tx_stat_t which);

/*
 * Print the stats line if CONFIG_CSI_TX_STATS_PERIOD_S has elapsed. `targets`
 * is the current target count, needed for the "want pps x targets" hint.
 */
void tx_stats_maybe_log(size_t targets);
