#include "hn.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "gfx.h"
#include "jscan.h"

typedef struct {
  char title[128];
  char site[40];
  int points, comments;
  time_t created;
} story_t;

static story_t stories[HN_STORIES];
static int story_count;
#define scan jscan_shared // one answer is read at a time

// The site of a URL: "https://www.example.com/a/b" is "example.com".
static void site_of(char *site, size_t cap, const char *url) {
  const char *start = strstr(url, "://");
  start = start ? start + 3 : url;
  if (!strncmp(start, "www.", 4)) start += 4;
  size_t len = strcspn(start, "/?#:");
  if (len >= cap) len = cap - 1;
  memcpy(site, start, len);
  site[len] = '\0';
}

static void on_value(void *ctx, const char *path, const char *value, bool is_string) {
  (void)ctx;
  int index;
  char field[20];
  if (sscanf(path, "hits[%d].%19s", &index, field) != 2 || index < 0 || index >= HN_STORIES) return;
  story_t *story = &stories[index];
  if (index >= story_count) {
    memset(story, 0, sizeof(*story));
    story_count = index + 1;
  }
  if (!strcmp(field, "title") && is_string) snprintf(story->title, sizeof(story->title), "%s", value);
  else if (!strcmp(field, "url") && is_string) site_of(story->site, sizeof(story->site), value);
  else if (!strcmp(field, "points") && !is_string) story->points = atoi(value);
  else if (!strcmp(field, "num_comments") && !is_string) story->comments = atoi(value);
  else if (!strcmp(field, "created_at_i") && !is_string) story->created = (time_t)atoll(value);
}

void hn_begin(void) {
  story_count = 0;
  jscan_init(&scan, on_value, NULL);
}

void hn_feed(const char *data, size_t len) { jscan_feed(&scan, data, len); }

bool hn_end(char *err, size_t err_size) {
  // Stories whose title did not come are left out.
  int kept = 0;
  for (int i = 0; i < story_count; i++) {
    if (stories[i].title[0]) stories[kept++] = stories[i];
  }
  story_count = kept;
  if (!jscan_complete(&scan)) {
    story_count = 0;
    snprintf(err, err_size, "answer is not JSON (cut short?)");
    return false;
  }
  if (story_count == 0) {
    snprintf(err, err_size, "no stories in the answer");
    return false;
  }
  return true;
}

void hn_draw(time_t now, uint8_t *frame) {
  enum { TOP = 49, ROW = 43, LEFT = 52 };
  char text[200];
  gfx_begin(frame);
  gfx_rect(0, 0, EPD_WIDTH, 44, GFX_BLACK);
  gfx_text(&font_title, 14, 5, GFX_LEFT, GFX_WHITE, "Hacker News");
  if (now > 0) {
    struct tm tm;
    gmtime_r(&now, &tm);
    snprintf(text, sizeof(text), "front page, %02d:%02d UTC", tm.tm_hour, tm.tm_min);
  } else {
    snprintf(text, sizeof(text), "front page");
  }
  gfx_text(&font_bold, EPD_WIDTH - 14, 11, GFX_RIGHT, GFX_WHITE, text);

  for (int i = 0; i < story_count; i++) {
    const story_t *story = &stories[i];
    int y = TOP + i * ROW;
    if (i > 0) gfx_line(LEFT, y - 3, EPD_WIDTH - 14, y - 3, 1, GFX_GRAY);
    snprintf(text, sizeof(text), "%d", i + 1);
    gfx_text(&font_title, LEFT - 12, y + 2, GFX_RIGHT, GFX_BLACK, text);
    gfx_text_fit(&font_bold, LEFT, y, EPD_WIDTH - 14 - LEFT, GFX_BLACK, story->title);

    // "870 points · 126 comments · eieio.games · 5 h ago"
    int used = snprintf(text, sizeof(text), "%d point%s \xc2\xb7 %d comment%s", story->points, story->points == 1 ? "" : "s",
                        story->comments, story->comments == 1 ? "" : "s");
    if (story->site[0]) used += snprintf(text + used, sizeof(text) - (size_t)used, " \xc2\xb7 %s", story->site);
    if (now > 0 && story->created > 0 && now >= story->created) {
      long minutes = (long)(now - story->created) / 60;
      if (minutes < 60) snprintf(text + used, sizeof(text) - (size_t)used, " \xc2\xb7 %ld min ago", minutes);
      else if (minutes < 48 * 60) snprintf(text + used, sizeof(text) - (size_t)used, " \xc2\xb7 %ld h ago", minutes / 60);
      else snprintf(text + used, sizeof(text) - (size_t)used, " \xc2\xb7 %ld days ago", minutes / 1440);
    }
    gfx_text_fit(&font_text, LEFT, y + 19, EPD_WIDTH - 14 - LEFT, GFX_BLACK, text);
  }
}
