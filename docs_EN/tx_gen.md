# Generator module

Source: [`main/tx_gen.c`](../main/tx_gen.c) · Header:
[`main/tx_gen.h`](../main/tx_gen.h)

One job: turn one `esp_timer` tick into one packet per target, at the configured
rate, without ever bursting.

## The tick contract

```text
esp_timer (period = 1e6 / CSI_TX_PPS us, ESP_TIMER_TASK)
    └── tick_cb():  xTaskNotifyGive(gen task)        <- trivial, runs in the timer task

gen task (priority 10, stack 4096)
    └── ticks = ulTaskNotifyTake(pdTRUE, 1000 ms)
          ticks == 0  -> timeout: log stats, loop
          ticks == 1  -> one round: drain replies -> send to every target
          ticks >  1  -> one round; the extra ticks are counted as "coalesced"
```

Priority 10 sits above `app_main` (1) and below `tcpip` (18) and the esp_timer
task (22), so sending cannot starve the network stack or the timer.

## Two rules the pacing must obey

ESPectre's detector assumes an even rate, and its host generator documents the
same two rules:

1. **No catch-up bursts.** A late tick is *counted*, never replayed. Replaying
   would put two packets in one detector slot, which the RX classifies as
   same-slot excess and cannot use.
2. **Preserve the phase.** `next_deadline()` keeps the requested cadence through
   ordinary jitter, but re-bases on the actual send time when the next phase
   deadline would be less than half a period away. That is the same rule and the
   same constant as `next_send_deadline()` in ESPectre's
   `tools/ha_traffic_generator_addon/espectre_traffic_generator.py`, so the TX and
   the desktop generator produce interchangeable captures.

A send that starts later than `deadline + period` is also counted as coalesced:
it means the deadline was missed outright, not merely jittered.

## Important API

### `tx_gen_start() -> esp_err_t`

Initialises the counters, creates the task, creates the periodic timer and starts
it. Call after `tx_ap_start()`.

### `tx_gen_stop() -> esp_err_t`

Stops the timer and closes the socket. Reserved for a future runtime console;
today nothing calls it.

## Socket

| Mode | Socket | Destination |
|---|---|---|
| `CSI_TX_MODE_PING` | `SOCK_RAW`, `IPPROTO_ICMP` | target IP, port 0 |
| `CSI_TX_MODE_UDP` | `SOCK_DGRAM`, `IPPROTO_UDP` | target IP, `CSI_TX_UDP_PORT` |

`IP_TOS = CSI_TX_DSCP << 2` is set once at socket creation. A failure is a
warning, never fatal: DSCP is a latency request, not a delivery guarantee.

In ICMP mode the task drains its own echo replies each tick. Draining keeps the
lwIP mailbox from filling; counting them doubles as a link-health indicator.

## Stats line

```
gen: targets=1 tx=100.0/s (want 100 x targets) err=0 coalesced=0 replies=100.0/s
```

| Field | Healthy | Meaning when it is not |
|---|---|---|
| `targets` | 1 with one RX | extra targets widen the stimulus beyond the sensed link |
| `tx` | `≈ pps × targets` | lower means dropped ticks or a busy channel |
| `err` | `0` | `sendto()` failures: no mbuf, queue full, or no route |
| `coalesced` | `0` (or very rare) | the task is being starved; the rate is still even |
| `replies` | `≈ tx` in ping mode | the RX is not answering, or the link is bad |

The rate is computed as `(delta × 10 000 000) / dt_us` and printed as
`whole.tenth`: ESP-IDF 6 defaults to Picolibc, where `%f` is not available.

## Failure modes

| Symptom | Cause | Action |
|---|---|---|
| `generator stopped: no socket` | raw socket refused | check `lwip` config and that Wi-Fi started |
| `tx=0.0/s` with `targets=0` | no target yet | the RX has not got a DHCP lease |
| growing `coalesced` | task starved | check other tasks at priority ≥ 10, or the CPU frequency |
| `replies` well below `tx` | RX not replying | check ICMP filtering, channel, distance |
