// Host tests for main/menu.c: feeds the settings menu scripted input.
// Run with `make test`. With an argument it runs the menu on this terminal
// instead, to try it out: `out/test_menu try`.
#include <stdio.h>
#include <string.h>

#include "menu.h"

static int failures;

#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      failures++; \
    } \
  } while (0)

static const char *const *script; // lines the user types; NULL ends the input
static char screen[65536];        // everything the menu wrote
static bool interactive;

static void write_text(const char *text) {
  if (interactive) {
    fputs(text, stdout);
    fflush(stdout);
  }
  strncat(screen, text, sizeof(screen) - strlen(screen) - 1);
}

static int read_line(char *buf, size_t cap) {
  if (interactive) {
    if (!fgets(buf, (int)cap, stdin)) return -1;
    buf[strcspn(buf, "\n")] = '\0';
    return (int)strlen(buf);
  }
  if (!*script) return -1;
  snprintf(buf, cap, "%s", *script++);
  return (int)strlen(buf);
}

static bool lookup(const char *query, weather_place_t *place, char *err, size_t err_size) {
  if (strcmp(query, "Portland, Maine") != 0) {
    snprintf(err, err_size, "no place with that name");
    return false;
  }
  *place = (weather_place_t){"Portland, Maine", 43.66, -70.26, true};
  return true;
}

static void status(char *buf, size_t cap) { snprintf(buf, cap, "Wi-Fi: online\nTime:  now\n"); }

static const menu_io_t io = {write_text, read_line, lookup, status};

static settings_t defaults(void) {
  return (settings_t){
      .wifi_ssid = "home",
      .wifi_password = "secret-password",
      .page = true,
      .weather = true,
      .place = "Paris, France",
      .latitude = 48.85,
      .longitude = 2.35,
      .refresh_min = 15,
      .page_url = "http://192.168.1.10:8080/",
      .poll_s = 30,
      .callsign = "",
      .sleep = true,
      .ntp_server = "pool.ntp.org",
  };
}

static menu_result_t run(settings_t *s, const char *const *lines) {
  script = lines;
  screen[0] = '\0';
  return menu_run(&io, s);
}

static void test_edit_and_save(void) {
  settings_t s = defaults();
  CHECK(run(&s, (const char *const[]){"1", "new network", "2", "hunter22", "3", "4", "Portland, Maine", "6", "30", "7",
                                      "8", "http://10.0.0.2/", "9", "60", "n", "time.example.org", "c", "wa8q", "s",
                                      NULL}) == MENU_SAVE);
  CHECK(!strcmp(s.callsign, "WA8Q"));
  CHECK(!strcmp(s.wifi_ssid, "new network"));
  CHECK(!strcmp(s.wifi_password, "hunter22"));
  CHECK(!s.page && s.weather);
  CHECK(!strcmp(s.place, "Portland, Maine") && s.latitude == 43.66 && s.longitude == -70.26 && s.imperial);
  CHECK(s.refresh_min == 30 && !s.sleep);
  CHECK(!strcmp(s.page_url, "http://10.0.0.2/") && s.poll_s == 60);
  CHECK(!strcmp(s.ntp_server, "time.example.org"));
  CHECK(strstr(screen, "There are unsaved changes."));
  CHECK(strstr(screen, "Found Portland, Maine."));
  CHECK(!strstr(screen, "secret-password")); // the menu never shows the password
}

static void test_quit_changes_nothing(void) {
  settings_t s = defaults(), before = s;
  CHECK(run(&s, (const char *const[]){"1", "other", "5", "q", NULL}) == MENU_QUIT);
  CHECK(!memcmp(&s, &before, sizeof(s)));
  CHECK(run(&s, (const char *const[]){"1", "other", NULL}) == MENU_QUIT); // input ended (or Ctrl-C)
  CHECK(!memcmp(&s, &before, sizeof(s)));
}

static void test_bad_input(void) {
  settings_t s = defaults(), before = s;
  static char long_name[100];
  memset(long_name, 'x', sizeof(long_name) - 1);
  CHECK(run(&s, (const char *const[]){"1", long_name, "1", "", "6", "0", "6", "soon", "9", "100000", "8", "https://x/",
                                      "4", "Atlantis", "4", "95, 10", "z", "", "s", NULL}) == MENU_SAVE);
  CHECK(!memcmp(&s, &before, sizeof(s)));
  CHECK(strstr(screen, "Too long: at most 32 characters."));
  CHECK(strstr(screen, "Not a number from 2 to 1440: 0"));
  CHECK(strstr(screen, "Not a number from 2 to 1440: soon"));
  CHECK(strstr(screen, "The URL has to start with http://"));
  CHECK(strstr(screen, "Could not look up \"Atlantis\": no place with that name"));
  CHECK(strstr(screen, "Not a latitude"));
  CHECK(strstr(screen, "No such choice: z"));
  CHECK(!strstr(screen, "There are unsaved changes."));
}

static void test_coordinates_and_erase(void) {
  settings_t s = defaults();
  CHECK(run(&s, (const char *const[]){"4", "-33.87, 151.21", "Sydney", "5", "s", NULL}) == MENU_SAVE);
  CHECK(s.latitude == -33.87 && s.longitude == 151.21 && !strcmp(s.place, "Sydney") && s.imperial);
  CHECK(run(&s, (const char *const[]){"x", "n", "x", "y", NULL}) == MENU_ERASE);

  // Screens switch on and off one by one, names are only names, and there
  // has to be something to show.
  s = defaults();
  CHECK(run(&s, (const char *const[]){"3", "r", "g", "c", "K1ABC", "c", "no good", "u", "octocat", "u", "a/b", "s", NULL}) ==
        MENU_SAVE);
  CHECK(!s.page && s.weather && s.wspr && s.github);
  CHECK(!strcmp(s.callsign, "K1ABC") && !strcmp(s.github_user, "octocat"));
  CHECK(strstr(screen, "A call sign has letters, digits, / and - only."));
  CHECK(strstr(screen, "A GitHub user name has letters, digits and - only."));
  CHECK(run(&s, (const char *const[]){"w", "r", "g", "s", "g", "s", NULL}) == MENU_SAVE);
  CHECK(strstr(screen, "Nothing to show"));
  CHECK(!s.weather && !s.wspr && s.github);

  // The newer screens, how often a screen is shown, and the satellites.
  s = defaults();
  CHECK(run(&s, (const char *const[]){"o", "A", "t", "k", "i", "k", "360", "i", "a", "0", "i", "z", "i", "w", "-1", "i", "w",
                                      "20000", "l", "25544 27607,43017", "l", "ISS", "l", "1 2 3 4 5 6 7 8 9", "6", "2", "s",
                                      NULL}) == MENU_SAVE);
  CHECK(s.sky && s.aurora && s.sats && s.xkcd && s.refresh_min == 2);
  CHECK(s.every_min[SHOW_XKCD] == 360 && s.every_min[SHOW_AURORA] == 0 && s.every_min[SHOW_WEATHER] == 0);
  CHECK(!strcmp(s.satellites, "25544 27607,43017"));
  CHECK(strstr(screen, "on, at most every 360 min"));
  CHECK(strstr(screen, "No screen has the letter z"));
  CHECK(strstr(screen, "Not a number from 0 to 10080: 20000"));
  CHECK(strstr(screen, "Up to 8 numbers"));
}

int main(int argc, char **argv) {
  (void)argv;
  if (argc > 1) {
    settings_t s = defaults();
    interactive = true;
    menu_result_t result = menu_run(&io, &s);
    printf("\n%s\n", result == MENU_SAVE ? "save" : result == MENU_ERASE ? "erase" : "quit");
    return 0;
  }
  test_edit_and_save();
  test_quit_changes_nothing();
  test_bad_input();
  test_coordinates_and_erase();
  printf(failures ? "%d FAILED\n" : "all tests passed\n", failures);
  return failures != 0;
}
