#include "menu.h"

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void say(const menu_io_t *io, const char *fmt, ...) {
  char text[640];
  va_list args;
  va_start(args, fmt);
  vsnprintf(text, sizeof(text), fmt, args);
  va_end(args);
  io->write(text);
}

// Asks for a line. False if the user gave none (which keeps the old value).
static bool ask(const menu_io_t *io, char *buf, size_t cap, const char *prompt) {
  say(io, "\n%s\n(Enter alone changes nothing)\n> ", prompt);
  return io->read_line(buf, cap) > 0;
}

// The screens that take turns, and the keys that switch them on and off.
static const struct {
  char key;
  const char *name;
  show_t show;
  size_t on; // where in settings_t
} screens[] = {
    {'w', "Weather forecast", SHOW_WEATHER, offsetof(settings_t, weather)},
    {'r', "WSPR map", SHOW_WSPR, offsetof(settings_t, wspr)},
    {'g', "GitHub", SHOW_GITHUB, offsetof(settings_t, github)},
    {'m', "MUF map", SHOW_MUF, offsetof(settings_t, muf)},
    {'p', "Space weather", SHOW_SPACE, offsetof(settings_t, space)},
    {'a', "Aurora forecast", SHOW_AURORA, offsetof(settings_t, aurora)},
    {'t', "Satellite passes", SHOW_SATS, offsetof(settings_t, sats)},
    {'o', "Sun and moon", SHOW_SKY, offsetof(settings_t, sky)},
    {'h', "Hacker News", SHOW_HN, offsetof(settings_t, hn)},
    {'k', "xkcd comic", SHOW_XKCD, offsetof(settings_t, xkcd)},
};

static bool *is_on(const settings_t *s, size_t screen) { return (bool *)((char *)s + screens[screen].on); }

static bool anything_on(const settings_t *s) {
  bool any = s->page;
  for (size_t i = 0; i < sizeof(screens) / sizeof(screens[0]); i++) any = any || *is_on(s, i);
  return any;
}

// Which screen a key is for, or -1.
static int screen_of(char key) {
  if (key >= 'A' && key <= 'Z') key += 32;
  for (size_t i = 0; i < sizeof(screens) / sizeof(screens[0]); i++) {
    if (screens[i].key == key) return (int)i;
  }
  return -1;
}

static void draw(const menu_io_t *io, const settings_t *s, bool changed, const char *message) {
  char status[480] = "";
  if (io->status) io->status(status, sizeof(status));

  io->write("\033[2J\033[H"); // clear the screen
  say(io, "TRMNL settings\n==============\n%s\n", status);
  say(io, "  1  Wi-Fi network        %s\n", s->wifi_ssid);
  say(io, "  2  Wi-Fi password       %s\n", s->wifi_password[0] ? "(set, hidden)" : "(none)");
  const char *off = s->page ? "off (a page is shown instead)" : "off";
  say(io, "\nScreens, shown in turn%s\n", s->page ? " (not shown)" : "");
  for (size_t i = 0; i < sizeof(screens) / sizeof(screens[0]); i++) {
    char state[64];
    int every = s->every_min[screens[i].show];
    if (!*is_on(s, i)) snprintf(state, sizeof(state), "%s", off);
    else if (every > 0) snprintf(state, sizeof(state), "on, at most every %d min", every);
    else snprintf(state, sizeof(state), "on");
    say(io, "  %c  %-20s %s\n", screens[i].key, screens[i].name, state);
  }
  say(io, "  6  Update every         %d min\n", s->refresh_min);
  say(io, "  i  Show a screen less often than at every turn\n");
  say(io, "  3  Show a page from a server instead   %s\n", s->page ? "yes" : "no");
  say(io, "\nWeather forecast\n");
  say(io, "  4  Place                %s (%.4f, %.4f)\n", s->place, s->latitude, s->longitude);
  say(io, "  5  Units                %s\n",
      s->imperial ? "Fahrenheit, mph, miles, 12-hour clock" : "Celsius, km/h, km, 24-hour clock");
  say(io, "\nWSPR map\n");
  say(io, "  c  Call sign            %s\n", s->callsign[0] ? s->callsign : "(none)");
  say(io, "\nSatellite passes\n");
  say(io, "  l  Satellites           %s\n", s->satellites[0] ? s->satellites : "(none)");
  say(io, "\nGitHub\n");
  say(io, "  u  User                 %s\n", s->github_user[0] ? s->github_user : "(none)");
  say(io, "\nPage from a server\n");
  say(io, "  8  Page URL             %s\n", s->page_url);
  say(io, "  9  Fetch every          %d s\n", s->poll_s);
  say(io, "\nPower\n");
  say(io, "  7  Sleep between updates  %s\n",
      s->sleep ? "on (for battery; stays awake while a computer is on USB)" : "off (always on, for USB power)");
  say(io, "\nTime\n");
  say(io, "  n  NTP server           %s\n", s->ntp_server);
  say(io, "\n  s  save and restart     q  quit without saving     x  erase saved settings\n");
  if (changed) say(io, "\nThere are unsaved changes.\n");
  if (message[0]) say(io, "\n%s\n", message);
  say(io, "\nNumber or letter, then Enter: ");
}

static void set_text(const menu_io_t *io, const char *prompt, char *value, size_t cap, char *message, size_t msg_size) {
  char line[256];
  if (!ask(io, line, sizeof(line), prompt)) return;
  if (strlen(line) >= cap) {
    snprintf(message, msg_size, "Too long: at most %d characters.", (int)cap - 1);
    return;
  }
  strcpy(value, line);
}

static void set_number(const menu_io_t *io, const char *prompt, int *value, int low, int high, char *message,
                       size_t msg_size) {
  char line[32], *end;
  if (!ask(io, line, sizeof(line), prompt)) return;
  long n = strtol(line, &end, 10);
  if (*end || end == line || n < low || n > high) {
    snprintf(message, msg_size, "Not a number from %d to %d: %s", low, high, line);
    return;
  }
  *value = (int)n;
}

static void set_place(const menu_io_t *io, settings_t *s, char *message, size_t msg_size) {
  char line[128], extra;
  double latitude, longitude;
  if (!ask(io, line, sizeof(line),
           "Place to look up, such as \"Portland, Maine\",\nor latitude and longitude, such as \"43.66, -70.26\":")) {
    return;
  }
  if (sscanf(line, " %lf , %lf %c", &latitude, &longitude, &extra) == 2) {
    if (latitude < -90 || latitude > 90 || longitude < -180 || longitude > 180) {
      snprintf(message, msg_size, "Not a latitude (-90 to 90) and longitude (-180 to 180): %s", line);
      return;
    }
    s->latitude = latitude;
    s->longitude = longitude;
    set_text(io, "Title for the forecast:", s->place, sizeof(s->place), message, msg_size);
    return;
  }

  weather_place_t place;
  char err[64] = "no lookup";
  say(io, "Looking it up...\n");
  if (!io->lookup || !io->lookup(line, &place, err, sizeof(err))) {
    snprintf(message, msg_size, "Could not look up \"%.60s\": %s", line, err);
    return;
  }
  snprintf(s->place, sizeof(s->place), "%s", place.name);
  s->latitude = place.latitude;
  s->longitude = place.longitude;
  s->imperial = place.imperial;
  snprintf(message, msg_size, "Found %s. Not the right one? Add the region or country, or give coordinates.",
           place.name);
}

menu_result_t menu_run(const menu_io_t *io, settings_t *s) {
  settings_t before = *s, edit = *s;
  char message[200] = "";
  for (;;) {
    char line[16];
    draw(io, &edit, memcmp(&edit, &before, sizeof(edit)) != 0, message);
    message[0] = '\0';
    if (io->read_line(line, sizeof(line)) < 0) return MENU_QUIT;

    int toggled = line[1] == '\0' ? screen_of(line[0]) : -1;
    if (toggled >= 0) {
      *is_on(&edit, (size_t)toggled) = !*is_on(&edit, (size_t)toggled);
      continue;
    }
    switch (line[0]) {
    case 'i':
    case 'I': {
      char which[8];
      if (!ask(io, which, sizeof(which), "Which screen? Its letter:")) break;
      int screen = which[1] == '\0' ? screen_of(which[0]) : -1;
      if (screen < 0) {
        snprintf(message, sizeof(message), "No screen has the letter %.6s", which);
        break;
      }
      char prompt[160];
      snprintf(prompt, sizeof(prompt), "Show \"%s\" at most every how many minutes?\n(0: whenever its turn comes; up to 10080, a week)",
               screens[screen].name);
      set_number(io, prompt, &edit.every_min[screens[screen].show], 0, 10080, message, sizeof(message));
      break;
    }
    case 'l':
    case 'L': {
      char old[sizeof(edit.satellites)];
      strcpy(old, edit.satellites);
      set_text(io, "Satellites to watch for, by catalogue number (see celestrak.org), up to 8,\nsuch as \"25544, 27607\" for the space station and SO-50:",
               edit.satellites, sizeof(edit.satellites), message, sizeof(message));
      int count = 0;
      for (const char *c = edit.satellites; *c; c++) {
        if (*c >= '0' && *c <= '9') {
          if (c == edit.satellites || c[-1] < '0' || c[-1] > '9') count++;
        } else if (*c != ' ' && *c != ',') {
          count = 99;
        }
      }
      if (count > 8) {
        snprintf(message, sizeof(message), "Up to 8 numbers, with commas or spaces between them.");
        strcpy(edit.satellites, old);
      }
      break;
    }
    case '1':
      set_text(io, "Wi-Fi network name (2.4 GHz):", edit.wifi_ssid, sizeof(edit.wifi_ssid), message, sizeof(message));
      break;
    case '2':
      set_text(io, "Wi-Fi password (shown as you type):", edit.wifi_password, sizeof(edit.wifi_password), message,
               sizeof(message));
      break;
    case '3':
      edit.page = !edit.page;
      break;
    case 'u':
    case 'U': {
      char old[sizeof(edit.github_user)];
      strcpy(old, edit.github_user);
      set_text(io, "GitHub user whose issues and repositories to show:", edit.github_user, sizeof(edit.github_user),
               message, sizeof(message));
      for (const char *c = edit.github_user; *c; c++) {
        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '-')) {
          snprintf(message, sizeof(message), "A GitHub user name has letters, digits and - only.");
          strcpy(edit.github_user, old);
          break;
        }
      }
      break;
    }
    case 'c':
    case 'C': {
      char old[sizeof(edit.callsign)];
      strcpy(old, edit.callsign);
      set_text(io, "Call sign whose WSPR transmissions to map:", edit.callsign, sizeof(edit.callsign), message,
               sizeof(message));
      for (char *c = edit.callsign; *c; c++) {
        if (*c >= 'a' && *c <= 'z') *c -= 32;
        if (!((*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '/' || *c == '-')) {
          snprintf(message, sizeof(message), "A call sign has letters, digits, / and - only.");
          strcpy(edit.callsign, old);
          break;
        }
      }
      break;
    }
    case '4':
      set_place(io, &edit, message, sizeof(message));
      break;
    case '5':
      edit.imperial = !edit.imperial;
      break;
    case '6':
      set_number(io, "Minutes between updates (2 to 1440):", &edit.refresh_min, 2, 1440, message, sizeof(message));
      break;
    case '7':
      edit.sleep = !edit.sleep;
      break;
    case '8': {
      char old[sizeof(edit.page_url)];
      strcpy(old, edit.page_url);
      set_text(io, "Page URL (plain http, the server's IP address):", edit.page_url, sizeof(edit.page_url), message,
               sizeof(message));
      if (strncmp(edit.page_url, "http://", 7) != 0) {
        snprintf(message, sizeof(message), "The URL has to start with http:// (https does not work).");
        strcpy(edit.page_url, old);
      }
      break;
    }
    case '9':
      set_number(io, "Seconds between requests (5 to 86400):", &edit.poll_s, 5, 86400, message, sizeof(message));
      break;
    case 'n':
    case 'N':
      set_text(io, "NTP server name:", edit.ntp_server, sizeof(edit.ntp_server), message, sizeof(message));
      break;
    case 's':
    case 'S':
      if (!anything_on(&edit)) {
        snprintf(message, sizeof(message), "Nothing to show: switch a screen on (its letter) or the page (3).");
        break;
      }
      *s = edit;
      return MENU_SAVE;
    case 'x':
    case 'X': {
      char answer[8];
      say(io, "\nErase the saved settings and go back to the ones built into the firmware? (y/n) ");
      if (io->read_line(answer, sizeof(answer)) > 0 && (answer[0] == 'y' || answer[0] == 'Y')) return MENU_ERASE;
      break;
    }
    case 'q':
    case 'Q':
      return MENU_QUIT;
    case '\0':
      break; // Enter alone: draw again, with a fresh status
    default:
      snprintf(message, sizeof(message), "No such choice: %.8s", line);
    }
  }
}
