// Host test for the MUF map (muf.c): the saved contours from prop.kc2g.com,
// fed in small pieces as the network would. Writes the picture if given a path.
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "gfx.h"
#include "httpdate.h"
#include "muf.h"

static int failures;
#define CHECK(c) \
  do { \
    if (!(c)) { \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
      failures++; \
    } \
  } while (0)

static uint8_t frame[GFX_FRAME_SIZE];
static char answer[200000];

static const uint8_t *counted = frame;

static int black(int x, int y, int w, int h) {
  const uint8_t *frame = counted;
  int count = 0;
  for (int j = y; j < y + h; j++)
    for (int i = x; i < x + w; i++) count += !(frame[j * (EPD_WIDTH / 8) + i / 8] & (0x80 >> (i % 8)));
  return count;
}

static bool draw(const char *data, size_t len, size_t piece, time_t now, char *err, size_t err_size) {
  muf_begin(now, frame);
  for (size_t i = 0; i < len; i += piece) muf_feed(data + i, len - i < piece ? len - i : piece);
  return muf_end(47.6, -122.3, err, err_size);
}

int main(int argc, char **argv) {
  char err[80] = "";
  FILE *f = fopen("muf.geojson", "rb");
  if (!f) {
    printf("no muf.geojson (run from test/)\n");
    return 1;
  }
  size_t len = fread(answer, 1, sizeof(answer), f);
  fclose(f);

  CHECK(http_date("Wed, 23 Dec 2026 23:33:24 GMT") == 1798068804);
  CHECK(iso_date("2026-12-23T23:33:24Z") == 1798068804);
  CHECK(http_date("soon") == 0);

  // Without the time: no night. The sea west of Africa's bulge stays white
  // but for contours; with the time (a December evening in Europe) it is tinted.
  CHECK(draw(answer, len, 700, 0, err, sizeof(err)));
  int day = black(0, 44, EPD_WIDTH, 328);
  CHECK(day > 8000 && day < 60000); // coasts, contours and labels
  CHECK(black(0, 0, EPD_WIDTH, 44) > 25000); // the title bar
  static uint8_t first[GFX_FRAME_SIZE];
  memcpy(first, frame, sizeof(frame));

  // The same answer in pieces of another size draws the same picture.
  CHECK(draw(answer, len, 33, 0, err, sizeof(err)));
  CHECK(!memcmp(first, frame, sizeof(frame)));

  CHECK(draw(answer, len, 512, http_date("Wed, 23 Dec 2026 23:33:24 GMT"), err, sizeof(err)));
  int night = black(0, 44, EPD_WIDTH, 328);
  CHECK(night > day + 10000); // more than half the map is tinted in the northern winter
  CHECK(black(400, 60, 40, 20) > 60);  // Europe at 23:33 UTC: night
  int pacific = black(20, 300, 60, 60); // the south Pacific: day, so as without the time
  counted = first;
  CHECK(black(20, 300, 60, 60) == pacific);
  counted = frame;
  if (argc > 1) {
    FILE *out = fopen(argv[1], "wb");
    fprintf(out, "P4\n%d %d\n", EPD_WIDTH, EPD_HEIGHT);
    for (size_t i = 0; i < sizeof(frame); i++) fputc(~frame[i] & 0xff, out);
    fclose(out);
  }

  // Cut short, or not contours at all.
  CHECK(!draw(answer, len / 2, 512, 0, err, sizeof(err)) && strstr(err, "JSON"));
  const char *other = "{\"message\": \"Not Found\"}";
  CHECK(!draw(other, strlen(other), 512, 0, err, sizeof(err)) && strstr(err, "no contours"));

  if (failures) return 1;
  printf("test_muf: all tests passed\n");
  return 0;
}
