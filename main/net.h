// Wi-Fi station, NTP time and HTTP(S) GET.
#pragma once

#include <stdbool.h>
#include <stddef.h>

// Joins the network in the background and rejoins whenever the link drops.
void net_start(const char *ssid, const char *password);

// Waits until the device has an IP address. False on timeout.
bool net_wait_online(int timeout_ms);

// Switches the radio off, before the chip sleeps.
void net_stop(void);

// One line about the connection, for people: the network and the address.
void net_status(char *buf, size_t cap);

// Keeps the clock (time(), in UTC) set from an NTP server. Call after
// net_start. `server` has to stay valid.
void net_time_start(const char *server);

// Whether the clock has been set.
bool net_time_known(void);

// Fetches `url` (http or https) and hands the body to `sink` in pieces as it
// arrives, for answers too large to hold. `date`, if not NULL, gets the
// response's Date header (NET_DATE_SIZE bytes; empty if there was none).
// False with a short reason in err. Only a complete 200 response counts.
#define NET_DATE_SIZE 40
typedef void (*net_sink_t)(void *ctx, const char *data, size_t len);
bool net_fetch(const char *url, net_sink_t sink, void *ctx, char *date, char *err, size_t err_size);

// Fetches `url` into buf. Returns the body length (a longer body is cut at
// cap), or -1 with a short reason in err. Only a 200 response counts.
int net_get(const char *url, char *buf, size_t cap, char *err, size_t err_size);
