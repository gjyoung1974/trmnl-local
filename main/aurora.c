#include "aurora.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "gfx.h"
#include "jscan.h"
#include "map.h"

#define RADIANS (M_PI / 180)
#define EDGE 30 // the lowest latitude kept

static uint8_t *grid;   // [latitude from the edge][longitude]: chance of aurora overhead, percent
static bool south;
static double home_lat, home_lon;
static int cell_lon, cell_lat;
static long cells;
static char forecast[24]; // "2026-12-24T00:49:00Z"

static void on_value(void *ctx, const char *path, const char *value, bool is_string) {
  (void)ctx;
  if (strncmp(path, "coordinates[", 12) != 0) {
    if (!strcmp(path, "Forecast Time") && is_string) snprintf(forecast, sizeof(forecast), "%s", value);
    return;
  }
  // "coordinates[123][0]": longitude, [1]: latitude, [2]: the chance there.
  const char *last = strrchr(path, '[');
  int n = atoi(value);
  if (last[1] == '0') cell_lon = n;
  else if (last[1] == '1') cell_lat = n;
  else if (last[1] == '2') {
    int from_edge = (south ? -cell_lat : cell_lat) - EDGE;
    if (from_edge >= 0 && from_edge <= 90 - EDGE && cell_lon >= 0 && cell_lon < 360 && n >= 0) {
      grid[from_edge * 360 + cell_lon] = (uint8_t)(n > 100 ? 100 : n);
      cells++;
    }
  }
}

void aurora_begin(double lat, double lon, uint8_t *work) {
  grid = work;
  memset(grid, 0, AURORA_WORK_SIZE);
  south = lat < 0;
  home_lat = lat;
  home_lon = lon;
  cells = 0;
  forecast[0] = '\0';
  jscan_init(&jscan_shared, on_value, NULL);
}

void aurora_feed(const char *data, size_t len) { jscan_feed(&jscan_shared, data, len); }

// The chance at a place, between the grid's points.
static double chance(double lat, double lon) {
  double row = (south ? -lat : lat) - EDGE;
  if (row < 0) return 0;
  if (row > 90 - EDGE) row = 90 - EDGE;
  lon -= 360 * floor(lon / 360);
  int r0 = (int)row, c0 = (int)lon;
  int r1 = r0 < 90 - EDGE ? r0 + 1 : r0, c1 = (c0 + 1) % 360;
  double fr = row - r0, fc = lon - c0;
  return (grid[r0 * 360 + c0] * (1 - fc) + grid[r0 * 360 + c1] * fc) * (1 - fr) +
         (grid[r1 * 360 + c0] * (1 - fc) + grid[r1 * 360 + c1] * fc) * fr;
}

// The map: the pole in the middle, the place's own longitude straight down,
// latitude EDGE on the circle.
enum { MAP_X = 226, MAP_Y = 262, MAP_R = 210 };

static void project(double lat, double lon, double *x, double *y) {
  double r = (90 - (south ? -lat : lat)) / (90 - EDGE) * MAP_R;
  double a = (lon - home_lon) * RADIANS;
  *x = MAP_X + (south ? -1 : 1) * r * sin(a);
  *y = MAP_Y + r * cos(a);
}

static void coasts(void) {
  const map_point_t *point = map_points;
  const uint16_t *length = map_line_lengths;
  for (int line = 0; line < map_layer_lines[MAP_COAST]; line++, length++) {
    double before_x = 0, before_y = 0;
    bool before_in = false;
    for (int i = 0; i < *length; i++, point++) {
      double lat = point->lat / 100.0, x, y;
      bool in = (south ? -lat : lat) >= EDGE;
      project(lat, point->lon / 100.0, &x, &y);
      if (i > 0 && (in || before_in)) {
        gfx_line((int)lround(before_x), (int)lround(before_y), (int)lround(x), (int)lround(y), 2, GFX_BLACK);
      }
      before_x = x, before_y = y, before_in = in;
    }
  }
}

static void ring(double cx, double cy, double radius, int thickness, bool dotted) {
  int steps = (int)(radius * 7);
  for (int i = 0; i < steps; i++) {
    if (dotted && i % 4) continue;
    double a = i * 2 * M_PI / steps;
    gfx_rect((int)lround(cx + radius * cos(a)), (int)lround(cy + radius * sin(a)), thickness, thickness, GFX_BLACK);
  }
}

// Black for a part of the pixels that grows with the chance: an ordered
// pattern, so that even shades come out even.
static bool dark(int x, int y, double percent) {
  static const uint8_t pattern[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  if (percent < 4) return false; // the model's floor: not worth a speckle
  return percent * 16 / 100 > pattern[y & 3][x & 3] + 0.5 - 1;
}

bool aurora_end(const char *place, uint8_t *frame, char *err, size_t err_size) {
  if (!jscan_complete(&jscan_shared)) {
    snprintf(err, err_size, "answer is not JSON (cut short?)");
    return false;
  }
  if (cells < 360L * (90 - EDGE)) {
    snprintf(err, err_size, "no forecast in the answer");
    return false;
  }
  char text[96];
  gfx_begin(frame);
  gfx_rect(0, 0, EPD_WIDTH, 44, GFX_BLACK);
  gfx_text(&font_title, 14, 5, GFX_LEFT, GFX_WHITE, "Aurora forecast");
  int hour, minute;
  if (sscanf(forecast, "%*d-%*d-%*dT%d:%d", &hour, &minute) == 2) {
    snprintf(text, sizeof(text), "NOAA SWPC, for %02d:%02d UTC", hour, minute);
  } else {
    snprintf(text, sizeof(text), "NOAA SWPC");
  }
  gfx_text(&font_bold, EPD_WIDTH - 14, 11, GFX_RIGHT, GFX_WHITE, text);

  // The chance, pixel by pixel, and the most anywhere.
  double most = 0;
  for (int i = 0; i < AURORA_WORK_SIZE; i++) {
    if (grid[i] > most) most = grid[i];
  }
  gfx_clip(MAP_X - MAP_R, MAP_Y - MAP_R, 2 * MAP_R + 1, 2 * MAP_R + 1);
  for (int y = -MAP_R; y <= MAP_R; y++) {
    for (int x = -MAP_R; x <= MAP_R; x++) {
      double r = sqrt((double)x * x + (double)y * y);
      if (r > MAP_R) continue;
      double lat = 90 - r / MAP_R * (90 - EDGE);
      double lon = home_lon + (south ? -1 : 1) * atan2((double)x, (double)y) / RADIANS;
      if (dark(MAP_X + x, MAP_Y + y, chance(south ? -lat : lat, lon))) gfx_rect(MAP_X + x, MAP_Y + y, 1, 1, GFX_BLACK);
    }
  }
  coasts();
  for (int lat = 40; lat < 90; lat += 20) ring(MAP_X, MAP_Y, (90.0 - lat) / (90 - EDGE) * MAP_R, 1, true);
  gfx_unclip();
  // What is outside the circle goes, and the circle is drawn.
  for (int y = -MAP_R - 2; y <= MAP_R + 2; y++) {
    int half = abs(y) <= MAP_R ? (int)sqrt((double)MAP_R * MAP_R - (double)y * y) : -1;
    gfx_rect(MAP_X - MAP_R - 4, MAP_Y + y, MAP_R + 4 - half - 1, 1, GFX_WHITE);
    gfx_rect(MAP_X + half + 1, MAP_Y + y, MAP_R + 4 - half, 1, GFX_WHITE);
  }
  ring(MAP_X, MAP_Y, MAP_R, 2, false);

  // The place.
  double px, py;
  double shown_lat = fabs(home_lat) < EDGE ? (south ? -EDGE : EDGE) : home_lat; // nearer the equator: on the edge
  project(shown_lat, home_lon, &px, &py);
  gfx_disc((int)px, (int)py, 8, GFX_WHITE);
  gfx_disc((int)px, (int)py, 7, GFX_BLACK);
  gfx_disc((int)px, (int)py, 4, GFX_WHITE);
  gfx_disc((int)px, (int)py, 2, GFX_BLACK);

  // In words and numbers, at the right.
  enum { LEFT = 470, RIGHT = EPD_WIDTH - 14 };
  double here = chance(home_lat, home_lon);
  int y = 60;
  gfx_text_fit(&font_bold, LEFT, y, RIGHT - LEFT, GFX_BLACK, place);
  snprintf(text, sizeof(text), "%.0f%%", here);
  gfx_text(&font_huge, LEFT, y + 22, GFX_LEFT, GFX_BLACK, text);
  // font_huge has digits only: the sign in the title font beside them.
  int digits = (int)strlen(text) - 1;
  text[digits] = '\0';
  int used = gfx_text_width(&font_huge, text);
  gfx_rect(LEFT + used, y + 22, RIGHT - LEFT - used, 100, GFX_WHITE);
  gfx_text(&font_title, LEFT + used + 6, y + 82, GFX_LEFT, GFX_BLACK, "%");
  y += 132;
  gfx_text(&font_text, LEFT, y, GFX_LEFT, GFX_BLACK, "chance of aurora overhead");
  const char *word = here >= 50 ? "Look up tonight!" : here >= 10 ? "Worth a look to the pole." : most >= 50 ? "Active, but far from here." : "Quiet.";
  gfx_text(&font_bold, LEFT, y + 26, GFX_LEFT, GFX_BLACK, word);
  snprintf(text, sizeof(text), "Most anywhere in the %s: %.0f%%", south ? "south" : "north", most);
  gfx_text_fit(&font_text, LEFT, y + 60, RIGHT - LEFT, GFX_BLACK, text);

  // The key.
  y += 100;
  static const int steps[] = {10, 25, 50, 75, 100};
  for (int i = 0; i < 5; i++) {
    int x = LEFT + i * 62;
    for (int j = 0; j < 22; j++) {
      for (int k = 0; k < 40; k++) {
        if (dark(x + k, y + j, steps[i])) gfx_rect(x + k, y + j, 1, 1, GFX_BLACK);
      }
    }
    gfx_line(x, y, x + 40, y, 1, GFX_BLACK), gfx_line(x, y + 22, x + 40, y + 22, 1, GFX_BLACK);
    gfx_line(x, y, x, y + 22, 1, GFX_BLACK), gfx_line(x + 40, y, x + 40, y + 22, 1, GFX_BLACK);
    snprintf(text, sizeof(text), "%d%%", steps[i]);
    gfx_text(&font_text, x + 20, y + 26, GFX_CENTER, GFX_BLACK, text);
  }
  gfx_text_fit(&font_text, LEFT, y + 62, RIGHT - LEFT, GFX_BLACK, "It shows only where the sky");
  gfx_text_fit(&font_text, LEFT, y + 84, RIGHT - LEFT, GFX_BLACK, "is dark and clear. Rings: 40\xc2\xb0,");
  gfx_text_fit(&font_text, LEFT, y + 106, RIGHT - LEFT, GFX_BLACK, "60\xc2\xb0 and 80\xc2\xb0 of latitude.");
  return true;
}
