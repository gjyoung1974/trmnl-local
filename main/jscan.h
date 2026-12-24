// A JSON reader for answers too large to hold in memory: feed it the text in
// pieces as it arrives, and it calls back for every string, number, true,
// false and null with the path to it. Plain C, no allocation.
//
//   {"total_count": 5, "items": [{"title": "x", "user": {"login": "me"}}]}
//
// gives  total_count = 5,  items[0].title = x,  items[0].user.login = me.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define JSCAN_DEPTH 12  // objects and arrays inside each other
#define JSCAN_PATH  96  // longer paths are cut
#define JSCAN_VALUE 512 // longer values are cut (at a whole UTF-8 character)

// `value` is the text of the value: a string without its quotes and with its
// escapes resolved, or the number, true, false or null as written.
typedef void (*jscan_fn)(void *ctx, const char *path, const char *value, bool is_string);

typedef struct {
  jscan_fn fn;
  void *ctx;
  bool failed;  // not JSON, or nested deeper than JSCAN_DEPTH
  bool started; // has seen the first value
  int depth;    // open objects and arrays
  struct {
    bool array;
    int index;    // of the current element, in an array
    uint8_t base; // length of the path of the object or array itself
  } level[JSCAN_DEPTH];
  enum { JSCAN_BETWEEN, JSCAN_STRING, JSCAN_ESCAPE, JSCAN_UNICODE, JSCAN_LITERAL } state;
  bool want_key;  // the next string is a member name
  bool is_key;    // the string being read is one
  bool had_value; // since the last comma or opening bracket
  unsigned unicode, unicode_digits;
  char path[JSCAN_PATH];
  char text[JSCAN_VALUE];
  size_t text_len;
} jscan_t;

void jscan_init(jscan_t *j, jscan_fn fn, void *ctx);
void jscan_feed(jscan_t *j, const char *data, size_t len);

// After the last piece: whether it was one complete JSON value.
bool jscan_complete(const jscan_t *j);

// A reader for all who read one answer at a time, as the screens do: it is
// too large to keep one each.
extern jscan_t jscan_shared;
