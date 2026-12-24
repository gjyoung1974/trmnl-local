// Host test for the Hacker News screen (hn.c): a saved answer from
// hn.algolia.com, fed in small pieces. Writes the picture if given a path.
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "gfx.h"
#include "hn.h"

static int failures;
#define CHECK(c) \
  do { \
    if (!(c)) { \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
      failures++; \
    } \
  } while (0)

static uint8_t frame[GFX_FRAME_SIZE], first[GFX_FRAME_SIZE];
static char err[80];

static bool give(const char *data, size_t len, size_t piece) {
  hn_begin();
  for (size_t i = 0; i < len; i += piece) hn_feed(data + i, len - i < piece ? len - i : piece);
  return hn_end(err, sizeof(err));
}

static int black(int x, int y, int w, int h) {
  int count = 0;
  for (int j = y; j < y + h; j++)
    for (int i = x; i < x + w; i++) count += !(frame[j * (EPD_WIDTH / 8) + i / 8] & (0x80 >> (i % 8)));
  return count;
}

int main(int argc, char **argv) {
  static char answer[40000];
  FILE *f = fopen("hn.json", "rb");
  if (!f) {
    printf("no hn.json (run from test/)\n");
    return 1;
  }
  size_t len = fread(answer, 1, sizeof(answer), f);
  fclose(f);
  CHECK(!strncmp(HN_URL, "https://hn.algolia.com/", 23) && !strchr(HN_URL, ' '));

  time_t now = 1798069000; // 23 Dec 2026 23:36 UTC
  CHECK(give(answer, len, 512));
  hn_draw(now, frame);
  memcpy(first, frame, sizeof(frame));
  if (argc > 1) {
    FILE *out = fopen(argv[1], "wb");
    fprintf(out, "P4\n%d %d\n", EPD_WIDTH, EPD_HEIGHT);
    for (size_t i = 0; i < sizeof(frame); i++) fputc(~frame[i] & 0xff, out);
    fclose(out);
  }
  CHECK(black(0, 0, EPD_WIDTH, 44) > 25000);
  for (int i = 0; i < HN_STORIES; i++) CHECK(black(0, 49 + i * 43, EPD_WIDTH, 40) > 800); // ten stories, two lines each
  CHECK(give(answer, len, 7));
  hn_draw(now, frame);
  CHECK(!memcmp(first, frame, sizeof(frame)));

  // Fewer stories, one without a link, odd numbers, a title longer than the screen.
  const char *few =
      "{\"hits\":[{\"created_at_i\":1798068940,\"num_comments\":1,\"points\":1,\"title\":\"Ask HN: What is this?\"},"
      "{\"created_at_i\":1,\"num_comments\":0,\"points\":99999,\"title\":\"A title that goes on and on and on and on and on and on "
      "and on and on and on and on and on and on and on and on and on and on and on and on and on and on and on and on\","
      "\"url\":\"http://www.a-very-long-host-name.of-a-site-that-never-ends.example.com:8080/path?x=1\"},"
      "{\"points\":5,\"url\":\"https://example.com/\"}],\"nbHits\":3}";
  CHECK(give(few, strlen(few), 5));
  hn_draw(now, frame);
  CHECK(black(0, 49, EPD_WIDTH, 40) > 800 && black(0, 49 + 43, EPD_WIDTH, 40) > 800);
  CHECK(black(0, 49 + 2 * 43, EPD_WIDTH, 300) == 0); // the story without a title is left out
  CHECK(black(EPD_WIDTH - 13, 49, 13, 300) == 0);    // nothing runs into the right margin
  hn_draw(0, frame);

  CHECK(!give("{\"hits\":[]}", 11, 4) && strstr(err, "no stories"));
  CHECK(!give(answer, len / 2, 512) && strstr(err, "JSON"));
  CHECK(!give("<html>", 6, 4));

  if (failures) return 1;
  printf("test_hn: all tests passed\n");
  return 0;
}
