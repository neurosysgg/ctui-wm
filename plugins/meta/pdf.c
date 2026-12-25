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

static int is_space(char ch) {
  return ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t' || ch == '\f' ||
         ch == '\0';
}

static int is_delim(char ch) { return strchr("()<>[]{}/%", ch) != NULL; }

/* the token at *cur_at (up to `end`), *cur_at past it */
static TOK next(const char **cur_at, const char *end) {
  TOK token = {T_END, NULL, 0, 0};
  const char *text = *cur_at;

  for (;;) {
    while (text < end && is_space(*text)) {
      text++;
    }

    if (text < end && *text == '%') {
      /* a comment */
      while (text < end && *text != '\n' && *text != '\r') {
        text++;
      }

      continue;
    }

    break;
  }

  if (text >= end) {
    *cur_at = text;
    return token;
  }

  if (*text == '/') {
    const char *start = ++text;
    while (text < end && !is_space(*text) && !is_delim(*text)) {
      text++;
    }

    token = (TOK){T_NAME, start, (size_t)(text - start), 0};
  }

  else if (*text == '(') {
    const char *start = ++text;
    int depth = 1;

    for (; text < end && depth; text++) {
      if (*text == '\\') {
        text++;
      }

      else if (*text == '(') {
        depth++;
      }

      else if (*text == ')') {
        depth--;
      }
    }

    token = (TOK){T_STR, start, (size_t)(text - start - (depth ? 0 : 1)), 0};
  }

  else if (*text == '<' && text + 1 < end && text[1] == '<') {
    text += 2;
    token.t = T_OPEN;
  }

  else if (*text == '>' && text + 1 < end && text[1] == '>') {
    text += 2;
    token.t = T_CLOSE;
  }

  else if (*text == '<') {
    const char *start = ++text;
    while (text < end && *text != '>') {
      text++;
    }

    token = (TOK){T_HEX, start, (size_t)(text - start), 0};
    text += text < end;
  }

  else if (*text == '[' || *text == '{') {
    text++;
    token.t = T_OPEN;
  }

  else if (*text == ']' || *text == '}') {
    text++;
    token.t = T_CLOSE;
  }

  else {
    const char *start = text;
    while (text < end && !is_space(*text) && !is_delim(*text)) {
      text++;
    }

    if (text == start) {
      /* a stray ) or > */
      text++;
    }

    token = (TOK){T_WORD, start, (size_t)(text - start), 0};
    int num = text > start;

    for (const char *c = start; c < text && num; c++) {
      num = (*c >= '0' && *c <= '9') || *c == '-' || *c == '+' || *c == '.';
    }

    if (num) {
      token.t = T_NUM;
      token.num = strtoll(start, NULL, 10);
    }
  }

  *cur_at = text;
  return token;
}

/* in the dictionary starting at `dict` (its <<), key's value: its first token
 * in *token, and a reference's object number in *ref (else -1). 0, or -1 */
static int dict_get(const char *dict, const char *end, const char *key,
                    TOK *token, long long *ref) {
  const char *cur = dict;
  if (next(&cur, end).t != T_OPEN) {
    return -1;
  }

  size_t len = strlen(key);
  int depth = 1;

  for (int i = 0; i < 1 << 14 && depth > 0; i++) {
    TOK tok = next(&cur, end);
    if (tok.t == T_END) {
      return -1;
    }

    if (tok.t == T_OPEN || tok.t == T_CLOSE) {
      depth += tok.t == T_OPEN ? 1 : -1;
      continue;
    }

    if (depth != 1 || tok.t != T_NAME || tok.n != len ||
        memcmp(tok.p, key, len)) {
      continue;
    }

    const char *at = cur;
    *token = next(&cur, end);
    *ref = -1;

    if (token->t == T_NUM) {
      /* N G R */
      const char *query = cur;
      TOK gen_tok = next(&query, end);
      TOK ref_tok = next(&query, end);

      if (gen_tok.t == T_NUM && ref_tok.t == T_WORD && ref_tok.n == 1 &&
          ref_tok.p[0] == 'R') {
        *ref = token->num;
      }
    }

    if (token->t == T_OPEN) {
      token->p = at; /* a dictionary or an array: where it starts */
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
static void pdfdoc_text(char *out, size_t cap, const unsigned char *bytes,
                        size_t len) {
  size_t off = 0;
  size_t w;
  int utf8 = 1;

  for (size_t i = 0; i < len && utf8; i += w) {
    w = meta_utf8_len(bytes + i, len - i);
    utf8 = w > 0;
  }

  if (utf8) {
    meta_tag_text(out, cap, bytes, len);
    return;
  }

  for (size_t i = 0; i < len && bytes[i]; i++) {
    uint32_t codepoint = bytes[i];
    if (codepoint >= 0x18 && codepoint <= 0x1F) {
      codepoint = PDFDOC_18[codepoint - 0x18];
    }

    else if (codepoint >= 0x80 && codepoint <= 0xA0) {
      codepoint = PDFDOC_80[codepoint - 0x80];
    }

    char text[4];
    w = meta_utf8_put(text, codepoint);

    if (off + w >= cap) {
      break;
    }

    memcpy(out + off, text, w);
    off += w;
  }

  out[off] = '\0';
}

/* a string token's text as UTF-8: UTF-16BE after its BOM, else
 * PDFDocEncoding */
static void str_text(const TOK *token, char *out, size_t cap) {
  unsigned char raw[1024];
  size_t len = 0;

  if (token->t == T_HEX) {
    int hi = -1;
    for (size_t i = 0; i < token->n && len < sizeof raw; i++) {
      char ch = token->p[i];
      int digit = ch >= '0' && ch <= '9'   ? ch - '0'
                  : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
                  : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                           : -1;

      if (digit < 0) {
        continue;
      }

      if (hi < 0) {
        hi = digit;
      }

      else {
        raw[len++] = (unsigned char)(hi << 4 | digit);
        hi = -1;
      }
    }

    if (hi >= 0 && len < sizeof raw) {
      raw[len++] = (unsigned char)(hi << 4);
    }
  }

  else {
    for (size_t i = 0; i < token->n && len < sizeof raw; i++) {
      char byte = token->p[i];
      if (byte != '\\' || i + 1 >= token->n) {
        raw[len++] = (unsigned char)byte;
        continue;
      }

      byte = token->p[++i];
      if (byte >= '0' && byte <= '7') {
        int octal = 0;
        for (int k = 0;
             k < 3 && i < token->n && token->p[i] >= '0' && token->p[i] <= '7';
             k++, i++) {
          octal = octal * 8 + token->p[i] - '0';
        }

        i--;
        raw[len++] = (unsigned char)octal;
      }

      else if (byte == '\r' || byte == '\n') {
        /* a line continued */
        if (byte == '\r' && i + 1 < token->n && token->p[i + 1] == '\n') {
          i++;
        }
      }

      else {
        raw[len++] = (unsigned char)(byte == 'n'   ? '\n'
                                     : byte == 'r' ? '\r'
                                     : byte == 't' ? '\t'
                                     : byte == 'b' ? '\b'
                                     : byte == 'f' ? '\f'
                                                   : byte);
      }
    }
  }

  if (len >= 2 && raw[0] == 0xFE && raw[1] == 0xFF) {
    meta_utf16_text(out, cap, raw + 2, len - 2, 0, 0);
  }

  else if (len >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF) {
    meta_tag_text(out, cap, raw + 3, len - 3); /* PDF 2.0's UTF-8 */
  }

  else {
    pdfdoc_text(out, cap, raw, len);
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
 * 10-15): in place, `len` becomes the rows' bytes without their filter byte */
static void unpredict(unsigned char *b, size_t *len, int cols) {
  size_t row = (size_t)cols + 1;
  size_t rows = *len / row;
  size_t off = 0;
  unsigned char *prev = NULL;

  for (size_t r = 0; r < rows; r++) {
    unsigned char *in = b + r * row;
    unsigned char filter = in[0];
    unsigned char *out = b + off;

    for (int i = 0; i < cols; i++) {
      unsigned a = i ? out[i - 1] : 0;
      unsigned up = prev ? prev[i] : 0;
      unsigned up_left = i && prev ? prev[i - 1] : 0;
      unsigned x = in[i + 1];
      int pa = abs((int)up - (int)up_left);
      int pb = abs((int)a - (int)up_left);
      int dist_c = abs((int)a + (int)up - 2 * (int)up_left);
      unsigned pred = filter == 1   ? a
                      : filter == 2 ? up
                      : filter == 3 ? (a + up) / 2
                      : filter == 4 ? (pa <= pb && pa <= dist_c ? a
                                       : pb <= dist_c           ? up
                                                                : up_left)
                                    : 0;

      out[i] = (unsigned char)(x + pred);
    }

    prev = out;
    off += (size_t)cols;
  }

  *len = off;
}

static char *object(const PDF *pdf, long long num, size_t *size,
                    const char **dict_out, int depth);

/* object ref's value, if it's a number (an indirect /Length) */
static int indirect_num(const PDF *pdf, long long ref, int depth,
                        long long *out) {
  size_t len;
  const char *obj_text;
  char *buf = object(pdf, ref, &len, &obj_text, depth + 1);
  TOK token = {T_END, NULL, 0, 0};

  if (buf) {
    token = next(&obj_text, buf + len);
  }

  free(buf);
  *out = token.num;
  return token.t == T_NUM ? 0 : -1;
}

/* the stream of the object whose dictionary is `dict` (read at off in the
 * file: its data follows "stream"), decoded: malloc'd, or NULL */
static unsigned char *stream(const PDF *pdf, const char *dict, const char *end,
                             long long off, size_t *size, int depth) {
  TOK token;
  long long ref;
  long long len_num;

  if (dict_get(dict, end, "Length", &token, &ref) != 0 || token.t != T_NUM) {
    return NULL;
  }

  len_num = token.num;
  if (ref >= 0 && (depth > 4 || indirect_num(pdf, ref, depth, &len_num) != 0)) {
    return NULL;
  }

  if (len_num <= 0 || len_num > STREAM_MAX) {
    return NULL;
  }

  size_t len = (size_t)len_num;
  const char *keyword = NULL;

  for (const char *c = dict; c + 6 <= end; c++) {
    if (!memcmp(c, "stream", 6)) {
      keyword = c + 6;
      break;
    }
  }

  if (!keyword) {
    return NULL;
  }

  keyword += keyword < end && *keyword == '\r';
  keyword += keyword < end && *keyword == '\n';
  /* none, or FlateDecode (alone or first of an array of one) */
  int flate = 0;

  if (dict_get(dict, end, "Filter", &token, &ref) == 0) {
    const char *cur = token.p;
    TOK name = token.t == T_OPEN ? (next(&cur, end), next(&cur, end)) : token;

    if (name.t != T_NAME || name.n != 11 || memcmp(name.p, "FlateDecode", 11)) {
      return NULL;
    }

    flate = 1;
  }

  unsigned char *raw =
      ctui_wm_meta_src_dup(pdf->s, off + (keyword - dict), len);
  if (!raw || !flate) {
    *size = raw ? len : 0;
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
  TOK parms;
  TOK pred;
  TOK tok;

  if (dict_get(dict, end, "DecodeParms", &parms, &pref) == 0 &&
      parms.t == T_OPEN &&
      dict_get(parms.p, end, "Predictor", &pred, &pref) == 0 &&
      pred.t == T_NUM && pred.num >= 10) {
    if (dict_get(parms.p, end, "Columns", &tok, &pref) == 0 && tok.t == T_NUM &&
        tok.num > 0 && tok.num < 256) {
      cols = (int)tok.num;
    }

    unpredict(out, &got, cols);
  }

  *size = got;
  return out;
}

/* the object at off: its text read (malloc'd, *len bytes), `dict_out` at its
 * dictionary (or whatever follows "obj"); NULL if it isn't one */
static char *obj_at(const PDF *pdf, long long off, size_t *len,
                    const char **dict_out) {
  char *text = malloc(OBJ_MAX + 1);
  if (!text) {
    return NULL;
  }

  *len = ctui_wm_meta_src_read(pdf->s, off, text, OBJ_MAX);
  text[*len] = '\0';
  const char *cur = text;
  const char *end = text + *len;
  TOK number = next(&cur, end);
  TOK token = next(&cur, end);
  TOK tok = next(&cur, end);

  if (number.t != T_NUM || token.t != T_NUM || tok.t != T_WORD || tok.n != 3 ||
      memcmp(tok.p, "obj", 3)) {
    free(text);
    return NULL;
  }

  *dict_out = cur;
  return text;
}

/* where object num is: 1 at *off in the file, 2 in object stream *off at
 * index *idx, 0 not found. The sections newest first: the first to list it
 * says. */
static int locate(const PDF *pdf, long long num, long long *off,
                  long long *idx);

/* object num's text into a malloc'd buffer (*size bytes), `dict_out` its
 * start */
static char *object(const PDF *pdf, long long num, size_t *size,
                    const char **dict_out, int depth) {
  if (depth > 6) {
    return NULL;
  }

  long long off = 0;
  long long idx = 0;
  int where = locate(pdf, num, &off, &idx);

  if (where == 1) {
    return obj_at(pdf, off, size, dict_out);
  }

  if (where != 2) {
    return NULL;
  }

  /* an object stream: /N pairs of numbers, then the objects from /First */
  size_t stream_len;
  size_t dir_len;
  const char *stream_dict;
  char *sub_text = object(pdf, off, &stream_len, &stream_dict, depth + 1);

  if (!sub_text) {
    return NULL;
  }

  TOK token;
  long long ref;
  long long first = -1;
  long long count = -1;

  if (dict_get(stream_dict, sub_text + stream_len, "First", &token, &ref) ==
          0 &&
      token.t == T_NUM) {
    first = token.num;
  }

  if (dict_get(stream_dict, sub_text + stream_len, "N", &token, &ref) == 0 &&
      token.t == T_NUM) {
    count = token.num;
  }

  long long objoff = -1;
  /* where its stream starts is where it is in the file: found again */
  long long soff;
  long long sidx;
  unsigned char *data = NULL;

  if (locate(pdf, off, &soff, &sidx) == 1) {
    data = stream(pdf, stream_dict, sub_text + stream_len,
                  soff + (stream_dict - sub_text), &dir_len, depth + 1);
  }

  free(sub_text);
  if (!data || first < 0 || (size_t)first > dir_len || idx >= count) {
    free(data);
    return NULL;
  }

  const char *cur = (const char *)data;
  const char *end = (const char *)data + first;

  for (long long i = 0; i <= idx; i++) {
    TOK tok = next(&cur, end);
    TOK obj_tok = next(&cur, end);

    if (tok.t != T_NUM || obj_tok.t != T_NUM) {
      break;
    }

    if (i == idx && tok.num == num) {
      objoff = first + obj_tok.num;
    }
  }

  char *out = NULL;
  if (objoff >= first && (size_t)objoff < dir_len) {
    size_t len =
        dir_len - (size_t)objoff < OBJ_MAX ? dir_len - (size_t)objoff : OBJ_MAX;
    out = malloc(len + 1);

    if (out) {
      memcpy(out, data + objoff, len);
      out[len] = '\0';
      *size = len;
      *dict_out = out;
    }
  }

  free(data);
  return out;
}

/* a classic table's entry for num: 1/0 */
static int table_find(const PDF *pdf, long long at, long long num,
                      long long *off) {
  char head[64];
  for (int sub = 0; sub < 4096; sub++) {
    size_t got = ctui_wm_meta_src_read(pdf->s, at, head, sizeof head - 1);
    head[got] = '\0';
    const char *cur = head;
    const char *end = head + got;
    TOK number = next(&cur, end);
    TOK token = next(&cur, end);

    if (number.t != T_NUM || token.t != T_NUM) {
      return 0; /* "trailer" */
    }

    /* the entries start after the line */
    long long rows = at + (cur - head);
    char ch;

    while (ctui_wm_meta_src_read(pdf->s, rows, &ch, 1) == 1 &&
           (ch == ' ' || ch == '\r' || ch == '\n')) {
      rows++;
    }

    if (num >= number.num && num < number.num + token.num) {
      char ent[21];
      if (ctui_wm_meta_src_read(pdf->s, rows + (num - number.num) * 20, ent,
                                20) != 20) {
        return 0;
      }

      ent[20] = '\0';
      if (ent[17] != 'n') {
        return -1; /* free: it's gone */
      }

      *off = strtoll(ent, NULL, 10);
      return 1;
    }

    if (token.num < 0 || token.num > 1 << 24) {
      return 0;
    }

    at = rows + token.num * 20;
  }

  return 0;
}

static unsigned long long field(const unsigned char *bytes, int w) {
  unsigned long long value = 0;
  for (int i = 0; i < w; i++) {
    value = value << 8 | bytes[i];
  }

  return value;
}

/* an xref stream's entry for num: 1 in the file, 2 compressed, -1 free,
 * 0 not in it */
static int stream_find(const PDF *pdf, long long at, long long num,
                       long long *off, long long *idx) {
  size_t len;
  const char *dict;
  char *text = obj_at(pdf, at, &len, &dict);

  if (!text) {
    return 0;
  }

  TOK token;
  TOK w;
  long long ref;
  int widths[3] = {0, 0, 0};
  int rc = 0;

  if (dict_get(dict, text + len, "W", &token, &ref) == 0 && token.t == T_OPEN) {
    const char *cur = token.p;
    const char *end = text + len;

    next(&cur, end);
    for (int i = 0; i < 3; i++) {
      w = next(&cur, end);
      widths[i] = w.t == T_NUM && w.num >= 0 && w.num <= 8 ? (int)w.num : 0;
    }
  }

  long long ranges[64][2];
  int new_row = 0;

  if (dict_get(dict, text + len, "Index", &token, &ref) == 0 &&
      token.t == T_OPEN) {
    const char *index_at = token.p;
    const char *end = text + len;

    next(&index_at, end);
    for (; new_row < 64; new_row++) {
      TOK first_tok = next(&index_at, end);
      TOK tok = next(&index_at, end);

      if (first_tok.t != T_NUM || tok.t != T_NUM) {
        break;
      }

      ranges[new_row][0] = first_tok.num;
      ranges[new_row][1] = tok.num;
    }
  }

  else if (dict_get(dict, text + len, "Size", &token, &ref) == 0 &&
           token.t == T_NUM) {
    ranges[0][0] = 0;
    ranges[0][1] = token.num;
    new_row = 1;
  }

  size_t dir_len;
  size_t row = (size_t)widths[0] + (size_t)widths[1] + (size_t)widths[2];
  unsigned char *data =
      row ? stream(pdf, dict, text + len, at + (dict - text), &dir_len, 4)
          : NULL;
  long long base = 0;

  for (int i = 0; data && i < new_row; i++) {
    if (num >= ranges[i][0] && num < ranges[i][0] + ranges[i][1]) {
      size_t at_row = (size_t)(base + num - ranges[i][0]) * row;
      if (at_row + row <= dir_len) {
        const unsigned char *stop = data + at_row;
        unsigned long long type = widths[0] ? field(stop, widths[0]) : 1;
        unsigned long long a = field(stop + widths[0], widths[1]);
        unsigned long long third =
            field(stop + widths[0] + widths[1], widths[2]);

        rc = type == 1 ? 1 : type == 2 ? 2 : -1;
        *off = (long long)a;
        *idx = (long long)third;
      }

      break;
    }

    base += ranges[i][1];
  }

  free(data);
  free(text);
  return rc;
}

static int locate(const PDF *pdf, long long num, long long *off,
                  long long *idx) {
  for (int i = 0; i < pdf->nxref; i++) {
    char buf[8] = "";
    ctui_wm_meta_src_read(pdf->s, pdf->xref[i], buf, 4);
    int rc = !memcmp(buf, "xref", 4)
                 ? table_find(pdf, pdf->xref[i] + 4, num, off)
                 : stream_find(pdf, pdf->xref[i], num, off, idx);

    if (rc) {
      return rc < 0 ? 0 : rc;
    }
  }

  return 0;
}

/* the section at at: its trailer (a table's, or the stream's dictionary)
 * malloc'd, and its /Prev */
static char *section(const PDF *pdf, long long at, size_t *len,
                     long long *prev) {
  char *bytes = NULL;
  const char *dict = NULL;
  char head[8] = "";

  ctui_wm_meta_src_read(pdf->s, at, head, 4);
  *prev = -1;

  if (!memcmp(head, "xref", 4)) {
    /* the table's rows, then "trailer": looked for past them */
    long long pos = at;
    char buf[4096];

    for (int i = 0; i < 1 << 16; i++, pos += (long long)sizeof buf - 8) {
      size_t got = ctui_wm_meta_src_read(pdf->s, pos, buf, sizeof buf);
      char *text = got >= 7 ? memmem(buf, got, "trailer", 7) : NULL;

      if (text) {
        bytes = malloc(OBJ_MAX + 1);
        if (!bytes) {
          return NULL;
        }

        *len = ctui_wm_meta_src_read(pdf->s, pos + (text - buf) + 7, bytes,
                                     OBJ_MAX);
        bytes[*len] = '\0';
        dict = bytes;
        break;
      }

      if (got < sizeof buf) {
        return NULL;
      }
    }
  }

  else {
    bytes = obj_at(pdf, at, len, &dict);
  }

  if (!bytes) {
    return NULL;
  }

  TOK token;
  long long ref;

  if (dict_get(dict, bytes + *len, "Prev", &token, &ref) == 0 &&
      token.t == T_NUM) {
    *prev = token.num;
  }

  if (dict != bytes) {
    memmove(bytes, dict, (size_t)(bytes + *len - dict) + 1);
    *len -= (size_t)(dict - bytes);
  }

  return bytes;
}

/* the last startxref's number */
static long long startxref(const META_SRC *source) {
  char tail[2049];
  long long from = source->size > 2048 ? source->size - 2048 : 0;
  size_t got = ctui_wm_meta_src_read(source, from, tail, 2048);
  tail[got] = '\0';
  const char *hit = NULL;

  for (const char *cur = tail;
       (cur = memmem(cur, got - (size_t)(cur - tail), "startxref", 9)) != NULL;
       cur += 9) {
    hit = cur;
  }

  if (!hit) {
    return -1;
  }

  const char *at = hit + 9;
  const char *end = tail + got;
  TOK token = next(&at, end);

  return token.t == T_NUM && token.num >= 0 && token.num < source->size
             ? token.num
             : -1;
}

static void info(const PDF *pdf, META_REC *record, const char *dict,
                 const char *end) {
  static const struct {
    const char *key;
    int field;
  } KEYS[] = {{"Title", META_TITLE},
              {"Author", META_AUTHOR},
              {"Keywords", META_TAG},
              {"CreationDate", META_DATE}};
  for (size_t i = 0; i < sizeof KEYS / sizeof *KEYS; i++) {
    TOK token;
    long long ref;
    char text[1024];

    if (dict_get(dict, end, KEYS[i].key, &token, &ref) != 0) {
      continue;
    }

    char *buf = NULL;
    if (ref >= 0) {
      /* an indirect string: Apple's Quartz writes them */
      size_t len;
      const char *obj_text;
      buf = object(pdf, ref, &len, &obj_text, 1);
      token = buf ? next(&obj_text, buf + len) : (TOK){T_END, NULL, 0, 0};
    }

    if (token.t == T_STR || token.t == T_HEX) {
      str_text(&token, text, sizeof text);
    }

    else {
      text[0] = '\0';
    }

    free(buf);
    if (KEYS[i].field == META_DATE) {
      /* D:YYYYMMDDHHmmSS...: the day */
      const char *cur = !strncmp(text, "D:", 2) ? text + 2 : text;
      char day[16];
      size_t slot = 0;

      while (cur[slot] >= '0' && cur[slot] <= '9' && slot < 8) {
        slot++;
      }

      if (slot < 4) {
        continue;
      }

      snprintf(day, sizeof day, "%.4s%s%.2s%s%.2s", cur, slot >= 6 ? "-" : "",
               slot >= 6 ? cur + 4 : "", slot >= 8 ? "-" : "",
               slot >= 8 ? cur + 6 : "");
      ctui_wm_meta_text(record, META_DATE, day, strlen(day));
    }

    else {
      ctui_wm_meta_text(record, KEYS[i].field, text, strlen(text));
    }
  }
}

/* the catalog's page tree root's /Count */
static void pages(PDF *pdf, META_REC *record, long long root) {
  size_t len;
  const char *dict;
  char *buf = object(pdf, root, &len, &dict, 0);
  TOK token;
  long long ref;

  if (!buf || dict_get(dict, buf + len, "Pages", &token, &ref) != 0 ||
      ref < 0) {
    free(buf);
    return;
  }

  free(buf);
  buf = object(pdf, ref, &len, &dict, 0);

  if (buf && dict_get(dict, buf + len, "Count", &token, &ref) == 0 &&
      token.t == T_NUM && ref < 0 && token.num >= 0 && token.num < 1 << 24) {
    ctui_wm_meta_num(record, META_PAGES, token.num);
  }

  free(buf);
}

/* what the newest trailer points at: Info (unless it's encrypted) and the
 * catalog's page tree */
static void from_trailer(PDF *pdf, META_REC *record) {
  TOK token;
  long long ref;
  const char *trailer_end = pdf->trailer + pdf->trailer_n;

  pdf->encrypted =
      dict_get(pdf->trailer, trailer_end, "Encrypt", &token, &ref) == 0;
  if (!pdf->encrypted &&
      dict_get(pdf->trailer, trailer_end, "Info", &token, &ref) == 0 &&
      ref >= 0) {
    size_t len;
    const char *dict;
    char *buf = object(pdf, ref, &len, &dict, 0);

    if (buf) {
      info(pdf, record, dict, buf + len);
    }

    free(buf);
  }

  if (dict_get(pdf->trailer, trailer_end, "Root", &token, &ref) == 0 &&
      ref >= 0) {
    pages(pdf, record, ref);
  }
}

/* a linearized file says its page count first (an encrypted one's page
 * tree may sit in object streams, which are encrypted too) */
static void linearized(META_REC *record, const char *head, size_t head_len) {
  const char *dict = memmem(head, head_len, "/Linearized", 11);
  while (dict && dict > head && !(dict[0] == '<' && dict[1] == '<')) {
    dict--;
  }

  TOK token;
  long long ref;

  if (dict && dict[0] == '<' &&
      dict_get(dict, head + head_len, "N", &token, &ref) == 0 &&
      token.t == T_NUM && ref < 0 && token.num > 0 && token.num < 1 << 24) {
    ctui_wm_meta_num(record, META_PAGES, token.num);
  }
}

int ctui_wm_meta_pdf(META_REC *record, const META_SRC *source) {
  char head[1025];
  size_t got = ctui_wm_meta_src_read(source, 0, head, 1024);

  head[got] = '\0';
  if (got < 8 || !memmem(head, got, "%PDF-", 5)) {
    return -1;
  }

  PDF pdf = {.s = source};
  long long at = startxref(source);

  for (; at >= 0 && pdf.nxref < SECTIONS_MAX; pdf.nxref++) {
    int seen = 0;
    for (int i = 0; i < pdf.nxref; i++) {
      seen |= pdf.xref[i] == at;
    }

    if (seen) {
      break; /* a /Prev loop */
    }

    pdf.xref[pdf.nxref] = at;
    size_t len;
    long long prev;
    char *text = section(&pdf, at, &len, &prev);

    if (!text) {
      break;
    }

    if (!pdf.trailer) {
      pdf.trailer = text;
      pdf.trailer_n = len;
    }

    else {
      free(text);
    }

    at = prev;
  }

  if (pdf.trailer) {
    from_trailer(&pdf, record);
    free(pdf.trailer);
  }

  if (!record->v[META_PAGES].has) {
    linearized(record, head, got);
  }

  return 0; /* a PDF, whatever could be read of it */
}
