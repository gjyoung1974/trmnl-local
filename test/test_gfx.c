// Host tests for main/gfx.c. Run with `make test`.
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "assets.h"
#include "gfx.h"

static int failures;

#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      failures++; \
    } \
  } while (0)

// Guard bytes around the frame catch drawing outside it.
static uint8_t memory[GFX_FRAME_SIZE + 2 * 64];
static uint8_t *const frame = memory + 64;

static bool black(int x, int y) { return !(frame[y * (EPD_WIDTH / 8) + x / 8] & (0x80 >> (x % 8))); }

static int ink(int x0, int y0, int width, int height) {
  int n = 0;
  for (int y = y0; y < y0 + height; y++) {
    for (int x = x0; x < x0 + width; x++) n += black(x, y);
  }
  return n;
}

static void test_shapes(void) {
  gfx_begin(frame);
  CHECK(ink(0, 0, EPD_WIDTH, EPD_HEIGHT) == 0);

  gfx_rect(10, 20, 30, 40, GFX_BLACK);
  CHECK(ink(0, 0, EPD_WIDTH, EPD_HEIGHT) == 30 * 40);
  CHECK(black(10, 20) && black(39, 59) && !black(9, 20) && !black(40, 59) && !black(10, 60));
  gfx_rect(20, 30, 10, 10, GFX_WHITE);
  CHECK(ink(0, 0, EPD_WIDTH, EPD_HEIGHT) == 30 * 40 - 100);
  gfx_rect(100, 100, 10, 10, GFX_GRAY);
  CHECK(ink(100, 100, 10, 10) == 50 && black(100, 100) != black(101, 100));

  gfx_line(200, 10, 260, 10, 1, GFX_BLACK);
  CHECK(ink(190, 0, 100, 20) == 61);
  gfx_line(300, 100, 300, 140, 3, GFX_BLACK);
  CHECK(ink(290, 90, 20, 60) == 3 * 43);
  gfx_line(400, 100, 450, 150, 1, GFX_BLACK); // a diagonal has a pixel per step
  CHECK(ink(400, 100, 51, 51) == 51 && black(425, 125));
  gfx_line(500, 100, 550, 150, 1, GFX_GRAY); // a grey line is dotted, at any slope
  CHECK(ink(500, 100, 51, 51) == 26);
  gfx_line(500, 200, 560, 200, 1, GFX_GRAY);
  CHECK(ink(500, 200, 61, 1) == 31);

  gfx_disc(600, 300, 10, GFX_BLACK);
  CHECK(black(600, 300) && black(590, 300) && black(610, 300) && black(600, 290) && !black(611, 300));
  CHECK(!black(592, 292) && ink(580, 280, 41, 41) > 300 && ink(580, 280, 41, 41) < 21 * 21);
  gfx_disc(700, 300, 0, GFX_BLACK);
  CHECK(ink(690, 290, 21, 21) == 1);

  gfx_clip(10, 100, 20, 20);
  gfx_rect(0, 90, 100, 100, GFX_BLACK);
  gfx_unclip();
  CHECK(ink(0, 90, 100, 100) == 400 && black(10, 100) && black(29, 119) && !black(30, 119));
}

static void test_clipping(void) {
  memset(memory, 0x5a, sizeof(memory));
  gfx_begin(frame);
  gfx_rect(-50, -50, EPD_WIDTH + 100, EPD_HEIGHT + 100, GFX_BLACK);
  CHECK(ink(0, 0, EPD_WIDTH, EPD_HEIGHT) == EPD_WIDTH * EPD_HEIGHT);
  gfx_line(-1000, -1000, 2000, 2000, 5, GFX_WHITE);
  gfx_image(&icons_large[ICON_SUN], -60, -60, GFX_WHITE);
  gfx_image(&icons_large[ICON_SUN], EPD_WIDTH - 60, EPD_HEIGHT - 60, GFX_WHITE);
  gfx_text(&font_huge, EPD_WIDTH - 30, EPD_HEIGHT - 30, GFX_LEFT, GFX_WHITE, "123");
  gfx_text(&font_title, 10, -10, GFX_RIGHT, GFX_WHITE, "off the left edge");
  for (int i = 0; i < 64; i++) CHECK(memory[i] == 0x5a && memory[sizeof(memory) - 1 - i] == 0x5a);
}

static void test_text(void) {
  gfx_begin(frame);
  CHECK(gfx_text_width(&font_text, "") == 0);
  int width = gfx_text_width(&font_text, "Hello");
  CHECK(width > 20 && width < 80);
  CHECK(gfx_text_width(&font_bold, "Hello") > width);
  CHECK(gfx_text_width(&font_text, "HelloHello") == 2 * width);

  // UTF-8: one glyph per character; what the font lacks is drawn as '?'.
  CHECK(gfx_text_width(&font_text, "\303\251t\303\251") < 3 * gfx_text_width(&font_text, "W")); // "ete" with accents
  CHECK(gfx_text_width(&font_text, "\342\202\254") == gfx_text_width(&font_text, "?")); // a euro sign
  CHECK(gfx_text_width(&font_text, "\377") == gfx_text_width(&font_text, "?"));         // not UTF-8
  CHECK(gfx_text_width(&font_huge, "x") == 0);                                          // digits only, no '?'

  // Text stays inside its line and where the alignment puts it.
  CHECK(gfx_text(&font_text, 100, 100, GFX_LEFT, GFX_BLACK, "Hello") == width);
  CHECK(ink(100, 100, width, font_text.height) > 50);
  CHECK(ink(0, 0, EPD_WIDTH, EPD_HEIGHT) == ink(100, 100, width, font_text.height));
  int left = ink(100, 100, width, font_text.height);
  gfx_text(&font_text, 400, 100, GFX_RIGHT, GFX_BLACK, "Hello");
  CHECK(ink(400 - width, 100, width, font_text.height) == left);
  gfx_text(&font_text, 600, 100, GFX_CENTER, GFX_BLACK, "Hello");
  CHECK(ink(600 - width / 2, 100, width, font_text.height) == left);
}

int main(void) {
  test_shapes();
  test_clipping();
  test_text();
  printf(failures ? "%d FAILED\n" : "all tests passed\n", failures);
  return failures != 0;
}
