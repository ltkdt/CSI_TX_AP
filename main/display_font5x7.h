/*
 * display_font5x7 - the glyph set the status screen can draw.
 *
 * One job: turn a character into five columns of seven pixels. No layout, no
 * buffer knowledge; display.c decides where the bits land.
 *
 * Glyph set (PLAN.md §5.2, tier 1 with lowercase) — 70 glyphs, 350 bytes:
 *
 *   A-Z a-z 0-9  space . - / : % _
 *
 * Everything else prints as the fallback glyph. Printable ASCII beyond this is
 * deliberately absent: no string in the layout emits one, and 95 glyphs would
 * cost 475 bytes to sit unused.
 *
 * Each glyph is five columns, low byte = top row (bit 0 is y, bit 6 is y+6);
 * bit 7 of every column is always clear so a height-7 face never bleeds into
 * the next 8-row page.
 */
#pragma once

#include <stdint.h>

#define DISPLAY_FONT_W 5
#define DISPLAY_FONT_H 7

/* Columns drawn between the starts of two adjacent characters. */
#define DISPLAY_FONT_ADVANCE 6

/* The glyph drawn for a character the font does not carry. */
#define DISPLAY_FONT_FALLBACK '?'

/*
 * Five columns for `c`, or the fallback glyph's columns when `c` is not in the
 * set. Never returns NULL.
 */
const uint8_t *display_font_glyph(char c);
