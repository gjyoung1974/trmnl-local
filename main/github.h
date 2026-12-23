// GitHub screen: a user's open issues and pull requests, and their most
// recently pushed repositories, from GitHub's public API (no account or
// token, so public repositories only). The answers are far larger than the
// memory to spare, so they are read as they arrive (jscan.c). Plain C on
// gfx.c and jscan.c, so it also builds and runs on the host (see test/).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

typedef enum { GITHUB_REPOS, GITHUB_ISSUES, GITHUB_REQUESTS } github_request_t;

// Writes the URL of a request for a user. Returns the length, or -1 if it
// does not fit or the name is not a GitHub user name.
int github_url(char *url, size_t cap, const char *user, github_request_t request);

// For each request: github_begin, the answer in pieces as it arrives to
// github_feed, then github_end, which returns false with a short reason in
// err if the answer was not what the request gives.
void github_begin(github_request_t request);
void github_feed(const char *data, size_t len);
bool github_end(char *err, size_t err_size);

// Draws what the requests gave into frame (see gfx.h). `now` turns times
// into ages ("3 h ago"); with 0 they are shown as dates.
void github_draw(const char *user, time_t now, uint8_t *frame);
