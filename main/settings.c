#include "settings.h"

#include <string.h>

#include "config.h"
#include "esp_err.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

// config.h files from before a setting existed do not have it.
#ifndef WEATHER_PLACE
#define WEATHER_PLACE "Seattle, Washington"
#endif
#ifndef WEATHER_LATITUDE
#define WEATHER_LATITUDE  47.6062
#define WEATHER_LONGITUDE -122.3321
#endif
#ifndef WEATHER_IMPERIAL
#define WEATHER_IMPERIAL 1
#endif
#ifndef WEATHER_REFRESH_MIN
#define WEATHER_REFRESH_MIN 15
#endif
#ifndef SLEEP
#define SLEEP 1
#endif
#ifndef WSPR_CALLSIGN
#define WSPR_CALLSIGN ""
#endif
#ifndef GITHUB_USER
#define GITHUB_USER ""
#endif
#ifndef SCREEN_WEATHER
#define SCREEN_WEATHER 1
#endif
#ifndef SCREEN_WSPR
#define SCREEN_WSPR 0
#endif
#ifndef SCREEN_GITHUB
#define SCREEN_GITHUB 0
#endif
#ifndef SCREEN_MUF
#define SCREEN_MUF 0
#endif
#ifndef SCREEN_SPACE
#define SCREEN_SPACE 0
#endif
#ifndef SCREEN_HN
#define SCREEN_HN 0
#endif
#ifndef SCREEN_XKCD
#define SCREEN_XKCD 0
#endif
#ifndef SCREEN_SKY
#define SCREEN_SKY 0
#endif
#ifndef SCREEN_SATS
#define SCREEN_SATS 0
#endif
#ifndef SCREEN_AURORA
#define SCREEN_AURORA 0
#endif
#ifndef SATELLITES
#define SATELLITES "25544, 27607, 43017, 44909, 7530"
#endif
// How often each screen is shown at most, in minutes; 0: whenever its turn comes.
#ifndef SCREEN_WEATHER_EVERY_MIN
#define SCREEN_WEATHER_EVERY_MIN 0
#endif
#ifndef SCREEN_WSPR_EVERY_MIN
#define SCREEN_WSPR_EVERY_MIN 0
#endif
#ifndef SCREEN_GITHUB_EVERY_MIN
#define SCREEN_GITHUB_EVERY_MIN 0
#endif
#ifndef SCREEN_MUF_EVERY_MIN
#define SCREEN_MUF_EVERY_MIN 0
#endif
#ifndef SCREEN_SPACE_EVERY_MIN
#define SCREEN_SPACE_EVERY_MIN 0
#endif
#ifndef SCREEN_HN_EVERY_MIN
#define SCREEN_HN_EVERY_MIN 0
#endif
#ifndef SCREEN_XKCD_EVERY_MIN
#define SCREEN_XKCD_EVERY_MIN 0
#endif
#ifndef SCREEN_SKY_EVERY_MIN
#define SCREEN_SKY_EVERY_MIN 0
#endif
#ifndef SCREEN_SATS_EVERY_MIN
#define SCREEN_SATS_EVERY_MIN 0
#endif
#ifndef SCREEN_AURORA_EVERY_MIN
#define SCREEN_AURORA_EVERY_MIN 60
#endif
#ifndef SCREEN_PAGE
#define SCREEN_PAGE 0
#endif
#ifndef PAGE_URL
#define PAGE_URL "http://192.168.1.10:8080/"
#endif
#ifndef POLL_INTERVAL_S
#define POLL_INTERVAL_S 30
#endif
#ifndef NTP_SERVER
#define NTP_SERVER "pool.ntp.org"
#endif

// The settings live in the stock firmware's NVS partition, under a name of
// their own: the stock firmware's saved settings there are left alone, and
// the partition is never erased.
#define NAMESPACE "trmnl-term"
#define KEY       "settings"
#define VERSION   8 // change when settings_t changes: older saved settings are then ignored

typedef struct {
  int version;
  settings_t settings;
} saved_t;

static const char *TAG = "settings";

void settings_defaults(settings_t *s) {
  memset(s, 0, sizeof(*s));
  strlcpy(s->wifi_ssid, WIFI_SSID, sizeof(s->wifi_ssid));
  strlcpy(s->wifi_password, WIFI_PASSWORD, sizeof(s->wifi_password));
  s->weather = SCREEN_WEATHER;
  s->wspr = SCREEN_WSPR;
  s->github = SCREEN_GITHUB;
  s->muf = SCREEN_MUF;
  s->space = SCREEN_SPACE;
  s->hn = SCREEN_HN;
  s->xkcd = SCREEN_XKCD;
  s->sky = SCREEN_SKY;
  s->sats = SCREEN_SATS;
  s->aurora = SCREEN_AURORA;
  strlcpy(s->satellites, SATELLITES, sizeof(s->satellites));
  s->every_min[SHOW_WEATHER] = SCREEN_WEATHER_EVERY_MIN;
  s->every_min[SHOW_WSPR] = SCREEN_WSPR_EVERY_MIN;
  s->every_min[SHOW_GITHUB] = SCREEN_GITHUB_EVERY_MIN;
  s->every_min[SHOW_MUF] = SCREEN_MUF_EVERY_MIN;
  s->every_min[SHOW_SPACE] = SCREEN_SPACE_EVERY_MIN;
  s->every_min[SHOW_HN] = SCREEN_HN_EVERY_MIN;
  s->every_min[SHOW_XKCD] = SCREEN_XKCD_EVERY_MIN;
  s->every_min[SHOW_SKY] = SCREEN_SKY_EVERY_MIN;
  s->every_min[SHOW_SATS] = SCREEN_SATS_EVERY_MIN;
  s->every_min[SHOW_AURORA] = SCREEN_AURORA_EVERY_MIN;
  s->page = SCREEN_PAGE;
  strlcpy(s->github_user, GITHUB_USER, sizeof(s->github_user));
  strlcpy(s->place, WEATHER_PLACE, sizeof(s->place));
  s->latitude = WEATHER_LATITUDE;
  s->longitude = WEATHER_LONGITUDE;
  s->imperial = WEATHER_IMPERIAL;
  s->refresh_min = WEATHER_REFRESH_MIN;
  strlcpy(s->callsign, WSPR_CALLSIGN, sizeof(s->callsign));
  strlcpy(s->page_url, PAGE_URL, sizeof(s->page_url));
  s->poll_s = POLL_INTERVAL_S;
  s->sleep = SLEEP;
  strlcpy(s->ntp_server, NTP_SERVER, sizeof(s->ntp_server));
}

void settings_load(settings_t *s) {
  settings_defaults(s);

  // NVS also caches the radio calibration for the Wi-Fi driver.
  esp_err_t err = nvs_flash_init();
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "nvs: %s (settings cannot be saved)", esp_err_to_name(err));
    return;
  }
  nvs_handle_t nvs;
  if (nvs_open(NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) return; // nothing saved yet
  static saved_t saved;
  size_t size = sizeof(saved);
  if (nvs_get_blob(nvs, KEY, &saved, &size) == ESP_OK && size == sizeof(saved) && saved.version == VERSION) {
    *s = saved.settings;
    ESP_LOGI(TAG, "using the saved settings");
  }
  nvs_close(nvs);
}

const char *settings_save(const settings_t *s) {
  static saved_t saved;
  saved.version = VERSION;
  saved.settings = *s;
  nvs_handle_t nvs;
  esp_err_t err = nvs_open(NAMESPACE, NVS_READWRITE, &nvs);
  if (err != ESP_OK) return esp_err_to_name(err);
  err = nvs_set_blob(nvs, KEY, &saved, sizeof(saved));
  if (err == ESP_OK) err = nvs_commit(nvs);
  nvs_close(nvs);
  return err == ESP_OK ? NULL : esp_err_to_name(err);
}

const char *settings_erase(void) {
  nvs_handle_t nvs;
  esp_err_t err = nvs_open(NAMESPACE, NVS_READWRITE, &nvs);
  if (err != ESP_OK) return esp_err_to_name(err);
  err = nvs_erase_key(nvs, KEY);
  if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
  if (err == ESP_OK) err = nvs_commit(nvs);
  nvs_close(nvs);
  return err == ESP_OK ? NULL : esp_err_to_name(err);
}
