// Host test for the sun and moon screen (sky.c). The times expected are from
// the ephem library (see README), which this agrees with to a few seconds
// for the sun and a few minutes for the moon. Writes the picture if given a path.
#include <math.h>
#include <stdlib.h>

#include "common.h"
#include "sky.h"

static bool near(time_t got, time_t want, int within) { return got != 0 && labs((long)(got - want)) <= within; }

int main(int argc, char **argv) {
  sky_t sky;
  // Seattle, 23 December 2026, 15:36 local time (UTC-8): a short day and a full moon.
  time_t now = 1798069000;
  sky_compute(now, -8 * 3600, 47.6062, -122.3321, &sky);
  CHECK(sky.day == 1798012800);                                           // midnight local
  CHECK(near(sky.sunrise, 1798041342, 30) && near(sky.sunset, 1798071686, 30)); // 07:55:42 and 16:21:26
  CHECK(near(sky.dawn, 1798039178, 30) && near(sky.dusk, 1798073851, 30));
  CHECK(near(sky.noon, 1798056514, 90) && fabs(sky.noon_height - 18.97) < 0.1);
  CHECK(sky.daylight_s == (int)(sky.sunset - sky.sunrise) && abs(sky.daylight_s - sky.yesterday_s) < 20); // the solstice was two days ago
  CHECK(sky.daylight_s > sky.yesterday_s);
  CHECK(near(sky.moonrise, 1798069639, 240) && near(sky.moonset, 1798041662, 240));
  CHECK(fabs(sky.phase - 178.8) < 1 && sky.lit > 0.99);
  CHECK(near(sky.next_full, 1798076383, 1800) && near(sky.next_new, 1799353462, 1800)); // 24 Dec 01:28 UTC, 7 Jan 20:24 UTC
  CHECK(fabs(sky.sun_height - 5.0) < 0.2 && fabs(sky.moon_height + 2.1) < 0.5);
  CHECK(!strcmp(sky_phase_name(sky.phase), "Full moon"));

  // Tromso: the sun does not set in June and does not rise in December.
  sky_compute(1782000000, 2 * 3600, 69.65, 18.96, &sky);
  CHECK(!sky.sunrise && !sky.sunset && !sky.dawn && sky.daylight_s < 0 && sky.noon_height > 40);
  CHECK(fabs(sky.phase - 79.2) < 1 && fabs(sky.lit - 0.406) < 0.01);
  CHECK(!strcmp(sky_phase_name(sky.phase), "Waxing crescent") || !strcmp(sky_phase_name(sky.phase), "First quarter"));
  sky_compute(now, 3600, 69.65, 18.96, &sky);
  CHECK(!sky.sunrise && !sky.sunset && sky.noon_height < 0 && sky.dawn && sky.dusk); // but there is twilight
  CHECK(!sky.moonrise && !sky.moonset && sky.moon_height > 0);                       // and the full moon stays up

  static const char *const names[] = {"New moon",  "Waxing crescent", "First quarter", "Waxing gibbous",
                                      "Full moon", "Waning gibbous",  "Last quarter",  "Waning crescent"};
  static const double at[] = {0, 45, 90, 135, 180, 225, 270, 315};
  for (int i = 0; i < 8; i++) CHECK(!strcmp(sky_phase_name(at[i]), names[i]));
  CHECK(!strcmp(sky_phase_name(359), "New moon") && !strcmp(sky_phase_name(8), "Waxing crescent"));

  // The screen: the sun at the left, the moon at the right.
  sky_draw(now, -8 * 3600, "", "Seattle, Washington", 47.6062, -122.3321, frame);
  if (argc > 1) save(argv[1]);
  CHECK(black(0, 0, EPD_WIDTH, 44) > 25000);
  CHECK(black(40, 262, 410, 172) > 4000); // the sun's curve and the night under it
  CHECK(black(552, 62, 178, 178) > 800 && black(590, 100, 100, 100) == 0); // a full moon: an empty ring
  int full = black(556, 66, 170, 170);
  sky_draw(now + 14 * 86400 + 40000, -8 * 3600, "", "Seattle, Washington", 47.6062, -122.3321, frame);
  CHECK(black(556, 66, 170, 170) > full + 9000); // a new moon: the disc is dark
  // Half moons: the lit side is the right one in the north when waxing, the left one in the south.
  time_t quarter = now - 7 * 86400;
  sky_compute(quarter, 0, 47.6, -122.3, &sky);
  CHECK(fabs(sky.phase - 90) < 12);
  sky_draw(quarter, 0, "UTC", "North", 47.6, -122.3, frame);
  CHECK(black(570, 80, 60, 140) > 3000 && black(660, 110, 50, 80) == 0);
  sky_draw(quarter, 0, "UTC", "South", -47.6, -122.3, frame);
  CHECK(black(650, 80, 60, 140) > 3000 && black(580, 110, 50, 80) == 0);
  // Anywhere, any time: nothing falls over.
  for (int i = 0; i < 60; i++) {
    sky_draw(now + i * 517001, (i % 27 - 12) * 3600, i % 2 ? "UTC" : "", "A place with a long name, in a far country, somewhere",
             -90 + i * 3.05, -180 + i * 6.1, frame);
    CHECK(black(0, 0, EPD_WIDTH, 44) > 20000);
  }

  if (failures) return 1;
  printf("test_sky: all tests passed\n");
  return 0;
}
