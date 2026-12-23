// Wi-Fi station and a small HTTP GET.
#pragma once

#include <stdbool.h>
#include <stddef.h>

// Joins the network in the background and rejoins whenever the link drops.
void net_start(const char *ssid, const char *password);

// Waits until the device has an IP address. False on timeout.
bool net_wait_online(int timeout_ms);

// Fetches `url` into buf. Returns the body length (a longer body is cut at
// cap), or -1 with a short reason in err. Only a 200 response counts.
int net_get(const char *url, char *buf, size_t cap, char *err, size_t err_size);
