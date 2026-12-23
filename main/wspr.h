// WSPR map screen: where a station's WSPR transmissions were received, from
// the wspr.live database, drawn on a map. Plain C on gfx.c and map.c, so it
// also builds and runs on the host (see test/).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Writes the URL of the query for a call sign: the receivers, bands and totals
// of the 24 hours up to its latest spot (looking back 30 days). Returns the
// length, or -1 if it does not fit or the call sign is not one.
int wspr_url(char *url, size_t cap, const char *callsign);

// Draws the answer (NUL terminated, tab separated) into frame (see gfx.h).
// `miles` shows distances in miles, not km. False with a short reason in err,
// and the frame left alone, if the answer is not what the query gives.
bool wspr_draw(const char *answer, const char *callsign, bool miles, uint8_t *frame, char *err, size_t err_size);
