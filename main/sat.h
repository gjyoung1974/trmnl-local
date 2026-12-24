// Satellite passes screen: when chosen satellites (the space station, the
// amateur radio ones) next pass over a place, how high and from where to
// where, with the next pass drawn on a chart of the sky. The orbits come
// from CelesTrak as two-line elements and are worked out on the device
// (orbit.c). Passes stay right for many hours, so the list is made once and
// kept: most showings need no network. Plain C on gfx.c and orbit.c, so it
// also builds and runs on the host (see test/).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

// The elements of the amateur radio satellites, the space station among them.
#define SAT_URL "https://celestrak.org/NORAD/elements/gp.php?GROUP=amateur&FORMAT=tle"

#define SAT_WANTED 8  // satellites looked for at most
#define SAT_PASSES 12 // passes kept
#define SAT_HOURS  24 // how far ahead passes are looked for
#define SAT_LOWEST 10 // degrees: passes that stay lower are left out

typedef struct {
  char name[12];
  uint32_t rise, peak, set;         // seconds since 1970; rise is when the search began for a pass under way
  int16_t rise_az, peak_az, set_az; // degrees clockwise from north
  int16_t height;                   // degrees above the horizon at the peak
} sat_pass_t;

// The list, which the caller keeps (through sleep, if it can).
typedef struct {
  uint32_t made;     // when; 0: never
  int32_t lat, lon;  // where for, in 1/10000 degree
  uint32_t wanted;   // a checksum of the satellites asked for
  int16_t count, found; // passes, and satellites that were in the answer
  sat_pass_t pass[SAT_PASSES];
} sat_passes_t;

// Whether the list is still good to show: made for this place and these
// satellites (catalogue numbers, as in "25544, 27607"), not more than 12
// hours ago, and with passes still to come or none found at all.
bool sat_fresh(const sat_passes_t *passes, const char *wanted, double lat, double lon, time_t now);

// To make the list anew: sat_begin, the answer to SAT_URL in pieces as it
// arrives to sat_feed (each wanted satellite's passes are worked out as its
// elements come, which takes a moment), then sat_end, which returns false
// with a short reason in err if none of the wanted satellites was there.
void sat_begin(sat_passes_t *passes, const char *wanted, double lat, double lon, time_t now);
void sat_feed(const char *data, size_t len);
bool sat_end(char *err, size_t err_size);

// Draws the passes still to come into frame (see gfx.h). `zone` names the
// time shown when it is not local time ("UTC"); NULL or "" for local time.
void sat_draw(const sat_passes_t *passes, time_t now, int utc_offset_s, const char *zone, const char *place, uint8_t *frame);
