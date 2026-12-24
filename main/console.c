#include "console.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "menu.h"
#include "net.h"
#include "weather.h"

static const char *TAG = "console";

static const settings_t *running;

void main_status(char *buf, size_t cap); // in main.c: memory, restarts, the last problem

// Gives up on a host that stopped reading, so the task cannot hang on it.
#define WRITE_TIMEOUT pdMS_TO_TICKS(500)

static void put(const char *text) {
  for (const char *line = text; *line;) {
    size_t n = strcspn(line, "\n");
    if (n) usb_serial_jtag_write_bytes(line, n, WRITE_TIMEOUT);
    line += n;
    if (*line == '\n') {
      usb_serial_jtag_write_bytes("\r\n", 2, WRITE_TIMEOUT);
      line++;
    }
  }
}

static int get_char(void) {
  uint8_t c;
  while (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) {
  }
  return c;
}

// Line input with echo and backspace. Terminals end a line with CR, LF or
// both: the LF of a CR LF pair is dropped.
static int read_line(char *buf, size_t cap) {
  static bool after_cr;
  size_t len = 0;
  for (;;) {
    int c = get_char();
    bool lf_of_pair = after_cr && c == '\n';
    after_cr = c == '\r';
    if (lf_of_pair) continue;
    if (c == '\r' || c == '\n') {
      put("\n");
      buf[len] = '\0';
      return (int)len;
    }
    if (c == 0x03) { // Ctrl-C
      put("\n");
      return -1;
    }
    if (c == 0x7f || c == '\b') {
      if (len > 0) {
        do len--; // a whole UTF-8 character
        while (len > 0 && ((unsigned char)buf[len] & 0xc0) == 0x80);
        put("\b \b");
      }
    } else if (c >= 0x20 && len < cap - 1) {
      char echo[2] = {(char)c, '\0'};
      buf[len++] = (char)c;
      put(echo);
    }
  }
}

static bool lookup(const char *query, weather_place_t *place, char *err, size_t err_size) {
  enum { ANSWER_SIZE = 6144 }; // five places are about 2.5 kB
  char url[300];
  if (!net_wait_online(0)) {
    snprintf(err, err_size, "not connected to Wi-Fi (save the Wi-Fi settings first)");
    return false;
  }
  if (weather_place_url(url, sizeof(url), query) < 0) {
    snprintf(err, err_size, "name too long");
    return false;
  }
  char *json = malloc(ANSWER_SIZE);
  if (!json) {
    snprintf(err, err_size, "out of memory");
    return false;
  }
  int len = net_get(url, json, ANSWER_SIZE - 1, err, err_size);
  bool ok = false;
  if (len >= 0) {
    json[len] = '\0';
    ok = weather_place_parse(json, query, place, err, err_size);
  }
  free(json);
  return ok;
}

static void status(char *buf, size_t cap) {
  char net[100], clock[64] = "not set yet (no answer from the NTP server)";
  net_status(net, sizeof(net));
  if (net_time_known()) {
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    strftime(clock, sizeof(clock), "%a %Y-%m-%d %H:%M:%S UTC", &tm);
  }
  int used = snprintf(buf, cap, "Wi-Fi: %s\nTime:  %s\n", net, clock);
  if (used < (int)cap) main_status(buf + used, cap - (size_t)used);
}

static void restart(const char *problem, const char *done) {
  if (problem) {
    put("\nThat failed: ");
    put(problem);
    put("\n");
    return;
  }
  put(done);
  usb_serial_jtag_wait_tx_done(WRITE_TIMEOUT);
  vTaskDelay(pdMS_TO_TICKS(200));
  esp_restart();
}

static void console_task(void *arg) {
  static const menu_io_t io = {.write = put, .read_line = read_line, .lookup = lookup, .status = status};
  static settings_t edit;
  for (;;) {
    int c = get_char();
    if (c != '\r' && c != '\n') continue;

    esp_log_level_set("*", ESP_LOG_NONE); // the log would scribble over the menu
    edit = *running;
    switch (menu_run(&io, &edit)) {
    case MENU_SAVE:
      restart(settings_save(&edit), "\nSaved. Restarting...\n");
      break;
    case MENU_ERASE:
      restart(settings_erase(), "\nErased. Restarting...\n");
      break;
    case MENU_QUIT:
      break;
    }
    put("\nLeft the settings; nothing was changed. Press Enter to open them again.\n\n");
    esp_log_level_set("*", ESP_LOG_INFO);
  }
}

void console_start(const settings_t *current) {
  running = current;

  // With the driver installed, the log has to go through it as well.
  usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
  cfg.tx_buffer_size = 2048;
  esp_err_t err = usb_serial_jtag_driver_install(&cfg);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "no settings menu: %s", esp_err_to_name(err));
    return;
  }
  usb_serial_jtag_vfs_use_driver();
  xTaskCreate(console_task, "console", 8192, NULL, 5, NULL);
  ESP_LOGI(TAG, "press Enter for the settings menu");
}
