# PLAN: TX ESP32-C5 as SoftAP + CSI traffic generator

Status: **revision 3** — APSTA uplink (management only) added as the target
architecture. Revisions 1–2 (SoftAP-only) are still the shipped firmware: the
`csi_tx_ap` image on the board today is AP-only and passes P1's radio gate.
Details and citations for everything taken from another tree live in
[`Memory.md`](Memory.md).

## 0. Vocabulary (fixed for this document)

| Term | Meaning |
|---|---|
| **TX** | The ESP32-C5 that transmits: it is the SoftAP **and** the frame generator. The AP *is* the TX. |
| **RX** | The ESP32-C5 that receives CSI, running ESPectre unchanged in `external` traffic mode. |
| **Hotspot** | A *separate*, external Wi-Fi network (phone or another router). The TX may join it as a station. Never a CSI path. |
| **Laptop** | An outsider. Normally it only listens to the RX for CSI data. As a test stand-in it plays the RX: it counts markers sent by the TX. |
| **AP link** | TX ⇄ RX, direct, over the TX's own SoftAP. The **only** path CSI traffic may use. |
| **Uplink** | TX ⇄ hotspot, station side. Carries management/telemetry only. |

```text
                 hotspot (5 GHz, external)          <- uplink: mgmt only, never CSI
                        │
                   [ STA side ]
                        │
   laptop ──join──> [ TX ESP32-C5 = SoftAP + generator ] ──AP link──> [ RX ESP32-C5 ]
     (outsider)              ch N, 2.4 GHz, HT20, 11b/g/n             ESPectre, external mode
```

The intent, restated because it is easy to lose: **CSI traffic must not traverse
a router.** The uplink exists so the operator stops losing their shell when the
laptop joins the AP; it must never become the container for marker packets.

---

## 1. Open questions

These block or shape the implementation. Nothing below should be coded past
question Q1 until it is answered.

| # | Question | Why it blocks | Candidate answers |
|---|---|---|---|
| **Q1** | **How can a 5 GHz uplink coexist with the 2.4 GHz AP?** The requirement is: hotspot is 5 GHz-only, AP must stay 2.4 GHz (the RX pins `11b\|11g\|11n` + HT20, F3/F4). IDF 6.1 exposes `WIFI_BAND_MODE_AUTO` ("can operate on both the 2.4GHz and 5GHz channels", `esp_wifi.h:1710`) and `esp_wifi_set_band()` explicitly says *"It is recommended not to use this API. If you want to change the current band, you can use `esp_wifi_set_channel` instead"* (`esp_wifi.h:1681`). | Everything about the design depends on whether two bands can be live at once on one radio. If they cannot, APSTA to a 5 GHz hotspot is impossible and the whole uplink idea needs a different carrier. | **A.** One radio, time-multiplexed: AP on 2.4 ch N, STA on 5 GHz — AP beacons pause while the STA is on the other band. **B.** True dual-band concurrent (unlikely on a single 1×1 radio; needs bench proof). **C.** Not possible → uplink must be 2.4 GHz, hotspot must be replaced. **D.** Not possible → drop the uplink, go back to AP-only. |
| **Q2** | Does `esp_wifi_set_channel()` move **both** interfaces or only the caller's? Header attention 4 forbids calling it while STA is connecting or the AP has stations — which is the exact state we need it in. | Decides whether the AP can be pinned to ch N while the STA rides 5 GHz, or whether the AP silently follows the STA. | bench test: AP ch6 + STA join 5 GHz hotspot, then `esp_wifi_get_channel()` and `esp_wifi_get_band()`, and watch whether the RX stays associated. |
| **Q3** | What actually happens to the AP link while the STA dwells off-channel? | If RX association drops per dwell, CSI has periodic holes → dataset damage, mission failure. | measure: marker stream to the laptop while the uplink is active; count gaps and re-associations. |
| **Q4** | Does a 5 GHz uplink force the *protocol* set to change? `WIFI_BAND_MODE_AUTO` forbids `esp_wifi_set_protocol`/`get_protocol` and requires the per-band forms (`esp_wifi.h:725-726`, `:746-747`). | If AUTO is the only way to get both bands, the current `set_protocols(WIFI_IF_AP, …)` call may need to become a dual-band mask, and the 2.4 GHz side must stay exactly `11B\|11G\|11N` with **no** `0x40`. | keep `WIFI_IF_AP` pinned via per-band setters; verify the read-back still shows `proto=0x07` on 2.4 GHz. |
| **Q5** | Is the hotspot's band/channel stable, or does it roam between channels? | A moving uplink channel makes any dwell measurement meaningless and could drag the AP with it. | record the hotspot's channel across a session; refuse the uplink if it is not pinable. |
| **Q6** | **Answered.** The laptop-as-RX test needs a `192.168.4.x` lease from the TX's own AP, and the client firewall must allow udp/5555. | Was blocking: two runs failed on the lease, and a later one on the client firewall (F17) — not on the generator. | Resolved by test 1: join `csi-tx-ap`, keep it pinned for the whole window, and `ufw allow in on wlan0 to any port 5555 proto udp`. See [`docs_EN/verify.md`](docs_EN/verify.md). |

---

## 2. Risks

Ordered by how badly they would corrupt a dataset, not by likelihood.

| # | Risk | Impact | Detection | Mitigation |
|---|---|---|---|---|
| R1 | **The uplink becomes a CSI path.** Working code beats intent: if the target table is filled from the STA lease, markers flow TX → router → laptop. | Total loss of dataset uniformity — the exact thing this project exists to prevent. | `tx_gen` logs a target whose IP is off the AP subnet. | Hard guard in `tx_gen`: any destination not on the AP netif's subnet is dropped and counted `offnet`. Never a silent send. |
| R2 | **AP link holes while the STA dwells off-band** (Q3). | Periodic CSI dropouts, invisible in aggregate counters. | marker stream gap histogram while the uplink is up vs. down. | If dwells are real: pin the STA to a long beacon/listen interval, or move telemetry to serial, or fall back to AP-only. |
| R3 | **Band mode change silently breaks the AX pin.** `WIFI_BAND_MODE_AUTO` is required for both bands; the AX bit could slip back in on the 2.4 GHz side. | RX associates as HE, ESPectre rejects every sample (F3). | boot log `proto` must stay `0x07`; `0x40` is fatal by design. | keep the existing read-back gate; extend it to assert the 2.4 GHz half specifically. |
| R4 | **One radio, one timing budget.** Beacon timer, DTIM, DHCP client, and the 100 pps generator all share one MAC/PHY. | Pacing jitter and `coalesced` counts rise; `max_gap_in_periods` degrades. | `gen:` stats + `marker_count.log` interval stats. | keep the fixed-phase pacer; treat any `max_gap_in_periods > 1.5` as a regression, hard gate before P3. |
| R5 | **Interface identity ambiguity.** Two default netifs (`WIFI_AP_DEF`, `WIFI_STA_DEF`); `esp_netif_get_handle_from_ifkey` returns the wrong one if creation order changes. | Targets and uplink swap roles — same failure as R1 with no log line. | log every netif handle + ifkey + address at boot. | create AP netif first, capture both handles explicitly, never re-derive them. |
| R6 | **Route table surprise.** A default route appearing via STA can change source-address selection for replies. | Asymmetric paths, confusing RSSI. | `netif` logging of the default route owner. | CSI sends are on-link by construction (netmask check), so the default route is never consulted for them. |
| R7 | **Address collision.** Hotspot hands out `192.168.4.x`, same as the AP pool. | Two interfaces with overlapping subnets → lwIP picks one at random. | boot-time overlap check. | refuse to start the uplink (log + AP-only) when the lease falls inside the AP pool. |
| R8 | **Power-save on the STA half** wakes the radio unpredictably and adds latency. | Jitter, and (worse) extra radio-on time stealing from the AP link. | jitter stats with `WIFI_PS_NONE` vs default. | force `WIFI_PS_NONE` on the STA interface, and document the cost. |
| R9 | **Uplink never associates** (hotspot off, wrong password, 5 GHz-only + band constraint from Q1). | Operator believes telemetry exists; silent. | explicit `uplink: state=…` log lines with reason codes. | retry with capped backoff; the AP **must** keep serving regardless — uplink failure is never fatal. |
| R10 | **Scope creep into RX changes.** Tempting to move the RX to 5 GHz to match the hotspot. | Breaks F3/F4 and invalidates every prior capture. | — | **Forbidden.** The RX stays on the TX's 2.4 GHz HT20 AP. Uplink band is the TX's problem alone. |

---

## 3. Verified basis

| # | Fact | Source |
|---|---|---|
| F1 | `external` mode accepts **unicast ICMP Echo Requests** and 4-byte UDP markers on port 5555 | `@espectre docs/API.md:324-331` |
| F2 | `csi_target_pps` sets cadence in every mode and never enables/disables traffic | `@espectre docs/API.md:105`, `docs/SDK.md:270` |
| F3 | Only **2.4 GHz HT20** CSI is validated; HE20 and wider are rejected | `@espectre docs/CSI.md:9-11`, `:104` |
| F4 | On a C5 the RX already pins `11b\|11g\|11n` + 20 MHz; HE stays disabled | `@espectre .../wifi_lifecycle.cpp:55-63`, `:152-166` |
| F5 | `traffic_generator_mode` is NVS-persisted and outranks the Kconfig default | `@espectre docs/SDK.md:285` |
| F6 | `csi_target_pps` is **not** PATCH-able | `@espectre docs/API.md:219-231` |
| F7 | ESPectre's host generator is UDP-only, DSCP 46, fixed-phase pacing, no catch-up burst | `@espectre tools/ha_traffic_generator_addon/espectre_traffic_generator.py:67-77`, `:113-118` |
| F8 | ESPectre's internal ICMP generator sends an 8-byte header, no payload | `@espectre .../traffic_generator_service.cpp:140-158` |
| F9 | On C5, `ht20` capture measures the AP's downlink frames, not ACKs | `@espectre docs/CSI.md:60-76` |
| F10 | A `/csi` session rejects concurrent sensing/Wi-Fi changes with `409` | `@espectre docs/API.md:315` |
| F11 | The host generator's `next_send_deadline()` is the pacing rule the TX reimplements | `@espectre .../espectre_traffic_generator.py:67-77` |
| F12 | Band mode/band/channel are **global** driver state, not per-interface; `AUTO` = "can operate on both the 2.4GHz and 5GHz channels" | `esp_wifi.h:1706-1724`, `:1681-1691`, `:800-824` |
| F13 | Under `WIFI_BAND_MODE_AUTO`, the single-band protocol/bandwidth getters and setters return `ESP_ERR_NOT_SUPPORTED`; per-band forms are mandatory | `esp_wifi.h:725-726`, `:746-747`, `:767-768` |
| F14 | On this board, AP-only already boots clean: `band=2g proto=0x07 bw=20MHz`, `SoftAP 'csi-tx-ap' ch6` | observed, `Memory.md` §7 |
| F15 | The marker counter run failed because the laptop held a `10.136.x` lease, never an AP lease from the TX | `marker_count.log`, verified |
| F16 | With the laptop on the AP and `ufw` allowing udp/5555 in, the marker path verifies end to end: `mean_pps 99.997`, `2001/2001` valid | `docs_EN/verify.md` test 1 |
| F17 | The client's `ufw` `INPUT policy drop` silently ate every marker while `tcpdump` still showed them — `AF_PACKET` taps before netfilter | `docs_EN/verify.md` test 1, prerequisites |

---

## 4. Decisions

| # | Topic | Decision |
|---|---|---|
| D1 | Chip | **ESP32-C5 only.** No `esp32s3`/`c3`/`c6` path. |
| D2 | IDF | Pin one version (`v6.1` here) in `sdkconfig.defaults` and the README; record it in phase P1. |
| D3 | AP radio policy | 2.4 GHz only, `11B\|11G\|11N`, `WIFI_BW20`, fixed channel. Unchanged from rev 2 while Q1 is open. |
| D4 | Traffic type | ICMP echo (default) or UDP marker, unicast, to the RX's AP-side IP. Never multicast. |
| D5 | ICMP payload | 32 bytes of `0xA5`; Kconfig 0..56. |
| D6 | Pacing | Fixed phase via `esp_timer`; missed ticks are counted (`coalesced`) and never replayed. |
| D7 | Rate agreement | `CONFIG_CSI_TX_PPS` equals the RX's `csi_target_pps`; changed together. |
| D8 | DSCP | 46; `IP_TOS` failure is a warning. |
| D9 | Target identification | By MAC allowlist (`CONFIG_CSI_TX_TARGET_MACS`), from **AP-side DHCP leases only**. |
| D10 | TX rate | `auto` / `6` / `6.5`, via `esp_wifi_config_80211_tx` (IDF 6.1). |
| D11 | Stats | Integer math only; every `CSI_TX_STATS_PERIOD_S`. |
| D12 | No RX control | The TX never PATCHes the RX. |
| D13 | Module split | One job per file + `docs_EN`/`docs_VN` per module. New module `wifi_uplink` joins the set (D16). |
| D14 | Build artifacts | `build/`, `sdkconfig`, `sdkconfig.old` ignored. |
| D15 | 5 GHz on the **AP** | Out of scope. The RX validates only 2.4 GHz HT20 (F3), so the AP stays 2.4 GHz. |
| **D16** | **Uplink is management-only** | The TX may join a hotspot as a station, but that interface **never** appears in the target table and never carries marker traffic. Enforced in code (R1 guard), not by convention. |
| **D17** | **Uplink failure is never fatal** | The AP must start and serve even when the uplink cannot associate; retry with capped backoff (5 s → 60 s). |
| **D18** | **Pure-AP build must remain selectable** | `CSI_TX_UPLINK` off compiles the uplink out entirely, so the validated AP-only image stays buildable and flashable for dataset collection. |

---

## 5. Project layout

```
rtws_ap/
├── main/
│   ├── CMakeLists.txt
│   ├── Kconfig.projbuild          AP identity, radio, traffic, uplink (new)
│   ├── main.c                     compose only
│   ├── tx_board.{h,c}             chip guard + radio policy + TX rate
│   ├── wifi_ap.{h,c}              SoftAP + AP-side target table
│   ├── wifi_uplink.{h,c}          NEW: STA side to the hotspot, mgmt only
│   ├── tx_gen.{h,c}               pacing, sockets, offnet guard
│   ├── tx_frame.{h,c}             ICMP/UDP frame builders + checksum
│   └── tx_stats.{h,c}             counters, integer formatting
├── tools/
│   ├── udp_marker_count.py        marker counter (PASS/FAIL, --log)
│   └── host-test/                 checksum + frame property test
├── docs_EN/  docs_VN/             one file per module, both languages
├── PLAN.md  Memory.md  README.md
```

---

## 6. Modules

### 6.1 `tx_board` — chip and radio policy (existing, extended by Q1/Q4)

Owns every `CONFIG_IDF_TARGET_*` branch and every band/protocol question.

```c
bool      tx_board_is_supported(void);
esp_err_t tx_board_apply_radio_policy(void);  /* after esp_wifi_start() */
esp_err_t tx_board_apply_tx_rate(void);
void      tx_board_log_effective(void);
```

- Order: band mode → per-band protocols → per-band bandwidths → read back.
- `tx_board_log_effective()` must keep printing `band=… proto=0x07 bw=20MHz`,
  and after the uplink lands, also the STA-side band/channel, e.g.
  `uplink band=5g ch=36`.
- **Change once Q1 is answered:** if the uplink needs two live bands, the band
  mode becomes `WIFI_BAND_MODE_AUTO` and F13 makes the per-band forms
  mandatory; the 2.4 GHz half must still read back `0x07`.

### 6.2 `wifi_ap` — SoftAP and the AP-side target table (existing)

```c
esp_err_t tx_ap_start(void);
size_t    tx_ap_get_targets(tx_ap_target_t *out, size_t max);
size_t    tx_ap_target_count(void);
```

- Boot order is fixed and already proven (F14): netif → event loop → AP netif →
  `esp_wifi_init` → handlers → storage → **mode** → `set_config` →
  `esp_wifi_start()` → **radio policy** → power cap → TX rate → log.
- Mode becomes `WIFI_MODE_APSTA` when the uplink is compiled in (D16/D18).
- Target table is fed **only** by `IP_EVENT_ASSIGNED_IP_TO_CLIENT` from the AP
  netif. Uplink leases are explicitly ignored.

### 6.3 `wifi_uplink` — station side, management only (NEW)

**One job:** get the TX onto the hotspot and report whether it is there. It
never sends a CSI frame and never contributes a target.

```c
/* wifi_uplink.h */
esp_err_t wifi_uplink_start(void);        /* no-op when CONFIG_CSI_TX_UPLINK=n */
bool      wifi_uplink_connected(void);
bool      wifi_uplink_get_ip(esp_ip4_addr_t *out);
void      wifi_uplink_log_state(void);
```

Behaviour:
- `esp_netif_create_default_wifi_sta()` **after** the AP netif; store the
  handle, never re-derive it (R5).
- `esp_wifi_set_config(WIFI_IF_STA, …)` from `CSI_TX_UPLINK_SSID`/`_PASSWORD`;
  `WIFI_PS_NONE` on this interface (R8).
- `IP_EVENT_STA_GOT_IP` → log address + subnet; reject (log + stay AP-only)
  when the lease overlaps the AP pool (R7).
- `WIFI_EVENT_STA_DISCONNECTED` → backoff retry 5/10/20/40/60 s, never fatal
  (D17); log `uplink: reason=<code> retry in <n>s`.
- On start, log the constraint that will bite first: the hotspot's band and
  channel versus the AP's, so Q1's answer is visible in the boot log.

Kconfig (new):
```
CSI_TX_UPLINK            bool   "Join a hotspot as a station (management only)"
CSI_TX_UPLINK_SSID       string depends on CSI_TX_UPLINK, default ""
CSI_TX_UPLINK_PASSWORD   string depends on CSI_TX_UPLINK, default ""
CSI_TX_UPLINK_PS         choice none|min|max, default none (R8)
```

### 6.4 `tx_gen` — pacing and sockets (existing, one guard added)

- Pacing unchanged (D6, F11).
- **New (R1):** before `sendto`, require `target->ip` to be on the AP netif's
  subnet; otherwise increment `offnet`, log once per MAC, and skip.
- Stats line gains `offnet=` next to `coalesced=`.

### 6.5 `tx_frame`, 6.6 `tx_stats` — unchanged

---

## 7. Phases

**P1 — AP-only, hardware.** Exit: `band=2g proto=0x07 bw=20MHz`, AP accepts a
station. **Status: gate closed** (F14) — the last local run also passed.

**P2 — AP-link marker measurement.** Laptop joins `csi-tx-ap` as the RX stand-in
and counts markers. Exit: `mean_pps` within ±5 % of 100, `max_gap_in_periods ≈ 1`,
board shows `gen: targets=1 tx=100.0/s err=0`. **Status: rate PASS, phase open** —
measured `mean_pps 99.997`, `2001/2001` valid markers, but
`max_gap_in_periods 2.58` and `interval_stdev_ms 1.509`, so the average rate is
right and the phase is not. Full record: [`docs_EN/verify.md`](docs_EN/verify.md) test 1. Two
earlier attempts failed at the join step, not at the generator (F15); the run
before that was blocked by a client firewall, not by firmware.

**P3 — uplink bring-up, AP-only integrity held.** Implement `wifi_uplink`, build
with the uplink **off** and **on**, and prove the AP still passes P1 while the
uplink is live. Exit: `proto=0x07` unchanged with the uplink associated, and
`offnet=0`.

**P4 — Q1/Q2/Q3 bench answer.** Measured, not assumed: AP channel and band
before/during/after the uplink; whether the STA can sit on 5 GHz while the AP
serves 2.4 GHz; AP-link gap histogram with the uplink up versus down. Exit: a
one-page result in `Memory.md`, and Q1 closed with A/B/C/D.

**P5 — RX verification.** Steps with the real RX attached: `csi_profile = ht20`,
`csi_target_pps = CONFIG_CSI_TX_PPS`, and a capture whose record count matches
an AP-only baseline.

**P6 — collection-side check and docs pass.** A capture through the TX AP
decodes and renders like a capture through the desktop AP. All doc files
reviewed against the shipped Kconfig, both languages.

P1–P2 need one C5. P3–P4 need a hotspot whose channel is pinable. P5 needs both
C5s and a room.

---

## 8. Out of scope

- Any change to the RX firmware or its build.
- Pushing a mode change to the RX from the TX (D12).
- Moving the RX to 5 GHz to match the hotspot (R10).
- `wifi_raw` as a TX-side source: it is an RX generator mode and does not
  remove the AP.
- Multicast as a first-class mode: basic-rate transmission loses HT20 CSI.
- Any routing between the uplink and the AP subnet: no NAT, no forwarding, no
  bridging. If the two ever talk, the design has already failed (D16).
