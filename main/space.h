// Space weather screen: the sun and the earth's magnetic field as radio
// cares about them, from NOAA's Space Weather Prediction Center
// (services.swpc.noaa.gov): solar flux, sunspot number, A and K indices,
// X-rays, the solar wind, the K index of the last days and the forecast, and
// NOAA's storm scales. Several small answers, read as they arrive. Plain C on
// gfx.c and jscan.c, so it also builds and runs on the host (see test/).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

typedef enum {
  SPACE_KP,       // the K index, observed and forecast: the screen needs this one
  SPACE_SCALES,   // NOAA's R, S and G scales: now, the last day, the next three
  SPACE_WWV,      // solar flux, A index and the outlook in words
  SPACE_SUNSPOTS, // the sunspot number
  SPACE_WIND,     // solar wind speed
  SPACE_FIELD,    // its magnetic field
  SPACE_XRAY,     // X-ray level and the last flare
  SPACE_REQUESTS
} space_request_t;

// The URL of a request (https only).
const char *space_url(space_request_t request);

// For each request: space_begin (which forgets what the request gave
// before), the answer in pieces as it arrives to space_feed, then space_end,
// which returns false with a short reason in err if the answer was not what
// the request gives. All but SPACE_KP may fail or be left out: the screen
// then shows "--" there.
void space_begin(space_request_t request);
void space_feed(const char *data, size_t len);
bool space_end(char *err, size_t err_size);

// Draws what the requests gave into frame (see gfx.h). `now` (UTC) is shown
// as the time of the data; 0 if not known.
void space_draw(time_t now, uint8_t *frame);
