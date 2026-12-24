#include "github.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "gfx.h"
#include "httpdate.h"
#include "jscan.h"

#define MAX_ISSUES 6
#define MAX_REPOS  7

int github_url(char *url, size_t cap, const char *user, github_request_t request) {
  // The name goes into the URL as it is: letters, digits and hyphens only.
  size_t n = strlen(user);
  if (n == 0 || n > 39) return -1;
  for (const char *c = user; *c; c++) {
    if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '-')) return -1;
  }
  int len = request == GITHUB_REPOS
                ? snprintf(url, cap, "https://api.github.com/users/%s/repos?type=owner&sort=pushed&per_page=%d", user,
                           MAX_REPOS)
                : snprintf(url, cap,
                           "https://api.github.com/search/issues?q=user:%s+state:open&sort=updated&order=desc&per_page=%d",
                           user, MAX_ISSUES);
  return len < (int)cap ? len : -1;
}

// ---- times ------------------------------------------------------------------

static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";

// How long ago, or the date if the time now is not known.
static const char *age(char *s, size_t cap, time_t when, time_t now) {
  if (when == 0) return "";
  long long ago = (long long)now - (long long)when;
  if (now == 0 || ago < -3600) { // no clock, or one that is behind: the date
    struct tm tm;
    gmtime_r(&when, &tm);
    snprintf(s, cap, "%d %.3s", tm.tm_mday, months + 3 * tm.tm_mon);
  } else if (ago < 90) {
    snprintf(s, cap, "just now");
  } else if (ago < 3600) {
    snprintf(s, cap, "%d min ago", (int)(ago / 60));
  } else if (ago < 2 * 86400) {
    snprintf(s, cap, "%d h ago", (int)(ago / 3600));
  } else if (ago < 60 * 86400) {
    snprintf(s, cap, "%d d ago", (int)(ago / 86400));
  } else if (ago < 730 * 86400LL) {
    snprintf(s, cap, "%d mo ago", (int)(ago / (30 * 86400)));
  } else {
    snprintf(s, cap, "%d yr ago", (int)(ago / (365 * 86400LL)));
  }
  return s;
}

// ---- the answers --------------------------------------------------------------

typedef struct {
  char repo[40], title[JSCAN_VALUE], author[40];
  int number, comments;
  bool pull_request;
  time_t updated;
} issue_t;

typedef struct {
  char name[40], description[JSCAN_VALUE], language[20];
  int open_issues, stars;
  time_t pushed;
} repo_t;

static struct {
  issue_t issue[MAX_ISSUES];
  int issue_count, issue_total;
  repo_t repo[MAX_REPOS];
  int repo_count;
} data;

#define scan jscan_shared // one answer is read at a time
static github_request_t current;
static char message[80]; // GitHub's, when it answers with an error

static void copy(char *to, size_t cap, const char *from) { snprintf(to, cap, "%s", from); }

// "[3].name" or "items[3].title": the index, and the member after it.
static const char *element(const char *path, const char *prefix, int *index) {
  size_t n = strlen(prefix);
  if (strncmp(path, prefix, n) != 0 || path[n] != '[') return NULL;
  char *end;
  *index = (int)strtol(path + n + 1, &end, 10);
  return end[0] == ']' && end[1] == '.' ? end + 2 : NULL;
}

static void on_value(void *ctx, const char *path, const char *value, bool is_string) {
  (void)ctx;
  int i;
  const char *member;
  if (!strcmp(path, "message") && is_string) {
    copy(message, sizeof(message), value);
  } else if (current == GITHUB_REPOS && (member = element(path, "", &i)) && i >= 0 && i < MAX_REPOS) {
    repo_t *r = &data.repo[i];
    if (i >= data.repo_count) data.repo_count = i + 1;
    if (!strcmp(member, "name")) copy(r->name, sizeof(r->name), value);
    if (!strcmp(member, "description") && is_string) copy(r->description, sizeof(r->description), value);
    if (!strcmp(member, "language") && is_string) copy(r->language, sizeof(r->language), value);
    if (!strcmp(member, "open_issues_count")) r->open_issues = atoi(value);
    if (!strcmp(member, "stargazers_count")) r->stars = atoi(value);
    if (!strcmp(member, "pushed_at")) r->pushed = iso_date(value);
  } else if (current == GITHUB_ISSUES && !strcmp(path, "total_count")) {
    data.issue_total = atoi(value);
  } else if (current == GITHUB_ISSUES && (member = element(path, "items", &i)) && i >= 0 && i < MAX_ISSUES) {
    issue_t *issue = &data.issue[i];
    if (i >= data.issue_count) data.issue_count = i + 1;
    if (!strcmp(member, "title")) copy(issue->title, sizeof(issue->title), value);
    if (!strcmp(member, "number")) issue->number = atoi(value);
    if (!strcmp(member, "comments")) issue->comments = atoi(value);
    if (!strcmp(member, "updated_at")) issue->updated = iso_date(value);
    if (!strcmp(member, "user.login")) copy(issue->author, sizeof(issue->author), value);
    if (!strcmp(member, "pull_request.url")) issue->pull_request = true;
    if (!strcmp(member, "repository_url")) { // ".../repos/owner/name"
      const char *slash = strrchr(value, '/');
      copy(issue->repo, sizeof(issue->repo), slash ? slash + 1 : value);
    }
  }
}

void github_begin(github_request_t request) {
  current = request;
  message[0] = '\0';
  if (request == GITHUB_REPOS) {
    memset(data.repo, 0, sizeof(data.repo));
    data.repo_count = 0;
  } else {
    memset(data.issue, 0, sizeof(data.issue));
    data.issue_count = data.issue_total = 0;
  }
  jscan_init(&scan, on_value, NULL);
}

void github_feed(const char *chunk, size_t len) { jscan_feed(&scan, chunk, len); }

bool github_end(char *err, size_t err_size) {
  if (message[0]) {
    snprintf(err, err_size, "GitHub: %s", message); // "API rate limit exceeded...", "Not Found"
    return false;
  }
  if (!jscan_complete(&scan)) {
    snprintf(err, err_size, "answer is not JSON (cut short?)");
    return false;
  }
  return true;
}

// ---- the screen -------------------------------------------------------------
//
//   0 ..  44  title bar: user, number of open issues
//  54 .. 250  open issues and pull requests, the latest first
// 262 .. 478  repositories, the latest pushed first

enum { LEFT = 14, RIGHT = EPD_WIDTH - 14, ROW = 28 };

static void heading(int y, const char *text) {
  gfx_text(&font_bold, LEFT, y, GFX_LEFT, GFX_BLACK, text);
  gfx_line(LEFT, y + 24, RIGHT, y + 24, 1, GFX_BLACK);
}

void github_draw(const char *user, time_t now, uint8_t *frame) {
  char text[96], s[24];
  gfx_begin(frame);

  gfx_rect(0, 0, EPD_WIDTH, 44, GFX_BLACK);
  snprintf(text, sizeof(text), "GitHub  %.39s", user);
  gfx_text(&font_title, LEFT, 5, GFX_LEFT, GFX_WHITE, text);
  snprintf(text, sizeof(text), "%d open %s", data.issue_total, data.issue_total == 1 ? "issue" : "issues");
  gfx_text(&font_bold, RIGHT, 11, GFX_RIGHT, GFX_WHITE, text);

  int y = 54;
  heading(y, "Open issues and pull requests");
  y += 32;
  if (data.issue_count == 0) gfx_text(&font_text, LEFT, y, GFX_LEFT, GFX_BLACK, "None. All clear.");
  for (int i = 0; i < data.issue_count; i++, y += ROW) {
    const issue_t *issue = &data.issue[i];
    // repository #number in bold, the title, and at the right the comments and the age.
    snprintf(text, sizeof(text), "%s %s#%d", issue->repo, issue->pull_request ? "PR " : "", issue->number);
    int x = LEFT + gfx_text_fit(&font_bold, LEFT, y, 220, GFX_BLACK, text) + 12;
    int right = RIGHT - gfx_text(&font_text, RIGHT, y, GFX_RIGHT, GFX_BLACK, age(s, sizeof(s), issue->updated, now));
    if (right > RIGHT - 110) right = RIGHT - 110; // the ages line up as a column
    if (issue->comments > 0) {
      snprintf(text, sizeof(text), "%d %s", issue->comments, issue->comments == 1 ? "reply" : "replies");
      right -= 12 + gfx_text(&font_text, right - 12, y, GFX_RIGHT, GFX_BLACK, text);
    }
    gfx_text_fit(&font_text, x, y, right - 12 - x, GFX_BLACK, issue->title);
  }

  y = 262;
  heading(y, "Repositories, by latest push");
  y += 32;
  if (data.repo_count == 0) gfx_text(&font_text, LEFT, y, GFX_LEFT, GFX_BLACK, "No public repositories.");
  for (int i = 0; i < data.repo_count; i++, y += 26) {
    const repo_t *repo = &data.repo[i];
    // name in bold, what it is, and at the right its open issues and the age.
    int x = LEFT + gfx_text_fit(&font_bold, LEFT, y, 250, GFX_BLACK, repo->name) + 12;
    gfx_text(&font_text, RIGHT, y, GFX_RIGHT, GFX_BLACK, age(s, sizeof(s), repo->pushed, now));
    int right = RIGHT - 110;
    if (repo->open_issues > 0) {
      snprintf(text, sizeof(text), "%d open", repo->open_issues);
      gfx_text(&font_text, right - 12, y, GFX_RIGHT, GFX_BLACK, text);
    }
    right -= 12 + 70;
    gfx_text_fit(&font_text, x, y, right - 12 - x, GFX_BLACK, repo->description[0] ? repo->description : repo->language);
  }
}
