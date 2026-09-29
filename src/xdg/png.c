#include "xdg/png.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- inflate (RFC 1950/1951), after the shape of zlib's puff.c --- */

#define MAXBITS 15
#define MAXLCODES 286
#define MAXDCODES 30
#define FIXLCODES 288

typedef struct {
  const unsigned char *in;
  size_t inlen, incnt;
  unsigned bitbuf, bitcnt;
  unsigned char *out;
  size_t outlen, outcnt;
  int err; /* ran out of input */
} INFLATE;

typedef struct {
  short count[MAXBITS + 1];
  short symbol[FIXLCODES];
} HUFF;

static unsigned bits(INFLATE *s, int need) {
  unsigned long val = s->bitbuf;
  while (s->bitcnt < (unsigned)need) {
    if (s->incnt >= s->inlen) {
      s->err = 1;
      return 0;
    }
    val |= (unsigned long)s->in[s->incnt++] << s->bitcnt;
    s->bitcnt += 8;
  }
  s->bitbuf = (unsigned)(val >> need);
  s->bitcnt -= (unsigned)need;
  return (unsigned)(val & ((1UL << need) - 1));
}

static int stored(INFLATE *s) {
  s->bitbuf = 0;
  s->bitcnt = 0;
  if (s->incnt + 4 > s->inlen) {
    return -1;
  }
  unsigned len = s->in[s->incnt] | (unsigned)s->in[s->incnt + 1] << 8;
  unsigned nlen = s->in[s->incnt + 2] | (unsigned)s->in[s->incnt + 3] << 8;
  s->incnt += 4;
  if (len != (~nlen & 0xffff) || s->incnt + len > s->inlen ||
      s->outcnt + len > s->outlen) {
    return -1;
  }
  memcpy(s->out + s->outcnt, s->in + s->incnt, len);
  s->outcnt += len;
  s->incnt += len;
  return 0;
}

static int decode(INFLATE *s, const HUFF *h) {
  int code = 0, first = 0, index = 0;
  for (int len = 1; len <= MAXBITS; len++) {
    code |= (int)bits(s, 1);
    if (s->err) {
      return -1;
    }
    int count = h->count[len];
    if (code - count < first) {
      return h->symbol[index + (code - first)];
    }
    index += count;
    first += count;
    first <<= 1;
    code <<= 1;
  }
  return -1;
}

/* the canonical code for n lengths: 0 complete, > 0 incomplete, < 0
 * over-subscribed */
static int construct(HUFF *h, const short *length, int n) {
  for (int len = 0; len <= MAXBITS; len++) {
    h->count[len] = 0;
  }
  for (int sym = 0; sym < n; sym++) {
    h->count[length[sym]]++;
  }
  if (h->count[0] == n) {
    return 0;
  }
  int left = 1;
  for (int len = 1; len <= MAXBITS; len++) {
    left <<= 1;
    left -= h->count[len];
    if (left < 0) {
      return left;
    }
  }
  short offs[MAXBITS + 1];
  offs[1] = 0;
  for (int len = 1; len < MAXBITS; len++) {
    offs[len + 1] = (short)(offs[len] + h->count[len]);
  }
  for (int sym = 0; sym < n; sym++) {
    if (length[sym] != 0) {
      h->symbol[offs[length[sym]]++] = (short)sym;
    }
  }
  return left;
}

static int codes(INFLATE *s, const HUFF *lencode, const HUFF *distcode) {
  static const short lbase[29] = {3,  4,  5,  6,   7,   8,   9,   10,  11, 13,
                                  15, 17, 19, 23,  27,  31,  35,  43,  51, 59,
                                  67, 83, 99, 115, 131, 163, 195, 227, 258};
  static const short lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
  static const short dbase[30] = {
      1,    2,    3,    4,    5,    7,    9,    13,    17,    25,
      33,   49,   65,   97,   129,  193,  257,  385,   513,   769,
      1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
  static const short dext[30] = {0, 0, 0,  0,  1,  1,  2,  2,  3,  3,
                                 4, 4, 5,  5,  6,  6,  7,  7,  8,  8,
                                 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
  for (;;) {
    int sym = decode(s, lencode);
    if (sym < 0) {
      return -1;
    }
    if (sym < 256) {
      if (s->outcnt >= s->outlen) {
        return -1;
      }
      s->out[s->outcnt++] = (unsigned char)sym;
    } else if (sym == 256) {
      return 0;
    } else {
      sym -= 257;
      if (sym >= 29) {
        return -1;
      }
      size_t len = (size_t)lbase[sym] + bits(s, lext[sym]);
      int dsym = decode(s, distcode);
      if (dsym < 0 || dsym >= 30) {
        return -1;
      }
      size_t dist = (size_t)dbase[dsym] + bits(s, dext[dsym]);
      if (s->err || dist > s->outcnt || s->outcnt + len > s->outlen) {
        return -1;
      }
      for (; len; len--, s->outcnt++) {
        s->out[s->outcnt] = s->out[s->outcnt - dist];
      }
    }
  }
}

static int fixed(INFLATE *s) {
  static HUFF lencode, distcode;
  static int built;
  if (!built) {
    short lengths[FIXLCODES];
    int sym = 0;
    for (; sym < 144; sym++) {
      lengths[sym] = 8;
    }
    for (; sym < 256; sym++) {
      lengths[sym] = 9;
    }
    for (; sym < 280; sym++) {
      lengths[sym] = 7;
    }
    for (; sym < FIXLCODES; sym++) {
      lengths[sym] = 8;
    }
    construct(&lencode, lengths, FIXLCODES);
    for (sym = 0; sym < MAXDCODES; sym++) {
      lengths[sym] = 5;
    }
    construct(&distcode, lengths, MAXDCODES);
    built = 1;
  }
  return codes(s, &lencode, &distcode);
}

static int dynamic(INFLATE *s) {
  static const short order[19] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                  11, 4,  12, 3, 13, 2, 14, 1, 15};
  short lengths[MAXLCODES + MAXDCODES];
  int nlen = (int)bits(s, 5) + 257;
  int ndist = (int)bits(s, 5) + 1;
  int ncode = (int)bits(s, 4) + 4;
  if (s->err || nlen > MAXLCODES || ndist > MAXDCODES) {
    return -1;
  }
  int index = 0;
  for (; index < ncode; index++) {
    lengths[order[index]] = (short)bits(s, 3);
  }
  for (; index < 19; index++) {
    lengths[order[index]] = 0;
  }
  HUFF lencode, distcode;
  if (s->err || construct(&lencode, lengths, 19) != 0) {
    return -1;
  }
  for (index = 0; index < nlen + ndist;) {
    int sym = decode(s, &lencode);
    if (sym < 0) {
      return -1;
    }
    if (sym < 16) {
      lengths[index++] = (short)sym;
      continue;
    }
    short len = 0;
    int rep;
    if (sym == 16) {
      if (index == 0) {
        return -1;
      }
      len = lengths[index - 1];
      rep = 3 + (int)bits(s, 2);
    } else if (sym == 17) {
      rep = 3 + (int)bits(s, 3);
    } else {
      rep = 11 + (int)bits(s, 7);
    }
    if (s->err || index + rep > nlen + ndist) {
      return -1;
    }
    while (rep--) {
      lengths[index++] = len;
    }
  }
  if (lengths[256] == 0) {
    return -1;
  }
  int err = construct(&lencode, lengths, nlen);
  if (err < 0 || (err > 0 && nlen - lencode.count[0] != 1)) {
    return -1;
  }
  err = construct(&distcode, lengths + nlen, ndist);
  if (err < 0 || (err > 0 && ndist - distcode.count[0] != 1)) {
    return -1;
  }
  return codes(s, &lencode, &distcode);
}

/* a zlib stream into out (exactly outlen bytes expected); 0 or -1 */
static int inflate_zlib(const unsigned char *in, size_t inlen,
                        unsigned char *out, size_t outlen) {
  if (inlen < 2 || (in[0] & 0x0f) != 8 || (in[0] >> 4) > 7 ||
      ((unsigned)in[0] << 8 | in[1]) % 31 != 0 || (in[1] & 0x20)) {
    return -1;
  }
  INFLATE s = {.in = in + 2, .inlen = inlen - 2, .out = out, .outlen = outlen};
  int last;
  do {
    last = (int)bits(&s, 1);
    int type = (int)bits(&s, 2);
    if (s.err) {
      return -1;
    }
    int r = type == 0   ? stored(&s)
            : type == 1 ? fixed(&s)
            : type == 2 ? dynamic(&s)
                        : -1;
    if (r != 0 || s.err) {
      return -1;
    }
  } while (!last);
  return s.outcnt == outlen ? 0 : -1;
}

/* --- PNG --- */

static uint32_t be32(const unsigned char *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 |
         p[3];
}

static const unsigned char SIG[8] = {0x89, 'P',  'N',  'G',
                                     '\r', '\n', 0x1a, '\n'};

typedef struct {
  int w, h, depth, type, interlace, channels;
  unsigned char plte[256][4]; /* rgba */
  int plte_n;
  int trns; /* type 0/2: a colour that is clear */
  unsigned trns_v[3];
} INFO;

static int valid_format(int type, int depth) {
  switch (type) {
  case 0:
    return depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16;
  case 3:
    return depth == 1 || depth == 2 || depth == 4 || depth == 8;
  case 2:
  case 4:
  case 6:
    return depth == 8 || depth == 16;
  default:
    return 0;
  }
}

static size_t row_bytes(const INFO *in, int w) {
  return ((size_t)w * (size_t)in->channels * (size_t)in->depth + 7) / 8;
}

/* Adam7: each pass's start and step */
static const int XS[7] = {0, 4, 0, 2, 0, 1, 0}, YS[7] = {0, 0, 4, 0, 2, 0, 1};
static const int DX[7] = {8, 8, 4, 4, 2, 2, 1}, DY[7] = {8, 8, 8, 4, 4, 2, 2};

static void pass_size(const INFO *in, int p, int *pw, int *ph) {
  if (!in->interlace) {
    *pw = p == 0 ? in->w : 0;
    *ph = p == 0 ? in->h : 0;
    return;
  }
  *pw = in->w > XS[p] ? (in->w - XS[p] + DX[p] - 1) / DX[p] : 0;
  *ph = in->h > YS[p] ? (in->h - YS[p] + DY[p] - 1) / DY[p] : 0;
}

static int paeth(int a, int b, int c) {
  int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
  return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

/* undoes the filters of ph rows of rb bytes (each after its filter byte),
 * in place; 0 or -1 */
static int unfilter(unsigned char *d, int ph, size_t rb, size_t bpp) {
  unsigned char *prev = NULL;
  for (int y = 0; y < ph; y++) {
    unsigned char *row = d + (size_t)y * (rb + 1);
    int f = row[0];
    unsigned char *cur = row + 1;
    for (size_t i = 0; i < rb; i++) {
      int a = i >= bpp ? cur[i - bpp] : 0, b = prev ? prev[i] : 0;
      int c = prev && i >= bpp ? prev[i - bpp] : 0;
      int add;
      switch (f) {
      case 0:
        add = 0;
        break;
      case 1:
        add = a;
        break;
      case 2:
        add = b;
        break;
      case 3:
        add = (a + b) / 2;
        break;
      case 4:
        add = paeth(a, b, c);
        break;
      default:
        return -1;
      }
      cur[i] = (unsigned char)(cur[i] + add);
    }
    prev = cur;
  }
  return 0;
}

/* sample x of a row (channel ch), as the file stores it */
static unsigned sample(const unsigned char *row, const INFO *in, int x,
                       int ch) {
  int d = in->depth;
  size_t i = (size_t)x * (size_t)in->channels + (size_t)ch;
  if (d == 8) {
    return row[i];
  }
  if (d == 16) {
    return (unsigned)row[2 * i] << 8 | row[2 * i + 1];
  }
  size_t bit = i * (size_t)d;
  return (unsigned)(row[bit / 8] >> (8 - d - (int)(bit % 8))) & ((1u << d) - 1);
}

static unsigned char to8(unsigned v, int depth) {
  return depth == 16  ? (unsigned char)(v >> 8)
         : depth == 8 ? (unsigned char)v
                      : (unsigned char)(v * 255 / ((1u << depth) - 1));
}

static void put_px(const INFO *in, const unsigned char *row, int x,
                   unsigned char *o) {
  unsigned v[4] = {0, 0, 0, 0};
  for (int c = 0; c < in->channels; c++) {
    v[c] = sample(row, in, x, c);
  }
  switch (in->type) {
  case 0:
    o[0] = o[1] = o[2] = to8(v[0], in->depth);
    o[3] = in->trns && v[0] == in->trns_v[0] ? 0 : 255;
    break;
  case 2:
    for (int c = 0; c < 3; c++) {
      o[c] = to8(v[c], in->depth);
    }
    o[3] = in->trns && v[0] == in->trns_v[0] && v[1] == in->trns_v[1] &&
                   v[2] == in->trns_v[2]
               ? 0
               : 255;
    break;
  case 3:
    if ((int)v[0] < in->plte_n) {
      memcpy(o, in->plte[v[0]], 4);
    } else {
      memset(o, 0, 4);
    }
    break;
  case 4:
    o[0] = o[1] = o[2] = to8(v[0], in->depth);
    o[3] = to8(v[1], in->depth);
    break;
  default:
    for (int c = 0; c < 4; c++) {
      o[c] = to8(v[c], in->depth);
    }
    break;
  }
}

static int read_ihdr(INFO *in, const unsigned char *d, uint32_t len) {
  if (len != 13) {
    return -1;
  }
  uint32_t w = be32(d), h = be32(d + 4);
  in->depth = d[8];
  in->type = d[9];
  in->interlace = d[12];
  if (!w || !h || w > CTUI_WM_PNG_MAX_SIDE || h > CTUI_WM_PNG_MAX_SIDE ||
      (uint64_t)w * h > CTUI_WM_PNG_MAX_AREA ||
      !valid_format(in->type, in->depth) || d[10] != 0 || d[11] != 0 ||
      in->interlace > 1) {
    return -1;
  }
  in->w = (int)w;
  in->h = (int)h;
  static const int channels[7] = {1, 0, 3, 1, 2, 0, 4};
  in->channels = channels[in->type];
  return 0;
}

static void read_trns(INFO *in, const unsigned char *d, uint32_t len) {
  if (in->type == 3) {
    for (uint32_t i = 0; i < len && (int)i < in->plte_n; i++) {
      in->plte[i][3] = d[i];
    }
  } else if (in->type == 0 && len >= 2) {
    in->trns = 1;
    in->trns_v[0] = (unsigned)d[0] << 8 | d[1];
  } else if (in->type == 2 && len >= 6) {
    in->trns = 1;
    for (int c = 0; c < 3; c++) {
      in->trns_v[c] = (unsigned)d[2 * c] << 8 | d[2 * c + 1];
    }
  }
}

int ctui_wm_png_decode(const unsigned char *data, size_t len,
                       unsigned char **rgba, int *w, int *h) {
  *rgba = NULL;
  if (!data || len < 8 || memcmp(data, SIG, 8) != 0) {
    return -1;
  }
  INFO in = {0};
  int have_ihdr = 0, done = 0;
  unsigned char *z = NULL;
  size_t zlen = 0;
  size_t pos = 8;
  while (!done && pos + 12 <= len) {
    uint32_t clen = be32(data + pos);
    const unsigned char *type = data + pos + 4, *d = data + pos + 8;
    if (clen > len - pos - 12) {
      break;
    }
    if (memcmp(type, "IHDR", 4) == 0) {
      if (have_ihdr || read_ihdr(&in, d, clen) != 0) {
        break;
      }
      have_ihdr = 1;
    } else if (!have_ihdr) {
      break; /* IHDR comes first */
    } else if (memcmp(type, "PLTE", 4) == 0) {
      if (clen % 3 || clen / 3 > 256) {
        break;
      }
      in.plte_n = (int)(clen / 3);
      for (int i = 0; i < in.plte_n; i++) {
        memcpy(in.plte[i], d + 3 * i, 3);
        in.plte[i][3] = 255;
      }
    } else if (memcmp(type, "tRNS", 4) == 0) {
      read_trns(&in, d, clen);
    } else if (memcmp(type, "IDAT", 4) == 0) {
      unsigned char *nz = realloc(z, zlen + clen + 1);
      if (!nz) {
        break;
      }
      z = nz;
      memcpy(z + zlen, d, clen);
      zlen += clen;
    } else if (memcmp(type, "IEND", 4) == 0) {
      done = 1;
    }
    pos += 12 + (size_t)clen;
  }
  if (!have_ihdr || !z || (in.type == 3 && !in.plte_n)) {
    free(z);
    return -1;
  }
  /* the filtered rows of every pass, one after another */
  size_t raw_len = 0;
  for (int p = 0; p < 7; p++) {
    int pw, ph;
    pass_size(&in, p, &pw, &ph);
    if (pw && ph) {
      raw_len += (size_t)ph * (row_bytes(&in, pw) + 1);
    }
  }
  unsigned char *raw = malloc(raw_len);
  unsigned char *out = calloc((size_t)in.w * (size_t)in.h, 4);
  int r = raw && out && inflate_zlib(z, zlen, raw, raw_len) == 0 ? 0 : -1;
  free(z);
  size_t bpp = (size_t)in.channels * (size_t)in.depth / 8;
  bpp = bpp ? bpp : 1;
  unsigned char *at = raw;
  for (int p = 0; r == 0 && p < 7; p++) {
    int pw, ph;
    pass_size(&in, p, &pw, &ph);
    if (!pw || !ph) {
      continue;
    }
    size_t rb = row_bytes(&in, pw);
    if (unfilter(at, ph, rb, bpp) != 0) {
      r = -1;
      break;
    }
    for (int y = 0; y < ph; y++) {
      const unsigned char *row = at + (size_t)y * (rb + 1) + 1;
      int oy = in.interlace ? YS[p] + y * DY[p] : y;
      for (int x = 0; x < pw; x++) {
        int ox = in.interlace ? XS[p] + x * DX[p] : x;
        put_px(&in, row, x, out + ((size_t)oy * (size_t)in.w + (size_t)ox) * 4);
      }
    }
    at += (size_t)ph * (rb + 1);
  }
  free(raw);
  if (r != 0) {
    free(out);
    return -1;
  }
  *rgba = out;
  *w = in.w;
  *h = in.h;
  return 0;
}

/* icons are small: a file past this isn't one */
#define MAX_FILE (16 << 20)

int ctui_wm_png_load(const char *path, unsigned char **rgba, int *w, int *h) {
  *rgba = NULL;
  FILE *f = fopen(path, "rb");
  if (!f) {
    return -1;
  }
  unsigned char *buf = NULL;
  size_t len = 0, cap = 0;
  for (;;) {
    if (len == cap) {
      cap = cap ? cap * 2 : 65536;
      unsigned char *nb = cap <= MAX_FILE ? realloc(buf, cap) : NULL;
      if (!nb) {
        free(buf);
        fclose(f);
        return -1;
      }
      buf = nb;
    }
    size_t want = cap - len, got = fread(buf + len, 1, want, f);
    len += got;
    if (got < want) {
      break; /* the end (or an error: then what's read fails to decode) */
    }
  }
  fclose(f);
  int r = ctui_wm_png_decode(buf, len, rgba, w, h);
  free(buf);
  return r;
}

int ctui_wm_png_size(const char *path, int *w, int *h) {
  unsigned char head[24];
  FILE *f = fopen(path, "rb");
  size_t got = f ? fread(head, 1, sizeof head, f) : 0;
  if (f) {
    fclose(f);
  }
  if (got < sizeof head || memcmp(head, SIG, 8) != 0 ||
      memcmp(head + 12, "IHDR", 4) != 0) {
    return -1;
  }
  uint32_t pw = be32(head + 16), ph = be32(head + 20);
  if (!pw || !ph || pw > CTUI_WM_PNG_MAX_SIDE || ph > CTUI_WM_PNG_MAX_SIDE) {
    return -1;
  }
  *w = (int)pw;
  *h = (int)ph;
  return 0;
}
