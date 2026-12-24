#include "space.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "gfx.h"
#include "httpdate.h"
#include "jscan.h"

#define SWPC "https://services.swpc.noaa.gov/"
#define NONE INT_MIN // a number that is not known

const char *space_url(space_request_t request) {
  static const char *const urls[SPACE_REQUESTS] = {
      [SPACE_KP] = SWPC "products/noaa-planetary-k-index-forecast.json",
      [SPACE_SCALES] = SWPC "products/noaa-scales.json",
      [SPACE_WWV] = SWPC "text/wwv.txt",
      [SPACE_SUNSPOTS] = SWPC "text/daily-solar-indices.txt",
      [SPACE_WIND] = SWPC "products/summary/solar-wind-speed.json",
      [SPACE_FIELD] = SWPC "products/summary/solar-wind-mag-field.json",
      [SPACE_XRAY] = SWPC "json/goes/primary/xray-flares-latest.json",
  };
  return urls[request];
}

// ---- what the requests gave -------------------------------------------------

#define KP_MAX 56 // three-hour values kept: the last seven days of the answer

typedef struct {
  time_t at; // start of the three hours
  int16_t kp100;
  bool predicted;
} kp_t;

enum { R, S, G }; // NOAA's scales: radio blackouts, radiation storms, geomagnetic storms

static struct {
  kp_t kp[KP_MAX];
  int kp_count;
  int now[3], past[3]; // scale levels 0..5: the latest, and the most in the last 24 hours
  struct {
    char date[11];      // "2026-12-24"
    int minor, major;   // % chance of R1-R2 and of R3 or more
    int proton;         // % chance of S1 or more
    int g;              // the G level expected
  } day[3];
  int flux, a_index;
  int sunspots, sunspots_month, sunspots_day;
  int wind, bt, bz;
  char xray[8], flare[8]; // "B2.2": the level now, the peak of the last flare
  char outlook[320];
} d;

static space_request_t current;
#define scan jscan_shared // one answer is read at a time
static kp_t entry;       // the K value being read
static char line[160];   // of a text answer
static size_t line_len;
static char para[320];   // of the WWV message

static int number(const char *value) { return strcmp(value, "null") ? (int)lround(atof(value)) : NONE; }

static void on_value(void *ctx, const char *path, const char *value, bool is_string) {
  (void)ctx;
  int index;
  char field[16], letter;
  switch (current) {
    case SPACE_KP:
      if (sscanf(path, "[%d].%15s", &index, field) != 2) break;
      if (!strcmp(field, "time_tag")) {
        entry.at = iso_date(value);
        entry.kp100 = -1;
      } else if (!strcmp(field, "kp") && !is_string) {
        double kp = atof(value);
        if (kp >= 0 && kp <= 9) entry.kp100 = (int16_t)lround(kp * 100);
      } else if (!strcmp(field, "observed") && entry.at && entry.kp100 >= 0) {
        entry.predicted = !strcmp(value, "predicted");
        if (d.kp_count == KP_MAX) memmove(d.kp, d.kp + 1, sizeof(d.kp[0]) * --d.kp_count);
        d.kp[d.kp_count++] = entry;
        entry.at = 0;
      }
      break;
    case SPACE_SCALES: {
      // "0": now, "-1": the last 24 hours, "1" to "3": today and the two days after.
      if (sscanf(path, "%d.%15s", &index, field) == 2 && !strcmp(field, "DateStamp") && index >= 1 && index <= 3) {
        snprintf(d.day[index - 1].date, sizeof(d.day[0].date), "%s", value);
        break;
      }
      if (sscanf(path, "%d.%c.%15s", &index, &letter, field) != 3 || !strcmp(value, "null")) break;
      int scale = letter == 'R' ? R : letter == 'S' ? S : letter == 'G' ? G : -1;
      int n = atoi(value);
      if (scale < 0 || n < 0 || n > 100) break;
      if (index <= 0 && index >= -1 && !strcmp(field, "Scale")) {
        (index == 0 ? d.now : d.past)[scale] = n;
      } else if (index >= 1 && index <= 3) {
        if (scale == R && !strcmp(field, "MinorProb")) d.day[index - 1].minor = n;
        if (scale == R && !strcmp(field, "MajorProb")) d.day[index - 1].major = n;
        if (scale == S && !strcmp(field, "Prob")) d.day[index - 1].proton = n;
        if (scale == G && !strcmp(field, "Scale")) d.day[index - 1].g = n;
      }
      break;
    }
    case SPACE_WIND:
      if (!strcmp(path, "[0].proton_speed")) d.wind = number(value);
      break;
    case SPACE_FIELD:
      if (!strcmp(path, "[0].bt")) d.bt = number(value);
      if (!strcmp(path, "[0].bz_gsm")) d.bz = number(value);
      break;
    case SPACE_XRAY:
      if (!strcmp(path, "[0].current_class") && is_string) snprintf(d.xray, sizeof(d.xray), "%s", value);
      if (!strcmp(path, "[0].max_class") && is_string) snprintf(d.flare, sizeof(d.flare), "%s", value);
      break;
    default:
      break;
  }
}

// A line of a text answer, without its end.
static void on_line(const char *text) {
  if (current == SPACE_SUNSPOTS) {
    // "2026 12 22   87     15       40 ...": date, solar flux, sunspot number. The last line counts.
    int year, month, day, flux, sunspots;
    if (sscanf(text, "%d %d %d %d %d", &year, &month, &day, &flux, &sunspots) == 5 && year > 2000 && month >= 1 &&
        month <= 12 && sunspots >= 0) {
      d.sunspots = sunspots;
      d.sunspots_month = month;
      d.sunspots_day = day;
    }
    return;
  }
  if (text[0] == ':' || text[0] == '#') return;
  int flux, a_index;
  if (sscanf(text, "Solar flux %d and estimated planetary A-index %d", &flux, &a_index) == 2) {
    d.flux = flux;
    d.a_index = a_index;
  }
  // The outlook is the last paragraph of the message.
  if (text[strspn(text, " \t")] == '\0') {
    if (para[0]) snprintf(d.outlook, sizeof(d.outlook), "%s", para);
    para[0] = '\0';
  } else {
    size_t used = strlen(para);
    snprintf(para + used, sizeof(para) - used, "%s%s", used ? " " : "", text);
  }
}

static bool is_text(space_request_t request) { return request == SPACE_WWV || request == SPACE_SUNSPOTS; }

void space_begin(space_request_t request) {
  current = request;
  line_len = 0;
  para[0] = '\0';
  entry.at = 0;
  jscan_init(&scan, on_value, NULL);
  switch (request) {
    case SPACE_KP:
      d.kp_count = 0;
      break;
    case SPACE_SCALES:
      for (int i = 0; i < 3; i++) {
        d.now[i] = d.past[i] = NONE;
        d.day[i].date[0] = '\0';
        d.day[i].minor = d.day[i].major = d.day[i].proton = d.day[i].g = NONE;
      }
      break;
    case SPACE_WWV:
      d.flux = d.a_index = NONE;
      d.outlook[0] = '\0';
      break;
    case SPACE_SUNSPOTS:
      d.sunspots = NONE;
      break;
    case SPACE_WIND:
      d.wind = NONE;
      break;
    case SPACE_FIELD:
      d.bt = d.bz = NONE;
      break;
    case SPACE_XRAY:
      d.xray[0] = d.flare[0] = '\0';
      break;
    default:
      break;
  }
}

void space_feed(const char *data, size_t len) {
  if (!is_text(current)) {
    jscan_feed(&scan, data, len);
    return;
  }
  for (size_t i = 0; i < len; i++) {
    if (data[i] == '\n') {
      line[line_len] = '\0';
      on_line(line);
      line_len = 0;
    } else if (data[i] != '\r' && line_len < sizeof(line) - 1) {
      line[line_len++] = data[i];
    }
  }
}

bool space_end(char *err, size_t err_size) {
  bool got;
  if (is_text(current)) {
    line[line_len] = '\0';
    on_line(line);
    on_line(""); // ends the last paragraph
    got = current == SPACE_WWV ? d.flux != NONE : d.sunspots != NONE;
    if (current == SPACE_WWV && !got) d.outlook[0] = '\0'; // some other text: not an outlook
  } else if (!jscan_complete(&scan)) {
    snprintf(err, err_size, "answer is not JSON (cut short?)");
    return false;
  } else {
    got = current == SPACE_KP       ? d.kp_count > 0
          : current == SPACE_SCALES ? d.now[G] != NONE
          : current == SPACE_WIND   ? d.wind != NONE
          : current == SPACE_FIELD  ? d.bz != NONE
                                    : d.xray[0] != '\0';
  }
  if (!got) snprintf(err, err_size, "%s", current == SPACE_KP ? "no K index in the answer" : "not the answer expected");
  return got;
}

// ---- drawing ----------------------------------------------------------------

//   0 ..  44  title bar
//  48 .. 136  six figures: flux, sunspots, A, K, X-rays, solar wind
// 142 .. 326  the K index: the last days and the forecast, as bars
// 332 .. 432  NOAA's scales: now, the last day, the next three days
// 436 .. 480  the outlook in words

static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
static const char *const weekdays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

// What a K index means on the ground.
static const char *kp_word(int kp100) {
  static const char *const storms[] = {"storm, G1", "storm, G2", "storm, G3", "storm, G4", "storm, G5"};
  int whole = (kp100 + 34) / 100; // 4.67 is "5-", which NOAA counts as 5: G1
  return whole >= 5 ? storms[whole > 9 ? 4 : whole - 5] : whole == 4 ? "active" : whole == 3 ? "unsettled" : "quiet";
}

static void figure(int index, const char *label, const char *value, const char *note) {
  enum { TOP = 48, WIDTH = EPD_WIDTH / 6 };
  int middle = index * WIDTH + WIDTH / 2;
  if (index > 0) gfx_line(index * WIDTH, TOP + 6, index * WIDTH, TOP + 82, 1, GFX_GRAY);
  gfx_text(&font_text, middle, TOP, GFX_CENTER, GFX_BLACK, label);
  gfx_text(&font_title, middle, TOP + 24, GFX_CENTER, GFX_BLACK, value);
  gfx_text_fit(&font_text, middle - gfx_text_width(&font_text, note) / 2 < index * WIDTH + 3
                               ? index * WIDTH + 3
                               : middle - gfx_text_width(&font_text, note) / 2,
               TOP + 62, WIDTH - 6, GFX_BLACK, note);
}

static const char *or_dashes(char *s, size_t cap, int value) {
  if (value == NONE) return "--";
  snprintf(s, cap, "%d", value);
  return s;
}

static void figures(void) {
  char value[24], note[40];

  figure(0, "Solar flux", or_dashes(value, sizeof(value), d.flux), "10.7 cm");

  note[0] = '\0';
  if (d.sunspots != NONE) snprintf(note, sizeof(note), "%d %s", d.sunspots_day, months[d.sunspots_month - 1]);
  figure(1, "Sunspots", or_dashes(value, sizeof(value), d.sunspots), note);

  figure(2, "A index", or_dashes(value, sizeof(value), d.a_index),
         d.a_index == NONE ? "" : d.a_index < 8 ? "quiet" : d.a_index < 16 ? "unsettled" : d.a_index < 30 ? "active" : "storm");

  // The latest K index that was measured.
  int latest = -1;
  for (int i = 0; i < d.kp_count; i++) {
    if (!d.kp[i].predicted) latest = i;
  }
  if (latest >= 0) {
    snprintf(value, sizeof(value), "%d.%02d", d.kp[latest].kp100 / 100, d.kp[latest].kp100 % 100);
    figure(3, "K index", value, kp_word(d.kp[latest].kp100));
  } else {
    figure(3, "K index", "--", "");
  }

  note[0] = '\0';
  if (d.flare[0]) snprintf(note, sizeof(note), "last flare %s", d.flare);
  figure(4, "X-rays", d.xray[0] ? d.xray : "--", note);

  note[0] = '\0';
  if (d.bz != NONE) snprintf(note, sizeof(note), "Bz %+d nT", d.bz);
  figure(5, "Wind, km/s", or_dashes(value, sizeof(value), d.wind), note);
}

static void kp_chart(void) {
  enum { TOP = 142, PLOT_TOP = 172, UNIT = 14, BASE = PLOT_TOP + 9 * UNIT, LEFT = 36, STEP = 13, BAR = 11 };
  char text[32];
  gfx_line(0, TOP - 4, EPD_WIDTH, TOP - 4, 1, GFX_BLACK);
  gfx_text(&font_bold, 14, TOP, GFX_LEFT, GFX_BLACK, "Planetary K index, every 3 hours (UTC)");
  // The key, at the right.
  int x = EPD_WIDTH - 14 - gfx_text_width(&font_text, "forecast");
  gfx_text(&font_text, x, TOP, GFX_LEFT, GFX_BLACK, "forecast");
  gfx_rect(x - 20, TOP + 4, 12, 14, GFX_BLACK);
  gfx_rect(x - 18, TOP + 6, 8, 10, GFX_WHITE);
  x -= 34 + gfx_text_width(&font_text, "measured");
  gfx_text(&font_text, x, TOP, GFX_LEFT, GFX_BLACK, "measured");
  gfx_rect(x - 20, TOP + 4, 12, 14, GFX_BLACK);

  int right = LEFT + KP_MAX * STEP;
  for (int kp = 1; kp <= 9; kp += 2) {
    int y = BASE - kp * UNIT;
    gfx_line(LEFT, y, right, y, 1, GFX_GRAY);
    snprintf(text, sizeof(text), "%d", kp);
    gfx_text(&font_text, LEFT - 8, y - 11, GFX_RIGHT, GFX_BLACK, text);
  }
  gfx_text(&font_text, right + 6, BASE - 5 * UNIT - 11, GFX_LEFT, GFX_BLACK, "G1");
  gfx_text(&font_text, right + 6, BASE - 7 * UNIT - 11, GFX_LEFT, GFX_BLACK, "G3");
  gfx_text(&font_text, right + 6, BASE - 9 * UNIT - 11, GFX_LEFT, GFX_BLACK, "G5");
  gfx_line(LEFT, BASE, right, BASE, 1, GFX_BLACK);

  // The bars sit at the right, so the newest forecast is at the edge.
  int first = LEFT + (KP_MAX - d.kp_count) * STEP;
  int day_start = first; // where the day being drawn began
  for (int i = 0; d.kp_count > 0 && i <= d.kp_count; i++) {
    int left = first + i * STEP;
    struct tm tm = {0};
    time_t at = i < d.kp_count ? d.kp[i].at : d.kp[i - 1].at + 3 * 3600;
    gmtime_r(&at, &tm);
    if (i > 0 && (tm.tm_hour < 3 || i == d.kp_count)) {
      // A day ends here: its name under its bars, if there is room for it.
      time_t before = d.kp[i - 1].at;
      struct tm day;
      gmtime_r(&before, &day);
      snprintf(text, sizeof(text), "%s %d", weekdays[day.tm_wday], day.tm_mday);
      if (left - day_start >= gfx_text_width(&font_text, text) + 6) {
        gfx_text(&font_text, (day_start + left) / 2, BASE + 4, GFX_CENTER, GFX_BLACK, text);
      }
      day_start = left;
    }
    if (tm.tm_hour < 3 || i == 0 || i == d.kp_count) gfx_line(left - 1, BASE, left - 1, BASE + 8, 1, GFX_BLACK);
    if (i == d.kp_count) break;
    int height = d.kp[i].kp100 * UNIT / 100;
    if (height < 2) height = 2;
    gfx_rect(left, BASE - height, BAR, height, GFX_BLACK);
    if (d.kp[i].predicted && height > 4) gfx_rect(left + 2, BASE - height + 2, BAR - 4, height - 3, GFX_WHITE);
  }
}

static void scales(void) {
  enum { TOP = 332, ROW = 24, NOW = 262, PAST = 352, DAYS = 410, DAY = (EPD_WIDTH - DAYS) / 3 };
  static const char *const names[] = {"Radio blackouts", "Radiation storms", "Geomagnetic storms"};
  static const char letters[] = "RSG";
  char text[48];
  gfx_line(0, TOP - 4, EPD_WIDTH, TOP - 4, 1, GFX_BLACK);
  gfx_text(&font_bold, 14, TOP, GFX_LEFT, GFX_BLACK, "NOAA scales, 0 to 5");
  gfx_text(&font_bold, NOW, TOP, GFX_CENTER, GFX_BLACK, "Now");
  gfx_text(&font_bold, PAST, TOP, GFX_CENTER, GFX_BLACK, "24 h");
  for (int i = 0; i < 3; i++) {
    int year, month, day;
    text[0] = '\0';
    if (sscanf(d.day[i].date, "%d-%d-%d", &year, &month, &day) == 3 && month >= 1 && month <= 12) {
      time_t at = utc_epoch(year, month, day, 12, 0, 0);
      struct tm tm;
      gmtime_r(&at, &tm);
      snprintf(text, sizeof(text), "%s %d", weekdays[tm.tm_wday], day);
    }
    gfx_text(&font_bold, DAYS + i * DAY + DAY / 2, TOP, GFX_CENTER, GFX_BLACK, text);
  }
  for (int scale = 0; scale < 3; scale++) {
    int y = TOP + (scale + 1) * ROW;
    gfx_text(&font_text, 14, y, GFX_LEFT, GFX_BLACK, names[scale]);
    for (int column = 0; column < 2; column++) {
      int level = (column ? d.past : d.now)[scale];
      if (level == NONE) snprintf(text, sizeof(text), "--");
      else snprintf(text, sizeof(text), "%c%d", letters[scale], level);
      int x = column ? PAST : NOW;
      if (level != NONE && level > 0) { // a storm: white on black
        gfx_rect(x - 20, y, 40, ROW - 2, GFX_BLACK);
        gfx_text(&font_bold, x, y, GFX_CENTER, GFX_WHITE, text);
      } else {
        gfx_text(&font_text, x, y, GFX_CENTER, GFX_BLACK, text);
      }
    }
    for (int i = 0; i < 3; i++) {
      int x = DAYS + i * DAY + DAY / 2;
      bool storm = false;
      if (scale == R && d.day[i].minor != NONE) {
        if (d.day[i].major != NONE) snprintf(text, sizeof(text), "%d%%, R3+ %d%%", d.day[i].minor, d.day[i].major);
        else snprintf(text, sizeof(text), "%d%%", d.day[i].minor);
      } else if (scale == S && d.day[i].proton != NONE) {
        snprintf(text, sizeof(text), "%d%%", d.day[i].proton);
      } else if (scale == G && d.day[i].g != NONE) {
        snprintf(text, sizeof(text), "G%d", d.day[i].g);
        storm = d.day[i].g > 0;
      } else {
        snprintf(text, sizeof(text), "--");
      }
      if (storm) {
        gfx_rect(x - 20, y, 40, ROW - 2, GFX_BLACK);
        gfx_text(&font_bold, x, y, GFX_CENTER, GFX_WHITE, text);
      } else {
        gfx_text(&font_text, x, y, GFX_CENTER, GFX_BLACK, text);
      }
    }
  }
}

// The outlook, on up to two lines.
static void outlook(void) {
  enum { TOP = 434, WIDTH = EPD_WIDTH - 28 };
  gfx_line(0, TOP - 4, EPD_WIDTH, TOP - 4, 1, GFX_BLACK);
  if (!d.outlook[0]) return;
  char first[sizeof(d.outlook)];
  snprintf(first, sizeof(first), "%s", d.outlook);
  const char *rest = "";
  // Cut at the last space that leaves the first line narrow enough.
  while (gfx_text_width(&font_text, first) > WIDTH) {
    char *space = strrchr(first, ' ');
    if (!space) break;
    *space = '\0';
    rest = d.outlook + (space - first) + 1;
  }
  gfx_text_fit(&font_text, 14, TOP, WIDTH, GFX_BLACK, first);
  if (rest[0]) gfx_text_fit(&font_text, 14, TOP + 22, WIDTH, GFX_BLACK, rest);
}

void space_draw(time_t now, uint8_t *frame) {
  gfx_begin(frame);
  gfx_rect(0, 0, EPD_WIDTH, 44, GFX_BLACK);
  gfx_text(&font_title, 14, 5, GFX_LEFT, GFX_WHITE, "Space weather");
  char text[48];
  if (now > 0) {
    struct tm tm;
    gmtime_r(&now, &tm);
    snprintf(text, sizeof(text), "NOAA SWPC, %d %s %02d:%02d UTC", tm.tm_mday, months[tm.tm_mon], tm.tm_hour, tm.tm_min);
  } else {
    snprintf(text, sizeof(text), "NOAA SWPC");
  }
  gfx_text(&font_bold, EPD_WIDTH - 14, 11, GFX_RIGHT, GFX_WHITE, text);
  figures();
  kp_chart();
  scales();
  outlook();
}
