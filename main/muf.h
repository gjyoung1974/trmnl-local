// MUF map screen: the maximum usable frequency for a 3000 km path over the
// world, as contour lines at the amateur bands, from prop.kc2g.com, with the
// night side of the earth shaded. The contours are far larger than the memory
// to spare, so they are drawn as they arrive (jscan.c). Plain C on gfx.c,
// map.c and jscan.c, so it also builds and runs on the host (see test/).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define MUF_URL "https://prop.kc2g.com/renders/current/mufd-normal-now.geojson"

// Starts the drawing into frame (see gfx.h): the night side at the time `now`
// (UTC; 0 if not known: no night then) and the map.
void muf_begin(time_t now, uint8_t *frame);

// The answer to MUF_URL, in pieces as it arrives.
void muf_feed(const char *data, size_t len);

// Finishes the drawing, with a mark at the home position. False with a short
// reason in err if the answer was not contours.
bool muf_end(double home_lat, double home_lon, char *err, size_t err_size);
