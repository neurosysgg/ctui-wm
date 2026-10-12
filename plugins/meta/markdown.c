/* markdown (meta.h): its front matter -- YAML between "---" lines (Jekyll,
 * Obsidian, ...) or TOML between "+++" lines (Hugo) -- the plain way:
 * top-level `key: value` / `key = value`, flow lists `[a, b]` and YAML's
 * block lists (`- a` lines), quotes taken off. title, author, date and
 * tags become fields, every key's line goes into fm. Without a title, the
 * first heading is one (outside code fences). Only the head is read. */
#include "meta.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* what's read of a note: its front matter and first heading are near the
 * top */
#define MD_HEAD (64 * 1024)

/* the fields front matter keys mean (others only in fm) */
static const struct {
  const char *key;
  int field;
} KEYS[] = {
    {"title", META_TITLE},  {"author", META_AUTHOR}, {"authors", META_AUTHOR},
    {"date", META_DATE},    {"created", META_DATE},  {"tags", META_TAG},
    {"tag", META_TAG},      {"keywords", META_TAG},  {"categories", META_TAG},
    {"category", META_TAG},
};

typedef struct {
  char *b;
  size_t n, cap;
} BUF;

static void buf_add(BUF *b, const char *s, size_t n) {
  if (b->n + n + 1 > b->cap) {
    size_t cap = b->cap ? b->cap : 256;
    while (cap < b->n + n + 1) {
      cap *= 2;
    }
    char *p = cap <= META_BLOCK_MAX ? realloc(b->b, cap) : NULL;
    if (!p) {
      return;
    }
    b->b = p;
    b->cap = cap;
  }
  if (!b->b) {
    return;
  }
  memcpy(b->b + b->n, s, n);
  b->n += n;
  b->b[b->n] = '\0';
}

static const char *trim(const char *s, const char *e, const char **end) {
  while (s < e && (*s == ' ' || *s == '\t')) {
    s++;
  }
  while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) {
    e--;
  }
  *end = e;
  return s;
}

/* a scalar with its quotes off (YAML's comment after it too) */
static const char *unquote(const char *s, const char *e, const char **end) {
  s = trim(s, e, &e);
  if (e - s >= 2 && (*s == '"' || *s == '\'') && e[-1] == *s) {
    *end = e - 1;
    return s + 1;
  }
  for (const char *c = s; c < e; c++) {
    if (*c == '#' && (c == s || c[-1] == ' ')) {
      e = c;
      break;
    }
  }
  return trim(s, e, end);
}

/* the field key means (-1: none) */
static int field_of(const char *k, size_t n) {
  for (size_t i = 0; i < sizeof KEYS / sizeof *KEYS; i++) {
    if (strlen(KEYS[i].key) == n && !strncasecmp(KEYS[i].key, k, n)) {
      return KEYS[i].field;
    }
  }
  return -1;
}

typedef struct {
  BUF fm;                /* every key: its line */
  BUF val[META_NFIELDS]; /* the fields' values, a list's joined by ", " */
  int field; /* the key now being read (a block list's): -1 none of ours,
              * -2 a block scalar (| or >) */
  int items; /* its values so far */
  int table; /* TOML: past a [table] */
} FM;

/* one value of the key now being read */
static void value(FM *f, const char *s, const char *e) {
  s = unquote(s, e, &e);
  if (s == e) {
    return;
  }
  buf_add(&f->fm, f->items ? ", " : " ", f->items ? 2 : 1);
  buf_add(&f->fm, s, (size_t)(e - s));
  BUF *v = f->field >= 0 ? &f->val[f->field] : NULL;
  /* a list: tags' items, tags: and categories: both; else the first */
  if (v && v->n && (f->field == META_TAG || f->field == META_AUTHOR)) {
    buf_add(v, ", ", 2);
    buf_add(v, s, (size_t)(e - s));
  } else if (v && !v->n) {
    buf_add(v, s, (size_t)(e - s));
  }
  f->items++;
}

/* a flow list's items: [a, "b, c", d] */
static void flow(FM *f, const char *s, const char *e) {
  const char *a = s;
  char q = 0;
  for (const char *c = s; c <= e; c++) {
    if (c < e && q) {
      q = *c == q ? 0 : q;
    } else if (c < e && (*c == '"' || *c == '\'')) {
      q = *c;
    } else if (c == e || *c == ',') {
      value(f, a, c);
      a = c + 1;
    }
  }
}

/* one line of the front matter (toml: `=` between key and value) */
static void line(FM *f, const char *s, const char *e, int toml) {
  const char *t = trim(s, e, &e);
  if (t == e || *t == '#') {
    return;
  }
  if (s < t && f->field == -2) { /* a block scalar's text */
    return;
  }
  if (!toml && *t == '-' && (t + 1 == e || t[1] == ' ')) {
    value(f, t + 1, e); /* an item of the block list above */
    return;
  }
  if (toml && *t == '[') { /* a table: its keys are its own, not the note's */
    f->table = 1;
    return;
  }
  if (s < t || f->table) { /* a nested mapping's */
    return;
  }
  const char *colon = memchr(t, toml ? '=' : ':', (size_t)(e - t)), *ke;
  if (!colon) {
    return;
  }
  const char *k = unquote(t, colon, &ke);
  if (k == ke) {
    return;
  }
  if (f->fm.n) {
    buf_add(&f->fm, "\n", 1);
  }
  buf_add(&f->fm, k, (size_t)(ke - k));
  buf_add(&f->fm, ":", 1);
  f->field = field_of(k, (size_t)(ke - k));
  f->items = 0;
  const char *v = trim(colon + 1, e, &e);
  if (v < e && *v == '[' && e[-1] == ']') {
    flow(f, v + 1, e - 1);
  } else if (v < e && (*v == '|' || *v == '>')) {
    f->field = -2;
  } else {
    value(f, v, e);
  }
}

/* the front matter at the head's start: where it ends (0: none) */
static size_t front_matter(FM *f, const char *h, size_t n) {
  size_t at = 0;
  if (n >= 3 && !memcmp(h, "\xEF\xBB\xBF", 3)) {
    at = 3;
  }
  int toml = n - at >= 4 && !memcmp(h + at, "+++", 3);
  if (n - at < 4 || (memcmp(h + at, "---", 3) && !toml) ||
      (h[at + 3] != '\n' && h[at + 3] != '\r')) {
    return 0;
  }
  const char *fence = toml ? "+++" : "---";
  const char *p = memchr(h + at, '\n', n - at);
  f->field = -1;
  while (p && p < h + n) {
    const char *s = p + 1, *e = memchr(s, '\n', (size_t)(h + n - s));
    if (!e) {
      e = h + n;
    }
    const char *te;
    const char *t = trim(s, e, &te);
    if (t == s && te - t == 3 &&
        (!memcmp(t, fence, 3) || (!toml && !memcmp(t, "...", 3)))) {
      return (size_t)(e - h);
    }
    line(f, s, e, toml);
    p = e < h + n ? e : NULL;
  }
  return 0; /* never closed: not front matter */
}

/* the first heading after at: "# Title" (any level) or a line underlined
 * with = or -, outside fenced code */
static void heading(META_REC *r, const char *h, size_t n, size_t at) {
  const char *prev = NULL, *prev_e = NULL;
  int fenced = 0;
  for (const char *s = h + at; s < h + n;) {
    const char *e = memchr(s, '\n', (size_t)(h + n - s)), *te;
    if (!e) {
      e = h + n;
    }
    const char *t = trim(s, e, &te);
    if (te - t >= 3 && (!memcmp(t, "```", 3) || !memcmp(t, "~~~", 3))) {
      fenced = !fenced;
      prev = NULL;
    } else if (!fenced && t < te && *t == '#' && t - s < 4) {
      const char *c = t;
      while (c < te && *c == '#') {
        c++;
      }
      if (c - t <= 6 && (c == te || *c == ' ')) {
        while (te > c && (te[-1] == '#' || te[-1] == ' ')) {
          te--;
        }
        c = trim(c, te, &te);
        if (c < te) {
          ctui_wm_meta_text(r, META_TITLE, c, (size_t)(te - c));
          return;
        }
      }
    } else if (!fenced && prev && t < te && (*t == '=' || *t == '-') &&
               t - s < 4) {
      const char *c = t;
      while (c < te && *c == *t) {
        c++;
      }
      if (c == te) {
        ctui_wm_meta_text(r, META_TITLE, prev, (size_t)(prev_e - prev));
        return;
      }
    }
    if (!fenced) {
      prev = t < te && t - s < 4 ? t : NULL;
      prev_e = te;
    }
    s = e + 1;
  }
}

int ctui_wm_meta_markdown(META_REC *r, const META_SRC *s) {
  char *h = malloc(MD_HEAD);
  if (!h) {
    return -1;
  }
  size_t n = ctui_wm_meta_src_read(s, 0, h, MD_HEAD);
  FM f = {0};
  size_t end = front_matter(&f, h, n);
  for (int i = 0; i < META_NFIELDS; i++) {
    if (end && f.val[i].n) {
      ctui_wm_meta_text(r, i, f.val[i].b, f.val[i].n);
    }
    free(f.val[i].b);
  }
  if (end && f.fm.n) {
    ctui_wm_meta_text(r, META_FM, f.fm.b, f.fm.n);
  }
  free(f.fm.b);
  if (!r->text[META_TITLE]) {
    heading(r, h, n, end);
  }
  free(h);
  return 0;
}
