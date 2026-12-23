// Driver for the OG's 7.5" 800x480 panel (UC8179 controller) over SPI.
#pragma once

#include <stdint.h>

#include "esp_err.h"

typedef enum {
  EPD_MODE_FULL, // the panel's own waveform: ~4 s, flashes several times, no ghosting
  EPD_MODE_FAST, // short custom waveform: ~2 s, one flash, clears ghosting
  EPD_MODE_PARTIAL, // drives only the pixels that changed: ~1.5 s, no flash, ghosts slowly
} epd_mode_t;

esp_err_t epd_init(void); // pins and SPI bus; once per boot

// Shows a frame: EPD_WIDTH x EPD_HEIGHT bits, rows top to bottom, most
// significant bit leftmost, 1 = white. `shown` is the frame the panel shows
// now, which EPD_MODE_PARTIAL compares against; the other modes ignore it.
// Returns when the panel has finished and its drive circuit is powered down.
esp_err_t epd_update(epd_mode_t mode, const uint8_t *shown, const uint8_t *frame);

// Puts the panel's controller into its deep sleep, before the chip sleeps.
// The image stays, and the next epd_update wakes the controller with a reset.
void epd_sleep(void);
