// Host tests for main/term.c. Run with `make test`.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "term.h"

static int failures;

#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      failures++; \
    } \
  } while (0)

static void send(const char *s) { term_write((const uint8_t *)s, strlen(s)); }

// The text of a row, without trailing spaces.
static const char *row_text(int row) {
  static char buf[TERM_COLS + 1];
  int len = 0;
  for (int c = 0; c < TERM_COLS; c++) {
    buf[c] = (char)term_char_at(row, c);
    if (buf[c] != ' ') len = c + 1;
  }
  buf[len] = 0;
  return buf;
}

static void check_cursor(int line, int row, int col) {
  int r, c;
  term_cursor(&r, &c);
  if (r != row || c != col) {
    printf("FAIL %s:%d: cursor at %d,%d, expected %d,%d\n", __FILE__, line, r, c, row, col);
    failures++;
  }
}
#define CHECK_CURSOR(row, col) check_cursor(__LINE__, row, col)

static uint8_t fb[TERM_FB_SIZE];

static int ink_in_cell(int row, int col) {
  int n = 0;
  for (int y = row * FONT_H; y < (row + 1) * FONT_H; y++)
    for (int x = col * FONT_W; x < (col + 1) * FONT_W; x++)
      n += !(fb[y * (EPD_WIDTH / 8) + x / 8] & (0x80 >> (x % 8)));
  return n;
}

static void test_text(void) {
  term_init();
  send("hello\nworld\r\n!");
  CHECK(!strcmp(row_text(0), "hello"));
  CHECK(!strcmp(row_text(1), "world")); // a bare line feed returns to column 0
  CHECK(!strcmp(row_text(2), "!"));
  CHECK_CURSOR(2, 1);

  send("\rab\bc\tx");
  CHECK(!strcmp(row_text(2), "ac      x"));

  send("\f");
  CHECK(!strcmp(row_text(0), ""));
  CHECK_CURSOR(0, 0);
}

static void test_wrap_and_scroll(void) {
  term_init();
  for (int i = 0; i < TERM_COLS; i++) send("x");
  CHECK_CURSOR(0, TERM_COLS - 1); // the wrap waits for the next character
  send("y");
  CHECK_CURSOR(1, 1);
  CHECK(term_char_at(1, 0) == 'y');

  term_init();
  for (int i = 0; i < TERM_COLS; i++) send("x");
  send("\n"); // must not leave an empty line
  CHECK_CURSOR(1, 0);

  term_init();
  char line[32];
  for (int i = 0; i < TERM_ROWS + 2; i++) {
    snprintf(line, sizeof(line), "%sline %d", i ? "\n" : "", i);
    send(line);
  }
  CHECK(!strcmp(row_text(0), "line 2"));
  snprintf(line, sizeof(line), "line %d", TERM_ROWS + 1);
  CHECK(!strcmp(row_text(TERM_ROWS - 1), line));
  CHECK_CURSOR(TERM_ROWS - 1, (int)strlen(line));
}

static void test_escapes(void) {
  term_init();
  send("\x1b[5;10Hx");
  CHECK(term_char_at(4, 9) == 'x');
  send("\x1b[Hab\x1b[2Cc\x1b[1Bd\x1b[3De\x1b[Af");
  CHECK(!strcmp(row_text(0), "ab  f")); // f overwrote c
  CHECK(!strcmp(row_text(1), "   e d"));
  send("\x1b[999;999H");
  CHECK_CURSOR(TERM_ROWS - 1, TERM_COLS - 1);

  term_init();
  send("abcdef\x1b[4G\x1b[K");
  CHECK(!strcmp(row_text(0), "abc"));
  send("\x1b[1K");
  CHECK(!strcmp(row_text(0), ""));
  send("\x1b[2;1Hsecond\x1b[3;1Hthird\x1b[2;4H\x1b[J");
  CHECK(!strcmp(row_text(1), "sec"));
  CHECK(!strcmp(row_text(2), ""));
  send("\x1b[2J");
  CHECK(!strcmp(row_text(1), ""));

  // colours, titles, charset selection and private modes leave no trace
  term_init();
  send("\x1b[1;38;5;196;48;2;1;2;3mred\x1b[0m \x1b]0;title\x07ok\x1b(B\x1b[?2004h\x1b]8;;x\x1b\\!");
  CHECK(!strcmp(row_text(0), "red ok!"));

  send("\x1b[s\x1b[10;10H\x1b[u+");
  CHECK(!strcmp(row_text(0), "red ok!+"));
  send("\x1b" "c");
  CHECK(!strcmp(row_text(0), ""));
  CHECK_CURSOR(0, 0);
}

static void test_utf8(void) {
  term_init();
  send("caf\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80 \xff.");
  CHECK(!strcmp(row_text(0), "caf\xe9 ? ? ?.")); // Latin-1 is kept, the rest is '?'
  // a character split across two writes
  term_write((const uint8_t *)"\xc3", 1);
  term_write((const uint8_t *)"\xbc", 1);
  CHECK(term_char_at(0, 11) == 0xfc);
}

static void test_render(void) {
  term_init();
  CHECK(term_render(fb) & TERM_CLEARED);
  CHECK(ink_in_cell(0, 0) == 2 * FONT_W); // only the cursor bar
  CHECK(ink_in_cell(0, 1) == 0);

  send("A\x1b[7m \x1b[0m\x1b[?25l");
  CHECK(!(term_render(fb) & TERM_CLEARED));
  CHECK(ink_in_cell(0, 0) > 10 && ink_in_cell(0, 0) < FONT_W * FONT_H / 2);
  CHECK(ink_in_cell(0, 1) == FONT_W * FONT_H); // reverse video space
  CHECK(ink_in_cell(0, 2) == 0); // cursor hidden

  // the last column and row stay inside the frame buffer (ASan checks the rest)
  send("\x1b[?25h\x1b[999;999H\x1b[7m#");
  term_render(fb);
  CHECK(ink_in_cell(TERM_ROWS - 1, TERM_COLS - 1) > FONT_W * FONT_H / 2);
  CHECK(ink_in_cell(TERM_ROWS - 1, TERM_COLS - 2) == 0);

  send("\x1b[2J");
  CHECK(term_render(fb) & TERM_CLEARED);
}

// A screen to look at: written as a PBM image.
static void write_demo(const char *path) {
  term_init();
  send("TRMNL serial terminal ready.\n");
  send("$ echo 'hello from /dev/ttyACM0' > /dev/ttyACM0\nhello from /dev/ttyACM0\n\n");
  send("0123456789012345678901234567890123456789012345678901234567890123456789012345678\n");
  send("The quick brown fox jumps over the lazy dog. THE QUICK BROWN FOX {[(<>)]} ~!@#$%^&*\n");
  send("\x1b[1mbold\x1b[0m \x1b[4munderline\x1b[0m \x1b[7m reverse \x1b[0m  "
       "caf\xc3\xa9 na\xc3\xafve \xc2\xb1" "5\xc2\xb0 \xc2\xbd \xc3\x9f\n");
  send("\x1b[24;1Hlast line\x1b[10;1H$ ");
  term_render(fb);
  FILE *f = fopen(path, "wb");
  if (!f) {
    perror(path);
    exit(1);
  }
  fprintf(f, "P4\n%d %d\n", EPD_WIDTH, EPD_HEIGHT);
  for (size_t i = 0; i < sizeof(fb); i++) fputc(~fb[i] & 0xff, f); // PBM: 1 = black
  fclose(f);
}

int main(int argc, char **argv) {
  test_text();
  test_wrap_and_scroll();
  test_escapes();
  test_utf8();
  test_render();
  if (argc > 1) write_demo(argv[1]);
  printf(failures ? "%d FAILED\n" : "all tests passed\n", failures);
  return failures != 0;
}
