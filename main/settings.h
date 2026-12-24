// What the device is set up to do. The values come from config.h and can be
// changed, and saved in flash, with the settings menu on the USB serial port.
#pragma once

#include <stdbool.h>

// The screens.
typedef enum {
  SHOW_WEATHER, // the weather forecast
  SHOW_PAGE,    // a text page from a server
  SHOW_WSPR,    // the WSPR map
  SHOW_GITHUB,  // GitHub issues and repositories
  SHOW_MUF,     // the MUF map
  SHOW_SPACE,   // space weather
  SHOW_HN,      // Hacker News
  SHOW_XKCD,    // the latest xkcd comic
  SHOW_SKY,     // sun and moon
  SHOW_SATS,    // satellite passes
  SHOW_AURORA,  // the aurora forecast
  SHOW_COUNT
} show_t;

typedef struct {
  char wifi_ssid[33];
  char wifi_password[65];
  // What to show: the screens that are switched on, in turn, one per update;
  // or, instead of them, a page from a server.
  bool weather, wspr, github, muf, space, hn, xkcd, sky, sats, aurora;
  // A screen that is on is shown when its turn comes, but at most every so
  // many minutes (0: at every turn). By screen (show_t).
  int every_min[SHOW_COUNT];
  bool page;

  // SHOW_WEATHER
  char place[64]; // the title
  double latitude, longitude;
  bool imperial;   // Fahrenheit, mph, 12-hour clock, miles
  int refresh_min; // minutes between updates of the forecast and the WSPR map

  // SHOW_WSPR
  char callsign[16]; // whose transmissions to map

  // SHOW_SATS
  char satellites[48]; // catalogue numbers: "25544, 27607"

  // SHOW_GITHUB
  char github_user[40]; // whose issues and repositories

  // SHOW_PAGE
  char page_url[200];
  int poll_s; // seconds between requests

  // Deep sleep between requests, to run from the battery. The device stays
  // awake while a computer is connected to the USB port.
  bool sleep;

  char ntp_server[64];
} settings_t;

// The values from config.h.
void settings_defaults(settings_t *s);

// The saved settings, or the defaults if nothing was saved.
void settings_load(settings_t *s);

// Both return NULL, or what went wrong. Erasing brings the defaults back.
const char *settings_save(const settings_t *s);
const char *settings_erase(void);
