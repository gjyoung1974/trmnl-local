#include "map.h"

#include <math.h>
#include <stdlib.h>

#include "gfx.h"

#define RADIANS (M_PI / 180)

// The whole world is shown from here down to WORLD_SOUTH: nobody lives above.
#define WORLD_NORTH 84.0
#define WORLD_SOUTH (-58.0)

static void world(map_view_t *view) {
  view->lon_left = -180;
  view->lat_top = WORLD_NORTH;
  view->x_scale = view->width / 360.0;
  view->y_scale = view->height / (WORLD_NORTH - WORLD_SOUTH);
}

void map_fit(map_view_t *view, int x, int y, int width, int height, const map_place_t *places, int count) {
  *view = (map_view_t){.x = x, .y = y, .width = width, .height = height};
  if (count < 1) {
    world(view);
    return;
  }
  double south = places[0].lat, north = south, west = places[0].lon, east = west;
  for (int i = 1; i < count; i++) {
    if (places[i].lat < south) south = places[i].lat;
    if (places[i].lat > north) north = places[i].lat;
    if (places[i].lon < west) west = places[i].lon;
    if (places[i].lon > east) east = places[i].lon;
  }

  // Some room around the places, and not closer than a country or so.
  double lat_span = (north - south) * 1.2, lon_span = (east - west) * 1.2;
  if (lat_span < 12) lat_span = 12;
  if (lon_span < 24) lon_span = 24;
  double lat_mid = (north + south) / 2, lon_mid = (east + west) / 2;

  // A degree of longitude is narrower than one of latitude away from the
  // equator: scale it so that the middle of the map has the right shape.
  double squeeze = cos(lat_mid * RADIANS);
  if (squeeze < 0.3) squeeze = 0.3;
  double y_scale = height / lat_span;
  if (width / (lon_span * squeeze) < y_scale) y_scale = width / (lon_span * squeeze);
  double x_scale = y_scale * squeeze;
  if (width / x_scale > 300 || height / y_scale > WORLD_NORTH - WORLD_SOUTH) {
    world(view); // nearly everything: show everything
    return;
  }
  view->x_scale = x_scale;
  view->y_scale = y_scale;
  view->lon_left = lon_mid - width / x_scale / 2;
  view->lat_top = lat_mid + height / y_scale / 2;
  if (view->lat_top > 90) view->lat_top = 90;
  if (view->lat_top - height / y_scale < -90) view->lat_top = -90 + height / y_scale;
}

// Pixel position, also for places outside the view.
static void position(const map_view_t *view, double lat, double lon, int *x, int *y) {
  *x = view->x + (int)lround((lon - view->lon_left) * view->x_scale);
  *y = view->y + (int)lround((view->lat_top - lat) * view->y_scale);
}

bool map_project(const map_view_t *view, double lat, double lon, int *x, int *y) {
  position(view, lat, lon, x, y);
  return *x >= view->x && *x < view->x + view->width && *y >= view->y && *y < view->y + view->height;
}

// A line, unless it is wholly to one side of the view.
static void segment(const map_view_t *view, int x0, int y0, int x1, int y1, gfx_color_t color) {
  int right = view->x + view->width, bottom = view->y + view->height;
  if ((x0 < view->x && x1 < view->x) || (x0 >= right && x1 >= right)) return;
  if ((y0 < view->y && y1 < view->y) || (y0 >= bottom && y1 >= bottom)) return;
  gfx_line(x0, y0, x1, y1, 1, color);
}

void map_draw(const map_view_t *view, bool borders) {
  gfx_clip(view->x, view->y, view->width, view->height);
  const map_point_t *point = map_points;
  const uint16_t *length = map_line_lengths;
  // Borders first and in grey, so that the coast is drawn over them.
  static const map_layer_t order[] = {MAP_STATES, MAP_BORDERS, MAP_COAST};
  for (int pass = 0; pass < MAP_LAYERS; pass++) {
    point = map_points;
    length = map_line_lengths;
    for (int layer = 0; layer < MAP_LAYERS; layer++) {
      for (int line = 0; line < map_layer_lines[layer]; line++, length++) {
        if (layer == (int)order[pass] && (borders || layer == MAP_COAST)) {
          int x0, y0, x1, y1;
          position(view, point[0].lat / 100.0, point[0].lon / 100.0, &x0, &y0);
          for (int i = 1; i < *length; i++, x0 = x1, y0 = y1) {
            position(view, point[i].lat / 100.0, point[i].lon / 100.0, &x1, &y1);
            segment(view, x0, y0, x1, y1, layer == MAP_COAST ? GFX_BLACK : GFX_GRAY);
          }
        }
        point += *length;
      }
    }
  }
}

void map_path(const map_view_t *view, map_place_t from, map_place_t to) {
  enum { STEPS = 16 };
  // Along the great circle: interpolate between the two places as vectors
  // from the centre of the earth.
  double a[3] = {cos(from.lat * RADIANS) * cos(from.lon * RADIANS), cos(from.lat * RADIANS) * sin(from.lon * RADIANS),
                 sin(from.lat * RADIANS)};
  double b[3] = {cos(to.lat * RADIANS) * cos(to.lon * RADIANS), cos(to.lat * RADIANS) * sin(to.lon * RADIANS),
                 sin(to.lat * RADIANS)};
  double dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
  double angle = acos(dot > 1 ? 1 : dot < -1 ? -1 : dot);
  if (angle < 1e-6 || angle > M_PI - 1e-6) return; // the same place, or opposite ones: no single path

  int last_x = 0, last_y = 0;
  for (int i = 0; i <= STEPS; i++) {
    double t = (double)i / STEPS;
    double wa = sin((1 - t) * angle) / sin(angle), wb = sin(t * angle) / sin(angle);
    double p[3] = {wa * a[0] + wb * b[0], wa * a[1] + wb * b[1], wa * a[2] + wb * b[2]};
    double lat = atan2(p[2], sqrt(p[0] * p[0] + p[1] * p[1])) / RADIANS, lon = atan2(p[1], p[0]) / RADIANS;
    int x, y;
    position(view, lat, lon, &x, &y);
    // A path across the 180th meridian leaves on one side and comes back on
    // the other: do not join the two.
    if (i > 0 && abs(x - last_x) < view->width / 2) segment(view, last_x, last_y, x, y, GFX_GRAY);
    last_x = x;
    last_y = y;
  }
}
