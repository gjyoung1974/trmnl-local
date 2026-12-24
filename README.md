# TRMNL Local

Firmware that turns a **TRMNL OG** (ESP32-C3, 7.5" 800x480 e-paper) into a display for
a weather forecast, a map of your WSPR spots, your GitHub issues, or text pages: it
joins your Wi-Fi and shows screens it fetches and draws itself, in turn, or whatever
text a server on your local network gives it every 30 seconds.

Built with ESP-IDF and driven entirely by `make` (which runs cmake and ninja directly;
no `idf.py`, no PlatformIO, no Arduino).

> **Status: builds, and the text renderer, drawing code, forecast, WSPR and GitHub
> screens and settings menu pass their host tests, but nothing has run on
> a real device yet.** The panel init tables are copied from the driver the stock
> firmware uses (bb_epaper). Expect to debug the first flash with `make monitor`.

## Build and flash

```sh
make setup     # once: ESP-IDF v5.5.7 + RISC-V GCC + Python helpers into .deps/ (~1.5 GB)
make           # the first run creates main/config.h: fill it in, run make again
make flash     # PORT=/dev/ttyACM0 if it isn't found
```

Host packages: `git make cmake ninja-build python3 python3-venv` (`uv` works in place
of `python3-venv`). Nothing is installed system-wide. To use an ESP-IDF you already
have, pass `DEPS=`, or `IDF_PATH=`, `IDF_TOOLS_PATH=` and `VENV=`, on the command line
or in `local.mk`.

The stock firmware sleeps most of the time, and the USB port only exists while the chip
is awake. For the first flash put the device in download mode: switch it off, hold the
BOOT button, switch it on, release. This firmware stays awake while a computer is
connected, so later flashes just work; if it was asleep when you plugged it in, press
its button (or switch it off and on) first.

`make flash` writes the bootloader, partition table, OTA data and app. The partition
layout is the stock one and the stock firmware's saved settings are left alone, so to
go back, flash the stock firmware with <https://trmnl.com/flash>.

## Use

The settings a freshly flashed device starts with live in `main/config.h` (created
from `main/config.example.h`, not checked in). After that, change them in the settings
menu, with no build or flash. The ESP32-C3 only does 2.4 GHz Wi-Fi.

### Settings menu

Connect a terminal to the USB serial port and press Enter:

```sh
make monitor      # resets the device; press Enter for the menu, Ctrl-] to leave
```

If the device was asleep when you plugged it in (see [Battery](#battery)), press its
button first: the port only exists while it is awake.

Any serial terminal works (`screen /dev/ttyACM0`, `picocom /dev/ttyACM0`). The menu
shows the Wi-Fi and clock status and every setting: type a setting's number, Enter,
then the new value. `4` looks a place up by name ("Portland, Maine") and fills in its
coordinates and units; that needs Wi-Fi, so on a new device save the Wi-Fi settings
first. `s` saves and restarts the device, `q` leaves without changing anything.

Saved settings are kept in flash (in the stock firmware's NVS partition, under a name
of their own, so the stock firmware's settings stay as they are) and win over
`config.h`, also after flashing a new build. `x` in the menu erases them, which brings
the `config.h` values back. The device log is paused while the menu is open.

### Weather forecast

```c
#define WIFI_SSID           "your-network"
#define WIFI_PASSWORD       "your-password"
#define WEATHER_PLACE       "Seattle, Washington"   // the title
#define WEATHER_LATITUDE    47.6062
#define WEATHER_LONGITUDE   -122.3321
#define WEATHER_IMPERIAL    1     // 0: Celsius, km/h, 24-hour clock
#define WEATHER_REFRESH_MIN 15
#define SLEEP               1     // deep sleep between forecasts (see Battery)
```

`tools/weather.py --config "Portland, Maine"` looks a place up and prints the
`WEATHER_` lines; the settings menu can do the same on the device.

The device fetches the forecast straight from [open-meteo.com](https://open-meteo.com)
(no account or key, but it needs internet access) and draws the screen itself: the
current conditions with a large icon and temperature, a graph of the temperature and
chance of rain over the next 18 hours, and a column per day for the week ahead. No server of your own is
involved. Each new forecast is drawn with a flashing redraw.

The title shows the date at the place, and "Updated" the time the forecast was made.

If a request fails it tries again every minute, and the last forecast stays up for
half an hour of failures.

The screen is drawn with `main/gfx.c` (rectangles, lines, bitmaps, proportional text)
from fonts and icons baked into `main/assets.c`. Text is DejaVu Sans; the icons are
[Weather Icons](https://erikflowers.github.io/weather-icons/) by Erik Flowers (SIL OFL
1.1, `tools/weathericons.ttf`). To change sizes, fonts or icons edit
`tools/mkassets.py` and run `make assets` (needs Python's Pillow and the DejaVu fonts);
`make test` then writes the screen to `test/out/weather.pbm` to look at.

### WSPR map

```c
#define SCREEN_WSPR         1
#define WSPR_CALLSIGN       "WA8Q"
```

In the settings menu: `r` switches the screen on, `c` sets the call sign.

The map shows where the call sign's WSPR transmissions were received: a dot per
receiver and the great-circle path to each from the transmitter, with the number of
receivers and spots, the farthest receiver, and per band the number of receivers and a
bar for how far the band reached. The map zooms to the region the receivers are in, and
shows the whole world when they are spread wide. Distances are in miles with imperial
units.

The spots come from the [wspr.live](https://wspr.live) database (no account; plain
http to `db1.wspr.live`) and cover the 24 hours up to the call sign's latest spot,
looking back 30 days: a station that is off the air keeps showing its last session,
and the title says when that was. The farthest 150 receivers are drawn; the totals
count all of them. The map updates as often as the forecast (`6` in the menu).

The coastlines and borders are [Natural Earth](https://www.naturalearthdata.com/)
1:110m data (public domain), baked into `main/mapdata.c` by `tools/mkmap.py`
(`make map` downloads the data and runs it).

### GitHub

```c
#define SCREEN_GITHUB       1
#define GITHUB_USER         "gjyoung1974"
```

In the settings menu: `g` switches the screen on, `u` sets the user.

The screen lists the user's open issues and pull requests, the latest activity first
(repository and number, title, replies, age), and their repositories by latest push
(name, description, open issues, age). It uses GitHub's public API without an account
or token, so it shows public repositories only, and GitHub allows an address 60
requests an hour: the two requests per update are well within that at 15 minutes, but
not at very short intervals or with other heavy users of the API behind the same
address (the screen then says "HTTP status 403").

GitHub is https only, which costs a few seconds and some 30 kB of memory per update
for the encrypted connection. The answers (50 kB for seven repositories) do not fit in
memory: `main/jscan.c` reads them as they arrive and keeps only what is shown.

### MUF map

```c
#define SCREEN_MUF          1
```

In the settings menu: `m` switches the screen on.

The screen is a world map of the maximum usable frequency for a 3000 km path: contour
lines at 7, 10, 14, 18, 21, 24 and 28 MHz, so a band is open for paths whose middle
lies inside its line. The night side of the earth is tinted, and a mark shows the
place of the weather forecast. The contours come from
[prop.kc2g.com](https://prop.kc2g.com/), which works them out from ionosonde
measurements every 15 minutes; they are a model's estimate, best near the stations.

The night side is worked out on the device from the time in the server's answer (or
NTP). The contours are 100 kB of GeoJSON over https: like GitHub's
answers they are read as they arrive (`main/jscan.c`) and drawn line by line.

### Space weather

```c
#define SCREEN_SPACE        1
```

In the settings menu: `p` switches the screen on.

The screen shows the sun and the earth's magnetic field as radio cares about them,
from NOAA's [Space Weather Prediction Center](https://www.swpc.noaa.gov/):

- six figures: the 10.7 cm solar flux, the sunspot number, the planetary A index, the
  latest K index, the X-ray level with the peak of the last flare, and the solar wind
  speed with the north-south part of its magnetic field (Bz);
- the planetary K index every three hours as bars: some four days measured (black)
  and the forecast for the next three (outlined), with the storm levels G1, G3 and G5
  marked;
- NOAA's scales for radio blackouts (R), radiation storms (S) and geomagnetic storms
  (G): now, the most in the last 24 hours, and for three days the chance of R1-R2 and
  of R3 or more, the chance of S1 or more, and the G level expected;
- the outlook for the next 24 hours in NOAA's words.

That is seven small answers, each over its own https connection, so this screen keeps
the device awake longer than the others (some ten seconds more). Only the K index has
to arrive: where another answer fails, the screen shows `--`.

### Hacker News

```c
#define SCREEN_HN           1
```

In the settings menu: `h` switches the screen on.

The screen lists the ten stories at the top of the front page of
[news.ycombinator.com](https://news.ycombinator.com/): title, points, comments, site
and age. It asks the search API that Algolia runs for Hacker News, which gives the
whole page in one answer (the official API needs a request per story).

### xkcd

```c
#define SCREEN_XKCD         1
```

In the settings menu: `k` switches the screen on.

The screen is the latest [xkcd](https://xkcd.com/) comic (a new one comes three times
a week) with its number, title, date and title text. The picture is shown twice or
three times its size if that fits, and is scaled down to fit otherwise; the title text
goes under it or beside it, whichever leaves the picture larger. Tall comics get small
on a screen this shape, and colours and greys become black or white.

The picture is a PNG of 20 to 200 kB, far more than the memory to spare, so
`main/png.c` decodes it as it arrives and `main/xkcd.c` scales each row on to the
screen. Decoding still needs some 40 kB of working memory, which the device does not
have free: it borrows the copy it keeps of what the panel shows, which the flashing
update that follows does not need. A comic
that is not a PNG (a few are JPEGs), is interlaced or is far too large is shown in
words: its title and title text.

### Aurora forecast

```c
#define SCREEN_AURORA       1
```

In the settings menu: `a` switches the screen on.

The screen is NOAA's forecast of where the aurora is likely within the hour (the OVATION
model, from the [Space Weather Prediction Center](https://www.swpc.noaa.gov/)) on a map
of the top of the world, with the place of the weather forecast marked and its own
meridian pointing down, and the chance of aurora overhead there as a large number. For
a place in the south it is the map of the bottom of the world (without Antarctica's
coast, which the map data leaves out).

The answer is nearly a megabyte, which keeps the device awake some seconds longer than
the other screens, so by default this one is shown at most once an hour (see below).

### Satellite passes

```c
#define SCREEN_SATS         1
#define SATELLITES          "25544, 27607, 43017, 44909, 7530"
```

In the settings menu: `t` switches the screen on, `l` sets the satellites.

The screen lists the next passes of up to eight satellites over the place of the weather
forecast: when each rises, how high it gets, when it sets and from where to where it
goes; passes that reach 30 degrees are in bold. The next pass is drawn on a chart of the
sky (north at the top, east at the left, as when looking up). Passes that stay under 10
degrees are left out.

The satellites are given by catalogue number, as on [CelesTrak](https://celestrak.org/),
whose list of amateur radio satellites the orbits come from: the ones above are the
space station, SO-50, AO-91, RS-44 and AO-7. Only satellites on that list are found, and
only those in low orbits (under 225 minutes a round). The orbits are worked out on the
device with the standard SGP4 model (`main/orbit.c`), and the list of passes is kept
through sleep: the orbits are fetched again when it is used up or half a day old, so
most showings need no network.

### Sun and moon

```c
#define SCREEN_SKY          1
```

In the settings menu: `o` switches the screen on.

The screen shows sunrise and sunset, the length of the day and how it changed since
yesterday, first light and dark (civil twilight), the sun's height through the day as a
curve with the sun on it, and the moon: its phase as a picture, its rising and setting
and the next new and full moon. It is all worked out on the device (`main/sky.c`): the
sun's times are right to a few seconds, the moon's to a few minutes.

Times on this screen and on the satellite passes are local time at the place of the
forecast: the offset from UTC comes from open-meteo, asked a few times a day. Until it
is known the times are UTC, and say so.

### Screens in turn

Each update shows the next of the screens that are on, so at 15 minutes each of ten
screens comes round every two and a half hours. A press of the button moves on to the
next screen right away when the device sleeps between updates. Three things shorten
the round:

- Updates can come as often as every 2 minutes (`6` in the menu,
  `WEATHER_REFRESH_MIN`). On battery every update costs a wake-up, so short intervals
  are for USB power.
- A screen can be set to show less often than at every turn (`i` in the menu, or for
  example `#define SCREEN_SPACE_EVERY_MIN 60`): when its turn comes too soon it is
  passed over, and the next screen is shown in its place. The aurora forecast starts
  at 60 minutes, the others at 0 (every turn).
- The xkcd comic is shown three times, then passed over until there is a new one. It
  asks for the latest comic at most once an hour meanwhile.

If no screen is due, the panel stays as it is until the next update.

A screen that cannot be loaded gives its turn to the next one right away (up to three
in one update), so one server that is down does not hold up the round.

### Battery

With `SLEEP` on (`7` in the settings menu; the default), the device deep sleeps between
updates: it wakes, joins the Wi-Fi, fetches, redraws and goes back to sleep, with the
radio off and the panel's controller asleep in between. The picture stays on the
panel. Roughly, a wake-up takes 5 to 10 seconds, so at 15 minutes between forecasts
the device is awake about 1% of the time; a longer interval (`6` in the menu) saves
proportionally more.

- Every update after a sleep redraws with one flash: what was on screen is not
  remembered across the sleep, so there are no flicker-free partial updates.
- A computer on the USB port keeps the device awake, so the settings menu, the log
  and flashing work as before. A charger does not count: the device sleeps while it
  charges.
- The button on the back wakes the device for an update right away.
- A failed request is tried again after the normal interval, not sooner, and after
  three in a row the error is shown.
- Sleep is only used when the interval is a minute or more.

The device also sets its clock (UTC) from the NTP server; the settings menu shows it.

### A page from your own server

Switch with `3` in the settings menu, or set these in `config.h`:

```c
#define SCREEN_PAGE     1
#define PAGE_URL        "http://192.168.1.10:8080/"
#define POLL_INTERVAL_S 30
```

The URL is plain `http` with the server's IP address: `https` and `.local` names do
not work.

Then run a server. An example that serves a status page of this machine:

```sh
make serve                        # port 8080; the page is the output of ./stats.sh
curl http://localhost:8080/       # what the device will get
tools/server.py --port 8080 fortune    # or the output of any other command
```

Or a weather forecast as a text page, served from this machine (the firmware's own
forecast screen is drawn, this one is text):

```sh
make weather PLACE=Seattle        # or put PLACE := Portland, Maine in local.mk
tools/weather.py --once Seattle   # print the page instead of serving it
tools/weather.py --lat 47.61 --lon -122.33 --name Home --units metric
```

The forecast comes from [open-meteo.com](https://open-meteo.com) (no account or key)
and is fetched every 15 minutes (`--refresh`), not on each request, so the panel only
redraws when there is new data. Units are imperial in the US and metric elsewhere
unless `--units` says otherwise.

Any server works: the device sends a `GET` and shows the body of a `200` response,
up to 8 kB.

### The page

The body is text for an 80x24 character screen, and each response replaces the whole
screen. It is UTF-8; ASCII and Latin-1 are drawn, other characters show as `?`. Long
lines wrap, and text past the last row scrolls the top off. Escape sequences work as
on a terminal: cursor positioning (`CSI A B C D E F G H d f s u`), erase (`CSI J`,
`CSI K`), bold, underline and reverse (`CSI m`). Colours and other sequences are
ignored.

```sh
printf '\033[1mbold\033[0m \033[7m reverse \033[0m\n\033[24;1Hlast row'
```

### Refresh

E-paper is slow: a redraw takes one to two seconds. A response that changes nothing
on screen causes no redraw.

The screens in turn are redrawn with one flash. Pages from your own server are mostly
redrawn in part: only changed pixels are driven and nothing flashes, but faint
ghosts build up. Every 20th redraw (`FULL_REFRESH_EVERY` in `main/main.c`) is a
flashing one that removes them. Start the body with a form feed (`\f`) to ask for a
flashing redraw of that page.

### When something fails

Until the first page arrives the screen says what the device is waiting for. After
that, a page stays up until three requests in a row have failed (thirty for the
forecast), and then the screen
shows the reason (no Wi-Fi, cannot connect, HTTP status).

An update that hangs is cut short after five minutes (`DEADLINE_S` in `main/main.c`):
the device then sleeps until the next update, or restarts if it does not sleep.

With sleep switched off the firmware keeps the chip awake and the Wi-Fi on: run it
from USB power then, not the battery.

## Font

This is the font of text pages and of the device's own messages; the forecast screen
has its own (see above). The font is Terminus 10x20 (SIL Open Font License), converted from the Linux console
font into `main/font.c`. To change it:

```sh
make font FONT=/usr/share/consolefonts/Lat15-Terminus24x12.psf.gz   # 66x20 characters
make font FONT=/usr/share/consolefonts/Lat15-TerminusBold20x10.psf.gz
make test && make flash
```

Any PSF console font up to 16 pixels wide works; the grid is the panel size divided by
the font size.

## Troubleshooting

- `make monitor` shows the device log, including the IP address it got and why a
  request failed. It resets the device when it connects.
- If the screens stop changing, open the settings menu: under the Wi-Fi and time lines
  it shows the free memory and its lowest point, what started the device last (power
  on, a crash, a watchdog, low supply voltage), how many updates were cut short
  because they hung, and the last thing that failed with its reason.
- `cannot connect`: check that the server listens on the network and not only on
  localhost, and that a firewall on the server lets the port through.
- `panel still busy` errors mean the panel is not answering: check the pins in
  `main/board.h` against your hardware revision.

## Layout

```
Makefile              setup / build / flash / serve / test
local.mk              optional local settings (not checked in)
CMakeLists.txt        ESP-IDF project
sdkconfig.defaults    chip, flash, partition and console settings
partitions.csv        the stock firmware's partition table
main/config.h         your Wi-Fi name, password and what to show (not checked in)
main/main.c           fetch and redraw loop
main/settings.c       settings: defaults from config.h, saved copy in NVS
main/menu.c           settings menu (portable C)
main/console.c        USB serial port: runs the menu
main/weather.c        forecast request and screen layout (portable C + cJSON)
main/wspr.c           WSPR query and map screen layout (portable C)
main/github.c         GitHub requests and screen layout (portable C)
main/muf.c            MUF map: contours from prop.kc2g.com, night side (portable C)
main/space.c          space weather from NOAA SWPC: requests and screen layout (portable C)
main/hn.c             Hacker News front page (portable C)
main/xkcd.c           xkcd comic: layout and scaling (portable C)
main/png.c            PNG decoder for pictures larger than memory (portable C)
main/aurora.c         aurora forecast on a polar map (portable C)
main/sat.c            satellite passes: search and screen layout (portable C)
main/orbit.c          SGP4 orbit model and look angles (portable C)
main/sky.c            sun and moon: positions, risings, screen layout (portable C)
main/httpdate.c       HTTP and ISO dates to seconds (portable C)
main/jscan.c          JSON reader for answers larger than memory (portable C)
main/map.c            map drawing: view fitting, coastlines, great-circle paths
main/mapdata.c        coastlines and borders, generated by tools/mkmap.py
main/gfx.c            drawing: rectangles, lines, circles, bitmaps, text (portable C)
main/assets.c, .h     fonts and icons, generated by tools/mkassets.py
main/net.c            Wi-Fi station, NTP, HTTP and HTTPS GET
main/term.c           terminal emulator and text renderer (portable C)
main/epd.c            UC8179 panel driver: full, fast and partial refresh
main/font.c, font.h   generated by tools/psf2c.py
main/board.h          pins and panel size
tools/server.py       example server: serves the output of a command
tools/weather.py      weather forecast server (text); --config prints config.h lines
tools/mkassets.py     makes main/assets.c from DejaVu Sans and tools/weathericons.ttf
tools/mkmap.py        makes main/mapdata.c from Natural Earth data
stats.sh              the status page `make serve` serves
test/                 host tests for term.c, gfx.c, wspr.c, map.c, github.c, muf.c, space.c, hn.c, xkcd.c, png.c, sky.c, sat.c, orbit.c,
                      aurora.c, jscan.c,
                      weather.c and menu.c (`test/out/test_menu try`
                      runs the menu on your terminal); `make test` also writes
                      test/out/screen.pbm and test/out/weather.pbm
```
