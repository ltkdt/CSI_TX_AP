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

## Test 2 — TX AP on 5 GHz, stock ESPectre RX, CSI pulled to the laptop

**Date:** 2026-12-02 · **Status: PASS** for the question it was written to answer
("can CSI be produced and captured yet"). **Scope:** 5 GHz SoftAP, association of
a second ESP32-C5 running ESPectre **without reflashing it**, TX as the only
traffic source, and CSI delivery to the laptop over HTTP. **No collection app
was used.**

### Topology

```text
          TX ESP32-C5                         RX ESP32-C5 (ESPectre, stock, 5 GHz auto)
          SoftAP csi-tx-ap, ch36    ◀──CSI──  d0:cf:13:e5:6f:38
          192.168.4.1, 5 GHz,                  192.168.4.2, :62587 direct HTTP
          UDP marker generator
                     ▲
                     │ join csi-tx-ap, 192.168.4.4
                laptop (curl only)
```

Only **one** radio link carries the CSI frames (TX → RX). The laptop is a third
station on the same AP and only *reads* the RX's HTTP stream; it never carries
the stimulus, which is what removes the router from the path compared with the
desktop-AP runs.

### Configuration

| Setting | Value |
|---|---|
| `CONFIG_CSI_TX_AP_BAND` | 5 GHz (`WIFI_BAND_MODE_5G_ONLY`) |
| `CONFIG_CSI_TX_AP_CHANNEL` | 36 |
| `CONFIG_CSI_TX_MODE` | `UDP_MARKER` |
| `CONFIG_CSI_TX_PPS` | 100 |
| `CONFIG_CSI_TX_UDP_PORT` | 5555 |
| `CONFIG_CSI_TX_TARGET_MACS` | `d0:cf:13:e5:6f:38` (RX only) |
| RX firmware | ESPectre **unchanged** — `wifi_band_policy` stayed `auto` |

```bash
# TX side
idf.py build && idf.py -p /dev/ttyACM0 flash
idf.py -p /dev/ttyACM0 monitor --no-reset     # never plain monitor: it resets the chip

# laptop side, while joined to csi-tx-ap
python3 - <<'EOF'                              # find the RX: the only host answering
import subprocess
for h in ("192.168.4.2", "192.168.4.3", "192.168.4.4"):
    code = subprocess.run(["curl","-s","-o","/dev/null","-w","%{http_code}",
        "--max-time","2","-H","Origin: https://test.espectre.dev",
        f"http://{h}:62587/espectre/v1/health"], capture_output=True, text=True).stdout
    print(h, "->", code)
EOF
curl -sS --max-time 5 -H "Origin: https://test.espectre.dev" \
     -D /tmp/csi_headers.txt -o /tmp/csi_probe.bin \
     "http://192.168.4.2:62587/espectre/v1/csi"
```

### TX-side evidence (serial)

```text
I (xxx) tx_board: band=5g proto=0x34 bw=20MHz ch=36
I (xxx) gen: socket bound to AP address 192.168.4.1
I (xxx) gen: mode=udp-marker pps=100 period=10000 us dscp=46
I (xxx) tx_ap: station d0:cf:13:e5:6f:38 joined (aid=1)
I (xxx) tx_ap: lease d0:cf:13:e5:6f:38 -> 192.168.4.2 (allowed=1)
I (xxx) gen: targets=1 tx=100.0/s (want 100 x targets) err=0 coalesced=0
```

`proto=0x34` = `11A|11N|11AC`; no `0x40`, so the AX pin still holds on 5 GHz.

### RX-side evidence

RX console during the pull:

```text
gen:0.0 tx:0.0 rx:100.2 cb:100.2 accepted:99.2 hwerr:0.0 occ:100%
```

`gen:0.0` and `tx:0.0` are the proof that the RX generated nothing itself: every
CSI frame it measured was triggered by a TX marker.

### HTTP and payload evidence

```text
HTTP/1.1 200 OK
Content-Type: application/octet-stream
Transfer-Encoding: chunked
Access-Control-Allow-Origin: https://test.espectre.dev
curl: (28) Operation timed out after 5000 ms with 125748 bytes received
```

`125748` bytes decodes with the V8 schema of
`rt-wireless-sensing/src/csi_header.rs` + `src/decoder.rs`:

| Property | Observed |
|---|---|
| Framing | magic `0x52505345`, prefix 60 B, record 192 B (64 header + 128 payload), leftover **0** |
| Records | **499**, `stream_sequence 1 → 499`, `fresh_record_total 499`, `raw_drop_total 0`, `raw_send_backpressure_total 0` |
| Cadence | `device_ticks_us` span 4980 ms, median delta **10 001 µs** → exactly 100 pps |
| Chip / flags | `chip_code 5` = C5, `flags 0x0A` = FRESH \| `wifi_rx_ts` valid |
| Radio | `channel 36`, PHY **vht**, LTF **vht-ltf**, width 20 MHz, `num_sc 64` |
| Signal | RSSI −46 dBm, noise floor −99 dBm, 90.6 % of I/Q slots non-zero, null bins (0,1) zero, per-record mean \|H\| 742 … 9391 |

### What this proves

1. The TX firmware drives a **5 GHz** SoftAP at channel 36 and pins the protocol
   mask to 11A/11N/11AC (`0x34`).
2. A **stock** ESPectre RX ESP32-C5 associates to it with no rebuild and no band
   override (`wifi_band_policy: auto`), landing on `ch:36`.
3. The MAC allowlist admits it by event: `allowed=1`, `targets=1`.
4. The TX is the **only** stimulus (`gen:0.0 tx:0.0 rx:100.2` at the RX).
5. CSI is generated, recorded, and readable over HTTP at 100 records/s with zero
   drops and zero backpressure, and it is *real* CSI — VHT 20 MHz, 64
   subcarriers, RSSI −46 dBm, moving amplitude.

### What this does **not** prove

- **The 499-record file is a 5 s window** cut by `curl --max-time 5`. It
  establishes format, rate, and ordering, not long-run stability.
- **Pacing phase is still unmeasured at the RX.** Test 1's
  `max_gap_in_periods 2.58` was measured at a laptop NIC; the target
  (`< 1.5`) has neither been confirmed nor refuted here.
- **No collection app ran.** `rt-wireless-sensing --marker-free` (which sends
  nothing, keeps the device in `external`, and writes
  `capture_v8_marker_free.bin`) has not been exercised against this AP.
- Detection quality was not scored; `occ:100%` is occupancy of the admission
  grid, not an accuracy measurement.

### Prerequisites without which this test fails

| # | Requirement | Why |
|---|---|---|
| 1 | `Origin: https://test.espectre.dev` on **every** request | Without it the API returns a 15-byte body `Origin required` (HTTP 403). It looks like an empty stream and is the single most misleading failure mode of this test. |
| 2 | Do not use `idf.py monitor` without `--no-reset` | A plain `monitor` resets the chip, dropping the RX's association mid-run. |
| 3 | Never hold `/dev/ttyACM0` while flashing/provisioning | `Improv provisioning failed: … multiple access on port?` was caused by a monitor holding the port. |
| 4 | Confirm the address you probe is **not** the laptop | A ping to yourself answers in `0.049 ms`; a real Wi-Fi round trip is `~1.3 ms`. Check `ip -4 addr show wlan0` first. |
| 5 | `192.168.4.2` is not reserved | DHCP hands `.2` to the first station; the RX and the laptop can swap roles between runs. Always re-scan. |
| 6 | `ip neigh` cannot find the RX | The RX initiates nothing, so it only appears in the ARP table after something has talked to it. The `/health` scan above is the reliable discovery method. |

### Why HTTP and not the serial console

The serial port is the only other candidate transport, and it is where the same
CSI counters (`rx:100.2 cb:100.2 occ:100%`) are already readable. It is fine for
that — text at a few hundred bytes per second — and hopeless for the I/Q payload.
The arithmetic, using this test's own numbers:

| Quantity | Per record | At 100 records/s |
|---|---|---|
| HTTP prefix | 60 B | 6 000 B/s |
| CSI V8 record header | 64 B | 6 400 B/s |
| I/Q payload (64 subcarriers × 2 × int16) | 128 B | 12 800 B/s |
| **Total** | **252 B** | **25 200 B/s = 201 600 bit/s** |

Against real serial links:

- **115 200 baud** (the `monitor` default) moves 11 520 B/s of payload capacity →
  the stream needs **2.19×** that capacity; adding the console logs makes it worse.
- **921 600 baud**, the fastest common bridge setting, moves 92 160 B/s →
  enough in theory (3.66× headroom), but not enough in practice: the same port
  also carries the console log, and the reader must not stall the Wi-Fi task.
- **3 Mbaud USB-Serial-JTAG** is fast enough yet not a stable answer: the CSI
  callback runs in the Wi-Fi task, so a blocking `uart_write_bytes` with a full
  TX FIFO stalls the receiver and creates the drops the transfer was supposed to
  prevent.

And the cost is not only bandwidth. Any serial framing would have to re-invent
what HTTP already provides for free:

| Need | Serial would have to add | HTTP/V8 already has it |
|---|---|---|
| Framing and resync | custom start marker + length + escaping of `0xC0`-like bytes | 60-byte prefix with magic + `record_len` |
| Loss visibility | sequence field, otherwise gaps are invisible | `stream_sequence`, `fresh_record_total`, `raw_drop_total` |
| Multiple consumers | one open port only | one `/csi` session, plus `/health`, `/wifi`, `/sensing` beside it |
| Distance | cable length, no isolation | the Wi-Fi link the device already needs for CSI |
| Backpressure | device-side throttle, which biases the dataset | fixed 16-record ring with an explicit drop counter |

That last row is the decisive one, and it is the documented reason for the
choice: ESPectre deliberately refuses to let transport feedback decide *which*
records reach the dataset
(`espectre docs/adr/2026-07-03-unify-raw-csi-collection-over-http.md`,
"Pace or replace samples inside the HTTP data plane — Rejected"). A dropped
record must appear as a sequence gap, not be silently replaced by a fresher
sample. A serial link at 115 200 baud cannot even carry the stream, so it would
force exactly the throttling and selection the design forbids.

The consequence for the test bench is the one that surprises people: because the
CSI leaves the RX as HTTP over its own Wi-Fi interface, the laptop must be on the
**same** network as the RX whenever it wants the payload. On `csi-tx-ap` that
costs internet access for the duration of the capture. That is a topology
property of the transport, not a misconfiguration — the serial console stays
available for status (`occ:100%`, `rssi`, counters) at the same time, but it can
never deliver the I/Q samples.

### Follow-up

Run the collection app itself in marker-free mode to confirm the whole pipeline end
to end. → **Test 3.**

---

## Test 3 — `rt-wireless-sensing --marker-free` end-to-end collection

**Date:** 2026-12-04 · **Status: PASS** · **Scope:** the whole pipeline — TX
firmware as the only traffic source, stock ESPectre RX, and the
`rt-wireless-sensing` collection app recording to disk and rendering.

### Command

```bash
cd ~/Development/rt-wireless-sensing
cargo run --release --bin collect -- \
  --ip 192.168.4.2 --api-port 62587 \
  --marker-free --duration 5s --pps 100
```

`--ip` default is `10.178.22.9`, so it must be passed. The RX address comes from
the TX's DHCP pool and is **not** stable across runs (association order decides
who gets `.2`), so scan `/health` first — see Test 2's prerequisites.

### Result (from `capture_v8_marker_free.bin`, 126 504 bytes)

| Metric | Value |
|---|---|
| Decode | 502 records, 60 B prefix + 192 B record, **leftover 0** |
| `stream_sequence` | 1 … 502, **0 gaps** |
| Device counters | `raw_drop_total 0`, `raw_send_backpressure_total 0` |
| Duration | `device_ticks_us` span **5.010 s** for a declared `5.0 s` |
| Rate | **100.2 pps** measured (`effective_pps 100.0005` in the viewer) |
| Slot occupancy | 491 of 500 filled, `extra_records 11` |
| **Slot loss** | **1.8 %** — `loss_ratio 0.018`, `empty_slots 9`, all `cause: generator_missed` |
| Radio | ch 36, PHY vht, 20 MHz, 64 subcarriers, RSSI −35 … −40 dBm (mean −37.4) |
| Session | one session id for the whole capture |

Full-window attribution of the 9 empty slots: `device_drop 0`,
`desktop_backpressure 0`, `air_loss 0`, `generator_missed 9`, `ambiguous 0`.

### How to read the 1.8 %

This is the number to quote, and it is **not** a transport loss:

- **Nothing was lost in flight.** The V8 stream has no sequence gap at all, the
  RX dropped nothing (`raw_drop_total 0`), and the collection app caused no
  backpressure. `device_drop`, `desktop_backpressure` and `air_loss` are all
  zero.
- **All 1.8 % is source-side jitter.** The 9 empty slots are the TX's pacer
  occasionally drifting past its 10 ms slot boundary: the neighbouring pairs show
  `dropped_frames 0` and contiguous counters, which is the definition of
  `generator_missed`. The same capture carries `extra_records 11` — slots that
  received two records — so the mean rate is still 100.2 pps while the slot
  phase wobbles.
- This is the **same pacer phase issue** already recorded in Test 1
  (`interval_stdev_ms 1.509`, `max_gap_in_periods 2.58`), now measured from the
  RX side with a real CSI consumer. It is TX pacing, not RX behaviour, and not
  the transport.

### What this proves

1. The TX AP drives the RX with **no help from the collection app**: nothing is
   sent from the laptop in marker-free mode, yet the capture fills at the
   configured 100 pps.
2. The V8 stream is lossless end to end — 502/502 records decoded, zero gaps,
   zero device drops, zero backpressure.
3. The capture is a real, complete dataset: 5.01 s of VHT 20 MHz CSI on channel
   36 at RSSI ≈ −37 dBm, and it renders (see `marker_free_csi_tx.html`).
4. The declared `--pps 100` matches reality (`100.2` measured), so the TX
   firmware and the `csi_target_pps` contract agree.

### What this does **not** prove

- **Not long-run stability.** 5 s only; drift and thermal effects need a
  minutes-long run.
- **Not an accuracy result.** Occupancy and RSSI are not detector quality.
- **Not a pacing fix.** The 1.8 % is left in place deliberately: it is recorded
  as an open item, not rounded away.
- Not tested with the laptop absent, and not tested with a second station
  competing for airtime.

---

## Test 4 — TX and RX as two physical ESP32-C5 boards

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

---

## Test 5 — SH1106 status display bring-up (branch `display-device`)

**Date:** 2026-12-05 · **Status: PASS** · **Scope:** I2C wiring, panel driver,
framebuffer, font, and the "absent panel is not fatal" rule. **No CSI involved.**

This is a bench test of the display module alone: it proves the screen draws and
that a missing screen does not stop the transmitter. It says nothing about CSI.

### Topology

```
ESP32-C5 (TX firmware, OLED on IO8/IO9)  — no RX, no laptop on the AP
```

### Configuration

| Option | Value |
|---|---|
| `CONFIG_CSI_TX_DISPLAY_ENABLE` | `y` |
| `CONFIG_CSI_TX_DISPLAY_SELFTEST` | `y` for the band test, `n` for the boot frame |
| `CONFIG_CSI_TX_DISPLAY_SDA` / `_SCL` | 8 / 9 |
| `CONFIG_CSI_TX_DISPLAY_I2C_HZ` | 400000 |

### Step 1 — prove the bus before the driver

Flash with `CONFIG_CSI_TX_DISPLAY_PROBE_ONLY=y`, `ENABLE=n`:

```
I (395) i2c_scan: scan 8..119 on SDA=8 SCL=9 at 400000 Hz: 1 responded
I (396) i2c_scan:   0x3C  (7-bit) / 0x78 (8-bit)  <- SH1106 candidate
I (397) main: I2C scan done: 1 device(s), SH1106 at 0x3C FOUND
```

### Step 2 — driver bring-up, boot frame

Flash with `ENABLE=y`, `SELFTEST=n`:

```
I (485) display: sh1106 128x64 at 0x3c, SDA=8 SCL=9, 400000 Hz, 128x64
I (512) display: hello frame rendered
I (1484) tx_board: band=5g proto=0x34 bw=20MHz ch=36
I (1489) tx_ap: SoftAP 'csi-tx-ap' ch36 auth=WPA2-PSK max_sta=3
```

### Step 3 — page-band self-test, and the defect it caught

With `SELFTEST=y` the boot frame becomes eight labelled bands, `P0`…`P7`, each
with a bar whose length and indent are unique to its page.

| Module | Result |
|---|---|
| Module A (first fitted) | `P0` clipped at the top, `P7` partly off the bottom edge; text on the boot frame lost its first and last line |
| Module B (second module) | All 8 bands present, `P0` at the very top, `P7` at the very bottom, bars growing steadily |

**Conclusion:** the firmware was correct and module A's glass window is shorter
than 64 rows. Carrying two modules was the fastest way to establish this — the
band pattern turns a vague "some text is missing" into a module verdict in one
boot, without a logic analyser or a reflash between modules.

The self-test is kept in the firmware behind `CONFIG_CSI_TX_DISPLAY_SELFTEST`
for exactly this purpose, and is off by default.

### Step 4 — R18: absent panel must not stop the transmitter

USB unplugged, OLED jumper wires removed, USB re-plugged so the firmware probes a
live bus with no device answering:

```
W (382) display: display absent (no ack at 0x3c on SDA=8 SCL=9); running without a screen
I (398) pp: pp rom version: 78a72e9d5
I (398) net80211: net80211 rom version: 78a72e9d5
I (400) wifi:wifi driver task: 408263d4, prio:23, stack:6656, core=0
```

One warning, no crash, Wi-Fi init proceeds. Note there is **no** `sh1106 ... at
0x3c` line and no frame line: initialisation is skipped entirely, as designed.

### What this proves

- The I2C bus and both pins work at 400 kHz on a breadboard.
- The esp_lcd SH1106 driver with `column_offset = 2` addresses the visible window
  correctly on a good module.
- The 5×7 font and the page-based framebuffer render legibly at 128×64.
- A missing panel degrades to a warning; the AP still starts (R18).

### What this does **not** prove

- Nothing about CSI, throughput, or the receiver — all of that is Tests 1–4.
- The 2 Hz live refresh does not exist yet; phase 1 draws one static frame.
- Only two modules were tested. A third could have a different window again.

### Incidental finding, not fixed here

The boot log reports `Detected size(4096k) larger than the size in the binary
image header(2048k)`: the board has 4 MB of flash but `sdkconfig` declares 2 MB,
so the partition table is sized for the smaller chip. Harmless while the image is
~1 MB, but it should be corrected before anything wants the upper 2 MB.

---

## Test 6 — live status layout (phase 2, branch `display-device`)

**Date:** 2026-12-05 · **Status: PASS** · **Scope:** the 2 Hz status frame, the
allowlist semantics on screen, and partial update. Bench test; no CSI involved.

### Expected screen

```
   WiFi Sensing TX      ← row 1, centred
      SPARC Lab          ← row 2, centred
5g 36 VHT 0x34 100/s     ← row 3, radio read back from the driver
AP 192.168.4.3           ← row 4, the TX's own lease
.4.3 RX                  ← rows 5-8, one per allowed station
```

### What was observed

| Item | Result |
|---|---|
| Rows 1–2 title, centred | ✅ rendered |
| Row 3 `5g 36 VHT 0x34 100/s` | ✅ `proto=0x34` means AX did not leak |
| Row 4 own address | ✅ `.4.3` — the AP was leased `.3`, not `.1` |
| Receiver row for the allowed RX | ✅ `.4.3 RX` |
| Laptop on the AP, **not** allowlisted | ✅ **no row** — correct, see below |
| RSSI column | absent, by decision |
| Reboot loop on first boot | `E BOD: Brownout detector was triggered` — supply, not firmware |

### Why the laptop is invisible, and why that is correct

`tx_ap_get_targets()` returns only stations whose MAC matched the allowlist; a
non-allowed station never enters `s_targets[]` and so has no lease row to draw.
The laptop associates fine and holds an address, it simply is not a receiver, so
the screen does not spend a row on it. That is the agreed behaviour
(`PLAN.md` §4) and it leaves all four rows for real receivers.

A row therefore means "this station is being fed markers", not "this station is
calculating CSI". A station that is allowed but idle still appears.

### Why there is no RSSI

Decided during phase-2 scoping: the receiver row is `IP RX` only. RSSI was the
one candidate for a field that changes at 2 Hz, and it is not needed to answer
"is this station being fed markers?". Adding it would also have required a
per-station query the firmware does not currently make.

### Partial update

`s_shadow` mirrors the last frame pushed; `fb_flush_changed()` compares each
128-byte page and sends only the ones that differ. With a stable receiver list
every page is identical after the first paint, so the I2C bus is idle at 2 Hz.

### Hardware note that looks like a firmware bug

The first boot after flashing looped with `rst:0x3`, repeating every ~500 ms with
no backtrace and no `E (…)` line from any module. The cause was
`E BOD: Brownout detector was triggered` during `phy_init`: the 5 GHz radio's
current spike collapsed a marginal USB supply. The same image booted normally on
a stronger supply. Symptom to remember: a reset loop with **no** module error.

Also: `app_init: Compile time:` keeps the timestamp of the last build that
recompiled `main.c`, so a phase-2 image printed a phase-1 time. Do not use it to
identify an image; read flash back instead.
