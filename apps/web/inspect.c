#include "inspect.h"

#include "ctui.h"

#include <stdlib.h>
#include <string.h>

/* --- the outline --- */

static int blank(const CTUI_WM_DOM *d, int node) {
  const CTUI_WM_DOM_NODE *n = &d->nodes[node];
  if (n->type != CTUI_WM_DOM_TEXT) {
    return 0;
  }
  size_t len;
  const char *s = ctui_wm_dom_chars(d, node, &len);
  for (size_t i = 0; i < len; i++) {
    char c = s[i];
    if (c != ' ' && c != '\t' && c != '\n' && c != '\r' && c != '\f') {
      return 0;
    }
  }
  return 1;
}

int ctui_wm_outline_has_kids(const CTUI_WM_OUTLINE *o, int node) {
  for (int c = o->d->nodes[node].first; c >= 0; c = o->d->nodes[c].next) {
    if (!blank(o->d, c)) {
      return 1;
    }
  }
  return 0;
}

static void row_add(CTUI_WM_OUTLINE *o, int node, int depth) {
  if (o->nrows == o->cap) {
    int cap = o->cap ? o->cap * 2 : 256;
    int *r = realloc(o->rows, (size_t)cap * sizeof *r);
    if (r) {
      o->rows = r;
    }
    int *dp = r ? realloc(o->depth, (size_t)cap * sizeof *dp) : NULL;
    if (!dp) {
      return;
    }
    o->depth = dp;
    o->cap = cap;
  }
  o->rows[o->nrows] = node;
  o->depth[o->nrows++] = depth;
}

/* the rows again from what's open, the cursor kept on its node */
static void build(CTUI_WM_OUTLINE *o) {
  int keep = ctui_wm_outline_node(o);
  o->nrows = 0;
  if (!o->d) {
    return;
  }
  const CTUI_WM_DOM *d = o->d;
  int depth = 0;
  int n = d->nodes[0].first;
  while (n >= 0) {
    int into = 0;
    if (!blank(d, n)) {
      row_add(o, n, depth);
      into = o->open[n] && d->nodes[n].first >= 0;
    }
    if (into) {
      n = d->nodes[n].first;
      depth++;
      continue;
    }
    while (n > 0 && d->nodes[n].next < 0) {
      n = d->nodes[n].parent;
      depth--;
    }
    n = n > 0 ? d->nodes[n].next : -1;
  }
  o->cur = 0;
  for (int r = 0; keep >= 0 && r < o->nrows; r++) {
    if (o->rows[r] == keep) {
      o->cur = r;
    }
  }
}

void ctui_wm_outline_free(CTUI_WM_OUTLINE *o) {
  free(o->open);
  free(o->rows);
  free(o->depth);
  memset(o, 0, sizeof *o);
}

void ctui_wm_outline_set(CTUI_WM_OUTLINE *o, const CTUI_WM_DOM *d) {
  ctui_wm_outline_free(o);
  o->d = d;
  if (!d || !(o->open = calloc((size_t)d->nnodes, 1))) {
    o->d = NULL;
    return;
  }
  o->nopen = d->nnodes;
  /* the top, html's head and body, and down while there's one child */
  for (int c = d->nodes[0].first; c >= 0; c = d->nodes[c].next) {
    if (d->nodes[c].type != CTUI_WM_DOM_ELEM || d->nodes[c].raw ||
        !strcmp(ctui_wm_dom_name(d, c), "head")) {
      continue;
    }
    o->open[c] = 1;
    for (int k = d->nodes[c].first; k >= 0; k = d->nodes[k].next) {
      if (!strcmp(ctui_wm_dom_name(d, k), "body")) {
        o->open[k] = 1;
        int e = k;
        for (int depth = 0; depth < 8; depth++) {
          int only = -1, count = 0;
          for (int x = d->nodes[e].first; x >= 0; x = d->nodes[x].next) {
            if (!blank(d, x)) {
              only = x;
              count++;
            }
          }
          if (count != 1 || d->nodes[only].type != CTUI_WM_DOM_ELEM) {
            break;
          }
          o->open[only] = 1;
          e = only;
        }
      }
    }
  }
  build(o);
  o->cur = o->top = 0;
}

void ctui_wm_outline_refresh(CTUI_WM_OUTLINE *o) {
  if (!o->d) {
    return;
  }
  if (o->d->nnodes > o->nopen) {
    uint8_t *x = realloc(o->open, (size_t)o->d->nnodes);
    if (!x) {
      ctui_wm_outline_set(o, o->d);
      return;
    }
    memset(x + o->nopen, 0, (size_t)(o->d->nnodes - o->nopen));
    o->open = x;
    o->nopen = o->d->nnodes;
  }
  int row = o->cur, keep = ctui_wm_outline_node(o);
  /* a removed node's row is gone: build() can't keep it */
  if (keep >= 0 && !ctui_wm_dom_attached(o->d, keep)) {
    keep = -1;
  }
  build(o);
  if ((keep < 0 || o->cur >= o->nrows || o->rows[o->cur] != keep) && o->nrows) {
    o->cur = row < o->nrows ? row : o->nrows - 1;
  }
}

int ctui_wm_outline_node(const CTUI_WM_OUTLINE *o) {
  return o->d && o->cur >= 0 && o->cur < o->nrows ? o->rows[o->cur] : -1;
}

int ctui_wm_outline_reveal(CTUI_WM_OUTLINE *o, int node) {
  if (!o->d || node <= 0 || node >= o->d->nnodes || blank(o->d, node)) {
    return 0;
  }
  for (int p = o->d->nodes[node].parent; p > 0; p = o->d->nodes[p].parent) {
    o->open[p] = 1;
  }
  build(o);
  for (int r = 0; r < o->nrows; r++) {
    if (o->rows[r] == node) {
      o->cur = r;
      return 1;
    }
  }
  return 0;
}

int ctui_wm_outline_fold(CTUI_WM_OUTLINE *o, int open) {
  int n = ctui_wm_outline_node(o);
  if (n < 0) {
    return 0;
  }
  int kids = ctui_wm_outline_has_kids(o, n);
  if (open < 0) {
    open = !o->open[n];
  }
  if (open && kids && !o->open[n]) {
    o->open[n] = 1;
    build(o);
    return 1;
  }
  if (open && kids) {
    return ctui_wm_outline_move(o, 1);
  }
  if (!open && kids && o->open[n]) {
    o->open[n] = 0;
    build(o);
    return 1;
  }
  if (!open) {
    int p = o->d->nodes[n].parent;
    return p > 0 && ctui_wm_outline_reveal(o, p);
  }
  return 0;
}

int ctui_wm_outline_move(CTUI_WM_OUTLINE *o, int n) {
  int to = o->cur + n;
  to = to >= o->nrows ? o->nrows - 1 : to;
  to = to < 0 ? 0 : to;
  int moved = to != o->cur;
  o->cur = to;
  return moved;
}

void ctui_wm_inspect_label(const CTUI_WM_DOM *d, int node, size_t max,
                           CTUI_WM_BUF *b) {
  size_t start = b->len;
  if (d->nodes[node].type == CTUI_WM_DOM_TEXT) {
    CTUI_WM_BUF t = {0};
    ctui_wm_dom_text(d, node, &t, max);
    ctui_wm_buf_printf(b, "\"%s%s\"", t.s ? t.s : "", t.len >= max ? "…" : "");
    free(t.s);
    return;
  }
  ctui_wm_buf_printf(b, "%s", ctui_wm_dom_name(d, node));
  const char *id = ctui_wm_dom_attr(d, node, "id");
  if (id && *id) {
    ctui_wm_buf_printf(b, "#%s", id);
  }
  const char *cls = ctui_wm_dom_attr(d, node, "class");
  const char *c = cls ? cls : "";
  while (*c && b->len - start < max) {
    while (*c == ' ' || *c == '\t' || *c == '\n' || *c == '\r' || *c == '\f') {
      c++;
    }
    const char *e = c;
    while (*e && *e != ' ' && *e != '\t' && *e != '\n' && *e != '\r' &&
           *e != '\f') {
      e++;
    }
    if (e > c) {
      ctui_wm_buf_printf(b, ".%.*s", (int)(e - c), c);
    }
    c = e;
  }
  if (b->len - start > max) {
    b->len = start + max;
    ctui_wm_buf_add(b, "…", strlen("…"));
  }
  ctui_wm_buf_add(b, "", 0);
}

/* --- queries --- */

static void tree(const CTUI_WM_DOM *d, int root, CTUI_WM_BUF *out) {
  int depth = 0;
  for (int n = root; n >= 0;) {
    if (!blank(d, n)) {
      ctui_wm_buf_printf(out, "%*s", depth * 2, "");
      ctui_wm_inspect_label(d, n, 72, out);
      ctui_wm_buf_add(out, "\n", 1);
    }
    if (d->nodes[n].first >= 0) {
      n = d->nodes[n].first;
      depth++;
      continue;
    }
    while (n != root && d->nodes[n].next < 0) {
      n = d->nodes[n].parent;
      depth--;
    }
    n = n != root ? d->nodes[n].next : -1;
  }
}

int ctui_wm_inspect_query(const CTUI_WM_DOM *d, const char *sel, int how,
                          const char *attr, CTUI_WM_BUF *out, char *err,
                          size_t cap) {
  CTUI_WM_CSS_SEL *s = ctui_wm_css_sel_parse(sel, err, cap);
  if (!s) {
    return -1;
  }
  int *m;
  int n = ctui_wm_css_select(s, d, 0, &m);
  ctui_wm_css_sel_free(s);
  if (n < 0) {
    snprintf(err, cap, "out of memory");
    return -1;
  }
  ctui_wm_buf_add(out, "", 0);
  for (int i = 0; i < n; i++) {
    const CTUI_WM_DOM_NODE *x = &d->nodes[m[i]];
    switch (how) {
    case CTUI_WM_QUERY_HTML:
      ctui_wm_buf_add(out, d->src + x->off, x->len);
      ctui_wm_buf_add(out, "\n", 1);
      break;
    case CTUI_WM_QUERY_ATTR: {
      const char *v = ctui_wm_dom_attr(d, m[i], attr);
      if (v) {
        ctui_wm_buf_printf(out, "%s\n", v);
      }
      break;
    }
    case CTUI_WM_QUERY_PATH:
      ctui_wm_dom_path(d, m[i], out);
      ctui_wm_buf_add(out, "\n", 1);
      break;
    case CTUI_WM_QUERY_TREE:
      tree(d, m[i], out);
      break;
    default:
      ctui_wm_dom_text(d, m[i], out, 0);
      ctui_wm_buf_add(out, "\n", 1);
    }
  }
  free(m);
  return n;
}
