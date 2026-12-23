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
#include <string.h>

#include "board.h"
#include "console.h"
#include "driver/usb_serial_jtag.h"
#include "epd.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "github.h"
#include "httpdate.h"
#include "muf.h"
#include "space.h"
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

static uint8_t frames[2][TERM_FB_SIZE];
static uint8_t *shown = frames[0], *next = frames[1];
static bool panel_in_sync; // false until `shown` is really what the panel shows
static int partials;

// What the server sent last: a page, or a forecast as JSON.
static char incoming[8192];

// These survive deep sleep (the panel keeps its picture meanwhile).
static RTC_DATA_ATTR bool have_page; // something other than a message is on screen
static RTC_DATA_ATTR int failures;   // requests that failed in a row
static RTC_DATA_ATTR int turn;       // counts updates, for screens that take turns
static bool woke_from_sleep;

// Puts the frame drawn into `next` on the panel. Does nothing if that changes
// no pixel. `flash` asks for a flashing redraw.
static void present(bool flash) {
  if (panel_in_sync && memcmp(next, shown, TERM_FB_SIZE) == 0) return;

  epd_mode_t mode = EPD_MODE_PARTIAL;
  if (!panel_in_sync) {
    // After power-on the panel shows anything; after sleep, our last picture,
    // which a single flash replaces cleanly.
    mode = woke_from_sleep ? EPD_MODE_FAST : EPD_MODE_FULL;
  } else if (flash || partials >= FULL_REFRESH_EVERY) {
    mode = EPD_MODE_FAST;
  }
  esp_err_t err = epd_update(mode, shown, next);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "panel update failed: %s", esp_err_to_name(err));
    panel_in_sync = false; // the next call does a full update
    return;
  }
  uint8_t *tmp = shown;
  shown = next;
  next = tmp;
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

// Fetches what a screen shows, into `incoming` if it fits there, and draws
// the screens that are drawn into `next`, ready to present. Returns a length
// (0 for the screens read as they arrive), or -1 with a short reason in err.
static int fetch(show_t screen, char *err, size_t err_size) {
  static char url[1536];
  if (!net_wait_online(WIFI_WAIT_MS)) {
    snprintf(err, err_size, "not connected to Wi-Fi \"%s\"", settings.wifi_ssid);
    return -1;
  }
  if (screen == SHOW_PAGE) return net_get(settings.page_url, incoming, sizeof(incoming), err, err_size);
  if (screen == SHOW_GITHUB) return fetch_github(url, sizeof(url), err, err_size) ? 0 : -1;
  if (screen == SHOW_MUF) return fetch_muf(err, err_size) ? 0 : -1;
  if (screen == SHOW_SPACE) return fetch_space(err, err_size) ? 0 : -1;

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

void app_main(void) {
  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  woke_from_sleep = cause == ESP_SLEEP_WAKEUP_TIMER || cause == ESP_SLEEP_WAKEUP_GPIO;

  settings_load(&settings);
  ESP_ERROR_CHECK(epd_init());
  console_start(&settings);
  net_start(settings.wifi_ssid, settings.wifi_password); // joins while the first screen is drawn
  net_time_start(settings.ntp_server);
  if (!woke_from_sleep) {
    have_page = false;
    failures = 0;
    turn = 0;
    showf("Joining Wi-Fi \"%s\"...\n\nTo change the settings, connect a computer to the USB port, open a terminal\n"
          "on it and press Enter.%s\n",
          settings.wifi_ssid, settings.sleep ? " If the device sleeps, press its button first." : "");
  }

  // Seconds between requests, and after one that failed. What is on screen
  // stays there until max_failures requests in a row have failed; then the
  // error replaces it.
  bool page = settings.page;
  // The screens that take turns; the forecast if none is switched on.
  show_t screens[5];
  int screen_count = 0;
  if (settings.weather) screens[screen_count++] = SHOW_WEATHER;
  if (settings.wspr) screens[screen_count++] = SHOW_WSPR;
  if (settings.github) screens[screen_count++] = SHOW_GITHUB;
  if (settings.muf) screens[screen_count++] = SHOW_MUF;
  if (settings.space) screens[screen_count++] = SHOW_SPACE;
  if (screen_count == 0) screens[screen_count++] = SHOW_WEATHER;
  int interval_s = page ? settings.poll_s : settings.refresh_min * 60;
  int retry_s = page ? settings.poll_s : 60;
  int max_failures = page ? 3 : 30; // a forecast or a map stays useful for a while
  // Sleeping only pays off for long intervals: every wake-up joins the Wi-Fi
  // again and redraws with a flash. Asleep, a failed request is not retried
  // early, to spare the battery when the network is down.
  bool sleepy = settings.sleep && interval_s >= 60;
  if (sleepy) {
    retry_s = interval_s;
    max_failures = 3;
  }

  for (;;) {
    show_t screen = page ? SHOW_PAGE : screens[turn++ % screen_count];
    char err[96];
    int len = fetch(screen, err, sizeof(err));
    if (len >= 0) {
      if (page) show(incoming, len);
      else present(true); // fetch drew it
      have_page = true;
      failures = 0;
    } else {
      ESP_LOGW(TAG, "%s: %s", source(screen), err);
      if (!have_page || ++failures >= max_failures) {
        showf("Cannot load %s\n%s\n\nTrying again every %d s.\n", source(screen), err, retry_s);
        have_page = false;
      }
    }

    int wait_s = len >= 0 ? interval_s : retry_s;
    // A computer on the USB port keeps the device awake, for the settings
    // menu, the log and flashing. (A charger does not: it is no USB host.)
    if (sleepy && !usb_serial_jtag_is_connected()) deep_sleep(wait_s);
    vTaskDelay(pdMS_TO_TICKS(wait_s * 1000));
  }
}
