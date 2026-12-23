// Host tests for main/weather.c: draws test/forecast.json (a saved
// open-meteo.com answer for Seattle) and checks the frame it gives; the look
// is checked by eye in out/weather.pbm. Run with `make test`.
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "weather.h"

static int failures;

#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      failures++; \
    } \
  } while (0)

static char json[16384];
static uint8_t frame[GFX_FRAME_SIZE], other[GFX_FRAME_SIZE];

static bool black(const uint8_t *fb, int x, int y) { return !(fb[y * (EPD_WIDTH / 8) + x / 8] & (0x80 >> (x % 8))); }

// Black pixels in a rectangle.
static int ink(const uint8_t *fb, int x0, int y0, int width, int height) {
  int n = 0;
  for (int y = y0; y < y0 + height; y++) {
    for (int x = x0; x < x0 + width; x++) n += black(fb, x, y);
  }
  return n;
}

static void write_pbm(const char *path, const uint8_t *fb) {
  FILE *f = fopen(path, "wb");
  if (!f) {
    perror(path);
    exit(1);
  }
  fprintf(f, "P4\n%d %d\n", EPD_WIDTH, EPD_HEIGHT);
  for (size_t i = 0; i < GFX_FRAME_SIZE; i++) fputc(~fb[i] & 0xff, f); // PBM: 1 = black
  fclose(f);
}

static void test_url(void) {
  char url[640], small[100];
  int len = weather_url(url, sizeof(url), 47.6062, -122.3321, true);
  CHECK(len == (int)strlen(url));
  CHECK(len < 1000); // has to fit the HTTP client's send buffer (net.c)
  CHECK(strstr(url, "latitude=47.6062&longitude=-122.3321&"));
  CHECK(strstr(url, "temperature_unit=fahrenheit"));
  weather_url(url, sizeof(url), 48.85, 2.35, false);
  CHECK(!strstr(url, "fahrenheit"));
  CHECK(weather_url(small, sizeof(small), 0, 0, false) == -1);
}

static void test_draw(const char *pbm_path) {
  char err[64] = "";
  bool ok = weather_draw(json, "Seattle, Washington", true, frame, err, sizeof(err));
  CHECK(ok);
  if (!ok) {
    printf("  %s\n", err);
    return;
  }
  // The title bar is black with white text in it; below it the page is
  // white with something drawn in each section.
  CHECK(black(frame, 2, 2) && black(frame, EPD_WIDTH - 3, 40));
  CHECK(ink(frame, 0, 0, EPD_WIDTH, 44) < EPD_WIDTH * 44);
  CHECK(!black(frame, 2, 50) && !black(frame, EPD_WIDTH - 3, EPD_HEIGHT - 1));
  CHECK(ink(frame, 14, 56, 136, 136) > 1000);                  // the big icon
  CHECK(ink(frame, 168, 64, 250, 100) > 3000);                 // the temperature
  CHECK(ink(frame, 430, 56, 360, 150) > 1000);                 // conditions
  CHECK(ink(frame, 0, 206, EPD_WIDTH, 146) > 2000);            // hourly graph
  for (int day = 0; day < 7; day++) CHECK(ink(frame, day * 114, 358, 114, 120) > 500);
  if (pbm_path) write_pbm(pbm_path, frame);

  // The same input gives the same frame: the device redraws only on a change.
  CHECK(weather_draw(json, "Seattle, Washington", true, other, err, sizeof(err)));
  CHECK(!memcmp(frame, other, sizeof(frame)));

  // Metric units and a long name change the picture but still draw.
  CHECK(weather_draw(json, "A very long place name that cannot possibly fit beside the date in the title bar", false,
                     other, err, sizeof(err)));
  CHECK(memcmp(frame, other, sizeof(frame)));
}

static void test_place(void) {
  char url[200], err[64];
  weather_place_t place;
  CHECK(weather_place_url(url, sizeof(url), " San Jos\303\251 , Costa Rica") > 0);
  CHECK(strstr(url, "name=San%20Jos%C3%A9") && !strstr(url, "Costa"));
  CHECK(weather_place_url(url, 20, "x") == -1);

  const char *answer =
      "{\"results\":["
      "{\"name\":\"Portland\",\"latitude\":45.52,\"longitude\":-122.68,\"country_code\":\"US\","
      "\"country\":\"United States\",\"admin1\":\"Oregon\"},"
      "{\"name\":\"Portland\",\"latitude\":43.66,\"longitude\":-70.26,\"country_code\":\"US\","
      "\"country\":\"United States\",\"admin1\":\"Maine\"},"
      "{\"name\":\"Portland\",\"latitude\":-38.34,\"longitude\":141.6,\"country_code\":\"AU\","
      "\"country\":\"Australia\",\"admin1\":\"Victoria\"}]}";
  CHECK(weather_place_parse(answer, "Portland", &place, err, sizeof(err)));
  CHECK(!strcmp(place.name, "Portland, Oregon") && place.imperial && place.latitude == 45.52);
  CHECK(weather_place_parse(answer, "portland, maine", &place, err, sizeof(err)));
  CHECK(!strcmp(place.name, "Portland, Maine") && place.longitude == -70.26);
  CHECK(weather_place_parse(answer, "Portland, Victoria, AU", &place, err, sizeof(err)));
  CHECK(!strcmp(place.name, "Portland, Victoria") && !place.imperial);
  CHECK(weather_place_parse(answer, "Portland, Mars", &place, err, sizeof(err))); // no match: the first
  CHECK(!strcmp(place.name, "Portland, Oregon"));

  CHECK(!weather_place_parse("{\"generationtime_ms\":0.5}", "Nowhere", &place, err, sizeof(err)));
  CHECK(strstr(err, "no place"));
  CHECK(!weather_place_parse("{\"results\":[{\"na", "x", &place, err, sizeof(err)));
}

static void test_bad_answers(void) {
  char err[64];
  memset(frame, 0xa5, sizeof(frame));
  memcpy(other, frame, sizeof(frame));
  CHECK(!weather_draw("{\"error\":true}", "x", true, frame, err, sizeof(err)));
  CHECK(strstr(err, "no forecast"));
  json[strlen(json) / 2] = '\0'; // cut short, as when it does not fit the buffer
  CHECK(!weather_draw(json, "x", true, frame, err, sizeof(err)));
  CHECK(strstr(err, "not JSON"));
  CHECK(!weather_draw("", "x", true, frame, err, sizeof(err)));
  CHECK(!memcmp(frame, other, sizeof(frame))); // a bad answer leaves the frame alone

  // Missing values and arrays leave gaps, not crashes.
  const char *sparse = "{\"current\":{\"time\":\"2026-02-28T23:59\"},\"hourly\":{},"
                       "\"daily\":{\"time\":[\"2026-02-28\",\"2026-03-01\"],\"temperature_2m_max\":[null,3]}}";
  CHECK(weather_draw(sparse, "", false, frame, err, sizeof(err)));
  const char *odd = "{\"utc_offset_seconds\":-28800,\"current\":{\"time\":\"2026-02-28T23:59\",\"temperature_2m\":-140,"
                    "\"weather_code\":4242,\"wind_direction_10m\":-720},"
                    "\"hourly\":{\"time\":[\"2026-03-01T00:00\",\"2026-03-01T01:00\",7,\"2026-03-01T03:00\"],"
                    "\"temperature_2m\":[1e9,-1e9,\"x\"],\"precipitation_probability\":[500,-5]},"
                    "\"daily\":{\"time\":[1,2,3,4,5,6,7,8,9],\"weather_code\":[\"rain\"]}}";
  CHECK(weather_draw(odd, "x", true, frame, err, sizeof(err)));
}

int main(int argc, char **argv) {
  FILE *f = fopen("forecast.json", "rb");
  if (!f) {
    perror("forecast.json");
    return 1;
  }
  json[fread(json, 1, sizeof(json) - 1, f)] = '\0';
  fclose(f);

  test_url();
  test_draw(argc > 1 ? argv[1] : NULL);
  test_place();
  test_bad_answers(); // last: it cuts json short
  printf(failures ? "%d FAILED\n" : "all tests passed\n", failures);
  return failures != 0;
}
