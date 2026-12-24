#include "net.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

#define ONLINE         BIT0
#define HTTP_TIMEOUT_MS 10000 // an https connection takes a few seconds to set up

static const char *TAG = "net";

static EventGroupHandle_t state;
static char network[33];
static esp_ip4_addr_t address;

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
    esp_wifi_connect();
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    xEventGroupClearBits(state, ONLINE);
    esp_wifi_connect(); // each attempt takes a few seconds, so this does not spin
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    const ip_event_got_ip_t *got = data;
    ESP_LOGI(TAG, "online as " IPSTR, IP2STR(&got->ip_info.ip));
    address = got->ip_info.ip;
    xEventGroupSetBits(state, ONLINE);
  }
}

void net_start(const char *ssid, const char *password) {
  state = xEventGroupCreate();
  strlcpy(network, ssid, sizeof(network));

  // The driver keeps nothing in NVS but the radio calibration (nvs_enable
  // below): the network name and password come from settings.c.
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

void net_stop(void) { esp_wifi_stop(); }

void net_status(char *buf, size_t cap) {
  if (xEventGroupGetBits(state) & ONLINE) {
    snprintf(buf, cap, "online on \"%s\" as " IPSTR, network, IP2STR(&address));
  } else {
    snprintf(buf, cap, "not connected to \"%s\"", network);
  }
}

void net_time_start(const char *server) {
  esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(server);
  esp_err_t err = esp_netif_sntp_init(&cfg); // asks now, and again every hour
  if (err != ESP_OK) ESP_LOGW(TAG, "sntp: %s", esp_err_to_name(err));
}

bool net_time_known(void) {
  return time(NULL) > 1700000000; // the clock starts at 1970 and jumps when NTP answers
}

// Keeps the Date header of the response.
static esp_err_t on_http_event(esp_http_client_event_t *event) {
  char *date = event->user_data;
  if (event->event_id == HTTP_EVENT_ON_HEADER && date && strcasecmp(event->header_key, "Date") == 0) {
    strlcpy(date, event->header_value, NET_DATE_SIZE);
  }
  return ESP_OK;
}

static esp_http_client_handle_t pulled; // the response net_read reads from

bool net_open(const char *url, char *date, char *err, size_t err_size) {
  if (date) date[0] = '\0';
  net_close();
  esp_http_client_config_t cfg = {
    .url = url,
    .timeout_ms = HTTP_TIMEOUT_MS,
    // The request line has to fit the send buffer, and the forecast and WSPR
    // URLs are longer than the default 512 bytes. GitHub sends long headers.
    .buffer_size_tx = 2048,
    .buffer_size = 2048,
    .crt_bundle_attach = esp_crt_bundle_attach, // for https: the usual root certificates
    .event_handler = on_http_event,
    .user_data = date,
  };
  pulled = esp_http_client_init(&cfg);
  if (!pulled) {
    snprintf(err, err_size, "bad URL");
    return false;
  }
  esp_err_t e = esp_http_client_open(pulled, 0);
  if (e != ESP_OK) {
    snprintf(err, err_size, "cannot connect (%s)", esp_err_to_name(e));
  } else if (esp_http_client_fetch_headers(pulled) < 0) {
    snprintf(err, err_size, "no response");
  } else if (esp_http_client_get_status_code(pulled) != 200) {
    // 403 from GitHub: too many requests from this address in the last hour.
    snprintf(err, err_size, "HTTP status %d", esp_http_client_get_status_code(pulled));
  } else {
    return true;
  }
  net_close();
  return false;
}

int net_read(char *buf, size_t cap) {
  if (!pulled) return -1;
  int n = esp_http_client_read(pulled, buf, (int)cap);
  if (n == 0 && !esp_http_client_is_complete_data_received(pulled)) return -1;
  return n;
}

void net_close(void) {
  if (pulled) esp_http_client_cleanup(pulled); // also closes the connection
  pulled = NULL;
}

bool net_fetch(const char *url, net_sink_t sink, void *ctx, char *date, char *err, size_t err_size) {
  if (!net_open(url, date, err, err_size)) return false;
  char chunk[512];
  int n;
  while ((n = net_read(chunk, sizeof(chunk))) > 0) sink(ctx, chunk, (size_t)n);
  net_close();
  if (n < 0) snprintf(err, err_size, "connection lost while reading");
  return n == 0;
}

typedef struct {
  char *buf;
  size_t cap, len;
} collect_t;

static void collect(void *ctx, const char *data, size_t len) {
  collect_t *c = ctx;
  if (len > c->cap - c->len) len = c->cap - c->len; // a longer body is cut
  memcpy(c->buf + c->len, data, len);
  c->len += len;
}

int net_get(const char *url, char *buf, size_t cap, char *err, size_t err_size) {
  collect_t c = {buf, cap, 0};
  return net_fetch(url, collect, &c, NULL, err, err_size) ? (int)c.len : -1;
}
