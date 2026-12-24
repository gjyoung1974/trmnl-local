// Host test for the aurora screen (aurora.c). The real answer is nearly a
// megabyte, so one of the same form is made here: an oval of aurora round
// each pole. Writes the picture if given a path.
#include <math.h>
#include <stdlib.h>

#include "aurora.h"
#include "common.h"

static char answer[1100000];
static size_t answer_len;
static uint8_t work[AURORA_WORK_SIZE];
static char err[96];

// An oval centred 67 degrees from the equator, `peak` percent at its best,
// strongest at longitude 180.
static void make(int peak, int rows_from) {
  answer_len = (size_t)snprintf(answer, sizeof(answer),
                                "{\"Observation Time\": \"2026-12-23T23:57:00Z\", \"Forecast Time\": \"2026-12-24T00:49:00Z\", "
                                "\"Data Format\": \"[Longitude, Latitude, Aurora]\", \"coordinates\": [");
  for (int lon = 0; lon < 360; lon++) {
    for (int lat = rows_from; lat <= 90; lat++) {
      double off = (abs(lat) - 67) / 5.0, side = 0.6 + 0.4 * cos((lon - 180) * M_PI / 180);
      int value = (int)(peak * side * exp(-off * off));
      answer_len += (size_t)snprintf(answer + answer_len, sizeof(answer) - answer_len, "%s[%d, %d, %d]",
                                     lon || lat > rows_from ? ", " : "", lon, lat, value);
    }
  }
  answer_len += (size_t)snprintf(answer + answer_len, sizeof(answer) - answer_len, "], \"type\": \"MultiPoint\"}");
}

static bool draw(double lat, double lon, const char *place, size_t piece, size_t len) {
  aurora_begin(lat, lon, work);
  for (size_t i = 0; i < len; i += piece) aurora_feed(answer + i, len - i < piece ? len - i : piece);
  return aurora_end(place, frame, err, sizeof(err));
}

int main(int argc, char **argv) {
  make(90, -90);
  CHECK(answer_len > 800000);
  // From Fairbanks, under the oval; the map has its meridian (148 W) pointing down.
  CHECK(draw(64.84, -147.72, "Fairbanks, Alaska", 512, answer_len));
  if (argc > 1) save(argv[1]);
  CHECK(black(0, 0, EPD_WIDTH, 44) > 25000);
  int top = black(196, 167, 60, 30), bottom = black(196, 327, 60, 30); // on the oval: far side and near side
  CHECK(bottom > 60 * 30 * 0.5 && top > 60 * 30 * 0.1 && bottom > top * 3 / 2); // 148 W is near the strong side
  CHECK(black(216, 252, 20, 20) < 60);                                      // little at the pole itself
  CHECK(black(470, 80, 200, 110) > 4000);                                   // a large number: the chance overhead
  static uint8_t first[GFX_FRAME_SIZE];
  memcpy(first, frame, sizeof(frame));
  CHECK(draw(64.84, -147.72, "Fairbanks, Alaska", 37, answer_len) && !memcmp(first, frame, sizeof(frame)));

  // From far south of it the number is small, and from the tropics the mark sits on the edge.
  CHECK(draw(47.6062, -122.3321, "Seattle, Washington", 4096, answer_len));
  int seattle = black(470, 80, 200, 110);
  CHECK(seattle > 800 && seattle < 4000); // one digit
  CHECK(draw(1.35, 103.8, "Singapore", 4096, answer_len));
  CHECK(black(216, 462, 20, 14) > 60);
  // The south: the same oval round the other pole.
  CHECK(draw(-45.87, 170.5, "Dunedin", 4096, answer_len));
  CHECK(black(196, 327, 60, 30) > 60 * 30 * 0.3);
  // A quiet night: next to nothing on the map but coasts and rings.
  make(3, -90);
  CHECK(draw(64.84, -147.72, "Fairbanks, Alaska", 4096, answer_len));
  CHECK(black(196, 327, 60, 30) < bottom / 3);

  // Cut short, a part of the grid only, and something else altogether.
  make(90, -90);
  CHECK(!draw(64.84, -147.72, "Fairbanks, Alaska", 4096, answer_len / 2) && strstr(err, "JSON"));
  make(90, 60);
  CHECK(!draw(64.84, -147.72, "Fairbanks, Alaska", 4096, answer_len) && strstr(err, "no forecast"));
  answer_len = (size_t)snprintf(answer, sizeof(answer), "{\"coordinates\": [[0, 0], [\"a\", 500, -3], [400, 95, 200], 7], \"x\": null}");
  CHECK(!draw(64.84, -147.72, "Fairbanks, Alaska", 3, answer_len));

  if (failures) return 1;
  printf("test_aurora: all tests passed\n");
  return 0;
}
