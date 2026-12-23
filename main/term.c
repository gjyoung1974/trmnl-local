#include "term.h"

#include <string.h>

enum { ATTR_REVERSE = 1, ATTR_BOLD = 2, ATTR_UNDERLINE = 4 };

enum {
  ST_TEXT,
  ST_ESC, // after ESC
  ST_CSI, // after ESC [
  ST_STRING, // inside an OSC/DCS/... string, which ends with BEL or ESC backslash
  ST_STRING_ESC,
  ST_SKIP, // swallow one more byte (ESC ( B and friends)
};

#define MAX_PARAMS 8

static struct {
  uint8_t ch[TERM_ROWS][TERM_COLS];
  uint8_t attr[TERM_ROWS][TERM_COLS];
  int row, col;
  bool wrap; // the last column was just written: the next character starts a new line
  uint8_t cur_attr;
  bool cursor_on;
  int saved_row, saved_col;

  int state;
  int params[MAX_PARAMS];
  int nparams;
  bool private_seq; // CSI ? ...
  uint32_t codepoint; // UTF-8 character being assembled
  int utf8_left;

  bool cleared;
} t;

static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// Blanks columns [from, to) of a row.
static void erase(int row, int from, int to) {
  memset(&t.ch[row][from], ' ', to - from);
  memset(&t.attr[row][from], 0, to - from);
}

static void erase_all(void) {
  for (int r = 0; r < TERM_ROWS; r++) erase(r, 0, TERM_COLS);
  t.cleared = true;
}

void term_init(void) {
  memset(&t, 0, sizeof(t));
  t.cursor_on = true;
  erase_all();
}

static void move_to(int row, int col) {
  t.row = clamp(row, 0, TERM_ROWS - 1);
  t.col = clamp(col, 0, TERM_COLS - 1);
  t.wrap = false;
}

static void line_feed(void) {
  if (t.row < TERM_ROWS - 1) {
    t.row++;
    return;
  }
  memmove(t.ch[0], t.ch[1], sizeof(t.ch[0]) * (TERM_ROWS - 1));
  memmove(t.attr[0], t.attr[1], sizeof(t.attr[0]) * (TERM_ROWS - 1));
  erase(TERM_ROWS - 1, 0, TERM_COLS);
}

static void put_char(uint32_t cp) {
  if (cp >= 0x80 && cp < 0xa0) return; // C1 controls
  if (cp < FONT_FIRST || cp > FONT_LAST) cp = '?';
  if (t.wrap) {
    t.col = 0;
    t.wrap = false;
    line_feed();
  }
  t.ch[t.row][t.col] = (uint8_t)cp;
  t.attr[t.row][t.col] = t.cur_attr;
  if (t.col == TERM_COLS - 1) {
    t.wrap = true;
  } else {
    t.col++;
  }
}

static void control(uint8_t c) {
  switch (c) {
  case '\n':
  case '\v':
    t.col = 0;
    t.wrap = false;
    line_feed();
    break;
  case '\r':
    move_to(t.row, 0);
    break;
  case '\b':
    move_to(t.row, t.col - 1);
    break;
  case '\t':
    move_to(t.row, (t.col / 8 + 1) * 8);
    break;
  case '\f': // form feed: clear the screen
    erase_all();
    move_to(0, 0);
    break;
  case 0x1b:
    t.state = ST_ESC;
    break;
  }
}

static void set_attributes(void) {
  if (t.nparams == 0) t.cur_attr = 0;
  for (int i = 0; i < t.nparams; i++) {
    switch (t.params[i]) {
    case 0:
      t.cur_attr = 0;
      break;
    case 1:
      t.cur_attr |= ATTR_BOLD;
      break;
    case 4:
      t.cur_attr |= ATTR_UNDERLINE;
      break;
    case 7:
      t.cur_attr |= ATTR_REVERSE;
      break;
    case 22:
      t.cur_attr &= ~ATTR_BOLD;
      break;
    case 24:
      t.cur_attr &= ~ATTR_UNDERLINE;
      break;
    case 27:
      t.cur_attr &= ~ATTR_REVERSE;
      break;
    case 38:
    case 48: // extended colour: skip its arguments (5;n or 2;r;g;b)
      if (i + 1 < t.nparams) i += t.params[i + 1] == 5 ? 2 : t.params[i + 1] == 2 ? 4 : 0;
      break;
    }
  }
}

static void csi(uint8_t final) {
  int p0 = t.nparams > 0 ? t.params[0] : 0;
  int p1 = t.nparams > 1 ? t.params[1] : 0;
  int n = p0 ? p0 : 1; // a count, which defaults to 1

  if (t.private_seq) {
    if ((final == 'h' || final == 'l') && p0 == 25) t.cursor_on = final == 'h';
    return;
  }
  switch (final) {
  case 'A':
    move_to(t.row - n, t.col);
    break;
  case 'B':
    move_to(t.row + n, t.col);
    break;
  case 'C':
    move_to(t.row, t.col + n);
    break;
  case 'D':
    move_to(t.row, t.col - n);
    break;
  case 'E':
    move_to(t.row + n, 0);
    break;
  case 'F':
    move_to(t.row - n, 0);
    break;
  case 'G':
    move_to(t.row, n - 1);
    break;
  case 'd':
    move_to(n - 1, t.col);
    break;
  case 'H':
  case 'f':
    move_to(n - 1, (p1 ? p1 : 1) - 1);
    break;
  case 'J': // erase in display
    if (p0 == 0) {
      erase(t.row, t.col, TERM_COLS);
      for (int r = t.row + 1; r < TERM_ROWS; r++) erase(r, 0, TERM_COLS);
    } else if (p0 == 1) {
      for (int r = 0; r < t.row; r++) erase(r, 0, TERM_COLS);
      erase(t.row, 0, t.col + 1);
    } else {
      erase_all();
    }
    break;
  case 'K': // erase in line
    if (p0 == 0) {
      erase(t.row, t.col, TERM_COLS);
    } else if (p0 == 1) {
      erase(t.row, 0, t.col + 1);
    } else {
      erase(t.row, 0, TERM_COLS);
    }
    break;
  case 'm':
    set_attributes();
    break;
  case 's':
    t.saved_row = t.row;
    t.saved_col = t.col;
    break;
  case 'u':
    move_to(t.saved_row, t.saved_col);
    break;
  }
}

static void feed(uint8_t c) {
  switch (t.state) {
  case ST_ESC:
    t.state = ST_TEXT;
    if (c == '[') {
      t.state = ST_CSI;
      t.nparams = 0;
      t.private_seq = false;
      memset(t.params, 0, sizeof(t.params));
    } else if (c == ']' || c == 'P' || c == 'X' || c == '^' || c == '_') {
      t.state = ST_STRING;
    } else if (c >= 0x20 && c <= 0x2f) {
      t.state = ST_SKIP;
    } else if (c == 'c') {
      term_init();
    } else if (c == '7') {
      t.saved_row = t.row;
      t.saved_col = t.col;
    } else if (c == '8') {
      move_to(t.saved_row, t.saved_col);
    }
    return;
  case ST_CSI:
    if (c >= '0' && c <= '9') {
      if (t.nparams == 0) t.nparams = 1;
      int *p = &t.params[t.nparams - 1];
      if (*p < 10000) *p = *p * 10 + (c - '0');
    } else if (c == ';') {
      if (t.nparams == 0) t.nparams = 1;
      if (t.nparams < MAX_PARAMS) t.nparams++;
    } else if (c >= 0x3c && c <= 0x3f) { // < = > ?
      t.private_seq = true;
    } else if (c >= 0x40 && c <= 0x7e) {
      t.state = ST_TEXT;
      csi(c);
    } else if (c < 0x20) {
      control(c);
    }
    return;
  case ST_STRING:
    if (c == 0x07) t.state = ST_TEXT;
    if (c == 0x1b) t.state = ST_STRING_ESC;
    return;
  case ST_STRING_ESC:
  case ST_SKIP:
    t.state = ST_TEXT;
    return;
  }

  // ST_TEXT
  if (c < 0x80) {
    t.utf8_left = 0;
    if (c < 0x20) {
      control(c);
    } else if (c != 0x7f) {
      put_char(c);
    }
  } else if (c < 0xc0) { // UTF-8 continuation byte
    if (t.utf8_left == 0) {
      put_char('?');
    } else {
      t.codepoint = t.codepoint << 6 | (c & 0x3f);
      if (--t.utf8_left == 0) put_char(t.codepoint);
    }
  } else if (c < 0xf8) { // UTF-8 lead byte of a 2, 3 or 4 byte character
    t.utf8_left = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
    t.codepoint = c & (0x3f >> t.utf8_left);
  } else {
    put_char('?');
  }
}

void term_write(const uint8_t *data, size_t len) {
  for (size_t i = 0; i < len; i++) feed(data[i]);
}

unsigned term_render(uint8_t *fb) {
  const int stride = EPD_WIDTH / 8;
  const int x0 = (EPD_WIDTH - TERM_COLS * FONT_W) / 2;
  const int y0 = (EPD_HEIGHT - TERM_ROWS * FONT_H) / 2;
  const uint16_t cell_mask = (uint16_t)(0xffff << (16 - FONT_W));

  memset(fb, 0xff, TERM_FB_SIZE);
  for (int r = 0; r < TERM_ROWS; r++) {
    for (int c = 0; c < TERM_COLS; c++) {
      uint8_t attr = t.attr[r][c];
      bool cursor = t.cursor_on && r == t.row && c == t.col;
      if (t.ch[r][c] == ' ' && !attr && !cursor) continue;

      const uint16_t *glyph = font_glyphs[t.ch[r][c] - FONT_FIRST];
      int x = x0 + c * FONT_W;
      uint8_t *p = fb + (y0 + r * FONT_H) * stride + x / 8;
      for (int y = 0; y < FONT_H; y++, p += stride) {
        uint16_t bits = glyph[y];
        if (attr & ATTR_BOLD) bits |= bits >> 1;
        if ((attr & ATTR_UNDERLINE) && y == FONT_H - 2) bits = 0xffff;
        if (attr & ATTR_REVERSE) bits = ~bits;
        if (cursor && y >= FONT_H - 2) bits = ~bits; // a bar under the character
        bits &= cell_mask;
        if (!bits) continue;
        // The 16 bit row lands somewhere in 3 bytes; ink is a 0 bit.
        uint32_t v = (uint32_t)bits << (8 - x % 8);
        p[0] &= ~(v >> 16);
        p[1] &= ~(v >> 8);
        if (v & 0xff) p[2] &= ~v;
      }
    }
  }

  unsigned flags = t.cleared ? TERM_CLEARED : 0;
  t.cleared = false;
  return flags;
}

uint8_t term_char_at(int row, int col) { return t.ch[row][col]; }

void term_cursor(int *row, int *col) {
  *row = t.row;
  *col = t.col;
}
