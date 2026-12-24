// Host test for the xkcd screen (xkcd.c) and the PNG decoder (png.c): a
// saved comic, read in small pieces, and pictures made here in every form
// PNG has. Writes the picture of the screen if given a path.
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "xkcd.h"

static int failures;
#define CHECK(c) \
  do { \
    if (!(c)) { \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
      failures++; \
    } \
  } while (0)

static uint8_t frame[GFX_FRAME_SIZE], first[GFX_FRAME_SIZE];
static uint8_t work[XKCD_WORK_SIZE + 1];
static char err[96];

// A file in memory, read in pieces of up to `piece` bytes.
static struct {
  const uint8_t *data;
  size_t len, at, piece;
} file;

static int file_read(void *ctx, uint8_t *buf, size_t cap) {
  (void)ctx;
  size_t n = file.len - file.at;
  if (n > cap) n = cap;
  if (n > file.piece) n = file.piece;
  memcpy(buf, file.data + file.at, n);
  file.at += n;
  return (int)n;
}

static bool info(const char *text) {
  xkcd_begin();
  for (size_t i = 0, n = strlen(text); i < n; i += 9) xkcd_feed(text + i, n - i < 9 ? n - i : 9);
  return xkcd_end(err, sizeof(err));
}

static bool draw(const uint8_t *data, size_t len, size_t piece) {
  file.data = data;
  file.len = len;
  file.at = 0;
  file.piece = piece;
  return xkcd_draw(file_read, NULL, frame, work + 1, XKCD_WORK_SIZE, err, sizeof(err)); // + 1: any address will do
}

static int black(int x, int y, int w, int h) {
  int count = 0;
  for (int j = y; j < y + h; j++)
    for (int i = x; i < x + w; i++) count += !(frame[j * (EPD_WIDTH / 8) + i / 8] & (0x80 >> (i % 8)));
  return count;
}

// ---- pictures made here -----------------------------------------------------

static uint8_t made[220000];
static size_t made_len;

static void put32(uint32_t v) {
  for (int i = 3; i >= 0; i--) made[made_len++] = (uint8_t)(v >> (8 * i));
}

static void chunk(const char *type, const uint8_t *data, size_t len) {
  put32((uint32_t)len);
  memcpy(made + made_len, type, 4);
  made_len += 4;
  if (len) memcpy(made + made_len, data, len);
  made_len += len;
  put32(0); // the checksum, which nobody looks at
}

// A PNG of a black disc on white (see-through or by palette, where the form
// has such), not compressed: stored deflate blocks, split over IDAT chunks.
static void make_png(int width, int height, int depth, int color) {
  static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  static uint8_t raw[200000], packed[210000];
  int channels = color == 0 ? 1 : color == 2 ? 3 : color == 3 ? 1 : color == 4 ? 2 : 4;
  int bits = channels * depth, row_bytes = (width * bits + 7) / 8, step = (bits + 7) / 8;
  size_t raw_len = 0;
  for (int y = 0; y < height; y++) {
    uint8_t *row = raw + raw_len + 1;
    memset(row, 0, (size_t)row_bytes);
    for (int x = 0; x < width; x++) {
      double dx = (2.0 * x - width) / width, dy = (2.0 * y - height) / height;
      bool dark = dx * dx + dy * dy < 0.5;
      if (depth < 8) {
        // Grey: 0 is black. Palette: entry 1 is black, entry 0 white.
        int value = color == 3 ? dark : dark ? 0 : (1 << depth) - 1;
        row[x * depth / 8] |= (uint8_t)(value << (8 - depth - x * depth % 8));
        continue;
      }
      uint8_t *p = row + x * step;
      int wide = depth / 8;
      if (color == 3) p[0] = dark ? 1 : 0;
      else if (color == 0) p[0] = dark ? 0 : 255;
      else if (color == 2) p[0] = p[wide] = p[2 * wide] = dark ? 20 : 240;
      else if (color == 4) p[wide] = dark ? 255 : 0; // black, solid or see-through
      else p[3 * wide] = dark ? 255 : 0;
    }
    // Every filter in turn, applied as an encoder would.
    int filter = y % 5;
    static uint8_t above[16100], plain[16100];
    memcpy(plain, row, (size_t)row_bytes);
    if (y == 0) memset(above, 0, sizeof(above));
    for (int i = 0; i < row_bytes; i++) {
      int a = i >= step ? plain[i - step] : 0, b = above[i], c = i >= step ? above[i - step] : 0;
      int pa = abs(b - c), pb = abs(a - c), pc = abs(a + b - 2 * c);
      int paeth = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
      int predicted = filter == 1 ? a : filter == 2 ? b : filter == 3 ? (a + b) / 2 : filter == 4 ? paeth : 0;
      row[i] = (uint8_t)(plain[i] - predicted);
    }
    memcpy(above, plain, (size_t)row_bytes);
    row[-1] = (uint8_t)filter;
    raw_len += (size_t)row_bytes + 1;
  }
  size_t packed_len = 0;
  packed[packed_len++] = 0x78;
  packed[packed_len++] = 0x01;
  for (size_t at = 0; at < raw_len;) {
    size_t n = raw_len - at > 1000 ? 1000 : raw_len - at;
    packed[packed_len++] = at + n == raw_len;
    packed[packed_len++] = (uint8_t)n;
    packed[packed_len++] = (uint8_t)(n >> 8);
    packed[packed_len++] = (uint8_t)~n;
    packed[packed_len++] = (uint8_t)(~n >> 8);
    memcpy(packed + packed_len, raw + at, n);
    packed_len += n;
    at += n;
  }

  made_len = 0;
  memcpy(made, signature, 8);
  made_len = 8;
  uint8_t header[13] = {(uint8_t)(width >> 24), (uint8_t)(width >> 16), (uint8_t)(width >> 8), (uint8_t)width,
                        (uint8_t)(height >> 24), (uint8_t)(height >> 16), (uint8_t)(height >> 8), (uint8_t)height,
                        (uint8_t)depth, (uint8_t)color, 0, 0, 0};
  chunk("IHDR", header, 13);
  chunk("tEXt", (const uint8_t *)"Comment\0made by test_xkcd", 25);
  if (color == 3) {
    static const uint8_t palette[6] = {255, 255, 255, 0, 0, 0};
    chunk("PLTE", palette, 6);
  }
  for (size_t at = 0; at < packed_len; at += 777) chunk("IDAT", packed + at, packed_len - at < 777 ? packed_len - at : 777);
  chunk("IEND", NULL, 0);
}

int main(int argc, char **argv) {
  static char text[4000];
  static uint8_t picture[200000];
  FILE *f = fopen("xkcd.json", "rb");
  FILE *g = fopen("xkcd.png", "rb");
  if (!f || !g) {
    printf("no xkcd.json or xkcd.png (run from test/)\n");
    return 1;
  }
  text[fread(text, 1, sizeof(text) - 1, f)] = '\0';
  size_t len = fread(picture, 1, sizeof(picture), g);
  fclose(f);
  fclose(g);

  // The saved comic: 249 x 260, so it is shown as it is, with the title text under it.
  CHECK(info(text));
  CHECK(!strcmp(xkcd_picture_url(), "https://imgs.xkcd.com/comics/observatory.png"));
  CHECK(draw(picture, len, 4096));
  memcpy(first, frame, sizeof(frame));
  if (argc > 1) {
    FILE *out = fopen(argv[1], "wb");
    fprintf(out, "P4\n%d %d\n", EPD_WIDTH, EPD_HEIGHT);
    for (size_t i = 0; i < sizeof(frame); i++) fputc(~frame[i] & 0xff, out);
    fclose(out);
  }
  CHECK(black(0, 0, EPD_WIDTH, 44) > 25000);       // the title bar
  CHECK(black(270, 100, 260, 280) > 3000);         // the comic, in the middle
  CHECK(black(0, 50, 250, 330) == 0);              // nothing left of it
  CHECK(black(0, 430, EPD_WIDTH, 50) > 1500);      // the title text
  CHECK(draw(picture, len, 1) && !memcmp(first, frame, sizeof(frame))); // byte by byte: the same

  // Cut short: the comic in words, and the reason.
  CHECK(!draw(picture, len / 2, 4096) && strstr(err, "cut short"));
  CHECK(black(0, 0, EPD_WIDTH, 44) > 25000 && black(40, 80, 720, 200) > 5000);
  CHECK(!draw(picture, 0, 4096));
  CHECK(!draw((const uint8_t *)"\xff\xd8\xff\xe0 JFIF", 10, 4096) && strstr(err, "JPEG"));
  CHECK(!draw((const uint8_t *)"<html>Not found</html>", 22, 4096) && strstr(err, "not a PNG"));
  CHECK(!xkcd_draw(NULL, NULL, frame, work, XKCD_WORK_SIZE, err, sizeof(err)));
  CHECK(!xkcd_draw(file_read, NULL, frame, work, 20000, err, sizeof(err)) && strstr(err, "memory"));

  // Every form of PNG: a disc in the middle of the picture, black on white, pi/8 of its area.
  static const struct {
    int depth, color;
  } forms[] = {{1, 0}, {2, 0}, {4, 0}, {8, 0}, {16, 0}, {8, 2}, {16, 2}, {1, 3}, {2, 3}, {4, 3}, {8, 3}, {8, 4}, {16, 4}, {8, 6}, {16, 6}};
  CHECK(info("{\"num\": 1, \"title\": \"Disc\", \"img\": \"https://imgs.xkcd.com/comics/disc.png\"}")); // no title text
  for (size_t i = 0; i < sizeof(forms) / sizeof(forms[0]); i++) {
    make_png(100, 80, forms[i].depth, forms[i].color); // shown three times its size: 300 x 240
    bool ok = draw(made, made_len, 100);
    int disc = black(250, 142, 300, 240), around = black(0, 44, EPD_WIDTH, 436) - disc;
    if (!ok || disc < 27500 || disc > 29000 || around != 0) {
      printf("FAIL: PNG with depth %d, colour type %d: %s, %d black in the disc, %d around\n", forms[i].depth,
             forms[i].color, ok ? "drawn" : err, disc, around);
      failures++;
    }
  }
  // Scaled down: 1200 x 900 lands on 570 x 428 or so, and the disc is still a disc.
  make_png(1200, 900, 1, 0);
  CHECK(draw(made, made_len, 4096));
  int disc = black(0, 44, EPD_WIDTH, 436);
  CHECK(disc > 185000 * 0.38 && disc < 250000 * 0.41); // pi/8 of the area of the picture on screen
  CHECK(black(0, 44, 100, 436) == 0 && black(700, 44, 100, 436) == 0);
  // Far too large to make anything out, and wider than the work area holds.
  make_png(40, 3000, 8, 0);
  CHECK(!draw(made, made_len, 4096) && strstr(err, "too large"));
  make_png(4000, 3, 8, 6);
  CHECK(!draw(made, made_len, 4096) && strstr(err, "too wide"));

  // Damage anywhere must not crash, whatever it draws.
  srand(1);
  for (int round = 0; round < 400; round++) {
    static uint8_t bad[sizeof(picture)];
    memcpy(bad, picture, len);
    for (int k = 0; k <= round % 4; k++) bad[(size_t)rand() % len] = (uint8_t)rand();
    draw(bad, round % 3 ? len : (size_t)rand() % len, 512);
  }

  // Answers that are not a comic, or point elsewhere for the picture.
  CHECK(!info("{\"num\": 1, \"title\": \"x\", \"img\": \"https://example.com/x.png\"}") && strstr(err, "picture"));
  CHECK(!info("{\"num\": 1, \"img\": \"https://imgs.xkcd.com/comics/x.png\"}"));
  CHECK(!info("{\"num\": 1, \"title\": \"x\", \"img\": \"https://imgs.xkcd.com/comics/x.png\""));

  if (failures) return 1;
  printf("test_xkcd: all tests passed\n");
  return 0;
}
