// Hacker News screen: the stories on the front page of news.ycombinator.com,
// with their points, comments, site and age, from the search API that
// Algolia runs for Hacker News (one answer for the whole page; the official
// API needs a request per story). Read as it arrives (jscan.c). Plain C on
// gfx.c and jscan.c, so it also builds and runs on the host (see test/).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define HN_STORIES 10
#define HN_URL \
  "https://hn.algolia.com/api/v1/search?tags=front_page&hitsPerPage=10" \
  "&attributesToRetrieve=title,url,points,num_comments,created_at_i&attributesToHighlight="

// hn_begin, the answer to HN_URL in pieces as it arrives to hn_feed, then
// hn_end, which returns false with a short reason in err if the answer had
// no stories.
void hn_begin(void);
void hn_feed(const char *data, size_t len);
bool hn_end(char *err, size_t err_size);

// Draws the stories into frame (see gfx.h). `now` turns times into ages
// ("3 h ago"); with 0 they are left out.
void hn_draw(time_t now, uint8_t *frame);
