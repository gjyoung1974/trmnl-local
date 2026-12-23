// TRMNL OG as a network display: every POLL_INTERVAL_S seconds it fetches
// PAGE_URL from a server on the local network and shows the response.
//
// The response is text for the terminal emulator in term.c: plain text, with
// the escape sequences it understands for bold, reverse and positioning.
// Each response replaces the whole screen.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "epd.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net.h"
#include "term.h"

// After this many flicker-free partial updates, do one flashing update to
// clear the ghosting they leave behind. A page that starts with a form feed
// also gets one.
#ifndef FULL_REFRESH_EVERY
#define FULL_REFRESH_EVERY 20
#endif

// A page that is on screen stays there until this many requests in a row
// have failed; then the error replaces it.
#define MAX_FAILURES 3

#define WIFI_WAIT_MS 15000

static const char *TAG = "main";

static uint8_t frames[2][TERM_FB_SIZE];
static uint8_t *shown = frames[0], *next = frames[1];
static bool panel_in_sync; // false until `shown` is really what the panel shows
static int partials;

static char page[8192];

// Replaces the screen with `text`. Does nothing if that changes no pixel.
static void show(const char *text, size_t len) {
  static const char hide_cursor[] = "\033[?25l";
  bool flash = len > 0 && text[0] == '\f';

  term_init();
  term_write((const uint8_t *)hide_cursor, sizeof(hide_cursor) - 1);
  term_write((const uint8_t *)text, len);
  term_render(next);
  if (panel_in_sync && memcmp(next, shown, TERM_FB_SIZE) == 0) return;

  epd_mode_t mode = EPD_MODE_PARTIAL;
  if (!panel_in_sync) {
    mode = EPD_MODE_FULL;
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

static void showf(const char *fmt, ...) {
  char text[400];
  va_list args;
  va_start(args, fmt);
  int len = vsnprintf(text, sizeof(text), fmt, args);
  va_end(args);
  if (len >= (int)sizeof(text)) len = sizeof(text) - 1;
  show(text, len);
}

void app_main(void) {
  ESP_ERROR_CHECK(epd_init());
  net_start(WIFI_SSID, WIFI_PASSWORD); // joins while the first screen is drawn
  showf("Joining Wi-Fi \"%s\"...\n", WIFI_SSID);

  bool have_page = false;
  int failures = 0;
  for (;;) {
    char err[64];
    int len = -1;
    if (!net_wait_online(WIFI_WAIT_MS)) {
      snprintf(err, sizeof(err), "not connected to Wi-Fi \"%s\"", WIFI_SSID);
    } else {
      len = net_get(PAGE_URL, page, sizeof(page), err, sizeof(err));
    }

    if (len >= 0) {
      show(page, len);
      have_page = true;
      failures = 0;
    } else {
      ESP_LOGW(TAG, "%s: %s", PAGE_URL, err);
      if (!have_page || ++failures >= MAX_FAILURES) {
        showf("Cannot load %s\n%s\n\nTrying again every %d s.\n", PAGE_URL, err, POLL_INTERVAL_S);
        have_page = false;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(POLL_INTERVAL_S * 1000));
  }
}
