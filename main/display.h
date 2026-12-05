/*
 * display - read-only status screen (SH1106 128x64 over I2C).
 *
 * One job: render text into a page buffer and push it to the panel. It never
 * touches Wi-Fi policy, never decides to send, and never blocks the generator.
 *
 * Compiled out entirely when CONFIG_CSI_TX_DISPLAY_ENABLE=n, so a branch build
 * with the option off behaves exactly like master.
 *
 * PHASE 1 provides bring-up and display_show_hello(). The live view and the
 * render task arrive in phase 2 (PLAN.md §7).
 */
#pragma once

#include "esp_err.h"

/*
 * Probe the panel, create the bus, and hand it to the esp_lcd SH1106 driver.
 *
 * Returns ESP_OK when the panel is ready, ESP_ERR_NOT_FOUND when nothing
 * acknowledges at 0x3C, or the driver error. Callers must treat every non-OK
 * value as "no screen" rather than a failure: an absent panel is not fatal.
 */
esp_err_t display_init(void);

/*
 * Draw the phase-1 hello frame: the AP name, a driver line, the pin line, and a
 * glyph-coverage line that exercises every class in the font. No-op when the
 * panel is absent.
 */
void display_show_hello(void);

/*
 * Panel self-test, selected by CONFIG_CSI_TX_DISPLAY_SELFTEST in place of the
 * boot frame: one labelled band per controller page (P0..P7) plus a bar of
 * unique length and indent. Draws nothing when the panel is absent.
 */
void display_show_selftest(void);

/*
 * Start the 2 Hz status refresh task (phase 2). Draws the agreed layout from
 * the target table and the driver's read-back radio state, then only pushes the
 * 8-row pages that actually changed. Returns ESP_ERR_INVALID_STATE when there is
 * no panel, ESP_ERR_NOT_SUPPORTED when the module is compiled out.
 *
 * Call after tx_ap_start(): the layout shows the AP's own address.
 */
esp_err_t display_start(void);
