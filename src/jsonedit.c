/* In-place config edits: see jsonedit.h. The edits are byte ranges of
 * the text replaced back to front, like the layout editor's
 * (layout.c); the check at the end compares the result, parsed, with the
 * old tree changed the same way. */
#define _GNU_SOURCE /* strdup, strndup, realpath, O_CLOEXEC */
#include "jsonedit.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
  size_t start, end;
  char *text;
} EDIT;

#define MAX_EDITS 4

/* --- writing values --- */

/* s as a JSON string, UTF-8 kept: a config is read by people */
static void quote(CTUI_WM_BUF *b, const char *s) {
  ctui_wm_buf_add(b, "\"", 1);
  for (; s && *s; s++) {
    unsigned char c = (unsigned char)*s;
    if (c == '"' || c == '\\') {
      ctui_wm_buf_printf(b, "\\%c", c);
    } else if (c == '\n') {
      ctui_wm_buf_add(b, "\\n", 2);
    } else if (c == '\t') {
      ctui_wm_buf_add(b, "\\t", 2);
    } else if (c < 0x20) {
      ctui_wm_buf_printf(b, "\\u%04x", c);
    } else {
      ctui_wm_buf_add(b, s, 1);
    }
  }
  ctui_wm_buf_add(b, "\"", 1);
}

/* the fewest digits that parse back to n: 0.1, not %.17g's
 * 0.10000000000000001 */
static void number(CTUI_WM_BUF *b, double n) {
  char s[64];
  if (n == (double)(long long)n && fabs(n) < 1e15) {
    snprintf(s, sizeof s, "%lld", (long long)n); /* 600, not 6e+02 */
    ctui_wm_buf_add(b, s, strlen(s));
    return;
  }
  for (int prec = 1; prec <= 17; prec++) {
    snprintf(s, sizeof s, "%.*g", prec, n);
    for (char *p = s; *p; p++) {
      *p = *p == ',' ? '.' : *p;
    }
    CTUI_WM_JSON *back = ctui_wm_json_parse(s, NULL, 0);
    int same = back && back->number == n;
    ctui_wm_json_free(back);
    if (same) {
      break;
    }
  }
  ctui_wm_buf_add(b, s, strlen(s));
}

static void write_inline(CTUI_WM_BUF *b, const CTUI_WM_JSON *v) {
  if (!v || v->type == CTUI_WM_JSON_NULL) {
    ctui_wm_buf_add(b, "null", 4);
  } else if (v->type == CTUI_WM_JSON_BOOL) {
    ctui_wm_buf_printf(b, "%s", v->boolean ? "true" : "false");
  } else if (v->type == CTUI_WM_JSON_NUMBER) {
    number(b, v->number);
  } else if (v->type == CTUI_WM_JSON_STRING) {
    quote(b, v->string);
  } else {
    int obj = v->type == CTUI_WM_JSON_OBJECT;
    ctui_wm_buf_add(b, obj ? "{" : "[", 1);
    for (int i = 0; i < v->count; i++) {
      ctui_wm_buf_add(b, i ? ", " : " ", i ? 2 : 1);
      if (obj) {
        quote(b, v->keys[i]);
        ctui_wm_buf_add(b, ": ", 2);
      }
      write_inline(b, &v->items[i]);
    }
    ctui_wm_buf_add(b, v->count ? " " : "", v->count ? 1 : 0);
    ctui_wm_buf_add(b, obj ? "}" : "]", 1);
  }
}

/* one line up to this long, else a member per line */
#define INLINE_MAX 60

void ctui_wm_jsonedit_write(CTUI_WM_BUF *b, const CTUI_WM_JSON *v,
                            const char *indent) {
  CTUI_WM_BUF one = {0};
  write_inline(&one, v);
  int container = v && (v->type == CTUI_WM_JSON_ARRAY ||
                        v->type == CTUI_WM_JSON_OBJECT);
  if (!container || one.len <= INLINE_MAX) {
    ctui_wm_buf_add(b, one.s, one.len);
    free(one.s);
    return;
  }
  free(one.s);
  int obj = v->type == CTUI_WM_JSON_OBJECT;
  CTUI_WM_BUF inner = {0};
  ctui_wm_buf_printf(&inner, "%s  ", indent);
  ctui_wm_buf_add(b, obj ? "{\n" : "[\n", 2);
  for (int i = 0; i < v->count; i++) {
    ctui_wm_buf_add(b, inner.s, inner.len);
    if (obj) {
      quote(b, v->keys[i]);
      ctui_wm_buf_add(b, ": ", 2);
    }
    ctui_wm_jsonedit_write(b, &v->items[i], inner.s);
    ctui_wm_buf_add(b, i + 1 < v->count ? ",\n" : "\n",
                    i + 1 < v->count ? 2 : 1);
  }
  ctui_wm_buf_printf(b, "%s%s", indent, obj ? "}" : "]");
  free(inner.s);
}

/* --- trees: the result the text should parse to --- */

static void drop(CTUI_WM_JSON *v) {
  free(v->string);
  for (int i = 0; i < v->count; i++) {
    drop(&v->items[i]);
    if (v->keys) {
      free(v->keys[i]);
    }
  }
  free(v->items);
  free(v->keys);
  memset(v, 0, sizeof *v);
}

static void clone(CTUI_WM_JSON *dst, const CTUI_WM_JSON *src) {
  *dst = (CTUI_WM_JSON){.type = src->type,
                        .boolean = src->boolean,
                        .number = src->number,
                        .count = src->count};
  dst->string = src->string ? strdup(src->string) : NULL;
  if (src->type == CTUI_WM_JSON_STRING && !dst->string) {
    dst->string = strdup("");
  }
  if (src->count) {
    dst->items = calloc((size_t)src->count, sizeof *dst->items);
    for (int i = 0; i < src->count; i++) {
      clone(&dst->items[i], &src->items[i]);
    }
  }
  if (src->type == CTUI_WM_JSON_OBJECT && src->count) {
    dst->keys = calloc((size_t)src->count, sizeof *dst->keys);
    for (int i = 0; i < src->count; i++) {
      dst->keys[i] = strdup(src->keys[i] ? src->keys[i] : "");
    }
  }
}

static CTUI_WM_JSON *add_member(CTUI_WM_JSON *obj, const char *key) {
  obj->items = realloc(obj->items, (size_t)(obj->count + 1) * sizeof *obj->items);
  obj->keys = realloc(obj->keys, (size_t)(obj->count + 1) * sizeof *obj->keys);
  memset(&obj->items[obj->count], 0, sizeof *obj->items);
  obj->keys[obj->count] = strdup(key);
  return &obj->items[obj->count++];
}

static int index_of(const CTUI_WM_JSON *obj, const char *key) {
  for (int i = 0; obj && obj->type == CTUI_WM_JSON_OBJECT && i < obj->count;
       i++) {
    if (obj->keys[i] && strcmp(obj->keys[i], key) == 0) {
      return i;
    }
  }
  return -1;
}

/* in root (an object tree): path set to v (v NULL: its member removed) */
static void tree_edit(CTUI_WM_JSON *root, const char *const *path,
                      const CTUI_WM_JSON *v) {
  CTUI_WM_JSON *obj = root;
  for (; path[1]; path++) {
    int i = index_of(obj, path[0]);
    if (i < 0) {
      if (!v) {
        return;
      }
      obj = add_member(obj, path[0]);
      obj->type = CTUI_WM_JSON_OBJECT;
    } else {
      obj = &obj->items[i];
    }
  }
  int i = index_of(obj, path[0]);
  if (!v) {
    if (i >= 0) {
      drop(&obj->items[i]);
      free(obj->keys[i]);
      memmove(&obj->items[i], &obj->items[i + 1],
              (size_t)(obj->count - i - 1) * sizeof *obj->items);
      memmove(&obj->keys[i], &obj->keys[i + 1],
              (size_t)(obj->count - i - 1) * sizeof *obj->keys);
      obj->count--;
    }
    return;
  }
  CTUI_WM_JSON *slot = i >= 0 ? &obj->items[i] : add_member(obj, path[0]);
  drop(slot);
  clone(slot, v);
}

/* --- the text --- */

static size_t line_start(const char *text, size_t pos) {
  while (pos > 0 && text[pos - 1] != '\n') {
    pos--;
  }
  return pos;
}

/* nothing but blanks between pos's line start and pos */
static int first_on_line(const char *text, size_t pos) {
  for (size_t i = line_start(text, pos); i < pos; i++) {
    if (text[i] != ' ' && text[i] != '\t') {
      return 0;
    }
  }
  return 1;
}

/* the blanks that start pos's line, as a new string */
static char *indent_at(const char *text, size_t pos) {
  size_t s = line_start(text, pos), e = s;
  while (text[e] == ' ' || text[e] == '\t') {
    e++;
  }
  return strndup(text + s, e - s);
}

static size_t skip_blanks(const char *text, size_t pos) {
  while (text[pos] == ' ' || text[pos] == '\t') {
    pos++;
  }
  return pos;
}

/* past whitespace and comments (json.c's skip_ws, which isn't ours) */
static size_t skip_ws(const char *text, size_t pos) {
  for (;;) {
    char c = text[pos];
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
      pos++;
    } else if (c == '/' && text[pos + 1] == '/') {
      while (text[pos] && text[pos] != '\n') {
        pos++;
      }
    } else if (c == '/' && text[pos + 1] == '*') {
      const char *e = strstr(text + pos + 2, "*/");
      pos = e ? (size_t)(e - text) + 2 : strlen(text);
    } else {
      return pos;
    }
  }
}

static void add_edit(EDIT *edits, int *n, size_t start, size_t end,
                     char *text) {
  edits[(*n)++] = (EDIT){.start = start, .end = end, .text = text};
}

static char *buf_take(CTUI_WM_BUF *b) {
  return b->s ? b->s : strdup("");
}

/* the edits adding key: value as obj's last member */
static int insert_edits(const char *text, const CTUI_WM_JSON *obj,
                        const char *key, const CTUI_WM_JSON *value,
                        EDIT *edits, int *n) {
  size_t close = obj->end - 1;
  const CTUI_WM_JSON *last = obj->count ? &obj->items[obj->count - 1] : NULL;
  size_t after = last ? skip_ws(text, last->end) : 0;
  int trailing = last && text[after] == ',';
  CTUI_WM_BUF b = {0};
  if (first_on_line(text, close)) {
    /* a member per line: a new line before the closing brace's, indented
     * like the last member (or one step in from the brace) */
    char *indent;
    if (last && first_on_line(text, last->key_start)) {
      indent = indent_at(text, last->key_start);
    } else {
      char *outer = indent_at(text, close);
      indent = malloc(strlen(outer) + 3);
      sprintf(indent, "%s  ", outer);
      free(outer);
    }
    ctui_wm_buf_add(&b, indent, strlen(indent));
    quote(&b, key);
    ctui_wm_buf_add(&b, ": ", 2);
    ctui_wm_jsonedit_write(&b, value, indent);
    ctui_wm_buf_add(&b, trailing ? ",\n" : "\n", trailing ? 2 : 1);
    free(indent);
    if (last && !trailing) {
      add_edit(edits, n, last->end, last->end, strdup(","));
    }
    size_t at = line_start(text, close);
    add_edit(edits, n, at, at, buf_take(&b));
    return 0;
  }
  char *indent = indent_at(text, obj->start);
  if (!last) {
    /* {} or { }: the object written again, with its member */
    CTUI_WM_JSON one = {.type = CTUI_WM_JSON_OBJECT, .count = 1};
    one.items = (CTUI_WM_JSON *)value;
    one.keys = (char **)&key;
    ctui_wm_jsonedit_write(&b, &one, indent);
    add_edit(edits, n, obj->start, obj->end, buf_take(&b));
  } else {
    /* on one line: after the last member */
    ctui_wm_buf_add(&b, trailing ? " " : ", ", trailing ? 1 : 2);
    quote(&b, key);
    ctui_wm_buf_add(&b, ": ", 2);
    ctui_wm_jsonedit_write(&b, value, indent);
    if (trailing) {
      ctui_wm_buf_add(&b, ",", 1);
    }
    size_t at = trailing ? after + 1 : last->end;
    add_edit(edits, n, at, at, buf_take(&b));
  }
  free(indent);
  return 0;
}

/* the edits removing obj's member i */
static void remove_edits(const char *text, const CTUI_WM_JSON *obj, int i,
                         EDIT *edits, int *n) {
  const CTUI_WM_JSON *m = &obj->items[i];
  size_t from = m->key_start, to = m->end;
  size_t q = skip_blanks(text, to);
  int comma = text[q] == ',';
  if (comma) {
    to = q + 1;
  }
  size_t eol = skip_blanks(text, to);
  if (text[eol] == '/' && text[eol + 1] == '/') {
    while (text[eol] && text[eol] != '\n') {
      eol++;
    }
  }
  if (first_on_line(text, from) && (text[eol] == '\n' || !text[eol])) {
    /* a line of its own (with the comment after it): the whole line */
    from = line_start(text, from);
    to = eol + (text[eol] == '\n');
  } else if (comma) {
    to = skip_blanks(text, to);
  } else {
    while (from > 0 && (text[from - 1] == ' ' || text[from - 1] == '\t')) {
      from--;
    }
  }
  add_edit(edits, n, from, to, strdup(""));
  if (!comma && i > 0) {
    /* the last member gone: the one before it loses its comma */
    size_t p = skip_blanks(text, obj->items[i - 1].end);
    if (text[p] == ',' && p < from) {
      add_edit(edits, n, p, p + 1, strdup(""));
    }
  }
}

static int edit_cmp(const void *a, const void *b) {
  const EDIT *x = a, *y = b;
  return x->start < y->start ? 1 : x->start > y->start ? -1 : 0;
}

/* text with the edits made (freed), or NULL if two overlap */
static char *apply(const char *text, EDIT *edits, int n) {
  qsort(edits, (size_t)n, sizeof *edits, edit_cmp);
  size_t tail = strlen(text), total = tail;
  int ok = 1;
  for (int i = 0; i < n; i++) {
    if (edits[i].end > (i ? edits[i - 1].start : tail)) {
      ok = 0;
    }
    total = total - (edits[i].end - edits[i].start) + strlen(edits[i].text);
  }
  char *res = NULL;
  if (ok) {
    res = malloc(total + 1);
    size_t w = total;
    res[w] = '\0';
    for (int i = 0; i < n; i++) {
      size_t keep = tail - edits[i].end;
      w -= keep;
      memcpy(res + w, text + edits[i].end, keep);
      size_t tl = strlen(edits[i].text);
      w -= tl;
      memcpy(res + w, edits[i].text, tl);
      tail = edits[i].start;
    }
    memcpy(res, text, tail);
  }
  for (int i = 0; i < n; i++) {
    free(edits[i].text);
  }
  return res;
}

/* the set (v) or remove (v NULL) */
static char *edit(const char *text, const char *const *path,
                  const CTUI_WM_JSON *v, char *err, size_t err_cap) {
  char perr[256];
  if (!path || !path[0]) {
    snprintf(err, err_cap, "no path");
    return NULL;
  }
  CTUI_WM_JSON *doc = ctui_wm_json_parse(text, perr, sizeof perr);
  if (!doc) {
    snprintf(err, err_cap, "%s", perr);
    return NULL;
  }
  EDIT edits[MAX_EDITS];
  int n = 0, depth = 0;
  const CTUI_WM_JSON *obj = doc;
  int bad = 0;
  /* down the path while it exists */
  for (; path[depth + 1]; depth++) {
    int i = index_of(obj, path[depth]);
    if (obj->type != CTUI_WM_JSON_OBJECT) {
      bad = 1;
      break;
    }
    if (i < 0) {
      break;
    }
    obj = &obj->items[i];
  }
  if (bad || obj->type != CTUI_WM_JSON_OBJECT) {
    if (depth) {
      snprintf(err, err_cap, "\"%s\" isn't an object", path[depth - 1]);
    } else {
      snprintf(err, err_cap, "the top isn't an object");
    }
    ctui_wm_json_free(doc);
    return NULL;
  }
  int i = index_of(obj, path[depth]);
  char *res = NULL;
  if (!v) {
    if (path[depth + 1] || i < 0) {
      ctui_wm_json_free(doc);
      return strdup(text);
    }
    remove_edits(text, obj, i, edits, &n);
  } else if (!path[depth + 1] && i >= 0) {
    const CTUI_WM_JSON *old = &obj->items[i];
    char *indent = indent_at(text, old->key_start);
    CTUI_WM_BUF b = {0};
    ctui_wm_jsonedit_write(&b, v, indent);
    free(indent);
    add_edit(edits, &n, old->start, old->end, buf_take(&b));
  } else {
    /* the missing rest of the path as objects around v */
    CTUI_WM_JSON value;
    clone(&value, v);
    int last = depth;
    while (path[last + 1]) {
      last++;
    }
    for (int k = last; k > depth; k--) {
      CTUI_WM_JSON wrap = {.type = CTUI_WM_JSON_OBJECT};
      *add_member(&wrap, path[k]) = value;
      value = wrap;
    }
    insert_edits(text, obj, path[depth], &value, edits, &n);
    drop(&value);
  }
  res = apply(text, edits, n);
  if (!res) {
    snprintf(err, err_cap, "two changes to one place");
  }
  /* the check: what came out parses to the old tree changed alike */
  CTUI_WM_JSON *got = res ? ctui_wm_json_parse(res, perr, sizeof perr) : NULL;
  if (res && !got) {
    snprintf(err, err_cap, "the edit broke the file (%s)", perr);
  } else if (got) {
    tree_edit(doc, path, v);
    if (!ctui_wm_json_equal(doc, got)) {
      snprintf(err, err_cap, "the edit didn't come out as intended");
      ctui_wm_json_free(got);
      got = NULL;
    }
  }
  if (!got) {
    ctui_logf(E_WRN, "[CTUI_WM:JSONEDIT] - %s: refused\n", err);
    free(res);
    res = NULL;
  }
  ctui_wm_json_free(got);
  ctui_wm_json_free(doc);
  return res;
}

char *ctui_wm_jsonedit_set(const char *text, const char *const *path,
                           const CTUI_WM_JSON *v, char *err, size_t err_cap) {
  if (!v) {
    snprintf(err, err_cap, "no value");
    return NULL;
  }
  return edit(text, path, v, err, err_cap);
}

char *ctui_wm_jsonedit_remove(const char *text, const char *const *path,
                              char *err, size_t err_cap) {
  return edit(text, path, NULL, err, err_cap);
}

/* --- files --- */

char *ctui_wm_jsonedit_load(const char *path, char *err, size_t err_cap) {
  FILE *f = fopen(path, "r");
  if (!f) {
    snprintf(err, err_cap, "%s: %s", path, strerror(errno));
    return NULL;
  }
  CTUI_WM_BUF b = {0};
  char chunk[4096];
  size_t got;
  while ((got = fread(chunk, 1, sizeof chunk, f)) > 0) {
    ctui_wm_buf_add(&b, chunk, got);
  }
  int bad = ferror(f);
  fclose(f);
  if (bad) {
    snprintf(err, err_cap, "%s: read error", path);
    free(b.s);
    return NULL;
  }
  return buf_take(&b);
}

/* text into path through a temp file next to it: 0, or -1 with err */
static int write_file(const char *path, const char *text, mode_t mode,
                      char *err, size_t err_cap) {
  char tmp[PATH_MAX + 32];
  snprintf(tmp, sizeof tmp, "%s.tmp-%d", path, (int)getpid());
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
  if (fd < 0) {
    snprintf(err, err_cap, "%s: %s", tmp, strerror(errno));
    return -1;
  }
  fchmod(fd, mode);
  size_t len = strlen(text), done = 0;
  while (done < len) {
    ssize_t w = write(fd, text + done, len - done);
    if (w < 0 && errno == EINTR) {
      continue;
    }
    if (w <= 0) {
      break;
    }
    done += (size_t)w;
  }
  int ok = done == len && fsync(fd) == 0;
  ok = close(fd) == 0 && ok;
  if (!ok || rename(tmp, path) != 0) {
    snprintf(err, err_cap, "%s: %s", path, strerror(errno ? errno : EIO));
    unlink(tmp);
    return -1;
  }
  return 0;
}

int ctui_wm_jsonedit_save(const char *path, const char *text, char *err,
                          size_t err_cap) {
  char perr[256];
  CTUI_WM_JSON *doc = ctui_wm_json_parse(text, perr, sizeof perr);
  if (!doc) {
    snprintf(err, err_cap, "not saved: %s", perr);
    return -1;
  }
  ctui_wm_json_free(doc);
  /* a symlinked config (dotfiles) keeps its link: the target is written */
  char real[PATH_MAX];
  const char *target = realpath(path, real) ? real : path;
  struct stat st;
  mode_t mode = stat(target, &st) == 0 ? st.st_mode & 07777 : 0644;
  char *old = ctui_wm_jsonedit_load(target, perr, sizeof perr);
  if (old) {
    char bak[PATH_MAX + 8];
    snprintf(bak, sizeof bak, "%s.bak", target);
    int rc = write_file(bak, old, mode, err, err_cap);
    free(old);
    if (rc != 0) {
      return -1;
    }
  }
  return write_file(target, text, mode, err, err_cap);
}
