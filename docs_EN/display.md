# `display` — status screen (SH1106 OLED over I2C)

Branch: **`display-device`** only. `master` does not contain this module.

## Purpose

Show the TX board's state on a 128×64 OLED without a serial console, so the box
can be checked while it is running on its own power supply in the middle of a
measurement.

The screen is **read-only**. It never decides to send, never changes radio
policy, and never blocks the generator: a missing or faulty panel is a warning,
not a failure.

## Hardware

| Item | Value |
|---|---|
| Controller | SH1106 (not SSD1306 — the register set differs) |
| Resolution | 128×64, monochrome |
| I2C address | `0x3C` 7-bit / `0x78` 8-bit |
| SDA | IO8 (`CONFIG_CSI_TX_DISPLAY_SDA`) |
| SCL | IO9 (`CONFIG_CSI_TX_DISPLAY_SCL`) |
| Clock | 400 kHz (`CONFIG_CSI_TX_DISPLAY_I2C_HZ`) |
| Reset | not connected (`reset_gpio_num = -1`) |

Both pins are free on the ESP32-C5-Mini header. Avoid IO0 (strapping),
IO10/IO11 (UART TXD/RXD), IO23/IO24 (flash/RGB) and IO28 (BOOT button).

The module pulls SDA/SCL up itself; `enable_internal_pullup` is left on as a
backstop and is not required.

## Modules

| File | One job |
|---|---|
| `main/display.c` | Own the I2C bus, bring the panel up, own the page buffer, push frames |
| `main/display_font5x7.c` | Turn one character into five columns of seven pixels |
| `main/i2c_scan.c` | Probe-only bus scan, used to prove wiring before the driver is enabled |

## Configuration

| Option | Default | Meaning |
|---|---|---|
| `CONFIG_CSI_TX_DISPLAY_ENABLE` | `n` | Build the driver and draw the boot frame |
| `CONFIG_CSI_TX_DISPLAY_PROBE_ONLY` | `n` | Build only the bus scan, no panel driver |
| `CONFIG_CSI_TX_DISPLAY_SELFTEST` | `n` | Draw the page-band self-test instead of the boot frame |
| `CONFIG_CSI_TX_DISPLAY_SDA` / `_SCL` | 8 / 9 | Bus pins |
| `CONFIG_CSI_TX_DISPLAY_I2C_HZ` | 400000 | Bus clock |
| `CONFIG_CSI_TX_DISPLAY_PERIOD_MS` | 500 | Refresh period (2 Hz) |
| `CONFIG_CSI_TX_DISPLAY_MAX_RX` | 5 | Receiver rows before the overflow line |

With `ENABLE=n` the whole module compiles to empty stubs, so this branch builds
and behaves exactly like `master` when no panel is fitted.

## Bring-up order

```
i2c_new_master_bus(I2C_NUM_0)
  → i2c_master_probe(0x3C)          → absent? log once, return, radio carries on
  → esp_lcd_new_panel_io_i2c        → dc_bit_offset = 6, control_phase_bytes = 1
  → esp_lcd_new_panel_sh1106        → height 64, contrast 128, column_offset 2
  → esp_lcd_panel_init
  → esp_lcd_panel_disp_on_off(true)
```

`column_offset = 2` is required: the controller has 132 column drivers against
128 visible pixels, so the visible window starts at controller column 2.

## Framebuffer layout

The buffer uses the controller's own memory format — one byte per column of
eight rows, bit 0 is the topmost row — so a flush is a straight copy with no
conversion.

```
s_fb[page * 128 + x]   bit y%8 = pixel at (x, page*8 + y%8)
```

The SH1106 cannot be read back, so the driver only accepts whole 8-row pages.
Text is therefore placed on page boundaries: a character cell is 6 px wide and
7 px tall, sitting inside one 8-row page.

## Font

Hand-rolled 5×7 table, **70 glyphs / 350 bytes**:

```
A-Z a-z 0-9  space . - / : % _
```

Anything else renders as `?`. Bit 7 of every column is always clear, so a
7-pixel glyph can never bleed into the next page.

Printable ASCII beyond this set is deliberately absent: no string the layout can
emit uses one, and all 95 glyphs would cost 275 more bytes to sit unused.

## Panel self-test

Some modules ship with a glass window shorter than 64 rows. The self-test makes
that visible in one boot: enable `CONFIG_CSI_TX_DISPLAY_SELFTEST` and the boot
frame becomes eight labelled bands, `P0`…`P7` top to bottom, each followed by a
bar whose **length** (`4 + page*5` px) and **indent** (`24 + page*3` px) are
unique to that page.

Expected result on a good module:

```
P0 ▁▁▁▁
P1 ▁▁▁▁▁▁▁▁▁
P2 ▁▁▁▁▁▁▁▁▁▁▁▁▁▁
...
P7 ▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁
```

| What you see | What it means |
|---|---|
| All 8 bands, `P0` at the very top, `P7` at the very bottom | Module good |
| `P0` or `P7` clipped at the edge | Glass window shorter than 64 rows — try another module |
| A label missing in the middle | Controller or wiring fault |
| Bars out of sequence | Page mapping fault in the driver |
| Nothing at all, no `0x3C` in the log | Wiring or power |

Leave the self-test off for normal use; it is a bring-up aid, not a status
screen.

## Verifying wiring before enabling the driver

`CONFIG_CSI_TX_DISPLAY_PROBE_ONLY` builds only `i2c_scan.c` — no panel driver, no
`esp_lcd` dependency:

```
I (395) i2c_scan: scan 8..119 on SDA=8 SCL=9 at 400000 Hz: 1 responded
I (396) i2c_scan:   0x3C  (7-bit) / 0x78 (8-bit)  <- SH1106 candidate
```

An all-timeout result means the bus itself is dead (pins, power, or missing
pull-ups); a NACK at every address means the bus is alive but nothing answers.

## Status layout (phase 2)

`display_start()` launches a 2 Hz task at priority **4**; the generator runs at
10, so a refresh can never delay a tick. The layout is fixed (`PLAN.md` §4):

```
row 1   WiFi Sensing TX        centred, fixed
row 2   SPARC Lab              centred, fixed
row 3   5g 36 VHT 0x34 100/s   band, channel, protocol bitmap, CONFIG_CSI_TX_PPS
row 4   AP 192.168.4.3         the AP's own lease
row 5   .4.3 RX                receiver 1  row 6   .4.3 RX                receiver 2   |  tx_ap_get_targets(),
row 7   .4.3 RX                receiver 3   |  ascending by address
row 8   .4.3 RX                receiver 4  /
row 9   (blank)
```

Row 3 is read back from the driver through `tx_board_read_effective()`, so it
shows what the radio is actually doing. `0x34` = `11A|11N|11AC`; a `0x74` means
802.11ax leaked in and every CSI sample is invalid.

The rate in row 3 is `CONFIG_CSI_TX_PPS`, the **configured** value. It is fixed at
flash time, so it is a boot constant and does not flicker. The measured rate
stays in the serial log.

There is **no RSSI column** and **no overflow line**. RSSI was dropped because it
would be the only field changing at 2 Hz and is not needed to answer "is this
station being fed markers"; the overflow line was dropped because
`TX_AP_MAX_TARGETS` is 4, so it could never render.

### What a receiver row means

A row appears when a station **holds a lease and matches the allowlist**. It
means "this station is being fed markers", not "this station is computing CSI".
Anything not in the allowlist — a phone, the collection laptop — never gets a
row, so all four rows stay available for real receivers.

### Partial update

`s_shadow` mirrors the last frame pushed. `fb_flush_changed()` compares each
128-byte page and sends only the pages that differ, because the controller cannot
be read back. Rows 1–4 are boot constants, so in a steady state with a stable
receiver list the bus is idle at 2 Hz.

## Dependency

The panel driver is `esp-idf-lib/sh1106` from the component registry, declared in
`main/idf_component.yml`:

```yaml
dependencies:
  idf: ">=6.0"
  esp-idf-lib/sh1106: "^1.0.0"
```

It is used as shipped — no fork, no patched copy. The `mkfrey/u8g2-hal-esp-idf`
HAL originally considered for this feature cannot build on the C5: it selects
`I2C_NUM_1`, which does not exist when `SOC_HP_I2C_NUM == 1`, and it gates the
I2C V2 driver on a Kconfig symbol removed in IDF 6.1.

## Failure behaviour

| Failure | Result |
|---|---|
| No device at `0x3C` | One `display absent` warning; AP and generator start normally |
| Panel IO or panel creation fails | Driver handle released, warning logged, radio carries on |
| A flush fails | Warning logged, frame skipped; the next refresh retries |

An absent screen must never stop the AP from serving, because the board is a
transmitter first. This is checked by Test 4 in [verify](verify.md).
