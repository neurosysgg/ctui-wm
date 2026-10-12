/* PDF (meta.h): the Info dictionary's title, author, creation date and
 * keywords, and the page count (the catalog's page tree's /Count). Found
 * the way a reader does: startxref at the end, then the cross-reference
 * -- a classic table or PDF 1.5's stream (zlib'd, PNG-predicted) --
 * newest section first along /Prev, and an object either at its offset
 * or inside an object stream. An encrypted file's strings are left out
 * (their numbers aren't encrypted); a broken one gives what it can. */
/* memmem() is a GNU/BSD extension */
#define _GNU_SOURCE

#include "meta.h"

#include "tagtext.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define OBJ_MAX (64 * 1024)   /* an object's dictionary, read at most */
#define STREAM_MAX (16 << 20) /* a stream decoded, at most */
#define SECTIONS_MAX 32       /* /Prev hops */

typedef enum { T_END, T_NAME, T_STR, T_HEX, T_NUM, T_OPEN, T_CLOSE, T_WORD } TT;

typedef struct {
  TT t;
  const char *p; /* its bytes (a name without its /, a string's inside) */
  size_t n;
  long long num;
} TOK;

static int is_space(char c) {
  return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' ||
         c == '\0';
}

static int is_delim(char c) { return strchr("()<>[]{}/%", c) != NULL; }

/* the token at *p (up to e), *p past it */
static TOK next(const char **p, const char *e) {
  TOK k = {T_END, NULL, 0, 0};
  const char *s = *p;
  for (;;) {
    while (s < e && is_space(*s)) {
      s++;
    }
    if (s < e && *s == '%') { /* a comment */
      while (s < e && *s != '\n' && *s != '\r') {
        s++;
      }
      continue;
    }
    break;
  }
  if (s >= e) {
    *p = s;
    return k;
  }
  if (*s == '/') {
    const char *a = ++s;
    while (s < e && !is_space(*s) && !is_delim(*s)) {
      s++;
    }
    k = (TOK){T_NAME, a, (size_t)(s - a), 0};
  } else if (*s == '(') {
    const char *a = ++s;
    int depth = 1;
    for (; s < e && depth; s++) {
      if (*s == '\\') {
        s++;
      } else if (*s == '(') {
        depth++;
      } else if (*s == ')') {
        depth--;
      }
    }
    k = (TOK){T_STR, a, (size_t)(s - a - (depth ? 0 : 1)), 0};
  } else if (*s == '<' && s + 1 < e && s[1] == '<') {
    s += 2;
    k.t = T_OPEN;
  } else if (*s == '>' && s + 1 < e && s[1] == '>') {
    s += 2;
    k.t = T_CLOSE;
  } else if (*s == '<') {
    const char *a = ++s;
    while (s < e && *s != '>') {
      s++;
    }
    k = (TOK){T_HEX, a, (size_t)(s - a), 0};
    s += s < e;
  } else if (*s == '[' || *s == '{') {
    s++;
    k.t = T_OPEN;
  } else if (*s == ']' || *s == '}') {
    s++;
    k.t = T_CLOSE;
  } else {
    const char *a = s;
    while (s < e && !is_space(*s) && !is_delim(*s)) {
      s++;
    }
    if (s == a) { /* a stray ) or > */
      s++;
    }
    k = (TOK){T_WORD, a, (size_t)(s - a), 0};
    int num = s > a;
    for (const char *c = a; c < s && num; c++) {
      num = (*c >= '0' && *c <= '9') || *c == '-' || *c == '+' || *c == '.';
    }
    if (num) {
      k.t = T_NUM;
      k.num = strtoll(a, NULL, 10);
    }
  }
  *p = s;
  return k;
}

/* in the dictionary starting at d (its <<), key's value: its first token
 * in *v, and a reference's object number in *ref (else -1). 0, or -1 */
static int dict_get(const char *d, const char *e, const char *key, TOK *v,
                    long long *ref) {
  const char *p = d;
  if (next(&p, e).t != T_OPEN) {
    return -1;
  }
  size_t kl = strlen(key);
  int depth = 1;
  for (int i = 0; i < 1 << 14 && depth > 0; i++) {
    TOK k = next(&p, e);
    if (k.t == T_END) {
      return -1;
    }
    if (k.t == T_OPEN || k.t == T_CLOSE) {
      depth += k.t == T_OPEN ? 1 : -1;
      continue;
    }
    if (depth != 1 || k.t != T_NAME || k.n != kl || memcmp(k.p, key, kl)) {
      continue;
    }
    const char *at = p;
    *v = next(&p, e);
    *ref = -1;
    if (v->t == T_NUM) { /* N G R */
      const char *q = p;
      TOK g = next(&q, e), r = next(&q, e);
      if (g.t == T_NUM && r.t == T_WORD && r.n == 1 && r.p[0] == 'R') {
        *ref = v->num;
      }
    }
    if (v->t == T_OPEN) {
      v->p = at; /* a dictionary or an array: where it starts */
    }
    return 0;
  }
  return -1;
}

/* PDFDocEncoding where it isn't Latin-1: 0x18-0x1F, 0x80-0xA0 */
static const uint16_t PDFDOC_18[8] = {0x02D8, 0x02C7, 0x02C6, 0x02D9,
                                      0x02DD, 0x02DB, 0x02DA, 0x02DC};
static const uint16_t PDFDOC_80[33] = {
    0x2022, 0x2020, 0x2021, 0x2026, 0x2014, 0x2013, 0x0192, 0x2044, 0x2039,
    0x203A, 0x2212, 0x2030, 0x201E, 0x201C, 0x201D, 0x2018, 0x2019, 0x201A,
    0x2122, 0xFB01, 0xFB02, 0x0141, 0x0152, 0x0160, 0x0178, 0x017D, 0x0131,
    0x0142, 0x0153, 0x0161, 0x017E, 0xFFFD, 0x20AC};

/* bytes in PDFDocEncoding as UTF-8 (valid UTF-8 kept: writers put it
 * there unannounced) */
static void pdfdoc_text(char *out, size_t cap, const unsigned char *s,
                        size_t n) {
  size_t o = 0, w;
  int utf8 = 1;
  for (size_t i = 0; i < n && utf8; i += w) {
    w = meta_utf8_len(s + i, n - i);
    utf8 = w > 0;
  }
  if (utf8) {
    meta_tag_text(out, cap, s, n);
    return;
  }
  for (size_t i = 0; i < n && s[i]; i++) {
    uint32_t cp = s[i];
    if (cp >= 0x18 && cp <= 0x1F) {
      cp = PDFDOC_18[cp - 0x18];
    } else if (cp >= 0x80 && cp <= 0xA0) {
      cp = PDFDOC_80[cp - 0x80];
    }
    char t[4];
    w = meta_utf8_put(t, cp);
    if (o + w >= cap) {
      break;
    }
    memcpy(out + o, t, w);
    o += w;
  }
  out[o] = '\0';
}

/* a string token's text as UTF-8: UTF-16BE after its BOM, else
 * PDFDocEncoding */
static void str_text(const TOK *v, char *out, size_t cap) {
  unsigned char raw[1024];
  size_t n = 0;
  if (v->t == T_HEX) {
    int hi = -1;
    for (size_t i = 0; i < v->n && n < sizeof raw; i++) {
      char c = v->p[i];
      int d = c >= '0' && c <= '9'   ? c - '0'
              : c >= 'a' && c <= 'f' ? c - 'a' + 10
              : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                     : -1;
      if (d < 0) {
        continue;
      }
      if (hi < 0) {
        hi = d;
      } else {
        raw[n++] = (unsigned char)(hi << 4 | d);
        hi = -1;
      }
    }
    if (hi >= 0 && n < sizeof raw) {
      raw[n++] = (unsigned char)(hi << 4);
    }
  } else {
    for (size_t i = 0; i < v->n && n < sizeof raw; i++) {
      char c = v->p[i];
      if (c != '\\' || i + 1 >= v->n) {
        raw[n++] = (unsigned char)c;
        continue;
      }
      c = v->p[++i];
      if (c >= '0' && c <= '7') {
        int o = 0;
        for (int k = 0; k < 3 && i < v->n && v->p[i] >= '0' && v->p[i] <= '7';
             k++, i++) {
          o = o * 8 + v->p[i] - '0';
        }
        i--;
        raw[n++] = (unsigned char)o;
      } else if (c == '\r' || c == '\n') { /* a line continued */
        if (c == '\r' && i + 1 < v->n && v->p[i + 1] == '\n') {
          i++;
        }
      } else {
        raw[n++] = (unsigned char)(c == 'n'   ? '\n'
                                   : c == 'r' ? '\r'
                                   : c == 't' ? '\t'
                                   : c == 'b' ? '\b'
                                   : c == 'f' ? '\f'
                                              : c);
      }
    }
  }
  if (n >= 2 && raw[0] == 0xFE && raw[1] == 0xFF) {
    meta_utf16_text(out, cap, raw + 2, n - 2, 0, 0);
  } else if (n >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF) {
    meta_tag_text(out, cap, raw + 3, n - 3); /* PDF 2.0's UTF-8 */
  } else {
    pdfdoc_text(out, cap, raw, n);
  }
}

typedef struct {
  const META_SRC *s;
  long long xref[SECTIONS_MAX]; /* the sections, newest first */
  int nxref;
  char *trailer; /* the newest trailer dictionary */
  size_t trailer_n;
  int encrypted;
} PDF;

/* PNG's predictors over rows of cols bytes (xref streams' /Predictor
 * 10-15): in place, n becomes the rows' bytes without their filter byte */
static void unpredict(unsigned char *b, size_t *n, int cols) {
  size_t row = (size_t)cols + 1, rows = *n / row, o = 0;
  unsigned char *prev = NULL;
  for (size_t r = 0; r < rows; r++) {
    unsigned char *in = b + r * row, f = in[0], *out = b + o;
    for (int i = 0; i < cols; i++) {
      unsigned a = i ? out[i - 1] : 0, up = prev ? prev[i] : 0,
               c = i && prev ? prev[i - 1] : 0, x = in[i + 1];
      int pa = abs((int)up - (int)c), pb = abs((int)a - (int)c),
          pc = abs((int)a + (int)up - 2 * (int)c);
      unsigned pred = f == 1   ? a
                      : f == 2 ? up
                      : f == 3 ? (a + up) / 2
                      : f == 4 ? (pa <= pb && pa <= pc ? a
                                  : pb <= pc           ? up
                                                       : c)
                               : 0;
      out[i] = (unsigned char)(x + pred);
    }
    prev = out;
    o += (size_t)cols;
  }
  *n = o;
}

static char *object(const PDF *f, long long num, size_t *n, const char **d,
                    int depth);

/* object ref's value, if it's a number (an indirect /Length) */
static int indirect_num(const PDF *f, long long ref, int depth,
                        long long *out) {
  size_t n;
  const char *d;
  char *b = object(f, ref, &n, &d, depth + 1);
  TOK v = {T_END, NULL, 0, 0};
  if (b) {
    v = next(&d, b + n);
  }
  free(b);
  *out = v.num;
  return v.t == T_NUM ? 0 : -1;
}

/* the stream of the object whose dictionary is d (read at off in the
 * file: its data follows "stream"), decoded: malloc'd, or NULL */
static unsigned char *stream(const PDF *f, const char *d, const char *e,
                             long long off, size_t *n, int depth) {
  TOK v;
  long long ref, len_num;
  if (dict_get(d, e, "Length", &v, &ref) != 0 || v.t != T_NUM) {
    return NULL;
  }
  len_num = v.num;
  if (ref >= 0 && (depth > 4 || indirect_num(f, ref, depth, &len_num) != 0)) {
    return NULL;
  }
  if (len_num <= 0 || len_num > STREAM_MAX) {
    return NULL;
  }
  size_t len = (size_t)len_num;
  const char *kw = NULL;
  for (const char *c = d; c + 6 <= e; c++) {
    if (!memcmp(c, "stream", 6)) {
      kw = c + 6;
      break;
    }
  }
  if (!kw) {
    return NULL;
  }
  kw += kw < e && *kw == '\r';
  kw += kw < e && *kw == '\n';
  /* none, or FlateDecode (alone or first of an array of one) */
  int flate = 0;
  if (dict_get(d, e, "Filter", &v, &ref) == 0) {
    const char *p = v.p;
    TOK name = v.t == T_OPEN ? (next(&p, e), next(&p, e)) : v;
    if (name.t != T_NAME || name.n != 11 || memcmp(name.p, "FlateDecode", 11)) {
      return NULL;
    }
    flate = 1;
  }
  unsigned char *raw = ctui_wm_meta_src_dup(f->s, off + (kw - d), len);
  if (!raw || !flate) {
    *n = raw ? len : 0;
    return raw;
  }
  size_t cap = len * 4 + 1024 < STREAM_MAX ? len * 4 + 1024 : STREAM_MAX;
  size_t got = 0;
  unsigned char *out = NULL;
  z_stream z;
  memset(&z, 0, sizeof z);
  z.next_in = raw;
  z.avail_in = (uInt)len;
  if (inflateInit(&z) != Z_OK) {
    free(raw);
    return NULL;
  }
  for (;;) {
    unsigned char *grown = realloc(out, cap);
    if (!grown) {
      break;
    }
    out = grown;
    z.next_out = out + got;
    z.avail_out = (uInt)(cap - got);
    int rc = inflate(&z, Z_NO_FLUSH);
    got = cap - z.avail_out;
    /* what came out of a damaged one is kept */
    if (rc != Z_OK && rc != Z_BUF_ERROR) {
      break;
    }
    if (z.avail_out != 0 || cap >= STREAM_MAX) {
      break; /* all the input taken, or as much as we'll keep */
    }
    cap = cap * 2 < STREAM_MAX ? cap * 2 : STREAM_MAX;
  }
  inflateEnd(&z);
  free(raw);
  if (!got) {
    free(out);
    return NULL;
  }
  int cols = 1;
  long long pref;
  TOK parms, pred, c;
  if (dict_get(d, e, "DecodeParms", &parms, &pref) == 0 && parms.t == T_OPEN &&
      dict_get(parms.p, e, "Predictor", &pred, &pref) == 0 && pred.t == T_NUM &&
      pred.num >= 10) {
    if (dict_get(parms.p, e, "Columns", &c, &pref) == 0 && c.t == T_NUM &&
        c.num > 0 && c.num < 256) {
      cols = (int)c.num;
    }
    unpredict(out, &got, cols);
  }
  *n = got;
  return out;
}

/* the object at off: its text read (malloc'd, *n bytes), d at its
 * dictionary (or whatever follows "obj"); NULL if it isn't one */
static char *obj_at(const PDF *f, long long off, size_t *n, const char **d) {
  char *b = malloc(OBJ_MAX + 1);
  if (!b) {
    return NULL;
  }
  *n = ctui_wm_meta_src_read(f->s, off, b, OBJ_MAX);
  b[*n] = '\0';
  const char *p = b, *e = b + *n;
  TOK a = next(&p, e), g = next(&p, e), o = next(&p, e);
  if (a.t != T_NUM || g.t != T_NUM || o.t != T_WORD || o.n != 3 ||
      memcmp(o.p, "obj", 3)) {
    free(b);
    return NULL;
  }
  *d = p;
  return b;
}

/* where object num is: 1 at *off in the file, 2 in object stream *off at
 * index *idx, 0 not found. The sections newest first: the first to list it
 * says. */
static int locate(const PDF *f, long long num, long long *off, long long *idx);

/* object num's text into a malloc'd buffer (*n bytes), d its start */
static char *object(const PDF *f, long long num, size_t *n, const char **d,
                    int depth) {
  if (depth > 6) {
    return NULL;
  }
  long long off = 0, idx = 0;
  int where = locate(f, num, &off, &idx);
  if (where == 1) {
    return obj_at(f, off, n, d);
  }
  if (where != 2) {
    return NULL;
  }
  /* an object stream: /N pairs of numbers, then the objects from /First */
  size_t sn, dn;
  const char *sd;
  char *sb = object(f, off, &sn, &sd, depth + 1);
  if (!sb) {
    return NULL;
  }
  TOK v;
  long long ref, first = -1, count = -1;
  if (dict_get(sd, sb + sn, "First", &v, &ref) == 0 && v.t == T_NUM) {
    first = v.num;
  }
  if (dict_get(sd, sb + sn, "N", &v, &ref) == 0 && v.t == T_NUM) {
    count = v.num;
  }
  long long objoff = -1;
  /* where its stream starts is where it is in the file: found again */
  long long soff, sidx;
  unsigned char *data = NULL;
  if (locate(f, off, &soff, &sidx) == 1) {
    data = stream(f, sd, sb + sn, soff + (sd - sb), &dn, depth + 1);
  }
  free(sb);
  if (!data || first < 0 || (size_t)first > dn || idx >= count) {
    free(data);
    return NULL;
  }
  const char *p = (const char *)data, *e = (const char *)data + first;
  for (long long i = 0; i <= idx; i++) {
    TOK a = next(&p, e), o = next(&p, e);
    if (a.t != T_NUM || o.t != T_NUM) {
      break;
    }
    if (i == idx && a.num == num) {
      objoff = first + o.num;
    }
  }
  char *out = NULL;
  if (objoff >= first && (size_t)objoff < dn) {
    size_t len = dn - (size_t)objoff < OBJ_MAX ? dn - (size_t)objoff : OBJ_MAX;
    out = malloc(len + 1);
    if (out) {
      memcpy(out, data + objoff, len);
      out[len] = '\0';
      *n = len;
      *d = out;
    }
  }
  free(data);
  return out;
}

/* a classic table's entry for num: 1/0 */
static int table_find(const PDF *f, long long at, long long num,
                      long long *off) {
  char b[64];
  for (int sub = 0; sub < 4096; sub++) {
    size_t n = ctui_wm_meta_src_read(f->s, at, b, sizeof b - 1);
    b[n] = '\0';
    const char *p = b, *e = b + n;
    TOK a = next(&p, e), c = next(&p, e);
    if (a.t != T_NUM || c.t != T_NUM) {
      return 0; /* "trailer" */
    }
    /* the entries start after the line */
    long long rows = at + (p - b);
    char ch;
    while (ctui_wm_meta_src_read(f->s, rows, &ch, 1) == 1 &&
           (ch == ' ' || ch == '\r' || ch == '\n')) {
      rows++;
    }
    if (num >= a.num && num < a.num + c.num) {
      char ent[21];
      if (ctui_wm_meta_src_read(f->s, rows + (num - a.num) * 20, ent, 20) !=
          20) {
        return 0;
      }
      ent[20] = '\0';
      if (ent[17] != 'n') {
        return -1; /* free: it's gone */
      }
      *off = strtoll(ent, NULL, 10);
      return 1;
    }
    if (c.num < 0 || c.num > 1 << 24) {
      return 0;
    }
    at = rows + c.num * 20;
  }
  return 0;
}

static unsigned long long field(const unsigned char *p, int w) {
  unsigned long long v = 0;
  for (int i = 0; i < w; i++) {
    v = v << 8 | p[i];
  }
  return v;
}

/* an xref stream's entry for num: 1 in the file, 2 compressed, -1 free,
 * 0 not in it */
static int stream_find(const PDF *f, long long at, long long num,
                       long long *off, long long *idx) {
  size_t n;
  const char *d;
  char *b = obj_at(f, at, &n, &d);
  if (!b) {
    return 0;
  }
  TOK v, w;
  long long ref;
  int W[3] = {0, 0, 0}, rc = 0;
  if (dict_get(d, b + n, "W", &v, &ref) == 0 && v.t == T_OPEN) {
    const char *p = v.p, *e = b + n;
    next(&p, e);
    for (int i = 0; i < 3; i++) {
      w = next(&p, e);
      W[i] = w.t == T_NUM && w.num >= 0 && w.num <= 8 ? (int)w.num : 0;
    }
  }
  long long ranges[64][2];
  int nr = 0;
  if (dict_get(d, b + n, "Index", &v, &ref) == 0 && v.t == T_OPEN) {
    const char *p = v.p, *e = b + n;
    next(&p, e);
    for (; nr < 64; nr++) {
      TOK s0 = next(&p, e), c = next(&p, e);
      if (s0.t != T_NUM || c.t != T_NUM) {
        break;
      }
      ranges[nr][0] = s0.num;
      ranges[nr][1] = c.num;
    }
  } else if (dict_get(d, b + n, "Size", &v, &ref) == 0 && v.t == T_NUM) {
    ranges[0][0] = 0;
    ranges[0][1] = v.num;
    nr = 1;
  }
  size_t dn, row = (size_t)W[0] + (size_t)W[1] + (size_t)W[2];
  unsigned char *data = row ? stream(f, d, b + n, at + (d - b), &dn, 4) : NULL;
  long long base = 0;
  for (int i = 0; data && i < nr; i++) {
    if (num >= ranges[i][0] && num < ranges[i][0] + ranges[i][1]) {
      size_t at_row = (size_t)(base + num - ranges[i][0]) * row;
      if (at_row + row <= dn) {
        const unsigned char *e = data + at_row;
        unsigned long long type = W[0] ? field(e, W[0]) : 1;
        unsigned long long a = field(e + W[0], W[1]);
        unsigned long long c = field(e + W[0] + W[1], W[2]);
        rc = type == 1 ? 1 : type == 2 ? 2 : -1;
        *off = (long long)a;
        *idx = (long long)c;
      }
      break;
    }
    base += ranges[i][1];
  }
  free(data);
  free(b);
  return rc;
}

static int locate(const PDF *f, long long num, long long *off, long long *idx) {
  for (int i = 0; i < f->nxref; i++) {
    char b[8] = "";
    ctui_wm_meta_src_read(f->s, f->xref[i], b, 4);
    int rc = !memcmp(b, "xref", 4) ? table_find(f, f->xref[i] + 4, num, off)
                                   : stream_find(f, f->xref[i], num, off, idx);
    if (rc) {
      return rc < 0 ? 0 : rc;
    }
  }
  return 0;
}

/* the section at at: its trailer (a table's, or the stream's dictionary)
 * malloc'd, and its /Prev */
static char *section(const PDF *f, long long at, size_t *n, long long *prev) {
  char *b = NULL;
  const char *d = NULL;
  char head[8] = "";
  ctui_wm_meta_src_read(f->s, at, head, 4);
  *prev = -1;
  if (!memcmp(head, "xref", 4)) {
    /* the table's rows, then "trailer": looked for past them */
    long long p = at;
    char buf[4096];
    for (int i = 0; i < 1 << 16; i++, p += (long long)sizeof buf - 8) {
      size_t k = ctui_wm_meta_src_read(f->s, p, buf, sizeof buf);
      char *t = k >= 7 ? memmem(buf, k, "trailer", 7) : NULL;
      if (t) {
        b = malloc(OBJ_MAX + 1);
        if (!b) {
          return NULL;
        }
        *n = ctui_wm_meta_src_read(f->s, p + (t - buf) + 7, b, OBJ_MAX);
        b[*n] = '\0';
        d = b;
        break;
      }
      if (k < sizeof buf) {
        return NULL;
      }
    }
  } else {
    b = obj_at(f, at, n, &d);
  }
  if (!b) {
    return NULL;
  }
  TOK v;
  long long ref;
  if (dict_get(d, b + *n, "Prev", &v, &ref) == 0 && v.t == T_NUM) {
    *prev = v.num;
  }
  if (d != b) {
    memmove(b, d, (size_t)(b + *n - d) + 1);
    *n -= (size_t)(d - b);
  }
  return b;
}

/* the last startxref's number */
static long long startxref(const META_SRC *s) {
  char tail[2049];
  long long from = s->size > 2048 ? s->size - 2048 : 0;
  size_t n = ctui_wm_meta_src_read(s, from, tail, 2048);
  tail[n] = '\0';
  const char *hit = NULL;
  for (const char *p = tail;
       (p = memmem(p, n - (size_t)(p - tail), "startxref", 9)) != NULL;
       p += 9) {
    hit = p;
  }
  if (!hit) {
    return -1;
  }
  const char *p = hit + 9, *e = tail + n;
  TOK v = next(&p, e);
  return v.t == T_NUM && v.num >= 0 && v.num < s->size ? v.num : -1;
}

static void info(const PDF *f, META_REC *r, const char *d, const char *e) {
  static const struct {
    const char *key;
    int field;
  } KEYS[] = {{"Title", META_TITLE},
              {"Author", META_AUTHOR},
              {"Keywords", META_TAG},
              {"CreationDate", META_DATE}};
  for (size_t i = 0; i < sizeof KEYS / sizeof *KEYS; i++) {
    TOK v;
    long long ref;
    char t[1024];
    if (dict_get(d, e, KEYS[i].key, &v, &ref) != 0) {
      continue;
    }
    char *b = NULL;
    if (ref >= 0) { /* an indirect string: Apple's Quartz writes them */
      size_t n;
      const char *od;
      b = object(f, ref, &n, &od, 1);
      v = b ? next(&od, b + n) : (TOK){T_END, NULL, 0, 0};
    }
    if (v.t == T_STR || v.t == T_HEX) {
      str_text(&v, t, sizeof t);
    } else {
      t[0] = '\0';
    }
    free(b);
    if (KEYS[i].field == META_DATE) {
      /* D:YYYYMMDDHHmmSS...: the day */
      const char *c = !strncmp(t, "D:", 2) ? t + 2 : t;
      char day[16];
      size_t k = 0;
      while (c[k] >= '0' && c[k] <= '9' && k < 8) {
        k++;
      }
      if (k < 4) {
        continue;
      }
      snprintf(day, sizeof day, "%.4s%s%.2s%s%.2s", c, k >= 6 ? "-" : "",
               k >= 6 ? c + 4 : "", k >= 8 ? "-" : "", k >= 8 ? c + 6 : "");
      ctui_wm_meta_text(r, META_DATE, day, strlen(day));
    } else {
      ctui_wm_meta_text(r, KEYS[i].field, t, strlen(t));
    }
  }
}

/* the catalog's page tree root's /Count */
static void pages(PDF *f, META_REC *r, long long root) {
  size_t n;
  const char *d;
  char *b = object(f, root, &n, &d, 0);
  TOK v;
  long long ref;
  if (!b || dict_get(d, b + n, "Pages", &v, &ref) != 0 || ref < 0) {
    free(b);
    return;
  }
  free(b);
  b = object(f, ref, &n, &d, 0);
  if (b && dict_get(d, b + n, "Count", &v, &ref) == 0 && v.t == T_NUM &&
      ref < 0 && v.num >= 0 && v.num < 1 << 24) {
    ctui_wm_meta_num(r, META_PAGES, v.num);
  }
  free(b);
}

/* what the newest trailer points at: Info (unless it's encrypted) and the
 * catalog's page tree */
static void from_trailer(PDF *f, META_REC *r) {
  TOK v;
  long long ref;
  const char *te = f->trailer + f->trailer_n;
  f->encrypted = dict_get(f->trailer, te, "Encrypt", &v, &ref) == 0;
  if (!f->encrypted && dict_get(f->trailer, te, "Info", &v, &ref) == 0 &&
      ref >= 0) {
    size_t n;
    const char *d;
    char *b = object(f, ref, &n, &d, 0);
    if (b) {
      info(f, r, d, b + n);
    }
    free(b);
  }
  if (dict_get(f->trailer, te, "Root", &v, &ref) == 0 && ref >= 0) {
    pages(f, r, ref);
  }
}

/* a linearized file says its page count first (an encrypted one's page
 * tree may sit in object streams, which are encrypted too) */
static void linearized(META_REC *r, const char *head, size_t hn) {
  const char *d = memmem(head, hn, "/Linearized", 11);
  while (d && d > head && !(d[0] == '<' && d[1] == '<')) {
    d--;
  }
  TOK v;
  long long ref;
  if (d && d[0] == '<' && dict_get(d, head + hn, "N", &v, &ref) == 0 &&
      v.t == T_NUM && ref < 0 && v.num > 0 && v.num < 1 << 24) {
    ctui_wm_meta_num(r, META_PAGES, v.num);
  }
}

int ctui_wm_meta_pdf(META_REC *r, const META_SRC *s) {
  char head[1025];
  size_t hn = ctui_wm_meta_src_read(s, 0, head, 1024);
  head[hn] = '\0';
  if (hn < 8 || !memmem(head, hn, "%PDF-", 5)) {
    return -1;
  }
  PDF f = {.s = s};
  long long at = startxref(s);
  for (; at >= 0 && f.nxref < SECTIONS_MAX; f.nxref++) {
    int seen = 0;
    for (int i = 0; i < f.nxref; i++) {
      seen |= f.xref[i] == at;
    }
    if (seen) {
      break; /* a /Prev loop */
    }
    f.xref[f.nxref] = at;
    size_t n;
    long long prev;
    char *t = section(&f, at, &n, &prev);
    if (!t) {
      break;
    }
    if (!f.trailer) {
      f.trailer = t;
      f.trailer_n = n;
    } else {
      free(t);
    }
    at = prev;
  }
  if (f.trailer) {
    from_trailer(&f, r);
    free(f.trailer);
  }
  if (!r->v[META_PAGES].has) {
    linearized(r, head, hn);
  }
  return 0; /* a PDF, whatever could be read of it */
}
