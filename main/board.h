// TRMNL OG: ESP32-C3 with a 7.5" 800x480 black/white e-paper panel (UC8179).
// Pin numbers are the "og" row of the stock firmware's device list
// (trmnl-firmware src/board_config.cpp).
#pragma once

#define PIN_EPD_SCK  7
#define PIN_EPD_MOSI 8
#define PIN_EPD_CS   6
#define PIN_EPD_DC   5
#define PIN_EPD_RST  10
#define PIN_EPD_BUSY 4 // low while the panel is busy

// The button on the back: pressed = low. (PIN_INTERRUPT in the stock firmware.)
#define PIN_BUTTON   2

#define EPD_WIDTH    800
#define EPD_HEIGHT   480
