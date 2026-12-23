// Drawing into a 1 bit per pixel frame (EPD_WIDTH x EPD_HEIGHT, rows top to
// bottom, most significant bit leftmost, 1 = white): rectangles, lines,
// circles, bitmaps and text in proportional fonts. Everything is clipped to the
// frame.
// Plain C, so it also builds and runs on the host (see test/).
//
// Not thread safe: one frame is drawn at a time.
#pragma once

#include <stdint.h>

#include "board.h"

#define GFX_FRAME_SIZE (EPD_WIDTH / 8 * EPD_HEIGHT)

typedef enum {
  GFX_WHITE,
  GFX_BLACK,
  GFX_GRAY, // every second pixel black
  GFX_LIGHT, // one pixel in eight black: a tint
} gfx_color_t;

typedef enum { GFX_LEFT, GFX_CENTER, GFX_RIGHT } gfx_align_t;

// A bitmap: rows of bytes, most significant bit leftmost, 1 = ink.
typedef struct {
  const uint8_t *bits;
  uint16_t width, height;
} gfx_image_t;

typedef struct {
  uint16_t code;       // Unicode
  uint32_t offset;     // of its bitmap in the font's bits
  uint8_t width, height;
  int8_t left;         // from the pen position to the bitmap
  int16_t top;         // from the top of the line to the bitmap
  uint8_t advance;     // pen movement
} gfx_glyph_t;

typedef struct {
  uint8_t height; // of a line
  uint16_t count;
  const gfx_glyph_t *glyphs; // sorted by code
  const uint8_t *bits;
} gfx_font_t;

// Starts a drawing: everything below draws into frame, which is cleared to white.
void gfx_begin(uint8_t *frame);

// Limits drawing to a rectangle, until gfx_unclip or the next gfx_begin.
void gfx_clip(int x, int y, int width, int height);
void gfx_unclip(void);

void gfx_rect(int x, int y, int width, int height, gfx_color_t color);

// A line `thickness` pixels thick. A grey line one pixel thick is dotted.
void gfx_line(int x0, int y0, int x1, int y1, int thickness, gfx_color_t color);

// A filled circle.
void gfx_disc(int x, int y, int radius, gfx_color_t color);

// Draws the ink of a bitmap in a colour; the rest stays as it is.
void gfx_image(const gfx_image_t *image, int x, int y, gfx_color_t color);

// Draws UTF-8 text with the top of its line at y, and its left edge, centre or
// right edge at x. Characters the font lacks are drawn as '?'. Returns the width.
int gfx_text(const gfx_font_t *font, int x, int y, gfx_align_t align, gfx_color_t color, const char *text);
int gfx_text_width(const gfx_font_t *font, const char *text);

// Draws text from x to the right, cut to max_width with "..." if it is wider.
// Returns the width drawn.
int gfx_text_fit(const gfx_font_t *font, int x, int y, int max_width, gfx_color_t color, const char *text);
