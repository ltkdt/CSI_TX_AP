# Module documentation

`csi_tx_ap` is an ESP-IDF firmware for one **ESP32-C5** that is both the Wi-Fi
access point and the packet source for an ESPectre RX node running in
`external` traffic mode. Each module is a separate file in [`main/`](../main)
with one job, and each has its own page here and in [`docs_VN/`](../docs_VN).

| Module | Source | Purpose | Kconfig block |
|---|---|---|---|
| Board | `main/tx_board.c` | Chip policy: 2.4 GHz only, 11b/g/n, 20 MHz, optional fixed TX rate | Radio |
| Wi-Fi AP | `main/wifi_ap.c` | SoftAP bring-up and the target table (MAC → IP) | AP identity, Targets |
| Generator | `main/tx_gen.c` | Paced tick → one packet per target, no catch-up bursts | Traffic |
| Frames | `main/tx_frame.c` | Payload builders: ICMP echo, UDP marker | Traffic |
| Stats | `main/tx_stats.c` | Counters and the integer-only rate log | Diagnostics |
| Main | `main/main.c` | Composition only: NVS → AP → generator | — |
| Display † | `main/display.c` | SH1106 128×64 status screen over I2C: bus, page buffer, flush | Display |
| Font † | `main/display_font5x7.c` | 5×7 glyph table (70 glyphs), character → 5 columns | — |
| I2C scan † | `main/i2c_scan.c` | Probe-only bus scan to prove wiring before the driver | Display |

Off-device tools, which need no ESP-IDF:

| Tool | Purpose | Docs |
|---|---|---|
| `tools/tx_frame_host_test.c` | Property test for the frame builder (checksum, marker, reply filter) | [tx_frame](tx_frame.md#verification) |
| `tools/udp_marker_count.py` | Counts UDP markers over the air and reports the rate | [marker_counter](marker_counter.md) |

† Only on branch **`display-device`**; see [display](display.md). These are
absent from `master`, and are compiled out of the branch too unless
`CONFIG_CSI_TX_DISPLAY_ENABLE=y`.

Design decisions behind this split are in [`../PLAN.md`](../PLAN.md) §2–§4; the
verified facts every module relies on are in [`../Memory.md`](../Memory.md) §2–§3.

## Typical flow

```bash
# 1. Host-side property test (no hardware): ICMP checksum + reply filter
make -C tools host-test

# 2. Build and flash the TX
idf.py set-target esp32c5
idf.py menuconfig                 # "CSI TX access point" menu
idf.py build flash monitor

# 3. Count markers over the air, before involving the RX at all
python3 tools/udp_marker_count.py --bind 0.0.0.0 --expect-pps 100 --duration 30

# 4. Put the RX into external mode, once, with the collection side
cargo run --bin device -- --ip <rx-ip> --show
cargo run --bin device -- --ip <rx-ip> --mode external

# 5. Join the RX to the TX AP, then copy its MAC into CSI_TX_TARGET_MACS
#    and reflash. The TX log prints:  target aa:bb:cc:dd:ee:ff -> 192.168.4.2

# 6. Verify the link from the collection machine (joined to the TX AP)
curl http://<rx-ip>:62587/espectre/v1/device    # csi_profile must be "ht20"
curl http://<rx-ip>:62587/espectre/v1/sensing   # csi_target_pps == CONFIG_CSI_TX_PPS

# 7. Record
cargo run --bin collect -- --ip <rx-ip> --pps 100 --duration 60
```

## Serial log you should see

```
tx_board: band=2g proto=0x07 bw=20MHz
tx_board: TX rate: automatic
tx_ap: SoftAP 'csi-tx-ap' ch6 auth=WPA2-PSK max_sta=3
tx_ap: target aa:bb:cc:dd:ee:ff -> 192.168.4.2
gen: mode=icmp-echo pps=100 period=10000 us dscp=46
gen: targets=1 tx=100.0/s (want 100 x targets) err=0 coalesced=0 replies=100.0/s
```

`proto` containing `0x40` means 802.11ax survived: stop and fix
[board](board.md) before capturing anything.
