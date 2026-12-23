// Times as servers write them, to seconds since 1970 (UTC). Plain C.
#pragma once

#include <time.h>

// Seconds since 1970 for a UTC date and time, or 0 if it is not a date.
time_t utc_epoch(int year, int month, int day, int hour, int minute, int second);

// From an HTTP Date header ("Wed, 23 Dec 2026 23:23:28 GMT"), or 0 if it is
// not one. Servers' clocks stand in for the device's own.
time_t http_date(const char *date);

// From an ISO 8601 UTC time ("2026-12-23T22:39:00Z"), or 0.
time_t iso_date(const char *text);
