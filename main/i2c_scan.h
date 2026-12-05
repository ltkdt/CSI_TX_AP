/*
 * i2c_scan - probe an I2C bus for devices.
 *
 * One job: create a bus on two pins, ask every 7-bit address whether it is
 * there, and report. It draws nothing, owns no panel and has no state beyond
 * the bus it creates.
 *
 * Two configurations use it:
 *
 *   CSI_TX_DISPLAY_PROBE_ONLY  bring-up: scan at boot, no panel driver at all.
 *   CSI_TX_DISPLAY_ENABLE      the display module scans before it hands the bus
 *                              to esp_lcd, so a missing panel is a log line and
 *                              not a failed init.
 *
 * The scan is deliberately verbose about *why* an address is empty: a bus that
 * is not wired answers nothing at all, while a wired bus with a single dead
 * device answers everywhere except that one address. The difference is invisible
 * if only the responding addresses are printed, and it is the first thing to
 * check when the panel does not appear.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "driver/i2c_master.h"

/* 7-bit addresses the scan covers. 0x00-0x07 and 0x78-0x7F are reserved. */
#define I2C_SCAN_ADDR_FIRST 0x08
#define I2C_SCAN_ADDR_LAST  0x77

/* One answering address, with the error of the probe that found it. */
typedef struct {
    uint8_t   addr;    /* 7-bit address */
    esp_err_t result;  /* ESP_OK when the device acknowledged */
} i2c_scan_hit_t;

typedef struct {
    i2c_scan_hit_t hits[16];
    size_t         hit_count;
    size_t         probed;      /* addresses actually probed */
    size_t         timed_out;   /* probes that failed with ESP_ERR_TIMEOUT */
} i2c_scan_result_t;

/*
 * Create a master bus on `sda`/`scl` at `hz`, scan I2C_SCAN_ADDR_FIRST..LAST,
 * fill `out`, and log a summary.
 *
 * The bus is left up on success and returned through `out_bus` so a caller can
 * hand it to esp_lcd without creating it twice. Pass NULL for `out_bus` to have
 * the scan delete the bus before returning.
 *
 * Returns ESP_OK when the bus was created, even with zero hits: an empty bus is
 * a finding, not an error. Returns the driver error when the bus cannot be made
 * (bad pins, port already claimed).
 */
esp_err_t i2c_scan_bus(int sda, int scl, uint32_t hz,
                       i2c_scan_result_t *out,
                       i2c_master_bus_handle_t *out_bus);

/* Scan a bus the caller already owns. Does not create or delete anything. */
esp_err_t i2c_scan_existing(i2c_master_bus_handle_t bus, i2c_scan_result_t *out);

/* True when `addr` acknowledged in `result`. */
bool i2c_scan_found(const i2c_scan_result_t *result, uint8_t addr);
