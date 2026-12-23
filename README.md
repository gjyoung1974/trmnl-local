# TRMNL Local

Firmware that turns a **TRMNL OG** (ESP32-C3, 7.5" 800x480 e-paper) into a display for
a server on your local network: it joins your Wi-Fi, fetches a URL every 30 seconds and
shows the text that comes back.

Built with ESP-IDF and driven entirely by `make` (which runs cmake and ninja directly;
no `idf.py`, no PlatformIO, no Arduino).

> **Status: builds, and the text renderer passes its host tests, but nothing has run on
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
BOOT button, switch it on, release. This firmware never sleeps, so later flashes just
work.

`make flash` writes the bootloader, partition table, OTA data and app. The partition
layout is the stock one and the stock firmware's saved settings are left alone, so to
go back, flash the stock firmware with <https://trmnl.com/flash>.

## Use

Set these in `main/config.h` (created from `main/config.example.h`, not checked in) and
flash:

```c
#define WIFI_SSID       "your-network"
#define WIFI_PASSWORD   "your-password"
#define PAGE_URL        "http://192.168.1.10:8080/"
#define POLL_INTERVAL_S 30
```

The URL is plain `http` with the server's IP address: `https` and `.local` names do
not work. The ESP32-C3 only does 2.4 GHz Wi-Fi.

Then run a server. An example that serves a status page of this machine:

```sh
make serve                        # port 8080; the page is the output of ./stats.sh
curl http://localhost:8080/       # what the device will get
tools/server.py --port 8080 fortune    # or the output of any other command
```

Or a weather forecast (current conditions, the next 18 hours and the week ahead):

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

Most redraws are partial: only changed pixels are driven and nothing flashes, but faint
ghosts build up. Every 20th redraw (`FULL_REFRESH_EVERY` in `main/main.c`) is a
flashing one that removes them. Start the body with a form feed (`\f`) to ask for a
flashing redraw of that page.

### When something fails

Until the first page arrives the screen says what the device is waiting for. After
that, a page stays up until three requests in a row have failed, and then the screen
shows the reason (no Wi-Fi, cannot connect, HTTP status).

The firmware keeps the chip awake and the Wi-Fi on, so run it from USB power rather
than the battery.

## Font

The font is Terminus 10x20 (SIL Open Font License), converted from the Linux console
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
main/config.h         your Wi-Fi name, password and page URL (not checked in)
main/main.c           fetch and redraw loop
main/net.c            Wi-Fi station, HTTP GET
main/term.c           terminal emulator and text renderer (portable C)
main/epd.c            UC8179 panel driver: full, fast and partial refresh
main/font.c, font.h   generated by tools/psf2c.py
main/board.h          pins and panel size
tools/server.py       example server: serves the output of a command
tools/weather.py      weather forecast server
stats.sh              the status page `make serve` serves
test/                 host tests for term.c; `make test` also writes test/out/screen.pbm
```
