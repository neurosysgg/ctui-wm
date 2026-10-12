/* ctui-files: field names completed in a query (complete.h) */
#include "complete.h"

#include <string.h>

static int separator(char c) {
  return c == ' ' || c == '\t' || c == '(' || c == ')';
}

/* the cursor sits inside a quote: an odd count of either kind before it */
static int quoted(const char *text, size_t cursor) {
  char open = 0;
  for (size_t i = 0; i < cursor; i++) {
    if (open ? text[i] == open : text[i] == '"' || text[i] == '\'') {
      open = open ? 0 : text[i];
    }
  }
  return open != 0;
}

static char lower(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* name starts with p[0..n) (0), holds it further in (1), or neither (-1);
 * any case */
static int matches(const char *name, const char *p, size_t n) {
  size_t len = strlen(name);
  for (size_t at = 0; at + n <= len; at++) {
    size_t k = 0;
    while (k < n && lower(p[k]) == name[at + k]) {
      k++;
    }
    if (k == n) {
      return at ? 1 : 0;
    }
  }
  return -1;
}

int ctui_wm_files_complete(const CTUI_QUERY_SCHEMA *schema, const char *text,
                           size_t cursor, CTUI_WM_FILES_COMPLETION *c) {
  c->n = 0;
  c->flags_only = 0;
  size_t len = strlen(text);
  if (cursor > len || quoted(text, cursor)) {
    return 0;
  }
  size_t ws = cursor, we = cursor;
  while (ws > 0 && !separator(text[ws - 1])) {
    ws--;
  }
  while (we < len && !separator(text[we])) {
    we++;
  }
  if (text[ws] == '-' && ws < cursor) {
    ws++; /* a NOT: what follows is the word */
  }
  const char *p = text + ws;
  size_t pn = cursor - ws;
  if (pn >= 3 && !strncmp(p, "is:", 3)) {
    c->flags_only = 1;
    p += 3;
    pn -= 3;
    ws += 3;
  }
  for (size_t i = 0; i < pn; i++) {
    if (strchr(":<>=,\"'", p[i])) {
      return 0; /* it has its operator: a value is being typed */
    }
  }
  if (!pn && !c->flags_only) {
    return 0;
  }
  c->start = ws;
  c->end = we;
  /* starting with it, then holding it */
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < schema->nfields && c->n < CTUI_WM_FILES_COMPLETE_MAX;
         i++) {
      const CTUI_QUERY_FIELD *f = &schema->fields[i];
      if ((!c->flags_only || f->kind == CTUI_QUERY_FLAG) &&
          matches(f->name, p, pn) == pass) {
        c->fields[c->n++] = i;
      }
    }
  }
  return c->n;
}

int ctui_wm_files_complete_apply(const CTUI_QUERY_SCHEMA *schema,
                                 const CTUI_WM_FILES_COMPLETION *c, int i,
                                 char *text, size_t cap, size_t *cursor) {
  if (i < 0 || i >= c->n) {
    return -1;
  }
  const CTUI_QUERY_FIELD *f = &schema->fields[c->fields[i]];
  int flag = f->kind == CTUI_QUERY_FLAG;
  const char *pre = flag && !c->flags_only ? "is:" : "";
  const char *post = f->kind == CTUI_QUERY_TEXT ? ":" : "";
  size_t len = strlen(text);
  int space = flag && (c->end == len || text[c->end] != ' ');
  size_t add = strlen(pre) + strlen(f->name) + strlen(post) + (size_t)space;
  if (len - (c->end - c->start) + add + 1 > cap) {
    return -1;
  }
  memmove(text + c->start + add, text + c->end, len - c->end + 1);
  char *o = text + c->start;
  memcpy(o, pre, strlen(pre));
  o += strlen(pre);
  memcpy(o, f->name, strlen(f->name));
  o += strlen(f->name);
  memcpy(o, post, strlen(post));
  o += strlen(post);
  if (space) {
    *o++ = ' ';
  }
  *cursor = c->start + add + (flag && !space ? 1 : 0);
  return 0;
}
