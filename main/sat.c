#include "sat.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "gfx.h"
#include "orbit.h"

// ---- the list ---------------------------------------------------------------

static int numbers(const char *wanted, int *out) {
  int count = 0;
  for (const char *c = wanted; *c && count < SAT_WANTED;) {
    if (*c >= '0' && *c <= '9') {
      out[count++] = (int)strtol(c, (char **)&c, 10);
    } else {
      c++;
    }
  }
  return count;
}

static uint32_t checksum(const char *wanted) {
  int list[SAT_WANTED], count = numbers(wanted, list);
  uint32_t sum = 2166136261u;
  for (int i = 0; i < count; i++) sum = (sum ^ (uint32_t)list[i]) * 16777619u;
  return sum;
}

bool sat_fresh(const sat_passes_t *p, const char *wanted, double lat, double lon, time_t now) {
  if (!p->made || p->lat != (int32_t)lround(lat * 10000) || p->lon != (int32_t)lround(lon * 10000)) return false;
  if (p->wanted != checksum(wanted) || p->count < 0 || p->count > SAT_PASSES) return false;
  if ((uint32_t)now < p->made || (uint32_t)now - p->made > 12 * 3600) return false;
  if (p->count == 0) return true; // nothing passes: asking again will not change that soon
  // The search looked SAT_HOURS ahead, or as far as the last pass kept: up to there the list is whole.
  int coming = 0;
  for (int i = 0; i < p->count; i++) coming += p->pass[i].set > (uint32_t)now;
  return coming >= (p->count == SAT_PASSES ? 4 : 1);
}

static sat_passes_t *list;
static int wanted_numbers[SAT_WANTED], wanted_count;
static orbit_site_t site;
static time_t start;
static char lines[3][80]; // the last three lines of the answer
static size_t line_len;

// "SAUDISAT 1C (SO-50)" is "SO-50", "ISS (ZARYA)" is "ISS": the name radio
// people use is the one in brackets if it has a dash, else the first.
static void short_name(char *name, size_t cap, const char *line) {
  const char *open = strchr(line, '('), *close = open ? strchr(open, ')') : NULL;
  const char *from = line;
  size_t len = strcspn(line, "(&");
  if (close && memchr(open, '-', (size_t)(close - open))) {
    from = open + 1;
    len = (size_t)(close - open) - 1;
  }
  while (len > 0 && from[len - 1] == ' ') len--;
  if (len >= cap) len = cap - 1;
  memcpy(name, from, len);
  name[len] = '\0';
  // Some are better known by the number they got in orbit.
  static const char *const known[][2] = {{"FOX-1A", "AO-85"}, {"FOX-1B", "AO-91"}, {"FOX-1D", "AO-92"}, {"FOX-1CLIFF", "AO-95"}};
  for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
    if (!strcmp(name, known[i][0])) snprintf(name, cap, "%s", known[i][1]);
  }
}

static void keep(const sat_pass_t *pass) {
  int at = list->count;
  while (at > 0 && list->pass[at - 1].rise > pass->rise) at--;
  if (at == SAT_PASSES) return; // later than all that are kept
  int last = list->count < SAT_PASSES ? list->count : SAT_PASSES - 1;
  memmove(&list->pass[at + 1], &list->pass[at], sizeof(*pass) * (size_t)(last - at));
  list->pass[at] = *pass;
  if (list->count < SAT_PASSES) list->count++;
}

// When the satellite crosses the horizon between two times on either side of it.
static double horizon(const orbit_t *orbit, double below, double above) {
  double height, direction;
  while (fabs(above - below) > 1) {
    double middle = (below + above) / 2;
    if (!orbit_look(orbit, &site, middle, &height, &direction)) break;
    if (height < 0) below = middle;
    else above = middle;
  }
  return above;
}

static void find_passes(const orbit_t *orbit, const char *name) {
  double end = (double)start + SAT_HOURS * 3600.0, height, direction, before_at = 0;
  sat_pass_t pass;
  bool up = false;
  double best = 0;
  snprintf(pass.name, sizeof(pass.name), "%s", name);
  for (double t = (double)start; t < end;) {
    // Nothing can rise sooner than the last pass kept once the list is full.
    if (!up && list->count == SAT_PASSES && t > list->pass[SAT_PASSES - 1].rise) break;
    if (!orbit_look(orbit, &site, t, &height, &direction)) return;
    if (!up && height >= 0) {
      up = true;
      double rise = t == (double)start ? t : horizon(orbit, before_at, t);
      orbit_look(orbit, &site, rise, &best, &direction);
      pass.rise = (uint32_t)rise;
      pass.rise_az = (int16_t)lround(direction);
      best = -1;
      orbit_look(orbit, &site, t, &height, &direction);
    }
    if (up && height >= 0 && height > best) {
      best = height;
      pass.peak = (uint32_t)t;
      pass.peak_az = (int16_t)lround(direction);
      pass.height = (int16_t)lround(height);
    }
    if (up && height < 0) {
      up = false;
      double set = horizon(orbit, t, before_at);
      double h;
      orbit_look(orbit, &site, set, &h, &direction);
      pass.set = (uint32_t)set;
      pass.set_az = (int16_t)lround(direction);
      // The highest point, closer than the steps came to it.
      double low = (double)pass.peak - 15, high = (double)pass.peak + 15;
      while (high - low > 2) {
        double first = low + (high - low) / 3, second = high - (high - low) / 3, h1, h2;
        if (!orbit_look(orbit, &site, first, &h1, &direction) || !orbit_look(orbit, &site, second, &h2, &direction)) break;
        if (h1 < h2) low = first;
        else high = second;
      }
      if (orbit_look(orbit, &site, (low + high) / 2, &h, &direction) && h >= 0) {
        pass.peak = (uint32_t)((low + high) / 2);
        pass.peak_az = (int16_t)lround(direction);
        pass.height = (int16_t)lround(h);
      }
      if (pass.height >= SAT_LOWEST) keep(&pass);
    }
    before_at = t;
    // Far below the horizon it cannot be up within minutes; near it or above, look closely.
    t += up ? 15 : height < -30 ? 180 : height < -8 ? 60 : 20;
  }
}

static void on_line(void) {
  orbit_t orbit;
  if (lines[1][0] != '1' || lines[2][0] != '2' || !orbit_from_tle(&orbit, lines[1], lines[2])) return;
  for (int i = 0; i < wanted_count; i++) {
    if (wanted_numbers[i] != orbit.number) continue;
    char name[sizeof(list->pass[0].name)];
    short_name(name, sizeof(name), lines[0]);
    list->found++;
    find_passes(&orbit, name);
    wanted_numbers[i] = -1; // once
  }
}

void sat_begin(sat_passes_t *passes, const char *wanted, double lat, double lon, time_t now) {
  list = passes;
  memset(list, 0, sizeof(*list));
  list->lat = (int32_t)lround(lat * 10000);
  list->lon = (int32_t)lround(lon * 10000);
  list->wanted = checksum(wanted);
  wanted_count = numbers(wanted, wanted_numbers);
  orbit_site(&site, lat, lon);
  start = now;
  line_len = 0;
  memset(lines, 0, sizeof(lines));
}

void sat_feed(const char *data, size_t len) {
  for (size_t i = 0; i < len; i++) {
    if (data[i] == '\n') {
      lines[2][line_len] = '\0';
      on_line();
      memmove(lines[0], lines[1], sizeof(lines[0]) * 2);
      line_len = 0;
    } else if (data[i] != '\r' && line_len < sizeof(lines[0]) - 1) {
      lines[2][line_len++] = data[i];
    }
  }
}

bool sat_end(char *err, size_t err_size) {
  lines[2][line_len] = '\0';
  on_line();
  if (list->found == 0) {
    snprintf(err, err_size, wanted_count ? "none of the satellites in the settings is in the answer" : "no satellites in the settings");
    return false;
  }
  list->made = (uint32_t)start;
  return true;
}

// ---- drawing ----------------------------------------------------------------

static const char *compass(int degrees) {
  static const char *const points[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  return points[((degrees % 360 + 360) % 360 * 2 + 45) / 90 % 8];
}

static int offset_s;

static const char *clock_text(char *s, size_t cap, uint32_t when, time_t now) {
  static const char *const weekdays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  time_t a = (time_t)when + offset_s, b = now + offset_s;
  struct tm tm, today;
  gmtime_r(&a, &tm);
  gmtime_r(&b, &today);
  // The day too, when it is not today.
  if (tm.tm_yday != today.tm_yday) snprintf(s, cap, "%s %02d:%02d", weekdays[tm.tm_wday], tm.tm_hour, tm.tm_min);
  else snprintf(s, cap, "%02d:%02d", tm.tm_hour, tm.tm_min);
  return s;
}

// The sky as a chart: the horizon is the circle, straight up the middle,
// north at the top and, as when looking up, east at the left.
enum { SKY_X = 652, SKY_Y = 176, SKY_R = 104 };

static void sky_point(double height, double direction, int *x, int *y) {
  double r = (90 - height) / 90 * SKY_R, a = direction * M_PI / 180;
  *x = SKY_X - (int)lround(r * sin(a));
  *y = SKY_Y - (int)lround(r * cos(a));
}

static void circle(int radius, gfx_color_t color) {
  int steps = radius * 4;
  for (int i = 0; i < steps; i++) {
    if (color == GFX_GRAY && i % 3) continue;
    double a = i * 2 * M_PI / steps;
    gfx_rect(SKY_X + (int)lround(radius * cos(a)), SKY_Y + (int)lround(radius * sin(a)), 1, 1, GFX_BLACK);
  }
}

static void sky_chart(const sat_pass_t *pass) {
  circle(SKY_R, GFX_BLACK);
  circle(SKY_R + 1, GFX_BLACK);
  circle(SKY_R * 2 / 3, GFX_GRAY); // 30 degrees up
  circle(SKY_R / 3, GFX_GRAY);     // 60
  gfx_line(SKY_X - SKY_R, SKY_Y, SKY_X + SKY_R, SKY_Y, 1, GFX_GRAY);
  gfx_line(SKY_X, SKY_Y - SKY_R, SKY_X, SKY_Y + SKY_R, 1, GFX_GRAY);
  gfx_text(&font_bold, SKY_X, SKY_Y - SKY_R - 24, GFX_CENTER, GFX_BLACK, "N");
  gfx_text(&font_bold, SKY_X, SKY_Y + SKY_R + 3, GFX_CENTER, GFX_BLACK, "S");
  gfx_text(&font_bold, SKY_X - SKY_R - 8, SKY_Y - 11, GFX_RIGHT, GFX_BLACK, "E");
  gfx_text(&font_bold, SKY_X + SKY_R + 8, SKY_Y - 11, GFX_LEFT, GFX_BLACK, "W");

  // The path: a curve from where it rises through its highest point to where it sets.
  int x0, y0, x1, y1, x2, y2;
  sky_point(0, pass->rise_az, &x0, &y0);
  sky_point(pass->height, pass->peak_az, &x1, &y1);
  sky_point(0, pass->set_az, &x2, &y2);
  int cx = 2 * x1 - (x0 + x2) / 2, cy = 2 * y1 - (y0 + y2) / 2; // so that the curve goes through the peak
  int px = x0, py = y0;
  for (int i = 1; i <= 24; i++) {
    double t = i / 24.0, u = 1 - t;
    int x = (int)lround(u * u * x0 + 2 * u * t * cx + t * t * x2), y = (int)lround(u * u * y0 + 2 * u * t * cy + t * t * y2);
    gfx_line(px, py, x, y, 3, GFX_BLACK);
    px = x, py = y;
  }
  gfx_disc(x0, y0, 7, GFX_BLACK); // rises at the dot,
  gfx_disc(x2, y2, 7, GFX_BLACK); // sets at the ring
  gfx_disc(x2, y2, 4, GFX_WHITE);
}

void sat_draw(const sat_passes_t *p, time_t now, int utc_offset_s, const char *zone, const char *place, uint8_t *frame) {
  enum { TOP = 52, ROW = 34, NAME = 14, RISE = 250, HEIGHT = 322, SET = 426, PATH = 440, SPLIT = 510 };
  char text[120], a[24], b[24];
  offset_s = utc_offset_s;
  gfx_begin(frame);
  gfx_rect(0, 0, EPD_WIDTH, 44, GFX_BLACK);
  int used = gfx_text(&font_title, 14, 5, GFX_LEFT, GFX_WHITE, "Satellite passes");
  snprintf(text, sizeof(text), "%s%s%s", place, zone && zone[0] ? ", " : "", zone ? zone : "");
  int width = gfx_text_width(&font_bold, text), room = EPD_WIDTH - 14 - (14 + used + 24);
  gfx_text_fit(&font_bold, width > room ? EPD_WIDTH - 14 - room : EPD_WIDTH - 14 - width, 11, room, GFX_WHITE, text);

  // Those still to come or under way.
  const sat_pass_t *coming[SAT_PASSES];
  int count = 0;
  for (int i = 0; i < p->count && i < SAT_PASSES; i++) {
    if (p->pass[i].set > (uint32_t)now) coming[count++] = &p->pass[i];
  }
  if (count == 0) {
    snprintf(text, sizeof(text), "No passes higher than %d\xc2\xb0 in the hours ahead.", SAT_LOWEST);
    gfx_text(&font_bold, EPD_WIDTH / 2, 200, GFX_CENTER, GFX_BLACK, text);
    return;
  }

  gfx_text(&font_text, NAME, TOP, GFX_LEFT, GFX_BLACK, "Satellite");
  gfx_text(&font_text, RISE, TOP, GFX_RIGHT, GFX_BLACK, "Rises");
  gfx_text(&font_text, HEIGHT, TOP, GFX_RIGHT, GFX_BLACK, "Peak");
  gfx_text(&font_text, SET, TOP, GFX_RIGHT, GFX_BLACK, "Sets");
  gfx_text(&font_text, PATH, TOP, GFX_LEFT, GFX_BLACK, "Path");
  gfx_line(NAME, TOP + 25, SPLIT - 10, TOP + 25, 1, GFX_BLACK);
  int rows = (EPD_HEIGHT - TOP - 30) / ROW;
  for (int i = 0; i < count && i < rows; i++) {
    const sat_pass_t *pass = coming[i];
    int y = TOP + 32 + i * ROW;
    // High passes are the good ones: those stand out.
    const gfx_font_t *font = pass->height >= 30 ? &font_bold : &font_text;
    gfx_text_fit(font, NAME, y, 120, GFX_BLACK, pass->name);
    gfx_text(font, RISE, y, GFX_RIGHT, GFX_BLACK,
             pass->rise <= (uint32_t)now ? "now" : clock_text(a, sizeof(a), pass->rise, now));
    snprintf(text, sizeof(text), "%d\xc2\xb0", pass->height);
    gfx_text(font, HEIGHT, y, GFX_RIGHT, GFX_BLACK, text);
    clock_text(a, sizeof(a), pass->set, now);
    gfx_text(font, SET, y, GFX_RIGHT, GFX_BLACK, strchr(a, ' ') ? strchr(a, ' ') + 1 : a);
    snprintf(text, sizeof(text), "%s-%s", compass(pass->rise_az), compass(pass->set_az));
    gfx_text(font, PATH, y, GFX_LEFT, GFX_BLACK, text);
    if (i > 0) gfx_line(NAME, y - 5, SPLIT - 10, y - 5, 1, GFX_GRAY);
  }

  // The next one, on the sky.
  const sat_pass_t *next = coming[0];
  gfx_line(SPLIT, 52, SPLIT, EPD_HEIGHT - 8, 1, GFX_GRAY);
  sky_chart(next);
  int y = SKY_Y + SKY_R + 34, middle = (SPLIT + EPD_WIDTH) / 2;
  gfx_text(&font_title, middle, y, GFX_CENTER, GFX_BLACK, next->name);
  long wait = (long)next->rise - (long)now;
  if (wait <= 0) snprintf(text, sizeof(text), "up now, sets %s", clock_text(a, sizeof(a), next->set, now));
  else if (wait < 3600) snprintf(text, sizeof(text), "rises in %ld min", (wait + 59) / 60);
  else snprintf(text, sizeof(text), "rises in %ld h %02ld min", wait / 3600, wait % 3600 / 60);
  gfx_text(&font_bold, middle, y + 38, GFX_CENTER, GFX_BLACK, text);
  snprintf(text, sizeof(text), "%s in the %s", clock_text(a, sizeof(a), next->rise, now), compass(next->rise_az));
  gfx_text(&font_text, middle, y + 64, GFX_CENTER, GFX_BLACK, text);
  snprintf(text, sizeof(text), "%d\xc2\xb0 up in the %s at %s", next->height, compass(next->peak_az),
           clock_text(b, sizeof(b), next->peak, now));
  gfx_text_fit(&font_text, middle - gfx_text_width(&font_text, text) / 2 < SPLIT + 6 ? SPLIT + 6 : middle - gfx_text_width(&font_text, text) / 2,
               y + 88, EPD_WIDTH - SPLIT - 12, GFX_BLACK, text);
}
