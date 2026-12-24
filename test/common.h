// What the screen tests share: checks, a frame, counting its black pixels
// and writing it out as a picture.
#pragma once

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "gfx.h"

static int failures;
#define CHECK(c) \
  do { \
    if (!(c)) { \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
      failures++; \
    } \
  } while (0)

static uint8_t frame[GFX_FRAME_SIZE];

static int black(int x, int y, int w, int h) {
  int count = 0;
  for (int j = y; j < y + h; j++)
    for (int i = x; i < x + w; i++) count += !(frame[j * (EPD_WIDTH / 8) + i / 8] & (0x80 >> (i % 8)));
  return count;
}

static void save(const char *path) {
  FILE *out = fopen(path, "wb");
  if (!out) return;
  fprintf(out, "P4\n%d %d\n", EPD_WIDTH, EPD_HEIGHT);
  for (size_t i = 0; i < sizeof(frame); i++) fputc(~frame[i] & 0xff, out);
  fclose(out);
}
