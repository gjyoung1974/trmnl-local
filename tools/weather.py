#!/usr/bin/env python3
"""Serves a weather forecast page to the TRMNL.

    tools/weather.py [--port 8080] [--units metric|imperial] PLACE
    tools/weather.py --lat 47.61 --lon -122.33 [--name Seattle]
    tools/weather.py --once PLACE          # print the page and exit
    tools/weather.py --config PLACE        # print main/config.h lines for the firmware

The firmware can also fetch and draw this forecast itself, with no server:
see WEATHER_ in main/config.example.h.

Every GET, whatever the path, answers with the forecast as an 80x24 text page.
The forecast comes from open-meteo.com (free, no key) and is fetched in the
background every --refresh minutes, not on each request, so the page only
changes, and the panel only redraws, when there is new data. The server
listens on all interfaces, so anyone on the network can read the page.
"""
import argparse
import json
import sys
import threading
import time
import unicodedata
import urllib.parse
import urllib.request
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

COLS, ROWS = 80, 24
BOLD, UNDERLINE, REVERSE, RESET = "\033[1m", "\033[4m", "\033[7m", "\033[0m"
HIDE_CURSOR = "\033[?25l"

GEOCODE_URL = "https://geocoding-api.open-meteo.com/v1/search"
FORECAST_URL = "https://api.open-meteo.com/v1/forecast"
IMPERIAL_COUNTRIES = {"US", "LR", "MM"}

# WMO weather code -> (description, word for the hourly table, picture)
WEATHER = {
    0: ("Clear", "Clear", "sun"),
    1: ("Mostly clear", "Clear", "sun"),
    2: ("Partly cloudy", "Partly", "partly"),
    3: ("Overcast", "Cloudy", "cloud"),
    45: ("Fog", "Fog", "fog"),
    48: ("Freezing fog", "Fog", "fog"),
    51: ("Light drizzle", "Drizzle", "rain"),
    53: ("Drizzle", "Drizzle", "rain"),
    55: ("Heavy drizzle", "Drizzle", "rain"),
    56: ("Freezing drizzle", "Drizzle", "rain"),
    57: ("Freezing drizzle", "Drizzle", "rain"),
    61: ("Light rain", "Rain", "rain"),
    63: ("Rain", "Rain", "rain"),
    65: ("Heavy rain", "Rain", "rain"),
    66: ("Freezing rain", "Rain", "rain"),
    67: ("Freezing rain", "Rain", "rain"),
    71: ("Light snow", "Snow", "snow"),
    73: ("Snow", "Snow", "snow"),
    75: ("Heavy snow", "Snow", "snow"),
    77: ("Snow grains", "Snow", "snow"),
    80: ("Light showers", "Showers", "rain"),
    81: ("Showers", "Showers", "rain"),
    82: ("Heavy showers", "Showers", "rain"),
    85: ("Snow showers", "Snow", "snow"),
    86: ("Heavy snow showers", "Snow", "snow"),
    95: ("Thunderstorm", "Storm", "storm"),
    96: ("Thunderstorm, hail", "Storm", "storm"),
    99: ("Thunderstorm, hail", "Storm", "storm"),
}

# Five rows of 13 columns each, ASCII only.
PICTURES = {
    "sun": [
        r"    \   /    ",
        r"     .-.     ",
        r"  --(   )--  ",
        r"     `-'     ",
        r"    /   \    ",
    ],
    "moon": [
        r"     _.-.    ",
        r"   .' .'     ",
        r"   |  |      ",
        r"   '. '._    ",
        r"     '-.-'   ",
    ],
    "partly": [
        r"   \  /      ",
        r" _ /''.-.    ",
        r"   \_(   ).  ",
        r"   /(___(__) ",
        r"             ",
    ],
    "cloud": [
        r"             ",
        r"     .--.    ",
        r"  .-(    ).  ",
        r" (___.__)__) ",
        r"             ",
    ],
    "fog": [
        r"             ",
        r" _ - _ - _ - ",
        r"  _ - _ - _  ",
        r" _ - _ - _ - ",
        r"             ",
    ],
    "rain": [
        r"     .-.     ",
        r"    (   ).   ",
        r"   (___(__)  ",
        r"    ' ' ' '  ",
        r"   ' ' ' '   ",
    ],
    "snow": [
        r"     .-.     ",
        r"    (   ).   ",
        r"   (___(__)  ",
        r"    *  *  *  ",
        r"   *  *  *   ",
    ],
    "storm": [
        r"     .-.     ",
        r"    (   ).   ",
        r"   (___(__)  ",
        r"    '/_ '/_  ",
        r"   ' /  ' /  ",
    ],
}

COMPASS = ["N", "NE", "E", "SE", "S", "SW", "W", "NW"]


def get_json(url, params):
    request = urllib.request.Request(
        url + "?" + urllib.parse.urlencode(params), headers={"User-Agent": "trmnl-weather"}
    )
    with urllib.request.urlopen(request, timeout=15) as response:
        return json.load(response)


def latin1(text):
    """The panel font has ASCII and Latin-1 only: reduce anything else."""
    out = []
    for ch in text:
        if ord(ch) > 0xFF:
            ch = unicodedata.normalize("NFKD", ch).encode("ascii", "ignore").decode() or "?"
        out.append(ch)
    return "".join(out)


def find_place(query):
    """Looks a place name up. "Portland, Maine" narrows the search by region."""
    name, *hints = [part.strip() for part in query.split(",")]
    results = get_json(GEOCODE_URL, {"name": name, "count": 10}).get("results")
    if not results:
        sys.exit(f"weather: no place called {query!r}")
    for place in results:
        region = [place.get(k, "").lower() for k in ("admin1", "country", "country_code")]
        if all(any(h.lower() in r for r in region) for h in hints):
            return place
    return results[0]


def fetch(lat, lon, units):
    params = {
        "latitude": lat,
        "longitude": lon,
        "timezone": "auto",
        "forecast_days": 7,
        "current": "temperature_2m,apparent_temperature,relative_humidity_2m,weather_code,"
        "is_day,wind_speed_10m,wind_direction_10m,wind_gusts_10m",
        "hourly": "temperature_2m,precipitation_probability,weather_code",
        "daily": "weather_code,temperature_2m_max,temperature_2m_min,"
        "precipitation_probability_max,wind_speed_10m_max,wind_direction_10m_dominant,"
        "sunrise,sunset",
    }
    if units == "imperial":
        params.update(temperature_unit="fahrenheit", wind_speed_unit="mph")
    return get_json(FORECAST_URL, params)


def render(data, place, units, note=""):
    """Lays the forecast out as ROWS lines of at most COLS characters."""
    twelve_hour = units == "imperial"
    wind_unit = "mph" if units == "imperial" else "km/h"
    degree = "\u00b0F" if units == "imperial" else "\u00b0C"

    def clock(when, minutes=True):
        if not twelve_hour:
            return when.strftime("%H:%M")
        hour = f"{when.hour % 12 or 12}"
        return hour + (when.strftime(":%M") if minutes else "") + ("am" if when.hour < 12 else "pm")

    def num(value, suffix=""):
        return "-" if value is None else f"{round(value)}{suffix}"

    def wind(speed, direction):
        if speed is None:
            return "-"
        heading = "" if direction is None else " " + COMPASS[round(direction / 45) % 8]
        return f"{round(speed)} {wind_unit}{heading}"

    def describe(code):
        return WEATHER.get(code, ("Unknown", "?", "cloud"))

    now_data, hourly, daily = data["current"], data["hourly"], data["daily"]
    now = datetime.fromisoformat(now_data["time"])
    lines = []

    # Title bar.
    date = now.strftime("%A %-d %B")
    title = f" {place[: COLS - len(date) - 3]}"
    lines.append(f"{REVERSE}{BOLD}{title}{date.rjust(COLS - len(title) - 1)} {RESET}")
    lines.append("")

    # Now: a picture and the current conditions beside it.
    text, _, picture = describe(now_data["weather_code"])
    if picture == "sun" and not now_data.get("is_day", 1):
        picture = "moon"
    sunrise = datetime.fromisoformat(daily["sunrise"][0])
    sunset = datetime.fromisoformat(daily["sunset"][0])
    gusts = now_data.get("wind_gusts_10m")
    facts = [
        f"{BOLD}{num(now_data['temperature_2m'], degree)}  {text}{RESET}",
        f"Feels like {num(now_data['apparent_temperature'], degree)}"
        f"   High {num(daily['temperature_2m_max'][0], chr(0xB0))}"
        f"   Low {num(daily['temperature_2m_min'][0], chr(0xB0))}",
        f"Wind {wind(now_data['wind_speed_10m'], now_data['wind_direction_10m'])}"
        + (f", gusts {round(gusts)}" if gusts is not None else ""),
        f"Humidity {num(now_data['relative_humidity_2m'], '%')}"
        f"   Chance of rain {num(daily['precipitation_probability_max'][0], '%')}",
        f"Sunrise {clock(sunrise)}   Sunset {clock(sunset)}",
    ]
    for art, fact in zip(PICTURES[picture], facts):
        lines.append(f" {art}   {fact}")
    lines.append("")

    # The coming hours, every second one.
    times = [datetime.fromisoformat(t) for t in hourly["time"]]
    first = next((i for i, t in enumerate(times) if t > now), 0)
    slots = list(range(first, len(times), 2))[:9]
    label, cell = 7, 8

    def row(name, cells):
        return f" {name:<{label - 1}}" + "".join(f"{c:>{cell}}" for c in cells)

    header = row("Hourly", [clock(times[i], minutes=False) for i in slots])
    lines.append(f"{UNDERLINE}{header:<{COLS}}{RESET}")
    lines.append(row("Temp", [num(hourly["temperature_2m"][i], chr(0xB0)) for i in slots]))
    lines.append(row("Rain", [num(hourly["precipitation_probability"][i], "%") for i in slots]))
    lines.append(row("", [describe(hourly["weather_code"][i])[1] for i in slots]))
    lines.append("")

    # The week: each day's range drawn as a bar on a scale shared by all days.
    lows, highs = daily["temperature_2m_min"], daily["temperature_2m_max"]
    known = [v for v in lows + highs if v is not None]
    scale_low, scale_high = (min(known), max(known)) if known else (0, 1)
    bar_width = 22

    def bar(low, high):
        if low is None or high is None:
            return " " * bar_width
        span = (scale_high - scale_low) or 1
        start = round((low - scale_low) / span * (bar_width - 1))
        end = max(round((high - scale_low) / span * (bar_width - 1)), start)
        dots = "\u00b7"
        return f"{dots * start}{'=' * (end - start + 1)}{dots * (bar_width - 1 - end)}"

    heading = f" {'Daily':<27}{'Low':>4} {'':{bar_width}} {'High':<5}{'Rain':>5}{'Wind':>12}"
    lines.append(f"{UNDERLINE}{heading:<{COLS}}{RESET}")
    for i, day in enumerate(daily["time"]):
        when = datetime.fromisoformat(day)
        name = "Today" if i == 0 else when.strftime("%a %-d")
        lines.append(
            f" {name:<7}{describe(daily['weather_code'][i])[0]:<20}"
            f"{num(lows[i], chr(0xB0)):>4} {bar(lows[i], highs[i])} {num(highs[i], chr(0xB0)):<5}"
            f"{num(daily['precipitation_probability_max'][i], '%'):>5}"
            f"{wind(daily['wind_speed_10m_max'][i], daily['wind_direction_10m_dominant'][i]):>12}"
        )

    # Footer on the last row.
    lines += [""] * (ROWS - 1 - len(lines))
    footer = f"Updated {clock(now)}{note} \u00b7 open-meteo.com"
    lines.append(footer.rjust(COLS - 1))

    # A leading form feed asks the firmware for a flashing, ghost-free redraw.
    # No newline after the last row: it would scroll the screen.
    return "\f" + HIDE_CURSOR + "\n".join(lines[:ROWS])


class Forecast:
    """Holds the current page and refreshes it in the background."""

    def __init__(self, lat, lon, place, units, refresh_s):
        self.lat, self.lon, self.place, self.units = lat, lon, place, units
        self.refresh_s = refresh_s
        self.data = None
        self.page = f"\f{HIDE_CURSOR}Weather for {place}\n\nFetching the forecast..."

    def update(self):
        """Fetches and renders. Returns whether it worked."""
        try:
            self.data = fetch(self.lat, self.lon, self.units)
            self.page = render(self.data, self.place, self.units)
            return True
        except Exception as e:  # network, HTTP or an unexpected answer: keep serving
            print(f"weather: update failed: {e}", file=sys.stderr)
            if self.data:  # keep the last forecast up, marked as old
                self.page = render(self.data, self.place, self.units, note=" (update failing)")
            else:
                self.page = f"\f{HIDE_CURSOR}Weather for {self.place}\n\nNo forecast yet:\n{latin1(str(e))}"
            return False

    def run(self):
        while True:
            time.sleep(self.refresh_s if self.update() else 60)


class Handler(BaseHTTPRequestHandler):
    forecast = None

    def do_GET(self):
        body = self.forecast.page.encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("place", nargs="?", help='place name, such as "Seattle" or "Portland, Maine"')
    parser.add_argument("--lat", type=float, help="latitude, instead of a place name")
    parser.add_argument("--lon", type=float, help="longitude, instead of a place name")
    parser.add_argument("--name", help="title to show (default: the place found)")
    parser.add_argument("--units", choices=["metric", "imperial"],
                        help="default: imperial in the US, metric elsewhere")
    parser.add_argument("--port", type=int, default=8080)
    parser.add_argument("--refresh", type=float, default=15, metavar="MINUTES",
                        help="how often to fetch a new forecast (default 15)")
    parser.add_argument("--once", action="store_true", help="print the page and exit")
    parser.add_argument("--config", action="store_true",
                        help="print the main/config.h lines for the place and exit")
    args = parser.parse_args()

    if args.lat is not None and args.lon is not None:
        lat, lon = args.lat, args.lon
        name = args.name or args.place or f"{lat:.2f}, {lon:.2f}"
        units = args.units or "metric"
    elif args.place:
        place = find_place(args.place)
        lat, lon = place["latitude"], place["longitude"]
        region = place.get("admin1") or place.get("country")
        name = args.name or ", ".join(p for p in (place["name"], region) if p)
        units = args.units or ("imperial" if place.get("country_code") in IMPERIAL_COUNTRIES else "metric")
    else:
        parser.error("give a place name, or --lat and --lon")

    if args.config:
        print(f'#define WEATHER_PLACE       "{name}"')
        print(f"#define WEATHER_LATITUDE    {lat:.4f}")
        print(f"#define WEATHER_LONGITUDE   {lon:.4f}")
        print(f"#define WEATHER_IMPERIAL    {int(units == 'imperial')}")
        print(f"#define WEATHER_REFRESH_MIN {args.refresh:g}")
        return

    forecast = Forecast(lat, lon, latin1(name), units, args.refresh * 60)
    if args.once:
        ok = forecast.update()
        print(forecast.page.lstrip("\f"))
        sys.exit(0 if ok else 1)

    Handler.forecast = forecast
    server = ThreadingHTTPServer(("", args.port), Handler)
    threading.Thread(target=forecast.run, daemon=True).start()
    print(f"serving the forecast for {name} ({lat:.2f}, {lon:.2f}, {units}) on port {args.port}")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
