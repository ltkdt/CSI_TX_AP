# Board module

Source: [`main/tx_board.c`](../main/tx_board.c) · Header:
[`main/tx_board.h`](../main/tx_board.h)

This module owns every target-specific decision in the component. It is the
only file that names a chip or a 802.11 protocol, so the rest of the firmware is
radio-agnostic.

## Why the radio is pinned

ESPectre's C5 path supports both bands, but only 2.4 GHz HT20 is **validated**;
5 GHz is implemented and unmeasured. On a C5 the RX pins its own protocol set
from its band policy, so the AP must offer exactly the band the RX was built
for, or the RX never associates.

| Setting | 2.4 GHz branch | 5 GHz branch | Reason |
|---|---|---|---|
| Band mode | `WIFI_BAND_MODE_2G_ONLY` | `WIFI_BAND_MODE_5G_ONLY` | The C5 is dual-band; the branch is a build-time choice |
| Protocols | `11B \| 11G \| 11N`, 5 GHz mask `0` | `11A \| 11N \| 11AC`, 2.4 GHz mask `0` | HT20 needs 11n; AX would let the RX join as HE |
| Bandwidth | `WIFI_BW20` | `WIFI_BW20` | 40/80 MHz CSI cannot be normalized to the 64-subcarrier grid |
| Channel | fixed `CSI_TX_AP_CHANNEL_2G` (1..13) | fixed `CSI_TX_AP_CHANNEL_5G` (36..165) | The RX follows the AP; a hopping channel makes rates incomparable |
| RX requirement | `ESPECTRE_WIFI_BAND_2G` | `ESPECTRE_WIFI_BAND_5G` | **The RX is not switched by this firmware.** Wrong policy = no association at all |

The two branches are mutually exclusive (`CONFIG_CSI_TX_AP_BAND_2G` /
`_5G`) because the band decides the protocol set, the channel numbering and the
RX setting that must match it. Both share one rule: 802.11ax stays off.

Order matters: `esp_wifi_set_protocols()` and `esp_wifi_set_bandwidths()` are
only valid once a band mode exists, so the module applies band → protocols →
bandwidth, the same order the ESPectre station side uses.

## Important API

### `tx_board_apply_radio_policy() -> esp_err_t`

Applies the settings for the configured band, then **reads the band mode and the
protocol bitmap back**. Two failures are fatal, both silent otherwise:

- a surviving `WIFI_PROTOCOL_11AX` bit — the RX would associate as HE and every
  sample would be rejected;
- a band mode that did not take, or a bitmap that is not exactly the branch's
  expected value (`0x07` on 2.4 GHz, `0x34` on 5 GHz: `11A|11N|11AC`).

`wifi_ap` treats either as fatal at boot.

Must run after `esp_wifi_start()`: `esp_wifi_set_band_mode()`,
`esp_wifi_set_protocols()` and `esp_wifi_set_bandwidths()` all return
`ESP_ERR_WIFI_NOT_STARTED` on a stopped driver.

### `tx_board_apply_tx_rate() -> esp_err_t`

Maps the Kconfig choice to `esp_wifi_internal_set_fix_rate(WIFI_IF_AP, …)`:

| `CSI_TX_RATE` | Effect |
|---|---|
| `CSI_TX_RATE_AUTO` | no-op; the driver picks the rate per frame |
| `CSI_TX_RATE_6M` | fixed 6 Mbps legacy OFDM |
| `CSI_TX_RATE_MCS0` | fixed HT20 MCS0 long GI (needs an 802.11n peer) |

A rejected rate logs a warning and re-enables automatic selection: a PHY the RX
does not share is a quality problem, an AP that refuses to start is a blocker.

### `tx_board_log_effective()`

Prints `band=<2g|5g> proto=0x<bitmap> bw=20MHz ch=<n>` plus the rate line. This
is the acceptance log line (see [README](README.md)): `proto=0x07 ch=6` on the
2.4 GHz branch, `proto=0x34 ch=36` on the 5 GHz branch. Any bitmap containing
`0x40` is a failure.

## Kconfig

| Option | Default | Meaning |
|---|---|---|
| `CSI_TX_AP_BAND` | 2.4 GHz | The branch: `CSI_TX_AP_BAND_2G` (validated) or `CSI_TX_AP_BAND_5G` (supported, unvalidated) |
| `CSI_TX_AP_CHANNEL_2G` | `6` | Channel 1..13, 2.4 GHz branch only |
| `CSI_TX_AP_CHANNEL_5G` | `36` | Channel 36..165, 5 GHz branch only |
| `CSI_TX_POWER_DBM` | `0` | Max TX power cap, units of 1 dBm; `0` keeps the driver default. A fixed cap keeps the RSSI at the RX comparable between recordings |
| `CSI_TX_RATE` | automatic | The choice above |

## Failure modes

| Symptom | Cause | Action |
|---|---|---|
| Boot fails with `802.11ax is still enabled` | driver ignored the protocol pin | check the IDF version and that no other code sets protocols |
| `fixed TX rate … rejected` | the RX's PHY does not offer that rate | leave `auto`, or match the RX's own setting |
| Compile error `csi_tx_ap targets the ESP32-C5 only` | wrong `idf.py set-target` | `idf.py set-target esp32c5` |

## Verified on host

Nothing in this module can be run off-hardware; it is covered by the P1
acceptance gate (the `proto=0x07` log). See [`../PLAN.md`](../PLAN.md) §5.
