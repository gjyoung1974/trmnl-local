// Host tests for main/wspr.c and main/map.c: draws test/wspr.tsv (a saved
// wspr.live answer for WA8Q) and checks the frame it gives; the look is
// checked by eye in out/wspr.pbm. Run with `make test`.
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "map.h"
#include "wspr.h"

static int failures;

#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      failures++; \
    } \
  } while (0)

static char answer[16384];
static uint8_t frame[GFX_FRAME_SIZE], other[GFX_FRAME_SIZE];

static bool black(const uint8_t *fb, int x, int y) { return !(fb[y * (EPD_WIDTH / 8) + x / 8] & (0x80 >> (x % 8))); }

static int ink(const uint8_t *fb, int x0, int y0, int width, int height) {
  int n = 0;
  for (int y = y0; y < y0 + height; y++) {
    for (int x = x0; x < x0 + width; x++) n += black(fb, x, y);
  }
  return n;
}

static void test_url(void) {
  static char url[2048], small[200];
  int len = wspr_url(url, sizeof(url), "wa8q");
  CHECK(len == (int)strlen(url));
  CHECK(len < 2000); // has to fit the HTTP client's send buffer (net.c)
  CHECK(!strncmp(url, "http://db1.wspr.live/?query=SELECT%20", 37));
  CHECK(strstr(url, "tx_sign%3D%27WA8Q%27")); // upper case, quoted
  CHECK(strstr(url, "subtractHours(now(),24)")); // the 24 hours up to the query
  CHECK(!strchr(url, ' ') && !strchr(url, '\''));
  CHECK(wspr_url(url, sizeof(url), "VE3/WA8Q-1") > 0);
  CHECK(wspr_url(small, sizeof(small), "WA8Q") == -1);
  // Nothing but a call sign gets into the query.
  CHECK(wspr_url(url, sizeof(url), "") == -1);
  CHECK(wspr_url(url, sizeof(url), "W' OR 1=1 --") == -1);
  CHECK(wspr_url(url, sizeof(url), "WA8Q; DROP") == -1);
  CHECK(wspr_url(url, sizeof(url), "ABCDEFGHIJKLMNOPQRST") == -1);
}

static void test_map(void) {
  map_view_t view;
  int x, y;

  // No places, or places all over: the whole world.
  map_fit(&view, 0, 44, 800, 328, NULL, 0);
  CHECK(view.lon_left == -180 && view.x_scale == 800 / 360.0);
  CHECK(map_project(&view, 0, 0, &x, &y) && x == 400);
  CHECK(!map_project(&view, -80, 0, &x, &y)); // Antarctica is off the map
  map_place_t wide[] = {{33, -112}, {-41, 147}, {51, 0}};
  map_fit(&view, 0, 44, 800, 328, wide, 3);
  CHECK(view.lon_left == -180);

  // Places in one region: that region, with every place inside and the
  // spread filling a good part of the view.
  map_place_t region[] = {{33.3, -111.8}, {42.8, -71.6}, {47.5, -122.3}, {29.7, -95.4}};
  map_fit(&view, 0, 44, 800, 328, region, 4);
  CHECK(view.lon_left > -180 && view.x_scale > 5);
  int left = 800, right = 0;
  for (int i = 0; i < 4; i++) {
    CHECK(map_project(&view, region[i].lat, region[i].lon, &x, &y));
    CHECK(y >= 44 && y < 44 + 328);
    if (x < left) left = x;
    if (x > right) right = x;
  }
  CHECK(right - left > 300);

  // One place: not closer than a country or so.
  map_fit(&view, 0, 44, 800, 328, region, 1);
  CHECK(map_project(&view, 33.3, -111.8, &x, &y) && abs(x - 400) < 3);
  CHECK(800 / view.x_scale >= 24);

  // The map stays inside its view, and paths across the date line do not
  // draw a line across the whole map.
  gfx_begin(frame);
  map_fit(&view, 100, 100, 400, 200, NULL, 0);
  map_draw(&view, true);
  CHECK(ink(frame, 100, 100, 400, 200) > 1000);
  CHECK(ink(frame, 0, 0, 800, 480) == ink(frame, 100, 100, 400, 200));
  int before = ink(frame, 100, 100, 400, 200);
  map_path(&view, (map_place_t){35, 139}, (map_place_t){37, -122}); // Tokyo to San Francisco
  int path = ink(frame, 100, 100, 400, 200) - before;
  CHECK(path > 5 && path < 150);
  map_path(&view, (map_place_t){10, 20}, (map_place_t){10, 20});     // nowhere to go
  map_path(&view, (map_place_t){10, 20}, (map_place_t){-10, -160}); // the far side of the world
  CHECK(ink(frame, 0, 0, 800, 480) == ink(frame, 100, 100, 400, 200));
  gfx_unclip();
}

static void test_draw(const char *pbm_path) {
  char err[80] = "";
  bool ok = wspr_draw(answer, "WA8Q", false, frame, err, sizeof(err));
  CHECK(ok);
  if (!ok) {
    printf("  %s\n", err);
    return;
  }
  CHECK(black(frame, 2, 2) && ink(frame, 0, 0, EPD_WIDTH, 44) < EPD_WIDTH * 44); // title bar with text
  CHECK(ink(frame, 0, 44, EPD_WIDTH, 328) > 3000);                               // map, paths and dots
  CHECK(ink(frame, 0, 378, 220, 100) > 300);                                     // totals
  CHECK(ink(frame, 230, 378, 230, 100) > 300);                                   // farthest
  CHECK(ink(frame, 470, 378, 330, 100) > 300);                                   // bands
  if (pbm_path) {
    FILE *f = fopen(pbm_path, "wb");
    if (!f) {
      perror(pbm_path);
      exit(1);
    }
    fprintf(f, "P4\n%d %d\n", EPD_WIDTH, EPD_HEIGHT);
    for (size_t i = 0; i < GFX_FRAME_SIZE; i++) fputc(~frame[i] & 0xff, f); // PBM: 1 = black
    fclose(f);
  }

  // The same answer gives the same frame; miles change the text only.
  CHECK(wspr_draw(answer, "WA8Q", false, other, err, sizeof(err)));
  CHECK(!memcmp(frame, other, sizeof(frame)));
  CHECK(wspr_draw(answer, "WA8Q", true, other, err, sizeof(err)));
  CHECK(memcmp(frame, other, sizeof(frame)));
  CHECK(ink(frame, 0, 44, EPD_WIDTH, 328) == ink(other, 0, 44, EPD_WIDTH, 328));
}

static void test_answers(void) {
  char err[80];
  // A station nobody heard still gets a map.
  CHECK(wspr_draw("H\t \t0\t0\t0\t0\t0\n", "WA8Q", false, frame, err, sizeof(err)));
  CHECK(ink(frame, 0, 44, EPD_WIDTH, 328) > 1000);
  // As the database answers then: the time and no locator, which is not shown.
  CHECK(wspr_draw("H\t 2026-12-25 17:58\t0\t0\t0\t0\t0\n", "WA8Q", false, frame, err, sizeof(err)));
  CHECK(ink(frame, 0, 382 + 60, 220, 38) == 0);
  CHECK(wspr_draw("H\tDM43ch 2026-12-25 17:58\t33\t-111\t0\t0\t0\n", "WA8Q", false, other, err, sizeof(err)));
  CHECK(ink(other, 0, 382 + 60, 220, 38) > 50);
  CHECK(!memcmp(frame, other, EPD_WIDTH / 8 * 44)); // the same title: the 24 hours up to the query

  // Odd values and more rows than fit leave gaps, not crashes.
  static char many[40000];
  size_t n = (size_t)snprintf(many, sizeof(many), "H\tAA00aa 2026-13-45 99:99\t95\t-500\t-3\t0\t2000000000\n");
  for (int i = 0; i < 400; i++) {
    n += (size_t)snprintf(many + n, sizeof(many) - n, "R\tAVERYLONGCALLSIGN%d\t%d\t%d\t%d\t-30\t1\n", i, i - 200, i * 7 - 900,
                          i * 100000);
    n += (size_t)snprintf(many + n, sizeof(many) - n, "B\t%d\t0\t0\t2000000000\t-7\t1\n", i - 5);
  }
  CHECK(wspr_draw(many, "WA8Q", true, frame, err, sizeof(err)));
  CHECK(wspr_draw("H\tx\ty\tz\t\t\t\nR\t\t\t\t\t\t\nB\t\t\t\t\t\t\n", "", true, frame, err, sizeof(err)));

  // What is not an answer to the query is refused, and leaves the frame alone.
  memset(frame, 0xa5, sizeof(frame));
  memcpy(other, frame, sizeof(frame));
  CHECK(!wspr_draw("", "WA8Q", false, frame, err, sizeof(err)));
  CHECK(!wspr_draw("Code: 162. DB::Exception: Too deep subqueries.\n", "WA8Q", false, frame, err, sizeof(err)));
  CHECK(strstr(err, "unexpected answer: Code: 162"));
  CHECK(!wspr_draw("R\tK1ABC\t42\t-71\t3000\t-20\t1\n", "WA8Q", false, frame, err, sizeof(err))); // no totals row
  CHECK(!wspr_draw("H\tDM43 2026-12-21 17:58\t33\t-111\t1\t0\n", "WA8Q", false, frame, err, sizeof(err)));
  CHECK(!wspr_draw("H\tDM43\t33\t-111\t1\t0\t1\nX\ta\t0\t0\t0\t0\t0\n", "WA8Q", false, frame, err, sizeof(err)));
  CHECK(!memcmp(frame, other, sizeof(frame)));
}

int main(int argc, char **argv) {
  FILE *f = fopen("wspr.tsv", "rb");
  if (!f) {
    perror("wspr.tsv");
    return 1;
  }
  answer[fread(answer, 1, sizeof(answer) - 1, f)] = '\0';
  fclose(f);

  test_url();
  test_map();
  test_draw(argc > 1 ? argv[1] : NULL);
  test_answers();
  printf(failures ? "%d FAILED\n" : "all tests passed\n", failures);
  return failures != 0;
}
