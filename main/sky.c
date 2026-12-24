#include "sky.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "gfx.h"

#define RADIANS (M_PI / 180)

static double sind(double degrees) { return sin(degrees * RADIANS); }
static double cosd(double degrees) { return cos(degrees * RADIANS); }

static double turn(double degrees) { return degrees - 360 * floor(degrees / 360); }

typedef struct {
  double ra, dec;   // where it is among the stars, radians
  double lon;       // along the sun's path through the year, degrees
  double lat;       // off that path, degrees
  double parallax;  // how much nearer the horizon it looks from the ground than from the earth's centre, degrees
} body_t;

static void to_stars(body_t *b, double days) {
  double tilt = 23.439 - 0.00000036 * days;
  double x = cosd(b->lat) * cosd(b->lon);
  double y = cosd(tilt) * cosd(b->lat) * sind(b->lon) - sind(tilt) * sind(b->lat);
  double z = sind(tilt) * cosd(b->lat) * sind(b->lon) + cosd(tilt) * sind(b->lat);
  b->ra = atan2(y, x);
  b->dec = asin(z);
}

// The Astronomical Almanac's low-precision formulas: the sun to a hundredth
// of a degree, the moon to a few tenths.
static void sun(double days, body_t *b) {
  double anomaly = 357.529 + 0.98560028 * days;
  b->lon = turn(280.459 + 0.98564736 * days + 1.915 * sind(anomaly) + 0.020 * sind(2 * anomaly));
  b->lat = 0;
  b->parallax = 0;
  to_stars(b, days);
}

static void moon(double days, body_t *b) {
  double t = days / 36525;
  b->lon = turn(218.32 + 481267.881 * t + 6.29 * sind(135.0 + 477198.87 * t) - 1.27 * sind(259.3 - 413335.36 * t) +
                0.66 * sind(235.7 + 890534.22 * t) + 0.21 * sind(269.9 + 954397.74 * t) -
                0.19 * sind(357.5 + 35999.05 * t) - 0.11 * sind(186.5 + 966404.03 * t));
  b->lat = 5.13 * sind(93.3 + 483202.02 * t) + 0.28 * sind(228.2 + 960400.89 * t) - 0.28 * sind(318.3 + 6003.15 * t) -
           0.17 * sind(217.6 - 407332.21 * t);
  b->parallax = 0.9508 + 0.0518 * cosd(135.0 + 477198.87 * t) + 0.0095 * cosd(259.3 - 413335.36 * t) +
                0.0078 * cosd(235.7 + 890534.22 * t) + 0.0028 * cosd(269.9 + 954397.74 * t);
  to_stars(b, days);
}

static double days_of(double when) { return when / 86400 - 10957.5; } // since noon on 1 January 2000

// Degrees above the horizon, as seen from the ground.
static double height(const body_t *b, double days, double lat, double lon) {
  double sidereal = 280.46061837 + 360.98564736629 * days + lon;
  double hour = sidereal * RADIANS - b->ra;
  double h = asin(sind(lat) * sin(b->dec) + cosd(lat) * cos(b->dec) * cos(hour)) / RADIANS;
  return h - b->parallax * cosd(h);
}

typedef enum { SUN, MOON } which_t;

static double height_of(which_t which, double when, double lat, double lon) {
  body_t b;
  double days = days_of(when);
  if (which == SUN) sun(days, &b);
  else moon(days, &b);
  return height(&b, days, lat, lon);
}

double sky_sun_height(time_t when, double lat, double lon) { return height_of(SUN, (double)when, lat, lon); }

// When the height crosses `level` between two times where it is on either side.
static time_t crossing(which_t which, double from, double to, double level, double lat, double lon) {
  bool rising = height_of(which, from, lat, lon) < level;
  while (to - from > 1) {
    double middle = (from + to) / 2;
    if ((height_of(which, middle, lat, lon) < level) == rising) from = middle;
    else to = middle;
  }
  return (time_t)llround(to);
}

// The first time in a day the body comes up through each level, and the
// first time it goes down through it.
static void events(which_t which, time_t day, double lat, double lon, const double *levels, int count, time_t *up,
                   time_t *down, time_t *highest, double *highest_height) {
  enum { STEP = 600 };
  double before = 0, best = -100;
  for (int i = 0; i < count; i++) up[i] = down[i] = 0;
  for (int t = 0; t <= 86400; t += STEP) {
    double h = height_of(which, (double)day + t, lat, lon);
    if (h > best) {
      best = h;
      if (highest) *highest = day + t;
    }
    for (int i = 0; t > 0 && i < count; i++) {
      if (before < levels[i] && h >= levels[i] && !up[i]) {
        up[i] = crossing(which, (double)day + t - STEP, (double)day + t, levels[i], lat, lon);
      } else if (before >= levels[i] && h < levels[i] && !down[i]) {
        down[i] = crossing(which, (double)day + t - STEP, (double)day + t, levels[i], lat, lon);
      }
    }
    before = h;
  }
  if (highest) {
    // To the minute: the top of the curve through the best sample and its neighbours.
    double a = height_of(which, (double)*highest - STEP, lat, lon), c = height_of(which, (double)*highest + STEP, lat, lon);
    double bend = a - 2 * best + c;
    double shift = bend < 0 ? 0.5 * (a - c) / bend : 0;
    *highest += (time_t)lround(shift * STEP);
    *highest_height = best - 0.25 * (a - c) * shift;
  }
}

// How far the moon is ahead of the sun, 0 to 360 degrees.
static double phase_at(double when) {
  body_t s, m;
  sun(days_of(when), &s);
  moon(days_of(when), &m);
  return turn(m.lon - s.lon);
}

// The next time the phase passes `target` (0 or 180).
static time_t next_phase(double from, double target) {
  enum { STEP = 6 * 3600 };
  double before = turn(phase_at(from) - target);
  for (double t = from + STEP; t < from + 31 * 86400.0; t += STEP) {
    double now = turn(phase_at(t) - target);
    if (now < before) { // wrapped: passed the target
      double low = t - STEP, high = t;
      while (high - low > 30) {
        double middle = (low + high) / 2;
        if (turn(phase_at(middle) - target) > 180) low = middle;
        else high = middle;
      }
      return (time_t)llround(high);
    }
    before = now;
  }
  return 0;
}

void sky_compute(time_t now, int utc_offset_s, double lat, double lon, sky_t *sky) {
  memset(sky, 0, sizeof(*sky));
  long long local = (long long)now + utc_offset_s;
  sky->day = (time_t)(local - (local % 86400 + 86400) % 86400 - utc_offset_s);

  // The sun's upper edge on the horizon, with the bending of light there; and 6 degrees down.
  static const double sun_levels[] = {-0.833, -6};
  time_t up[2], down[2];
  events(SUN, sky->day, lat, lon, sun_levels, 2, up, down, &sky->noon, &sky->noon_height);
  sky->sunrise = up[0], sky->sunset = down[0], sky->dawn = up[1], sky->dusk = down[1];
  sky->daylight_s = sky->sunrise && sky->sunset && sky->sunset > sky->sunrise ? (int)(sky->sunset - sky->sunrise) : -1;
  events(SUN, sky->day - 86400, lat, lon, sun_levels, 1, up, down, NULL, NULL);
  sky->yesterday_s = up[0] && down[0] && down[0] > up[0] ? (int)(down[0] - up[0]) : -1;

  static const double moon_level[] = {-0.833};
  events(MOON, sky->day, lat, lon, moon_level, 1, &sky->moonrise, &sky->moonset, NULL, NULL);

  body_t s, m;
  sun(days_of((double)now), &s);
  moon(days_of((double)now), &m);
  sky->phase = turn(m.lon - s.lon);
  sky->lit = (1 - cosd(m.lat) * cosd(m.lon - s.lon)) / 2;
  sky->next_new = next_phase((double)now, 0);
  sky->next_full = next_phase((double)now, 180);
  sky->sun_height = height(&s, days_of((double)now), lat, lon);
  sky->moon_height = height(&m, days_of((double)now), lat, lon);
}

const char *sky_phase_name(double phase) {
  static const char *const names[] = {"New moon",  "Waxing crescent", "First quarter", "Waxing gibbous",
                                      "Full moon", "Waning gibbous",  "Last quarter",  "Waning crescent"};
  // The four moments get 14 degrees each (a day or so), the rest lies between.
  int eighth = (int)(turn(phase + 7) / 45);
  bool moment = fmod(turn(phase + 7), 90) < 14;
  return names[(eighth / 2 * 2 + (moment ? 0 : 1)) % 8];
}

// ---- drawing ----------------------------------------------------------------

static const char *const weekdays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

static int offset_s;

static struct tm local_tm(time_t when) {
  time_t shifted = when + offset_s;
  struct tm tm;
  gmtime_r(&shifted, &tm);
  return tm;
}

// "07:55", or "--" for what does not happen.
static const char *clock_text(char *s, size_t cap, time_t when) {
  if (!when) return "--";
  struct tm tm = local_tm(when + 30); // to the nearest minute
  snprintf(s, cap, "%02d:%02d", tm.tm_hour, tm.tm_min);
  return s;
}

static const char *date_text(char *s, size_t cap, time_t when) {
  if (!when) return "--";
  struct tm tm = local_tm(when);
  snprintf(s, cap, "%s %d %s", weekdays[tm.tm_wday], tm.tm_mday, months[tm.tm_mon]);
  return s;
}

// The moon as it looks: the lit part white, the rest grey. Seen from the
// southern half of the world it is the other way round.
static void moon_disc(int cx, int cy, int radius, double phase, bool south) {
  double edge = cosd(phase);
  for (int y = -radius; y <= radius; y++) {
    int half = (int)lround(sqrt((double)radius * radius - (double)y * y));
    // The line between light and dark is half an ellipse.
    int line = (int)lround(half * edge);
    int dark_from, dark_to; // the dark part of this row
    if (phase < 180) dark_from = -half, dark_to = line; // waxing: lit on the right
    else dark_from = -line, dark_to = half;             // waning: lit on the left
    if (south) {
      int t = -dark_from;
      dark_from = -dark_to;
      dark_to = t;
    }
    if (dark_to > dark_from) gfx_rect(cx + dark_from, cy + y, dark_to - dark_from, 1, GFX_GRAY);
  }
  // The edge of the disc.
  for (int i = 0; i < 720; i++) {
    double a = i * M_PI / 360;
    gfx_rect(cx + (int)lround(radius * cos(a)), cy + (int)lround(radius * sin(a)), 2, 2, GFX_BLACK);
  }
}

// The sun's height through the day, with the night tinted.
static void sun_curve(const sky_t *sky, time_t now, double lat, double lon) {
  enum { LEFT = 40, TOP = 262, WIDTH = 408, HEIGHT = 170, STEP = 4 };
  char text[16];
  double low = 0, high = 0, heights[WIDTH / STEP + 1];
  for (int i = 0; i <= WIDTH / STEP; i++) {
    heights[i] = sky_sun_height(sky->day + (time_t)((long long)i * STEP * 86400 / WIDTH), lat, lon);
    if (heights[i] < low) low = heights[i];
    if (heights[i] > high) high = heights[i];
  }
  // Room for the horizon's label even when the sun stays up or down all day.
  if (high < 10) high = 10;
  if (low > -10) low = -10;
  double scale = (HEIGHT - 8) / (high - low);
  int horizon = TOP + 4 + (int)lround(high * scale);

  gfx_rect(LEFT, horizon, WIDTH + 1, TOP + HEIGHT - horizon, GFX_LIGHT); // below the horizon
  gfx_line(LEFT, horizon, LEFT + WIDTH, horizon, 1, GFX_BLACK);
  for (int hour = 0; hour <= 24; hour += 6) {
    int x = LEFT + hour * WIDTH / 24;
    gfx_line(x, TOP, x, TOP + HEIGHT, 1, GFX_GRAY);
    snprintf(text, sizeof(text), "%02d", hour);
    gfx_text(&font_text, x, TOP + HEIGHT + 2, GFX_CENTER, GFX_BLACK, text);
  }
  for (int i = 1; i <= WIDTH / STEP; i++) {
    gfx_line(LEFT + (i - 1) * STEP, horizon - (int)lround(heights[i - 1] * scale), LEFT + i * STEP,
             horizon - (int)lround(heights[i] * scale), 3, GFX_BLACK);
  }
  // Where the sun is now.
  long since = (long)(now - sky->day);
  if (since >= 0 && since <= 86400) {
    int x = LEFT + (int)((long long)since * WIDTH / 86400);
    int y = horizon - (int)lround(sky->sun_height * scale);
    gfx_disc(x, y, 10, GFX_WHITE);
    gfx_disc(x, y, 8, GFX_BLACK);
    if (sky->sun_height > -0.833) gfx_disc(x, y, 5, GFX_WHITE); // up: a ring; down: a dot
  }
}

static void duration(char *s, size_t cap, int seconds) {
  int minutes = (seconds + 30) / 60;
  snprintf(s, cap, "%d h %02d min", minutes / 60, minutes % 60);
}

void sky_draw(time_t now, int utc_offset_s, const char *zone, const char *place, double lat, double lon, uint8_t *frame) {
  enum { MIDDLE = 480, MOON_X = 640, MOON_Y = 150, MOON_R = 84 };
  sky_t sky;
  char text[120], a[24], b[24];
  offset_s = utc_offset_s;
  sky_compute(now, utc_offset_s, lat, lon, &sky);

  gfx_begin(frame);
  gfx_rect(0, 0, EPD_WIDTH, 44, GFX_BLACK);
  int used = gfx_text(&font_title, 14, 5, GFX_LEFT, GFX_WHITE, "Sun and moon");
  snprintf(text, sizeof(text), "%s, %s%s%s", place, date_text(a, sizeof(a), now), zone && zone[0] ? ", " : "",
           zone ? zone : "");
  int width = gfx_text_width(&font_bold, text), room = EPD_WIDTH - 14 - (14 + used + 24);
  gfx_text_fit(&font_bold, width > room ? EPD_WIDTH - 14 - room : EPD_WIDTH - 14 - width, 11, room, GFX_WHITE, text);
  gfx_line(MIDDLE, 52, MIDDLE, EPD_HEIGHT - 8, 1, GFX_GRAY);

  // The sun.
  gfx_image(&symbols[SYMBOL_SUNRISE], 40, 58, GFX_BLACK);
  gfx_text(&font_title, 74, 52, GFX_LEFT, GFX_BLACK, clock_text(a, sizeof(a), sky.sunrise));
  gfx_image(&symbols[SYMBOL_SUNSET], 250, 58, GFX_BLACK);
  gfx_text(&font_title, 284, 52, GFX_LEFT, GFX_BLACK, clock_text(a, sizeof(a), sky.sunset));
  gfx_text(&font_text, 74, 86, GFX_LEFT, GFX_BLACK, "sunrise");
  gfx_text(&font_text, 284, 86, GFX_LEFT, GFX_BLACK, "sunset");

  int y = 122;
  if (sky.daylight_s >= 0) {
    duration(a, sizeof(a), sky.daylight_s);
    int used_px = gfx_text(&font_bold, 40, y, GFX_LEFT, GFX_BLACK, a);
    int change = sky.yesterday_s >= 0 ? sky.daylight_s - sky.yesterday_s : 0;
    if (sky.yesterday_s < 0 || abs(change) < 1) {
      snprintf(text, sizeof(text), " of daylight");
    } else if (abs(change) < 60) {
      snprintf(text, sizeof(text), " of daylight, %d s %s", abs(change), change > 0 ? "more" : "less");
    } else {
      snprintf(text, sizeof(text), " of daylight, %d min %02d s %s", abs(change) / 60, abs(change) % 60,
               change > 0 ? "more" : "less");
    }
    gfx_text_fit(&font_text, 40 + used_px, y, MIDDLE - 12 - 40 - used_px, GFX_BLACK, text);
  } else {
    gfx_text(&font_bold, 40, y, GFX_LEFT, GFX_BLACK, sky.noon_height > 0 ? "The sun does not set today" : "The sun does not rise today");
  }
  snprintf(text, sizeof(text), "First light %s, dark at %s", clock_text(a, sizeof(a), sky.dawn), clock_text(b, sizeof(b), sky.dusk));
  gfx_text_fit(&font_text, 40, y + 26, MIDDLE - 52, GFX_BLACK, text);
  snprintf(text, sizeof(text), "Highest at %s, %.0f\xc2\xb0 up", clock_text(a, sizeof(a), sky.noon), sky.noon_height);
  gfx_text_fit(&font_text, 40, y + 52, MIDDLE - 52, GFX_BLACK, text);
  snprintf(text, sizeof(text), "Now %.0f\xc2\xb0 %s the horizon", fabs(sky.sun_height), sky.sun_height >= 0 ? "above" : "below");
  gfx_text_fit(&font_text, 40, y + 78, MIDDLE - 52, GFX_BLACK, text);
  sun_curve(&sky, now, lat, lon);

  // The moon.
  moon_disc(MOON_X, MOON_Y, MOON_R, sky.phase, lat < 0);
  y = MOON_Y + MOON_R + 14;
  gfx_text(&font_title, MOON_X, y, GFX_CENTER, GFX_BLACK, sky_phase_name(sky.phase));
  snprintf(text, sizeof(text), "%.0f%% lit, %.0f\xc2\xb0 %s the horizon", sky.lit * 100, fabs(sky.moon_height),
           sky.moon_height >= 0 ? "above" : "below");
  gfx_text(&font_text, MOON_X, y + 38, GFX_CENTER, GFX_BLACK, text);
  // In the order they happen.
  bool rise_first = sky.moonrise && (!sky.moonset || sky.moonrise < sky.moonset);
  snprintf(text, sizeof(text), "%s %s, %s %s", rise_first ? "Rises" : "Sets",
           clock_text(a, sizeof(a), rise_first ? sky.moonrise : sky.moonset), rise_first ? "sets" : "rises",
           clock_text(b, sizeof(b), rise_first ? sky.moonset : sky.moonrise));
  gfx_text(&font_bold, MOON_X, y + 64, GFX_CENTER, GFX_BLACK, text);
  bool full_first = sky.next_full && (!sky.next_new || sky.next_full < sky.next_new);
  for (int i = 0; i < 2; i++) {
    bool full = full_first == (i == 0);
    time_t when = full ? sky.next_full : sky.next_new;
    snprintf(text, sizeof(text), "%s %s", full ? "Full moon" : "New moon", date_text(a, sizeof(a), when));
    gfx_text(&font_text, MOON_X, y + 96 + i * 26, GFX_CENTER, GFX_BLACK, text);
  }
}
