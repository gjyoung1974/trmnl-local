#include "weather.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "cJSON.h"
#include "gfx.h"

#define DEGREE "\302\260" // UTF-8

#define HOURS 19 // points in the hourly graph

int weather_url(char *url, size_t cap, double latitude, double longitude, bool imperial) {
  // forecast_hours keeps the answer small: the graph needs the current hour
  // and HOURS more.
  int len = snprintf(
      url, cap,
      "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
      "&timezone=auto&forecast_days=7&forecast_hours=%d%s"
      "&current=temperature_2m,apparent_temperature,relative_humidity_2m,weather_code,is_day,"
      "wind_speed_10m,wind_direction_10m,wind_gusts_10m"
      "&hourly=temperature_2m,precipitation_probability"
      "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max,"
      "sunrise,sunset",
      latitude, longitude, HOURS + 1, imperial ? "&temperature_unit=fahrenheit&wind_speed_unit=mph" : "");
  return len < (int)cap ? len : -1;
}

// ---- weather codes ----------------------------------------------------------

typedef struct {
  int code; // WMO weather code
  const char *text;
  icon_t icon, night; // by day and by night
} condition_t;

static const condition_t conditions[] = {
    {0, "Clear", ICON_SUN, ICON_MOON},
    {1, "Mostly clear", ICON_SUN, ICON_MOON},
    {2, "Partly cloudy", ICON_PARTLY, ICON_PARTLY_NIGHT},
    {3, "Overcast", ICON_CLOUD, ICON_CLOUD},
    {45, "Fog", ICON_FOG, ICON_FOG},
    {48, "Freezing fog", ICON_FOG, ICON_FOG},
    {51, "Light drizzle", ICON_DRIZZLE, ICON_DRIZZLE},
    {53, "Drizzle", ICON_DRIZZLE, ICON_DRIZZLE},
    {55, "Heavy drizzle", ICON_DRIZZLE, ICON_DRIZZLE},
    {56, "Freezing drizzle", ICON_SLEET, ICON_SLEET},
    {57, "Freezing drizzle", ICON_SLEET, ICON_SLEET},
    {61, "Light rain", ICON_SHOWERS, ICON_SHOWERS},
    {63, "Rain", ICON_RAIN, ICON_RAIN},
    {65, "Heavy rain", ICON_RAIN, ICON_RAIN},
    {66, "Freezing rain", ICON_SLEET, ICON_SLEET},
    {67, "Freezing rain", ICON_SLEET, ICON_SLEET},
    {71, "Light snow", ICON_SNOW, ICON_SNOW},
    {73, "Snow", ICON_SNOW, ICON_SNOW},
    {75, "Heavy snow", ICON_SNOW, ICON_SNOW},
    {77, "Snow grains", ICON_SNOW, ICON_SNOW},
    {80, "Light showers", ICON_SHOWERS, ICON_SHOWERS},
    {81, "Showers", ICON_SHOWERS, ICON_SHOWERS},
    {82, "Heavy showers", ICON_RAIN, ICON_RAIN},
    {85, "Snow showers", ICON_SNOW, ICON_SNOW},
    {86, "Heavy snow showers", ICON_SNOW, ICON_SNOW},
    {95, "Thunderstorm", ICON_STORM, ICON_STORM},
    {96, "Thunderstorm, hail", ICON_STORM, ICON_STORM},
    {99, "Thunderstorm, hail", ICON_STORM, ICON_STORM},
};

static const condition_t *describe(const cJSON *code) {
  static const condition_t unknown = {-1, "Unknown", ICON_UNKNOWN, ICON_UNKNOWN};
  if (!cJSON_IsNumber(code)) return &unknown;
  for (size_t i = 0; i < sizeof(conditions) / sizeof(conditions[0]); i++) {
    if (conditions[i].code == code->valueint) return &conditions[i];
  }
  return &unknown;
}

// ---- values ---------------------------------------------------------------

typedef char str_t[32]; // scratch space for one formatted value

// obj[key] if i < 0, else obj[key][i]. NULL if it is not there.
static const cJSON *at(const cJSON *obj, const char *key, int i) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
  return i < 0 ? v : cJSON_GetArrayItem(v, i);
}

static const char *number(str_t s, const cJSON *v, const char *suffix) {
  if (!cJSON_IsNumber(v)) return "-";
  snprintf(s, sizeof(str_t), "%ld%s", lround(v->valuedouble), suffix);
  return s;
}

typedef struct {
  int year, month, day, hour, minute;
} stamp_t;

// "2026-12-23T15:45" or "2026-12-23".
static bool parse_time(const cJSON *v, stamp_t *t) {
  *t = (stamp_t){0};
  return cJSON_IsString(v) &&
         sscanf(v->valuestring, "%d-%d-%dT%d:%d", &t->year, &t->month, &t->day, &t->hour, &t->minute) >= 3 &&
         t->month >= 1 && t->month <= 12;
}

static int weekday(const stamp_t *t) { // 0 = Sunday
  static const int offsets[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  int y = t->year - (t->month < 3);
  return (y + y / 4 - y / 100 + y / 400 + offsets[t->month - 1] + t->day) % 7;
}

static const char *clock_of(str_t s, const stamp_t *t, bool twelve_hour, bool minutes) {
  if (!twelve_hour) {
    snprintf(s, sizeof(str_t), "%02d:%02d", t->hour, t->minute);
  } else {
    int n = snprintf(s, sizeof(str_t), "%d", t->hour % 12 ? t->hour % 12 : 12);
    if (minutes) n += snprintf(s + n, sizeof(str_t) - n, ":%02d", t->minute);
    snprintf(s + n, sizeof(str_t) - n, "%s", t->hour < 12 ? "am" : "pm");
  }
  return s;
}

static const char *clock_text(str_t s, const cJSON *v, bool twelve_hour, bool minutes) {
  stamp_t t;
  return parse_time(v, &t) ? clock_of(s, &t, twelve_hour, minutes) : "-";
}

// ---- the screen -------------------------------------------------------------
//
//   0 ..  44  title bar: place and date
//  52 .. 200  now: icon, temperature, conditions
// 206 .. 352  the coming hours: temperature curve, chance of rain, times
// 358 .. 478  the week: a column per day

static const char *const day_names[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
static const char *const month_names[] = {"January", "February", "March", "April", "May", "June", "July",
                                          "August", "September", "October", "November", "December"};

static void title_bar(const char *place, const stamp_t *now) {
  char date[64];
  snprintf(date, sizeof(date), "%s %d %s", day_names[weekday(now)], now->day, month_names[now->month - 1]);

  gfx_rect(0, 0, EPD_WIDTH, 44, GFX_BLACK);
  int date_width = gfx_text(&font_bold, EPD_WIDTH - 14, 11, GFX_RIGHT, GFX_WHITE, date);

  // The place, cut to what fits beside the date.
  char name[128];
  snprintf(name, sizeof(name), "%s", place);
  size_t len = strlen(name);
  while (len > 0 && gfx_text_width(&font_title, name) > EPD_WIDTH - 14 - date_width - 14 - 24) {
    do len--; // a whole UTF-8 character
    while (len > 0 && ((unsigned char)name[len] & 0xc0) == 0x80);
    name[len] = '\0';
  }
  gfx_text(&font_title, 14, 5, GFX_LEFT, GFX_WHITE, name);
}

// A small symbol with text beside it. Returns the x after the text.
static int fact(symbol_t symbol, int x, int y, const char *text) {
  gfx_image(&symbols[symbol], x, y - 2, GFX_BLACK);
  return x + 30 + gfx_text(&font_text, x + 30, y, GFX_LEFT, GFX_BLACK, text);
}

static void now_section(const cJSON *current, const cJSON *daily, bool imperial) {
  static const char *const compass[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  str_t a, b;
  char line[96];

  const condition_t *cond = describe(at(current, "weather_code", -1));
  const cJSON *is_day = at(current, "is_day", -1); // 1 or 0
  bool night = cJSON_IsNumber(is_day) && is_day->valueint == 0;
  gfx_image(&icons_large[night ? cond->night : cond->icon], 14, 56, GFX_BLACK);
  gfx_text(&font_huge, 168, 64, GFX_LEFT, GFX_BLACK, number(a, at(current, "temperature_2m", -1), DEGREE));

  const int left = 430, right = 640;
  gfx_text(&font_title, left, 58, GFX_LEFT, GFX_BLACK, cond->text);

  snprintf(line, sizeof(line), "Feels like %s", number(a, at(current, "apparent_temperature", -1), DEGREE));
  gfx_text(&font_text, left, 100, GFX_LEFT, GFX_BLACK, line);
  snprintf(line, sizeof(line), "High %s   Low %s", number(a, at(daily, "temperature_2m_max", 0), DEGREE),
           number(b, at(daily, "temperature_2m_min", 0), DEGREE));
  gfx_text(&font_text, left, 126, GFX_LEFT, GFX_BLACK, line);

  const cJSON *speed = at(current, "wind_speed_10m", -1), *direction = at(current, "wind_direction_10m", -1);
  int n = snprintf(line, sizeof(line), "%s %s", number(a, speed, ""), imperial ? "mph" : "km/h");
  if (cJSON_IsNumber(direction)) {
    n += snprintf(line + n, sizeof(line) - n, " %s", compass[lround(direction->valuedouble / 45) & 7]);
  }
  if (cJSON_IsNumber(at(current, "wind_gusts_10m", -1))) {
    snprintf(line + n, sizeof(line) - n, ", gusts %s", number(a, at(current, "wind_gusts_10m", -1), ""));
  }
  fact(SYMBOL_WIND, left, 152, line);

  snprintf(line, sizeof(line), "%s rain", number(a, at(daily, "precipitation_probability_max", 0), "%"));
  fact(SYMBOL_UMBRELLA, right, 100, line);
  snprintf(line, sizeof(line), "%s humidity", number(a, at(current, "relative_humidity_2m", -1), "%"));
  fact(SYMBOL_HUMIDITY, right, 126, line);

  int x = fact(SYMBOL_SUNRISE, left, 178, clock_text(a, at(daily, "sunrise", 0), imperial, true));
  fact(SYMBOL_SUNSET, x + 24, 178, clock_text(a, at(daily, "sunset", 0), imperial, true));
}

// The coming hours: the temperature as a curve with its values, the chance of
// rain as grey bars, and the time below.
static void hourly_section(const cJSON *hourly, const char *now, bool imperial) {
  enum { LEFT = 40, RIGHT = EPD_WIDTH - 40, CURVE_TOP = 238, CURVE_BOTTOM = 276, RAIN_BASE = 330, RAIN_MAX = 36 };
  const cJSON *times = at(hourly, "time", -1);
  int count = cJSON_GetArraySize(times);
  int first = 0; // the first hour after now; ISO times compare as strings
  while (first < count && cJSON_IsString(cJSON_GetArrayItem(times, first)) &&
         strcmp(cJSON_GetArrayItem(times, first)->valuestring, now) <= 0) {
    first++;
  }
  int points = count - first < HOURS ? count - first : HOURS;
  if (points < 2) {
    gfx_text(&font_text, EPD_WIDTH / 2, 270, GFX_CENTER, GFX_BLACK, "No hourly forecast");
    return;
  }

  double low = 0, high = 0;
  bool scaled = false;
  for (int i = 0; i < points; i++) {
    const cJSON *t = at(hourly, "temperature_2m", first + i);
    if (!cJSON_IsNumber(t)) continue;
    if (!scaled || t->valuedouble < low) low = t->valuedouble;
    if (!scaled || t->valuedouble > high) high = t->valuedouble;
    scaled = true;
  }
  // A nearly flat day should look flat, not like a mountain range.
  double span = high - low < 6 ? 6 : high - low, middle = (high + low) / 2;

  gfx_line(LEFT - 20, RAIN_BASE, RIGHT + 20, RAIN_BASE, 1, GFX_BLACK);
  int step = (RIGHT - LEFT) / (points - 1), last_x = 0, last_y = 0;
  bool have_last = false;
  for (int i = 0; i < points; i++) {
    int x = LEFT + i * step;
    bool labelled = i % 2 == 0;
    str_t s;

    const cJSON *rain = at(hourly, "precipitation_probability", first + i);
    if (cJSON_IsNumber(rain) && rain->valuedouble > 0) {
      int height = (int)lround(rain->valuedouble * RAIN_MAX / 100);
      if (height < 2) height = 2;
      if (height > RAIN_MAX) height = RAIN_MAX;
      gfx_rect(x - step / 2 + 3, RAIN_BASE - height, step - 6, height, GFX_GRAY);
      gfx_rect(x - step / 2 + 3, RAIN_BASE - height, step - 6, 1, GFX_BLACK);
    }

    const cJSON *t = at(hourly, "temperature_2m", first + i);
    if (cJSON_IsNumber(t)) {
      int y = (CURVE_TOP + CURVE_BOTTOM) / 2 - (int)lround((t->valuedouble - middle) / span * (CURVE_BOTTOM - CURVE_TOP));
      if (have_last) gfx_line(last_x, last_y, x, y, 3, GFX_BLACK);
      if (labelled) {
        gfx_text(&font_bold, x, y - 28, GFX_CENTER, GFX_BLACK, number(s, t, DEGREE));
      }
      last_x = x;
      last_y = y;
    }
    have_last = cJSON_IsNumber(t);

    if (labelled) {
      gfx_rect(x, RAIN_BASE, 1, 4, GFX_BLACK);
      gfx_text(&font_text, x, RAIN_BASE + 4, GFX_CENTER, GFX_BLACK,
               clock_text(s, cJSON_GetArrayItem(times, first + i), imperial, false));
    }
  }
  // Dots on the labelled points, over the curve.
  for (int i = 0; i < points; i += 2) {
    const cJSON *t = at(hourly, "temperature_2m", first + i);
    if (!cJSON_IsNumber(t)) continue;
    int x = LEFT + i * step;
    int y = (CURVE_TOP + CURVE_BOTTOM) / 2 - (int)lround((t->valuedouble - middle) / span * (CURVE_BOTTOM - CURVE_TOP));
    gfx_rect(x - 4, y - 4, 9, 9, GFX_BLACK);
    gfx_rect(x - 2, y - 2, 5, 5, GFX_WHITE);
  }
}

// The week: a column per day.
static void daily_section(const cJSON *daily) {
  enum { TOP = 362 };
  const cJSON *days = at(daily, "time", -1);
  int count = cJSON_GetArraySize(days);
  if (count > 7) count = 7;
  if (count < 1) return;

  gfx_line(20, TOP - 6, EPD_WIDTH - 20, TOP - 6, 1, GFX_BLACK);
  int column = EPD_WIDTH / count;
  for (int i = 0; i < count; i++) {
    int x = i * column + column / 2;
    str_t s;
    stamp_t day;
    char name[16] = "Today";
    if (i > 0 && parse_time(cJSON_GetArrayItem(days, i), &day)) {
      snprintf(name, sizeof(name), "%.3s %d", day_names[weekday(&day)], day.day);
    }
    gfx_text(&font_bold, x, TOP, GFX_CENTER, GFX_BLACK, name);
    gfx_image(&icons_small[describe(at(daily, "weather_code", i))->icon], x - 24, TOP + 20, GFX_BLACK);

    // High in bold and low beside it, centred as a pair.
    str_t high, low;
    number(s, at(daily, "temperature_2m_max", i), DEGREE);
    snprintf(high, sizeof(high), "%s", cJSON_IsNumber(at(daily, "temperature_2m_max", i)) ? s : "-");
    number(s, at(daily, "temperature_2m_min", i), DEGREE);
    snprintf(low, sizeof(low), "%s", cJSON_IsNumber(at(daily, "temperature_2m_min", i)) ? s : "-");
    int width = gfx_text_width(&font_bold, high) + 10 + gfx_text_width(&font_text, low);
    int start = x - width / 2;
    start += gfx_text(&font_bold, start, TOP + 70, GFX_LEFT, GFX_BLACK, high) + 10;
    gfx_text(&font_text, start, TOP + 70, GFX_LEFT, GFX_BLACK, low);

    const char *rain = number(s, at(daily, "precipitation_probability_max", i), "%");
    width = 26 + gfx_text_width(&font_text, rain);
    gfx_image(&symbols[SYMBOL_UMBRELLA], x - width / 2 - 2, TOP + 91, GFX_BLACK);
    gfx_text(&font_text, x - width / 2 + 26, TOP + 93, GFX_LEFT, GFX_BLACK, rain);
  }
}

bool weather_draw(const char *json, const char *place, bool imperial, uint8_t *frame, char *err, size_t err_size) {
  cJSON *root = cJSON_Parse(json);
  const cJSON *current = at(root, "current", -1), *hourly = at(root, "hourly", -1), *daily = at(root, "daily", -1);
  stamp_t now; // when the forecast was made, at the place
  if (!cJSON_IsObject(current) || !cJSON_IsObject(hourly) || !cJSON_IsObject(daily) ||
      !parse_time(at(current, "time", -1), &now)) {
    snprintf(err, err_size, "%s", root ? "no forecast in the answer" : "answer is not JSON (cut short?)");
    cJSON_Delete(root);
    return false;
  }

  gfx_begin(frame);
  title_bar(place, &now);
  now_section(current, daily, imperial);
  hourly_section(hourly, at(current, "time", -1)->valuestring, imperial);
  daily_section(daily);

  str_t s;
  char updated[64];
  snprintf(updated, sizeof(updated), "Updated %s", clock_text(s, at(current, "time", -1), imperial, true));
  gfx_text(&font_text, 172, 178, GFX_LEFT, GFX_BLACK, updated);

  cJSON_Delete(root);
  return true;
}

// ---- looking a place up by name ---------------------------------------------

// The next comma separated part of *p without the spaces around it, or false
// at the end. Advances *p.
static bool next_part(const char **p, char *part, size_t cap) {
  if (!**p) return false;
  const char *start = *p, *end = strchr(start, ',');
  *p = end ? end + 1 : start + strlen(start);
  if (!end) end = *p;
  while (start < end && *start == ' ') start++;
  while (end > start && end[-1] == ' ') end--;
  size_t n = (size_t)(end - start) < cap - 1 ? (size_t)(end - start) : cap - 1;
  memcpy(part, start, n);
  part[n] = '\0';
  return true;
}

static char lower(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

// Whether text contains word, ignoring ASCII case.
static bool contains(const char *text, const char *word) {
  for (; *text; text++) {
    size_t i = 0;
    while (word[i] && lower(text[i]) == lower(word[i])) i++;
    if (!word[i]) return true;
  }
  return !*word;
}

int weather_place_url(char *url, size_t cap, const char *query) {
  char name[64], encoded[sizeof(name) * 3];
  next_part(&query, name, sizeof(name)); // the region after a comma is matched in the answer
  size_t n = 0;
  for (const char *c = name; *c; c++) {
    bool plain = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("-_.~", *c);
    n += snprintf(encoded + n, sizeof(encoded) - n, plain ? "%c" : "%%%02X", (unsigned char)*c);
  }
  encoded[n] = '\0';
  int len = snprintf(url, cap, "http://geocoding-api.open-meteo.com/v1/search?count=5&name=%s", encoded);
  return len < (int)cap ? len : -1;
}

static const char *text_of(const cJSON *obj, const char *key) {
  const cJSON *v = at(obj, key, -1);
  return cJSON_IsString(v) ? v->valuestring : "";
}

bool weather_place_parse(const char *json, const char *query, weather_place_t *place, char *err, size_t err_size) {
  cJSON *root = cJSON_Parse(json);
  const cJSON *results = at(root, "results", -1), *found = NULL, *r;
  char part[64];
  cJSON_ArrayForEach(r, results) {
    const char *hints = query;
    bool match = cJSON_IsNumber(at(r, "latitude", -1)) && cJSON_IsNumber(at(r, "longitude", -1));
    next_part(&hints, part, sizeof(part)); // skip the name
    while (match && next_part(&hints, part, sizeof(part))) {
      match = contains(text_of(r, "admin1"), part) || contains(text_of(r, "country"), part) ||
              contains(text_of(r, "country_code"), part);
    }
    if (match) {
      found = r;
      break;
    }
  }
  if (!found) found = cJSON_GetArrayItem(results, 0);
  if (!cJSON_IsNumber(at(found, "latitude", -1)) || !cJSON_IsNumber(at(found, "longitude", -1))) {
    snprintf(err, err_size, "%s", root ? "no place with that name" : "answer is not JSON (cut short?)");
    cJSON_Delete(root);
    return false;
  }

  const char *region = *text_of(found, "admin1") ? text_of(found, "admin1") : text_of(found, "country");
  place->name[0] = '\0'; // name, region: as much as fits
  strncat(place->name, text_of(found, "name"), sizeof(place->name) - 1);
  if (*region) strncat(place->name, ", ", sizeof(place->name) - 1 - strlen(place->name));
  strncat(place->name, region, sizeof(place->name) - 1 - strlen(place->name));
  place->latitude = at(found, "latitude", -1)->valuedouble;
  place->longitude = at(found, "longitude", -1)->valuedouble;
  const char *country = text_of(found, "country_code");
  place->imperial = !strcmp(country, "US") || !strcmp(country, "LR") || !strcmp(country, "MM");
  cJSON_Delete(root);
  return true;
}
