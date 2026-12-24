#include "gfx.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *fb;
static int clip_left, clip_top, clip_right = EPD_WIDTH, clip_bottom = EPD_HEIGHT; // right and bottom: just outside

void gfx_clip(int x, int y, int width, int height) {
  clip_left = x < 0 ? 0 : x;
  clip_top = y < 0 ? 0 : y;
  clip_right = x + width > EPD_WIDTH ? EPD_WIDTH : x + width;
  clip_bottom = y + height > EPD_HEIGHT ? EPD_HEIGHT : y + height;
}

void gfx_unclip(void) { gfx_clip(0, 0, EPD_WIDTH, EPD_HEIGHT); }

void gfx_begin(uint8_t *frame) {
  fb = frame;
  memset(fb, 0xff, GFX_FRAME_SIZE);
  gfx_unclip();
}

static void pixel(int x, int y, gfx_color_t color) {
  if (x < clip_left || x >= clip_right || y < clip_top || y >= clip_bottom) return;
  uint8_t mask = 0x80 >> (x & 7), *p = &fb[y * (EPD_WIDTH / 8) + (x >> 3)];
  bool black = color == GFX_BLACK || (color == GFX_GRAY && ((x ^ y) & 1)) ||
               (color == GFX_LIGHT && (y & 1) == 0 && ((x + (y & 2)) & 3) == 0);
  if (black) {
    *p &= ~mask;
  } else {
    *p |= mask;
  }
}

void gfx_rect(int x, int y, int width, int height, gfx_color_t color) {
  for (int row = y; row < y + height; row++) {
    for (int col = x; col < x + width; col++) pixel(col, row, color);
  }
}

void gfx_line(int x0, int y0, int x1, int y1, int thickness, gfx_color_t color) {
  // Bresenham, with a square pen.
  int dx = abs(x1 - x0), dy = -abs(y1 - y0);
  int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
  int err = dx + dy, half = (thickness - 1) / 2;
  for (int step = 0;; step++) {
    if (color == GFX_GRAY && thickness == 1) {
      // Dotted: every second pixel along the line, whatever its slope.
      if (step % 2 == 0) pixel(x0, y0, GFX_BLACK);
    } else {
      gfx_rect(x0 - half, y0 - half, thickness, thickness, color);
    }
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) {
      err += dy;
      x0 += sx;
    }
    if (e2 <= dx) {
      err += dx;
      y0 += sy;
    }
  }
}

void gfx_disc(int x, int y, int radius, gfx_color_t color) {
  for (int dy = -radius; dy <= radius; dy++) {
    for (int dx = -radius; dx <= radius; dx++) {
      // The + radius rounds the edge: a disc of radius 1 is a plus sign, not a dot.
      if (dx * dx + dy * dy <= radius * radius + radius) pixel(x + dx, y + dy, color);
    }
  }
}

static void blit(const uint8_t *bits, int width, int height, int x, int y, gfx_color_t color) {
  int stride = (width + 7) / 8;
  for (int row = 0; row < height; row++) {
    for (int col = 0; col < width; col++) {
      if (bits[row * stride + (col >> 3)] & (0x80 >> (col & 7))) pixel(x + col, y + row, color);
    }
  }
}

void gfx_image(const gfx_image_t *image, int x, int y, gfx_color_t color) {
  blit(image->bits, image->width, image->height, x, y, color);
}

// The next character of UTF-8 text; '?' for bytes that are not UTF-8.
static uint32_t next_code(const char **text) {
  const unsigned char *s = (const unsigned char *)*text;
  uint32_t code = *s++;
  int more = code < 0x80 ? 0 : code >= 0xf0 ? 3 : code >= 0xe0 ? 2 : code >= 0xc0 ? 1 : -1;
  if (more < 0) {
    code = '?';
  } else if (more > 0) {
    code &= 0x3f >> more;
    for (; more > 0; more--) {
      if ((*s & 0xc0) != 0x80) {
        code = '?';
        break;
      }
      code = code << 6 | (*s++ & 0x3f);
    }
  }
  *text = (const char *)s;
  return code;
}

static const gfx_glyph_t *find(const gfx_font_t *font, uint32_t code) {
  int low = 0, high = font->count - 1;
  while (low <= high) {
    int mid = (low + high) / 2;
    if (font->glyphs[mid].code == code) return &font->glyphs[mid];
    if (font->glyphs[mid].code < code) {
      low = mid + 1;
    } else {
      high = mid - 1;
    }
  }
  // Typographic punctuation the fonts lack, as its plain relative.
  uint32_t plain = code == 0x2018 || code == 0x2019   ? '\''
                   : code == 0x201c || code == 0x201d ? '"'
                   : code >= 0x2010 && code <= 0x2015 ? '-'
                   : code == 0x2026                   ? 0xb7 // an ellipsis: a middle dot
                                                      : '?';
  return code == '?' ? NULL : find(font, plain);
}

int gfx_text_width(const gfx_font_t *font, const char *text) {
  int width = 0;
  while (*text) {
    const gfx_glyph_t *g = find(font, next_code(&text));
    if (g) width += g->advance;
  }
  return width;
}

int gfx_text(const gfx_font_t *font, int x, int y, gfx_align_t align, gfx_color_t color, const char *text) {
  int width = gfx_text_width(font, text);
  if (align == GFX_CENTER) x -= width / 2;
  if (align == GFX_RIGHT) x -= width;
  while (*text) {
    const gfx_glyph_t *g = find(font, next_code(&text));
    if (!g) continue;
    blit(font->bits + g->offset, g->width, g->height, x + g->left, y + g->top, color);
    x += g->advance;
  }
  return width;
}

int gfx_text_fit(const gfx_font_t *font, int x, int y, int max_width, gfx_color_t color, const char *text) {
  if (gfx_text_width(font, text) <= max_width) return gfx_text(font, x, y, GFX_LEFT, color, text);

  char cut[256];
  int width = gfx_text_width(font, "...");
  size_t len = 0;
  for (const char *c = text; *c;) {
    const char *start = c;
    const gfx_glyph_t *g = find(font, next_code(&c));
    int advance = g ? g->advance : 0;
    if (width + advance > max_width || len + (size_t)(c - start) + 4 > sizeof(cut)) break;
    memcpy(cut + len, start, (size_t)(c - start));
    len += (size_t)(c - start);
    width += advance;
  }
  while (len > 0 && cut[len - 1] == ' ') len--;
  memcpy(cut + len, "...", 4);
  return gfx_text(font, x, y, GFX_LEFT, color, cut);
}
