#include "net.h"

#include <stdio.h>
#include <string.h>

#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "nvs_flash.h"

#define ONLINE         BIT0
#define HTTP_TIMEOUT_MS 5000

static const char *TAG = "net";

static EventGroupHandle_t state;

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
    esp_wifi_connect();
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    xEventGroupClearBits(state, ONLINE);
    esp_wifi_connect(); // each attempt takes a few seconds, so this does not spin
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    const ip_event_got_ip_t *got = data;
    ESP_LOGI(TAG, "online as " IPSTR, IP2STR(&got->ip_info.ip));
    xEventGroupSetBits(state, ONLINE);
  }
}

void net_start(const char *ssid, const char *password) {
  state = xEventGroupCreate();

  // NVS only caches the radio calibration here. It is never erased, and the
  // Wi-Fi settings stay out of it, so the stock firmware's saved settings in
  // the same partition are left alone.
  esp_err_t err = nvs_flash_init();
  if (err != ESP_OK) ESP_LOGW(TAG, "nvs: %s (the radio recalibrates on every boot)", esp_err_to_name(err));

  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  esp_netif_create_default_wifi_sta();

  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  init.nvs_enable = 0;
  ESP_ERROR_CHECK(esp_wifi_init(&init));
  ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
  ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));

  wifi_config_t cfg = {0};
  strlcpy((char *)cfg.sta.ssid, ssid, sizeof(cfg.sta.ssid));
  strlcpy((char *)cfg.sta.password, password, sizeof(cfg.sta.password));
  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
  ESP_ERROR_CHECK(esp_wifi_start());
}

bool net_wait_online(int timeout_ms) {
  return xEventGroupWaitBits(state, ONLINE, pdFALSE, pdTRUE, pdMS_TO_TICKS(timeout_ms)) & ONLINE;
}

int net_get(const char *url, char *buf, size_t cap, char *err, size_t err_size) {
  esp_http_client_config_t cfg = {.url = url, .timeout_ms = HTTP_TIMEOUT_MS};
  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (!client) {
    snprintf(err, err_size, "bad URL");
    return -1;
  }

  int len = -1;
  esp_err_t e = esp_http_client_open(client, 0);
  if (e != ESP_OK) {
    snprintf(err, err_size, "cannot connect (%s)", esp_err_to_name(e));
  } else if (esp_http_client_fetch_headers(client) < 0) {
    snprintf(err, err_size, "no response");
  } else if (esp_http_client_get_status_code(client) != 200) {
    snprintf(err, err_size, "HTTP status %d", esp_http_client_get_status_code(client));
  } else if ((len = esp_http_client_read_response(client, buf, (int)cap)) < 0) {
    snprintf(err, err_size, "connection lost while reading");
    len = -1;
  }
  esp_http_client_cleanup(client); // also closes the connection
  return len;
}
