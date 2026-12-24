// Aurora screen: NOAA's forecast of where the aurora is likely in the next
// half hour to hour (the OVATION model), drawn on a map of the top of the
// world, or of the bottom for places in the south, with the place marked.
// The answer is nearly a megabyte: it is read as it arrives (jscan.c) into a
// small grid in a work area the caller lends. Plain C on gfx.c and jscan.c,
// so it also builds and runs on the host (see test/).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AURORA_URL "https://services.swpc.noaa.gov/json/ovation_aurora_latest.json"
#define AURORA_WORK_SIZE (360 * 61) // a value for each degree, from 30 degrees to the pole

// aurora_begin, the answer in pieces as it arrives to aurora_feed, then
// aurora_end, which draws the screen into frame (see gfx.h) and returns
// false with a short reason in err if the answer was not a forecast.
void aurora_begin(double lat, double lon, uint8_t *work);
void aurora_feed(const char *data, size_t len);
bool aurora_end(const char *place, uint8_t *frame, char *err, size_t err_size);
