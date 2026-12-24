#include "png.h"

#include <setjmp.h>
#include <stdio.h>
#include <string.h>

#define WINDOW 32768 // how far back deflate may copy from

typedef struct {
  uint16_t count[16];   // codes of each length
  uint16_t symbol[288]; // symbols in order of their codes
} huffman_t;

typedef struct {
  png_read_t read;
  void *read_ctx;
  const png_sink_t *sink;
  jmp_buf done; // 1: the picture is complete; 2: failed, with the reason in `why`
  const char *why;

  // The file.
  uint8_t in[256];
  int in_len, in_at;
  uint32_t chunk_left; // of the IDAT chunk being read

  // The picture.
  int width, height, depth, color, channels;
  int pixel_bytes; // whole bytes per pixel, for the filters
  int row_bytes;
  uint8_t *row, *above, *grey;
  int at; // in the row: -1 before its filter byte
  int filter;
  int y;
  uint8_t palette[256]; // as grey, on white
  bool have_palette;

  // Deflate.
  uint32_t bits;
  int bit_count;
  uint32_t out; // bytes written
  huffman_t lengths, distances;
  uint8_t code_length[320];
  uint8_t window[WINDOW];
} png_t;

static void fail(png_t *p, const char *why) {
  p->why = why;
  longjmp(p->done, 2);
}

// ---- the file ---------------------------------------------------------------

static int file_byte(png_t *p) {
  if (p->in_at == p->in_len) {
    int n = p->read(p->read_ctx, p->in, sizeof(p->in));
    if (n <= 0) fail(p, n < 0 ? "connection lost while reading the picture" : "the picture is cut short");
    p->in_len = n;
    p->in_at = 0;
  }
  return p->in[p->in_at++];
}

static uint32_t file_u32(png_t *p) {
  uint32_t v = 0;
  for (int i = 0; i < 4; i++) v = v << 8 | (uint32_t)file_byte(p);
  return v;
}

static void file_skip(png_t *p, uint32_t n) {
  while (n-- > 0) file_byte(p);
}

// The next byte of the compressed picture, which is spread over IDAT chunks.
static int data_byte(png_t *p) {
  while (p->chunk_left == 0) {
    file_skip(p, 4); // the checksum of the chunk before
    p->chunk_left = file_u32(p);
    if (file_u32(p) != 0x49444154) fail(p, "the picture is cut short"); // "IDAT"
  }
  p->chunk_left--;
  return file_byte(p);
}

// ---- rows -------------------------------------------------------------------

static int paeth(int a, int b, int c) {
  int pa = b - c, pb = a - c, pc = pa + pb;
  if (pa < 0) pa = -pa;
  if (pb < 0) pb = -pb;
  if (pc < 0) pc = -pc;
  return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

static int on_white(int grey, int alpha) { return 255 - (255 - grey) * alpha / 255; }

static int luma(const uint8_t *rgb, int step) { return (rgb[0] * 77 + rgb[step] * 151 + rgb[2 * step] * 28) >> 8; }

// A row is complete: undoes its filter, and hands it on as grey.
static void row_done(png_t *p) {
  uint8_t *row = p->row, *above = p->above;
  int n = p->row_bytes, step = p->pixel_bytes;
  for (int i = 0; i < n; i++) {
    int a = i >= step ? row[i - step] : 0, b = above[i], c = i >= step ? above[i - step] : 0;
    int add = p->filter == 1 ? a : p->filter == 2 ? b : p->filter == 3 ? (a + b) / 2 : p->filter == 4 ? paeth(a, b, c) : 0;
    row[i] = (uint8_t)(row[i] + add);
  }

  int wide = p->depth == 16 ? 2 : 1; // bytes per sample: the first is the one that counts
  for (int x = 0; x < p->width; x++) {
    int grey;
    if (p->depth < 8) { // grey or palette, several pixels to the byte
      int shift = 8 - p->depth - (x * p->depth & 7);
      int value = row[x * p->depth >> 3] >> shift & ((1 << p->depth) - 1);
      grey = p->color == 3 ? p->palette[value] : value * 255 / ((1 << p->depth) - 1);
    } else {
      const uint8_t *s = row + x * p->channels * wide;
      grey = p->color == 3   ? p->palette[s[0]]
             : p->color == 0 ? s[0]
             : p->color == 4 ? on_white(s[0], s[wide])
             : p->color == 2 ? luma(s, wide)
                             : on_white(luma(s, wide), s[3 * wide]);
    }
    p->grey[x] = (uint8_t)grey;
  }
  p->sink->row(p->sink->ctx, p->y, p->grey);

  p->row = above;
  p->above = row;
  p->at = -1;
  if (++p->y == p->height) longjmp(p->done, 1);
}

static void put(png_t *p, int byte) {
  p->window[p->out++ & (WINDOW - 1)] = (uint8_t)byte;
  if (p->at < 0) {
    if (byte > 4) fail(p, "the picture is damaged");
    p->filter = byte;
    p->at = 0;
  } else {
    p->row[p->at++] = (uint8_t)byte;
    if (p->at == p->row_bytes) row_done(p);
  }
}

// ---- deflate (after Mark Adler's puff) --------------------------------------

static int get_bits(png_t *p, int need) {
  while (p->bit_count < need) {
    p->bits |= (uint32_t)data_byte(p) << p->bit_count;
    p->bit_count += 8;
  }
  int value = (int)(p->bits & ((1u << need) - 1));
  p->bits >>= need;
  p->bit_count -= need;
  return value;
}

static int decode(png_t *p, const huffman_t *h) {
  int code = 0, first = 0, index = 0;
  for (int length = 1; length <= 15; length++) {
    code |= get_bits(p, 1);
    int count = h->count[length];
    if (code - count < first) return h->symbol[index + (code - first)];
    index += count;
    first = (first + count) << 1;
    code <<= 1;
  }
  fail(p, "the picture is damaged");
  return 0;
}

// Returns 0 for a complete set of codes, less for too many, more for too few.
static int construct(huffman_t *h, const uint8_t *length, int n) {
  uint16_t offset[16];
  memset(h->count, 0, sizeof(h->count));
  for (int i = 0; i < n; i++) h->count[length[i]]++;
  if (h->count[0] == n) return 0;
  int left = 1;
  for (int len = 1; len <= 15; len++) {
    left = (left << 1) - h->count[len];
    if (left < 0) return left;
  }
  offset[1] = 0;
  for (int len = 1; len < 15; len++) offset[len + 1] = (uint16_t)(offset[len] + h->count[len]);
  for (int i = 0; i < n; i++) {
    if (length[i]) h->symbol[offset[length[i]]++] = (uint16_t)i;
  }
  return left;
}

static void codes(png_t *p) {
  static const uint16_t length_base[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                           31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
  static const uint8_t length_extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
  static const uint16_t distance_base[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                             193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
  static const uint8_t distance_extra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                             6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
  for (;;) {
    int symbol = decode(p, &p->lengths);
    if (symbol < 256) {
      put(p, symbol);
    } else if (symbol == 256) {
      return;
    } else {
      symbol -= 257;
      if (symbol >= 29) fail(p, "the picture is damaged");
      int length = length_base[symbol] + get_bits(p, length_extra[symbol]);
      symbol = decode(p, &p->distances);
      if (symbol >= 30) fail(p, "the picture is damaged");
      uint32_t distance = (uint32_t)distance_base[symbol] + (uint32_t)get_bits(p, distance_extra[symbol]);
      if (distance > p->out) fail(p, "the picture is damaged");
      while (length-- > 0) put(p, p->window[(p->out - distance) & (WINDOW - 1)]);
    }
  }
}

static void stored(png_t *p) {
  p->bits = 0;
  p->bit_count = 0;
  int length = data_byte(p);
  length |= data_byte(p) << 8;
  int check = data_byte(p);
  check |= data_byte(p) << 8;
  if (length != (~check & 0xffff)) fail(p, "the picture is damaged");
  while (length-- > 0) put(p, data_byte(p));
}

static void fixed(png_t *p) {
  uint8_t *length = p->code_length;
  int i = 0;
  for (; i < 144; i++) length[i] = 8;
  for (; i < 256; i++) length[i] = 9;
  for (; i < 280; i++) length[i] = 7;
  for (; i < 288; i++) length[i] = 8;
  construct(&p->lengths, length, 288);
  for (i = 0; i < 30; i++) length[i] = 5;
  construct(&p->distances, length, 30);
  codes(p);
}

static void dynamic(png_t *p) {
  static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
  uint8_t *length = p->code_length;
  int literals = get_bits(p, 5) + 257, distances = get_bits(p, 5) + 1, count = get_bits(p, 4) + 4;
  if (literals > 286 || distances > 30) fail(p, "the picture is damaged");
  int i = 0;
  for (; i < count; i++) length[order[i]] = (uint8_t)get_bits(p, 3);
  for (; i < 19; i++) length[order[i]] = 0;
  if (construct(&p->lengths, length, 19) != 0) fail(p, "the picture is damaged");

  for (i = 0; i < literals + distances;) {
    int symbol = decode(p, &p->lengths);
    if (symbol < 16) {
      length[i++] = (uint8_t)symbol;
    } else {
      int value = 0, repeat;
      if (symbol == 16) {
        if (i == 0) fail(p, "the picture is damaged");
        value = length[i - 1];
        repeat = 3 + get_bits(p, 2);
      } else if (symbol == 17) {
        repeat = 3 + get_bits(p, 3);
      } else {
        repeat = 11 + get_bits(p, 7);
      }
      if (i + repeat > literals + distances) fail(p, "the picture is damaged");
      while (repeat-- > 0) length[i++] = (uint8_t)value;
    }
  }
  if (length[256] == 0) fail(p, "the picture is damaged");
  // Too many codes is an error; too few is allowed only with a single code.
  int left = construct(&p->lengths, length, literals);
  if (left < 0 || (left > 0 && literals - p->lengths.count[0] != 1)) fail(p, "the picture is damaged");
  left = construct(&p->distances, length + literals, distances);
  if (left < 0 || (left > 0 && distances - p->distances.count[0] != 1)) fail(p, "the picture is damaged");
  codes(p);
}

static void inflate(png_t *p) {
  int method = data_byte(p);
  int flags = data_byte(p);
  if ((method & 15) != 8 || (flags & 0x20)) fail(p, "the picture is damaged");
  for (;;) {
    int last = get_bits(p, 1);
    int type = get_bits(p, 2);
    if (type == 0) stored(p);
    else if (type == 1) fixed(p);
    else if (type == 2) dynamic(p);
    else fail(p, "the picture is damaged");
    if (last) fail(p, "the picture is cut short"); // complete pictures leave from row_done
  }
}

// ---- the chunks -------------------------------------------------------------

static void header(png_t *p, uint8_t *work_end) {
  p->width = (int)file_u32(p);
  p->height = (int)file_u32(p);
  p->depth = file_byte(p);
  p->color = file_byte(p);
  file_skip(p, 2);
  int interlace = file_byte(p);
  static const int8_t channels[7] = {1, -1, 3, 1, 2, -1, 4};
  if (p->color > 6 || channels[p->color] < 0) fail(p, "not a PNG picture");
  p->channels = channels[p->color];
  bool depth_ok = p->depth == 8 || (p->depth == 16 && p->color != 3) ||
                  ((p->depth == 1 || p->depth == 2 || p->depth == 4) && (p->color == 0 || p->color == 3));
  if (!depth_ok || p->width <= 0 || p->height <= 0) fail(p, "not a PNG picture");
  if (interlace) fail(p, "the picture is interlaced, which this does not read");
  if (p->width > 16384) fail(p, "the picture is too wide for the memory");
  int pixel_bits = p->channels * p->depth;
  p->pixel_bytes = (pixel_bits + 7) / 8;
  p->row_bytes = (p->width * pixel_bits + 7) / 8;
  uint8_t *rows = (uint8_t *)(p + 1);
  if ((size_t)(work_end - rows) < (size_t)p->row_bytes * 2 + (size_t)p->width) {
    fail(p, "the picture is too wide for the memory");
  }
  p->row = rows;
  p->above = rows + p->row_bytes;
  p->grey = rows + 2 * p->row_bytes;
  memset(p->above, 0, (size_t)p->row_bytes);
  p->at = -1;
  if (!p->sink->size(p->sink->ctx, p->width, p->height)) fail(p, "the picture is too large to show");
}

static void read_png(png_t *p, uint8_t *work_end) {
  static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  for (int i = 0; i < 8; i++) {
    int byte = file_byte(p);
    if (i == 0 && byte == 0xff) fail(p, "the picture is a JPEG, which this does not read");
    if (byte != signature[i]) fail(p, "not a PNG picture");
  }
  for (bool first = true;; first = false) {
    uint32_t length = file_u32(p), type = file_u32(p);
    if (first != (type == 0x49484452) || (first && length != 13)) fail(p, "not a PNG picture"); // "IHDR"
    if (first) {
      header(p, work_end);
    } else if (type == 0x504c5445 && length <= 768) { // "PLTE"
      for (uint32_t i = 0; i < length / 3; i++) {
        uint8_t rgb[3];
        for (int k = 0; k < 3; k++) rgb[k] = (uint8_t)file_byte(p);
        p->palette[i] = (uint8_t)luma(rgb, 1);
      }
      file_skip(p, length % 3);
      p->have_palette = true;
    } else if (type == 0x74524e53 && p->color == 3 && length <= 256) { // "tRNS": how solid each palette entry is
      for (uint32_t i = 0; i < length; i++) p->palette[i] = (uint8_t)on_white(p->palette[i], file_byte(p));
    } else if (type == 0x49444154) { // "IDAT"
      if (p->color == 3 && !p->have_palette) fail(p, "not a PNG picture");
      p->chunk_left = length;
      inflate(p); // does not return
    } else if (type == 0x49454e44) { // "IEND"
      fail(p, "the picture is cut short");
    } else {
      file_skip(p, length);
    }
    file_skip(p, 4); // the checksum
  }
}

bool png_decode(png_read_t read, void *read_ctx, const png_sink_t *sink, void *work, size_t work_size, char *err,
                size_t err_size) {
  // The work area as it comes may start at any address.
  size_t skip = (size_t)(-(uintptr_t)work & (sizeof(void *) * 2 - 1));
  if (work_size < skip + sizeof(png_t)) {
    snprintf(err, err_size, "no memory for the picture");
    return false;
  }
  png_t *p = (png_t *)((uint8_t *)work + skip);
  memset(p, 0, sizeof(*p) - WINDOW); // the window is only read where it was written
  p->read = read;
  p->read_ctx = read_ctx;
  p->sink = sink;
  int how = setjmp(p->done);
  if (how == 0) read_png(p, (uint8_t *)work + work_size);
  if (how == 1) return true;
  snprintf(err, err_size, "%s", p->why);
  return false;
}
