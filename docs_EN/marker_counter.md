# Marker counter

Source: [`tools/udp_marker_count.py`](../tools/udp_marker_count.py)

One job: bind the ESPectre marker port, count what arrives, and say whether the
TX is sending at the rate it was configured for. It needs no ESPectre, no RX and
no HTTP, so it is the first check that can run against real hardware.

This is the P2/P3 gate in [`../PLAN.md`](../PLAN.md): it proves the generator and
the AP path before anything depends on the RX.

## What it measures

| Field | Meaning |
|---|---|
| `total_datagrams` | every datagram that arrived on the port |
| `valid_markers` | exactly `F0 9F 91 BB` — the only payload the RX accepts |
| `wrong_payload` | arrived here but the RX would ignore it |
| `wrong_port` | same host, different port (usually another tool) |
| `mean_pps` | `(valid − 1) / span`, the same formula the collection side uses |
| `interval_*` | mean/stdev/p95/max/min gap between markers |
| `max_gap_in_periods` | worst gap as a multiple of `1/pps`; ≥ 1 means a burst or a stall |
| `deviation_percent` | deviation from `--expect-pps` |

`max_gap_in_periods` is the field that detects a pacing bug: a fixed-phase
generator holds it near 1, while a catch-up burst produces a pair of packets and
a ~2× gap around it.

## Usage

```bash
# 1. TX in UDP mode, targeting this laptop's IP (CSI_TX_TARGET_MACS)
idf.py menuconfig     # CSI traffic type -> UDP marker
python3 tools/udp_marker_count.py --bind 0.0.0.0 --port 5555 \
        --expect-pps 100 --duration 30 --json marker.json
```

Expected output:

```
listening on udp 0.0.0.0:5555 for 30s — waiting for markers
  t=   5.0s  valid=    500 (+  500/5s ≈  100.0/s)  bad_payload=0 bad_port=0
  ...
summary
  valid_markers          3001
  mean_pps               99.997
  interval_max_ms        10.5
  max_gap_in_periods     1.05
  within_tolerance       True
```

Exit codes: `0` rate within tolerance, `1` out of tolerance or nothing arrived,
`2` argument or bind error.

## The three hardware tests it enables

**1. TX → laptop (generator + AP path).** Set `CSI_TX_TARGET_MACS` to the
laptop's station MAC, join the laptop to the TX AP, and run the counter. This is
the only test that needs no RX at all.

**2. TX → RX (the real link).** The marker port lives on the RX, so the counter
must run *on the RX* — or the traffic must be mirrored. Two ways:

- Run `udp_marker_count.py` on the RX (MicroPython/ESP-IDF) — not practical;
- mirror the RX's port on a managed switch, or
- use the RX's own diagnostics instead:

```bash
curl -s "http://<rx-ip>:62587/espectre/v1/diagnostics" \
  | python3 -c 'import json,sys; d=json.load(sys.stdin); print({k:v for k,v in d.items() if "traffic" in k or "occup" in k})'
```

`csi_occupancy` near 1.0 with `csi_target_pps` = `CONFIG_CSI_TX_PPS` is the
equivalent evidence, and it also proves the RX measures what the TX sends.

**3. A/B against the desktop generator.** Run the same `--expect-pps` against
`rt-wireless-sensing`'s marker sender and against the TX. The counters'
`interval_stdev_ms` must be in the same range: the TX implements the same
fixed-phase rule, so a much larger stdev means the phase logic regressed.

## Why it binds the port strictly

ESPectre's own `./espectre collect` and its Home Assistant add-on both send
markers, and `collect` also opens `/csi` on the RX. Two marker sources in one
capture cannot be separated afterwards — this was the failure the collection side
already fixed by making its capture path read-only. The counter therefore refuses
to start on a busy port instead of sharing it with `SO_REUSEPORT`.

## Limitations

- It counts UDP markers only. In `CSI_TX_MODE_PING` there is nothing to count;
  use the RX diagnostics instead (`replies` in the TX stats line is the
  TX-side equivalent).
- It cannot tell which station sent a datagram; use `SO_BINDTODEVICE` or a
  firewall rule when several senders exist.
- Loopback timings are not representative: run it over the AP, not on `lo`.
