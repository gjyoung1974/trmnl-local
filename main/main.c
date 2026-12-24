// TRMNL OG as a network display. What it shows is a setting (settings.h):
//
// - a weather forecast: every few minutes it fetches the forecast from
//   open-meteo.com and draws it itself (weather.c, gfx.c). No server of your
//   own is needed.
// - a WSPR map: where a station's WSPR transmissions were received, from
//   wspr.live (wspr.c, map.c). It can take turns with the forecast.
// - GitHub: a user's open issues and latest repositories (github.c).
// - a MUF map: the maximum usable frequency over the world, from
//   prop.kc2g.com (muf.c, map.c).
// - space weather: solar flux, K index and forecast, NOAA's storm scales,
//   from services.swpc.noaa.gov (space.c).
// - Hacker News: the front page (hn.c).
// - xkcd: the latest comic, decoded and scaled on the device (xkcd.c, png.c).
// - sun and moon: rising, setting and the moon's phase, worked out here
//   (sky.c); satellite passes, from orbits fetched twice a day (sat.c,
//   orbit.c); the aurora forecast on a map (aurora.c).
//   These screens take turns, one per update, if several are switched on.
// - a page: every few seconds it fetches a URL from a server on the local
//   network and shows the response.
//
// A page, like the device's own messages, is text for the terminal emulator
// in term.c: plain text, with the escape sequences it understands for bold,
// reverse and positioning. Each page replaces the whole screen.
//
// Between requests the device can deep sleep, to run from its battery; it
// stays awake while a computer is connected to the USB port.
//
// The settings start out as the values in config.h and are changed with the
// menu on the USB serial port (console.c).
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "console.h"
#include "driver/usb_serial_jtag.h"
#include "epd.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_sleep.h"
#include "aurora.h"
#include "github.h"
#include "hn.h"
#include "httpdate.h"
#include "muf.h"
#include "sat.h"
#include "sky.h"
#include "space.h"
#include "xkcd.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net.h"
#include "settings.h"
#include "term.h"
#include "weather.h"
#include "wspr.h"

// After this many flicker-free partial updates, do one flashing update to
// clear the ghosting they leave behind. A forecast, and a page that starts
// with a form feed, also get one.
#ifndef FULL_REFRESH_EVERY
#define FULL_REFRESH_EVERY 20
#endif

#define WIFI_WAIT_MS 15000

static const char *TAG = "main";

static settings_t settings;

// The frame that is drawn into. A second one, with what the panel shows, is
// only needed for updates without a flash, which only pages from a server
// get: it is allocated for those alone. That leaves the other screens 48 kB
// more for their encrypted connections, which fail when memory is short.
static uint8_t frame[TERM_FB_SIZE];
static uint8_t *next = frame, *shown;
static bool panel_in_sync; // false until the panel is known to show what was drawn last
static int partials;

// What the server sent last: a page, or a forecast as JSON.
static char incoming[8192];

// These survive deep sleep (the panel keeps its picture meanwhile).
static RTC_DATA_ATTR bool have_page; // something other than a message is on screen
static RTC_DATA_ATTR int failures;   // requests that failed in a row
static RTC_DATA_ATTR int turn;       // counts updates, for screens that take turns
static RTC_DATA_ATTR time_t not_before[SHOW_COUNT]; // when each screen may be shown again
static RTC_DATA_ATTR int comic_shown, comic_times;  // the last xkcd comic shown, and how often
static RTC_DATA_ATTR int zone_offset_s;             // local time is UTC plus this,
static RTC_DATA_ATTR time_t zone_asked;             // as open-meteo said then (0: never)
static RTC_DATA_ATTR sat_passes_t passes;           // the satellite passes worked out last
static RTC_DATA_ATTR uint32_t on_panel;            // the picture on the panel (see picture()); 0: not known
static RTC_DATA_ATTR char problem_text[120];       // the last thing that went wrong,
static RTC_DATA_ATTR time_t problem_at;            // and when
// These survive a restart as well (but not a power cut): how often an update
// hung and was cut short.
static RTC_NOINIT_ATTR uint32_t stalls_valid, stalls;
static bool woke_from_sleep;
static bool sleeps; // the device sleeps between updates

static void note_problem(const char *what, const char *why) {
  snprintf(problem_text, sizeof(problem_text), "%s: %s", what, why);
  problem_at = time(NULL);
}

// What fetch returns for a screen that has nothing new to show: the next
// screen gets the turn.
#define NOTHING_NEW (-2)
#define COMIC_TIMES 3 // a comic is shown this often, then no more until the next

// A number that stands for a picture: never 0.
static uint32_t picture(const uint8_t *pixels) {
  uint32_t sum = 2166136261u;
  for (size_t i = 0; i < TERM_FB_SIZE; i++) sum = (sum ^ pixels[i]) * 16777619u;
  return sum ? sum : 1;
}

// Puts the frame drawn into `next` on the panel. Does nothing if that changes
// no pixel, which it can tell after a sleep too. `flash` asks for a flashing
// redraw.
static void present(bool flash) {
  uint32_t drawn = picture(next);
  if (drawn == on_panel) return;

  epd_mode_t mode = EPD_MODE_FAST;
  if (!panel_in_sync) {
    // After power-on the panel shows anything; after sleep, our last picture,
    // which a single flash replaces cleanly.
    mode = woke_from_sleep ? EPD_MODE_FAST : EPD_MODE_FULL;
  } else if (shown && !flash && partials < FULL_REFRESH_EVERY) {
    mode = EPD_MODE_PARTIAL; // goes by what the panel shows
  }
  esp_err_t err = epd_update(mode, shown, next);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "panel update failed: %s", esp_err_to_name(err));
    note_problem("the panel", esp_err_to_name(err));
    panel_in_sync = false; // the next call does a full update
    on_panel = 0;
    return;
  }
  if (shown) memcpy(shown, next, TERM_FB_SIZE);
  on_panel = drawn;
  partials = mode == EPD_MODE_PARTIAL ? partials + 1 : 0;
  panel_in_sync = true;
}

// Replaces the screen with text for the terminal emulator. A leading form
// feed asks for a flashing redraw.
static void show(const char *text, size_t len) {
  static const char hide_cursor[] = "\033[?25l";
  term_init();
  term_write((const uint8_t *)hide_cursor, sizeof(hide_cursor) - 1);
  term_write((const uint8_t *)text, len);
  term_render(next);
  present(len > 0 && text[0] == '\f');
}

static void showf(const char *fmt, ...) {
  char text[400];
  va_list args;
  va_start(args, fmt);
  int len = vsnprintf(text, sizeof(text), fmt, args);
  va_end(args);
  if (len >= (int)sizeof(text)) len = sizeof(text) - 1;
  show(text, len);
}

// Where a screen's data comes from, for messages.
static const char *source(show_t screen) {
  return screen == SHOW_WEATHER  ? "the forecast from open-meteo.com"
         : screen == SHOW_WSPR   ? "the WSPR spots from wspr.live"
         : screen == SHOW_GITHUB ? "issues and repositories from api.github.com"
         : screen == SHOW_MUF    ? "the MUF map from prop.kc2g.com"
         : screen == SHOW_SPACE  ? "space weather from services.swpc.noaa.gov"
         : screen == SHOW_HN     ? "Hacker News from hn.algolia.com"
         : screen == SHOW_XKCD   ? "the comic from xkcd.com"
         : screen == SHOW_SKY    ? "the time, for the sun and the moon"
         : screen == SHOW_SATS   ? "satellite orbits from celestrak.org"
         : screen == SHOW_AURORA ? "the aurora forecast from services.swpc.noaa.gov"
                                 : settings.page_url;
}

static void github_sink(void *ctx, const char *data, size_t len) {
  (void)ctx;
  github_feed(data, len);
}

// GitHub's answers are too large to hold: they are read as they arrive.
// Draws the screen into `next`. False with a short reason in err.
static bool fetch_github(char *url, size_t url_size, char *err, size_t err_size) {
  char date[NET_DATE_SIZE] = "";
  for (github_request_t request = 0; request < GITHUB_REQUESTS; request++) {
    if (github_url(url, url_size, settings.github_user, request) < 0) {
      snprintf(err, err_size, "no GitHub user in the settings");
      return false;
    }
    github_begin(request);
    if (!net_fetch(url, github_sink, NULL, date, err, err_size) || !github_end(err, err_size)) return false;
  }
  // GitHub's clock, from the response, tells how long ago things happened.
  github_draw(settings.github_user, http_date(date), next);
  return true;
}

static char muf_date[NET_DATE_SIZE];
static bool muf_begun;

// The night side needs the time: the server's own, from the Date header that
// came before the first data, so it is there right after a wake from sleep
// too; else the network's (NTP), if known.
static void muf_start(void) {
  time_t now = http_date(muf_date);
  if (now == 0 && net_time_known()) now = time(NULL);
  muf_begin(now, next);
  muf_begun = true;
}

static void muf_sink(void *ctx, const char *data, size_t len) {
  (void)ctx;
  if (!muf_begun) muf_start();
  muf_feed(data, len);
}

// The MUF contours are too large to hold as well: they are drawn as they
// arrive. False with a short reason in err.
static bool fetch_muf(char *err, size_t err_size) {
  muf_begun = false;
  if (!net_fetch(MUF_URL, muf_sink, NULL, muf_date, err, err_size)) return false;
  if (!muf_begun) muf_start();
  return muf_end(settings.latitude, settings.longitude, err, err_size);
}

static void space_sink(void *ctx, const char *data, size_t len) {
  (void)ctx;
  space_feed(data, len);
}

// Space weather is several small answers. Only the first, the K index, has
// to come: what the others would give is shown as "--" if they fail.
static bool fetch_space(char *err, size_t err_size) {
  char date[NET_DATE_SIZE] = "";
  time_t now = 0;
  for (space_request_t request = 0; request < SPACE_REQUESTS; request++) {
    space_begin(request);
    bool ok = net_fetch(space_url(request), space_sink, NULL, date, err, err_size);
    if (http_date(date)) now = http_date(date);
    if (ok && space_end(err, err_size)) continue;
    if (request == SPACE_KP) return false;
    ESP_LOGW(TAG, "%s: %s", space_url(request), err);
  }
  space_draw(now, next);
  return true;
}

static void hn_sink(void *ctx, const char *data, size_t len) {
  (void)ctx;
  hn_feed(data, len);
}

static bool fetch_hn(char *err, size_t err_size) {
  char date[NET_DATE_SIZE] = "";
  hn_begin();
  if (!net_fetch(HN_URL, hn_sink, NULL, date, err, err_size) || !hn_end(err, err_size)) return false;
  hn_draw(http_date(date), next);
  return true;
}

static void xkcd_sink(void *ctx, const char *data, size_t len) {
  (void)ctx;
  xkcd_feed(data, len);
}

static int xkcd_read(void *ctx, uint8_t *buf, size_t cap) {
  (void)ctx;
  return net_read((char *)buf, cap);
}

// The comic's picture is decoded as it arrives, which takes some 40 kB of
// working memory. It is asked for once the connection stands: setting up an
// encrypted connection is what takes most memory, and what fails first when
// there is too little. If the picture cannot be shown, the screen is the
// comic in words.
//
// A comic is shown COMIC_TIMES times, then its turn goes to the next screen
// until there is a new one (NOTHING_NEW).
static int fetch_xkcd(char *err, size_t err_size) {
  xkcd_begin();
  if (!net_fetch(XKCD_URL, xkcd_sink, NULL, NULL, err, err_size) || !xkcd_end(err, err_size)) return -1;
  if (xkcd_number() != comic_shown) {
    comic_shown = xkcd_number();
    comic_times = 0;
  }
  if (comic_times >= COMIC_TIMES) return NOTHING_NEW;
  comic_times++;
  bool open = net_open(xkcd_picture_url(), NULL, err, err_size);
  if (!open) ESP_LOGW(TAG, "%s: %s", xkcd_picture_url(), err);
  void *work = open ? malloc(XKCD_WORK_SIZE) : NULL;
  if (!xkcd_draw(work ? xkcd_read : NULL, NULL, next, work, XKCD_WORK_SIZE, err, err_size) && open) {
    ESP_LOGW(TAG, "%s: %s", xkcd_picture_url(), work ? err : "no memory to decode it");
    note_problem("the comic's picture", work ? err : "no memory to decode it");
  }
  free(work);
  net_close();
  return 0;
}

// The time, which the sun, the moon and the satellites go by. It comes from
// NTP once the Wi-Fi is up, and the clock keeps it through sleep.
static bool need_time(char *err, size_t err_size) {
  if (net_time_known()) return true;
  if (net_wait_online(WIFI_WAIT_MS)) {
    for (int i = 0; i < 100 && !net_time_known(); i++) vTaskDelay(pdMS_TO_TICKS(100));
  }
  if (!net_time_known()) snprintf(err, err_size, "the time is not known yet (no answer from %.40s)", settings.ntp_server);
  return net_time_known();
}

// Local time at the place in the settings: open-meteo knows its offset from
// UTC, summer time and all. Asked a few times a day (in plain http: small and
// quick). Returns the name of the time that *offset_s gives: "" for local
// time, "UTC" if the offset could not be had.
static const char *local_time(int *offset_s) {
  time_t now = time(NULL);
  if (!zone_asked || now < zone_asked || now - zone_asked > 6 * 3600) {
    char url[160], err[64];
    snprintf(url, sizeof(url),
             "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f&timezone=auto&daily=sunrise&forecast_days=1",
             settings.latitude, settings.longitude);
    int len = net_wait_online(WIFI_WAIT_MS) ? net_get(url, incoming, sizeof(incoming) - 1, err, sizeof(err)) : -1;
    const char *field = NULL;
    if (len > 0) {
      incoming[len] = '\0';
      field = strstr(incoming, "\"utc_offset_seconds\":");
    }
    if (field) {
      zone_offset_s = atoi(field + 21);
      zone_asked = now;
    } else {
      ESP_LOGW(TAG, "no local time from open-meteo%s", zone_asked ? ": keeping the old offset" : "");
    }
  }
  *offset_s = zone_asked ? zone_offset_s : 0;
  return zone_asked ? "" : "UTC";
}

static bool fetch_sky(char *err, size_t err_size) {
  if (!need_time(err, err_size)) return false;
  int offset_s;
  const char *zone = local_time(&offset_s);
  sky_draw(time(NULL), offset_s, zone, settings.place, settings.latitude, settings.longitude, next);
  return true;
}

// Working out one satellite's passes takes a second or two of arithmetic,
// and one piece of the answer can hold several satellites. So the answer is
// passed on a line at a time, with a pause whenever that took a while, to let
// the rest of the system have its turn (and keep the watchdog quiet).
static void sat_sink(void *ctx, const char *data, size_t len) {
  (void)ctx;
  while (len > 0) {
    const char *end = memchr(data, '\n', len);
    size_t line = end ? (size_t)(end - data) + 1 : len;
    int64_t began = esp_timer_get_time();
    sat_feed(data, line);
    if (esp_timer_get_time() - began > 200000) vTaskDelay(1);
    data += line;
    len -= line;
  }
  vTaskDelay(1);
}

// The passes are worked out when the list kept is used up or half a day old:
// other showings need no network.
static bool fetch_sats(char *err, size_t err_size) {
  if (!need_time(err, err_size)) return false;
  if (!sat_fresh(&passes, settings.satellites, settings.latitude, settings.longitude, time(NULL))) {
    if (!net_wait_online(WIFI_WAIT_MS)) {
      snprintf(err, err_size, "not connected to Wi-Fi \"%s\"", settings.wifi_ssid);
      return false;
    }
    sat_begin(&passes, settings.satellites, settings.latitude, settings.longitude, time(NULL));
    if (!net_fetch(SAT_URL, sat_sink, NULL, NULL, err, err_size) || !sat_end(err, err_size)) {
      passes.made = 0;
      return false;
    }
  }
  int offset_s;
  const char *zone = local_time(&offset_s);
  sat_draw(&passes, time(NULL), offset_s, zone, settings.place, next);
  return true;
}

static void aurora_sink(void *ctx, const char *data, size_t len) {
  static unsigned pieces;
  (void)ctx;
  aurora_feed(data, len);
  if (++pieces % 64 == 0) vTaskDelay(1); // a megabyte to read: the same, now and then
}

// The forecast is a grid of 22 kB, kept while the megabyte of the answer
// goes by.
static bool fetch_aurora(char *err, size_t err_size) {
  uint8_t *grid = malloc(AURORA_WORK_SIZE);
  if (!grid) {
    snprintf(err, err_size, "no memory for the forecast");
    return false;
  }
  aurora_begin(settings.latitude, settings.longitude, grid);
  bool ok = net_fetch(AURORA_URL, aurora_sink, NULL, NULL, err, err_size) && aurora_end(settings.place, next, err, err_size);
  free(grid);
  return ok;
}

// Fetches what a screen shows, into `incoming` if it fits there, and draws
// the screens that are drawn into `next`, ready to present. Returns a length
// (0 for the screens read as they arrive), -1 with a short reason in err, or
// NOTHING_NEW.
static int fetch(show_t screen, char *err, size_t err_size) {
  static char url[1536];
  // These two see to the network themselves: they mostly do without.
  if (screen == SHOW_SKY) return fetch_sky(err, err_size) ? 0 : -1;
  if (screen == SHOW_SATS) return fetch_sats(err, err_size) ? 0 : -1;
  if (!net_wait_online(WIFI_WAIT_MS)) {
    snprintf(err, err_size, "not connected to Wi-Fi \"%s\"", settings.wifi_ssid);
    return -1;
  }
  if (screen == SHOW_PAGE) return net_get(settings.page_url, incoming, sizeof(incoming), err, err_size);
  if (screen == SHOW_GITHUB) return fetch_github(url, sizeof(url), err, err_size) ? 0 : -1;
  if (screen == SHOW_MUF) return fetch_muf(err, err_size) ? 0 : -1;
  if (screen == SHOW_SPACE) return fetch_space(err, err_size) ? 0 : -1;
  if (screen == SHOW_HN) return fetch_hn(err, err_size) ? 0 : -1;
  if (screen == SHOW_XKCD) return fetch_xkcd(err, err_size);
  if (screen == SHOW_AURORA) return fetch_aurora(err, err_size) ? 0 : -1;

  int url_len = screen == SHOW_WSPR
                    ? wspr_url(url, sizeof(url), settings.callsign)
                    : weather_url(url, sizeof(url), settings.latitude, settings.longitude, settings.imperial);
  if (url_len < 0) {
    snprintf(err, err_size, screen == SHOW_WSPR ? "no call sign in the settings" : "forecast URL too long");
    return -1;
  }
  int len = net_get(url, incoming, sizeof(incoming) - 1, err, err_size);
  if (len < 0) return -1;
  incoming[len] = '\0';
  bool drawn = screen == SHOW_WSPR
                   ? wspr_draw(incoming, settings.callsign, settings.imperial, next, err, err_size)
                   : weather_draw(incoming, settings.place, settings.imperial, next, err, err_size);
  return drawn ? len : -1;
}

// Deep sleep until the next request, or until the button is pressed. Waking
// is a restart: app_main runs again, and only the RTC_DATA_ATTR variables
// keep their values.
static void deep_sleep(int seconds) {
  ESP_LOGI(TAG, "sleeping for %d s", seconds);
  net_stop();
  epd_sleep();
  esp_sleep_enable_timer_wakeup((uint64_t)seconds * 1000000);
  esp_deep_sleep_enable_gpio_wakeup(BIT64(PIN_BUTTON), ESP_GPIO_WAKEUP_GPIO_LOW);
  esp_deep_sleep_start();
}

// fetch(), with a note in the log of what it was and how long it took: the
// first thing to look at when the screens seem to stand still.
static int timed_fetch(show_t screen, char *err, size_t err_size) {
  int64_t began = esp_timer_get_time();
  ESP_LOGI(TAG, "loading %s", source(screen));
  int len = fetch(screen, err, err_size);
  ESP_LOGI(TAG, "%s: %s after %d ms", source(screen), len == NOTHING_NEW ? "nothing new" : len < 0 ? "failed" : "done",
           (int)((esp_timer_get_time() - began) / 1000));
  return len;
}

// An update that hangs (a server that never answers and never hangs up, a
// fault in the Wi-Fi) would leave the panel as it is for good, and on battery
// drain it within a day. So every update has to end within DEADLINE_S: if it
// does not, the device sleeps until the next one is due as if it had failed,
// or, where it does not sleep, starts over.
#define DEADLINE_S     300
#define MISSES_AT_ONCE 3 // screens tried in one update before giving up until the next
static esp_timer_handle_t deadline;
static int sleep_s;

static void on_deadline(void *arg) {
  (void)arg;
  ESP_LOGE(TAG, "the update did not end within %d s: cutting it short", DEADLINE_S);
  if (stalls_valid != 0x57a11ed) stalls = 0;
  stalls_valid = 0x57a11ed;
  stalls++;
  if (sleeps && !usb_serial_jtag_is_connected()) {
    esp_sleep_enable_timer_wakeup((uint64_t)sleep_s * 1000000);
    esp_deep_sleep_enable_gpio_wakeup(BIT64(PIN_BUTTON), ESP_GPIO_WAKEUP_GPIO_LOW);
    esp_deep_sleep_start();
  }
  esp_restart();
}

// For the settings menu: how the device is doing.
void main_status(char *buf, size_t cap) {
  static const char *const reasons[] = {
      [ESP_RST_POWERON] = "power on", [ESP_RST_SW] = "restart",       [ESP_RST_PANIC] = "a crash",
      [ESP_RST_INT_WDT] = "watchdog", [ESP_RST_TASK_WDT] = "watchdog", [ESP_RST_WDT] = "watchdog",
      [ESP_RST_DEEPSLEEP] = "waking from sleep", [ESP_RST_BROWNOUT] = "low supply voltage", [ESP_RST_USB] = "the USB port",
  };
  esp_reset_reason_t reason = esp_reset_reason();
  const char *why = (size_t)reason < sizeof(reasons) / sizeof(reasons[0]) && reasons[reason] ? reasons[reason] : "something else";
  int used = snprintf(buf, cap, "Memory: %u kB free, %u kB at the lowest\nStarted by: %s\n",
                      (unsigned)esp_get_free_heap_size() / 1024, (unsigned)esp_get_minimum_free_heap_size() / 1024, why);
  if (used < (int)cap && stalls_valid == 0x57a11ed && stalls > 0) {
    used += snprintf(buf + used, cap - (size_t)used, "Updates cut short because they hung: %u\n", (unsigned)stalls);
  }
  if (used < (int)cap && problem_text[0]) {
    long ago = (long)(time(NULL) - problem_at) / 60;
    if (ago >= 0 && ago < 100000) snprintf(buf + used, cap - (size_t)used, "Last problem, %ld min ago: %s\n", ago, problem_text);
    else snprintf(buf + used, cap - (size_t)used, "Last problem: %s\n", problem_text);
  }
}

// Whether a screen may be shown now, by how often it is set to show.
static bool due(show_t screen) {
  time_t now = time(NULL), from = not_before[screen];
  // A time far ahead is from before the clock was set, or after: no bar.
  return now >= from || from - now > 8 * 86400;
}

// Bars a screen for some minutes (a little less, so that a turn that comes
// round right on time counts).
static void put_off(show_t screen, int minutes) {
  not_before[screen] = minutes > 0 ? time(NULL) + minutes * 60 - 45 : 0;
}

void app_main(void) {
  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  woke_from_sleep = cause == ESP_SLEEP_WAKEUP_TIMER || cause == ESP_SLEEP_WAKEUP_GPIO;

  settings_load(&settings);
  ESP_ERROR_CHECK(epd_init());
  console_start(&settings);
  if (settings.page) shown = calloc(1, TERM_FB_SIZE); // before the Wi-Fi takes its share; without it every update flashes
  net_start(settings.wifi_ssid, settings.wifi_password); // joins while the first screen is drawn
  net_time_start(settings.ntp_server);
  if (!woke_from_sleep) {
    have_page = false;
    failures = 0;
    turn = 0;
    memset(not_before, 0, sizeof(not_before));
    on_panel = 0;
    problem_text[0] = '\0';
    if (esp_reset_reason() == ESP_RST_POWERON) stalls_valid = 0;
    comic_shown = comic_times = 0;
    zone_asked = 0;
    passes.made = 0;
    showf("Joining Wi-Fi \"%s\"...\n\nTo change the settings, connect a computer to the USB port, open a terminal\n"
          "on it and press Enter.%s\n",
          settings.wifi_ssid, settings.sleep ? " If the device sleeps, press its button first." : "");
  }

  // Seconds between requests, and after one that failed. What is on screen
  // stays there until max_failures requests in a row have failed; then the
  // error replaces it.
  bool page = settings.page;
  // The screens that take turns; the forecast if none is switched on.
  show_t screens[SHOW_COUNT];
  int screen_count = 0;
  if (settings.weather) screens[screen_count++] = SHOW_WEATHER;
  if (settings.wspr) screens[screen_count++] = SHOW_WSPR;
  if (settings.github) screens[screen_count++] = SHOW_GITHUB;
  if (settings.muf) screens[screen_count++] = SHOW_MUF;
  if (settings.space) screens[screen_count++] = SHOW_SPACE;
  if (settings.aurora) screens[screen_count++] = SHOW_AURORA;
  if (settings.sats) screens[screen_count++] = SHOW_SATS;
  if (settings.sky) screens[screen_count++] = SHOW_SKY;
  if (settings.hn) screens[screen_count++] = SHOW_HN;
  if (settings.xkcd) screens[screen_count++] = SHOW_XKCD;
  if (screen_count == 0) screens[screen_count++] = SHOW_WEATHER;
  int interval_s = page ? settings.poll_s : settings.refresh_min * 60;
  int retry_s = page ? settings.poll_s : 60;
  int max_failures = page ? 3 : 30; // a forecast or a map stays useful for a while
  // Sleeping only pays off for long intervals: every wake-up joins the Wi-Fi
  // again and redraws with a flash. Asleep, a failed request is not retried
  // early, to spare the battery when the network is down.
  bool sleepy = settings.sleep && interval_s >= 60;
  sleeps = sleepy;
  sleep_s = interval_s;
  const esp_timer_create_args_t timer = {.callback = on_deadline, .name = "deadline"};
  ESP_ERROR_CHECK(esp_timer_create(&timer, &deadline));
  if (sleepy) {
    retry_s = interval_s;
    max_failures = 3;
  }

  for (;;) {
    // Whatever happens, this update ends: see on_deadline.
    esp_timer_stop(deadline);
    esp_timer_start_once(deadline, DEADLINE_S * 1000000ULL);

    // The next screen in turn that is due: some are set to show less often
    // than at every turn, and one may have nothing new. If a screen cannot be
    // had, the next one gets its turn right away, so that one server that is
    // down does not leave the panel as it is; but not more than a few, and
    // none without the network.
    show_t screen = SHOW_PAGE, missed = SHOW_PAGE;
    char err[96] = "", problem[96] = "";
    int len = page ? timed_fetch(screen, err, sizeof(err)) : NOTHING_NEW, misses = 0;
    if (page && len < 0) {
      misses = 1;
      snprintf(problem, sizeof(problem), "%s", err);
    }
    for (int tried = 0; !page && tried < screen_count && len < 0 && misses < MISSES_AT_ONCE; tried++) {
      screen = screens[turn++ % screen_count];
      if (!due(screen)) continue;
      len = timed_fetch(screen, err, sizeof(err));
      if (len == NOTHING_NEW) {
        put_off(screen, 60); // not worth asking again at every turn
      } else if (len < 0) {
        ESP_LOGW(TAG, "%s: %s", source(screen), err);
        note_problem(source(screen), err);
        if (misses++ == 0) {
          missed = screen;
          snprintf(problem, sizeof(problem), "%s", err);
        }
        if (!net_wait_online(0)) break; // the others would fare no better
      }
    }
    if (len >= 0) {
      if (!page) put_off(screen, settings.every_min[screen]);
      if (page) show(incoming, len);
      else present(true); // fetch drew it
      have_page = true;
      failures = 0;
    } else if (misses == 0) {
      ESP_LOGI(TAG, "no screen is due: the panel stays as it is");
    } else {
      if (page) {
        ESP_LOGW(TAG, "%s: %s", source(screen), problem);
        note_problem(source(screen), problem);
      }
      if (!have_page || ++failures >= max_failures) {
        showf("Cannot load %s\n%s\n\nTrying again every %d s.\n", source(page ? screen : missed), problem, retry_s);
        have_page = false;
      }
    }
    ESP_LOGI(TAG, "memory: %u bytes free, %u at the lowest", (unsigned)esp_get_free_heap_size(),
             (unsigned)esp_get_minimum_free_heap_size());
    esp_timer_stop(deadline);

    int wait_s = len >= 0 || misses == 0 ? interval_s : retry_s;
    // A computer on the USB port keeps the device awake, for the settings
    // menu, the log and flashing. (A charger does not: it is no USB host.)
    if (sleepy && !usb_serial_jtag_is_connected()) deep_sleep(wait_s);
    vTaskDelay(pdMS_TO_TICKS(wait_s * 1000));
  }
}
