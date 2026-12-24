// Sun and moon screen: sunrise and sunset, twilight, the sun's path through
// the day, the moon's phase as a picture, its rising and setting and the
// next new and full moon. All worked out on the device from the time and the
// place (low-precision formulas: good to a minute or two). Plain C on gfx.c,
// so it also builds and runs on the host (see test/).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

// What is worked out for a day at a place. Times are seconds since 1970;
// 0 for what does not happen that day (no sunrise in the polar night).
typedef struct {
  time_t day;                   // local midnight, the start of the day
  time_t sunrise, sunset;       // upper edge on the horizon
  time_t dawn, dusk;            // civil twilight: the sun 6 degrees down
  time_t noon;                  // the sun at its highest
  double noon_height;           // degrees above the horizon then
  int daylight_s, yesterday_s;  // from sunrise to sunset, today and the day before
  time_t moonrise, moonset;
  double phase;                 // 0 new, 90 first quarter, 180 full, 270 last quarter
  double lit;                   // the part of the disc that is lit, 0 to 1
  time_t next_new, next_full;
  double sun_height, moon_height; // degrees above the horizon now
} sky_t;

// `utc_offset_s`: local time is UTC plus this.
void sky_compute(time_t now, int utc_offset_s, double lat, double lon, sky_t *sky);

// The height of the sun, in degrees above the horizon (without refraction).
double sky_sun_height(time_t when, double lat, double lon);

// What the phase is called: "Waxing gibbous".
const char *sky_phase_name(double phase);

// Draws the screen into frame (see gfx.h). `zone` names the time shown, for
// when it is not local time ("UTC"); NULL or "" for local time.
void sky_draw(time_t now, int utc_offset_s, const char *zone, const char *place, double lat, double lon, uint8_t *frame);
