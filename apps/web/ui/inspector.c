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

/* the dev console's tabs: the tree, the cursor element's styles, the
 * page's requests, its messages */
enum { TAB_ELEMENTS, TAB_STYLES, TAB_NETWORK, TAB_CONSOLE, TABS };
static const char *const TAB_NAMES[TABS] = {"Elements", "Styles", "Network",
                                            "Console"};
static int g_tab;
/* docked at the page's right (else under it, Firefox's default) */
static int g_side;
/* the switch between the two, at the tab row's right end */
#define DOCK_COLS 3

static void dock_flip(void) { g_side = !g_side; }
/* each tab but the tree: the first line shown, the cursor's (Network) */
static int g_top[TABS], g_cur[TABS];
/* Styles: its text, for which element of which document */
static CTUI_BUF g_why;
static int g_why_node = -1;
static const CTUI_WM_MARKUP *g_why_doc;

/* the status line's prompt: a selector, or an edit of the tree cursor's
 * node (g_edit) -- its start tag, its text */
enum { PROMPT_NONE, PROMPT_SELECT, PROMPT_TAG, PROMPT_TEXT };
static int g_prompt;
static CTUI_WM_DOM_REF g_edit;
static char g_text[4096];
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

/* a new document: what was found in the old one goes; the same tree made
 * again (an edit, a control) keeps the outline where it was */
static void follow(void) {
  if (g_in.page->view.doc == g_seen) {
    return;
  }
  g_seen = g_in.page->view.doc;
  clear_matches();
  if (dom() && dom() == g_ol.d) {
    ctui_wm_outline_refresh(&g_ol);
    return;
  }
  g_status[0] = '\0';
  ctui_wm_outline_set(&g_ol, dom());
  for (int t = 0; t < TABS; t++) {
    g_top[t] = g_cur[t] = 0;
  }
}

void ctui_wm_inspector_init(const CTUI_WM_INSPECTOR *in) { g_in = *in; }

void ctui_wm_inspector_page(CTUI_WM_PAGE *p) { g_in.page = p; }

void ctui_wm_inspector_free(void) {
  clear_matches();
  ctui_wm_outline_free(&g_ol);
  free(g_why.s);
  g_why = (CTUI_BUF){0};
}

static int is_match(int node) {
  if (dom() && dom()->changed) {
    /* slots out of document order: the matches aren't sorted by them */
    for (int i = 0; i < g_nmatch; i++) {
      if (g_match[i] == node) {
        return 1;
      }
    }
    return 0;
  }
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
  CTUI_BUF b = {0};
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

/* the Styles tab's text for the tree cursor's element, made again when
 * that changed */
static void why_update(void) {
  int node = element(ctui_wm_outline_node(&g_ol));
  if (node == g_why_node && g_in.page->view.doc == g_why_doc && g_why.s) {
    return;
  }
  free(g_why.s);
  g_why = (CTUI_BUF){0};
  g_why_node = node;
  g_why_doc = g_in.page->view.doc;
  g_top[TAB_STYLES] = 0;
  if (node > 0) {
    char l[300];
    label(node, l, sizeof l);
    ctui_buf_add(&g_why, l, strlen(l));
    ctui_buf_add(&g_why, "\n\n", 2);
  }
  if (node <= 0 || ctui_wm_page_explain(g_in.page, node, &g_why) != 0) {
    const char *s = "not an element (the tree's cursor: an element)\n";
    ctui_buf_add(&g_why, s, strlen(s));
  }
}

/* text's lines: how many; line i's start and length */
static int lines_of(const char *t) {
  int n = 0;
  for (const char *c = t ? t : ""; *c; c++) {
    n += *c == '\n';
  }
  return n;
}

static const char *line_of(const char *t, int i, size_t *len) {
  const char *c = t ? t : "";
  for (; i > 0 && *c; c++) {
    i -= *c == '\n';
  }
  const char *e = strchr(c, '\n');
  *len = e ? (size_t)(e - c) : strlen(c);
  return c;
}

/* the Network shows only what the filter lists blocked (b) */
static int g_blocked_only;

/* the Network's row: its request's index in the page's log (-1 none) */
static int net_req(const CTUI_WM_PAGE *pg, int row) {
  if (!g_blocked_only) {
    return row < pg->nreqs ? row : -1;
  }
  for (int i = 0; i < pg->nreqs; i++) {
    if (pg->reqs[i].rule && row-- == 0) {
      return i;
    }
  }
  return -1;
}

static int net_rows(const CTUI_WM_PAGE *pg) {
  int n = 0;
  for (int i = 0; i < pg->nreqs; i++) {
    n += !g_blocked_only || pg->reqs[i].rule;
  }
  return n;
}

/* how many rows the current tab has */
static int tab_rows(void) {
  switch (g_tab) {
  case TAB_STYLES:
    why_update();
    return lines_of(g_why.s);
  case TAB_NETWORK:
    return net_rows(g_in.page);
  case TAB_CONSOLE:
    return g_in.page->nmsgs;
  default:
    return g_ol.nrows;
  }
}

static void tab_set(int t) {
  g_tab = t;
  if (t == TAB_ELEMENTS) {
    cursor_moved();
  }
}

/* a key in a tab that isn't the tree: 1 if taken */
static int list_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int n = tab_rows(), page = g_rows > 2 ? g_rows - 1 : 1;
  int list = g_tab == TAB_NETWORK; /* a cursor, else the view scrolls */
  int *at = list ? &g_cur[g_tab] : &g_top[g_tab];
  int d = 0;
  int ch = kp->type == CTUI_KEY_CHAR && !kp->mods ? (int)kp->ch : 0;
  if (kp->type == CTUI_KEY_UP || ch == 'k') {
    d = -1;
  } else if (kp->type == CTUI_KEY_DOWN || ch == 'j') {
    d = 1;
  } else if (kp->type == CTUI_KEY_PGUP) {
    d = -page;
  } else if (kp->type == CTUI_KEY_PGDN) {
    d = page;
  } else if (kp->type == CTUI_KEY_HOME) {
    d = -n;
  } else if (kp->type == CTUI_KEY_END) {
    d = n;
  }
  if (d) {
    int top = list ? n - 1 : n - page;
    *at += d;
    *at = *at > top ? top : *at;
    *at = *at < 0 ? 0 : *at;
    return 1;
  }
  if (list && ch == 'b') {
    g_blocked_only = !g_blocked_only;
    g_cur[g_tab] = g_top[g_tab] = 0;
    return 1;
  }
  int q = list ? net_req(g_in.page, g_cur[g_tab]) : -1;
  if (q >= 0) {
    const char *url = g_in.page->reqs[q].url;
    if (kp->type == CTUI_KEY_ENTER && url && g_in.open) {
      g_in.open(url);
      return 1;
    }
    if (ch == 'y' && url) {
      g_in.copy(url);
      return 1;
    }
  }
  return 0;
}

static int is_char(const CTUI_KEYPRESS_EVENT_DATA *kp, uint32_t ch) {
  return kp->type == CTUI_KEY_CHAR && kp->ch == ch &&
         !(kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

/* --- editing the page (web v2's set 3: the tree changes live) --- */

/* the tree cursor's node to edit: its start tag (an element's), its text
 * (a text node's, or an element's with no elements in it) */
static void edit_start(int kind) {
  const CTUI_WM_DOM *d = dom();
  int node = ctui_wm_outline_node(&g_ol);
  if (!d || node <= 0) {
    return;
  }
  const CTUI_WM_DOM_NODE *x = &d->nodes[node];
  CTUI_BUF b = {0};
  if (kind == PROMPT_TAG) {
    if (x->type != CTUI_WM_DOM_ELEM) {
      g_in.status(1, "e: an element's tag (T edits a text)");
      return;
    }
    ctui_wm_dom_tag(d, node, &b);
  } else {
    if (x->type == CTUI_WM_DOM_ELEM && x->nelems > 0) {
      g_in.status(1, "it has elements in it: edit their texts one by one");
      return;
    }
    if (ctui_wm_dom_void(d, node)) {
      g_in.status(1, "<%s> holds no text", ctui_wm_dom_name(d, node));
      return;
    }
    if (x->raw) {
      /* a script's, a style's: as written */
      for (int c = x->first; c >= 0; c = d->nodes[c].next) {
        size_t n;
        const char *t = ctui_wm_dom_chars(d, c, &n);
        ctui_buf_add(&b, t, n);
      }
    } else {
      ctui_wm_dom_text(d, node, &b, 0);
    }
  }
  g_edit = ctui_wm_dom_ref(d, node);
  ctui_entry_set(&g_entry, b.s ? b.s : "");
  free(b.s);
  g_prompt = kind;
}

/* the start tag as typed made the element's attributes: those gone
 * removed, the others set; its name stays */
static void edit_tag(int node, const char *text) {
  const CTUI_WM_DOM *d = dom();
  CTUI_WM_DOM *t = ctui_wm_dom_parse(text, strlen(text));
  int e = t ? ctui_wm_dom_next(t, 0, 0, 0) : -1;
  while (e >= 0 && t->nodes[e].type != CTUI_WM_DOM_ELEM) {
    e = ctui_wm_dom_next(t, e, 0, 0);
  }
  if (e < 0) {
    g_in.status(1, "not a tag: %s", text);
    ctui_wm_dom_free(t);
    return;
  }
  int n = 0;
  /* gone: the old ones the new tag hasn't (a copy of the names: the edits
   * change the attribute list under us) */
  const CTUI_WM_DOM_NODE *x = &d->nodes[node];
  char gone[64][64];
  int ngone = 0;
  for (uint32_t a = x->attr; a < x->attr + x->nattr && ngone < 64; a++) {
    const char *nm = d->pool.s + d->attrs[a].name;
    if (!ctui_wm_dom_attr(t, e, nm)) {
      snprintf(gone[ngone++], sizeof gone[0], "%s", nm);
    }
  }
  for (int k = 0; k < ngone; k++) {
    n += ctui_wm_page_edit(g_in.page, CTUI_WM_MARKUP_EDIT_ATTR, node, gone[k],
                           NULL) == 0;
  }
  const CTUI_WM_DOM_NODE *y = &t->nodes[e];
  for (uint32_t a = y->attr; a < y->attr + y->nattr; a++) {
    const char *nm = t->pool.s + t->attrs[a].name;
    const char *v = t->pool.s + t->attrs[a].value;
    const char *was = ctui_wm_dom_attr(d, node, nm);
    if (!was || strcmp(was, v)) {
      n += ctui_wm_page_edit(g_in.page, CTUI_WM_MARKUP_EDIT_ATTR, node, nm,
                             v) == 0;
    }
  }
  if (strcmp(ctui_wm_dom_name(t, e), ctui_wm_dom_name(d, node))) {
    g_in.status(1, "its name stays <%s> (only its attributes change)",
                ctui_wm_dom_name(d, node));
  } else {
    g_in.status(0, n ? "%d attribute%s changed" : "no change", n,
                n == 1 ? "" : "s");
  }
  ctui_wm_dom_free(t);
}

/* the prompt's edit done (Enter) */
static void edit_done(void) {
  int node = dom() ? ctui_wm_dom_deref(dom(), g_edit) : -1;
  if (node <= 0) {
    g_in.status(1, "that node is gone");
    return;
  }
  if (g_prompt == PROMPT_TAG) {
    edit_tag(node, g_text);
    return;
  }
  /* an element's text as one text node; a text node's in place */
  if (ctui_wm_page_edit(g_in.page, CTUI_WM_MARKUP_EDIT_TEXT, node, NULL,
                        g_text) != 0) {
    g_in.status(1, "not changed");
  }
}

/* the tree cursor's node taken out of the page */
static void edit_remove(void) {
  int node = ctui_wm_outline_node(&g_ol);
  const CTUI_WM_DOM *d = dom();
  if (!d || node <= 0) {
    return;
  }
  char l[300];
  label(node, l, sizeof l);
  if (ctui_wm_page_edit(g_in.page, CTUI_WM_MARKUP_EDIT_REMOVE, node, NULL,
                        NULL) == 0) {
    unmark();
    g_in.status(0, "removed %s (reload brings it back)", l);
  }
}

static int panel_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (is_char(kp, 'd')) {
    dock_flip();
    return 1;
  }
  for (int t = 0; t < TABS; t++) {
    if (is_char(kp, (uint32_t)('1' + t))) {
      tab_set(t);
      return 1;
    }
  }
  if (g_tab != TAB_ELEMENTS) {
    return list_key(kp);
  }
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
      CTUI_BUF b = {0};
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
      CTUI_BUF b = {0};
      ctui_wm_dom_path(dom(), node, &b);
      ctui_entry_set(&g_entry, b.s ? b.s : "");
      free(b.s);
      g_prompt = PROMPT_SELECT;
    }
    return 1;
  } else if (is_char(kp, 'e')) {
    edit_start(PROMPT_TAG);
    return 1;
  } else if (is_char(kp, 'T')) {
    edit_start(PROMPT_TEXT);
    return 1;
  } else if (kp->type == CTUI_KEY_DELETE) {
    edit_remove();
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
      if (g_prompt != PROMPT_SELECT) {
        edit_done();
      } else if (g_text[0]) {
        run(g_text);
      }
      g_prompt = PROMPT_NONE;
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
    g_prompt = PROMPT_SELECT;
    return 1;
  }
  if (is_char(kp, 'n') || is_char(kp, 'N')) {
    step(kp->ch == 'n' ? 1 : -1);
    return 1;
  }
  if (is_char(kp, 't') || (kp->type == CTUI_KEY_F1 + 11 && !kp->mods)) {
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
    int d = m->action == CTUI_MOUSE_SCROLL_UP ? -3 : 3;
    if (g_tab != TAB_ELEMENTS) {
      int n = tab_rows(), top = g_top[g_tab] + d;
      top = top > n - 1 ? n - 1 : top;
      g_top[g_tab] = top < 0 ? 0 : top;
    } else if (ctui_wm_outline_move(&g_ol, d)) {
      cursor_moved();
    }
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 1;
  }
  g_focus = 1;
  if (m->row == tree->y) {
    if (m->col >= tree->x + tree->w - DOCK_COLS) {
      dock_flip();
      return 1;
    }
    /* the tabs: " Elements  Styles ..." from column 2 */
    int x = m->col - tree->x - 2;
    for (int t = 0; t < TABS && x >= 0; t++) {
      int w = (int)strlen(TAB_NAMES[t]) + 2;
      if (x < w) {
        tab_set(t);
        break;
      }
      x -= w;
    }
    return 1;
  }
  if (g_tab != TAB_ELEMENTS) {
    if (g_tab == TAB_NETWORK) {
      int r = g_top[g_tab] + m->row - tree->y - 1;
      g_cur[g_tab] = r >= 0 && r < tab_rows() ? r : g_cur[g_tab];
    }
    return 1;
  }
  int r = g_ol.top + m->row - tree->y - 1;
  if (r >= 0 && r < g_ol.nrows) {
    int was = g_ol.cur;
    g_ol.cur = r;
    int x = m->col - tree->x - (g_side ? 1 : 0);
    int at = g_ol.depth[r] * 2;
    if (was == r || (x >= at && x < at + 2)) {
      ctui_wm_outline_fold(&g_ol, -1);
    }
    cursor_moved();
  }
  return 1;
}

int ctui_wm_inspector_width(int cols) {
  if (!g_open || !g_side) {
    return 0;
  }
  return cols >= 100 ? cols * 2 / 5 : cols >= 60 ? cols / 2 : cols;
}

int ctui_wm_inspector_height(int rows) {
  if (!g_open || g_side) {
    return 0;
  }
  /* two fifths of the page's rows, at least a few of its own; a short
   * page all of them */
  int h = rows * 2 / 5;
  h = h < 8 ? 8 : h;
  return h >= rows - 3 ? rows : h;
}

int ctui_wm_inspector_shape(void) { return g_open | g_side << 1; }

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

/* a size as Netscape counted them */
static void size_text(size_t n, char *out, size_t cap) {
  if (n < 1024) {
    snprintf(out, cap, "%zuB", n);
  } else if (n < 1024 * 1024) {
    snprintf(out, cap, "%zuK", (n + 1023) / 1024);
  } else {
    snprintf(out, cap, "%.1fM", (double)n / (1024 * 1024));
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
  CTUI_CELL warn = ctui_wm_markup_view_cell(
      v, ctui_wm_markup_hue_role(CTUI_WM_CSS_HUE_YELLOW));
  CTUI_CELL bad =
      ctui_wm_markup_view_cell(v, ctui_wm_markup_hue_role(CTUI_WM_CSS_HUE_RED));
  dim.attr = hit.attr = warn.attr = bad.attr = 0;
  /* at the side a line down its left, under the page one along its top
   * with the tabs on it */
  int x0 = g_side ? 1 : 0;
  for (int r = 0; r < self->h; r++) {
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc_cell(self, comp, r, c, ' ', &paper);
    }
    if (g_side) {
      ctui_widget_puts_cell(self, comp, r, 0, "│", strlen("│"), &dim);
    }
  }
  for (int c = 0; !g_side && c < self->w; c++) {
    ctui_widget_puts_cell(self, comp, 0, c, "─", strlen("─"), &dim);
  }
  /* the switch: under the page (◫ puts it at the side), at the side (⬓
   * puts it under) */
  if (self->w > DOCK_COLS + 2) {
    const char *sw = g_side ? " ⬓ " : " ◫ ";
    ctui_widget_puts_cell(self, comp, 0, self->w - DOCK_COLS, sw, strlen(sw),
                          &code);
  }
  /* the tabs */
  int col = 2;
  for (int t = 0; t < TABS; t++) {
    CTUI_CELL c = t == g_tab ? (g_focus ? sel : code) : dim;
    if (t == g_tab) {
      c.attr = CTUI_ATTR_BOLD;
    }
    char name[32];
    snprintf(name, sizeof name, " %s ", TAB_NAMES[t]);
    put(self, comp, 0, &col, self->w, name, strlen(name), &c);
  }
  int h = self->h - 1; /* under the tabs */
  g_rows = h;
  if (h < 1) {
    return;
  }
  const CTUI_WM_PAGE *pg = g_in.page;
  int w = self->w;
  if (g_tab == TAB_STYLES) {
    why_update();
    int n = lines_of(g_why.s);
    for (int r = 0; r < h && g_top[TAB_STYLES] + r < n; r++) {
      size_t len;
      const char *l = line_of(g_why.s, g_top[TAB_STYLES] + r, &len);
      int at = x0;
      int decl = len > 2 && l[0] == ' ' && l[1] == ' ';
      int heading = len == 8 && !strncmp(l, "computed", 8);
      const char *open = decl ? memchr(l, ':', len) : NULL;
      if (open) {
        /* a property's name, then its value */
        put(self, comp, r + 1, &at, w, l, (size_t)(open - l), &tagc);
        put(self, comp, r + 1, &at, w, open, len - (size_t)(open - l), &paper);
      } else {
        put(self, comp, r + 1, &at, w, l, len,
            heading || r + g_top[TAB_STYLES] == 0 ? &hit : &code);
      }
    }
    return;
  }
  if (g_tab == TAB_NETWORK) {
    int n = net_rows(pg), *cur = &g_cur[TAB_NETWORK],
        *top = &g_top[TAB_NETWORK];
    *cur = *cur >= n ? (n ? n - 1 : 0) : *cur;
    if (*cur < *top) {
      *top = *cur;
    } else if (*cur >= *top + h) {
      *top = *cur - h + 1;
    }
    for (int r = 0; r < h && *top + r < n; r++) {
      const CTUI_WM_PAGE_REQ *q = &pg->reqs[net_req(pg, *top + r)];
      int on = *top + r == *cur;
      char head[64], size[16], when[16];
      size_text(q->len, size, sizeof size);
      if (!q->done) {
        snprintf(when, sizeof when, "…");
      } else if (q->from != CTUI_WM_FETCH_NET) {
        snprintf(when, sizeof when, "cache");
      } else {
        snprintf(when, sizeof when, "%lldms", q->ms);
      }
      const char *kind = q->kind == 'd'   ? "doc"
                         : q->kind == 's' ? "css"
                         : q->kind == 'j' ? "js "
                         : q->kind == 'x' ? "xhr"
                         : q->kind == 'f' ? "frm"
                         : q->kind == 'p' ? "img"
                                          : "   ";
      if (q->rule) {
        /* the filter lists kept it from being fetched */
        snprintf(head, sizeof head, "blk %s %6s %7s ", kind, "", "");
      } else if (q->done && q->status) {
        snprintf(head, sizeof head, "%3d %s %6s %7s ", q->status, kind,
                 q->done ? size : "", when);
      } else {
        snprintf(head, sizeof head, "%3s %s %6s %7s ", q->done ? "---" : "",
                 kind, "", when);
      }
      CTUI_CELL c = q->rule                          ? warn
                    : !q->done                       ? dim
                    : q->status >= 400 || !q->status ? bad
                    : q->status >= 300               ? warn
                                                     : paper;
      if (on) {
        c = g_focus ? sel : code;
        for (int k = x0; k < w; k++) {
          ctui_widget_putc_cell(self, comp, r + 1, k, ' ', &c);
        }
      }
      int at = x0;
      put(self, comp, r + 1, &at, w, head, strlen(head), &c);
      CTUI_CELL u = on ? c : dim;
      /* the page's own host's: its path */
      const char *url = q->url ? q->url : "";
      const char *sl = strstr(url, "://");
      size_t hl = sl ? strcspn(sl + 3, "/") + (size_t)(sl + 3 - url) : 0;
      if (hl && pg->cur.url && !strncmp(pg->cur.url, url, hl) &&
          (pg->cur.url[hl] == '/' || !pg->cur.url[hl]) && url[hl] == '/') {
        url += hl;
      }
      put(self, comp, r + 1, &at, w, url, strlen(url), &u);
      if (q->rule) {
        put(self, comp, r + 1, &at, w, "  ← ", strlen("  ← "), &u);
        put(self, comp, r + 1, &at, w, q->rule, strlen(q->rule), &c);
      }
    }
    if (!n) {
      int at = x0;
      const char *s = g_blocked_only
                          ? "nothing blocked on this page (b: everything)"
                          : "nothing fetched for this page (it came from the "
                            "history, or isn't a page)";
      put(self, comp, 1, &at, w, s, strlen(s), &dim);
    }
    return;
  }
  if (g_tab == TAB_CONSOLE) {
    int n = pg->nmsgs;
    for (int r = 0; r < h && g_top[TAB_CONSOLE] + r < n; r++) {
      const CTUI_WM_PAGE_MSG *m = &pg->msgs[g_top[TAB_CONSOLE] + r];
      const char *mark = m->level == CTUI_WM_PAGE_ERROR  ? "✖ "
                         : m->level == CTUI_WM_PAGE_WARN ? "⚠ "
                                                         : "ℹ ";
      CTUI_CELL c = m->level == CTUI_WM_PAGE_ERROR  ? bad
                    : m->level == CTUI_WM_PAGE_WARN ? warn
                                                    : dim;
      int at = x0;
      put(self, comp, r + 1, &at, w, mark, strlen(mark), &c);
      put(self, comp, r + 1, &at, w, m->text, strlen(m->text), &paper);
    }
    if (!n) {
      int at = x0;
      const char *s = "no messages: everything the page asked for came";
      put(self, comp, 1, &at, w, s, strlen(s), &dim);
    }
    return;
  }
  if (g_ol.cur < g_ol.top) {
    g_ol.top = g_ol.cur;
  } else if (g_ol.cur >= g_ol.top + h) {
    g_ol.top = g_ol.cur - h + 1;
  }
  const CTUI_WM_DOM *d = dom();
  for (int r = 0; r < h && d && g_ol.top + r < g_ol.nrows; r++) {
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
    int at = x0;
    if (cur) {
      for (int c = x0; c < w; c++) {
        ctui_widget_putc_cell(self, comp, r + 1, c, ' ', &base);
      }
    }
    int indent = g_ol.depth[row] * 2;
    indent = indent > w / 2 ? w / 2 : indent;
    at += indent;
    const char *fold = !ctui_wm_outline_has_kids(&g_ol, node) ? "  "
                       : g_ol.open[node]                      ? "▾ "
                                                              : "▸ ";
    put(self, comp, r + 1, &at, w, fold, strlen(fold), cur ? &base : &dim);
    if (is_match(node)) {
      CTUI_CELL hc = cur ? base : hit;
      put(self, comp, r + 1, &at, w, "◆ ", strlen("◆ "), &hc);
    }
    char l[300];
    label(node, l, sizeof l);
    size_t name =
        d->nodes[node].type == CTUI_WM_DOM_TEXT ? 0 : strcspn(l, "#.");
    if (name) {
      put(self, comp, r + 1, &at, w, l, name, &t);
    }
    put(self, comp, r + 1, &at, w, l + name, strlen(l + name),
        d->nodes[node].type == CTUI_WM_DOM_TEXT ? &base : &rest);
  }
}

int ctui_wm_inspector_prompting(void) { return g_prompt; }

int ctui_wm_inspector_has_keys(void) { return g_prompt || (g_open && g_focus); }

void ctui_wm_inspector_pick(int node) {
  follow();
  if (!g_open || node <= 0 || g_tab != TAB_ELEMENTS) {
    return;
  }
  if (ctui_wm_outline_reveal(&g_ol, node)) {
    cursor_moved();
  }
}

void ctui_wm_inspector_prompt(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int col,
                              int w) {
  const char *p = g_prompt == PROMPT_TAG    ? "tag: "
                  : g_prompt == PROMPT_TEXT ? "text: "
                                            : "select: ";
  int pw = (int)strlen(p);
  if (w <= pw + 1) {
    return;
  }
  CTUI_CELL c = ctui_wm_markup_view_cell(view(), CTUI_WM_MARKUP_TEXT);
  c.attr = CTUI_ATTR_BOLD;
  ctui_widget_puts_cell(self, comp, 0, col, p, (size_t)pw, &c);
  g_entry.style = g_in.style;
  g_entry.placeholder = g_prompt == PROMPT_SELECT
                            ? "a CSS selector: h2, .note, a[href$=\".pdf\"], "
                              "li:nth-child(2n), div:has(> img)"
                            : "";
  ctui_entry_draw(self, comp, 0, col + pw, w - pw, &g_entry, 1);
}

const char *ctui_wm_inspector_status(void) {
  follow();
  return g_status[0] ? g_status : NULL;
}

const char *ctui_wm_inspector_hint(int wide) {
  if (g_prompt) {
    return g_prompt == PROMPT_SELECT ? "Enter find · Esc back"
                                     : "Enter change it · Esc back";
  }
  if (g_open && g_focus && g_tab == TAB_NETWORK) {
    return wide
               ? "↑↓ move · Enter show it · y copy URL · b only the blocked "
                 "· 1-4 tabs · d dock · Tab page · t close"
               : "Enter show · y copy · b blocked · 1-4 tabs · d dock · t close";
  }
  if (g_open && g_focus && g_tab != TAB_ELEMENTS) {
    return wide ? "↑↓ scroll · 1-4 tabs · d dock · Tab page · t close"
                : "1-4 tabs · d dock · t close";
  }
  if (g_open && g_focus) {
    return wide
               ? "↑↓ move · ←→ fold · e tag · T text · Del remove · y copy "
                 "selector · x find it · 1-4 tabs · d dock · Tab page · t close"
               : "←→ fold · e tag · T text · Del · y copy · t close";
  }
  return NULL;
}
