/* A page's events (page.h): the user's clicks, keys, focus and typing
 * told to the listeners on the shown document's tree (dom.h). */
#include "web/page.h"

#include <stdio.h>
#include <string.h>

int ctui_wm_page_fire(CTUI_WM_PAGE *page, const char *type, int node,
                      const char *key) {
  CMARKUP_DOM *dom = cmarkup_dom_edit(page->view.doc);
  if (!dom || node < 0 || !cmarkup_dom_heard(dom, type)) {
    return 1;
  }

  /* the tree as the user left it (the controls' edits waiting for the
   * next restyle) */
  cmarkup_state_make(page->view.doc, &page->form);
  uint32_t was = dom->version;
  CMARKUP_DOM_EVENT event = {.target = node,
                             .key = key,
                             .mods = page->in.mods,
                             .button = page->in.button,
                             .x = page->in.x,
                             .y = page->in.y};
  snprintf(event.type, sizeof event.type, "%s", type);
  int elem = cmarkup_dom_dispatch(dom, &event);

  if (dom->version != was) {
    ctui_wm_page_restyle(page);
  }

  return elem;
}

void ctui_wm_page_focus_moved(CTUI_WM_PAGE *page) {
  CMARKUP_DOM *dom = cmarkup_dom_edit(page->view.doc);
  if (!dom) {
    page->focus.node = -1;
    return;
  }

  int now =
      page->view.sel >= 0
          ? cmarkup_link_node(page->view.doc, &page->view.lines, page->view.sel)
          : -1;
  int was = page->focus.node >= 0 ? cmarkup_dom_deref(dom, page->focus) : -1;

  if (now == was) {
    return;
  }

  page->focus =
      now >= 0 ? cmarkup_dom_ref(dom, now) : (CMARKUP_DOM_REF){.node = -1};
  /* :focus / :focus-within where it is now: shown when a rule cares */
  dom->focus = now > 0 ? now : 0;
  page->form.focus = now > 0 ? page->focus : (CMARKUP_DOM_REF){0};

  if (page->styled_ms <= CTUI_WM_PAGE_LIVE_MS &&
      cmarkup_live_moved(page->view.doc, CMARKUP_CSS_LIVE_FOCUS, was, now)) {
    ctui_wm_page_restyle(page);
  }

  /* the element's own, then the ones its ancestors hear; a listener may
   * have changed the tree meanwhile: each found by its ref again */
  CMARKUP_DOM_REF w =
      was >= 0 ? cmarkup_dom_ref(dom, was) : (CMARKUP_DOM_REF){.node = -1};
  CMARKUP_DOM_REF ref = page->focus;
  static const char *const OUT[] = {"blur", "focusout"};
  static const char *const IN_EVENTS[] = {"focus", "focusin"};

  for (int i = 0; i < 2 && w.node >= 0; i++) {
    ctui_wm_page_fire(page, OUT[i], cmarkup_dom_deref(dom, w), NULL);
  }

  for (int i = 0; i < 2 && ref.node >= 0; i++) {
    ctui_wm_page_fire(page, IN_EVENTS[i], cmarkup_dom_deref(dom, ref), NULL);
  }
}

/* a key's name as the web's KeyboardEvent.key says it, into out */
static void key_name(const CTUI_KEYPRESS_EVENT_DATA *keypress, char *out,
                     size_t cap) {
  static const struct {
    CTUI_KEYTYPE type;
    const char *name;
  } NAMES[] = {
      {CTUI_KEY_ENTER, "Enter"},    {CTUI_KEY_ESC, "Escape"},
      {CTUI_KEY_TAB, "Tab"},        {CTUI_KEY_BACKTAB, "Tab"},
      {CTUI_KEY_UP, "ArrowUp"},     {CTUI_KEY_DOWN, "ArrowDown"},
      {CTUI_KEY_LEFT, "ArrowLeft"}, {CTUI_KEY_RIGHT, "ArrowRight"},
      {CTUI_KEY_HOME, "Home"},      {CTUI_KEY_END, "End"},
      {CTUI_KEY_PGUP, "PageUp"},    {CTUI_KEY_PGDN, "PageDown"},
      {CTUI_KEY_DELETE, "Delete"},
  };
  for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; i++) {
    if (keypress->type == NAMES[i].type) {
      snprintf(out, cap, "%s", NAMES[i].name);
      return;
    }
  }

  uint32_t key_ch = keypress->type == CTUI_KEY_CHAR ? keypress->ch : 0;
  if (key_ch == 0x7f || key_ch == 0x08) {
    snprintf(out, cap, "Backspace");
  }

  else if (key_ch >= 0x20 && key_ch < 0x80) {
    snprintf(out, cap, "%c", (char)key_ch);
  }

  else if (key_ch >= 0x80 && key_ch < 0x800) {
    snprintf(out, cap, "%c%c", (char)(0xc0 | key_ch >> 6),
             (char)(0x80 | (key_ch & 63)));
  }

  else if (key_ch >= 0x800 && key_ch < 0x10000) {
    snprintf(out, cap, "%c%c%c", (char)(0xe0 | key_ch >> 12),
             (char)(0x80 | (key_ch >> 6 & 63)), (char)(0x80 | (key_ch & 63)));
  }

  else if (key_ch >= 0x10000 && key_ch < 0x110000) {
    snprintf(out, cap, "%c%c%c%c", (char)(0xf0 | key_ch >> 18),
             (char)(0x80 | (key_ch >> 12 & 63)),
             (char)(0x80 | (key_ch >> 6 & 63)), (char)(0x80 | (key_ch & 63)));
  }

  else {
    snprintf(out, cap, "Unidentified");
  }
}

/* the body (else the document): where a key goes with no focus */
static int body_of(const CMARKUP_DOM *dom) {
  for (int elem = 0; (elem = cmarkup_dom_next(dom, elem, 0, 0)) >= 0;) {
    if (!strcmp(cmarkup_dom_name(dom, elem), "body")) {
      return elem;
    }
  }

  return 0;
}

int ctui_wm_page_keydown(CTUI_WM_PAGE *page,
                         const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  CMARKUP_DOM *dom = cmarkup_dom_edit(page->view.doc);
  if (!dom || !cmarkup_dom_heard(dom, "keydown")) {
    return 0;
  }

  int at = page->focus.node >= 0 ? cmarkup_dom_deref(dom, page->focus) : -1;
  char key[16];

  key_name(keypress, key, sizeof key);
  ctui_wm_page_input(page, keypress->mods, -1, -1, 0);
  int is_prevented =
      !ctui_wm_page_fire(page, "keydown", at >= 0 ? at : body_of(dom), key);

  ctui_wm_page_input(page, 0, -1, -1, 0);
  return is_prevented;
}

/* how deep the elements entered or left at once are told */
#define HOVER_DEPTH 64

/* `elem`'s element chain up from it (`elem` itself first) as refs into out,
 * those not up from other: how many */
static int chain_from(const CMARKUP_DOM *dom, int elem, int other,
                      CMARKUP_DOM_REF *out) {
  int count = 0;
  for (; elem > 0 && count < HOVER_DEPTH; elem = dom->nodes[elem].parent) {
    int shared = 0;
    for (int other_at = other; other_at > 0 && !shared;
         other_at = dom->nodes[other_at].parent) {
      shared = other_at == elem;
    }

    if (shared) {
      break;
    }

    out[count++] = cmarkup_dom_ref(dom, elem);
  }

  return count;
}

int ctui_wm_page_hover(CTUI_WM_PAGE *page, const CTUI_WIDGET *self,
                       const CTUI_MOUSE_EVENT_DATA *mouse) {
  CMARKUP_DOM *dom = cmarkup_dom_edit(page->view.doc);
  if (!dom) {
    page->form.hover = (CMARKUP_DOM_REF){0};
    return 0;
  }

  int now =
      mouse ? ctui_wm_page_node_at(page, self, mouse->row, mouse->col) : -1;
  if (now > 0 && ctui_wm_markup_view_link_at(&page->view, self, mouse->row,
                                             mouse->col) < 0) {
    /* the nearest text on the line is a link's, the pointer beside it:
     * over what holds the link, not the link */
    for (int elem = now; elem > 0; elem = dom->nodes[elem].parent) {
      if (!strcmp(cmarkup_dom_name(dom, elem), "a")) {
        now = dom->nodes[elem].parent;
      }
    }
  }

  int was = cmarkup_dom_deref(dom, page->form.hover);
  now = now > 0 ? now : 0;
  was = was > 0 ? was : 0;
  int waiting = page->restyle;

  if (mouse) {
    ctui_wm_page_input(page, mouse->mods, mouse->col - self->x,
                       mouse->row - self->y + page->view.top, 0);
  }

  if (now == was) {
    if (now) {
      ctui_wm_page_fire(page, "mousemove", now, NULL);
    }

    ctui_wm_page_input(page, 0, -1, -1, 0);
    return page->restyle && !waiting;
  }

  dom->hover = now;
  page->form.hover = now ? cmarkup_dom_ref(dom, now) : (CMARKUP_DOM_REF){0};

  if (page->styled_ms <= CTUI_WM_PAGE_LIVE_MS &&
      cmarkup_live_moved(page->view.doc, CMARKUP_CSS_LIVE_HOVER, was, now)) {
    ctui_wm_page_restyle(page);
  }

  /* as a browser tells it: out of the old one and each element left (the
   * innermost first), over the new one and each element entered (the
   * outermost first); a listener may change the tree meanwhile: each
   * found by its ref again */
  if (cmarkup_dom_heard(dom, "mouseout") ||
      cmarkup_dom_heard(dom, "mouseover") ||
      cmarkup_dom_heard(dom, "mouseleave") ||
      cmarkup_dom_heard(dom, "mouseenter") ||
      cmarkup_dom_heard(dom, "mousemove")) {
    CMARKUP_DOM_REF left[HOVER_DEPTH];
    CMARKUP_DOM_REF entered[HOVER_DEPTH];
    CMARKUP_DOM_REF to = page->form.hover;
    int nl = chain_from(dom, was, now, left);
    int new_count = chain_from(dom, now, was, entered);

    if (was) {
      ctui_wm_page_fire(page, "mouseout", cmarkup_dom_deref(dom, left[0]),
                        NULL);
    }

    for (int i = 0; i < nl; i++) {
      ctui_wm_page_fire(page, "mouseleave", cmarkup_dom_deref(dom, left[i]),
                        NULL);
    }

    if (now) {
      ctui_wm_page_fire(page, "mouseover", cmarkup_dom_deref(dom, to), NULL);
    }

    for (int i = new_count - 1; i >= 0; i--) {
      ctui_wm_page_fire(page, "mouseenter", cmarkup_dom_deref(dom, entered[i]),
                        NULL);
    }

    if (now) {
      ctui_wm_page_fire(page, "mousemove", cmarkup_dom_deref(dom, to), NULL);
    }
  }

  ctui_wm_page_input(page, 0, -1, -1, 0);
  return page->restyle && !waiting;
}

void ctui_wm_page_input(CTUI_WM_PAGE *page, unsigned mods, int x, int y,
                        int button) {
  page->in.mods =
      mods & (CMARKUP_DOM_SHIFT | CMARKUP_DOM_ALT | CMARKUP_DOM_CTRL);
  page->in.x = x;
  page->in.y = y;
  page->in.button = button;
}

int ctui_wm_page_node_at(const CTUI_WM_PAGE *page, const CTUI_WIDGET *self,
                         int row, int col) {
  if (!page->view.doc || !ctui_widget_contains(self, row, col)) {
    return -1;
  }

  return cmarkup_node_at(page->view.doc, &page->view.lines,
                         page->view.top + row - self->y, col - self->x);
}

int ctui_wm_page_field_typed(CTUI_WM_PAGE *page, const char *text, int final) {
  const CMARKUP_DOM *dom = cmarkup_dom(page->view.doc);
  if (!dom || page->field <= 0 || page->field >= dom->nnodes) {
    return CTUI_WM_PAGE_NONE;
  }

  int heard =
      cmarkup_dom_heard(dom, "input") || cmarkup_dom_heard(dom, "change");
  if (!final && !heard) {
    return CTUI_WM_PAGE_NONE;
  }

  if (cmarkup_state_set(&page->form, dom, page->field, "value", text) != 0) {
    return CTUI_WM_PAGE_NONE;
  }

  int node = page->field;
  ctui_wm_page_fire(page, "input", node, NULL);

  if (!final) {
    return CTUI_WM_PAGE_NONE;
  }

  ctui_wm_page_fire(page, "change", node, NULL);
  page->field = -1;
  ctui_wm_page_restyle(page);

  return CTUI_WM_PAGE_DONE;
}
