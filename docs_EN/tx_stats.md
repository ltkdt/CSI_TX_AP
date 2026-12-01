# Stats module

Source: [`main/tx_stats.c`](../main/tx_stats.c) · Header:
[`main/tx_stats.h`](../main/tx_stats.h)

One job: count, compute, print. It never decides to send.

## Counters

| `tx_stat_t` | Incremented when | Healthy value |
|---|---|---|
| `TX_STAT_TX_OK` | `sendto()` accepted the whole frame | grows at `pps × targets` |
| `TX_STAT_TX_ERR` | `sendto()` failed, or the frame could not be built | `0` |
| `TX_STAT_REPLY` | one of **our** echo replies was drained (ICMP mode only) | `≈ TX_OK` |
| `TX_STAT_COALESCED` | a tick was merged because the task was late, or a deadline was missed outright | `0`, or very rare |

Counters are plain `uint32_t` written only by the generator task, so no locking
is needed. `tx_stats_get()` exists for diagnostics and a future runtime console.

## The rate formula

```
rate_x10 = (delta × 10 000 000) / dt_us        // events per second, times ten
printed  = rate_x10 / 10 "." rate_x10 % 10
```

Integer-only on purpose: ESP-IDF 6 defaults to Picolibc, where `%f` is not
available in every task context. One decimal is enough to see whether the link
is at the target rate.

`tx_stats_maybe_log()` compares `esp_timer_get_time()` against
`CONFIG_CSI_TX_STATS_PERIOD_S` and returns immediately when the period has not
elapsed, so calling it on every tick is free.

## The log line, field by field

```
gen: targets=1 tx=100.0/s (want 100 x targets) err=0 coalesced=0 replies=100.0/s
```

| Field | Meaning when abnormal |
|---|---|
| `targets` | more than the RX count means `CSI_TX_TARGET_MACS` is letting non-RX stations in |
| `tx` | below `want` means dropped ticks or a busy channel |
| `err` | `sendto()` failures — no mbuf, queue full, no route |
| `coalesced` | the generator task is being starved; pacing stays even but the rate drops |
| `replies` | below `tx` in ping mode means the RX is not answering |

## Kconfig

| Option | Default | Meaning |
|---|---|---|
| `CSI_TX_STATS_PERIOD_S` | `5` | seconds between log lines, 1..600 |

## Failure modes

There are none of its own: the module cannot fail, it can only report. A stats
line that never appears means `tx_gen_start()` never ran — see
[tx_gen](tx_gen.md).
