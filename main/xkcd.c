#include "xkcd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "gfx.h"
#include "jscan.h"

static struct {
  int number;
  char title[96];
  char alt[JSCAN_VALUE];
  char picture[160];
  int day, month, year;
} comic;

#define scan jscan_shared // one answer is read at a time

static void on_value(void *ctx, const char *path, const char *value, bool is_string) {
  (void)ctx;
  if (!strcmp(path, "num") && !is_string) comic.number = atoi(value);
  else if (!strcmp(path, "title") && is_string) snprintf(comic.title, sizeof(comic.title), "%s", value);
  else if (!strcmp(path, "alt") && is_string) snprintf(comic.alt, sizeof(comic.alt), "%s", value);
  else if (!strcmp(path, "img") && is_string && strlen(value) < sizeof(comic.picture)) strcpy(comic.picture, value);
  else if (!strcmp(path, "day")) comic.day = atoi(value);
  else if (!strcmp(path, "month")) comic.month = atoi(value);
  else if (!strcmp(path, "year")) comic.year = atoi(value);
}

void xkcd_begin(void) {
  memset(&comic, 0, sizeof(comic));
  jscan_init(&scan, on_value, NULL);
}

void xkcd_feed(const char *data, size_t len) { jscan_feed(&scan, data, len); }

bool xkcd_end(char *err, size_t err_size) {
  if (!jscan_complete(&scan)) {
    snprintf(err, err_size, "answer is not JSON (cut short?)");
  } else if (comic.number <= 0 || !comic.title[0]) {
    snprintf(err, err_size, "no comic in the answer");
  } else if (strncmp(comic.picture, "https://imgs.xkcd.com/", 22) != 0) {
    snprintf(err, err_size, "no picture in the answer");
  } else {
    return true;
  }
  comic.number = 0;
  return false;
}

int xkcd_number(void) { return comic.number; }

const char *xkcd_picture_url(void) { return comic.picture; }

// ---- drawing ----------------------------------------------------------------

enum { TITLE = 44, MARGIN = 6, LINE = 22, SIDE = 236 };

// Text in a box, broken at spaces; what does not fit ends in "...".
static void words(const gfx_font_t *font, int x, int y, int width, int lines, int line_height, const char *text) {
  char line[JSCAN_VALUE];
  while (*text && lines-- > 0) {
    snprintf(line, sizeof(line), "%s", text);
    size_t taken = strlen(line);
    while (lines > 0 && gfx_text_width(font, line) > width) {
      char *space = strrchr(line, ' ');
      if (!space) break; // one long word: cut by gfx_text_fit
      *space = '\0';
      taken = (size_t)(space - line) + 1;
    }
    gfx_text_fit(font, x, y, width, GFX_BLACK, line);
    text += taken;
    y += line_height;
  }
}

static void title_bar(void) {
  static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  char text[160];
  gfx_rect(0, 0, EPD_WIDTH, TITLE, GFX_BLACK);
  int right = EPD_WIDTH - 14;
  if (comic.month >= 1 && comic.month <= 12 && comic.day > 0) {
    snprintf(text, sizeof(text), "%d %s %d", comic.day, months[comic.month - 1], comic.year);
    right -= gfx_text(&font_bold, right, 11, GFX_RIGHT, GFX_WHITE, text) + 16;
  }
  snprintf(text, sizeof(text), "xkcd %d: %s", comic.number, comic.title);
  gfx_text_fit(&font_title, 14, 5, right - 14, GFX_WHITE, text);
}

// The picture on the screen: scaled by a whole number, or down to fit.
typedef struct {
  int width, height;   // of the picture
  int left, top;       // where it goes
  int out_width, out_height;
  int times;           // each pixel is times x times on screen; 0: scaled down
  uint32_t *sums;      // scaled down: the grey of each screen pixel of the row being gathered
  int rows, out_y;     // how many picture rows are in sums, and for which screen row
} view_t;

// The largest size at which a picture fits a box.
static void fit(view_t *v, int box_width, int box_height) {
  for (v->times = 3; v->times >= 1; v->times--) {
    if (v->width * v->times <= box_width && v->height * v->times <= box_height) break;
  }
  if (v->times > 0) {
    v->out_width = v->width * v->times;
    v->out_height = v->height * v->times;
    return;
  }
  v->out_width = box_width;
  v->out_height = (int)((int64_t)v->height * box_width / v->width);
  if (v->out_height > box_height) {
    v->out_height = box_height;
    v->out_width = (int)((int64_t)v->width * box_height / v->height);
  }
  if (v->out_width < 1) v->out_width = 1;
  if (v->out_height < 1) v->out_height = 1;
}

static bool on_size(void *ctx, int width, int height) {
  view_t *v = ctx;
  v->width = width;
  v->height = height;
  int full_width = EPD_WIDTH - 2 * MARGIN, full_height = EPD_HEIGHT - TITLE - 2 * MARGIN;
  bool beside = false;
  if (!comic.alt[0]) {
    fit(v, full_width, full_height);
  } else {
    // The title text goes under the picture or beside it: where the picture gets larger.
    view_t under = *v, side = *v;
    fit(&under, full_width, full_height - 2 * LINE - 2);
    fit(&side, full_width - SIDE, full_height);
    beside = (int64_t)side.out_width * side.out_height > (int64_t)under.out_width * under.out_height;
    *v = beside ? side : under;
  }
  if (v->out_width * 5 < width) return false; // nothing could be made out

  title_bar();
  if (beside) {
    int room = full_width - SIDE;
    v->left = MARGIN + (room - v->out_width) / 2;
    v->top = TITLE + MARGIN + (full_height - v->out_height) / 2;
    words(&font_text, EPD_WIDTH - MARGIN - SIDE + 12, TITLE + MARGIN + 4, SIDE - 12, (full_height - 8) / LINE, LINE, comic.alt);
  } else {
    int room = comic.alt[0] ? full_height - 2 * LINE - 2 : full_height;
    v->left = MARGIN + (full_width - v->out_width) / 2;
    v->top = TITLE + MARGIN + (room - v->out_height) / 2;
    if (comic.alt[0]) words(&font_text, 14, EPD_HEIGHT - MARGIN - 2 * LINE, EPD_WIDTH - 28, 2, LINE, comic.alt);
  }
  v->rows = 0;
  v->out_y = 0;
  if (v->times == 0) memset(v->sums, 0, sizeof(uint32_t) * (size_t)v->out_width);
  return true;
}

// Line drawings: a pixel is black if it is at all dark. Scaled down, thin
// lines are grey by then, so the bar is lower still.
enum { DARK = 150, DARK_SMALL = 205 };

// The first picture column that lands on screen column x.
static int column_start(const view_t *v, int x) {
  return (int)(((int64_t)x * v->width + v->out_width - 1) / v->out_width);
}

static void flush(view_t *v) {
  for (int x = 0; x < v->out_width; x++) {
    int count = (column_start(v, x + 1) - column_start(v, x)) * v->rows;
    if (count > 0 && v->sums[x] / (uint32_t)count < DARK_SMALL) gfx_rect(v->left + x, v->top + v->out_y, 1, 1, GFX_BLACK);
    v->sums[x] = 0;
  }
  v->rows = 0;
}

static void on_row(void *ctx, int y, const uint8_t *grey) {
  view_t *v = ctx;
  if (v->times > 0) {
    for (int x = 0; x < v->width; x++) {
      if (grey[x] < DARK) gfx_rect(v->left + x * v->times, v->top + y * v->times, v->times, v->times, GFX_BLACK);
    }
    return;
  }
  int out_y = (int)((int64_t)y * v->out_height / v->height);
  if (out_y != v->out_y) {
    flush(v);
    v->out_y = out_y;
  }
  for (int x = 0; x < v->width; x++) v->sums[(int64_t)x * v->out_width / v->width] += grey[x];
  v->rows++;
  if (y == v->height - 1) flush(v);
}

bool xkcd_draw(png_read_t read, void *read_ctx, uint8_t *frame, void *work, size_t work_size, char *err, size_t err_size) {
  gfx_begin(frame);
  bool shown = false;
  // The end of the work area is for the scaling, the rest for the decoder.
  size_t sums_size = sizeof(uint32_t) * EPD_WIDTH;
  size_t skip = (size_t)(-(uintptr_t)work & (sizeof(uint32_t) - 1));
  if (!read) {
    snprintf(err, err_size, "the picture was not fetched");
  } else if (work_size < skip + sums_size) {
    snprintf(err, err_size, "no memory for the picture");
  } else {
    view_t view = {.sums = (uint32_t *)((uint8_t *)work + skip)};
    png_sink_t sink = {on_size, on_row, &view};
    shown = png_decode(read, read_ctx, &sink, (uint8_t *)work + skip + sums_size, work_size - skip - sums_size, err, err_size);
  }
  if (shown) return true;

  // In words: the title text is half the comic anyway.
  gfx_begin(frame);
  title_bar();
  words(&font_title, 40, TITLE + 40, EPD_WIDTH - 80, 8, 38, comic.alt);
  char note[160];
  snprintf(note, sizeof(note), "(The picture is not shown: %s.)", err);
  gfx_text_fit(&font_text, 40, EPD_HEIGHT - 40, EPD_WIDTH - 80, GFX_BLACK, note);
  return false;
}
