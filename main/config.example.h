// Copy to main/config.h (make does it on the first build) and fill in.
// config.h is not checked in.
//
// These are the settings a freshly flashed device starts with. All of them
// can be changed later, without building, in the settings menu on the USB
// serial port (`make monitor`, then Enter). Settings saved there win over
// this file until they are erased in the menu.
#pragma once

#define WIFI_SSID       "your-network"
#define WIFI_PASSWORD   "your-password"

// What to show: the screens set to 1, in turn, one per update...
#define SCREEN_WEATHER      1 // the weather forecast
#define SCREEN_WSPR         0 // the WSPR map
#define SCREEN_GITHUB       0 // GitHub issues and repositories
#define SCREEN_MUF          0 // the MUF map (maximum usable frequency), for radio
#define SCREEN_SPACE        0 // space weather: solar flux, K index, storm scales
#define SCREEN_HN           0 // Hacker News: the front page
#define SCREEN_XKCD         0 // the latest xkcd comic
#define SCREEN_AURORA       0 // the aurora forecast on a map
#define SCREEN_SATS         0 // satellite passes over the place of the forecast
#define SCREEN_SKY          0 // sun and moon: rising, setting, the moon's phase
// A screen can be shown less often than at every turn: at most every so many
// minutes, as in
//   #define SCREEN_SPACE_EVERY_MIN 60
// (names as above; 0 or nothing: at every turn; the aurora starts at 60).
// ...or, with this 1, a page from a server of your own instead.
#define SCREEN_PAGE         0

// The weather forecast, fetched by the device itself from open-meteo.com.
// `tools/weather.py --config "Portland, Maine"` prints these lines for a place.
#define WEATHER_PLACE       "Seattle, Washington" // the title
#define WEATHER_LATITUDE    47.6062
#define WEATHER_LONGITUDE   -122.3321
#define WEATHER_IMPERIAL    1  // 1: Fahrenheit, mph, 12-hour clock. 0: Celsius, km/h, 24-hour
#define WEATHER_REFRESH_MIN 15 // minutes between updates, for all screens (2 or more)

// The WSPR map: where this call sign's WSPR transmissions were received, from
// wspr.live.
#define WSPR_CALLSIGN       ""

// Satellite passes: catalogue numbers (celestrak.org) of up to eight of the
// amateur radio satellites: the space station, SO-50, AO-91, RS-44, AO-7.
#define SATELLITES          "25544, 27607, 43017, 44909, 7530"

// GitHub: this user's open issues and pull requests and latest repositories
// (public ones only), from api.github.com.
#define GITHUB_USER         ""

// 1: deep sleep between updates, to run from the battery (each update then
// redraws with one flash). The device stays awake while a computer is connected
// to the USB port. 0: always on, for USB power.
#define SLEEP               1

#define NTP_SERVER          "pool.ntp.org"

// The page from a server of your own. Plain http only. Use the server's IP
// address: .local names are not resolved.
#define PAGE_URL            "http://192.168.1.10:8080/"
#define POLL_INTERVAL_S     30 // seconds between requests
