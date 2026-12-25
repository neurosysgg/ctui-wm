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

static void dock_flip(CTUI_WM_INSPECTOR_UI *inspector) {
  inspector->side = !inspector->side;
}
/* the status line's prompt: a selector, or an edit of the tree cursor's
 * node (edit) -- its start tag, its text */
enum { PROMPT_NONE, PROMPT_SELECT, PROMPT_TAG, PROMPT_TEXT };

static const CTUI_WM_MARKUP_VIEW *view(CTUI_WM_INSPECTOR_UI *inspector) {
  return &inspector->hooks.page->view;
}

static const CMARKUP_DOM *dom(CTUI_WM_INSPECTOR_UI *inspector) {
  return cmarkup_dom(inspector->hooks.page->view.doc);
}

static void clear_matches(CTUI_WM_INSPECTOR_UI *inspector) {
  free(inspector->match);
  inspector->match = NULL;
  inspector->nmatch = inspector->at = 0;
}

/* a new document: what was found in the old one goes; the same tree made
 * again (an edit, a control) keeps the outline where it was */
static void follow(CTUI_WM_INSPECTOR_UI *inspector) {
  if (inspector->hooks.page->view.doc == inspector->seen) {
    return;
  }

  inspector->seen = inspector->hooks.page->view.doc;
  clear_matches(inspector);

  if (dom(inspector) && dom(inspector) == inspector->ol.d) {
    ctui_wm_outline_refresh(&inspector->ol);
    return;
  }

  inspector->status[0] = '\0';
  ctui_wm_outline_set(&inspector->ol, dom(inspector));

  for (int tab_at = 0; tab_at < TABS; tab_at++) {
    inspector->top[tab_at] = inspector->cur[tab_at] = 0;
  }
}

void ctui_wm_inspector_init(CTUI_WM_INSPECTOR_UI *inspector,
                            const CTUI_WM_INSPECTOR *in) {
  *inspector = (CTUI_WM_INSPECTOR_UI){.hooks = *in, .why_node = -1};
  inspector->entry =
      (CTUI_ENTRY){.buf = inspector->text, .cap = sizeof inspector->text};
}

void ctui_wm_inspector_page(CTUI_WM_INSPECTOR_UI *inspector,
                            CTUI_WM_PAGE *page) {
  inspector->hooks.page = page;
}

void ctui_wm_inspector_free(CTUI_WM_INSPECTOR_UI *inspector) {
  clear_matches(inspector);
  ctui_wm_outline_free(&inspector->ol);
  free(inspector->why.s);
  inspector->why = (CTUI_BUF){0};
}

static int is_match(CTUI_WM_INSPECTOR_UI *inspector, int node) {
  if (dom(inspector) && dom(inspector)->changed) {
    /* slots out of document order: the matches aren't sorted by them */
    for (int i = 0; i < inspector->nmatch; i++) {
      if (inspector->match[i] == node) {
        return 1;
      }
    }

    return 0;
  }

  int lo = 0;
  int up = inspector->nmatch;

  while (lo < up) {
    int mid = lo + (up - lo) / 2;
    if (inspector->match[mid] < node) {
      lo = mid + 1;
    }

    else {
      up = mid;
    }
  }

  return lo < inspector->nmatch && inspector->match[lo] == node;
}

/* the element a node stands for on the page (a text node: its parent) */
static int element(CTUI_WM_INSPECTOR_UI *inspector, int node) {
  const CMARKUP_DOM *tree = dom(inspector);
  return tree && node > 0 && tree->nodes[node].type == CMARKUP_DOM_TEXT
             ? tree->nodes[node].parent
             : node;
}

/* node marked on the page: 1 if it shows there */
static int mark(CTUI_WM_INSPECTOR_UI *inspector, int node) {
  return ctui_wm_markup_view_node(&inspector->hooks.page->view,
                                  element(inspector, node));
}

static void unmark(CTUI_WM_INSPECTOR_UI *inspector) {
  inspector->hooks.page->view.mark_from = inspector->hooks.page->view.mark_to =
      0;
}

static void label(CTUI_WM_INSPECTOR_UI *inspector, int node, char *out,
                  size_t cap) {
  CTUI_BUF buf = {0};
  ctui_wm_inspect_label(dom(inspector), node, 120, &buf);
  snprintf(out, cap, "%s", buf.s ? buf.s : "");
  free(buf.s);
}

static void show_match(CTUI_WM_INSPECTOR_UI *inspector, int i) {
  inspector->at = i;
  int node = inspector->match[i];
  int shown = mark(inspector, node);

  if (inspector->open) {
    ctui_wm_outline_reveal(&inspector->ol, node);
  }

  char line[300];
  label(inspector, node, line, sizeof line);
  snprintf(inspector->status, sizeof inspector->status, "%s %d of %d: %s%s",
           inspector->last, i + 1, inspector->nmatch, line,
           shown ? "" : "  (not shown on the page)");
}

static void run(CTUI_WM_INSPECTOR_UI *inspector, const char *sel) {
  follow(inspector);
  snprintf(inspector->last, sizeof inspector->last, "%s", sel);
  clear_matches(inspector);
  unmark(inspector);
  const CMARKUP_DOM *tree = dom(inspector);

  if (!tree) {
    inspector->hooks.status(inspector->hooks.ctx, 1,
                            "no element tree: not an HTML page");
    return;
  }

  char err[256];
  CMARKUP_CSS_SEL *css_sel = cmarkup_css_sel_parse(sel, err, sizeof err);

  if (!css_sel) {
    inspector->hooks.status(inspector->hooks.ctx, 1, "%s: %s", sel, err);
    return;
  }

  inspector->nmatch = cmarkup_css_select(css_sel, tree, 0, &inspector->match);
  cmarkup_css_sel_free(css_sel);

  if (inspector->nmatch <= 0) {
    clear_matches(inspector);
    inspector->status[0] = '\0';
    inspector->hooks.status(
        inspector->hooks.ctx, 1, "nothing matches %s%s", sel,
        inspector->hooks.page->reader ? " (reader mode: r for the whole page)"
                                      : "");

    return;
  }

  /* the first from where the view is */
  const CTUI_WM_MARKUP_VIEW *markup_view = view(inspector);
  int first = 0;

  for (int i = 0; i < inspector->nmatch; i++) {
    int first_line;
    int last_line;

    if (cmarkup_node_lines(markup_view->doc, &markup_view->lines,
                           inspector->match[i], &first_line, &last_line) &&
        first_line >= markup_view->top) {
      first = i;
      break;
    }
  }

  inspector->hooks.status(inspector->hooks.ctx, 0, "");
  show_match(inspector, first);
}

static void step(CTUI_WM_INSPECTOR_UI *inspector, int dir) {
  follow(inspector);
  if (inspector->nmatch == 0) {
    if (inspector->last[0]) {
      run(inspector, inspector->last);
    }

    else {
      inspector->hooks.status(inspector->hooks.ctx, 0,
                              "s: a CSS selector to look for");
    }

    return;
  }

  show_match(inspector,
             (inspector->at + dir + inspector->nmatch) % inspector->nmatch);
}

/* the panel's cursor moved: its element marked on the page */
static void cursor_moved(CTUI_WM_INSPECTOR_UI *inspector) {
  int node = ctui_wm_outline_node(&inspector->ol);
  if (node < 0) {
    return;
  }

  int shown = mark(inspector, node);
  char line[300];

  label(inspector, element(inspector, node), line, sizeof line);
  snprintf(inspector->status, sizeof inspector->status, "%s%s", line,
           shown ? "" : "  (not shown on the page)");
}

static void panel(CTUI_WM_INSPECTOR_UI *inspector, int open) {
  follow(inspector);
  inspector->open = inspector->focus = open;

  if (!open) {
    /* what the cursor marked goes with the tree; a match stays */
    if (inspector->nmatch) {
      show_match(inspector, inspector->at);
    }

    else {
      unmark(inspector);
      inspector->status[0] = '\0';
    }

    return;
  }

  if (!dom(inspector)) {
    inspector->open = inspector->focus = 0;
    inspector->hooks.status(inspector->hooks.ctx, 1,
                            "no element tree: not an HTML page");
    return;
  }

  if (inspector->nmatch) {
    ctui_wm_outline_reveal(&inspector->ol, inspector->match[inspector->at]);
  }

  cursor_moved(inspector);
}

/* the Styles tab's text for the tree cursor's element, made again when
 * that changed */
static void why_update(CTUI_WM_INSPECTOR_UI *inspector) {
  int node = element(inspector, ctui_wm_outline_node(&inspector->ol));
  if (node == inspector->why_node &&
      inspector->hooks.page->view.doc == inspector->why_doc &&
      inspector->why.s) {
    return;
  }

  free(inspector->why.s);
  inspector->why = (CTUI_BUF){0};
  inspector->why_node = node;
  inspector->why_doc = inspector->hooks.page->view.doc;
  inspector->top[TAB_STYLES] = 0;

  if (node > 0) {
    char line[300];
    label(inspector, node, line, sizeof line);
    ctui_buf_add(&inspector->why, line, strlen(line));
    ctui_buf_add(&inspector->why, "\n\n", 2);
  }

  if (node <= 0 ||
      ctui_wm_page_explain(inspector->hooks.page, node, &inspector->why) != 0) {
    const char *text = "not an element (the tree's cursor: an element)\n";
    ctui_buf_add(&inspector->why, text, strlen(text));
  }
}

/* text's lines: how many; line i's start and length */
static int lines_of(const char *text) {
  int count = 0;
  for (const char *c = text ? text : ""; *c; c++) {
    count += *c == '\n';
  }

  return count;
}

static const char *line_of(const char *text, int i, size_t *len) {
  const char *cur = text ? text : "";
  for (; i > 0 && *cur; cur++) {
    i -= *cur == '\n';
  }

  const char *end = strchr(cur, '\n');
  *len = end ? (size_t)(end - cur) : strlen(cur);
  return cur;
}

/* the Network shows only what the filter lists blocked (b) */

/* the Network's row: its request's index in the page's log (-1 none) */
static int net_req(CTUI_WM_INSPECTOR_UI *inspector, const CTUI_WM_PAGE *page,
                   int row) {
  if (!inspector->blocked_only) {
    return row < page->nreqs ? row : -1;
  }

  for (int i = 0; i < page->nreqs; i++) {
    if (page->reqs[i].rule && row-- == 0) {
      return i;
    }
  }

  return -1;
}

static int net_rows(CTUI_WM_INSPECTOR_UI *inspector, const CTUI_WM_PAGE *page) {
  int count = 0;
  for (int i = 0; i < page->nreqs; i++) {
    count += !inspector->blocked_only || page->reqs[i].rule;
  }

  return count;
}

/* how many rows the current tab has */
static int tab_rows(CTUI_WM_INSPECTOR_UI *inspector) {
  switch (inspector->tab) {
  case TAB_STYLES:
    why_update(inspector);
    return lines_of(inspector->why.s);
  case TAB_NETWORK:
    return net_rows(inspector, inspector->hooks.page);
  case TAB_CONSOLE:
    return inspector->hooks.page->nmsgs;
  default:
    return inspector->ol.nrows;
  }
}

static void tab_set(CTUI_WM_INSPECTOR_UI *inspector, int tab_at) {
  inspector->tab = tab_at;
  if (tab_at == TAB_ELEMENTS) {
    cursor_moved(inspector);
  }
}

/* a key in a tab that isn't the tree: 1 if taken */
static int list_key(CTUI_WM_INSPECTOR_UI *inspector,
                    const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  int count = tab_rows(inspector);
  int page = inspector->rows > 2 ? inspector->rows - 1 : 1;
  int list =
      inspector->tab == TAB_NETWORK; /* a cursor, else the view scrolls */
  int *at =
      list ? &inspector->cur[inspector->tab] : &inspector->top[inspector->tab];
  int step = 0;
  int ch = keypress->type == CTUI_KEY_CHAR && !keypress->mods
               ? (int)keypress->ch
               : 0;

  if (keypress->type == CTUI_KEY_UP || ch == 'k') {
    step = -1;
  }

  else if (keypress->type == CTUI_KEY_DOWN || ch == 'j') {
    step = 1;
  }

  else if (keypress->type == CTUI_KEY_PGUP) {
    step = -page;
  }

  else if (keypress->type == CTUI_KEY_PGDN) {
    step = page;
  }

  else if (keypress->type == CTUI_KEY_HOME) {
    step = -count;
  }

  else if (keypress->type == CTUI_KEY_END) {
    step = count;
  }

  if (step) {
    int top = list ? count - 1 : count - page;
    *at += step;
    *at = *at > top ? top : *at;
    *at = *at < 0 ? 0 : *at;

    return 1;
  }

  if (list && ch == 'b') {
    inspector->blocked_only = !inspector->blocked_only;
    inspector->cur[inspector->tab] = inspector->top[inspector->tab] = 0;
    return 1;
  }

  int req_at = list ? net_req(inspector, inspector->hooks.page,
                              inspector->cur[inspector->tab])
                    : -1;
  if (req_at >= 0) {
    const char *url = inspector->hooks.page->reqs[req_at].url;
    if (keypress->type == CTUI_KEY_ENTER && url && inspector->hooks.open) {
      inspector->hooks.open(inspector->hooks.ctx, url);
      return 1;
    }

    if (ch == 'y' && url) {
      inspector->hooks.copy(inspector->hooks.ctx, url);
      return 1;
    }
  }

  return 0;
}

static int is_char(const CTUI_KEYPRESS_EVENT_DATA *keypress, uint32_t ch) {
  return keypress->type == CTUI_KEY_CHAR && keypress->ch == ch &&
         !(keypress->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

/* --- editing the page (web v2's set 3: the tree changes live) --- */

/* the tree cursor's node to edit: its start tag (an element's), its text
 * (a text node's, or an element's with no elements in it) */
static void edit_start(CTUI_WM_INSPECTOR_UI *inspector, int kind) {
  const CMARKUP_DOM *tree = dom(inspector);
  int node = ctui_wm_outline_node(&inspector->ol);

  if (!tree || node <= 0) {
    return;
  }

  const CMARKUP_DOM_NODE *x = &tree->nodes[node];
  CTUI_BUF buf = {0};

  if (kind == PROMPT_TAG) {
    if (x->type != CMARKUP_DOM_ELEM) {
      inspector->hooks.status(inspector->hooks.ctx, 1,
                              "e: an element's tag (T edits a text)");
      return;
    }

    cmarkup_dom_tag(tree, node, &buf);
  }

  else {
    if (x->type == CMARKUP_DOM_ELEM && x->nelems > 0) {
      inspector->hooks.status(
          inspector->hooks.ctx, 1,
          "it has elements in it: edit their texts one by one");
      return;
    }

    if (cmarkup_dom_void(tree, node)) {
      inspector->hooks.status(inspector->hooks.ctx, 1, "<%s> holds no text",
                              cmarkup_dom_name(tree, node));
      return;
    }

    if (x->raw) {
      /* a script's, a style's: as written */
      for (int c = x->first; c >= 0; c = tree->nodes[c].next) {
        size_t len;
        const char *text = cmarkup_dom_chars(tree, c, &len);

        ctui_buf_add(&buf, text, len);
      }
    }

    else {
      cmarkup_dom_text(tree, node, &buf, 0);
    }
  }

  inspector->edit = cmarkup_dom_ref(tree, node);
  ctui_entry_set(&inspector->entry, buf.s ? buf.s : "");
  free(buf.s);
  inspector->prompt = kind;
}

/* the start tag as typed made the element's attributes: those gone
 * removed, the others set; its name stays */
static void edit_tag(CTUI_WM_INSPECTOR_UI *inspector, int node,
                     const char *text) {
  const CMARKUP_DOM *tree = dom(inspector);
  CMARKUP_DOM *tag_dom = cmarkup_dom_parse(text, strlen(text));
  int elem = tag_dom ? cmarkup_dom_next(tag_dom, 0, 0, 0) : -1;

  while (elem >= 0 && tag_dom->nodes[elem].type != CMARKUP_DOM_ELEM) {
    elem = cmarkup_dom_next(tag_dom, elem, 0, 0);
  }

  if (elem < 0) {
    inspector->hooks.status(inspector->hooks.ctx, 1, "not a tag: %s", text);
    cmarkup_dom_free(tag_dom);
    return;
  }

  int count = 0;
  /* gone: the old ones the new tag hasn't (a copy of the names: the edits
   * change the attribute list under us) */
  const CMARKUP_DOM_NODE *x = &tree->nodes[node];
  char gone[64][64];
  int ngone = 0;

  for (uint32_t attr_at = x->attr; attr_at < x->attr + x->nattr && ngone < 64;
       attr_at++) {
    const char *name = tree->pool.s + tree->attrs[attr_at].name;
    if (!cmarkup_dom_attr(tag_dom, elem, name)) {
      snprintf(gone[ngone++], sizeof gone[0], "%s", name);
    }
  }

  for (int k = 0; k < ngone; k++) {
    count += ctui_wm_page_edit(inspector->hooks.page, CMARKUP_EDIT_ATTR, node,
                               gone[k], NULL) == 0;
  }

  const CMARKUP_DOM_NODE *y = &tag_dom->nodes[elem];
  for (uint32_t attr_at = y->attr; attr_at < y->attr + y->nattr; attr_at++) {
    const char *name = tag_dom->pool.s + tag_dom->attrs[attr_at].name;
    const char *val = tag_dom->pool.s + tag_dom->attrs[attr_at].value;
    const char *was = cmarkup_dom_attr(tree, node, name);

    if (!was || strcmp(was, val)) {
      count += ctui_wm_page_edit(inspector->hooks.page, CMARKUP_EDIT_ATTR, node,
                                 name, val) == 0;
    }
  }

  if (strcmp(cmarkup_dom_name(tag_dom, elem), cmarkup_dom_name(tree, node))) {
    inspector->hooks.status(inspector->hooks.ctx, 1,
                            "its name stays <%s> (only its attributes change)",
                            cmarkup_dom_name(tree, node));
  }

  else {
    inspector->hooks.status(inspector->hooks.ctx, 0,
                            count ? "%d attribute%s changed" : "no change",
                            count, count == 1 ? "" : "s");
  }

  cmarkup_dom_free(tag_dom);
}

/* the prompt's edit done (Enter) */
static void edit_done(CTUI_WM_INSPECTOR_UI *inspector) {
  int node =
      dom(inspector) ? cmarkup_dom_deref(dom(inspector), inspector->edit) : -1;
  if (node <= 0) {
    inspector->hooks.status(inspector->hooks.ctx, 1, "that node is gone");
    return;
  }

  if (inspector->prompt == PROMPT_TAG) {
    edit_tag(inspector, node, inspector->text);
    return;
  }

  /* an element's text as one text node; a text node's in place */
  if (ctui_wm_page_edit(inspector->hooks.page, CMARKUP_EDIT_TEXT, node, NULL,
                        inspector->text) != 0) {
    inspector->hooks.status(inspector->hooks.ctx, 1, "not changed");
  }
}

/* the tree cursor's node taken out of the page */
static void edit_remove(CTUI_WM_INSPECTOR_UI *inspector) {
  int node = ctui_wm_outline_node(&inspector->ol);
  const CMARKUP_DOM *tree = dom(inspector);

  if (!tree || node <= 0) {
    return;
  }

  char line[300];
  label(inspector, node, line, sizeof line);

  if (ctui_wm_page_edit(inspector->hooks.page, CMARKUP_EDIT_REMOVE, node, NULL,
                        NULL) == 0) {
    unmark(inspector);
    inspector->hooks.status(inspector->hooks.ctx, 0,
                            "removed %s (reload brings it back)", line);
  }
}

static int panel_key(CTUI_WM_INSPECTOR_UI *inspector,
                     const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (is_char(keypress, 'd')) {
    dock_flip(inspector);
    return 1;
  }

  for (int tab_at = 0; tab_at < TABS; tab_at++) {
    if (is_char(keypress, (uint32_t)('1' + tab_at))) {
      tab_set(inspector, tab_at);
      return 1;
    }
  }

  if (inspector->tab != TAB_ELEMENTS) {
    return list_key(inspector, keypress);
  }

  int page = inspector->rows > 2 ? inspector->rows - 1 : 1;
  int moved = -1;

  if (keypress->type == CTUI_KEY_UP || is_char(keypress, 'k')) {
    moved = ctui_wm_outline_move(&inspector->ol, -1);
  }

  else if (keypress->type == CTUI_KEY_DOWN || is_char(keypress, 'j')) {
    moved = ctui_wm_outline_move(&inspector->ol, 1);
  }

  else if (keypress->type == CTUI_KEY_PGUP) {
    moved = ctui_wm_outline_move(&inspector->ol, -page);
  }

  else if (keypress->type == CTUI_KEY_PGDN) {
    moved = ctui_wm_outline_move(&inspector->ol, page);
  }

  else if (keypress->type == CTUI_KEY_HOME) {
    moved = ctui_wm_outline_move(&inspector->ol, -inspector->ol.nrows);
  }

  else if (keypress->type == CTUI_KEY_END) {
    moved = ctui_wm_outline_move(&inspector->ol, inspector->ol.nrows);
  }

  else if (keypress->type == CTUI_KEY_LEFT || is_char(keypress, 'h')) {
    moved = ctui_wm_outline_fold(&inspector->ol, 0);
  }

  else if (keypress->type == CTUI_KEY_RIGHT || is_char(keypress, 'l')) {
    moved = ctui_wm_outline_fold(&inspector->ol, 1);
  }

  else if (keypress->type == CTUI_KEY_ENTER || is_char(keypress, ' ')) {
    moved = ctui_wm_outline_fold(&inspector->ol, -1);
  }

  else if (is_char(keypress, 'y')) {
    int node = element(inspector, ctui_wm_outline_node(&inspector->ol));
    if (node > 0) {
      CTUI_BUF buf = {0};
      cmarkup_dom_path(dom(inspector), node, &buf);

      if (buf.s) {
        inspector->hooks.copy(inspector->hooks.ctx, buf.s);
      }

      free(buf.s);
    }

    return 1;
  }

  else if (is_char(keypress, 'x')) {
    /* the cursor's element as the selector (its path), for n / N */
    int node = element(inspector, ctui_wm_outline_node(&inspector->ol));
    if (node > 0) {
      CTUI_BUF buf = {0};
      cmarkup_dom_path(dom(inspector), node, &buf);
      ctui_entry_set(&inspector->entry, buf.s ? buf.s : "");
      free(buf.s);
      inspector->prompt = PROMPT_SELECT;
    }

    return 1;
  }

  else if (is_char(keypress, 'e')) {
    edit_start(inspector, PROMPT_TAG);
    return 1;
  }

  else if (is_char(keypress, 'T')) {
    edit_start(inspector, PROMPT_TEXT);
    return 1;
  }

  else if (keypress->type == CTUI_KEY_DELETE) {
    edit_remove(inspector);
    return 1;
  }

  if (moved < 0) {
    return 0;
  }

  if (moved) {
    cursor_moved(inspector);
  }

  return 1;
}

int ctui_wm_inspector_key(CTUI_WM_INSPECTOR_UI *inspector,
                          const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  follow(inspector);
  if (inspector->prompt) {
    if (keypress->type == CTUI_KEY_ENTER) {
      if (inspector->prompt != PROMPT_SELECT) {
        edit_done(inspector);
      }

      else if (inspector->text[0]) {
        run(inspector, inspector->text);
      }

      inspector->prompt = PROMPT_NONE;
    }

    else if (keypress->type == CTUI_KEY_ESC) {
      inspector->prompt = 0;
    }

    else {
      ctui_entry_key(&inspector->entry, keypress);
    }

    return 1;
  }

  if (inspector->open && keypress->type == CTUI_KEY_TAB && !keypress->mods) {
    inspector->focus = !inspector->focus;
    return 1;
  }

  if (is_char(keypress, 's') || is_char(keypress, '/')) {
    ctui_entry_set(&inspector->entry, inspector->last);
    inspector->prompt = PROMPT_SELECT;
    return 1;
  }

  if (is_char(keypress, 'n') || is_char(keypress, 'N')) {
    step(inspector, keypress->ch == 'n' ? 1 : -1);
    return 1;
  }

  if (is_char(keypress, 't') ||
      (keypress->type == CTUI_KEY_F1 + 11 && !keypress->mods)) {
    panel(inspector, !inspector->open);
    return 1;
  }

  if (keypress->type == CTUI_KEY_ESC) {
    if (inspector->open) {
      panel(inspector, 0);
      return 1;
    }

    if (view(inspector)->mark_to > view(inspector)->mark_from ||
        inspector->nmatch) {
      unmark(inspector);
      clear_matches(inspector);
      inspector->status[0] = '\0';

      return 1;
    }

    return 0;
  }

  return inspector->open && inspector->focus && panel_key(inspector, keypress);
}

int ctui_wm_inspector_mouse(CTUI_WM_INSPECTOR_UI *inspector,
                            const CTUI_WIDGET *tree,
                            const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (!inspector->open || !ctui_widget_contains(tree, mouse->row, mouse->col)) {
    return 0;
  }

  follow(inspector);
  if (mouse->action == CTUI_MOUSE_SCROLL_UP ||
      mouse->action == CTUI_MOUSE_SCROLL_DOWN) {
    int delta = mouse->action == CTUI_MOUSE_SCROLL_UP ? -3 : 3;
    if (inspector->tab != TAB_ELEMENTS) {
      int count = tab_rows(inspector);
      int top = inspector->top[inspector->tab] + delta;

      top = top > count - 1 ? count - 1 : top;
      inspector->top[inspector->tab] = top < 0 ? 0 : top;
    }

    else if (ctui_wm_outline_move(&inspector->ol, delta)) {
      cursor_moved(inspector);
    }

    return 1;
  }

  if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0) {
    return 1;
  }

  inspector->focus = 1;
  if (mouse->row == tree->y) {
    if (mouse->col >= tree->x + tree->w - DOCK_COLS) {
      dock_flip(inspector);
      return 1;
    }

    /* the tabs: " Elements  Styles ..." from column 2 */
    int x = mouse->col - tree->x - 2;
    for (int tab_at = 0; tab_at < TABS && x >= 0; tab_at++) {
      int w = (int)strlen(TAB_NAMES[tab_at]) + 2;
      if (x < w) {
        tab_set(inspector, tab_at);
        break;
      }

      x -= w;
    }

    return 1;
  }

  if (inspector->tab != TAB_ELEMENTS) {
    if (inspector->tab == TAB_NETWORK) {
      int row_at = inspector->top[inspector->tab] + mouse->row - tree->y - 1;
      inspector->cur[inspector->tab] =
          row_at >= 0 && row_at < tab_rows(inspector)
              ? row_at
              : inspector->cur[inspector->tab];
    }

    return 1;
  }

  int row_at = inspector->ol.top + mouse->row - tree->y - 1;
  if (row_at >= 0 && row_at < inspector->ol.nrows) {
    int was = inspector->ol.cur;
    inspector->ol.cur = row_at;
    int x = mouse->col - tree->x - (inspector->side ? 1 : 0);
    int at = inspector->ol.depth[row_at] * 2;

    if (was == row_at || (x >= at && x < at + 2)) {
      ctui_wm_outline_fold(&inspector->ol, -1);
    }

    cursor_moved(inspector);
  }

  return 1;
}

int ctui_wm_inspector_width(CTUI_WM_INSPECTOR_UI *inspector, int cols) {
  if (!inspector->open || !inspector->side) {
    return 0;
  }

  return cols >= 100 ? cols * 2 / 5 : cols >= 60 ? cols / 2 : cols;
}

int ctui_wm_inspector_height(CTUI_WM_INSPECTOR_UI *inspector, int rows) {
  if (!inspector->open || inspector->side) {
    return 0;
  }

  /* two fifths of the page's rows, at least a few of its own; a short
   * page all of them */
  int h = rows * 2 / 5;
  h = h < 8 ? 8 : h;
  return h >= rows - 3 ? rows : h;
}

int ctui_wm_inspector_shape(CTUI_WM_INSPECTOR_UI *inspector) {
  return inspector->open | inspector->side << 1;
}

static void put(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int *col,
                int w, const char *text, size_t len, const CTUI_CELL *cell) {
  size_t i = 0;
  while (i < len && *col < w) {
    int cell_w;
    size_t cluster_len = ctui_utf8_cluster(text + i, len - i, NULL, &cell_w);

    if (cluster_len == 0 || *col + cell_w > w) {
      break;
    }

    *col += ctui_widget_puts_cell(self, comp, row, *col, text + i, cluster_len,
                                  cell);
    i += cluster_len;
  }
}

/* a size as Netscape counted them */
static void size_text(size_t count, char *out, size_t cap) {
  if (count < 1024) {
    snprintf(out, cap, "%zuB", count);
  }

  else if (count < 1024 * 1024) {
    snprintf(out, cap, "%zuK", (count + 1023) / 1024);
  }

  else {
    snprintf(out, cap, "%.1fM", (double)count / (1024 * 1024));
  }
}

void ctui_wm_inspector_render(CTUI_WM_INSPECTOR_UI *inspector,
                              CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  follow(inspector);
  if (!inspector->open || self->w < 2) {
    return;
  }

  const CTUI_WM_MARKUP_VIEW *markup_view = view(inspector);
  CTUI_CELL paper = ctui_wm_markup_view_cell(markup_view, CMARKUP_TEXT);
  paper.attr = 0;
  CTUI_CELL dim = ctui_wm_markup_view_cell(markup_view, CMARKUP_DIM);
  CTUI_CELL tagc = ctui_wm_markup_view_cell(markup_view, CMARKUP_HEADING3);
  CTUI_CELL hit = ctui_wm_markup_view_cell(markup_view, CMARKUP_LINK);
  CTUI_CELL sel = ctui_wm_markup_view_cell(markup_view, CMARKUP_SEL);
  CTUI_CELL code = ctui_wm_markup_view_cell(markup_view, CMARKUP_CODE);
  CTUI_CELL warn = ctui_wm_markup_view_cell(
      markup_view, cmarkup_hue_role(CMARKUP_CSS_HUE_YELLOW));
  CTUI_CELL bad = ctui_wm_markup_view_cell(
      markup_view, cmarkup_hue_role(CMARKUP_CSS_HUE_RED));
  dim.attr = hit.attr = warn.attr = bad.attr = 0;
  /* at the side a line down its left, under the page one along its top
   * with the tabs on it */
  int x0 = inspector->side ? 1 : 0;

  for (int r = 0; r < self->h; r++) {
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc_cell(self, comp, r, c, ' ', &paper);
    }

    if (inspector->side) {
      ctui_widget_puts_cell(self, comp, r, 0, "│", strlen("│"), &dim);
    }
  }

  for (int c = 0; !inspector->side && c < self->w; c++) {
    ctui_widget_puts_cell(self, comp, 0, c, "─", strlen("─"), &dim);
  }

  /* the switch: under the page (◫ puts it at the side), at the side (⬓
   * puts it under) */
  if (self->w > DOCK_COLS + 2) {
    const char *swatch = inspector->side ? " ⬓ " : " ◫ ";
    ctui_widget_puts_cell(self, comp, 0, self->w - DOCK_COLS, swatch,
                          strlen(swatch), &code);
  }

  /* the tabs */
  int col = 2;
  for (int tab_at = 0; tab_at < TABS; tab_at++) {
    CTUI_CELL cell =
        tab_at == inspector->tab ? (inspector->focus ? sel : code) : dim;
    if (tab_at == inspector->tab) {
      cell.attr = CTUI_ATTR_BOLD;
    }

    char name[32];
    snprintf(name, sizeof name, " %s ", TAB_NAMES[tab_at]);
    put(self, comp, 0, &col, self->w, name, strlen(name), &cell);
  }

  int h = self->h - 1; /* under the tabs */
  inspector->rows = h;

  if (h < 1) {
    return;
  }

  const CTUI_WM_PAGE *page = inspector->hooks.page;
  int w = self->w;

  if (inspector->tab == TAB_STYLES) {
    why_update(inspector);
    int count = lines_of(inspector->why.s);

    for (int r = 0; r < h && inspector->top[TAB_STYLES] + r < count; r++) {
      size_t len;
      const char *line =
          line_of(inspector->why.s, inspector->top[TAB_STYLES] + r, &len);
      int at = x0;
      int decl = len > 2 && line[0] == ' ' && line[1] == ' ';
      int heading = len == 8 && !strncmp(line, "computed", 8);
      const char *open = decl ? memchr(line, ':', len) : NULL;

      if (open) {
        /* a property's name, then its value */
        put(self, comp, r + 1, &at, w, line, (size_t)(open - line), &tagc);
        put(self, comp, r + 1, &at, w, open, len - (size_t)(open - line),
            &paper);
      }

      else {
        put(self, comp, r + 1, &at, w, line, len,
            heading || r + inspector->top[TAB_STYLES] == 0 ? &hit : &code);
      }
    }

    return;
  }

  if (inspector->tab == TAB_NETWORK) {
    int total = net_rows(inspector, page);
    int *cur = &inspector->cur[TAB_NETWORK];
    int *top = &inspector->top[TAB_NETWORK];

    *cur = *cur >= total ? (total ? total - 1 : 0) : *cur;
    if (*cur < *top) {
      *top = *cur;
    }

    else if (*cur >= *top + h) {
      *top = *cur - h + 1;
    }

    for (int r = 0; r < h && *top + r < total; r++) {
      const CTUI_WM_PAGE_REQ *req =
          &page->reqs[net_req(inspector, page, *top + r)];
      int on = *top + r == *cur;
      char head[64];
      char size[16];
      char when[16];

      size_text(req->len, size, sizeof size);
      if (!req->done) {
        snprintf(when, sizeof when, "…");
      }

      else if (req->from != CTUI_WM_FETCH_NET) {
        snprintf(when, sizeof when, "cache");
      }

      else {
        snprintf(when, sizeof when, "%lldms", req->ms);
      }

      const char *kind = req->kind == 'd'   ? "doc"
                         : req->kind == 's' ? "css"
                         : req->kind == 'j' ? "js "
                         : req->kind == 'x' ? "xhr"
                         : req->kind == 'f' ? "frm"
                         : req->kind == 'p' ? "img"
                                            : "   ";
      if (req->rule) {
        /* the filter lists kept it from being fetched */
        snprintf(head, sizeof head, "blk %s %6s %7s ", kind, "", "");
      }

      else if (req->done && req->status) {
        snprintf(head, sizeof head, "%3d %s %6s %7s ", req->status, kind,
                 req->done ? size : "", when);
      }

      else {
        snprintf(head, sizeof head, "%3s %s %6s %7s ", req->done ? "---" : "",
                 kind, "", when);
      }

      CTUI_CELL cell = req->rule                            ? warn
                       : !req->done                         ? dim
                       : req->status >= 400 || !req->status ? bad
                       : req->status >= 300                 ? warn
                                                            : paper;
      if (on) {
        cell = inspector->focus ? sel : code;
        for (int k = x0; k < w; k++) {
          ctui_widget_putc_cell(self, comp, r + 1, k, ' ', &cell);
        }
      }

      int at = x0;
      put(self, comp, r + 1, &at, w, head, strlen(head), &cell);
      CTUI_CELL underline_cell = on ? cell : dim;
      /* the page's own host's: its path */
      const char *url = req->url ? req->url : "";
      const char *found = strstr(url, "://");
      size_t head_len =
          found ? strcspn(found + 3, "/") + (size_t)(found + 3 - url) : 0;

      if (head_len && page->cur.url && !strncmp(page->cur.url, url, head_len) &&
          (page->cur.url[head_len] == '/' || !page->cur.url[head_len]) &&
          url[head_len] == '/') {
        url += head_len;
      }

      put(self, comp, r + 1, &at, w, url, strlen(url), &underline_cell);
      if (req->rule) {
        put(self, comp, r + 1, &at, w, "  ← ", strlen("  ← "), &underline_cell);
        put(self, comp, r + 1, &at, w, req->rule, strlen(req->rule), &cell);
      }
    }

    if (!total) {
      int at = x0;
      const char *text =
          inspector->blocked_only
              ? "nothing blocked on this page (b: everything)"
              : "nothing fetched for this page (it came from the "
                "history, or isn't a page)";

      put(self, comp, 1, &at, w, text, strlen(text), &dim);
    }

    return;
  }

  if (inspector->tab == TAB_CONSOLE) {
    int number = page->nmsgs;
    for (int r = 0; r < h && inspector->top[TAB_CONSOLE] + r < number; r++) {
      const CTUI_WM_PAGE_MSG *msg =
          &page->msgs[inspector->top[TAB_CONSOLE] + r];
      const char *mark = msg->level == CTUI_WM_PAGE_ERROR  ? "✖ "
                         : msg->level == CTUI_WM_PAGE_WARN ? "⚠ "
                                                           : "ℹ ";
      CTUI_CELL cell = msg->level == CTUI_WM_PAGE_ERROR  ? bad
                       : msg->level == CTUI_WM_PAGE_WARN ? warn
                                                         : dim;
      int at = x0;

      put(self, comp, r + 1, &at, w, mark, strlen(mark), &cell);
      put(self, comp, r + 1, &at, w, msg->text, strlen(msg->text), &paper);
    }

    if (!number) {
      int at = x0;
      const char *text = "no messages: everything the page asked for came";

      put(self, comp, 1, &at, w, text, strlen(text), &dim);
    }

    return;
  }

  if (inspector->ol.cur < inspector->ol.top) {
    inspector->ol.top = inspector->ol.cur;
  }

  else if (inspector->ol.cur >= inspector->ol.top + h) {
    inspector->ol.top = inspector->ol.cur - h + 1;
  }

  const CMARKUP_DOM *tree = dom(inspector);
  for (int r = 0; r < h && tree && inspector->ol.top + r < inspector->ol.nrows;
       r++) {
    int row = inspector->ol.top + r;
    int node = inspector->ol.rows[row];
    int cur = row == inspector->ol.cur;
    int from;
    int to;
    int shown = cmarkup_node_spans(markup_view->doc, element(inspector, node),
                                   &from, &to);
    CTUI_CELL base = shown ? paper : dim;
    CTUI_CELL twist_cell = shown ? tagc : dim;
    CTUI_CELL rest = dim;

    if (cur) {
      base = twist_cell = rest = inspector->focus ? sel : code;
    }

    int at = x0;
    if (cur) {
      for (int c = x0; c < w; c++) {
        ctui_widget_putc_cell(self, comp, r + 1, c, ' ', &base);
      }
    }

    int indent = inspector->ol.depth[row] * 2;
    indent = indent > w / 2 ? w / 2 : indent;
    at += indent;
    const char *fold = !ctui_wm_outline_has_kids(&inspector->ol, node) ? "  "
                       : inspector->ol.open[node]                      ? "▾ "
                                                                       : "▸ ";

    put(self, comp, r + 1, &at, w, fold, strlen(fold), cur ? &base : &dim);
    if (is_match(inspector, node)) {
      CTUI_CELL hit_cell = cur ? base : hit;
      put(self, comp, r + 1, &at, w, "◆ ", strlen("◆ "), &hit_cell);
    }

    char label_text[300];
    label(inspector, node, label_text, sizeof label_text);
    size_t name = tree->nodes[node].type == CMARKUP_DOM_TEXT
                      ? 0
                      : strcspn(label_text, "#.");

    if (name) {
      put(self, comp, r + 1, &at, w, label_text, name, &twist_cell);
    }

    put(self, comp, r + 1, &at, w, label_text + name, strlen(label_text + name),
        tree->nodes[node].type == CMARKUP_DOM_TEXT ? &base : &rest);
  }
}

int ctui_wm_inspector_prompting(CTUI_WM_INSPECTOR_UI *inspector) {
  return inspector->prompt;
}

int ctui_wm_inspector_has_keys(CTUI_WM_INSPECTOR_UI *inspector) {
  return inspector->prompt || (inspector->open && inspector->focus);
}

void ctui_wm_inspector_pick(CTUI_WM_INSPECTOR_UI *inspector, int node) {
  follow(inspector);
  if (!inspector->open || node <= 0 || inspector->tab != TAB_ELEMENTS) {
    return;
  }

  if (ctui_wm_outline_reveal(&inspector->ol, node)) {
    cursor_moved(inspector);
  }
}

void ctui_wm_inspector_prompt(CTUI_WM_INSPECTOR_UI *inspector,
                              CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int col,
                              int w) {
  const char *cur = inspector->prompt == PROMPT_TAG    ? "tag: "
                    : inspector->prompt == PROMPT_TEXT ? "text: "
                                                       : "select: ";
  int len = (int)strlen(cur);

  if (w <= len + 1) {
    return;
  }

  CTUI_CELL cell = ctui_wm_markup_view_cell(view(inspector), CMARKUP_TEXT);
  cell.attr = CTUI_ATTR_BOLD;
  ctui_widget_puts_cell(self, comp, 0, col, cur, (size_t)len, &cell);
  inspector->entry.style = inspector->hooks.style;
  inspector->entry.placeholder =
      inspector->prompt == PROMPT_SELECT
          ? "a CSS selector: h2, .note, a[href$=\".pdf\"], "
            "li:nth-child(2n), div:has(> img)"
          : "";
  ctui_entry_draw(self, comp, 0, col + len, w - len, &inspector->entry, 1);
}

const char *ctui_wm_inspector_status(CTUI_WM_INSPECTOR_UI *inspector) {
  follow(inspector);
  return inspector->status[0] ? inspector->status : NULL;
}

const char *ctui_wm_inspector_hint(CTUI_WM_INSPECTOR_UI *inspector, int wide) {
  if (inspector->prompt) {
    return inspector->prompt == PROMPT_SELECT ? "Enter find · Esc back"
                                              : "Enter change it · Esc back";
  }

  if (inspector->open && inspector->focus && inspector->tab == TAB_NETWORK) {
    return wide
               ? "↑↓ move · Enter show it · y copy URL · b only the blocked "
                 "· 1-4 tabs · d dock · Tab page · t close"
               : "Enter show · y copy · b blocked · 1-4 tabs · d dock · t close";
  }

  if (inspector->open && inspector->focus && inspector->tab != TAB_ELEMENTS) {
    return wide ? "↑↓ scroll · 1-4 tabs · d dock · Tab page · t close"
                : "1-4 tabs · d dock · t close";
  }

  if (inspector->open && inspector->focus) {
    return wide
               ? "↑↓ move · ←→ fold · e tag · T text · Del remove · y copy "
                 "selector · x find it · 1-4 tabs · d dock · Tab page · t close"
               : "←→ fold · e tag · T text · Del · y copy · t close";
  }

  return NULL;
}
