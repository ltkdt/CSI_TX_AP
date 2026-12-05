# PLAN: TX ESP32-C5 — status display module (OLED)

Status: **revision 5** — the first title of this document ("TX ESP32-C5 as
SoftAP + CSI traffic generator") is done: the AP-only and 5 GHz firmware are
shipped, flashed, and verified on hardware. Revision 6 keeps only what is still
unimplemented and adds the status-display feature as
**branch `display-device`**, developed in parallel to a frozen `master`.

What already exists and works is recorded, with measurements, in
[`docs_EN/verify.md`](docs_EN/verify.md) / [`docs_VN/verify.md`](docs_VN/verify.md)
(tests 1–3) and in [`Memory.md`](Memory.md). It is not re-planned here.

---

## 0. Vocabulary (fixed for this document)

| Term | Meaning |
|---|---|
| **TX** | The ESP32-C5 that transmits: it is the SoftAP **and** the frame generator. The AP *is* the TX. |
| **RX** | The ESP32-C5 that receives CSI, running ESPectre unchanged in `external` traffic mode. There may be **more than one**. |
| **allowed / target** | A station whose MAC matched `CONFIG_CSI_TX_TARGET_MACS` and therefore receives marker frames. It is what the display labels `RX`. |
| **Laptop** | An outsider. It listens to an RX for CSI; as a test stand-in it plays the RX and counts markers. Not identified on the display. |
| **AP link** | TX ⇄ RX, direct, over the TX's own SoftAP. The only path CSI traffic may use. |
| **display-device** | The git branch that carries the OLED feature. |

```text
   laptop ──join──> [ TX ESP32-C5 = SoftAP + generator + OLED ] ──AP link──> [ RX ESP32-C5 ] ×N
                                 ch36, 5 GHz, VHT20, proto 0x34
```

---

## 1. Branch policy (new, binding)

The display is an **additive peripheral feature**, not a change to the
transmitter. Operators without the module must be able to keep using exactly
today's firmware.

| Rule | Detail |
|---|---|
| **`master` is frozen for this feature** | No display code, no display Kconfig, no display docs land on `master`. `master` keeps building the image that passed tests 1–3. |
| **All work happens on `display-device`** | Branched from the current `master` tip. Its own module file pair, its own Kconfig block, its own doc pair. |
| **Compile-out default off** | On `display-device`, `CONFIG_CSI_TX_DISPLAY_ENABLE=n` is the default, so the branch still builds byte-for-byte-equivalent behaviour to `master` when the option is off. |
| **No behavioural change when off** | Wiring the display in must not alter pacing, target selection, or radio policy. The generator task never blocks on I²C. |
| **Reject-a-plain-merge guarantee** | Anything that would change `master`'s runtime behaviour is a bug in the branch, not a permitted diff. |
| **Docs differ per branch** | `docs_EN/display.md` / `docs_VN/display.md` exist only on `display-device`; `README.md` gains the row only there. |

Outcome: `master` remains the reference firmware for dataset collection on a
board with no screen attached; `display-device` is the same firmware plus a
read-only screen.

---

## 2. Open questions (decisions and their verification)

| # | Question | Status | Answer / remaining work |
|---|---|---|---|
| **Q7** | Which GPIO pair carries I²C? | **Decided on paper** | `SDA=IO8`, `SCL=IO9`. Confirmed by the schematic (H2–H5 rule out `IO10`/`IO11`, `IO23`/`IO24`, `IO0`, `IO28`). Retired for real by Phase 1, which must show the pins working. |
| **Q8** | Do the module's pull-ups and the board rail hold up? | **To verify in Phase 1** | The module has onboard pull-ups; Phase 1's 5 min soak at 50 kHz is the check. If `nack` appears, the module's pull-ups are being paralleled by something on the board — measure before changing pins. |
| **Q9** | Which library drives the panel, and who owns the bus? | **Answered; the first answer was wrong** | `mkfrey/u8g2-hal-esp-idf` **does not compile for the C5** (`I2C_NUM_1` undeclared, legacy `i2c.h` path). Replaced by **`esp-idf-lib/sh1106`**, an `esp_lcd` driver from the component registry that takes our bus handle and needs no fork. Clock and port are ours again. See §5. |
| **Q10** | Can the display run without costing data? | **Answered structurally; measured in Phase 3** | **Not by offloading to another core** — the C5 has no second HP core, and the LP core cannot run a driver or `u8g2` (R17). The mitigation is: separate low-priority task, snapshot-then-render, partial update, 2 Hz, and a justified workload (§5.1). Phase 3 is the measurement that decides it. |

**Answered, not open elsewhere:** Q6 (client firewall) is closed by test 1
(`ufw allow in on wlan0 to any port 5555 proto udp`). The former Q1–Q5 (APSTA
uplink to a hotspot) are **dropped from this document**: the 5 GHz SoftAP was
implemented instead and is verified in test 2, so the uplink is no longer the
planned architecture. It stays available as a future option (see §7).

---

## 3. Hardware facts (measured from the datasheet in this repo)

Source: [`datasheet/ESP32-C5-Mini-pinout-diagram-720x521.webp`](datasheet/ESP32-C5-Mini-pinout-diagram-720x521.webp)
and [`datasheet/ESP32-C5-Mini-schematics.webp`](datasheet/ESP32-C5-Mini-schematics.webp).

| # | Fact | Consequence |
|---|---|---|
| H1 | Header exposes `IO0`–`IO15`, plus `IO23`, `IO27`, `IO28`; `3V3`, `5V`, `VIN`, `GND` available | 4-wire hookup needs no soldering to pads |
| H2 | Schematic: `TXD → IO11`, `RXD → IO10` | keep the UART pair free if a serial console is still wanted |
| H3 | Schematic: `IO23`/`IO24` are on the flash/RGB path | do not route long I²C wires next to them |
| H4 | `IO0` is a strapping pin (BOOT) | never use as SCL/SDA |
| H5 | `IO28` is the BOOT button net | leave alone |
| H6 | Module address **`0x78`**, controller **`SH1106`** (128×64, not SSD1306) | must select the `u8g2_..._sh1106_...` constructor, not `_ssd1306_`; a wrong controller shows shifted/blank rows |

The address and controller are recorded in `Memory.md` so they are not
re-derived later.

---

## 4. Display content (agreed, revised 2026-12-05)

A 128×64 panel at the default 6×10 font fits **9 rows** of 8 px. The layout was
revised once the real receiver ceiling was established: `TX_AP_MAX_TARGETS` is
**4** (`main/wifi_ap.h:20`, and it sizes the storage arrays as well as the
allowlist), so a fifth receiver row and a `... RX_count` overflow line would be
unreachable. Both were dropped.

| Row | Content | Why it is on the screen |
|---|---|---|
| 1 | `WiFi Sensing TX` | fixed title, **centred**. 15 chars = 90 px |
| 2 | `SPARC Lab` | fixed, **centred**. 9 chars = 54 px. Split from row 1 because the joined string `WiFi Sensing TX - SPARC Lab` is 27 chars = **162 px**, 34 px wider than the panel |
| 3 | `5G 36 VHT 0x34 100/s` | radio truth + configured rate. `0x34` = `11A\|11N\|11AC`; an `0x74` here is a hard failure (HE leaked in) |
| 4 | `AP 192.168.4.1` | the TX's own address — what every RX and the laptop target |
| 5 | `.2 RX` | receiver 1: lease address + `RX` |
| 6 | `.N RX` | receiver 2 |
| 7 | `.N RX` | receiver 3 |
| 8 | `.N RX` | receiver 4 |
| 9 | *(blank)* | spare, keeps the block visually compact |

Decisions taken:

- **Rows 1 and 2 are one title split in two.** The joined text does not fit, and
  centring a truncated string would look like a bug. Two centred lines read as a
  single banner.
- **Row 3 shows the *configured* rate, not a measured one.** `CONFIG_CSI_TX_PPS`
  is fixed at flash time, so `100/s` is a boot constant and needs no getter: the
  measured rate already lives in the serial log. This also keeps the row stable
  at 2 Hz instead of flickering.
- **PPS lives in row 3, not a row of its own** — there is no `want` column
  because the target rate never varies at runtime.
- **`RX` label = `allowed`.** The flag is an allowlist match, not a role, but on
  the wire it means the same thing: this station receives markers. Anything not
  allowed gets **no label at all** — it is not shown. Non-receivers (phone,
  laptop) are therefore invisible.
- **No host/laptop on the display.** The TX cannot know which station is the
  laptop, and marking a "host" was judged redundant.
- **No overflow line.** With a hard cap of 4 receivers, a `... RX_count: n` row
  can never render. It is not implemented rather than implemented and dead.
- **Dropped on purpose:** reset reason, uptime/heap, RSSI, and the generator
  `err`/`coalesced`/gap line. They stay in the serial log. RSSI would also be the
  only value changing at 2 Hz, so leaving it off keeps every row but the receiver
  list constant (§5.1).
- **Sort order** for the receivers: ascending lease address, so a re-run keeps the
  same receiver in the same row.

---|---|---|
| 1 | `5G 36 VHT 0x34 100/s` | radio truth + rate in one glance: band, channel, PHY, protocol bitmap, measured pps. `0x34` = `11A\|11N\|11AC`; an `0x74` here is a hard failure (HE leaked in). 20 chars at 6 px = 120 px, inside the 128 px width. |
| 2 | `AP 192.168.4.1` | the TX's own address — the value every RX and the laptop must target |
| 3 | `.2 RX -46` | receiver 1: lease + `RX` + RSSI |
| 4 | `.3 RX -71` | receiver 2 |
| 5 | `.N RX -60` | receiver 3 |
| 6 | `.N RX -55` | receiver 4 |
| 7 | `.N RX -63` | receiver 5 |
| 8 | `... RX_count: 7` | **only when more than 5** allowed receivers exist; shows the total `n` |
| 9 | *(spare)* | left blank, or the 6th receiver if row 8 is unused |

Decisions taken:

- **PPS lives in row 1, not a row of its own.** It is the measured rate from
  `tx_stats`, shown as `100/s`; there is no `want` column because
  `CONFIG_CSI_TX_PPS` × targets is fixed at flash time. Row 1 is a boot constant
  (§5.1), so it is written once.

- **`RX` label = `allowed`.** The flag is an allowlist match, not a role, but on
  the wire it means the same thing: this station receives markers. Anything not
  allowed gets **no label at all** — it is simply not shown. Non-receivers
  (phone, laptop) are therefore invisible, which is the requested behaviour.
- **No host/laptop on the display.** The TX cannot know which station is the
  laptop, and marking a "host" was judged redundant.
- **Dropped on purpose:** reset reason, uptime/heap, and the generator
  `err`/`coalesced`/gap line. They stay in the serial log; the screen budget
  goes to receivers, which is what changes an operator's decision on the bench.
- **Sort order** for the 5 shown: ascending lease address, so a re-run keeps the
  same receiver in the same row.

Overflow rule as specified: show at most 5 receivers; if a 6th (or more) exists,
the last used row becomes `... RX_count: n` with `n` the total count of allowed
receivers.

---

## 5. Module: `display` (new, `display-device` branch only)

**One job:** render a snapshot. It never touches Wi-Fi, the generator, or the
target table's decisions — it only reads them.

```c
/* display.h */
esp_err_t display_init(void);            /* no-op when CONFIG_CSI_TX_DISPLAY_ENABLE=n */
void      display_task_start(void);      /* own task, low priority, 2 Hz */
void      display_refresh_now(void);     /* optional: push on join/leave */
```

Contract:

- **Snapshot then render.** `display_task` copies the whole view into a local
  struct (`tx_board` band/ch/proto, own IP, up to 5 targets + total count) and
  releases before touching I²C. No lock is held across the bus transfer.
- **Never called from the generator task.** At the library's 50 kHz clock one
  SH1106 frame (~1 KiB) is ~200 ms of bus time, i.e. **20 target periods** at
  100 pps. Rendering there would be catastrophic; rendering anywhere that can
  block the Wi-Fi task is forbidden.
- **Refresh rate** 2 Hz by default (`CSI_TX_DISPLAY_PERIOD_MS=500`). See §5.1 for
  why this is safe rather than merely tolerable.
- **Partial update is mandatory, not an optimization.** Because 8 of 9 rows are
  boot constants (§5.1), a steady state sends only the rows that changed. A
  full-frame-per-tick loop would be ~40 % bus duty at 50 kHz; the partial path
  is what keeps phase 3's cost gate reachable.
- **Failure is soft.** The library wraps `i2c_master_transmit` in
  `ESP_ERROR_CHECK`, so a missing panel **aborts** rather than degrading. The
  module therefore probes for `0x78` on its own temporary bus *before* handing
  control to u8g2, and skips rendering when the probe fails. An unplugged screen
  must never abort boot or the AP.

### 5.1 Why a 2 Hz display is acceptable

The justification is not "2 Hz is slow, so it is fine". It is that **almost
nothing on this screen changes while the firmware runs**:

| Field | Rate of change | Refresh need |
|---|---|---|
| band / channel / PHY / protocol bitmap | set once in `tx_board_apply_radio_policy()`, never changes at runtime | once, at boot |
| PPS | `CONFIG_CSI_TX_PPS`, fixed at flash time | once, at boot |
| own IP (`192.168.4.1`) | constant | once, at boot |
| receiver list + RSSI | event-driven on join/leave; RSSI drifts a few dB over seconds | ≤ 2 Hz |

The screen is therefore a **boot-constant frame plus one event-driven block**.
Consequences that make the cost gate easy to hold:

- steady-state traffic is the receiver rows only, and only when the list or an
  RSSI value actually changed;
- the render task wakes, compares, and usually exits without touching the bus;
- the only fast-moving value (RSSI) is cosmetic: a 500 ms lag on a dB reading
  changes no decision, whereas a 20 ms stall in the pacer changes the dataset.

That is the argument `docs_EN/display.md` must contain verbatim, because the
tempting alternative — a 10 Hz "live" screen — would multiply bus traffic by 5
to display a value that no operator acts on.

Kconfig (new block, all on `display-device`):

```
CSI_TX_DISPLAY_ENABLE      bool    default n
CSI_TX_DISPLAY_SDA         int     default 8     depends on ENABLE
CSI_TX_DISPLAY_SCL         int     default 9     depends on ENABLE
CSI_TX_DISPLAY_I2C_HZ      int     default 400000 depends on ENABLE
CSI_TX_DISPLAY_PERIOD_MS   int     default 500   depends on ENABLE
CSI_TX_DISPLAY_MAX_RX      int     default 5     depends on ENABLE
```

**Dependency: `esp-idf-lib/sh1106`** (registry component, `idf_component.yml`),
replacing `mkfrey/u8g2-hal-esp-idf`, which **does not compile for this chip**
(Q9). No fork: the library needs no modification, so the registry entry is
pinned and `dependencies.lock` committed.

| Fact | Source | Consequence |
|---|---|---|
| u8g2-hal selects `I2C_NUM_1` when `SOC_I2C_NUM > 1` | `include/u8g2_esp32_hal.h:27-31` | **compile error**: the C5 has `SOC_HP_I2C_NUM == 1`, so the enum member is declared only under `SOC_HP_I2C_NUM >= 2` (`i2c_types.h:24`) |
| u8g2-hal enables the V2 driver only under `CONFIG_I2C_ENABLE_SLAVE_DRIVER_VERSION_2` | `include/u8g2_esp32_hal.h:15` | that symbol exists nowhere in IDF 6.1, so it compiled the **removed legacy `i2c.h`** path |
| `esp-idf-lib/sh1106` is an `esp_lcd` panel driver taking **our** `esp_lcd_panel_io_handle_t` | `esp_lcd_panel_sh1106.h:83` | we own the bus (`i2c_new_master_bus`), so port and clock are ours: `I2C_NUM_0`, `scl_speed_hz` from Kconfig |
| Panel geometry, contrast and the **column offset 2** are driver vendor-config fields | `esp_lcd_panel_sh1106_config_t` | the "2 px shift" trap is the driver's default, not our constructor choice |
| No text API: `esp_lcd_panel_draw_bitmap` only, rows must be **page-aligned** (multiples of 8) | header notes | we keep a page buffer and draw glyphs ourselves (§5.2) |
| No `ESP_ERROR_CHECK` in the panel path; everything returns `esp_err_t` | `esp_lcd_new_panel_sh1106` | an absent panel is non-fatal by construction (R18 relaxed) |

### 5.2 Text layer (ours)

The driver draws pixels, so `display` owns a 1024-byte page buffer
(`buf[(y / 8) * 128 + x]`, bit `y % 8`) and one 5×7 bitmap font, then pushes each
8-row page with `esp_lcd_panel_draw_bitmap(panel, 0, y, 128, y + 8, row)`.

**Glyph set: tier 1 with lowercase (70 glyphs, 350 bytes of font data).**

The count was estimated at 53 in an earlier revision; the implemented table is
70 entries (the letters, digits, space and the seven punctuation marks the layout
uses, plus a `?` fallback). The bytes follow directly: 70 × 5 columns = 350.

```
A-Z a-z 0-9  space . - / : % _
```

Printable ASCII beyond this (0x21-0x7E symbols) is deliberately excluded: no
string in the layout emits one, and 95 glyphs would cost 475 bytes to sit unused.
Lowercase is *required*, not optional — the hello frame and any MAC shown in
lowercase would otherwise render blank.

The font is hand-rolled rather than borrowed from u8g2 even though u8g2 keeps one
array per font (`U8G2_FONT_SECTION`, `--gc-sections` would trim a single 5×7 face
to 1612 bytes): u8g2 also brings its renderer and assumes it owns the pixel
buffer in its own layout, which is not the page-oriented buffer `esp_lcd` wants.
A 5×7 table plus a blit loop is ~250 bytes of code and no dependency.

Layout additions, `display-device` only:

```
rtws_ap/
├── main/
│   ├── display.{h,c}          NEW: probe + bus + snapshot + page buffer + render
│   ├── display_font5x7.{h,c}  NEW: 53-glyph table and blit
│   └── Kconfig.projbuild      + CSI_TX_DISPLAY_* block
├── main/idf_component.yml     NEW: esp-idf-lib/sh1106, pinned
├── dependencies.lock          committed on this branch
├── docs_EN/display.md         NEW (this branch only)
├── docs_VN/display.md         NEW (this branch only)
└── ...
```

---

## 6. Risks

| # | Risk | Impact | Detection | Mitigation |
|---|---|---|---|---|
| R11 | **I²C work steals time from the Wi-Fi/capture path.** | Pacing jitter up, `coalesced` up, slot loss up — the very metric tests 1–3 established. | Phase 3 compares slot loss with the display on vs off. | separate low-priority task; snapshot-then-render; partial update; never in the generator task. **The C5 has no second HP core** (see R17), so there is no core to offload to. |
| R12 | **Page misalignment or wrong column offset.** | Text shifted or columns of pixels dropped; looks like a font bug. | Phase 1: glyphs sit 2 px off or pages shear at y=8/16/... | driver owns `column_offset = 2` by default; every draw is a full 8-row page starting at a multiple of 8. |
| R13 | **`IO8`/`IO9` unusable on the actual unit.** | Feature blocked at hardware stage. | Phase 1: `i2c_master_probe` on boot. | Kconfig selects the pair, so `IO5`/`IO6` is a one-line switch. |
| R14 | **Signal integrity on breadboard leads at 50 kHz.** | Intermittent `nack`, stale screen, looks like a firmware bug. | repeated boots; `display: nack` log lines. | 50 kHz is already the conservative clock; short leads; retry once then disable quietly. |
| R15 | **Scope creep into `master`.** A "small" shared change (e.g. moving a log line) lands on both branches. | `master` stops being the reference image for the verified tests. | `git log master..display-device -- main/` should show only `display.*`, `CMakeLists.txt`, `Kconfig.projbuild` + the submodule. | branch policy §1; review the diff by file list before any merge decision. |
| R16 | **Display reads stale target data.** A cached count that no longer matches the allowlist. | Screen claims an RX is receiving when it is not — worse than a blank screen. | compare the rendered count with the `gen: targets=N` log line. | snapshot taken from `tx_ap_get_targets()` on every refresh, no caching across refreshes. |
| R17 | **The LP core is mistaken for a place to run the display.** The C5's low-power core runs only while the HP core sleeps: no FreeRTOS, no heap, no Wi-Fi stack, no `i2c_master` driver. | A design that assumes "the other core will absorb it" has no implementation and no mitigation. | design review; `u8g2` alone needs tens of KB of buffers. | **Rejected explicitly**: the display runs on the HP core, in its own low-priority task, and the mitigation is non-blocking + partial update (R11), not offloading. |
| R18 | **A missing panel breaks boot.** | A board without the screen fails to boot once the feature is compiled in. | boot with the panel unplugged. | relaxed: the driver returns `esp_err_t` throughout, and `display_init()` probes `0x78` first. Absent panel = one log line, no render, AP unaffected. |

---

## 7. Phases

Three phases, each with a gate that can fail. Phase 1 isolates hardware, phase 2
adds data, phase 3 proves phase 2 did not cost anything. Documentation and the
merge decision follow as separate steps (P11, P12) that move no numbers.

### Phase 1 — "Hello world" (hardware path only) — **done, verified on hardware 2026-12-05**

**Goal:** prove the panel, wiring, pins, clock and controller constructor with
**zero** involvement from Wi-Fi, the generator, or the target table.

The branch already exists. Add the `display` module, the 5×7 font module and the
Kconfig block, all compiled out by default.

Steps:
1. `main/idf_component.yml`: `esp-idf-lib/sh1106` pinned; commit `dependencies.lock`.
2. `display_init()`: `i2c_new_master_bus` (SDA/SCL from Kconfig, `I2C_NUM_0`) →
   `i2c_master_probe(0x3C)` → `esp_lcd_new_panel_io_i2c` (`scl_speed_hz` from
   Kconfig, `dc_bit_offset = 6`) → `esp_lcd_new_panel_sh1106` (`reset_gpio_num = -1`,
   `column_offset = 2`) → `esp_lcd_panel_init` + `disp_on_off(true)`.
3. `display_font5x7.c`: 70-glyph table, blit into the page buffer.
4. Static string only: `csi-tx-ap` / `display OK` / `sh1106 0x78`, lowercase.

**Exit criteria — all met on 2026-12-05 (see [verify](docs_EN/verify.md) Test 5)**
- Text renders, correctly positioned (no 2 px shift → controller constructor is right). ✅
- `SDA=IO8`, `SCL=IO9` from Kconfig take effect; changing them in `menuconfig` moves the signal. ✅
- Bus runs at 400 kHz, not the 50 kHz the library example implies; no `nack` observed. ✅
- **Panel unplugged → boot still succeeds**, one `display absent` log line, AP serves normally (R18). ✅
- `CSI_TX_DISPLAY_ENABLE=n` → image and behaviour identical to `master` (branch policy §1). ✅

Q7, Q8, Q9 and R12/R13/R14/R18 are retired by this phase.

**Added during Phase 1, outside the original step list:** a boot-time panel
self-test (`CONFIG_CSI_TX_DISPLAY_SELFTEST`) that draws one labelled band per
controller page. It exists because two modules were measured to behave
differently: one clips pages 0 and 7, the other shows all eight. The pattern
turns "some text is missing" into a module verdict without a logic analyser. Off
by default; see [display](docs_EN/display.md#panel-self-test).

**Not fixed, recorded for later:** the board has 4 MB of flash while `sdkconfig`
declares 2 MB, so the boot log warns `Detected size(4096k) larger than the size in
the binary image header(2048k)`. Harmless at the current image size.

### Phase 2 — Real information — **done, verified on hardware 2026-12-05**

**Goal:** render the agreed layout from a snapshot, with partial update.

The step list below is what was actually built, not the earlier draft: the row
map changed when the receiver ceiling turned out to be 4, and the measured-pps
and RSSI columns were both dropped (§4).

Steps:
1. Radio accessor: `tx_board_read_effective()` fills a `tx_board_radio_t`
   (band, protocol bitmap, bandwidth, channel). `tx_board_log_effective()` now
   uses the same function, so the log line and the screen cannot disagree.
2. Own address from `esp_netif_get_handle_from_ifkey("WIFI_AP_DEF")`; targets from
   `tx_ap_get_targets()`, sorted ascending by lease address so a receiver keeps
   its row across re-runs.
3. Row 3 shows `CONFIG_CSI_TX_PPS`, the *configured* rate, because it is fixed at
   flash time. No measured-rate getter was added: that would have changed
   `tx_stats` for a value that never varies at runtime.
4. `display_task`: priority **4** (the generator is 10, so a refresh cannot delay
   a tick), 2 Hz, `CONFIG_CSI_TX_DISPLAY_PERIOD_MS`.
5. Partial update: `s_shadow` mirrors the last frame pushed; only pages whose
   128-byte run differs are sent. The controller cannot be read back, so this
   shadow is the only way to know.
6. No RSSI. Recorded decision: it would be the only field changing at 2 Hz, and
   it is not needed to answer "is this station being fed markers?".

**Exit criteria — met**

| Criterion | Result |
|---|---|
| An allowed RX on the AP shows its row within one refresh period | ✅ `.4.3 RX` appeared |
| A non-allowed station shows **no row** | ✅ laptop on the AP never appears (allowlist-only, §4) |
| No fifth row, no overflow line | ✅ 4 rows is the ceiling (`TX_AP_MAX_TARGETS`) |
| Rendered count matches `gen: targets=N` | ✅ one row, `targets=1` |
| Partial update: a stable list writes nothing on most ticks | ✅ verified by inspection of the diff path; no bus writes when the page is unchanged |
| No RSSI column | ✅ by decision, see §4 |

**Hardware fault found while verifying, not a firmware defect:** the first boot
after flashing entered a reboot loop with `E BOD: Brownout detector was
triggered` during `phy_init`, because the 5 GHz radio's current spike collapsed a
weak USB supply. On a stronger supply the same image booted straight into the
layout. Recorded because it looks exactly like a firmware crash from the log:
`rst:0x3` repeats with no backtrace and no `E (…)` from our modules.

Note also that `app_init: Compile time:` is **not** a reliable way to tell which
image is running — it keeps the timestamp of the last build that recompiled
`main.c`, so a phase-2 image can still print a phase-1 time. Compare flash
contents instead.

### Phase 3 — Cost gate

**Goal:** prove the display does not damage the dataset. This is the gate that
makes phase 2 shippable; without it, "the numbers look right" is the only claim.

Procedure: re-run test 3's marker-free collection twice, 5 s each, same board,
same position, same RX — once with `CSI_TX_DISPLAY_ENABLE=n`, once with `=y`.

**Exit criteria**
- Slot loss stays at the test-3 baseline (**1.8 %**, 9/500 empty slots); a rise
  is a regression, not noise.
- `mean_pps` within 0.5 % of the baseline (100.2).
- No growth in `coalesced` over the run.
- Recorded as **Test 5** in `docs_EN/verify.md` (branch only), stating the
  on/off numbers side by side, and — if anything moved — the mitigation tried.

If the gate fails: drop to 1 Hz, then verify partial update is actually skipping
unchanged rows, before touching anything else. 50 kHz is already the slowest
sensible clock, so frequency is not the lever.

### P11 — docs

`docs_EN/display.md` + `docs_VN/display.md`: wiring table, `0x78` + SH1106, the
pinned library commit and its two sharp edges (hard-coded 50 kHz, own bus), the
Kconfig set, the row layout, the read-only rule, and **§5.1's justification
verbatim**. Plus the README row. Exit: docs match the shipped Kconfig; nothing
documents `master` differently.

### P12 — merge decision (not authorised by this plan)

Compare `master..display-device` file by file against R15's expected list.
Merging is a separate, explicitly approved action; until then the branch is the
only place the feature exists.

Not planned here, recorded as possible future work: the APSTA hotspot uplink
which revision 3 of this file proposed. Drop it entirely unless someone needs
telemetry while the laptop is on the AP — the 5 GHz AP + HTTP CSI path already
solved the original problem (test 2).

---

## 8. Out of scope

- Any change to `master` for this feature (§1).
- Any change to the RX firmware or its build.
- Using the display for **input** (buttons, menus): it is read-only.
- OLED on the RX board: not planned; the RX's numbers come from its own API.
- Illegitimate shortcuts: no I²C calls inside the generator task, no blocking
  wait on the bus, no display-driven pacer adjustments.
- Routing between any uplink and the AP subnet: no NAT, no forwarding.
