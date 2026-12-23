// Host test for the space weather screen (space.c): the saved answers from
// services.swpc.noaa.gov, fed in small pieces as the network would. Writes
// the picture if given a path.
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "gfx.h"
#include "httpdate.h"
#include "space.h"

static int failures;
#define CHECK(c) \
  do { \
    if (!(c)) { \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
      failures++; \
    } \
  } while (0)

static const char *const files[SPACE_REQUESTS] = {
    [SPACE_KP] = "space_kp.json",         [SPACE_SCALES] = "space_scales.json", [SPACE_WWV] = "space_wwv.txt",
    [SPACE_SUNSPOTS] = "space_sunspots.txt", [SPACE_WIND] = "space_wind.json",  [SPACE_FIELD] = "space_field.json",
    [SPACE_XRAY] = "space_xray.json",
};

static uint8_t frame[GFX_FRAME_SIZE], first[GFX_FRAME_SIZE];
static char err[80];

static bool give(space_request_t request, const char *data, size_t len, size_t piece) {
  space_begin(request);
  for (size_t i = 0; i < len; i += piece) space_feed(data + i, len - i < piece ? len - i : piece);
  return space_end(err, sizeof(err));
}

static bool give_file(space_request_t request, size_t piece) {
  static char answer[20000];
  FILE *f = fopen(files[request], "rb");
  if (!f) {
    printf("no %s (run from test/)\n", files[request]);
    return false;
  }
  size_t len = fread(answer, 1, sizeof(answer), f);
  fclose(f);
  return give(request, answer, len, piece);
}

static bool give_text(space_request_t request, const char *text) { return give(request, text, strlen(text), 7); }

static int black(int x, int y, int w, int h) {
  int count = 0;
  for (int j = y; j < y + h; j++)
    for (int i = x; i < x + w; i++) count += !(frame[j * (EPD_WIDTH / 8) + i / 8] & (0x80 >> (i % 8)));
  return count;
}

int main(int argc, char **argv) {
  time_t now = http_date("Wed, 23 Dec 2026 23:37:24 GMT");
  for (space_request_t r = 0; r < SPACE_REQUESTS; r++) {
    CHECK(!strncmp(space_url(r), "https://services.swpc.noaa.gov/", 31));
    CHECK(give_file(r, 512));
  }
  space_draw(now, frame);
  memcpy(first, frame, sizeof(frame));
  if (argc > 1) {
    FILE *out = fopen(argv[1], "wb");
    fprintf(out, "P4\n%d %d\n", EPD_WIDTH, EPD_HEIGHT);
    for (size_t i = 0; i < sizeof(frame); i++) fputc(~frame[i] & 0xff, out);
    fclose(out);
  }
  CHECK(black(0, 0, EPD_WIDTH, 44) > 25000);  // the title bar
  CHECK(black(36, 180, 728, 118) > 5000);     // the bars
  CHECK(black(330, 404, 44, 22) > 500);       // G1 in the last 24 hours: white on black
  CHECK(black(240, 404, 44, 22) < 200);       // G0 now: plain
  int bars = black(36, 180, 728, 118), figures = black(0, 48, EPD_WIDTH, 88), words = black(0, 434, EPD_WIDTH, 46);

  // The same answers in pieces of another size draw the same picture.
  for (space_request_t r = 0; r < SPACE_REQUESTS; r++) CHECK(give_file(r, 13));
  space_draw(now, frame);
  CHECK(!memcmp(first, frame, sizeof(frame)));

  // Answers that are something else are refused, and leave "--" or nothing.
  CHECK(!give_text(SPACE_KP, "[]") && strstr(err, "no K index"));
  CHECK(!give_text(SPACE_KP, "[{\"time_tag\":\"2026-12-23T21:00:00\",\"kp\":4.67,") && strstr(err, "JSON"));
  CHECK(!give_text(SPACE_SCALES, "{\"0\": {\"R\": {\"Scale\": null}}}"));
  CHECK(!give_text(SPACE_WWV, "<html>Service unavailable</html>\n"));
  CHECK(!give_text(SPACE_SUNSPOTS, "# nothing today\n"));
  CHECK(!give_text(SPACE_WIND, "[{\"proton_speed\": null}]"));
  CHECK(!give_text(SPACE_FIELD, "[]"));
  CHECK(!give_text(SPACE_XRAY, "{\"message\": \"no\"}"));
  space_draw(0, frame);
  CHECK(black(36, 180, 728, 118) < bars / 4); // only the grid
  CHECK(black(0, 48, EPD_WIDTH, 88) < figures);
  CHECK(black(0, 434, EPD_WIDTH, 46) < words / 4);

  // Odd values: a long outlook, a great storm, more K values than are kept.
  static char many[20000];
  size_t used = (size_t)snprintf(many, sizeof(many), "[");
  for (int i = 0; i < 100; i++) {
    used += (size_t)snprintf(many + used, sizeof(many) - used,
                             "%s{\"time_tag\":\"2026-12-%02dT%02d:00:00\",\"kp\":%d.%02d,\"observed\":\"%s\",\"noaa_scale\":null}",
                             i ? "," : "", 10 + i / 8, i % 8 * 3, i % 10, i % 3 * 33, i < 80 ? "observed" : "predicted");
  }
  snprintf(many + used, sizeof(many) - used, "]");
  CHECK(give_text(SPACE_KP, many));
  CHECK(give_text(SPACE_SCALES,
                  "{\"0\":{\"R\":{\"Scale\":\"5\"},\"S\":{\"Scale\":\"4\"},\"G\":{\"Scale\":\"5\"}},"
                  "\"1\":{\"DateStamp\":\"2026-12-23\",\"R\":{\"MinorProb\":\"100\",\"MajorProb\":\"100\"},"
                  "\"S\":{\"Prob\":\"100\"},\"G\":{\"Scale\":\"5\"}},\"2\":{\"DateStamp\":\"not a date\"}}"));
  CHECK(give_text(SPACE_WWV,
                  "Solar flux 312 and estimated planetary A-index 207.\n\n"
                  "Space weather for the next 24 hours is predicted to be extreme. Geomagnetic storms reaching the G5 "
                  "level are expected. Solar radiation storms reaching the S4 level are expected. Radio blackouts "
                  "reaching the R5 level are expected, and this goes on for longer than any screen is wide."));
  CHECK(give_text(SPACE_XRAY, "[{\"current_class\":\"X28.0\",\"max_class\":\"X28.0\"}]"));
  CHECK(give_text(SPACE_WIND, "[{\"proton_speed\": 1850}]"));
  CHECK(give_text(SPACE_FIELD, "[{\"bt\": 60, \"bz_gsm\": -55}]"));
  space_draw(now, frame);
  CHECK(black(36, 180, 728, 118) > bars);
  if (argc > 2) {
    FILE *out = fopen(argv[2], "wb");
    fprintf(out, "P4\n%d %d\n", EPD_WIDTH, EPD_HEIGHT);
    for (size_t i = 0; i < sizeof(frame); i++) fputc(~frame[i] & 0xff, out);
    fclose(out);
  }

  if (failures) return 1;
  printf("test_space: all tests passed\n");
  return 0;
}
