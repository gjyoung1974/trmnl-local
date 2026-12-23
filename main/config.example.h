// Copy to main/config.h (make does it on the first build) and fill in.
// config.h is not checked in.
#pragma once

#define WIFI_SSID       "your-network"
#define WIFI_PASSWORD   "your-password"

// Plain http only. Use the server's IP address: .local names are not resolved.
#define PAGE_URL        "http://192.168.1.10:8080/"

// Seconds between requests.
#define POLL_INTERVAL_S 30
