/* ctui-web's inspector (inspector.h): selectors and the element tree on
 * the page view. */
#include "inspector.h"
#include "inspect.h"

#include "markup/css.h"

#include "ctui.h"
#include "widgets/entry.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static CTUI_WM_INSPECTOR g_in;
static const CTUI_WM_MARKUP *g_seen; /* the document the state is for */
static CTUI_WM_OUTLINE g_ol;
static int g_open;  /* the panel shown */
static int g_focus; /* the panel has the keys */
static int g_rows;  /* the panel's height at its last render */

static int g_prompt;
static char g_text[512];
static CTUI_ENTRY g_entry = {.buf = g_text, .cap = sizeof g_text};
static char g_last[512]; /* the selector run last */

static int *g_match; /* its matches, in document order */
static int g_nmatch, g_at;
static char g_status[768];

static const CTUI_WM_MARKUP_VIEW *view(void) { return &g_in.page->view; }

static const CTUI_WM_DOM *dom(void) {
  return ctui_wm_markup_dom(g_in.page->view.doc);
}

static void clear_matches(void) {
  free(g_match);
  g_match = NULL;
  g_nmatch = g_at = 0;
}

/* a new document: what was found in the old one goes */
static void follow(void) {
  if (g_in.page->view.doc == g_seen) {
    return;
  }
  g_seen = g_in.page->view.doc;
  clear_matches();
  g_status[0] = '\0';
  ctui_wm_outline_set(&g_ol, dom());
}

void ctui_wm_inspector_init(const CTUI_WM_INSPECTOR *in) { g_in = *in; }

void ctui_wm_inspector_free(void) {
  clear_matches();
  ctui_wm_outline_free(&g_ol);
}

static int is_match(int node) {
  int lo = 0, up = g_nmatch;
  while (lo < up) {
    int mid = lo + (up - lo) / 2;
    if (g_match[mid] < node) {
      lo = mid + 1;
    } else {
      up = mid;
    }
  }
  return lo < g_nmatch && g_match[lo] == node;
}

/* the element a node stands for on the page (a text node: its parent) */
static int element(int node) {
  const CTUI_WM_DOM *d = dom();
  return d && node > 0 && d->nodes[node].type == CTUI_WM_DOM_TEXT
             ? d->nodes[node].parent
             : node;
}

/* node marked on the page: 1 if it shows there */
static int mark(int node) {
  return ctui_wm_markup_view_node(&g_in.page->view, element(node));
}

static void unmark(void) {
  g_in.page->view.mark_from = g_in.page->view.mark_to = 0;
}

static void label(int node, char *out, size_t cap) {
  CTUI_WM_BUF b = {0};
  ctui_wm_inspect_label(dom(), node, 120, &b);
  snprintf(out, cap, "%s", b.s ? b.s : "");
  free(b.s);
}

static void show_match(int i) {
  g_at = i;
  int node = g_match[i];
  int shown = mark(node);
  if (g_open) {
    ctui_wm_outline_reveal(&g_ol, node);
  }
  char l[300];
  label(node, l, sizeof l);
  snprintf(g_status, sizeof g_status, "%s %d of %d: %s%s", g_last, i + 1,
           g_nmatch, l, shown ? "" : "  (not shown on the page)");
}

static void run(const char *sel) {
  follow();
  snprintf(g_last, sizeof g_last, "%s", sel);
  clear_matches();
  unmark();
  const CTUI_WM_DOM *d = dom();
  if (!d) {
    g_in.status(1, "no element tree: not an HTML page");
    return;
  }
  char err[256];
  CTUI_WM_CSS_SEL *s = ctui_wm_css_sel_parse(sel, err, sizeof err);
  if (!s) {
    g_in.status(1, "%s: %s", sel, err);
    return;
  }
  g_nmatch = ctui_wm_css_select(s, d, 0, &g_match);
  ctui_wm_css_sel_free(s);
  if (g_nmatch <= 0) {
    clear_matches();
    g_status[0] = '\0';
    g_in.status(1, "nothing matches %s%s", sel,
                g_in.page->reader ? " (reader mode: r for the whole page)"
                                  : "");
    return;
  }
  /* the first from where the view is */
  const CTUI_WM_MARKUP_VIEW *v = view();
  int first = 0;
  for (int i = 0; i < g_nmatch; i++) {
    int a, b;
    if (ctui_wm_markup_node_lines(v->doc, &v->lines, g_match[i], &a, &b) &&
        a >= v->top) {
      first = i;
      break;
    }
  }
  g_in.status(0, "");
  show_match(first);
}

static void step(int dir) {
  follow();
  if (g_nmatch == 0) {
    if (g_last[0]) {
      run(g_last);
    } else {
      g_in.status(0, "s: a CSS selector to look for");
    }
    return;
  }
  show_match((g_at + dir + g_nmatch) % g_nmatch);
}

/* the panel's cursor moved: its element marked on the page */
static void cursor_moved(void) {
  int node = ctui_wm_outline_node(&g_ol);
  if (node < 0) {
    return;
  }
  int shown = mark(node);
  char l[300];
  label(element(node), l, sizeof l);
  snprintf(g_status, sizeof g_status, "%s%s", l,
           shown ? "" : "  (not shown on the page)");
}

static void panel(int open) {
  follow();
  g_open = g_focus = open;
  if (!open) {
    /* what the cursor marked goes with the tree; a match stays */
    if (g_nmatch) {
      show_match(g_at);
    } else {
      unmark();
      g_status[0] = '\0';
    }
    return;
  }
  if (!dom()) {
    g_open = g_focus = 0;
    g_in.status(1, "no element tree: not an HTML page");
    return;
  }
  if (g_nmatch) {
    ctui_wm_outline_reveal(&g_ol, g_match[g_at]);
  }
  cursor_moved();
}

static int is_char(const CTUI_KEYPRESS_EVENT_DATA *kp, uint32_t ch) {
  return kp->type == CTUI_KEY_CHAR && kp->ch == ch &&
         !(kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

static int panel_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int page = g_rows > 2 ? g_rows - 1 : 1;
  int moved = -1;
  if (kp->type == CTUI_KEY_UP || is_char(kp, 'k')) {
    moved = ctui_wm_outline_move(&g_ol, -1);
  } else if (kp->type == CTUI_KEY_DOWN || is_char(kp, 'j')) {
    moved = ctui_wm_outline_move(&g_ol, 1);
  } else if (kp->type == CTUI_KEY_PGUP) {
    moved = ctui_wm_outline_move(&g_ol, -page);
  } else if (kp->type == CTUI_KEY_PGDN) {
    moved = ctui_wm_outline_move(&g_ol, page);
  } else if (kp->type == CTUI_KEY_HOME) {
    moved = ctui_wm_outline_move(&g_ol, -g_ol.nrows);
  } else if (kp->type == CTUI_KEY_END) {
    moved = ctui_wm_outline_move(&g_ol, g_ol.nrows);
  } else if (kp->type == CTUI_KEY_LEFT || is_char(kp, 'h')) {
    moved = ctui_wm_outline_fold(&g_ol, 0);
  } else if (kp->type == CTUI_KEY_RIGHT || is_char(kp, 'l')) {
    moved = ctui_wm_outline_fold(&g_ol, 1);
  } else if (kp->type == CTUI_KEY_ENTER || is_char(kp, ' ')) {
    moved = ctui_wm_outline_fold(&g_ol, -1);
  } else if (is_char(kp, 'y')) {
    int node = element(ctui_wm_outline_node(&g_ol));
    if (node > 0) {
      CTUI_WM_BUF b = {0};
      ctui_wm_dom_path(dom(), node, &b);
      if (b.s) {
        g_in.copy(b.s);
      }
      free(b.s);
    }
    return 1;
  } else if (is_char(kp, 'x')) {
    /* the cursor's element as the selector (its path), for n / N */
    int node = element(ctui_wm_outline_node(&g_ol));
    if (node > 0) {
      CTUI_WM_BUF b = {0};
      ctui_wm_dom_path(dom(), node, &b);
      ctui_entry_set(&g_entry, b.s ? b.s : "");
      free(b.s);
      g_prompt = 1;
    }
    return 1;
  }
  if (moved < 0) {
    return 0;
  }
  if (moved) {
    cursor_moved();
  }
  return 1;
}

int ctui_wm_inspector_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  follow();
  if (g_prompt) {
    if (kp->type == CTUI_KEY_ENTER) {
      g_prompt = 0;
      if (g_text[0]) {
        run(g_text);
      }
    } else if (kp->type == CTUI_KEY_ESC) {
      g_prompt = 0;
    } else {
      ctui_entry_key(&g_entry, kp);
    }
    return 1;
  }
  if (g_open && kp->type == CTUI_KEY_TAB && !kp->mods) {
    g_focus = !g_focus;
    return 1;
  }
  if (is_char(kp, 's') || is_char(kp, '/')) {
    ctui_entry_set(&g_entry, g_last);
    g_prompt = 1;
    return 1;
  }
  if (is_char(kp, 'n') || is_char(kp, 'N')) {
    step(kp->ch == 'n' ? 1 : -1);
    return 1;
  }
  if (is_char(kp, 't')) {
    panel(!g_open);
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC) {
    if (g_open) {
      panel(0);
      return 1;
    }
    if (view()->mark_to > view()->mark_from || g_nmatch) {
      unmark();
      clear_matches();
      g_status[0] = '\0';
      return 1;
    }
    return 0;
  }
  return g_open && g_focus && panel_key(kp);
}

int ctui_wm_inspector_mouse(const CTUI_WIDGET *tree,
                            const CTUI_MOUSE_EVENT_DATA *m) {
  if (!g_open || !ctui_widget_contains(tree, m->row, m->col)) {
    return 0;
  }
  follow();
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    if (ctui_wm_outline_move(&g_ol,
                             m->action == CTUI_MOUSE_SCROLL_UP ? -3 : 3)) {
      cursor_moved();
    }
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 1;
  }
  g_focus = 1;
  int r = g_ol.top + m->row - tree->y;
  if (r >= 0 && r < g_ol.nrows) {
    int was = g_ol.cur;
    g_ol.cur = r;
    int x = m->col - tree->x - 1;
    int at = g_ol.depth[r] * 2;
    if (was == r || (x >= at && x < at + 2)) {
      ctui_wm_outline_fold(&g_ol, -1);
    }
    cursor_moved();
  }
  return 1;
}

int ctui_wm_inspector_width(int cols) {
  if (!g_open) {
    return 0;
  }
  return cols >= 100 ? cols * 2 / 5 : cols >= 60 ? cols / 2 : cols;
}

static void put(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int *col,
                int w, const char *s, size_t n, const CTUI_CELL *c) {
  size_t i = 0;
  while (i < n && *col < w) {
    int cw;
    size_t k = ctui_utf8_cluster(s + i, n - i, NULL, &cw);
    if (k == 0 || *col + cw > w) {
      break;
    }
    *col += ctui_widget_puts_cell(self, comp, row, *col, s + i, k, c);
    i += k;
  }
}

void ctui_wm_inspector_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  follow();
  if (!g_open || self->w < 2) {
    return;
  }
  const CTUI_WM_MARKUP_VIEW *v = view();
  CTUI_CELL paper = ctui_wm_markup_view_cell(v, CTUI_WM_MARKUP_TEXT);
  paper.attr = 0;
  CTUI_CELL dim = ctui_wm_markup_view_cell(v, CTUI_WM_MARKUP_DIM);
  CTUI_CELL tagc = ctui_wm_markup_view_cell(v, CTUI_WM_MARKUP_HEADING3);
  CTUI_CELL hit = ctui_wm_markup_view_cell(v, CTUI_WM_MARKUP_LINK);
  CTUI_CELL sel = ctui_wm_markup_view_cell(v, CTUI_WM_MARKUP_SEL);
  CTUI_CELL code = ctui_wm_markup_view_cell(v, CTUI_WM_MARKUP_CODE);
  dim.attr = hit.attr = 0;
  for (int r = 0; r < self->h; r++) {
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc_cell(self, comp, r, c, ' ', &paper);
    }
    ctui_widget_puts_cell(self, comp, r, 0, "│", strlen("│"), &dim);
  }
  g_rows = self->h;
  if (g_ol.cur < g_ol.top) {
    g_ol.top = g_ol.cur;
  } else if (g_ol.cur >= g_ol.top + self->h) {
    g_ol.top = g_ol.cur - self->h + 1;
  }
  const CTUI_WM_DOM *d = dom();
  for (int r = 0; r < self->h && d && g_ol.top + r < g_ol.nrows; r++) {
    int row = g_ol.top + r;
    int node = g_ol.rows[row];
    int cur = row == g_ol.cur;
    int from, to;
    int shown = ctui_wm_markup_node_spans(v->doc, element(node), &from, &to);
    CTUI_CELL base = shown ? paper : dim;
    CTUI_CELL t = shown ? tagc : dim;
    CTUI_CELL rest = dim;
    if (cur) {
      base = t = rest = g_focus ? sel : code;
    }
    int w = self->w;
    int col = 1;
    if (cur) {
      for (int c = 1; c < w; c++) {
        ctui_widget_putc_cell(self, comp, r, c, ' ', &base);
      }
    }
    int indent = g_ol.depth[row] * 2;
    indent = indent > w / 2 ? w / 2 : indent;
    col += indent;
    const char *fold = !ctui_wm_outline_has_kids(&g_ol, node) ? "  "
                       : g_ol.open[node]                      ? "▾ "
                                                              : "▸ ";
    put(self, comp, r, &col, w, fold, strlen(fold), cur ? &base : &dim);
    if (is_match(node)) {
      CTUI_CELL h = cur ? base : hit;
      put(self, comp, r, &col, w, "◆ ", strlen("◆ "), &h);
    }
    char l[300];
    label(node, l, sizeof l);
    size_t name =
        d->nodes[node].type == CTUI_WM_DOM_TEXT ? 0 : strcspn(l, "#.");
    if (name) {
      put(self, comp, r, &col, w, l, name, &t);
    }
    put(self, comp, r, &col, w, l + name, strlen(l + name),
        d->nodes[node].type == CTUI_WM_DOM_TEXT ? &base : &rest);
  }
}

int ctui_wm_inspector_prompting(void) { return g_prompt; }

void ctui_wm_inspector_prompt(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int col,
                              int w) {
  const char *p = "select: ";
  int pw = (int)strlen(p);
  if (w <= pw + 1) {
    return;
  }
  CTUI_CELL c = ctui_wm_markup_view_cell(view(), CTUI_WM_MARKUP_TEXT);
  c.attr = CTUI_ATTR_BOLD;
  ctui_widget_puts_cell(self, comp, 0, col, p, (size_t)pw, &c);
  g_entry.style = g_in.style;
  g_entry.placeholder = "a CSS selector: h2, .note, a[href$=\".pdf\"], "
                        "li:nth-child(2n), div:has(> img)";
  ctui_entry_draw(self, comp, 0, col + pw, w - pw, &g_entry, 1);
}

const char *ctui_wm_inspector_status(void) {
  follow();
  return g_status[0] ? g_status : NULL;
}

const char *ctui_wm_inspector_hint(int wide) {
  if (g_prompt) {
    return "Enter find · Esc back";
  }
  if (g_open && g_focus) {
    return wide ? "↑↓ move · ←→ fold · y copy selector · x find it · Tab page "
                  "· t close"
                : "←→ fold · y copy · Tab page · t close";
  }
  return NULL;
}
