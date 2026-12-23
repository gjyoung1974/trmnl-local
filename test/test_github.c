// Host tests for main/jscan.c and main/github.c: reads test/github_repos.json
// and test/github_issues.json (saved api.github.com answers) in small pieces
// and checks the frame they give; the look is checked by eye in
// out/github.pbm. Run with `make test`.
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "github.h"
#include "httpdate.h"
#include "jscan.h"

static int failures;

#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      failures++; \
    } \
  } while (0)

// ---- jscan ------------------------------------------------------------------

static char seen[4096]; // "path=value\n" for strings, "path:value\n" for the rest

static void record(void *ctx, const char *path, const char *value, bool is_string) {
  (void)ctx;
  size_t n = strlen(seen);
  snprintf(seen + n, sizeof(seen) - n, "%s%c%s\n", path, is_string ? '=' : ':', value);
}

// Scans text fed `piece` bytes at a time. Returns whether it was complete JSON.
static bool scan(const char *text, size_t piece) {
  jscan_t j;
  jscan_init(&j, record, NULL);
  seen[0] = '\0';
  for (size_t i = 0, n = strlen(text); i < n; i += piece) jscan_feed(&j, text + i, n - i < piece ? n - i : piece);
  return jscan_complete(&j);
}

static void test_jscan(void) {
  const char *text = "{\"total_count\": 5, \"ok\":true,\"none\":null,\n"
                     " \"items\": [{\"title\": \"a \\\"b\\\" \\u00e9\\n\", \"user\": {\"login\": \"me\"}, \"n\": -1.5e3},\n"
                     "            {\"title\": \"\", \"labels\": [], \"x\": {}, \"tags\": [\"p\", [1, 2]]}],\n"
                     " \"last\": \"z\"}";
  const char *expected = "total_count:5\nok:true\nnone:null\n"
                         "items[0].title=a \"b\" \303\251\n\nitems[0].user.login=me\nitems[0].n:-1.5e3\n"
                         "items[1].title=\nitems[1].tags[0]=p\nitems[1].tags[1][0]:1\nitems[1].tags[1][1]:2\n"
                         "last=z\n";
  // The same whatever the size of the pieces it arrives in.
  for (size_t piece = 1; piece < 40; piece++) {
    CHECK(scan(text, piece));
    if (strcmp(seen, expected) != 0) {
      printf("FAIL %s:%d: in pieces of %d got\n%s", __FILE__, __LINE__, (int)piece, seen);
      failures++;
      break;
    }
  }
  CHECK(scan("[1, \"two\", [3]]", 100) && !strcmp(seen, "[0]:1\n[1]=two\n[2][0]:3\n"));
  CHECK(scan("{}", 100) && scan("[]", 100) && scan(" [ { } , { } ] ", 3));

  // Cut short, or not JSON.
  CHECK(!scan("", 100));
  CHECK(!scan("{\"a\": [1, 2", 100));
  CHECK(!scan("{\"a\": \"unfinished", 100));
  CHECK(!scan("{\"a\": 1]", 100));
  CHECK(!scan("[1,,2]", 100));
  CHECK(!scan("<html>Bad gateway</html>", 100));
  CHECK(!scan("{\"a\": \"\\u12zz\"}", 100));
  CHECK(!scan("[[[[[[[[[[[[[[[[[[[[1]]]]]]]]]]]]]]]]]]]]", 100)); // deeper than JSCAN_DEPTH

  // Long values and paths are cut, at a whole character, not overrun.
  static char big[2000];
  size_t n = (size_t)snprintf(big, sizeof(big), "{\"");
  for (int i = 0; i < 300; i++) big[n++] = 'k';
  n += (size_t)snprintf(big + n, sizeof(big) - n, "\": \"");
  for (int i = 0; i < 400; i++) n += (size_t)snprintf(big + n, sizeof(big) - n, "\303\251");
  snprintf(big + n, sizeof(big) - n, "\", \"after\": 1}");
  CHECK(scan(big, 7));
  CHECK(strlen(seen) < JSCAN_PATH + JSCAN_VALUE + 20 && strstr(seen, "after:1\n"));
  const char *value = strchr(seen, '=') + 1;
  size_t len = strcspn(value, "\n");
  CHECK(len == JSCAN_VALUE - 2 && len % 2 == 0); // whole two-byte characters only
}

// ---- github -----------------------------------------------------------------

static uint8_t frame[GFX_FRAME_SIZE], other[GFX_FRAME_SIZE];
static char err[100];

static bool black(const uint8_t *fb, int x, int y) { return !(fb[y * (EPD_WIDTH / 8) + x / 8] & (0x80 >> (x % 8))); }

static int ink(const uint8_t *fb, int x0, int y0, int width, int height) {
  int n = 0;
  for (int y = y0; y < y0 + height; y++) {
    for (int x = x0; x < x0 + width; x++) n += black(fb, x, y);
  }
  return n;
}

static bool give(github_request_t request, const char *text, size_t piece) {
  github_begin(request);
  for (size_t i = 0, n = strlen(text); i < n; i += piece) github_feed(text + i, n - i < piece ? n - i : piece);
  return github_end(err, sizeof(err));
}

static char *load(const char *path) {
  static char text[2][200000];
  static int which;
  FILE *f = fopen(path, "rb");
  if (!f) {
    perror(path);
    exit(1);
  }
  char *t = text[which++ % 2];
  t[fread(t, 1, sizeof(text[0]) - 1, f)] = '\0';
  fclose(f);
  return t;
}

static void test_url_and_dates(void) {
  char url[300], small[40];
  CHECK(github_url(url, sizeof(url), "gjyoung1974", GITHUB_REPOS) == (int)strlen(url));
  CHECK(!strcmp(url, "https://api.github.com/users/gjyoung1974/repos?type=owner&sort=pushed&per_page=7"));
  CHECK(github_url(url, sizeof(url), "gjyoung1974", GITHUB_ISSUES) > 0);
  CHECK(strstr(url, "/search/issues?q=user:gjyoung1974+state:open&"));
  CHECK(github_url(small, sizeof(small), "gjyoung1974", GITHUB_REPOS) == -1);
  // Nothing but a user name gets into the URL.
  CHECK(github_url(url, sizeof(url), "", GITHUB_REPOS) == -1);
  CHECK(github_url(url, sizeof(url), "a/b", GITHUB_REPOS) == -1);
  CHECK(github_url(url, sizeof(url), "me+is:private", GITHUB_ISSUES) == -1);
  CHECK(github_url(url, sizeof(url), "a-name-that-is-longer-than-github-allows-x", GITHUB_REPOS) == -1);

  CHECK(http_date("Thu, 01 Jan 1970 00:00:00 GMT") == 0);
  CHECK(http_date("Wed, 23 Dec 2026 23:23:28 GMT") == 1798068208);
  CHECK(http_date("Tue, 29 Feb 2028 12:00:00 GMT") == 1835438400);
  CHECK(http_date("yesterday") == 0 && http_date("") == 0);
  CHECK(http_date("Wed, 23 Foo 2026 23:23:28 GMT") == 0);
}

static void test_draw(const char *pbm_path) {
  const char *repos = load("github_repos.json"), *issues = load("github_issues.json");
  time_t now = http_date("Wed, 23 Dec 2026 23:23:28 GMT");
  CHECK(give(GITHUB_REPOS, repos, 512) && give(GITHUB_ISSUES, issues, 512));
  github_draw("gjyoung1974", now, frame);
  CHECK(black(frame, 2, 2) && ink(frame, 0, 0, EPD_WIDTH, 44) < EPD_WIDTH * 44); // title bar with text
  // Five issues and seven repositories, a row each, with something at both ends.
  for (int i = 0; i < 5; i++) CHECK(ink(frame, 0, 86 + 28 * i, 200, 22) > 100 && ink(frame, 680, 86 + 28 * i, 120, 22) > 50);
  CHECK(ink(frame, 0, 86 + 28 * 5, EPD_WIDTH, 28) == 0);
  for (int i = 0; i < 7; i++) CHECK(ink(frame, 0, 294 + 26 * i, 200, 22) > 100 && ink(frame, 680, 294 + 26 * i, 120, 22) > 50);
  if (pbm_path) {
    FILE *f = fopen(pbm_path, "wb");
    if (!f) {
      perror(pbm_path);
      exit(1);
    }
    fprintf(f, "P4\n%d %d\n", EPD_WIDTH, EPD_HEIGHT);
    for (size_t i = 0; i < GFX_FRAME_SIZE; i++) fputc(~frame[i] & 0xff, f); // PBM: 1 = black
    fclose(f);
  }

  // The same whatever the size of the pieces the answers arrive in.
  CHECK(give(GITHUB_REPOS, repos, 1) && give(GITHUB_ISSUES, issues, 3333));
  github_draw("gjyoung1974", now, other);
  CHECK(!memcmp(frame, other, sizeof(frame)));
  // Ages change with the time; without a clock they are dates.
  github_draw("gjyoung1974", now + 7200, other);
  CHECK(memcmp(frame, other, sizeof(frame)));
  github_draw("gjyoung1974", 0, other);
  CHECK(memcmp(frame, other, sizeof(frame)) && ink(other, 680, 86, 120, 22) > 50);
}

static void test_answers(void) {
  // GitHub's errors are passed on; a cut answer is refused.
  CHECK(!give(GITHUB_REPOS, "{\"message\":\"API rate limit exceeded for 203.0.113.7.\",\"documentation_url\":\"x\"}", 9));
  CHECK(!strcmp(err, "GitHub: API rate limit exceeded for 203.0.113.7."));
  CHECK(!give(GITHUB_ISSUES, "{\"total_count\":2,\"items\":[{\"title\":\"a\"", 9) && strstr(err, "not JSON"));
  CHECK(!give(GITHUB_REPOS, "", 9));

  // Nothing to show is still a screen.
  CHECK(give(GITHUB_REPOS, "[]", 9) && give(GITHUB_ISSUES, "{\"total_count\":0,\"incomplete_results\":false,\"items\":[]}", 9));
  github_draw("nobody", 0, frame);
  CHECK(ink(frame, 0, 86, EPD_WIDTH, 22) > 100 && ink(frame, 0, 294, EPD_WIDTH, 22) > 100);

  // More rows than fit, odd values and long text leave gaps, not crashes.
  static char many[60000];
  size_t n = (size_t)snprintf(many, sizeof(many), "[");
  for (int i = 0; i < 40; i++) {
    n += (size_t)snprintf(many + n, sizeof(many) - n,
                          "%s{\"name\":\"a-very-long-repository-name-that-goes-on-and-on-%d\",\"description\":null,"
                          "\"language\":7,\"open_issues_count\":\"many\",\"pushed_at\":\"soon\",\"stargazers_count\":1e99}",
                          i ? "," : "", i);
  }
  snprintf(many + n, sizeof(many) - n, "]");
  CHECK(give(GITHUB_REPOS, many, 100));
  n = (size_t)snprintf(many, sizeof(many), "{\"total_count\":-5,\"items\":[");
  for (int i = 0; i < 40; i++) {
    n += (size_t)snprintf(many + n, sizeof(many) - n,
                          "%s{\"repository_url\":\"no slashes\",\"number\":2147483647,\"comments\":999999,"
                          "\"title\":\"\\u4e2d\\u6587 %0300d\",\"updated_at\":\"9999-99-99T99:99:99Z\",\"pull_request\":{\"url\":\"u\"}}",
                          i ? "," : "", i);
  }
  snprintf(many + n, sizeof(many) - n, "]}");
  CHECK(give(GITHUB_ISSUES, many, 100));
  github_draw("x", 1798068208, frame);
  github_draw("", 0, frame);
}

int main(int argc, char **argv) {
  test_jscan();
  test_url_and_dates();
  test_draw(argc > 1 ? argv[1] : NULL);
  test_answers();
  printf(failures ? "%d FAILED\n" : "all tests passed\n", failures);
  return failures != 0;
}
