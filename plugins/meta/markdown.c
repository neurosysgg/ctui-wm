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

static void buf_add(BUF *buf, const char *text, size_t len) {
  if (buf->n + len + 1 > buf->cap) {
    size_t cap = buf->cap ? buf->cap : 256;
    while (cap < buf->n + len + 1) {
      cap *= 2;
    }

    char *bytes = cap <= META_BLOCK_MAX ? realloc(buf->b, cap) : NULL;
    if (!bytes) {
      return;
    }

    buf->b = bytes;
    buf->cap = cap;
  }

  if (!buf->b) {
    return;
  }

  memcpy(buf->b + buf->n, text, len);
  buf->n += len;
  buf->b[buf->n] = '\0';
}

static const char *trim(const char *text, const char *stop, const char **end) {
  while (text < stop && (*text == ' ' || *text == '\t')) {
    text++;
  }

  while (stop > text &&
         (stop[-1] == ' ' || stop[-1] == '\t' || stop[-1] == '\r')) {
    stop--;
  }

  *end = stop;
  return text;
}

/* a scalar with its quotes off (YAML's comment after it too) */
static const char *unquote(const char *text, const char *stop,
                           const char **end) {
  text = trim(text, stop, &stop);
  if (stop - text >= 2 && (*text == '"' || *text == '\'') &&
      stop[-1] == *text) {
    *end = stop - 1;
    return text + 1;
  }

  for (const char *c = text; c < stop; c++) {
    if (*c == '#' && (c == text || c[-1] == ' ')) {
      stop = c;
      break;
    }
  }

  return trim(text, stop, end);
}

/* the field key means (-1: none) */
static int field_of(const char *key, size_t len) {
  for (size_t i = 0; i < sizeof KEYS / sizeof *KEYS; i++) {
    if (strlen(KEYS[i].key) == len && !strncasecmp(KEYS[i].key, key, len)) {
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
static void value(FM *manager, const char *text, const char *end) {
  text = unquote(text, end, &end);
  if (text == end) {
    return;
  }

  buf_add(&manager->fm, manager->items ? ", " : " ", manager->items ? 2 : 1);
  buf_add(&manager->fm, text, (size_t)(end - text));
  BUF *buf = manager->field >= 0 ? &manager->val[manager->field] : NULL;

  /* a list: tags' items, tags: and categories: both; else the first */
  if (buf && buf->n &&
      (manager->field == META_TAG || manager->field == META_AUTHOR)) {
    buf_add(buf, ", ", 2);
    buf_add(buf, text, (size_t)(end - text));
  }

  else if (buf && !buf->n) {
    buf_add(buf, text, (size_t)(end - text));
  }

  manager->items++;
}

/* a flow list's items: [a, "b, c", d] */
static void flow(FM *manager, const char *text, const char *end) {
  const char *item_at = text;
  char quote = 0;

  for (const char *c = text; c <= end; c++) {
    if (c < end && quote) {
      quote = *c == quote ? 0 : quote;
    }

    else if (c < end && (*c == '"' || *c == '\'')) {
      quote = *c;
    }

    else if (c == end || *c == ',') {
      value(manager, item_at, c);
      item_at = c + 1;
    }
  }
}

/* one line of the front matter (toml: `=` between key and value) */
static void line(FM *manager, const char *text, const char *end, int toml) {
  const char *str = trim(text, end, &end);
  if (str == end || *str == '#') {
    return;
  }

  if (text < str && manager->field == -2) {
    /* a block scalar's text */
    return;
  }

  if (!toml && *str == '-' && (str + 1 == end || str[1] == ' ')) {
    value(manager, str + 1, end); /* an item of the block list above */
    return;
  }

  if (toml && *str == '[') {
    /* a table: its keys are its own, not the note's */
    manager->table = 1;
    return;
  }

  if (text < str || manager->table) {
    /* a nested mapping's */
    return;
  }

  const char *colon = memchr(str, toml ? '=' : ':', (size_t)(end - str));
  const char *key_end;

  if (!colon) {
    return;
  }

  const char *key = unquote(str, colon, &key_end);
  if (key == key_end) {
    return;
  }

  if (manager->fm.n) {
    buf_add(&manager->fm, "\n", 1);
  }

  buf_add(&manager->fm, key, (size_t)(key_end - key));
  buf_add(&manager->fm, ":", 1);
  manager->field = field_of(key, (size_t)(key_end - key));
  manager->items = 0;
  const char *val = trim(colon + 1, end, &end);

  if (val < end && *val == '[' && end[-1] == ']') {
    flow(manager, val + 1, end - 1);
  }

  else if (val < end && (*val == '|' || *val == '>')) {
    manager->field = -2;
  }

  else {
    value(manager, val, end);
  }
}

/* the front matter at the head's start: where it ends (0: none) */
static size_t front_matter(FM *manager, const char *h, size_t len) {
  size_t at = 0;
  if (len >= 3 && !memcmp(h, "\xEF\xBB\xBF", 3)) {
    at = 3;
  }

  int toml = len - at >= 4 && !memcmp(h + at, "+++", 3);
  if (len - at < 4 || (memcmp(h + at, "---", 3) && !toml) ||
      (h[at + 3] != '\n' && h[at + 3] != '\r')) {
    return 0;
  }

  const char *fence = toml ? "+++" : "---";
  const char *found = memchr(h + at, '\n', len - at);

  manager->field = -1;
  while (found && found < h + len) {
    const char *text = found + 1;
    const char *end = memchr(text, '\n', (size_t)(h + len - text));

    if (!end) {
      end = h + len;
    }

    const char *trim_end;
    const char *str = trim(text, end, &trim_end);

    if (str == text && trim_end - str == 3 &&
        (!memcmp(str, fence, 3) || (!toml && !memcmp(str, "...", 3)))) {
      return (size_t)(end - h);
    }

    line(manager, text, end, toml);
    found = end < h + len ? end : NULL;
  }

  return 0; /* never closed: not front matter */
}

/* the first heading after at: "# Title" (any level) or a line underlined
 * with = or -, outside fenced code */
static void heading(META_REC *record, const char *h, size_t len, size_t at) {
  const char *prev = NULL;
  const char *prev_e = NULL;
  int fenced = 0;

  for (const char *text = h + at; text < h + len;) {
    const char *end = memchr(text, '\n', (size_t)(h + len - text));
    const char *trim_end;

    if (!end) {
      end = h + len;
    }

    const char *str = trim(text, end, &trim_end);
    if (trim_end - str >= 3 &&
        (!memcmp(str, "```", 3) || !memcmp(str, "~~~", 3))) {
      fenced = !fenced;
      prev = NULL;
    }

    else if (!fenced && str < trim_end && *str == '#' && str - text < 4) {
      const char *cur = str;
      while (cur < trim_end && *cur == '#') {
        cur++;
      }

      if (cur - str <= 6 && (cur == trim_end || *cur == ' ')) {
        while (trim_end > cur && (trim_end[-1] == '#' || trim_end[-1] == ' ')) {
          trim_end--;
        }

        cur = trim(cur, trim_end, &trim_end);
        if (cur < trim_end) {
          ctui_wm_meta_text(record, META_TITLE, cur, (size_t)(trim_end - cur));
          return;
        }
      }
    }

    else if (!fenced && prev && str < trim_end &&
             (*str == '=' || *str == '-') && str - text < 4) {
      const char *colon = str;
      while (colon < trim_end && *colon == *str) {
        colon++;
      }

      if (colon == trim_end) {
        ctui_wm_meta_text(record, META_TITLE, prev, (size_t)(prev_e - prev));
        return;
      }
    }

    if (!fenced) {
      prev = str < trim_end && str - text < 4 ? str : NULL;
      prev_e = trim_end;
    }

    text = end + 1;
  }
}

int ctui_wm_meta_markdown(META_REC *record, const META_SRC *source) {
  char *h = malloc(MD_HEAD);
  if (!h) {
    return -1;
  }

  size_t got = ctui_wm_meta_src_read(source, 0, h, MD_HEAD);
  FM manager = {0};
  size_t end = front_matter(&manager, h, got);

  for (int i = 0; i < META_NFIELDS; i++) {
    if (end && manager.val[i].n) {
      ctui_wm_meta_text(record, i, manager.val[i].b, manager.val[i].n);
    }

    free(manager.val[i].b);
  }

  if (end && manager.fm.n) {
    ctui_wm_meta_text(record, META_FM, manager.fm.b, manager.fm.n);
  }

  free(manager.fm.b);
  if (!record->text[META_TITLE]) {
    heading(record, h, got, end);
  }

  free(h);
  return 0;
}
