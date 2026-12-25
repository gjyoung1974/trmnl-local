#include "wspr.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "gfx.h"
#include "map.h"

#define MAX_RECEIVERS 150 // the query's LIMIT
#define MAX_BANDS     24

// One row of each kind, told apart by the first column:
//   H  locator and the time of the query (UTC) | tx lat | tx lon | receivers | 0 | spots
//   B  band | 0 | 0 | farthest km | receivers | spots       (one per band)
//   R  receiver | lat | lon | farthest km | best SNR | spots (the farthest MAX_RECEIVERS)
// %s is the call sign. The spots are those of the 24 hours up to the query.
#define WHERE "tx_sign='%s' AND time>subtractHours(now(),24)"
static const char query[] =
    "SELECT 'H',concat(any(tx_loc),' ',formatDateTime(now(),'%%Y-%%m-%%d %%H:%%i')),"
    "round(any(tx_lat),2),round(any(tx_lon),2),toInt32(uniqExact(rx_sign)),toInt32(0),count() "
    "FROM wspr.rx WHERE " WHERE
    " UNION ALL SELECT 'B',toString(band),0,0,toInt32(max(distance)),toInt32(uniqExact(rx_sign)),count() "
    "FROM wspr.rx WHERE " WHERE " GROUP BY band"
    " UNION ALL (SELECT 'R',rx_sign,round(any(rx_lat),2),round(any(rx_lon),2),toInt32(max(distance)) AS d,"
    "toInt32(max(snr)),count() FROM wspr.rx WHERE " WHERE " GROUP BY rx_sign ORDER BY d DESC LIMIT 150)"
    " FORMAT TSV";

int wspr_url(char *url, size_t cap, const char *callsign) {
  // The call sign goes into the query as it is: letters, digits, / and - only.
  char call[16];
  size_t n = 0;
  for (; callsign[n] && n < sizeof(call) - 1; n++) {
    char c = callsign[n];
    if (c >= 'a' && c <= 'z') c -= 32;
    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '-')) return -1;
    call[n] = c;
  }
  call[n] = '\0';
  if (n == 0 || callsign[n]) return -1;

  static char sql[1400];
  int len = snprintf(sql, sizeof(sql), query, call, call, call);
  if (len >= (int)sizeof(sql)) return -1;

  size_t used = (size_t)snprintf(url, cap, "http://db1.wspr.live/?query=");
  for (const char *c = sql; *c; c++) {
    bool plain = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("-_.~(),", *c);
    if (used + 4 >= cap) return -1;
    used += (size_t)snprintf(url + used, cap - used, plain ? "%c" : "%%%02X", (unsigned char)*c);
  }
  return (int)used;
}

// ---- the answer -------------------------------------------------------------

typedef struct {
  char call[14];
  float lat, lon;
  int km, snr;
} receiver_t;

typedef struct {
  int band; // as the database numbers them: MHz, roughly
  int km, receivers, spots;
} band_t;

static struct {
  char locator[12], asked[20]; // when the query ran: "2026-12-21 17:58", UTC
  map_place_t home;
  int receivers, spots;
  receiver_t receiver[MAX_RECEIVERS];
  int receiver_count;
  band_t band[MAX_BANDS];
  int band_count;
} data;

// Splits a row at its tabs, in place. Returns the number of columns.
static int split(char *row, char **column, int max) {
  int n = 0;
  for (char *c = row; n < max; c++) {
    column[n++] = c;
    c = strchr(c, '\t');
    if (!c) break;
    *c = '\0';
  }
  return n;
}

// Reads the answer into `data`. False if it is not what the query gives.
static bool parse(const char *answer) {
  memset(&data, 0, sizeof(data));
  bool header = false;
  char row[160];
  for (const char *line = answer; *line;) {
    size_t n = strcspn(line, "\n");
    snprintf(row, sizeof(row), "%.*s", (int)n, line);
    line += n + (line[n] == '\n');

    char *column[7];
    if (split(row, column, 7) != 7 || strlen(column[0]) != 1) return false;
    switch (column[0][0]) {
    case 'H':
      header = true;
      // The time is the last 16 characters; there is no locator without spots.
      if (strlen(column[1]) >= 16) {
        char *time = column[1] + strlen(column[1]) - 16;
        snprintf(data.asked, sizeof(data.asked), "%s", time);
        *time = '\0';
      }
      sscanf(column[1], "%11s", data.locator);
      data.home = (map_place_t){atof(column[2]), atof(column[3])};
      data.receivers = atoi(column[4]);
      data.spots = atoi(column[6]);
      break;
    case 'B':
      if (data.band_count < MAX_BANDS) {
        data.band[data.band_count++] =
            (band_t){.band = atoi(column[1]), .km = atoi(column[4]), .receivers = atoi(column[5]), .spots = atoi(column[6])};
      }
      break;
    case 'R':
      if (data.receiver_count < MAX_RECEIVERS) {
        receiver_t *r = &data.receiver[data.receiver_count++];
        snprintf(r->call, sizeof(r->call), "%s", column[1]);
        r->lat = (float)atof(column[2]);
        r->lon = (float)atof(column[3]);
        r->km = atoi(column[4]);
        r->snr = atoi(column[5]);
      }
      break;
    default:
      return false;
    }
  }
  return header;
}

// ---- the screen -------------------------------------------------------------
//
//   0 ..  44  title bar: call sign, the 24 hours the spots are from
//  44 .. 372  map: the station, its receivers and the paths to them
// 378 .. 480  totals, the farthest receiver, the bands

enum { MAP_TOP = 44, MAP_HEIGHT = 328, FOOT = 382 };

static const char *band_name(int band) {
  static const struct {
    int band;
    const char *name;
  } names[] = {{-1, "2200m"}, {0, "630m"}, {1, "160m"}, {3, "80m"},   {5, "60m"},   {7, "40m"},
               {10, "30m"},   {14, "20m"}, {18, "17m"}, {21, "15m"},  {24, "12m"},  {28, "10m"},
               {50, "6m"},    {70, "4m"},  {144, "2m"}, {432, "70cm"}, {1296, "23cm"}};
  for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
    if (names[i].band == band) return names[i].name;
  }
  return "?";
}

// "12,345 km" or miles.
static const char *distance(char *s, size_t cap, int km, bool miles) {
  long n = miles ? lround(km * 0.621371) : km;
  if (n >= 1000) {
    snprintf(s, cap, "%ld,%03ld %s", n / 1000, n % 1000, miles ? "mi" : "km");
  } else {
    snprintf(s, cap, "%ld %s", n, miles ? "mi" : "km");
  }
  return s;
}

static int by_band(const void *a, const void *b) { return ((const band_t *)a)->band - ((const band_t *)b)->band; }

static void title_bar(const char *callsign) {
  static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                       "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  char text[80] = "The last 24 hours";
  int month, day, hour, minute;
  if (sscanf(data.asked, "%*d-%d-%d %d:%d", &month, &day, &hour, &minute) == 4 && month >= 1 && month <= 12) {
    snprintf(text, sizeof(text), "24 hours to %d %s %02d:%02d UTC", day, months[month - 1], hour, minute);
  }
  gfx_rect(0, 0, EPD_WIDTH, 44, GFX_BLACK);
  gfx_text(&font_bold, EPD_WIDTH - 14, 11, GFX_RIGHT, GFX_WHITE, text);
  snprintf(text, sizeof(text), "WSPR  %.15s", callsign);
  gfx_text(&font_title, 14, 5, GFX_LEFT, GFX_WHITE, text);
}

static void map_section(void) {
  static map_place_t places[MAX_RECEIVERS + 1];
  int count = 0;
  if (data.spots > 0) places[count++] = data.home;
  for (int i = 0; i < data.receiver_count; i++) {
    places[count++] = (map_place_t){data.receiver[i].lat, data.receiver[i].lon};
  }
  map_view_t view;
  map_fit(&view, 0, MAP_TOP, EPD_WIDTH, MAP_HEIGHT, places, count);
  map_draw(&view, true);

  for (int i = 0; i < data.receiver_count; i++) map_path(&view, data.home, places[i + 1]);
  int x, y;
  for (int i = 0; i < data.receiver_count; i++) {
    if (!map_project(&view, data.receiver[i].lat, data.receiver[i].lon, &x, &y)) continue;
    gfx_disc(x, y, 4, GFX_WHITE);
    gfx_disc(x, y, 3, GFX_BLACK);
  }
  if (data.spots > 0 && map_project(&view, data.home.lat, data.home.lon, &x, &y)) {
    gfx_disc(x, y, 8, GFX_WHITE);
    gfx_disc(x, y, 7, GFX_BLACK);
    gfx_disc(x, y, 4, GFX_WHITE);
    gfx_disc(x, y, 2, GFX_BLACK);
  }
  gfx_unclip();
  gfx_line(0, MAP_TOP + MAP_HEIGHT, EPD_WIDTH, MAP_TOP + MAP_HEIGHT, 1, GFX_BLACK);
}

static void footer(bool miles) {
  char text[64], s[24];

  // Totals.
  snprintf(text, sizeof(text), "%d", data.receivers);
  int x = 14 + gfx_text(&font_title, 14, FOOT, GFX_LEFT, GFX_BLACK, text);
  gfx_text(&font_text, x + 8, FOOT + 9, GFX_LEFT, GFX_BLACK, data.receivers == 1 ? "receiver" : "receivers");
  snprintf(text, sizeof(text), "%d %s", data.spots, data.spots == 1 ? "spot" : "spots");
  gfx_text(&font_text, 14, FOOT + 38, GFX_LEFT, GFX_BLACK, text);
  snprintf(text, sizeof(text), "from %s", data.locator);
  gfx_text(&font_text, 14, FOOT + 62, GFX_LEFT, GFX_BLACK, data.locator[0] ? text : "");

  // The farthest receiver.
  const receiver_t *far = NULL;
  for (int i = 0; i < data.receiver_count; i++) {
    if (!far || data.receiver[i].km > far->km) far = &data.receiver[i];
  }
  if (far) {
    gfx_text(&font_text, 230, FOOT + 9, GFX_LEFT, GFX_BLACK, "Farthest");
    gfx_text(&font_title, 230, FOOT + 30, GFX_LEFT, GFX_BLACK, far->call);
    snprintf(text, sizeof(text), "%s, %+d dB", distance(s, sizeof(s), far->km, miles), far->snr);
    gfx_text(&font_text, 230, FOOT + 66, GFX_LEFT, GFX_BLACK, text);
  }

  // Receivers per band: up to two columns of four, the busiest bands if there are more.
  enum { ROWS = 4, SHOWN = 2 * ROWS };
  while (data.band_count > SHOWN) {
    int least = 0;
    for (int i = 1; i < data.band_count; i++) {
      if (data.band[i].receivers < data.band[least].receivers) least = i;
    }
    data.band[least] = data.band[--data.band_count];
  }
  qsort(data.band, data.band_count, sizeof(data.band[0]), by_band);
  int reach = 1; // the farthest of all bands
  for (int i = 0; i < data.band_count; i++) {
    if (data.band[i].km > reach) reach = data.band[i].km;
  }
  for (int i = 0; i < data.band_count; i++) {
    int left = 470 + (i / ROWS) * 170, top = FOOT + 2 + (i % ROWS) * 23;
    gfx_text(&font_bold, left + 52, top, GFX_RIGHT, GFX_BLACK, band_name(data.band[i].band));
    snprintf(text, sizeof(text), "%d", data.band[i].receivers);
    gfx_text(&font_text, left + 96, top, GFX_RIGHT, GFX_BLACK, text);
    // A bar for how far the band reached, compared with the best band.
    int bar = (int)((long long)data.band[i].km * 56 / reach);
    gfx_rect(left + 104, top + 5, bar < 2 ? 2 : bar > 56 ? 56 : bar, 11, GFX_BLACK);
  }
}

bool wspr_draw(const char *answer, const char *callsign, bool miles, uint8_t *frame, char *err, size_t err_size) {
  if (!parse(answer)) {
    snprintf(err, err_size, "unexpected answer: %.30s", answer);
    for (char *c = err; *c; c++) {
      if (*c == '\n' || *c == '\t') *c = ' ';
    }
    return false;
  }
  gfx_begin(frame);
  title_bar(callsign);
  map_section();
  footer(miles);
  return true;
}
