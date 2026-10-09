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

/* the dev console's tabs: the tree, the cursor element's styles, the
 * page's requests, its messages */
enum { TAB_ELEMENTS, TAB_STYLES, TAB_NETWORK, TAB_CONSOLE, TABS };
_Static_assert(TABS == CTUI_WM_INSPECTOR_TABS, "inspector.h's count");
static const char *const TAB_NAMES[TABS] = {"Elements", "Styles", "Network",
                                            "Console"};
/* the switch between docked under the page and at its right, at the tab
 * row's right end */
#define DOCK_COLS 3

static void dock_flip(CTUI_WM_INSPECTOR_UI *ins) { ins->side = !ins->side; }
/* the status line's prompt: a selector, or an edit of the tree cursor's
 * node (edit) -- its start tag, its text */
enum { PROMPT_NONE, PROMPT_SELECT, PROMPT_TAG, PROMPT_TEXT };

static const CTUI_WM_MARKUP_VIEW *view(CTUI_WM_INSPECTOR_UI *ins) {
  return &ins->hooks.page->view;
}

static const CTUI_WM_DOM *dom(CTUI_WM_INSPECTOR_UI *ins) {
  return ctui_wm_markup_dom(ins->hooks.page->view.doc);
}

static void clear_matches(CTUI_WM_INSPECTOR_UI *ins) {
  free(ins->match);
  ins->match = NULL;
  ins->nmatch = ins->at = 0;
}

/* a new document: what was found in the old one goes; the same tree made
 * again (an edit, a control) keeps the outline where it was */
static void follow(CTUI_WM_INSPECTOR_UI *ins) {
  if (ins->hooks.page->view.doc == ins->seen) {
    return;
  }
  ins->seen = ins->hooks.page->view.doc;
  clear_matches(ins);
  if (dom(ins) && dom(ins) == ins->ol.d) {
    ctui_wm_outline_refresh(&ins->ol);
    return;
  }
  ins->status[0] = '\0';
  ctui_wm_outline_set(&ins->ol, dom(ins));
  for (int t = 0; t < TABS; t++) {
    ins->top[t] = ins->cur[t] = 0;
  }
}

void ctui_wm_inspector_init(CTUI_WM_INSPECTOR_UI *ins,
                            const CTUI_WM_INSPECTOR *in) {
  *ins = (CTUI_WM_INSPECTOR_UI){.hooks = *in, .why_node = -1};
  ins->entry = (CTUI_ENTRY){.buf = ins->text, .cap = sizeof ins->text};
}

void ctui_wm_inspector_page(CTUI_WM_INSPECTOR_UI *ins, CTUI_WM_PAGE *p) {
  ins->hooks.page = p;
}

void ctui_wm_inspector_free(CTUI_WM_INSPECTOR_UI *ins) {
  clear_matches(ins);
  ctui_wm_outline_free(&ins->ol);
  free(ins->why.s);
  ins->why = (CTUI_BUF){0};
}

static int is_match(CTUI_WM_INSPECTOR_UI *ins, int node) {
  if (dom(ins) && dom(ins)->changed) {
    /* slots out of document order: the matches aren't sorted by them */
    for (int i = 0; i < ins->nmatch; i++) {
      if (ins->match[i] == node) {
        return 1;
      }
    }
    return 0;
  }
  int lo = 0, up = ins->nmatch;
  while (lo < up) {
    int mid = lo + (up - lo) / 2;
    if (ins->match[mid] < node) {
      lo = mid + 1;
    } else {
      up = mid;
    }
  }
  return lo < ins->nmatch && ins->match[lo] == node;
}

/* the element a node stands for on the page (a text node: its parent) */
static int element(CTUI_WM_INSPECTOR_UI *ins, int node) {
  const CTUI_WM_DOM *d = dom(ins);
  return d && node > 0 && d->nodes[node].type == CTUI_WM_DOM_TEXT
             ? d->nodes[node].parent
             : node;
}

/* node marked on the page: 1 if it shows there */
static int mark(CTUI_WM_INSPECTOR_UI *ins, int node) {
  return ctui_wm_markup_view_node(&ins->hooks.page->view, element(ins, node));
}

static void unmark(CTUI_WM_INSPECTOR_UI *ins) {
  ins->hooks.page->view.mark_from = ins->hooks.page->view.mark_to = 0;
}

static void label(CTUI_WM_INSPECTOR_UI *ins, int node, char *out, size_t cap) {
  CTUI_BUF b = {0};
  ctui_wm_inspect_label(dom(ins), node, 120, &b);
  snprintf(out, cap, "%s", b.s ? b.s : "");
  free(b.s);
}

static void show_match(CTUI_WM_INSPECTOR_UI *ins, int i) {
  ins->at = i;
  int node = ins->match[i];
  int shown = mark(ins, node);
  if (ins->open) {
    ctui_wm_outline_reveal(&ins->ol, node);
  }
  char l[300];
  label(ins, node, l, sizeof l);
  snprintf(ins->status, sizeof ins->status, "%s %d of %d: %s%s", ins->last,
           i + 1, ins->nmatch, l, shown ? "" : "  (not shown on the page)");
}

static void run(CTUI_WM_INSPECTOR_UI *ins, const char *sel) {
  follow(ins);
  snprintf(ins->last, sizeof ins->last, "%s", sel);
  clear_matches(ins);
  unmark(ins);
  const CTUI_WM_DOM *d = dom(ins);
  if (!d) {
    ins->hooks.status(ins->hooks.ctx, 1, "no element tree: not an HTML page");
    return;
  }
  char err[256];
  CTUI_WM_CSS_SEL *s = ctui_wm_css_sel_parse(sel, err, sizeof err);
  if (!s) {
    ins->hooks.status(ins->hooks.ctx, 1, "%s: %s", sel, err);
    return;
  }
  ins->nmatch = ctui_wm_css_select(s, d, 0, &ins->match);
  ctui_wm_css_sel_free(s);
  if (ins->nmatch <= 0) {
    clear_matches(ins);
    ins->status[0] = '\0';
    ins->hooks.status(
        ins->hooks.ctx, 1, "nothing matches %s%s", sel,
        ins->hooks.page->reader ? " (reader mode: r for the whole page)" : "");
    return;
  }
  /* the first from where the view is */
  const CTUI_WM_MARKUP_VIEW *v = view(ins);
  int first = 0;
  for (int i = 0; i < ins->nmatch; i++) {
    int a, b;
    if (ctui_wm_markup_node_lines(v->doc, &v->lines, ins->match[i], &a, &b) &&
        a >= v->top) {
      first = i;
      break;
    }
  }
  ins->hooks.status(ins->hooks.ctx, 0, "");
  show_match(ins, first);
}

static void step(CTUI_WM_INSPECTOR_UI *ins, int dir) {
  follow(ins);
  if (ins->nmatch == 0) {
    if (ins->last[0]) {
      run(ins, ins->last);
    } else {
      ins->hooks.status(ins->hooks.ctx, 0, "s: a CSS selector to look for");
    }
    return;
  }
  show_match(ins, (ins->at + dir + ins->nmatch) % ins->nmatch);
}

/* the panel's cursor moved: its element marked on the page */
static void cursor_moved(CTUI_WM_INSPECTOR_UI *ins) {
  int node = ctui_wm_outline_node(&ins->ol);
  if (node < 0) {
    return;
  }
  int shown = mark(ins, node);
  char l[300];
  label(ins, element(ins, node), l, sizeof l);
  snprintf(ins->status, sizeof ins->status, "%s%s", l,
           shown ? "" : "  (not shown on the page)");
}

static void panel(CTUI_WM_INSPECTOR_UI *ins, int open) {
  follow(ins);
  ins->open = ins->focus = open;
  if (!open) {
    /* what the cursor marked goes with the tree; a match stays */
    if (ins->nmatch) {
      show_match(ins, ins->at);
    } else {
      unmark(ins);
      ins->status[0] = '\0';
    }
    return;
  }
  if (!dom(ins)) {
    ins->open = ins->focus = 0;
    ins->hooks.status(ins->hooks.ctx, 1, "no element tree: not an HTML page");
    return;
  }
  if (ins->nmatch) {
    ctui_wm_outline_reveal(&ins->ol, ins->match[ins->at]);
  }
  cursor_moved(ins);
}

/* the Styles tab's text for the tree cursor's element, made again when
 * that changed */
static void why_update(CTUI_WM_INSPECTOR_UI *ins) {
  int node = element(ins, ctui_wm_outline_node(&ins->ol));
  if (node == ins->why_node && ins->hooks.page->view.doc == ins->why_doc &&
      ins->why.s) {
    return;
  }
  free(ins->why.s);
  ins->why = (CTUI_BUF){0};
  ins->why_node = node;
  ins->why_doc = ins->hooks.page->view.doc;
  ins->top[TAB_STYLES] = 0;
  if (node > 0) {
    char l[300];
    label(ins, node, l, sizeof l);
    ctui_buf_add(&ins->why, l, strlen(l));
    ctui_buf_add(&ins->why, "\n\n", 2);
  }
  if (node <= 0 ||
      ctui_wm_page_explain(ins->hooks.page, node, &ins->why) != 0) {
    const char *s = "not an element (the tree's cursor: an element)\n";
    ctui_buf_add(&ins->why, s, strlen(s));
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

/* the Network's row: its request's index in the page's log (-1 none) */
static int net_req(CTUI_WM_INSPECTOR_UI *ins, const CTUI_WM_PAGE *pg, int row) {
  if (!ins->blocked_only) {
    return row < pg->nreqs ? row : -1;
  }
  for (int i = 0; i < pg->nreqs; i++) {
    if (pg->reqs[i].rule && row-- == 0) {
      return i;
    }
  }
  return -1;
}

static int net_rows(CTUI_WM_INSPECTOR_UI *ins, const CTUI_WM_PAGE *pg) {
  int n = 0;
  for (int i = 0; i < pg->nreqs; i++) {
    n += !ins->blocked_only || pg->reqs[i].rule;
  }
  return n;
}

/* how many rows the current tab has */
static int tab_rows(CTUI_WM_INSPECTOR_UI *ins) {
  switch (ins->tab) {
  case TAB_STYLES:
    why_update(ins);
    return lines_of(ins->why.s);
  case TAB_NETWORK:
    return net_rows(ins, ins->hooks.page);
  case TAB_CONSOLE:
    return ins->hooks.page->nmsgs;
  default:
    return ins->ol.nrows;
  }
}

static void tab_set(CTUI_WM_INSPECTOR_UI *ins, int t) {
  ins->tab = t;
  if (t == TAB_ELEMENTS) {
    cursor_moved(ins);
  }
}

/* a key in a tab that isn't the tree: 1 if taken */
static int list_key(CTUI_WM_INSPECTOR_UI *ins,
                    const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int n = tab_rows(ins), page = ins->rows > 2 ? ins->rows - 1 : 1;
  int list = ins->tab == TAB_NETWORK; /* a cursor, else the view scrolls */
  int *at = list ? &ins->cur[ins->tab] : &ins->top[ins->tab];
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
    ins->blocked_only = !ins->blocked_only;
    ins->cur[ins->tab] = ins->top[ins->tab] = 0;
    return 1;
  }
  int q = list ? net_req(ins, ins->hooks.page, ins->cur[ins->tab]) : -1;
  if (q >= 0) {
    const char *url = ins->hooks.page->reqs[q].url;
    if (kp->type == CTUI_KEY_ENTER && url && ins->hooks.open) {
      ins->hooks.open(ins->hooks.ctx, url);
      return 1;
    }
    if (ch == 'y' && url) {
      ins->hooks.copy(ins->hooks.ctx, url);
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
static void edit_start(CTUI_WM_INSPECTOR_UI *ins, int kind) {
  const CTUI_WM_DOM *d = dom(ins);
  int node = ctui_wm_outline_node(&ins->ol);
  if (!d || node <= 0) {
    return;
  }
  const CTUI_WM_DOM_NODE *x = &d->nodes[node];
  CTUI_BUF b = {0};
  if (kind == PROMPT_TAG) {
    if (x->type != CTUI_WM_DOM_ELEM) {
      ins->hooks.status(ins->hooks.ctx, 1,
                        "e: an element's tag (T edits a text)");
      return;
    }
    ctui_wm_dom_tag(d, node, &b);
  } else {
    if (x->type == CTUI_WM_DOM_ELEM && x->nelems > 0) {
      ins->hooks.status(ins->hooks.ctx, 1,
                        "it has elements in it: edit their texts one by one");
      return;
    }
    if (ctui_wm_dom_void(d, node)) {
      ins->hooks.status(ins->hooks.ctx, 1, "<%s> holds no text",
                        ctui_wm_dom_name(d, node));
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
  ins->edit = ctui_wm_dom_ref(d, node);
  ctui_entry_set(&ins->entry, b.s ? b.s : "");
  free(b.s);
  ins->prompt = kind;
}

/* the start tag as typed made the element's attributes: those gone
 * removed, the others set; its name stays */
static void edit_tag(CTUI_WM_INSPECTOR_UI *ins, int node, const char *text) {
  const CTUI_WM_DOM *d = dom(ins);
  CTUI_WM_DOM *t = ctui_wm_dom_parse(text, strlen(text));
  int e = t ? ctui_wm_dom_next(t, 0, 0, 0) : -1;
  while (e >= 0 && t->nodes[e].type != CTUI_WM_DOM_ELEM) {
    e = ctui_wm_dom_next(t, e, 0, 0);
  }
  if (e < 0) {
    ins->hooks.status(ins->hooks.ctx, 1, "not a tag: %s", text);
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
    n += ctui_wm_page_edit(ins->hooks.page, CTUI_WM_MARKUP_EDIT_ATTR, node,
                           gone[k], NULL) == 0;
  }
  const CTUI_WM_DOM_NODE *y = &t->nodes[e];
  for (uint32_t a = y->attr; a < y->attr + y->nattr; a++) {
    const char *nm = t->pool.s + t->attrs[a].name;
    const char *v = t->pool.s + t->attrs[a].value;
    const char *was = ctui_wm_dom_attr(d, node, nm);
    if (!was || strcmp(was, v)) {
      n += ctui_wm_page_edit(ins->hooks.page, CTUI_WM_MARKUP_EDIT_ATTR, node,
                             nm, v) == 0;
    }
  }
  if (strcmp(ctui_wm_dom_name(t, e), ctui_wm_dom_name(d, node))) {
    ins->hooks.status(ins->hooks.ctx, 1,
                      "its name stays <%s> (only its attributes change)",
                      ctui_wm_dom_name(d, node));
  } else {
    ins->hooks.status(ins->hooks.ctx, 0,
                      n ? "%d attribute%s changed" : "no change", n,
                      n == 1 ? "" : "s");
  }
  ctui_wm_dom_free(t);
}

/* the prompt's edit done (Enter) */
static void edit_done(CTUI_WM_INSPECTOR_UI *ins) {
  int node = dom(ins) ? ctui_wm_dom_deref(dom(ins), ins->edit) : -1;
  if (node <= 0) {
    ins->hooks.status(ins->hooks.ctx, 1, "that node is gone");
    return;
  }
  if (ins->prompt == PROMPT_TAG) {
    edit_tag(ins, node, ins->text);
    return;
  }
  /* an element's text as one text node; a text node's in place */
  if (ctui_wm_page_edit(ins->hooks.page, CTUI_WM_MARKUP_EDIT_TEXT, node, NULL,
                        ins->text) != 0) {
    ins->hooks.status(ins->hooks.ctx, 1, "not changed");
  }
}

/* the tree cursor's node taken out of the page */
static void edit_remove(CTUI_WM_INSPECTOR_UI *ins) {
  int node = ctui_wm_outline_node(&ins->ol);
  const CTUI_WM_DOM *d = dom(ins);
  if (!d || node <= 0) {
    return;
  }
  char l[300];
  label(ins, node, l, sizeof l);
  if (ctui_wm_page_edit(ins->hooks.page, CTUI_WM_MARKUP_EDIT_REMOVE, node, NULL,
                        NULL) == 0) {
    unmark(ins);
    ins->hooks.status(ins->hooks.ctx, 0, "removed %s (reload brings it back)",
                      l);
  }
}

static int panel_key(CTUI_WM_INSPECTOR_UI *ins,
                     const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (is_char(kp, 'd')) {
    dock_flip(ins);
    return 1;
  }
  for (int t = 0; t < TABS; t++) {
    if (is_char(kp, (uint32_t)('1' + t))) {
      tab_set(ins, t);
      return 1;
    }
  }
  if (ins->tab != TAB_ELEMENTS) {
    return list_key(ins, kp);
  }
  int page = ins->rows > 2 ? ins->rows - 1 : 1;
  int moved = -1;
  if (kp->type == CTUI_KEY_UP || is_char(kp, 'k')) {
    moved = ctui_wm_outline_move(&ins->ol, -1);
  } else if (kp->type == CTUI_KEY_DOWN || is_char(kp, 'j')) {
    moved = ctui_wm_outline_move(&ins->ol, 1);
  } else if (kp->type == CTUI_KEY_PGUP) {
    moved = ctui_wm_outline_move(&ins->ol, -page);
  } else if (kp->type == CTUI_KEY_PGDN) {
    moved = ctui_wm_outline_move(&ins->ol, page);
  } else if (kp->type == CTUI_KEY_HOME) {
    moved = ctui_wm_outline_move(&ins->ol, -ins->ol.nrows);
  } else if (kp->type == CTUI_KEY_END) {
    moved = ctui_wm_outline_move(&ins->ol, ins->ol.nrows);
  } else if (kp->type == CTUI_KEY_LEFT || is_char(kp, 'h')) {
    moved = ctui_wm_outline_fold(&ins->ol, 0);
  } else if (kp->type == CTUI_KEY_RIGHT || is_char(kp, 'l')) {
    moved = ctui_wm_outline_fold(&ins->ol, 1);
  } else if (kp->type == CTUI_KEY_ENTER || is_char(kp, ' ')) {
    moved = ctui_wm_outline_fold(&ins->ol, -1);
  } else if (is_char(kp, 'y')) {
    int node = element(ins, ctui_wm_outline_node(&ins->ol));
    if (node > 0) {
      CTUI_BUF b = {0};
      ctui_wm_dom_path(dom(ins), node, &b);
      if (b.s) {
        ins->hooks.copy(ins->hooks.ctx, b.s);
      }
      free(b.s);
    }
    return 1;
  } else if (is_char(kp, 'x')) {
    /* the cursor's element as the selector (its path), for n / N */
    int node = element(ins, ctui_wm_outline_node(&ins->ol));
    if (node > 0) {
      CTUI_BUF b = {0};
      ctui_wm_dom_path(dom(ins), node, &b);
      ctui_entry_set(&ins->entry, b.s ? b.s : "");
      free(b.s);
      ins->prompt = PROMPT_SELECT;
    }
    return 1;
  } else if (is_char(kp, 'e')) {
    edit_start(ins, PROMPT_TAG);
    return 1;
  } else if (is_char(kp, 'T')) {
    edit_start(ins, PROMPT_TEXT);
    return 1;
  } else if (kp->type == CTUI_KEY_DELETE) {
    edit_remove(ins);
    return 1;
  }
  if (moved < 0) {
    return 0;
  }
  if (moved) {
    cursor_moved(ins);
  }
  return 1;
}

int ctui_wm_inspector_key(CTUI_WM_INSPECTOR_UI *ins,
                          const CTUI_KEYPRESS_EVENT_DATA *kp) {
  follow(ins);
  if (ins->prompt) {
    if (kp->type == CTUI_KEY_ENTER) {
      if (ins->prompt != PROMPT_SELECT) {
        edit_done(ins);
      } else if (ins->text[0]) {
        run(ins, ins->text);
      }
      ins->prompt = PROMPT_NONE;
    } else if (kp->type == CTUI_KEY_ESC) {
      ins->prompt = 0;
    } else {
      ctui_entry_key(&ins->entry, kp);
    }
    return 1;
  }
  if (ins->open && kp->type == CTUI_KEY_TAB && !kp->mods) {
    ins->focus = !ins->focus;
    return 1;
  }
  if (is_char(kp, 's') || is_char(kp, '/')) {
    ctui_entry_set(&ins->entry, ins->last);
    ins->prompt = PROMPT_SELECT;
    return 1;
  }
  if (is_char(kp, 'n') || is_char(kp, 'N')) {
    step(ins, kp->ch == 'n' ? 1 : -1);
    return 1;
  }
  if (is_char(kp, 't') || (kp->type == CTUI_KEY_F1 + 11 && !kp->mods)) {
    panel(ins, !ins->open);
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC) {
    if (ins->open) {
      panel(ins, 0);
      return 1;
    }
    if (view(ins)->mark_to > view(ins)->mark_from || ins->nmatch) {
      unmark(ins);
      clear_matches(ins);
      ins->status[0] = '\0';
      return 1;
    }
    return 0;
  }
  return ins->open && ins->focus && panel_key(ins, kp);
}

int ctui_wm_inspector_mouse(CTUI_WM_INSPECTOR_UI *ins, const CTUI_WIDGET *tree,
                            const CTUI_MOUSE_EVENT_DATA *m) {
  if (!ins->open || !ctui_widget_contains(tree, m->row, m->col)) {
    return 0;
  }
  follow(ins);
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    int d = m->action == CTUI_MOUSE_SCROLL_UP ? -3 : 3;
    if (ins->tab != TAB_ELEMENTS) {
      int n = tab_rows(ins), top = ins->top[ins->tab] + d;
      top = top > n - 1 ? n - 1 : top;
      ins->top[ins->tab] = top < 0 ? 0 : top;
    } else if (ctui_wm_outline_move(&ins->ol, d)) {
      cursor_moved(ins);
    }
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 1;
  }
  ins->focus = 1;
  if (m->row == tree->y) {
    if (m->col >= tree->x + tree->w - DOCK_COLS) {
      dock_flip(ins);
      return 1;
    }
    /* the tabs: " Elements  Styles ..." from column 2 */
    int x = m->col - tree->x - 2;
    for (int t = 0; t < TABS && x >= 0; t++) {
      int w = (int)strlen(TAB_NAMES[t]) + 2;
      if (x < w) {
        tab_set(ins, t);
        break;
      }
      x -= w;
    }
    return 1;
  }
  if (ins->tab != TAB_ELEMENTS) {
    if (ins->tab == TAB_NETWORK) {
      int r = ins->top[ins->tab] + m->row - tree->y - 1;
      ins->cur[ins->tab] = r >= 0 && r < tab_rows(ins) ? r : ins->cur[ins->tab];
    }
    return 1;
  }
  int r = ins->ol.top + m->row - tree->y - 1;
  if (r >= 0 && r < ins->ol.nrows) {
    int was = ins->ol.cur;
    ins->ol.cur = r;
    int x = m->col - tree->x - (ins->side ? 1 : 0);
    int at = ins->ol.depth[r] * 2;
    if (was == r || (x >= at && x < at + 2)) {
      ctui_wm_outline_fold(&ins->ol, -1);
    }
    cursor_moved(ins);
  }
  return 1;
}

int ctui_wm_inspector_width(CTUI_WM_INSPECTOR_UI *ins, int cols) {
  if (!ins->open || !ins->side) {
    return 0;
  }
  return cols >= 100 ? cols * 2 / 5 : cols >= 60 ? cols / 2 : cols;
}

int ctui_wm_inspector_height(CTUI_WM_INSPECTOR_UI *ins, int rows) {
  if (!ins->open || ins->side) {
    return 0;
  }
  /* two fifths of the page's rows, at least a few of its own; a short
   * page all of them */
  int h = rows * 2 / 5;
  h = h < 8 ? 8 : h;
  return h >= rows - 3 ? rows : h;
}

int ctui_wm_inspector_shape(CTUI_WM_INSPECTOR_UI *ins) {
  return ins->open | ins->side << 1;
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

void ctui_wm_inspector_render(CTUI_WM_INSPECTOR_UI *ins, CTUI_WIDGET *self,
                              CTUI_COMPOSITOR *comp) {
  follow(ins);
  if (!ins->open || self->w < 2) {
    return;
  }
  const CTUI_WM_MARKUP_VIEW *v = view(ins);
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
  int x0 = ins->side ? 1 : 0;
  for (int r = 0; r < self->h; r++) {
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc_cell(self, comp, r, c, ' ', &paper);
    }
    if (ins->side) {
      ctui_widget_puts_cell(self, comp, r, 0, "│", strlen("│"), &dim);
    }
  }
  for (int c = 0; !ins->side && c < self->w; c++) {
    ctui_widget_puts_cell(self, comp, 0, c, "─", strlen("─"), &dim);
  }
  /* the switch: under the page (◫ puts it at the side), at the side (⬓
   * puts it under) */
  if (self->w > DOCK_COLS + 2) {
    const char *sw = ins->side ? " ⬓ " : " ◫ ";
    ctui_widget_puts_cell(self, comp, 0, self->w - DOCK_COLS, sw, strlen(sw),
                          &code);
  }
  /* the tabs */
  int col = 2;
  for (int t = 0; t < TABS; t++) {
    CTUI_CELL c = t == ins->tab ? (ins->focus ? sel : code) : dim;
    if (t == ins->tab) {
      c.attr = CTUI_ATTR_BOLD;
    }
    char name[32];
    snprintf(name, sizeof name, " %s ", TAB_NAMES[t]);
    put(self, comp, 0, &col, self->w, name, strlen(name), &c);
  }
  int h = self->h - 1; /* under the tabs */
  ins->rows = h;
  if (h < 1) {
    return;
  }
  const CTUI_WM_PAGE *pg = ins->hooks.page;
  int w = self->w;
  if (ins->tab == TAB_STYLES) {
    why_update(ins);
    int n = lines_of(ins->why.s);
    for (int r = 0; r < h && ins->top[TAB_STYLES] + r < n; r++) {
      size_t len;
      const char *l = line_of(ins->why.s, ins->top[TAB_STYLES] + r, &len);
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
            heading || r + ins->top[TAB_STYLES] == 0 ? &hit : &code);
      }
    }
    return;
  }
  if (ins->tab == TAB_NETWORK) {
    int n = net_rows(ins, pg), *cur = &ins->cur[TAB_NETWORK],
        *top = &ins->top[TAB_NETWORK];
    *cur = *cur >= n ? (n ? n - 1 : 0) : *cur;
    if (*cur < *top) {
      *top = *cur;
    } else if (*cur >= *top + h) {
      *top = *cur - h + 1;
    }
    for (int r = 0; r < h && *top + r < n; r++) {
      const CTUI_WM_PAGE_REQ *q = &pg->reqs[net_req(ins, pg, *top + r)];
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
        c = ins->focus ? sel : code;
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
      const char *s = ins->blocked_only
                          ? "nothing blocked on this page (b: everything)"
                          : "nothing fetched for this page (it came from the "
                            "history, or isn't a page)";
      put(self, comp, 1, &at, w, s, strlen(s), &dim);
    }
    return;
  }
  if (ins->tab == TAB_CONSOLE) {
    int n = pg->nmsgs;
    for (int r = 0; r < h && ins->top[TAB_CONSOLE] + r < n; r++) {
      const CTUI_WM_PAGE_MSG *m = &pg->msgs[ins->top[TAB_CONSOLE] + r];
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
  if (ins->ol.cur < ins->ol.top) {
    ins->ol.top = ins->ol.cur;
  } else if (ins->ol.cur >= ins->ol.top + h) {
    ins->ol.top = ins->ol.cur - h + 1;
  }
  const CTUI_WM_DOM *d = dom(ins);
  for (int r = 0; r < h && d && ins->ol.top + r < ins->ol.nrows; r++) {
    int row = ins->ol.top + r;
    int node = ins->ol.rows[row];
    int cur = row == ins->ol.cur;
    int from, to;
    int shown =
        ctui_wm_markup_node_spans(v->doc, element(ins, node), &from, &to);
    CTUI_CELL base = shown ? paper : dim;
    CTUI_CELL t = shown ? tagc : dim;
    CTUI_CELL rest = dim;
    if (cur) {
      base = t = rest = ins->focus ? sel : code;
    }
    int at = x0;
    if (cur) {
      for (int c = x0; c < w; c++) {
        ctui_widget_putc_cell(self, comp, r + 1, c, ' ', &base);
      }
    }
    int indent = ins->ol.depth[row] * 2;
    indent = indent > w / 2 ? w / 2 : indent;
    at += indent;
    const char *fold = !ctui_wm_outline_has_kids(&ins->ol, node) ? "  "
                       : ins->ol.open[node]                      ? "▾ "
                                                                 : "▸ ";
    put(self, comp, r + 1, &at, w, fold, strlen(fold), cur ? &base : &dim);
    if (is_match(ins, node)) {
      CTUI_CELL hc = cur ? base : hit;
      put(self, comp, r + 1, &at, w, "◆ ", strlen("◆ "), &hc);
    }
    char l[300];
    label(ins, node, l, sizeof l);
    size_t name =
        d->nodes[node].type == CTUI_WM_DOM_TEXT ? 0 : strcspn(l, "#.");
    if (name) {
      put(self, comp, r + 1, &at, w, l, name, &t);
    }
    put(self, comp, r + 1, &at, w, l + name, strlen(l + name),
        d->nodes[node].type == CTUI_WM_DOM_TEXT ? &base : &rest);
  }
}

int ctui_wm_inspector_prompting(CTUI_WM_INSPECTOR_UI *ins) {
  return ins->prompt;
}

int ctui_wm_inspector_has_keys(CTUI_WM_INSPECTOR_UI *ins) {
  return ins->prompt || (ins->open && ins->focus);
}

void ctui_wm_inspector_pick(CTUI_WM_INSPECTOR_UI *ins, int node) {
  follow(ins);
  if (!ins->open || node <= 0 || ins->tab != TAB_ELEMENTS) {
    return;
  }
  if (ctui_wm_outline_reveal(&ins->ol, node)) {
    cursor_moved(ins);
  }
}

void ctui_wm_inspector_prompt(CTUI_WM_INSPECTOR_UI *ins, CTUI_WIDGET *self,
                              CTUI_COMPOSITOR *comp, int col, int w) {
  const char *p = ins->prompt == PROMPT_TAG    ? "tag: "
                  : ins->prompt == PROMPT_TEXT ? "text: "
                                               : "select: ";
  int pw = (int)strlen(p);
  if (w <= pw + 1) {
    return;
  }
  CTUI_CELL c = ctui_wm_markup_view_cell(view(ins), CTUI_WM_MARKUP_TEXT);
  c.attr = CTUI_ATTR_BOLD;
  ctui_widget_puts_cell(self, comp, 0, col, p, (size_t)pw, &c);
  ins->entry.style = ins->hooks.style;
  ins->entry.placeholder =
      ins->prompt == PROMPT_SELECT
          ? "a CSS selector: h2, .note, a[href$=\".pdf\"], "
            "li:nth-child(2n), div:has(> img)"
          : "";
  ctui_entry_draw(self, comp, 0, col + pw, w - pw, &ins->entry, 1);
}

const char *ctui_wm_inspector_status(CTUI_WM_INSPECTOR_UI *ins) {
  follow(ins);
  return ins->status[0] ? ins->status : NULL;
}

const char *ctui_wm_inspector_hint(CTUI_WM_INSPECTOR_UI *ins, int wide) {
  if (ins->prompt) {
    return ins->prompt == PROMPT_SELECT ? "Enter find · Esc back"
                                        : "Enter change it · Esc back";
  }
  if (ins->open && ins->focus && ins->tab == TAB_NETWORK) {
    return wide
               ? "↑↓ move · Enter show it · y copy URL · b only the blocked "
                 "· 1-4 tabs · d dock · Tab page · t close"
               : "Enter show · y copy · b blocked · 1-4 tabs · d dock · t close";
  }
  if (ins->open && ins->focus && ins->tab != TAB_ELEMENTS) {
    return wide ? "↑↓ scroll · 1-4 tabs · d dock · Tab page · t close"
                : "1-4 tabs · d dock · t close";
  }
  if (ins->open && ins->focus) {
    return wide
               ? "↑↓ move · ←→ fold · e tag · T text · Del remove · y copy "
                 "selector · x find it · 1-4 tabs · d dock · Tab page · t close"
               : "←→ fold · e tag · T text · Del · y copy · t close";
  }
  return NULL;
}
