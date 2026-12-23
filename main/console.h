// The settings menu on the USB serial port (the one `make monitor` uses).
#pragma once

#include "settings.h"

// Starts a task that opens the menu when Enter is pressed on the port.
// Saving in the menu stores the settings and restarts the device.
// `current` is what the device runs with, and has to stay valid.
void console_start(const settings_t *current);
