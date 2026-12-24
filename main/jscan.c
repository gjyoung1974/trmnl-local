#include "jscan.h"

#include <stdio.h>
#include <string.h>

jscan_t jscan_shared;

void jscan_init(jscan_t *j, jscan_fn fn, void *ctx) {
  memset(j, 0, sizeof(*j));
  j->fn = fn;
  j->ctx = ctx;
}

bool jscan_complete(const jscan_t *j) {
  return j->started && !j->failed && j->depth == 0 && j->state == JSCAN_BETWEEN;
}

// Sets the path to that of the member or element about to be read.
static void set_path(jscan_t *j, const char *key) {
  if (j->depth == 0) return;
  size_t base = j->level[j->depth - 1].base;
  if (j->level[j->depth - 1].array) {
    snprintf(j->path + base, sizeof(j->path) - base, "[%d]", j->level[j->depth - 1].index);
  } else {
    snprintf(j->path + base, sizeof(j->path) - base, "%s%s", base ? "." : "", key);
  }
}

static void add(jscan_t *j, char c) {
  if (j->text_len < sizeof(j->text)) j->text[j->text_len] = c; // the last byte only shows where a cut falls
  j->text_len++; // counts on past the end, so that a cut can be seen
}

static void add_code(jscan_t *j, unsigned code) {
  if (code < 0x80) {
    add(j, (char)code);
  } else if (code < 0x800) {
    add(j, (char)(0xc0 | code >> 6));
    add(j, (char)(0x80 | (code & 0x3f)));
  } else if (code >= 0xd800 && code < 0xe000) {
    if (code < 0xdc00) add(j, '?'); // one '?' for a surrogate pair: nothing here draws those
  } else {
    add(j, (char)(0xe0 | code >> 12));
    add(j, (char)(0x80 | ((code >> 6) & 0x3f)));
    add(j, (char)(0x80 | (code & 0x3f)));
  }
}

// Ends the text being collected, cutting an overlong one at a whole character.
static void finish_text(jscan_t *j) {
  size_t len = j->text_len;
  if (len > sizeof(j->text) - 1) {
    len = sizeof(j->text) - 1;
    while (len > 0 && ((unsigned char)j->text[len] & 0xc0) == 0x80) len--;
  }
  j->text[len] = '\0';
  j->text_len = 0;
}

static void value_done(jscan_t *j, bool is_string) {
  finish_text(j);
  j->started = true;
  j->had_value = true;
  if (j->fn) j->fn(j->ctx, j->path, j->text, is_string);
}

static void open(jscan_t *j, bool array) {
  if (j->depth == JSCAN_DEPTH) {
    j->failed = true;
    return;
  }
  j->started = true;
  j->level[j->depth].array = array;
  j->level[j->depth].index = 0;
  size_t base = strlen(j->path);
  j->level[j->depth].base = (uint8_t)base;
  j->depth++;
  j->want_key = !array;
  j->had_value = false;
  if (array) set_path(j, NULL);
}

static void close(jscan_t *j, bool array) {
  if (j->depth == 0 || j->level[j->depth - 1].array != array) {
    j->failed = true;
    return;
  }
  j->depth--;
  j->path[j->level[j->depth].base] = '\0';
  j->want_key = false;
  j->had_value = true;
}

static void between(jscan_t *j, char c) {
  switch (c) {
  case ' ':
  case '\t':
  case '\r':
  case '\n':
  case ':':
    break;
  case '{':
    open(j, false);
    break;
  case '[':
    open(j, true);
    break;
  case '}':
    close(j, false);
    break;
  case ']':
    close(j, true);
    break;
  case ',':
    if (j->depth == 0 || !j->had_value) {
      j->failed = true;
    } else if (j->level[j->depth - 1].array) {
      j->level[j->depth - 1].index++;
      set_path(j, NULL);
    } else {
      j->want_key = true;
    }
    j->had_value = false;
    break;
  case '"':
    j->state = JSCAN_STRING;
    j->is_key = j->want_key;
    break;
  default:
    if ((c >= '0' && c <= '9') || c == '-' || (c >= 'a' && c <= 'z')) {
      j->state = JSCAN_LITERAL;
      add(j, c);
    } else {
      j->failed = true;
    }
  }
}

static void feed(jscan_t *j, char c) {
  switch (j->state) {
  case JSCAN_BETWEEN:
    between(j, c);
    break;
  case JSCAN_STRING:
    if (c == '\\') {
      j->state = JSCAN_ESCAPE;
    } else if (c == '"') {
      j->state = JSCAN_BETWEEN;
      if (j->is_key) {
        finish_text(j);
        set_path(j, j->text);
        j->want_key = false;
      } else {
        value_done(j, true);
      }
    } else {
      add(j, c);
    }
    break;
  case JSCAN_ESCAPE:
    j->state = JSCAN_STRING;
    if (c == 'u') {
      j->state = JSCAN_UNICODE;
      j->unicode = j->unicode_digits = 0;
    } else {
      add(j, c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' ? '\b' : c == 'f' ? '\f' : c);
    }
    break;
  case JSCAN_UNICODE: {
    int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (digit < 0) {
      j->failed = true;
    } else {
      j->unicode = j->unicode << 4 | (unsigned)digit;
      if (++j->unicode_digits == 4) {
        add_code(j, j->unicode);
        j->state = JSCAN_STRING;
      }
    }
    break;
  }
  case JSCAN_LITERAL:
    if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '.' || c == '-' || c == '+' || c == 'E') {
      add(j, c);
    } else {
      j->state = JSCAN_BETWEEN;
      value_done(j, false);
      between(j, c);
    }
    break;
  }
}

void jscan_feed(jscan_t *j, const char *data, size_t len) {
  for (size_t i = 0; i < len && !j->failed; i++) feed(j, data[i]);
}
