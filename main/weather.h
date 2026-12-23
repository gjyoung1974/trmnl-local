// Weather forecast screen: builds the open-meteo.com requests and turns the
// JSON answers into a drawing of the forecast, or into a place. Plain C on
// gfx.c and cJSON, so it also builds and runs on the host (see test/).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Writes the forecast URL for a position. `imperial` asks for Fahrenheit and
// mph instead of Celsius and km/h. Returns the length, or -1 if it does not fit.
int weather_url(char *url, size_t cap, double latitude, double longitude, bool imperial);

// Draws the JSON answer (NUL terminated) as a screen titled `place` into
// frame (see gfx.h). Use the same `imperial` as for the URL. False with a
// short reason in err, and the frame left alone, if the answer is no forecast.
bool weather_draw(const char *json, const char *place, bool imperial, uint8_t *frame, char *err, size_t err_size);

// ---- looking a place up by name ---------------------------------------------

typedef struct {
  char name[64]; // "Portland, Maine"
  double latitude, longitude;
  bool imperial; // the place is in a country that uses Fahrenheit
} weather_place_t;

// Writes the lookup URL for a query such as "Portland" or "Portland, Maine".
// Returns the length, or -1 if it does not fit.
int weather_place_url(char *url, size_t cap, const char *query);

// Picks the place from the JSON answer: the first one whose region or country
// matches what follows the comma in the query, else the first one. False with
// a short reason in err if there is none.
bool weather_place_parse(const char *json, const char *query, weather_place_t *place, char *err, size_t err_size);
