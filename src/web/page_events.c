/* A page's events (page.h): the user's clicks, keys, focus and typing
 * told to the listeners on the shown document's tree (dom.h). */
#include "web/page.h"
#include "web/page_internal.h"

#include <stdio.h>
#include <string.h>

int ctui_wm_page_fire(CTUI_WM_PAGE *p, const char *type, int node,
                      const char *key) {
  CTUI_WM_DOM *d = ctui_wm_markup_dom_edit(p->view.doc);
  if (!d || node < 0 || !ctui_wm_dom_heard(d, type)) {
    return 1;
  }
  /* the tree as the user left it (the controls' edits waiting for the
   * next restyle) */
  ctui_wm_markup_state_make(p->view.doc, &p->form);
  uint32_t was = d->version;
  CTUI_WM_DOM_EVENT ev = {.target = node,
                          .key = key,
                          .mods = p->in.mods,
                          .button = p->in.button,
                          .x = p->in.x,
                          .y = p->in.y};
  snprintf(ev.type, sizeof ev.type, "%s", type);
  int go = ctui_wm_dom_dispatch(d, &ev);
  if (d->version != was) {
    ctui_wm_page_restyle(p);
  }
  return go;
}

void ctui_wm_page_focus_moved(CTUI_WM_PAGE *p) {
  CTUI_WM_DOM *d = ctui_wm_markup_dom_edit(p->view.doc);
  if (!d) {
    p->focus.node = -1;
    return;
  }
  int now =
      p->view.sel >= 0
          ? ctui_wm_markup_link_node(p->view.doc, &p->view.lines, p->view.sel)
          : -1;
  int was = p->focus.node >= 0 ? ctui_wm_dom_deref(d, p->focus) : -1;
  if (now == was) {
    return;
  }
  p->focus = now >= 0 ? ctui_wm_dom_ref(d, now) : (CTUI_WM_DOM_REF){.node = -1};
  /* the element's own, then the ones its ancestors hear; a listener may
   * have changed the tree meanwhile: each found by its ref again */
  CTUI_WM_DOM_REF w =
      was >= 0 ? ctui_wm_dom_ref(d, was) : (CTUI_WM_DOM_REF){.node = -1};
  CTUI_WM_DOM_REF n = p->focus;
  static const char *const OUT[] = {"blur", "focusout"}, *const IN[] = {
                                                             "focus",
                                                             "focusin"};
  for (int i = 0; i < 2 && w.node >= 0; i++) {
    ctui_wm_page_fire(p, OUT[i], ctui_wm_dom_deref(d, w), NULL);
  }
  for (int i = 0; i < 2 && n.node >= 0; i++) {
    ctui_wm_page_fire(p, IN[i], ctui_wm_dom_deref(d, n), NULL);
  }
}

/* a key's name as the web's KeyboardEvent.key says it, into out */
static void key_name(const CTUI_KEYPRESS_EVENT_DATA *kp, char *out,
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
    if (kp->type == NAMES[i].type) {
      snprintf(out, cap, "%s", NAMES[i].name);
      return;
    }
  }
  uint32_t c = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (c == 0x7f || c == 0x08) {
    snprintf(out, cap, "Backspace");
  } else if (c >= 0x20 && c < 0x80) {
    snprintf(out, cap, "%c", (char)c);
  } else if (c >= 0x80 && c < 0x800) {
    snprintf(out, cap, "%c%c", (char)(0xc0 | c >> 6), (char)(0x80 | (c & 63)));
  } else if (c >= 0x800 && c < 0x10000) {
    snprintf(out, cap, "%c%c%c", (char)(0xe0 | c >> 12),
             (char)(0x80 | (c >> 6 & 63)), (char)(0x80 | (c & 63)));
  } else if (c >= 0x10000 && c < 0x110000) {
    snprintf(out, cap, "%c%c%c%c", (char)(0xf0 | c >> 18),
             (char)(0x80 | (c >> 12 & 63)), (char)(0x80 | (c >> 6 & 63)),
             (char)(0x80 | (c & 63)));
  } else {
    snprintf(out, cap, "Unidentified");
  }
}

/* the body (else the document): where a key goes with no focus */
static int body_of(const CTUI_WM_DOM *d) {
  for (int e = 0; (e = ctui_wm_dom_next(d, e, 0, 0)) >= 0;) {
    if (!strcmp(ctui_wm_dom_name(d, e), "body")) {
      return e;
    }
  }
  return 0;
}

int ctui_wm_page_keydown(CTUI_WM_PAGE *p, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  CTUI_WM_DOM *d = ctui_wm_markup_dom_edit(p->view.doc);
  if (!d || !ctui_wm_dom_heard(d, "keydown")) {
    return 0;
  }
  int at = p->focus.node >= 0 ? ctui_wm_dom_deref(d, p->focus) : -1;
  char key[16];
  key_name(kp, key, sizeof key);
  ctui_wm_page_input(p, kp->mods, -1, -1, 0);
  int r = !ctui_wm_page_fire(p, "keydown", at >= 0 ? at : body_of(d), key);
  ctui_wm_page_input(p, 0, -1, -1, 0);
  return r;
}

void ctui_wm_page_input(CTUI_WM_PAGE *p, unsigned mods, int x, int y,
                        int button) {
  p->in.mods = mods & (CTUI_WM_DOM_SHIFT | CTUI_WM_DOM_ALT | CTUI_WM_DOM_CTRL);
  p->in.x = x;
  p->in.y = y;
  p->in.button = button;
}

int ctui_wm_page_node_at(const CTUI_WM_PAGE *p, const CTUI_WIDGET *self,
                         int row, int col) {
  if (!p->view.doc || !ctui_widget_contains(self, row, col)) {
    return -1;
  }
  return ctui_wm_markup_node_at(p->view.doc, &p->view.lines,
                                p->view.top + row - self->y, col - self->x);
}

int ctui_wm_page_field_typed(CTUI_WM_PAGE *p, const char *text, int final) {
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  if (!d || p->field <= 0 || p->field >= d->nnodes) {
    return CTUI_WM_PAGE_NONE;
  }
  int heard = ctui_wm_dom_heard(d, "input") || ctui_wm_dom_heard(d, "change");
  if (!final && !heard) {
    return CTUI_WM_PAGE_NONE;
  }
  if (ctui_wm_markup_state_set(&p->form, d, p->field, "value", text) != 0) {
    return CTUI_WM_PAGE_NONE;
  }
  int node = p->field;
  ctui_wm_page_fire(p, "input", node, NULL);
  if (!final) {
    return CTUI_WM_PAGE_NONE;
  }
  ctui_wm_page_fire(p, "change", node, NULL);
  p->field = -1;
  ctui_wm_page_restyle(p);
  return CTUI_WM_PAGE_DONE;
}
