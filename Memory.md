# Memory — rtws_ap (TX ESP32 = SoftAP + CSI traffic generator)

Living notes for this project: **verified facts and decisions** gathered while
reviewing `PLAN.md`, with a citation for every claim. This file is not the plan;
`PLAN.md` is. It exists so the next session does not have to re-read the
ESPectre tree to re-derive what is already established.

Status: **review in progress**. Nothing built, nothing flashed.
Target chip: **ESP32-C5** (both TX and RX), ESP-IDF 6.x, ESPectre 3.0.0.
Sources: `~/Development/espectre` (docs + runtime sources) and
`~/Development/rt-wireless-sensing` (the collection side).

Citation shorthand: `@espectre <path>:<line>` = `~/Development/espectre/<path>`.

---

## 1. What this project is

One ESP32-C5 ("TX") that is **both** the Wi-Fi Access Point **and** the packet
source for a second ESP32-C5 ("RX") running ESPectre in `external` traffic mode,
so every dataset is collected through the same radio and antenna.

```
today   desktop hotspot + Rust UDP generator ──> RX (ESPectre heuristics + /csi)
target  TX ESP32-C5 = SoftAP + generator    ──> RX (unchanged firmware)
```

Why: dataset uniformity. The device that generates traffic also sets the link,
so amplitude scale, RSSI and frame cadence stop varying between recording
sessions. The RX firmware is not modified.

Contrast with the current setup (`rt-wireless-sensing`): there the **desktop**
runs `create_ap` (or a phone hotspot) and `collect --pps N` sends 4-byte UDP
markers. That is exactly the arrangement this project replaces.

---

## 2. Verified facts about the RX side (read-only consumer)

### 2.1 The two traffic models

| `traffic_generator_mode` | Who sends | What the RX accepts | Source |
|---|---|---|---|
| `ping` (**factory default**) | the RX itself, ICMP Echo Request | its own packets | `@espectre docs/API.md:104`, `docs/CSI.md:19` |
| `dns` / `dns_tcp` | the RX itself, UDP/53 or persistent TCP/53 | its own packets | `@espectre docs/CSI.md:20-21` |
| `wifi_raw` (experimental) | the RX itself, 802.11 Null Data to the AP | AP ACKs | `@espectre docs/CSI.md:22` |
| `external` | **another host** | 4-byte UDP marker `F0 9F 91 BB` **or** unicast ICMP Echo Request | `@espectre docs/API.md:324-331` |

`csi_target_pps` sets the cadence in **both** models and never enables or
disables traffic (`@espectre docs/API.md:105`, `docs/SDK.md:270`). The runtime
never switches source on its own; low occupancy is diagnostic-only
(`@espectre docs/CSI.md:13`).

✅ **This confirms the core premise of `PLAN.md`:** the RX in `external` mode
needs nothing from the TX but packets addressed to it, and it already accepts
unicast ICMP Echo Requests — so a SoftAP sending pings to a station is a
supported stimulus, not a workaround.

### 2.2 What `external` mode really measures

Every packet sent *to* a station is answered and therefore produces a frame the
RX receives: the AP's downlink data frame, the station's 802.11 **ACK**, and (in
the ICMP case) the uplink echo reply. ESPectre measures whatever its capture
profile selects (`@espectre docs/CSI.md:60-76`):

- `auto` (default) → `ht20` on a 2.4 GHz HT link; ACKs are dropped in every
  mode **except** `lltf`/`lltf20`.
- ACK CSI is only admitted when it answers a frame the receiver just sent, at
  most one per frame; AP retransmissions of an already-measured frame are
  dropped (`@espectre docs/CSI.md:71-74`).

So if the RX sits at `csi_profile = ht20`, the measured samples are the **TX AP's
downlink frames** — which is precisely the direction the antenna substitution is
meant to control. 🟡 Consequence for the project: verify `csi_profile` in the
acceptance run, because a `lltf` profile would measure ACKs instead and change
what "TX antenna quality" means.

### 2.3 Capture quality gates the TX must not trip

- CSI is validated only for **2.4 GHz HT20**; HE20 and wider channels are
  rejected (`@espectre docs/CSI.md:104`, `docs/CSI.md:9-11`).
- Hardware-error frames are dropped before sensing: nonzero `rx_state`, plus on
  **C5/C6** a nonzero `rxend_state` or cleared `rx_channel_estimate_info_vld`
  (`@espectre docs/CSI.md:82-87`).
- Only 2.4 GHz is validated; 5 GHz detection quality is unmeasured, and the
  published C5 firmware uses band `auto` (`@espectre docs/CSI.md:79`).
- `wifi_raw` is unavailable on C6 and has an ACK-CSI defect there; on **C5 it
  works** (7,213/7,213 valid ACK estimates) (`@espectre docs/CSI.md:114-120`,
  `docs/adr/2026-08-23-standardize-managed-csi-traffic-sources.md:335`).

### 2.4 The setting that outlives a reflash (bites the NEXT project phase)

`traffic_generator_mode` is **NVS-persisted**; a saved value outranks the
Kconfig default on every boot and `idf.py flash` does not erase the `nvs`
partition. `persist_runtime_overrides` covers `traffic_generator_mode`,
`motion_on_hits`/`motion_off_hits` and the detector selection
(`@espectre docs/SDK.md:285`). This is why `rt-wireless-sensing` removed the
unconditional PATCH and made the capture path read-only.

🔴 **Direct consequence for this project:** the RX under the TX AP must be
switched to `external` **once, explicitly**, and that switch is a separate,
operator-initiated step — the TX firmware must not patch the RX, and the TX plan
must not assume the RX is in external mode because it "always was".

### 2.5 PPS on the RX side is a build setting, not a runtime one

`csi_target_pps` is not in the PATCH-able subset (`@espectre docs/API.md:219-231`).
`PATCH /sensing` accepts only `enabled`, `detector`, `threshold`,
`motion_on_hits`+`motion_off_hits`, and `traffic_generator_mode`.

🔴 **Correction inside `PLAN.md` §5 step 4:** it writes
`-d '{"csi_traffic_mode":"external"}'`. That field name does not exist — the
PATCH field is **`traffic_generator_mode`** (`@espectre docs/API.md:230`). Also
missing there: the endpoint requires `Origin: https://test.espectre.dev` (else
`403 Origin required`) on port `62587`, both documented in
`rt-wireless-sensing/docs_EN/device.md` and `PLAN.md` §11.

### 2.6 Ordering constraints when both ends are ours

- Before `GET /csi` opens, sensing must be running; with external traffic the
  host generator must already be sending (`@espectre docs/API.md:315`).
- While the `/csi` session is open, a second `/csi` request **and any sensing,
  Wi-Fi or OTA change** return `409` (`@espectre docs/API.md:315`). An HTTP
  control surface on the TX must therefore avoid driving the RX while a capture
  runs.
- No TX-side ACK of the UDP marker is required: the RX measures frames it
  receives, in either direction.

---

## 3. Verified facts about the ESPectre generator we are replacing

Read from `@espectre tools/ha_traffic_generator_addon/espectre_traffic_generator.py`
and `@espectre src/cpp/runtime/esp_idf/traffic_generator_service.cpp`.

| Property | ESPectre does | Source |
|---|---|---|
| Protocol | **UDP only** — 4-byte marker `👻` (`F0 9F 91 BB`), `DEFAULT port 5555` | `espectre_traffic_generator.py:113-118` |
| Targets | unicast `TARGETS` (IPv4 validated) or joined multicast `239.255.0.1` | `:110-116`, `docs/API.md:328` |
| DSCP | `46 << 2` in `IP_TOS`, best effort if it fails (non-fatal) | `:98`, `traffic_generator_service.cpp:44-46` |
| Pacing | fixed-phase deadline at `1/rate`, **no catch-up**: if the next deadline is < half a period away, re-base on the actual send time | `:67-77`, `:241-258` |
| Multi-target | one packet per target per tick, back to back | `:244-256` |
| Stats | packets sent, send errors, first error printed immediately | `:244-269` |
| Internal C++ ICMP | header **only** (8 bytes: type 8, id, seq, checksum); no payload; `internet_checksum()` identical in shape to the plan's `inet_csum()` | `traffic_generator_service.cpp:64-73`, `:140-158` |
| Internal DNS/TCP | length-prefixed queries on **one persistent, non-blocking** connection, `TCP_NODELAY`, reconnect backoff | ADR decision list, `docs/adr/2026-08-23-...:489` |

**The external Python tool sends nothing but the 4-byte marker.** `PLAN.md` §1.1
asks for exactly this check ("open `tools/espectre_traffic_generator.py` and
confirm") — it is now done: ✅ confirmed, and it means the TX's UDP mode is a
byte-for-byte reimplementation of the current desktop generator.

---

## 4. Cross-checks of `PLAN.md` (the review, condensed)

### 4.1 Confirmed correct

1. Unicast is mandatory for reliable HT20 CSI; broadcast/multicast downgrade to
   the basic rate (`@espectre docs/API.md:331`, `docs/CSI.md:57`). The plan's
   "always unicast to the RX IP" stands.
2. Disabling 802.11ax is required, not optional, for C5: on a C5 the RX pins
   `11b|11g|11n` and 20 MHz itself (`@espectre src/cpp/runtime/esp_idf/wifi_lifecycle.cpp:55-63`,
   `:152-166`), and HE20 is rejected. The plan's `WIFI_PROTOCOL_11B|G|N` pin on
   the AP side is the matching half.
3. `WIFI_BW20` (not `WIFI_BW_HT20`) is correct for ESP-IDF 6.x
   (`wifi_lifecycle.cpp:59`).
4. DSCP 46 matches both the host tool and the C++ generator.
5. "No catch-up bursts" is the documented rule everywhere
   (`@espectre docs/CHANGELOG.md:277`); the plan's "count, don't replay" and the
   Python tool's `next_send_deadline()` implement the same rule two ways.
6. `csi_target_pps` (RX) and `CONFIG_CSI_TX_PPS` (TX) must be equal and changed
   together, because the pps is not PATCH-able (§2.5).
7. `esp_ping`/`ping.h` removal in 6.0 → raw lwIP ICMP socket is the right call;
   ESPectre's own ICMP generator does the same (`traffic_generator_service.cpp:1-40`).
8. A-MPDU TX off is not a guess for CSI quality — ESPectre mandates it on the RX
   (`docs/SDK.md:118-119`); keeping it off on the TX removes an aggregation
   variable from the sensed link.

### 4.2 To add (not wrong, just missing)

| # | Gap in `PLAN.md` | What to add | Basis |
|---|---|---|---|
| A1 | Pacing phase is implemented as "coalesce, never replay" only | Also preserve the **phase**: re-base on the actual send time when the next deadline is < half a period away | `espectre_traffic_generator.py:67-77` |
| A2 | `csi_traffic_mode` used in the RX switch example | Use `traffic_generator_mode`; note `Origin` header and port 62587 | `docs/API.md:230` |
| A3 | RX-side prerequisites never stated | RX must be `external` **and** mode is NVS-persistent; verify with `GET /sensing` before capture | `docs/SDK.md:285` |
| A4 | No fixed TX rate specified | Pin the AP to a fixed PHY rate family (mirror `CONFIG_ESPECTRE_WIFI_TX_RATE_MBPS`, 6 Mbps OFDM default) so datasets are comparable | `docs/CSI.md:28-42` |
| A5 | Target-list membership not defined | Identify the RX by **MAC** (static or DHCP); `IP_EVENT_AP_STAIPASSIGNED` only fires for DHCP clients (already listed as a risk — promote it to a design rule) | plan §6, `docs/CHANGELOG.md` 3.0 |
| A6 | No acceptance gate on the CSI direction | Record `csi_profile`; require `ht20` so downlink TX frames are measured | `docs/CSI.md:60-76` |
| A7 | ICMP payload choice unexplained | Payload is optional for CSI; ESPectre's own echo has none, the plan uses 32 B — keep 32 B but say why (larger frames ⇒ more airtime ⇒ fewer overlaps), citing `docs/adr/...:335` (40 B data is valid, 28 B Null Data is not) | `traffic_generator_service.cpp:140-158` |
| A8 | `PLAN.md` proposes `idf.py set-target esp32c5` "or s3/c3/c6" | Say C5 only; every other target contradicts the antenna-uniformity goal | project premise |

### 4.3 To correct / retire

| # | Item | Correction |
|---|---|---|
| R1 | `PLAN.md` header says "written against the ESP-IDF 6.0 migration guide", and §1.2 lists 6.0 changes | ESPectre pins **5.5.3+**, "ESP-IDF 6.x is build-validated only" (`docs/CHANGELOG.md:19`). Pick one IDF and pin it in `sdkconfig.defaults`. |
| R2 | §1.1 "CSI is validated only for 2.4 GHz HT20 … Critical on C6/C5" | True, but the reason is sharper: the **RX** already pins b/g/n + BW20 on a C5, so the AP's job is to not offer AX/HT40 in the first place (`wifi_lifecycle.cpp:55-63`). |
| R3 | §6 "A-MPDU TX off — a guess" | Not a guess; see §4.1.8. |
| R4 | §2 "laptop → RX traffic relayed by the AP, not tested" | Untested stays true, but add the constraint: while `/csi` is open, no sensing/Wi-Fi change may hit the RX (`docs/API.md:315`), and the marker generator must be running **before** the stream opens (`docs/API.md:315`). |
| R5 | Status line "not compiled or flashed" | Still true; keep. But the `#if CONFIG_IDF_TARGET_ESP32C5` branch is the only one that matters — the `#else` path only matters if the chip is not a C5, which contradicts the goal. |
| R6 | `docs/CSI.md` was cited as `CSI.md:9-24` for markers | Markers are specified in `docs/API.md:324-331`; `CSI.md:57` only says "broadcast does not give reliable HT20 CSI; use unicast or multicast". |

### 4.4 Explicitly out of scope (confirmed by sources)

- Any change to the RX firmware or its build: `PLAN.md` scope is the TX only.
- `wifi_raw` as a TX-only source: it is an **RX** generator mode, needs the RX
  to be the transmitter and to capture ACKs, and it does not remove the AP
  (`@espectre docs/CSI.md:22`, plan §6). The plan's "alternative, not
  implemented" note is correct.
- Multicast as the primary source: the 3.x recommendation is multicast ping, but
  multicast leaves the AP at the basic rate (`docs/CSI.md:57`), so unicast stays
  right for a SoftAP.
- ESPectre doc contributions (`docs/ESpectre_sdk.md`) — ESPectre-side work, not
  this repo.

---

## 5. Target project shape (request: rt-wireless-sensing-style modules)

The request is to modularize like `rt-wireless-sensing`: **one source file per
module with one clear job**, plus a `docs_EN/` + `docs_VN/` pair per module and a
matching `Memory.md` convention. The dependency direction mirrors the Rust crate:
`main` composes, modules do not call each other sideways.

```
csi_tx_ap/
  CMakeLists.txt                  project-level, IDF boilerplate
  sdkconfig.defaults              C5 target, CSI-adjacent Wi-Fi defaults
  main/
    CMakeLists.txt                component registration
    Kconfig.projbuild             user-facing menus (one per module)
    main.c                        composition only: nvs -> wifi_ap -> gen
    tx_board.h                    board/target policy: C5 band + protocol pins
    wifi_ap.h / wifi_ap.c         SoftAP bring-up, target table (MAC -> IP)
    tx_gen.h / tx_gen.c           paced generator core: tick, phase, stats
    tx_frame.h / tx_frame.c       payload builders (ICMP echo, UDP marker)
    tx_stats.h / tx_stats.c       counters + integer-only logging
  docs_EN/{README,board,wifi_ap,tx_gen,tx_frame,tx_stats}.md
  docs_VN/{README,board,wifi_ap,tx_gen,tx_frame,tx_stats}.md
  Memory.md                       this file
```

Module boundaries and the one job each owns:

| Module | Owns | Does **not** own |
|---|---|---|
| `board` (`tx_board.*`) | chip policy: 2.4 GHz only, `b/g/n`, `WIFI_BW20`, optional A-MPDU/TX-power rules (`CONFIG_IDF_TARGET_ESP32C5`) | AP config, packets |
| `wifi_ap` | `esp_netif`/event loop/SoftAP, MAC allowlist, target table, `tx_ap_get_targets()` | pacing, packet bytes |
| `tx_gen` | `esp_timer` tick, phase-preserving deadline, "missed ticks are counted, not replayed", task priority | socket creation details, payload layout |
| `tx_frame` | the two payload builders + checksum, length rules | when to send |
| `tx_stats` | counters, rate math with integer only (Picolibc: no `%f`) | log cadence policy |

Suggested doc skeleton per module (mirroring `rt-wireless-sensing/docs_EN/*.md`):
source link → "what one run does" → public API table → config/Kconfig knobs →
failure modes → standalone check → cross-reference to `Memory.md` sections.
Vietnamese mirrors English one-to-one, same headings.

---

## 6. Open items (need hardware or a decision)

1. 🟡 **C5 band-mode API**: `esp_wifi_set_band_mode(WIFI_BAND_MODE_2G_ONLY)` +
   `esp_wifi_set_protocols`/`set_bandwidths` is the dual-band path ESPectre uses
   (`wifi_lifecycle.cpp:143-192`, dual-band gate at `wifi_band_helpers.h:18-24`),
   but nothing in either tree has been *compiled* for a C5 SoftAP. First build
   is still the gate.
2. 🔴 **Does the SoftAP actually offer HT to the RX?** Must observe
   `csi_profile = ht20` (A6) — this is the single check that decides whether the
   whole design produces the CSI it is meant to.
3. 🔴 **Empty-room comparison** of the TX-AP link against the current
   desktop-AP link: the amplitudes and thresholds will differ, so datasets
   recorded before and after are not interchangeable without re-baselining.
4. 🟡 **Station-to-station forwarding** (laptop → TX AP → RX HTTP) is still
   untested on C5/IDF 6.x; if it fails, the collector must join the RX directly
   or read the RX from the TX (follow-up §7 of `PLAN.md`).
5. 🟡 **Fixed TX rate policy** (A4): mirror ESPectre's `0 | 6 | 6.5 Mbps` choice
   as a Kconfig option, defaulting to 6 Mbps OFDM.
6. 🟡 **Which IDF** (R1): 5.5.x (validated by ESPectre) or 6.x (build-validated
   only). The plan's API list assumes 6.0 removals (`WIFI_BW20`, no `esp_ping.h`),
   which are also true on 5.5 for the items it relies on — confirm before pinning.

---

## 7. Progress log

**2026-11-30 — review + scaffold.** `PLAN.md` rewritten against §2–§4 (D1–D14,
module specs, acceptance gates). The tree in §5 exists as source: `main/`
(6 modules), `tools/` (host test), `docs_EN/` + `docs_VN/` (6 files each),
`README.md` (EN + VN). Nothing built with ESP-IDF yet.

Verified so far, by running it:

- `make -C tools host-test` → `tx_frame host test: all checks passed`. Covers the
  RFC 1071 checksum (payloads 0..56 re-checksum to zero, `0xFFFF` folded to `0`),
  the built frame's length/type/id/sequence/fill, the exact 4-byte marker, the
  too-small-buffer and `NULL` paths, and `tx_frame_is_our_reply()` with a 20- and
  a 24-byte IP header plus foreign-id, request, truncated and `NULL` negatives.

Two defects found by that test, both fixed in source rather than in the test:

1. `tx_frame_checksum()` returned `htons(~sum)` **and** `build_echo()` stored it
   byte-swapped, so the wire field was the checksum of a byte-swapped sum. The
   function now returns host order and only `build_echo()` swaps.
2. The test's own accumulator returned `0xFFFF` for a correct packet (0 in one's
   complement). Both the plan's §4.1 wording and the test now accept it.

Still open: §6 items 1–6. First hardware gate is the `proto=0x07` log (P1).

**2026-11-30 (b) — band audit + marker counter.** Answers recorded:

- **Band: strictly 2.4 GHz, and 5 GHz is unreachable, not merely unused.** Three
  independent pins in `main/tx_board.c`: `WIFI_BAND_MODE_2G_ONLY` (:30), an empty
  `.ghz_5g` protocol mask (:38), and no 5 GHz option reachable from the Kconfig
  channel range. No configuration path enables 5 GHz. Recorded as `PLAN.md` D15:
  adding it needs a band choice, a `11A|11N|11AC` 5 GHz mask (mirroring ESPectre's
  `WIFI_PROTOCOL_CSI_5G`, `wifi_lifecycle.cpp:62`), a channel-range split at 14,
  and a full dataset re-baseline, because only 2.4 GHz HT20 is validated
  (`@espectre docs/CSI.md:79`, `:9-11`).

- **`tools/udp_marker_count.py` added and tested** against a synthetic sender that
  implements the same fixed-phase rule as the firmware. Observed, not assumed:
  - 100 pps marker stream → `mean_pps 99.996`, `interval_mean_ms 10.0`,
    `interval_stdev_ms 0.07`, `max_gap_in_periods 1.03`, `within_tolerance True`;
  - interleaved 6-byte foreign payloads → counted as `wrong_payload`, never as
    valid, and the run still reports the correct valid rate;
  - a port already bound → exits `1` with the hint naming `espectre collect` and
    the HA add-on, because two marker sources in one capture cannot be separated.
  The tool also fixed the first-datagram misattribution bug: the "not the marker"
  note fired on a valid marker that followed a bad one, because the check read the
  post-record counter instead of the delta.

Marker counting covers UDP mode only; in ping mode the equivalent evidence is the
RX's `csi_occupancy` plus `csi_target_pps` (`docs_EN/marker_counter.md` test 2).

**2026-12-01 — P1 passed on hardware (flash + boot).** Built with ESP-IDF v6.1
(`riscv32-esp-elf-gcc 15.2.0`), flashed over `/dev/ttyACM0` (USB-Serial-JTAG),
hash verified. Boot log, verbatim after the ESC sequences:

```
I (1329) tx_board: TX rate: automatic
I (1333) tx_board: band=2g proto=0x07 bw=20MHz
I (1337) tx_ap: SoftAP 'csi-tx-ap' ch6 auth=WPA2-PSK max_sta=3
I (1343) gen: mode=udp-marker pps=100 period=10000 us dscp=46
I (1348) main: TX AP up; generator running (see 'gen:' lines)
```

`proto=0x07` = 11b|11g|11n, no `0x40` (11ax) bit → the R1 gate is closed: the C5
AP drops 802.11ax and keeps 2.4 GHz HT20. Stats tick with `targets=0 tx=0.0/s`
until a station joins, which is the expected idle state.

Two IDF-6.1 API defects were fixed to get here, both found only by running it:

1. **Call-order bug (fatal at boot).** `tx_board_apply_radio_policy()` ran
   *before* `esp_wifi_start()`, so `esp_wifi_set_band_mode()` returned
   `ESP_ERR_WIFI_NOT_STARTED` (0x3002 confirmed in
   `esp_wifi.h:1720`) and `ESP_ERROR_CHECK` reset the chip. Order is now
   `set_config → esp_wifi_start() → radio policy → power cap → TX rate → log`
   (`main/wifi_ap.c`, documented in `docs_EN|VN/wifi_ap.md` and `board.md`).
   ESPectre never hits this because it applies the same policy from the
   `WIFI_EVENT_STA_START` handler (`wifi_lifecycle.cpp:857-875`), i.e. after the
   driver is up; our AP-only firmware has no such event, so it calls the policy
   directly after start.
2. **Rate API.** `esp_wifi_internal_set_fix_rate` is gone in 6.1; replaced with
   `esp_wifi_config_80211_tx(WIFI_IF_AP, &wifi_tx_rate_config_t)`. Fixing the
   rate under `WIFI_BAND_MODE_2G_ONLY` is also why the *per-band* setters
   (`esp_wifi_set_protocols`/`set_bandwidths`) are used and the single-band ones
   are not: IDF documents the single-band forms as invalid in that band mode.

Also resolved: `IP_EVENT_AP_STAIPASSIGNED` → `IP_EVENT_ASSIGNED_IP_TO_CLIENT`
and `ip_event_ap_staipassigned_t` → `ip_event_assigned_ip_to_client_t` (renamed
in 6.1), and `CSI_TX_UDP_PORT` no longer `depends on CSI_TX_MODE_UDP` (it was
undefined in PING mode, so the module could not compile there). Both traffic
modes were rebuilt from a clean tree with zero warnings from `main/`.

Remaining for P2's measurement: the laptop has to join `csi-tx-ap`
(`changeme123`) so `CSI_TX_TARGET_MACS=c0:35:32:0c:80:c7` resolves to a lease,
then `python3 tools/udp_marker_count.py --bind 0.0.0.0 --expect-pps 100
--duration 30`. Pass = `mean_pps` within ±5 % and `max_gap_in_periods ≈ 1`.

**2026-12-04 — display feature scoped (`display-device` branch).** `PLAN.md`
rewritten as revision 4: everything already implemented (SoftAP, 5 GHz band
branch, marker generator, the four modules, tests 1–3) is dropped from the plan
and lives in `docs_EN/verify.md` / `docs_VN/verify.md` instead. The plan now
carries only the unimplemented status-display module, and states the branch
policy: `master` stays frozen, all display work goes on `display-device`, and
`CONFIG_CSI_TX_DISPLAY_ENABLE` defaults to `n` so the branch still behaves like
`master`.

**Display hardware — facts to not re-derive:**

| Fact | Value |
|---|---|
| I²C address | **`0x78`** (7-bit form `0x3C`) |
| Controller | **SH1106**, 128×64 — *not* SSD1306 |
| Library | [`mkfrey/u8g2-hal-esp-idf`](https://github.com/mkfrey/u8g2-hal-esp-idf) |
| Constructor family | `u8g2_..._sh1106_...` (an `_ssd1306_` constructor renders shifted/blank rows on this panel) |
| Candidate pins | `SDA=IO8`, `SCL=IO9` (fallback `IO5`/`IO6`) |
| Avoid | `IO0` (strapping/BOOT), `IO10`/`IO11` (UART TXD/RXD), `IO23`/`IO24` (flash/RGB), `IO28` (BOOT button) |

Timing consequence recorded in the plan: an SH1106 full frame is ~1 KiB over
I²C, so a 400 kHz write costs tens of milliseconds — the render task must never
run inside the generator task, and Test 3's 1.8 % slot loss is the number that
moves if it does.

**2026-12-04 (cont.) — Q7–Q10 closed in `PLAN.md` rev 5.** Display phase split
agreed as three gates: **(1) hello world**, **(2) real info**, **(3) cost
measurement** (re-run test 3 with the screen on/off; the 1.8 % slot loss must not
move).

Library facts verified by cloning `mkfrey/u8g2-hal-esp-idf` — these are the ones
that would cause hours of confusion:

| Fact | Where |
|---|---|
| **The library creates its own I²C bus** on `I2C_NUM_1`; no API accepts an existing handle | `src/u8g2_esp32_hal.c:146-173` |
| **Clock hard-coded to 50 kHz** (not 400 kHz) | `include/u8g2_esp32_hal.h:35` |
| V2 driver (`i2c_new_master_bus`) is automatic on IDF ≥ 5.2 | `include/u8g2_esp32_hal.h:15` |
| Address must be **pre-shifted**: `u8x8_SetI2CAddress(&u8g2.u8x8, 0x78)` for 7-bit `0x3C` | `README.md` |
| TX buffer is a **100-byte static array**; oversize logs an error and still overflows | `src/u8g2_esp32_hal.c:16-18,200-213` |
| `i2c_master_transmit` wrapped in **`ESP_ERROR_CHECK`** → missing panel **aborts** | `src/u8g2_esp32_hal.c:243` |
| Not in the component registry → vendor as a **submodule under `components/`** | `README.md` install steps |

So the module must probe `0x78` before handing control to u8g2 (else a board
without the screen fails to boot), and partial update is mandatory, not an
optimization: a full 1 KiB frame at 50 kHz is ~200 ms = 20 target periods.

Also settled: **the C5 has no second HP core.** The LP core runs only while the
HP core sleeps — no FreeRTOS, no heap, no `i2c_master` driver — so "run the
display on the other core" is not implementable (R17). 2 Hz is justified not by
"it is slow" but because 8 of 9 rows are boot constants; see `PLAN.md` §5.1.

## 8. Display bring-up results (branch `display-device`, 2026-12-05)

Phase 1 is done and verified on hardware; the full log is `docs_EN/verify.md`
Test 5. Facts worth keeping so they are not rediscovered:

| Fact | Detail |
|---|---|
| Panel | SH1106 128×64 at 7-bit `0x3C` / 8-bit `0x78`, SDA=IO8, SCL=IO9, 400 kHz |
| Driver | `esp-idf-lib/sh1106` `^1.0.0` from the registry, used unpatched (`column_offset = 2`) |
| Bus | Created by us on `I2C_NUM_0` — the C5 has **one** HP I2C controller |
| Font | 70 glyphs / 350 bytes; bit 7 of every column always clear |
| Absent panel | One `W (...) display: display absent` line, then radio starts normally (R18) |

**Two modules do not behave the same.** Module A clips controller pages 0 and 7:
on the hello frame its first and last text lines disappear, and the band self-test
shows `P0` cut at the top and `P7` half off the bottom. Module B shows all eight
bands correctly. The firmware is not at fault — the conclusion came from swapping
modules with **no reflash**, since `display_init()` runs on every boot.

**Consequence for future debugging:** if text is missing only at the extreme top
or bottom, suspect the module's glass window before the code. The page-band
self-test (`CONFIG_CSI_TX_DISPLAY_SELFTEST=y`) settles it in one boot.

**Known sdkconfig defect, not yet fixed:** the board reports 4 MB of flash
(`Detected size(4096k)`) but `sdkconfig` declares 2 MB, so the boot log warns that
the image header is smaller than the chip and the partition table is sized for the
smaller device. Harmless while the image is ~1 MB; fix before using the upper
2 MB.
