#include "inspect.h"

#include "ctui.h"

#include <stdlib.h>
#include <string.h>

/* --- the outline --- */

static int blank(const CMARKUP_DOM *dom, int node) {
  const CMARKUP_DOM_NODE *dom_node = &dom->nodes[node];
  if (dom_node->type != CMARKUP_DOM_TEXT) {
    return 0;
  }

  size_t len;
  const char *text = cmarkup_dom_chars(dom, node, &len);

  for (size_t i = 0; i < len; i++) {
    char ch = text[i];
    if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r' && ch != '\f') {
      return 0;
    }
  }

  return 1;
}

int ctui_wm_outline_has_kids(const CTUI_WM_OUTLINE *outline, int node) {
  for (int c = outline->d->nodes[node].first; c >= 0;
       c = outline->d->nodes[c].next) {
    if (!blank(outline->d, c)) {
      return 1;
    }
  }

  return 0;
}

static void row_add(CTUI_WM_OUTLINE *outline, int node, int depth) {
  if (outline->nrows == outline->cap) {
    int cap = outline->cap ? outline->cap * 2 : 256;
    int *grown_rows = realloc(outline->rows, (size_t)cap * sizeof *grown_rows);

    if (grown_rows) {
      outline->rows = grown_rows;
    }

    int *grown_depth =
        grown_rows ? realloc(outline->depth, (size_t)cap * sizeof *grown_depth)
                   : NULL;
    if (!grown_depth) {
      return;
    }

    outline->depth = grown_depth;
    outline->cap = cap;
  }

  outline->rows[outline->nrows] = node;
  outline->depth[outline->nrows++] = depth;
}

/* the rows again from what's open, the cursor kept on its node */
static void build(CTUI_WM_OUTLINE *outline) {
  int keep = ctui_wm_outline_node(outline);
  outline->nrows = 0;

  if (!outline->d) {
    return;
  }

  const CMARKUP_DOM *dom = outline->d;
  int depth = 0;
  int count = dom->nodes[0].first;

  while (count >= 0) {
    int into = 0;
    if (!blank(dom, count)) {
      row_add(outline, count, depth);
      into = outline->open[count] && dom->nodes[count].first >= 0;
    }

    if (into) {
      count = dom->nodes[count].first;
      depth++;
      continue;
    }

    while (count > 0 && dom->nodes[count].next < 0) {
      count = dom->nodes[count].parent;
      depth--;
    }

    count = count > 0 ? dom->nodes[count].next : -1;
  }

  outline->cur = 0;
  for (int r = 0; keep >= 0 && r < outline->nrows; r++) {
    if (outline->rows[r] == keep) {
      outline->cur = r;
    }
  }
}

void ctui_wm_outline_free(CTUI_WM_OUTLINE *outline) {
  free(outline->open);
  free(outline->rows);
  free(outline->depth);
  memset(outline, 0, sizeof *outline);
}

void ctui_wm_outline_set(CTUI_WM_OUTLINE *outline, const CMARKUP_DOM *dom) {
  ctui_wm_outline_free(outline);
  outline->d = dom;

  if (!dom || !(outline->open = calloc((size_t)dom->nnodes, 1))) {
    outline->d = NULL;
    return;
  }

  outline->nopen = dom->nnodes;
  /* the top, html's head and body, and down while there's one child */
  for (int c = dom->nodes[0].first; c >= 0; c = dom->nodes[c].next) {
    if (dom->nodes[c].type != CMARKUP_DOM_ELEM || dom->nodes[c].raw ||
        !strcmp(cmarkup_dom_name(dom, c), "head")) {
      continue;
    }

    outline->open[c] = 1;
    for (int k = dom->nodes[c].first; k >= 0; k = dom->nodes[k].next) {
      if (!strcmp(cmarkup_dom_name(dom, k), "body")) {
        outline->open[k] = 1;
        int node_at = k;

        for (int depth = 0; depth < 8; depth++) {
          int only = -1;
          int count = 0;

          for (int x = dom->nodes[node_at].first; x >= 0;
               x = dom->nodes[x].next) {
            if (!blank(dom, x)) {
              only = x;
              count++;
            }
          }

          if (count != 1 || dom->nodes[only].type != CMARKUP_DOM_ELEM) {
            break;
          }

          outline->open[only] = 1;
          node_at = only;
        }
      }
    }
  }

  build(outline);
  outline->cur = outline->top = 0;
}

void ctui_wm_outline_refresh(CTUI_WM_OUTLINE *outline) {
  if (!outline->d) {
    return;
  }

  if (outline->d->nnodes > outline->nopen) {
    uint8_t *x = realloc(outline->open, (size_t)outline->d->nnodes);
    if (!x) {
      ctui_wm_outline_set(outline, outline->d);
      return;
    }

    memset(x + outline->nopen, 0,
           (size_t)(outline->d->nnodes - outline->nopen));
    outline->open = x;
    outline->nopen = outline->d->nnodes;
  }

  int row = outline->cur;
  int keep = ctui_wm_outline_node(outline);

  /* a removed node's row is gone: build() can't keep it */
  if (keep >= 0 && !cmarkup_dom_attached(outline->d, keep)) {
    keep = -1;
  }

  build(outline);
  if ((keep < 0 || outline->cur >= outline->nrows ||
       outline->rows[outline->cur] != keep) &&
      outline->nrows) {
    outline->cur = row < outline->nrows ? row : outline->nrows - 1;
  }
}

int ctui_wm_outline_node(const CTUI_WM_OUTLINE *outline) {
  return outline->d && outline->cur >= 0 && outline->cur < outline->nrows
             ? outline->rows[outline->cur]
             : -1;
}

int ctui_wm_outline_reveal(CTUI_WM_OUTLINE *outline, int node) {
  if (!outline->d || node <= 0 || node >= outline->d->nnodes ||
      blank(outline->d, node)) {
    return 0;
  }

  for (int parent = outline->d->nodes[node].parent; parent > 0;
       parent = outline->d->nodes[parent].parent) {
    outline->open[parent] = 1;
  }

  build(outline);
  for (int r = 0; r < outline->nrows; r++) {
    if (outline->rows[r] == node) {
      outline->cur = r;
      return 1;
    }
  }

  return 0;
}

int ctui_wm_outline_fold(CTUI_WM_OUTLINE *outline, int open) {
  int count = ctui_wm_outline_node(outline);
  if (count < 0) {
    return 0;
  }

  int kids = ctui_wm_outline_has_kids(outline, count);
  if (open < 0) {
    open = !outline->open[count];
  }

  if (open && kids && !outline->open[count]) {
    outline->open[count] = 1;
    build(outline);
    return 1;
  }

  if (open && kids) {
    return ctui_wm_outline_move(outline, 1);
  }

  if (!open && kids && outline->open[count]) {
    outline->open[count] = 0;
    build(outline);
    return 1;
  }

  if (!open) {
    int parent = outline->d->nodes[count].parent;
    return parent > 0 && ctui_wm_outline_reveal(outline, parent);
  }

  return 0;
}

int ctui_wm_outline_move(CTUI_WM_OUTLINE *outline, int by) {
  int to = outline->cur + by;
  to = to >= outline->nrows ? outline->nrows - 1 : to;
  to = to < 0 ? 0 : to;
  int moved = to != outline->cur;

  outline->cur = to;
  return moved;
}

void ctui_wm_inspect_label(const CMARKUP_DOM *dom, int node, size_t max,
                           CTUI_BUF *buf) {
  size_t start = buf->len;
  if (dom->nodes[node].type == CMARKUP_DOM_TEXT) {
    CTUI_BUF text_buf = {0};
    cmarkup_dom_text(dom, node, &text_buf, max);
    ctui_buf_printf(buf, "\"%s%s\"", text_buf.s ? text_buf.s : "",
                    text_buf.len >= max ? "…" : "");
    free(text_buf.s);

    return;
  }

  ctui_buf_printf(buf, "%s", cmarkup_dom_name(dom, node));
  const char *id = cmarkup_dom_attr(dom, node, "id");

  if (id && *id) {
    ctui_buf_printf(buf, "#%s", id);
  }

  const char *cls = cmarkup_dom_attr(dom, node, "class");
  const char *cur = cls ? cls : "";

  while (*cur && buf->len - start < max) {
    while (*cur == ' ' || *cur == '\t' || *cur == '\n' || *cur == '\r' ||
           *cur == '\f') {
      cur++;
    }

    const char *end = cur;
    while (*end && *end != ' ' && *end != '\t' && *end != '\n' &&
           *end != '\r' && *end != '\f') {
      end++;
    }

    if (end > cur) {
      ctui_buf_printf(buf, ".%.*s", (int)(end - cur), cur);
    }

    cur = end;
  }

  if (buf->len - start > max) {
    buf->len = start + max;
    ctui_buf_add(buf, "…", strlen("…"));
  }

  ctui_buf_add(buf, "", 0);
}

/* --- queries --- */

static void tree(const CMARKUP_DOM *dom, int root, CTUI_BUF *out) {
  int depth = 0;
  for (int count = root; count >= 0;) {
    if (!blank(dom, count)) {
      ctui_buf_printf(out, "%*s", depth * 2, "");
      ctui_wm_inspect_label(dom, count, 72, out);
      ctui_buf_add(out, "\n", 1);
    }

    if (dom->nodes[count].first >= 0) {
      count = dom->nodes[count].first;
      depth++;
      continue;
    }

    while (count != root && dom->nodes[count].next < 0) {
      count = dom->nodes[count].parent;
      depth--;
    }

    count = count != root ? dom->nodes[count].next : -1;
  }
}

int ctui_wm_inspect_query(const CMARKUP_DOM *dom, const char *sel, int how,
                          const char *attr, CTUI_BUF *out, char *err,
                          size_t cap) {
  CMARKUP_CSS_SEL *css_sel = cmarkup_css_sel_parse(sel, err, cap);
  if (!css_sel) {
    return -1;
  }

  int *matched;
  int count = cmarkup_css_select(css_sel, dom, 0, &matched);

  cmarkup_css_sel_free(css_sel);
  if (count < 0) {
    snprintf(err, cap, "out of memory");
    return -1;
  }

  ctui_buf_add(out, "", 0);
  for (int i = 0; i < count; i++) {
    const CMARKUP_DOM_NODE *x = &dom->nodes[matched[i]];
    switch (how) {
    case CTUI_WM_QUERY_HTML:
      ctui_buf_add(out, dom->src + x->off, x->len);
      ctui_buf_add(out, "\n", 1);
      break;
    case CTUI_WM_QUERY_ATTR: {
      const char *value = cmarkup_dom_attr(dom, matched[i], attr);
      if (value) {
        ctui_buf_printf(out, "%s\n", value);
      }

      break;
    }

    case CTUI_WM_QUERY_PATH:
      cmarkup_dom_path(dom, matched[i], out);
      ctui_buf_add(out, "\n", 1);
      break;
    case CTUI_WM_QUERY_TREE:
      tree(dom, matched[i], out);
      break;
    default:
      cmarkup_dom_text(dom, matched[i], out, 0);
      ctui_buf_add(out, "\n", 1);
    }
  }

  free(matched);
  return count;
}
