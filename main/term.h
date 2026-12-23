// A small text terminal: a grid of characters fed with bytes, drawn into a
// 1 bit per pixel frame buffer. Plain C with no ESP-IDF dependencies, so it
// also builds and runs on the host (see test/).
//
// Understands UTF-8 (ASCII and Latin-1 are drawn, anything else shows as '?'),
// the usual control characters, and the common ANSI/VT100 escape sequences:
// cursor movement, erase in line/display, bold/underline/reverse, cursor
// show/hide, save/restore cursor, reset. Other sequences are swallowed.
// A line feed also returns to column 0, so text with bare "\n" line ends works.
//
// Not thread safe: the caller serializes term_write and term_render.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "board.h"
#include "font.h"

#define TERM_COLS    (EPD_WIDTH / FONT_W)
#define TERM_ROWS    (EPD_HEIGHT / FONT_H)
#define TERM_FB_SIZE (EPD_WIDTH / 8 * EPD_HEIGHT)

// term_render result flag: the screen was cleared since the last render, which
// is a good moment for a flashing refresh that removes e-paper ghosting.
#define TERM_CLEARED 1u

void term_init(void);
void term_write(const uint8_t *data, size_t len);

// Draws the grid and cursor into fb (EPD_WIDTH x EPD_HEIGHT, rows top to
// bottom, most significant bit leftmost, 1 = white). Returns TERM_* flags.
unsigned term_render(uint8_t *fb);

// For tests: the character (Latin-1) at a position, and the cursor.
uint8_t term_char_at(int row, int col);
void term_cursor(int *row, int *col);
