# Verify: hardware acceptance log

Not a module document. This file records what was **measured on real
hardware**, in order, with the numbers that were actually observed and the
failures that came before them so you know the expected behaviour when running on your own.

Rules for this file:

- one entry per test, appended, never rewritten to look better;
- every entry states what it proves and what it does **not** prove;
- a number that looks wrong is recorded as wrong, not rounded to a pass;
- prerequisites that are easy to forget (firewall, network pinning) are part of
  the entry, because they caused every false negative so far.

Environment for all entries: laptop `mx`, wlan0 MAC `c0:35:32:0c:80:c7`, ESP-IDF
v6.1, board on `/dev/ttyACM0` (USB-Serial-JTAG).

---

## Test 1 — TX AP + UDP marker path, laptop as stand-in RX

**Date:** 2026-12-01 · **Status: PASS** · **Scope:** TX firmware, SoftAP, DHCP,
allowlist, pacing, UDP delivery. **No RX board involved.**

### Topology

```text
laptop  ──join csi-tx-ap──>  TX ESP32-C5 (SoftAP + generator)
192.168.4.2                  192.168.4.1, ch6, 2.4 GHz, WPA2
                             targets=1  →  laptop
```

The laptop substitutes for the RX: it counts the markers the TX sends it.

Hardware that was used for this test: [ESP32-C5 Mini USB-C board](https://www.cnx-software.com/2026/04/28/esp32-c5-mini-usb-c-board-offers-dual-band-wifi-6-and-up-to-14x-gpio-pins-for-iot-projects/)

### Configuration

| Setting | Value |
|---|---|
| `CONFIG_CSI_TX_AP_BAND` | 2.4 GHz (`WIFI_BAND_MODE_2G_ONLY`) |
| `CONFIG_CSI_TX_AP_CHANNEL` | 6 |
| `CONFIG_CSI_TX_MODE` | `UDP_MARKER` |
| `CONFIG_CSI_TX_PPS` | 100 |
| `CONFIG_CSI_TX_UDP_PORT` | 5555 |
| `CONFIG_CSI_TX_DSCP` | 46 |
| `CONFIG_CSI_TX_TARGET_MACS` | `c0:35:32:0c:80:c7` |

Commands that were used to set up and verify on the desktop side:

```
nmcli connection up csi-tx-ap
ip -4 addr show wlan0 | grep inet      # must show 192.168.4.x
ping -c 3 192.168.4.1                  # must be 0% loss
sudo -v
sudo tcpdump -ni wlan0 udp port 5555 > /tmp/tcpdump.txt 2>&1 &
python3 tools/udp_marker_count.py --expect-pps 100 --duration 20
```


### TX-side evidence (serial, `idf.py monitor --no-reset`)

```text
I (1284) esp_netif_lwip: DHCP server started on interface WIFI_AP_DEF with IP: 192.168.4.1
I (1332) tx_board: band=2g proto=0x07 bw=20MHz ch=6
I (1343) gen: socket bound to AP address 192.168.4.1
I (1347) gen: mode=udp-marker pps=100 period=10000 us dscp=46
I (1xxxx) tx_ap: station c0:35:32:0c:80:c7 joined (aid=1)
I (1xxxx) tx_ap: lease c0:35:32:0c:80:c7 -> 192.168.4.2 (allowed=1)
I (1xxxx) tx_ap: target c0:35:32:0c:80:c7 -> 192.168.4.2
I (1xxxx) gen: targets=1 tx=100.0/s (want 100 x targets) err=0 coalesced=0
```

`proto=0x07` = `11B|11G|11N`, no `0x40` — the AX pin holds.

### Wire evidence (`tcpdump -ni wlan0 -c 30 udp port 5555`)

```text
15:41:46.956269 IP 192.168.4.1.60942 > 192.168.4.2.5555: UDP, length 4
... 30 packets, ~10 ms apart, up to 15:41:47.246503
30 packets captured / 39 received by filter / 0 dropped by kernel
```

### Receiver evidence (`tools/udp_marker_count.py`)

```text
total_datagrams     2001        valid_markers      2001
wrong_payload          0        wrong_port            0
span_seconds      20.001        mean_pps          99.997
interval_mean_ms    10.0        interval_stdev_ms   1.509
interval_p95_ms    11.71        interval_max_ms     25.82
interval_min_ms    0.013        max_gap_in_periods   2.58
expected_pps       100.0        deviation_percent    -0.0
within_tolerance    True
```

### What this proves

1. The 2.4 GHz SoftAP associates a station and hands out a DHCP lease.
2. The MAC allowlist matches and the station becomes a target, by event, not by
   polling.
3. The generator paces at the configured rate: `tx=100.0/s`, `err=0`,
   `coalesced=0` over minutes.
4. The 4-byte marker `F0 9F 91 BB` reaches the station on port 5555, 2001/2001
   valid, zero wrong payload, zero wrong port.
5. The average rate matches the configuration to 0.003 % over 20 s.

### What this does **not** prove

- **Pacing phase is not clean.** `interval_stdev_ms 1.509` and
  `max_gap_in_periods 2.58`, with `interval_min_ms 0.013`, mean the packets
  arrive at the right *average* rate but in an uneven rhythm: occasional
  back-to-back pairs (`0.013 ms`) balanced by a `25.8 ms` stall. The synthetic
  baseline for the same counter is `stdev 0.127 ms` / `max_gap 1.05`, so this is
  the TX pacing, not the measurement tool. **Do not claim fixed-phase pacing
  from this run.** Treat `max_gap_in_periods < 1.5` as the target to reach.
- No RX board was involved; CSI quality, subcarrier count and
  `csi_target_pps` are untouched.
- ICMP mode was not exercised here.
- 5 GHz was not exercised successfully in this test — see the note below.

### Prerequisites without which this test fails

These cost the most time to find; check them before re-running.

| # | Requirement | Why |
|---|---|---|
| 1 | `sudo ufw allow in on wlan0 to any port 5555 proto udp` | ufw had `INPUT policy drop`; the kernel handed packets up but no socket ever saw them. `tcpdump` taps at `AF_PACKET`, **before** netfilter, so it showed a healthy stream while both the counter and a raw socket probe received nothing. |
| 2 | Stay on `csi-tx-ap` for the whole run | The laptop roams back to a profile with internet; every zero before this was a run whose window was partly off-AP. Pin it with `nmcli connection modify csi-tx-ap connection.autoconnect-priority 100`. |
| 3 | The serial log must show `targets=1` | `targets=0` means no lease; the counter prints zeros no matter what. |
| 4 | `idf.py monitor --no-reset` for live capture | A plain `monitor` resets the chip on attach, dropping the association mid-test. |
| 5 | Only one listener on :5555 | `espectre collect` and the HA add-on also bind the marker port. |

### False leads recorded, so they are not repeated

| Claim made during the session | Verdict |
|---|---|
| 5 GHz TX path drops frames | **Wrong.** 2.4 GHz behaved identically; the band was never involved. |
| Unbound socket picked the wrong source interface | **Wrong as a diagnosis.** The bind is a harmless robustness change; adding it changed nothing. |
| `rp_filter=2` on wlan0 dropped the packets | **Wrong.** Set to `0`, still zero. |
| `sendto` `ENOMEM` (errno 12) was the bug | **Wrong.** Three failures at startup, before the first lease; `err=0` afterwards. |
| `IP_EVENT_ASSIGNED_IP_TO_CLIENT` was the wrong event id | **Wrong.** `esp_netif_types.h:102` aliases the legacy name; the handler was correct all along. |

The lesson: `tcpdump` plus a raw socket probe distinguishes client-firewall from
firmware in one shot, and that pair should have been the **first** step.

---

## Test 2 — TX and RX as two physical ESP32-C5 boards

**Status: pending.** Needs both boards and a room.

### Purpose

Prove the real CSI link, with the RX running ESPectre unchanged in `external`
traffic mode and the TX being the only traffic source.

### Preconditions

| # | Precondition | Check |
|---|---|---|
| 1 | RX built for the same band as the AP | `ESPECTRE_WIFI_BAND_2G` with the 2.4 GHz branch; a mismatched policy means no association at all, with no error on the TX |
| 2 | RX `csi_target_pps` equals `CONFIG_CSI_TX_PPS` | both 100 unless deliberately changed together |
| 3 | RX traffic mode is `external` | NVS-persisted, outranks the Kconfig default |
| 4 | RX MAC is in `CONFIG_CSI_TX_TARGET_MACS` | otherwise `allowed=0` and it never becomes a target |
| 5 | Only the RX receives traffic | keep the laptop out of the allowlist, or accept that it does too |

### Steps

1. Flash the TX with the 2.4 GHz branch and the RX MAC as the only target.
2. Boot the RX; confirm from its own API that it associates to `csi-tx-ap` and
   reports `csi_profile = ht20`.
3. On the TX serial: expect `targets=1`, `tx=100.0/s`, `err=0`.
4. On the RX: expect `csi_target_pps = 100` and a steady `csi_occupancy`.
5. Capture one recording through the TX AP and compare it against a recording
   made through the desktop AP: same record count per second, comparable
   amplitude distribution.

### Pass criteria

- TX: `targets=1`, `err=0`, `coalesced=0`, and `max_gap_in_periods < 1.5`
  measured **at the RX** (the RX is the real receiver; the laptop's number is a
  proxy).
- RX: associates at HT20, 64 subcarriers, no HE.
- A capture through the TX AP decodes and renders like one through the desktop
  AP.

### Known risk carried over from Test 1

The `2.58` period gap was measured with the laptop's power-save Wi-Fi adapter.
A desktop NIC does not sleep, so part of the jitter may not reproduce on the
RX. Measure at the RX before concluding the pacer is at fault.
