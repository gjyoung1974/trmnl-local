// PNG reader for pictures larger than the memory to spare: it pulls the file
// through a read function and hands over the picture row by row, as grey
// values, as it decodes. All its memory is a work area the caller lends it
// (PNG_WORK_MIN and more: the wider the picture, the more). No interlaced
// pictures. Plain C, no allocation.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Reads up to cap bytes of the file into buf. Returns how many (at least one
// unless at the end), 0 at the end, less than 0 if reading failed.
typedef int (*png_read_t)(void *ctx, uint8_t *buf, size_t cap);

typedef struct {
  // The size of the picture, before its first row. False refuses it.
  bool (*size)(void *ctx, int width, int height);
  // Row y, top to bottom: `width` grey values, 0 black to 255 white, with
  // see-through parts on white.
  void (*row)(void *ctx, int y, const uint8_t *grey);
  void *ctx;
} png_sink_t;

// The work area has to hold this, and the rows of the picture: some
// 3 bytes per pixel of width for grey pictures, 7 for colour, 9 with alpha.
#define PNG_WORK_MIN 36000

// Decodes the picture. False with a short reason in err if it is not a PNG
// this reads, does not fit the work area, was refused or was cut short.
bool png_decode(png_read_t read, void *read_ctx, const png_sink_t *sink, void *work, size_t work_size, char *err,
                size_t err_size);
