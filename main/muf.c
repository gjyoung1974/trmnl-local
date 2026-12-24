#include "muf.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "gfx.h"
#include "jscan.h"
#include "map.h"

#define RADIANS (M_PI / 180)

//   0 ..  44  title bar
//  44 .. 372  map: night side, coasts, contours with their MHz
// 378 .. 480  what the numbers mean: the band each contour stands for
enum { MAP_TOP = 44, MAP_HEIGHT = 328, FOOT = 380 };

#define MAX_POINTS 1024 // of one contour held at a time (the longest have some 800)
#define MAX_LABELS 48
#define LABEL_EVERY 230 // pixels along a contour

static map_view_t view;
#define scan jscan_shared // one answer is read at a time
static time_t drawn_at;

static struct {
  int16_t x, y;
} point[MAX_POINTS];
static int point_count;
static int feature;     // index of the contour being read; -1 before the first
static double level;    // its MHz; 0 if not known (yet)
static double lon;      // of the point being read
static bool have_lon;
static int contours;    // drawn so far
static int since_label; // pixels along the contour since its last label

static struct {
  int16_t x, y;
  uint8_t mhz;
} label[MAX_LABELS];
static int label_count;

// ---- night ------------------------------------------------------------------

// Where the sun is overhead.
static void subsolar(time_t now, double *lat, double *lon_out) {
  double days = now / 86400.0 - 10957.5; // since noon on 1 January 2000
  double mean = fmod(357.529 + 0.98560028 * days, 360) * RADIANS;
  double ecliptic = fmod(280.459 + 0.98564736 * days, 360) * RADIANS + (1.915 * sin(mean) + 0.020 * sin(2 * mean)) * RADIANS;
  double tilt = 23.439 * RADIANS;
  double ascension = atan2(cos(tilt) * sin(ecliptic), cos(ecliptic));
  *lat = asin(sin(tilt) * sin(ecliptic)) / RADIANS;
  double sidereal = fmod(280.46061837 + 360.98564736629 * days, 360); // Greenwich, degrees
  double l = ascension / RADIANS - sidereal;
  *lon_out = l - 360 * floor((l + 180) / 360);
}

// Tints the part of the map where the sun is below the horizon.
static void shade_night(time_t now) {
  double sun_lat, sun_lon;
  subsolar(now, &sun_lat, &sun_lon);
  if (fabs(sun_lat) < 0.01) sun_lat = 0.01; // at the equinox the edge is a pole to pole line
  for (int x = view.x; x < view.x + view.width; x++) {
    double hour = ((x - view.x) / view.x_scale + view.lon_left - sun_lon) * RADIANS;
    // The latitude where the sun is on the horizon at this longitude; night
    // is on the side away from the sun's own latitude.
    double edge = atan(-cos(hour) / tan(sun_lat * RADIANS)) / RADIANS;
    int y = view.y + (int)lround((view.lat_top - edge) * view.y_scale);
    if (y < view.y) y = view.y;
    if (y > view.y + view.height) y = view.y + view.height;
    if (sun_lat > 0) {
      gfx_rect(x, y, 1, view.y + view.height - y, GFX_LIGHT); // dark towards the south
    } else {
      gfx_rect(x, view.y, 1, y - view.y, GFX_LIGHT);
    }
  }
}

// ---- contours ---------------------------------------------------------------

static bool on_map(int x, int y) {
  return x >= view.x + 16 && x < view.x + view.width - 16 && y >= view.y + 12 && y < view.y + view.height - 12;
}

// Draws the points held, and notes where its labels go. The last point stays,
// to join up with what follows if the contour is longer than the buffer.
static void flush(bool end_of_contour) {
  for (int i = 1; i < point_count; i++) {
    int dx = point[i].x - point[i - 1].x, dy = point[i].y - point[i - 1].y;
    if (abs(dx) > view.width / 2) continue; // across the edge of the map
    gfx_line(point[i - 1].x, point[i - 1].y, point[i].x, point[i].y, 2, GFX_BLACK);
    since_label += abs(dx) > abs(dy) ? abs(dx) : abs(dy);
    if (since_label >= LABEL_EVERY && level > 0 && label_count < MAX_LABELS && on_map(point[i].x, point[i].y)) {
      label[label_count].x = point[i].x;
      label[label_count].y = point[i].y;
      label[label_count++].mhz = (uint8_t)level;
      since_label = 0;
    }
  }
  if (point_count > 0) {
    point[0] = point[point_count - 1];
    point_count = end_of_contour ? 0 : 1;
  }
  if (end_of_contour) {
    contours++;
    level = 0;
    since_label = LABEL_EVERY / 2; // the first label comes early: short contours get one too
  }
}

static void on_value(void *ctx, const char *path, const char *value, bool is_string) {
  (void)ctx;
  int f, n, axis;
  if (sscanf(path, "features[%d].", &f) != 1) return;
  if (f != feature) { // a new contour: the one before is complete
    if (feature >= 0) flush(true);
    feature = f;
    have_lon = false;
  }
  if (sscanf(path, "features[%*d].geometry.coordinates[%d][%d]", &n, &axis) == 2 && !is_string) {
    if (axis == 0) {
      lon = atof(value);
      have_lon = true;
    } else if (axis == 1 && have_lon) {
      int x, y;
      map_project(&view, atof(value), lon, &x, &y);
      if (point_count == MAX_POINTS) flush(false);
      point[point_count].x = (int16_t)x;
      point[point_count++].y = (int16_t)y;
      have_lon = false;
    }
  } else if (strstr(path, "].properties.level-value") && !is_string) {
    level = atof(value);
    if (level < 1 || level > 99) level = 0;
  }
}

void muf_begin(time_t now, uint8_t *frame) {
  drawn_at = now;
  point_count = label_count = contours = 0;
  feature = -1;
  level = 0;
  since_label = LABEL_EVERY / 2;
  jscan_init(&scan, on_value, NULL);

  gfx_begin(frame);
  map_fit(&view, 0, MAP_TOP, EPD_WIDTH, MAP_HEIGHT, NULL, 0);
  gfx_clip(view.x, view.y, view.width, view.height);
  if (now > 0) shade_night(now);
  map_draw(&view, false);
}

void muf_feed(const char *data, size_t len) { jscan_feed(&scan, data, len); }

// The amateur band a contour level stands for.
static const struct {
  int mhz;
  const char *band;
} bands[] = {{7, "40m"}, {10, "30m"}, {14, "20m"}, {18, "17m"}, {21, "15m"}, {24, "12m"}, {28, "10m"}};

bool muf_end(double home_lat, double home_lon, char *err, size_t err_size) {
  if (feature >= 0) flush(true);
  if (!jscan_complete(&scan) || contours == 0) {
    gfx_unclip();
    snprintf(err, err_size, "%s", jscan_complete(&scan) ? "no contours in the answer" : "answer is not JSON (cut short?)");
    return false;
  }

  // The labels, over the lines.
  char text[96];
  for (int i = 0; i < label_count; i++) {
    snprintf(text, sizeof(text), "%d", label[i].mhz);
    int width = gfx_text_width(&font_bold, text);
    gfx_rect(label[i].x - width / 2 - 3, label[i].y - 10, width + 6, 20, GFX_WHITE);
    gfx_text(&font_bold, label[i].x, label[i].y - 11, GFX_CENTER, GFX_BLACK, text);
  }
  int x, y;
  if (map_project(&view, home_lat, home_lon, &x, &y)) {
    gfx_disc(x, y, 8, GFX_WHITE);
    gfx_disc(x, y, 7, GFX_BLACK);
    gfx_disc(x, y, 4, GFX_WHITE);
    gfx_disc(x, y, 2, GFX_BLACK);
  }
  gfx_unclip();
  gfx_line(0, MAP_TOP + MAP_HEIGHT, EPD_WIDTH, MAP_TOP + MAP_HEIGHT, 1, GFX_BLACK);

  gfx_rect(0, 0, EPD_WIDTH, 44, GFX_BLACK);
  gfx_text(&font_title, 14, 5, GFX_LEFT, GFX_WHITE, "MUF map");
  if (drawn_at > 0) {
    struct tm tm;
    gmtime_r(&drawn_at, &tm);
    snprintf(text, sizeof(text), "3000 km paths, %02d:%02d UTC", tm.tm_hour, tm.tm_min);
  } else {
    snprintf(text, sizeof(text), "3000 km paths");
  }
  gfx_text(&font_bold, EPD_WIDTH - 14, 11, GFX_RIGHT, GFX_WHITE, text);

  // The key: each contour's MHz and the band that is open inside it.
  gfx_text(&font_text, 14, FOOT, GFX_LEFT, GFX_BLACK,
           "Inside a line, a 3000 km path with its middle there carries up to that many MHz:");
  int count = (int)(sizeof(bands) / sizeof(bands[0])), cell = 96;
  for (int i = 0; i < count; i++) {
    int left = 14 + i * cell;
    snprintf(text, sizeof(text), "%d", bands[i].mhz);
    gfx_rect(left, FOOT + 30, 38, 26, GFX_BLACK);
    gfx_text(&font_bold, left + 19, FOOT + 33, GFX_CENTER, GFX_WHITE, text);
    gfx_text(&font_bold, left + 44, FOOT + 33, GFX_LEFT, GFX_BLACK, bands[i].band);
  }
  gfx_rect(14 + count * cell + 6, FOOT + 30, 26, 26, GFX_LIGHT);
  gfx_text(&font_text, 14 + count * cell + 38, FOOT + 33, GFX_LEFT, GFX_BLACK, "night");
  gfx_text(&font_text, 14, FOOT + 70, GFX_LEFT, GFX_BLACK, "Ionosonde data and model: prop.kc2g.com");
  return true;
}
