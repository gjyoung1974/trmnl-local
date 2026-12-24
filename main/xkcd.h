// xkcd screen: the latest comic from xkcd.com, with its title and its
// title text. The picture is a PNG far larger than the memory to spare: it
// is decoded as it arrives (png.c), scaled to the screen and drawn row by
// row. Plain C on gfx.c, jscan.c and png.c, so it also builds and runs on
// the host (see test/).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "png.h"

// What the latest comic is: its number, title, title text and picture.
#define XKCD_URL "https://xkcd.com/info.0.json"

// xkcd_begin, the answer to XKCD_URL in pieces as it arrives to xkcd_feed,
// then xkcd_end, which returns false with a short reason in err if the
// answer was not a comic.
void xkcd_begin(void);
void xkcd_feed(const char *data, size_t len);
bool xkcd_end(char *err, size_t err_size);

// The comic's number: one more with each new comic.
int xkcd_number(void);

// Where the picture is (https://imgs.xkcd.com/...).
const char *xkcd_picture_url(void);

// Draws the screen into frame (see gfx.h), reading the picture with `read`
// (see png.h), in a work area lent for the time (XKCD_WORK_SIZE is plenty).
// If the picture cannot be shown (`read` NULL, not a PNG, far too large, cut
// short) the screen is the title and the title text in words, and this
// returns false with the reason in err; the frame is good to show either way.
#define XKCD_WORK_SIZE 48000
bool xkcd_draw(png_read_t read, void *read_ctx, uint8_t *frame, void *work, size_t work_size, char *err, size_t err_size);
