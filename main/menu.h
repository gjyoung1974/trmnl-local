// The settings menu: a text menu for a serial terminal. Plain C that talks
// through the functions in menu_io_t, so it also runs on the host (see test/).
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "settings.h"
#include "weather.h"

typedef struct {
  // Writes text. Lines end with "\n".
  void (*write)(const char *text);
  // Reads a line the user typed, without the line end. Returns its length,
  // or -1 if the user cancelled (Ctrl-C) or the input ended.
  int (*read_line)(char *buf, size_t cap);
  // Looks a place up online. False with a short reason in err.
  bool (*lookup)(const char *query, weather_place_t *place, char *err, size_t err_size);
  // Writes one or more lines about the device (network, time) into buf.
  void (*status)(char *buf, size_t cap);
} menu_io_t;

typedef enum {
  MENU_QUIT,  // leave *s alone
  MENU_SAVE,  // save *s and restart
  MENU_ERASE, // erase the saved settings and restart
} menu_result_t;

// Shows the menu and lets the user edit *s until they save or quit.
menu_result_t menu_run(const menu_io_t *io, settings_t *s);
