/* ctui-web's page view: the keys and the pointer -- the address bar and
 * a page's text field typed into, the toolbar's buttons, links and
 * controls clicked (browser_internal.h) */
#define _GNU_SOURCE

#include "browser_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* --- input --- */

/* the page's text field (its field) typed into where it is on the page
 * (a frame's: in the address bar, what it is before it), its text there
 * to begin with -- first: a key typed while it had the focus, added to
 * it (NULL none) */
void ctui_wm_web_br_field_edit(const CTUI_KEYPRESS_EVENT_DATA *first) {
  CTUI_WM_PAGE *p = ctui_wm_web_br_pg();
  CTUI_BUF v = {0}, label = {0};
  ctui_wm_markup_control_value(p->view.doc, p->field, &v, &label);
  snprintf(g_field_label, sizeof g_field_label, "%s",
           label.s && label.len ? label.s : "Text:");
  /* a password field's text as dots, here as on the page */
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  const char *type = d ? ctui_wm_dom_attr(d, p->field, "type") : NULL;
  g_infield.secret = g_field_secret = type && !strcasecmp(type, "password");
  int r, c, w;
  if (p == &g_wv->page &&
      ctui_wm_markup_view_link_box(&p->view, p->view.sel, &r, &c, &w) == 0) {
    g_editing = EDIT_INFIELD;
    ctui_entry_set(&g_infield, v.s ? v.s : "");
    if (first) {
      ctui_entry_key(&g_infield, first);
      ctui_wm_page_field_typed(p, g_infield.buf, 0);
    }
  } else {
    g_editing = EDIT_FIELD;
    ctui_entry_set(&g_addr, v.s ? v.s : "");
    if (first) {
      ctui_entry_key(&g_addr, first);
    }
  }
  free(v.s);
  free(label.s);
  ctui_wm_web_br_status(0, "");
}

int ctui_wm_web_br_field_follow(void) {
  CTUI_WM_PAGE *p = &g_wv->page;
  if (g_editing != EDIT_INFIELD) {
    return 0;
  }
  ctui_wm_page_settle(p);
  if (!p->view.width) {
    return 0; /* the selection's where the next layout puts it */
  }
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  int now = d && p->view.sel >= 0
                ? ctui_wm_markup_control(p->view.doc, p->view.sel)
                : -1;
  if (now > 0 && now == p->field) {
    return 0;
  }
  if (now <= 0 || !ctui_wm_markup_is_field(d, now)) {
    g_editing = EDIT_NONE;
    p->field = -1;
    return 1;
  }
  /* what was typed goes along, unless the new field has text of its own */
  char typed[4096];
  snprintf(typed, sizeof typed, "%s", g_infield.buf);
  p->field = now;
  ctui_wm_web_br_field_edit(NULL);
  if (!*g_infield.buf && *typed) {
    ctui_entry_set(&g_infield, typed);
    ctui_wm_page_field_typed(p, g_infield.buf, 0);
  }
  return 1;
}

/* the selected link is a text field on the page shown (not a frame's):
 * a key typed goes into it */
static int field_selected(void) {
  CTUI_WM_PAGE *p = ctui_wm_web_br_pg();
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  return d && p == &g_wv->page && p->view.sel >= 0 &&
         ctui_wm_markup_is_field(
             d, ctui_wm_markup_control(p->view.doc, p->view.sel));
}

/* a key while the field typed into in place has them: the field's
 * (the page's listeners hear it first) */
static void infield_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  CTUI_WM_PAGE *p = &g_wv->page;
  if (ctui_wm_page_keydown(p, kp)) {
    return;
  }
  char text[4096];
  snprintf(text, sizeof text, "%s", g_infield.buf);
  if (kp->type == CTUI_KEY_ENTER) {
    /* set, its form sent when Enter sends it */
    g_editing = EDIT_NONE;
    ctui_wm_web_br_did(ctui_wm_page_field_text(p, text));
  } else if (kp->type == CTUI_KEY_ESC) {
    /* left as it was, the focus off it: the keys are the app's again */
    g_editing = EDIT_NONE;
    p->field = -1;
    p->view.sel = -1;
    ctui_wm_page_focus_moved(p);
    ctui_wm_web_br_status(0, "");
  } else if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB ||
             kp->type == CTUI_KEY_UP || kp->type == CTUI_KEY_DOWN) {
    /* kept, and on to the next (the previous) control or link */
    g_editing = EDIT_NONE;
    ctui_wm_page_field_typed(p, text, 1);
    CTUI_KEYPRESS_EVENT_DATA k = *kp;
    if (kp->type == CTUI_KEY_UP || kp->type == CTUI_KEY_DOWN) {
      k = (CTUI_KEYPRESS_EVENT_DATA){
          .type = CTUI_KEY_TAB,
          .mods = kp->type == CTUI_KEY_UP ? CTUI_MOD_SHIFT : 0};
    }
    ctui_wm_page_key(p, &k);
  } else {
    ctui_entry_key(&g_infield, kp);
    if (strcmp(text, g_infield.buf)) {
      ctui_wm_page_field_typed(p, g_infield.buf, 0);
    }
  }
}

/* a key that types something (a field with the focus takes it) */
static int typing(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  return kp->type == CTUI_KEY_CHAR &&
         !(kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT)) && kp->ch >= 0x20 &&
         kp->ch != 0x7f;
}

static int is_char(const CTUI_KEYPRESS_EVENT_DATA *kp, uint32_t ch) {
  return kp->type == CTUI_KEY_CHAR && kp->ch == ch &&
         !(kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

/* Ctrl+letter: its control code, or the letter with Ctrl (kitty's keys) */
static int is_ctrl(const CTUI_KEYPRESS_EVENT_DATA *kp, char letter) {
  return kp->type == CTUI_KEY_CHAR &&
         (kp->ch == (uint32_t)(letter & 0x1f) ||
          ((kp->mods & CTUI_MOD_CTRL) &&
           (kp->ch == (uint32_t)letter || kp->ch == (uint32_t)(letter - 32))));
}

/* the tabs' keys, wherever the keys are (the address bar, a field):
 * Ctrl+T a new one, Ctrl+W this one closed, Ctrl+PgDn / Ctrl+PgUp the
 * next / previous, Alt+1..9 the first nine (9: the last) */
static int tab_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int cur = ctui_wm_web_br_tab_index();
  if (is_ctrl(kp, 't')) {
    ctui_wm_web_br_tab_open("", 1, "");
    ctui_wm_web_br_edit(1);
  } else if (is_ctrl(kp, 'w')) {
    ctui_wm_web_br_tab_close(cur);
  } else if ((kp->mods & CTUI_MOD_CTRL) &&
             (kp->type == CTUI_KEY_PGDN || kp->type == CTUI_KEY_PGUP)) {
    int to = cur + (kp->type == CTUI_KEY_PGDN ? 1 : -1);
    ctui_wm_web_br_tab_show((to + g_ntabs) % g_ntabs);
  } else if (kp->type == CTUI_KEY_CHAR && (kp->mods & CTUI_MOD_ALT) &&
             !(kp->mods & CTUI_MOD_CTRL) && kp->ch >= '1' && kp->ch <= '9') {
    ctui_wm_web_br_tab_show(kp->ch == '9' ? g_ntabs - 1 : (int)kp->ch - '1');
  } else {
    return 0;
  }
  return 1;
}

/* a link opened in a new tab (a middle click, Ctrl+click): link on p
 * resolved, a page's address (not a control, a #fragment, a script) */
static int link_tab(CTUI_WM_PAGE *p, int link) {
  const char *l =
      link >= 0 ? ctui_wm_markup_view_link_url(&p->view, link) : NULL;
  char url[4096];
  if (!l || !*l || l[0] == '#' || !strncasecmp(l, "javascript:", 11) ||
      ctui_wm_markup_control(p->view.doc, link) >= 0 ||
      ctui_wm_page_resolve(p, l, url, sizeof url) != 0) {
    return 0;
  }
  ctui_wm_web_br_tab_open(url, 0, "");
  return 1;
}

int ctui_wm_web_br_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  ctui_wm_web_br_hover(
      -1); /* a key moves the page under the pointer, or another comes */
  if (g_dlg.open) {
    int r = ctui_dialog_key(&g_dlg, kp);
    if (r == CTUI_DIALOG_CHOSEN || r == CTUI_DIALOG_CANCEL) {
      ctui_wm_web_br_dlg_done(r == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  if (ctui_wm_web_br_siteprefs_key(kp)) {
    return 1;
  }
  if (tab_key(kp)) {
    return 1;
  }
  if (g_editing == EDIT_INFIELD) {
    infield_key(kp);
    return 1;
  }
  if (g_editing) {
    if (kp->type == CTUI_KEY_ENTER) {
      char in[sizeof g_addr_text];
      snprintf(in, sizeof in, "%s", g_addr_text);
      if (g_editing == EDIT_FIELD) {
        g_editing = EDIT_NONE;
        ctui_wm_web_br_did(ctui_wm_page_field_text(ctui_wm_web_br_pg(), in));
      } else {
        ctui_wm_web_br_edit(0);
        ctui_wm_web_br_go(in);
      }
    } else if (kp->type == CTUI_KEY_ESC) {
      ctui_wm_web_br_edit(0);
    } else {
      ctui_entry_key(&g_addr, kp);
    }
    return 1;
  }
  if (ctui_wm_web_br_menu_key(kp)) {
    return 1;
  }
  /* a text field with the focus takes what's typed (before the app's
   * letters and the console's) */
  if (typing(kp) && !ctui_wm_inspector_has_keys() && field_selected()) {
    CTUI_WM_PAGE *fp = ctui_wm_web_br_pg();
    fp->field = ctui_wm_markup_control(fp->view.doc, fp->view.sel);
    ctui_wm_web_br_field_edit(kp);
    return 1;
  }
  if (kp->type == CTUI_KEY_CHAR &&
      (kp->ch == 0x04 ||
       ((kp->mods & CTUI_MOD_CTRL) && (kp->ch == 'd' || kp->ch == 'D')))) {
    ctui_wm_web_br_menu_act(CTUI_WM_WEB_ACT_ADD_BOOKMARK, 0);
    return 1;
  }
  int shape = ctui_wm_inspector_shape();
  if (ctui_wm_inspector_key(kp)) {
    ctui_wm_web_br_console_moved(shape);
    return 1;
  }
  /* the page's listeners before the app's keys */
  if (ctui_wm_page_keydown(ctui_wm_web_br_pg(), kp)) {
    return 1;
  }
  if (kp->type == CTUI_KEY_CHAR &&
      (kp->ch == 0x0f ||
       ((kp->mods & CTUI_MOD_CTRL) && (kp->ch == 'o' || kp->ch == 'O')))) {
    ctui_wm_web_br_open_file();
    return 1;
  }
  if ((kp->type == CTUI_KEY_CHAR && (kp->mods & CTUI_MOD_CTRL) &&
       (kp->ch == 'l' || kp->ch == 'L' || kp->ch == 0x0c)) ||
      kp->type == CTUI_KEY_F6 || is_char(kp, 'g')) {
    ctui_wm_web_br_edit(1);
    return 1;
  }
  if (is_char(kp, 'q')) {
    ctui_app_quit();
    return 1;
  }
  if (is_char(kp, 'p')) {
    ctui_wm_web_br_logins();
    return 1;
  }
  if (is_char(kp, 'K')) {
    ctui_wm_web_br_site_ask();
    return 1;
  }
  if (is_char(kp, 'F')) {
    ctui_wm_web_br_filters_toggle();
    return 1;
  }
  if (is_char(kp, 'S')) {
    ctui_wm_web_br_siteprefs_show();
    return 1;
  }
  if (is_char(kp, 'U')) {
    ctui_wm_web_br_style_edit();
    return 1;
  }
  if (is_char(kp, 'u')) {
    ctui_wm_web_br_styles_toggle();
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC && !g_wv->page.job && !g_loading &&
      ctui_wm_appshell_esc_quits(g_sh)) {
    ctui_app_quit();
    return 1;
  }
  char url[4096];
  CTUI_WM_PAGE *p = ctui_wm_web_br_pg();
  if (is_char(kp, 'w') || is_char(kp, 'W')) {
    if (ctui_wm_panes_count()) {
      ctui_wm_panes_cycle(kp->ch == 'W' ? -1 : 1);
    } else {
      ctui_wm_iframes_cycle(kp->ch == 'W' ? -1 : 1);
    }
    ctui_wm_web_br_status(0, "");
    return 1;
  }
  if (is_char(kp, 'o')) {
    if (p->err[0] && p->outside[0] && !p->job) {
      ctui_wm_web_br_open_outside(p->outside);
    } else if (ctui_wm_page_link(p, url, sizeof url) == 0) {
      ctui_wm_web_br_open_outside(url);
    }
    return 1;
  }
  if (is_char(kp, 'y')) {
    if (ctui_wm_page_link(p, url, sizeof url) == 0) {
      ctui_wm_web_br_copy(url);
    }
    return 1;
  }
  if (is_char(kp, 'r')) {
    ctui_wm_web_br_reader(p);
    return 1;
  }
  if (is_char(kp, 'j') || is_char(kp, 'k')) {
    CTUI_KEYPRESS_EVENT_DATA k = {.type = kp->ch == 'j' ? CTUI_KEY_DOWN
                                                        : CTUI_KEY_UP};
    ctui_wm_markup_view_key(&p->view, &k);
    return 1;
  }
  /* a link a page's menu drops from: the menu, not the link */
  if (kp->type == CTUI_KEY_ENTER && !kp->mods &&
      ctui_wm_web_br_page_menu(p->view.sel)) {
    return 1;
  }
  /* in frames: back and forward through the frames' history */
  int alt = (kp->mods & CTUI_MOD_ALT) != 0;
  if (p != &g_wv->page && ((kp->type == CTUI_KEY_CHAR && !alt &&
                            (kp->ch == 0x7F || kp->ch == 0x08)) ||
                           (alt && kp->type == CTUI_KEY_LEFT))) {
    ctui_wm_web_br_did(ctui_wm_web_br_page_back() ? CTUI_WM_PAGE_DONE
                                                  : CTUI_WM_PAGE_START);
    return 1;
  }
  if (p != &g_wv->page && alt && kp->type == CTUI_KEY_RIGHT) {
    ctui_wm_web_br_page_forward();
    return 1;
  }
  int what = ctui_wm_page_key(p, kp);
  /* reload and Esc: the frameset's too */
  if (kp->type == CTUI_KEY_ESC && what == CTUI_WM_PAGE_NONE) {
    ctui_wm_web_br_stop_all();
  }
  ctui_wm_web_br_did(what);
  return what != CTUI_WM_PAGE_NONE;
}

/* a toolbar button pressed */
static void tb_act(int b) {
  switch (b) {
  case TB_BACK:
    ctui_wm_web_br_did(ctui_wm_web_br_page_back() ? CTUI_WM_PAGE_DONE
                                                  : CTUI_WM_PAGE_START);
    break;
  case TB_FWD:
    ctui_wm_web_br_page_forward();
    break;
  case TB_RELOAD:
    ctui_wm_page_reload(&g_wv->page);
    break;
  case TB_HOME:
    ctui_wm_web_br_go_home();
    break;
  case TB_STOP:
    ctui_wm_web_br_stop_all();
    break;
  default:
    break;
  }
}

/* the drawn chrome's toolbar: a button held down and let go over it (as
 * 95's), the field clicked into */
static int chrome_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  int row = m->row - g_bar_w.y - MENU_ROWS, col = m->col - g_bar_w.x;
  int b = row >= 0 && row < TB_ROWS && col < TBS * TB_COLS ? col / TB_COLS : -1;
  if (m->action == CTUI_MOUSE_RELEASE && g_pressed >= 0) {
    int was = g_pressed;
    g_pressed = -1;
    if (b == was && ctui_wm_web_br_tb_enabled(b)) {
      tb_act(b);
    }
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0 ||
      !ctui_widget_contains(&g_bar_w, m->row, m->col)) {
    return 0;
  }
  if (b >= 0 && ctui_wm_web_br_tb_enabled(b)) {
    g_pressed = b;
  } else if (row == TB_ROWS && col > LOC_COL &&
             col < g_bar_w.w - ctui_wm_web_br_throb_cols() - 1) {
    if (!g_editing) {
      ctui_wm_web_br_edit(1);
    }
    ctui_entry_click(&g_addr, col - LOC_COL - 1);
  }
  return 1;
}

/* the page drawn at screen cell (row, col): a frame's (focus: it gets
 * the keys), else the page's own; *w where it's drawn */
static CTUI_WM_PAGE *page_at(int row, int col, CTUI_WIDGET **w, int focus) {
  return ctui_wm_webview_at(g_wv, &g_page_w, row, col, w, focus);
}

int ctui_wm_web_br_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;

  if (g_dlg.open) {
    int r = ctui_dialog_mouse(&g_dlg, m);
    if (r == CTUI_DIALOG_CHOSEN || r == CTUI_DIALOG_CANCEL) {
      ctui_wm_web_br_dlg_done(r == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  if (ctui_wm_web_br_siteprefs_mouse(m)) {
    return 1;
  }
  ctui_wm_panes_sync(&g_wv->page);
  /* the mouse's own back / forward, anywhere in the window */
  if (m->button == CTUI_MOUSE_BUTTON_BACK ||
      m->button == CTUI_MOUSE_BUTTON_FORWARD) {
    if (m->action == CTUI_MOUSE_PRESS) {
      if (g_editing) {
        ctui_wm_web_br_edit(0);
      }
      tb_act(m->button == CTUI_MOUSE_BUTTON_BACK ? TB_BACK : TB_FWD);
    }
    return 1;
  }
  if (ctui_wm_web_br_menu_mouse(m)) {
    return 1;
  }
  if (ctui_wm_web_br_tabs_mouse(m)) {
    return 1;
  }
  if (g_editing == EDIT_INFIELD && m->action == CTUI_MOUSE_PRESS) {
    if (g_infield_cols > 0 && m->row == g_infield_row &&
        m->col >= g_infield_col && m->col < g_infield_col + g_infield_cols) {
      ctui_entry_click(&g_infield, m->col - g_infield_col);
      return 1;
    }
    /* a click away: what was typed kept */
    g_editing = EDIT_NONE;
    ctui_wm_page_field_typed(&g_wv->page, g_infield.buf, 1);
  }
  CTUI_WIDGET *pw;
  CTUI_WM_PAGE *p = page_at(m->row, m->col, &pw, 0);
  if (m->action == CTUI_MOUSE_MOTION) {
    if (ctui_wm_webview_hover(g_wv, &g_page_w, m)) {
      return 1;
    }
    if (m->button < 0) {
      return 0; /* only a held one drags (the page's scrollbar) */
    }
  }
  if (ctui_wm_web_br_chrome(g_bar_w.w) &&
      (g_pressed >= 0 || ctui_widget_contains(&g_bar_w, m->row, m->col))) {
    return chrome_mouse(m);
  }
  if (ctui_widget_contains(&g_bar_w, m->row, m->col)) {
    if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
      return 0;
    }
    int col = m->col - g_bar_w.x;
    if (col < BTNS * BTN_COLS) {
      int b = col / BTN_COLS;
      if (b == BTN_BACK) {
        ctui_wm_web_br_did(ctui_wm_web_br_page_back() ? CTUI_WM_PAGE_DONE
                                                      : CTUI_WM_PAGE_START);
      } else if (b == BTN_FWD) {
        ctui_wm_web_br_page_forward();
      } else if (g_wv->page.job || g_loading) {
        ctui_wm_web_br_stop_all();
      } else {
        ctui_wm_page_reload(&g_wv->page);
      }
    } else if (col >= ADDR_COL) {
      if (!g_editing) {
        ctui_wm_web_br_edit(1);
      }
      ctui_entry_click(&g_addr, col - ADDR_COL);
    }
    return 1;
  }
  if (g_editing && m->action == CTUI_MOUSE_PRESS) {
    ctui_wm_web_br_edit(0);
  }
  int shape = ctui_wm_inspector_shape();
  if (ctui_wm_inspector_mouse(&g_tree_w, m)) {
    ctui_wm_web_br_console_moved(shape);
    return 1;
  }
  CTUI_WM_PAGE *had = ctui_wm_web_br_pg();
  if (m->action == CTUI_MOUSE_PRESS) {
    /* a click in a frame gives it the keys */
    p = page_at(m->row, m->col, &pw, 1);
  }
  /* a middle click or Ctrl+click on a link: in a new tab, behind */
  if (m->action == CTUI_MOUSE_PRESS &&
      (m->button == 1 || (m->button == 0 && (m->mods & CTUI_MOD_CTRL))) &&
      link_tab(p, ctui_wm_markup_view_link_at(&p->view, pw, m->row, m->col))) {
    return 1;
  }
  if (m->action == CTUI_MOUSE_PRESS && m->button == 0 &&
      ctui_wm_web_br_page_menu(
          ctui_wm_markup_view_link_at(&p->view, pw, m->row, m->col))) {
    return 1;
  }
  if (m->action == CTUI_MOUSE_PRESS && m->button == 0 && p == &g_wv->page) {
    /* the dev console open: the element clicked is the tree's cursor */
    ctui_wm_inspector_pick(ctui_wm_page_node_at(p, pw, m->row, m->col));
  }
  int what = ctui_wm_webview_mouse(g_wv, &g_page_w, &p, pw, m);
  ctui_wm_web_br_did(what);
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    /* another link under the pointer, maybe */
    ctui_wm_webview_hover(g_wv, &g_page_w, m);
  }
  return what != CTUI_WM_PAGE_NONE || ctui_wm_web_br_pg() != had;
}
