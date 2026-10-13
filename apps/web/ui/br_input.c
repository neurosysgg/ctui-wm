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
void ctui_wm_web_br_field_edit(WEB_UI *ui,
                               const CTUI_KEYPRESS_EVENT_DATA *first) {
  CTUI_WM_PAGE *p = ctui_wm_web_br_pg(ui);
  CTUI_BUF v = {0}, label = {0};
  ctui_wm_markup_control_value(p->view.doc, p->field, &v, &label);
  snprintf(ui->field_label, sizeof ui->field_label, "%s",
           label.s && label.len ? label.s : "Text:");
  /* a password field's text as dots, here as on the page */
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  const char *type = d ? ctui_wm_dom_attr(d, p->field, "type") : NULL;
  ui->infield.secret = ui->field_secret = type && !strcasecmp(type, "password");
  int r, c, w;
  if (p == &ui->wv->page &&
      ctui_wm_markup_view_link_box(&p->view, p->view.sel, &r, &c, &w) == 0) {
    ui->editing = EDIT_INFIELD;
    ctui_entry_set(&ui->infield, v.s ? v.s : "");
    if (first) {
      ctui_entry_key(&ui->infield, first);
      ctui_wm_page_field_typed(p, ui->infield.buf, 0);
    }
  } else {
    ui->editing = EDIT_FIELD;
    ctui_entry_set(&ui->addr, v.s ? v.s : "");
    if (first) {
      ctui_entry_key(&ui->addr, first);
    }
  }
  free(v.s);
  free(label.s);
  ctui_wm_web_br_status(ui, 0, "");
}

int ctui_wm_web_br_field_follow(WEB_UI *ui) {
  CTUI_WM_PAGE *p = &ui->wv->page;
  if (ui->editing != EDIT_INFIELD) {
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
    ui->editing = EDIT_NONE;
    p->field = -1;
    return 1;
  }
  /* what was typed goes along, unless the new field has text of its own */
  char typed[4096];
  snprintf(typed, sizeof typed, "%s", ui->infield.buf);
  p->field = now;
  ctui_wm_web_br_field_edit(ui, NULL);
  if (!*ui->infield.buf && *typed) {
    ctui_entry_set(&ui->infield, typed);
    ctui_wm_page_field_typed(p, ui->infield.buf, 0);
  }
  return 1;
}

/* the selected link is a text field on the page shown (not a frame's):
 * a key typed goes into it */
static int field_selected(WEB_UI *ui) {
  CTUI_WM_PAGE *p = ctui_wm_web_br_pg(ui);
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  return d && p == &ui->wv->page && p->view.sel >= 0 &&
         ctui_wm_markup_is_field(
             d, ctui_wm_markup_control(p->view.doc, p->view.sel));
}

/* a key while the field typed into in place has them: the field's
 * (the page's listeners hear it first) */
static void infield_key(WEB_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  CTUI_WM_PAGE *p = &ui->wv->page;
  if (ctui_wm_page_keydown(p, kp)) {
    return;
  }
  char text[4096];
  snprintf(text, sizeof text, "%s", ui->infield.buf);
  if (kp->type == CTUI_KEY_ENTER) {
    /* set, its form sent when Enter sends it */
    ui->editing = EDIT_NONE;
    ctui_wm_web_br_did(ui, ctui_wm_page_field_text(p, text));
  } else if (kp->type == CTUI_KEY_ESC) {
    /* left as it was, the focus off it: the keys are the app's again */
    ui->editing = EDIT_NONE;
    p->field = -1;
    p->view.sel = -1;
    ctui_wm_page_focus_moved(p);
    ctui_wm_web_br_status(ui, 0, "");
  } else if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB ||
             kp->type == CTUI_KEY_UP || kp->type == CTUI_KEY_DOWN) {
    /* kept, and on to the next (the previous) control or link */
    ui->editing = EDIT_NONE;
    ctui_wm_page_field_typed(p, text, 1);
    CTUI_KEYPRESS_EVENT_DATA k = *kp;
    if (kp->type == CTUI_KEY_UP || kp->type == CTUI_KEY_DOWN) {
      k = (CTUI_KEYPRESS_EVENT_DATA){
          .type = CTUI_KEY_TAB,
          .mods = kp->type == CTUI_KEY_UP ? CTUI_MOD_SHIFT : 0};
    }
    ctui_wm_page_key(p, &k);
  } else {
    ctui_entry_key(&ui->infield, kp);
    if (strcmp(text, ui->infield.buf)) {
      ctui_wm_page_field_typed(p, ui->infield.buf, 0);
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
static int tab_key(WEB_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int cur = ctui_wm_web_br_tab_index(ui);
  if (is_ctrl(kp, 't')) {
    ctui_wm_web_br_tab_open(ui, "", 1, "");
    ctui_wm_web_br_edit(ui, 1);
  } else if (is_ctrl(kp, 'w')) {
    ctui_wm_web_br_tab_close(ui, cur);
  } else if ((kp->mods & CTUI_MOD_CTRL) &&
             (kp->type == CTUI_KEY_PGDN || kp->type == CTUI_KEY_PGUP)) {
    int to = cur + (kp->type == CTUI_KEY_PGDN ? 1 : -1);
    ctui_wm_web_br_tab_show(ui, (to + ui->ntabs) % ui->ntabs);
  } else if (kp->type == CTUI_KEY_CHAR && (kp->mods & CTUI_MOD_ALT) &&
             !(kp->mods & CTUI_MOD_CTRL) && kp->ch >= '1' && kp->ch <= '9') {
    ctui_wm_web_br_tab_show(ui,
                            kp->ch == '9' ? ui->ntabs - 1 : (int)kp->ch - '1');
  } else {
    return 0;
  }
  return 1;
}

/* a link opened in a new tab (a middle click, Ctrl+click): link on p
 * resolved, a page's address (not a control, a #fragment, a script) */
int ctui_wm_web_br_link_tab(WEB_UI *ui, CTUI_WM_PAGE *p, int link, int show) {
  const char *l =
      link >= 0 ? ctui_wm_markup_view_link_url(&p->view, link) : NULL;
  char url[4096];
  if (!l || !*l || l[0] == '#' || !strncasecmp(l, "javascript:", 11) ||
      ctui_wm_markup_control(p->view.doc, link) >= 0 ||
      ctui_wm_page_resolve(p, l, url, sizeof url) != 0) {
    return 0;
  }
  ctui_wm_web_br_tab_open(ui, url, show, "");
  return 1;
}

int ctui_wm_web_br_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  WEB_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  ctui_wm_web_br_hover(
      ui, -1); /* a key moves the page under the pointer, or another comes */
  if (ui->dlg.open) {
    int r = ctui_dialog_key(&ui->dlg, kp);
    if (r == CTUI_DIALOG_CHOSEN || r == CTUI_DIALOG_CANCEL) {
      ctui_wm_web_br_dlg_done(ui, r == CTUI_DIALOG_CHOSEN ? ui->dlg.focus : -1);
    }
    return 1;
  }
  if (ctui_wm_web_br_siteprefs_key(ui, kp)) {
    return 1;
  }
  if (tab_key(ui, kp)) {
    return 1;
  }
  if (ui->editing == EDIT_INFIELD) {
    infield_key(ui, kp);
    return 1;
  }
  if (ui->editing) {
    if (kp->type == CTUI_KEY_ENTER) {
      char in[sizeof ui->addr_text];
      snprintf(in, sizeof in, "%s", ui->addr_text);
      if (ui->editing == EDIT_FIELD) {
        ui->editing = EDIT_NONE;
        ctui_wm_web_br_did(ui,
                           ctui_wm_page_field_text(ctui_wm_web_br_pg(ui), in));
      } else {
        ctui_wm_web_br_edit(ui, 0);
        ctui_wm_web_br_go(ui, in);
      }
    } else if (kp->type == CTUI_KEY_ESC) {
      ctui_wm_web_br_edit(ui, 0);
    } else {
      ctui_entry_key(&ui->addr, kp);
    }
    return 1;
  }
  if (ctui_wm_web_br_menu_key(ui, kp)) {
    return 1;
  }
  /* a text field with the focus takes what's typed (before the app's
   * letters and the console's) */
  if (typing(kp) && !ctui_wm_inspector_has_keys(&ui->ins) &&
      field_selected(ui)) {
    CTUI_WM_PAGE *fp = ctui_wm_web_br_pg(ui);
    fp->field = ctui_wm_markup_control(fp->view.doc, fp->view.sel);
    ctui_wm_web_br_field_edit(ui, kp);
    return 1;
  }
  if (kp->type == CTUI_KEY_CHAR &&
      (kp->ch == 0x04 ||
       ((kp->mods & CTUI_MOD_CTRL) && (kp->ch == 'd' || kp->ch == 'D')))) {
    ctui_wm_web_br_menu_act(ui, CTUI_WM_WEB_ACT_ADD_BOOKMARK, 0);
    return 1;
  }
  int shape = ctui_wm_inspector_shape(&ui->ins);
  if (ctui_wm_inspector_key(&ui->ins, kp)) {
    ctui_wm_web_br_console_moved(ui, shape);
    return 1;
  }
  /* the page's listeners before the app's keys */
  if (ctui_wm_page_keydown(ctui_wm_web_br_pg(ui), kp)) {
    return 1;
  }
  if (kp->type == CTUI_KEY_CHAR &&
      (kp->ch == 0x0f ||
       ((kp->mods & CTUI_MOD_CTRL) && (kp->ch == 'o' || kp->ch == 'O')))) {
    ctui_wm_web_br_open_file(ui);
    return 1;
  }
  if ((kp->type == CTUI_KEY_CHAR && (kp->mods & CTUI_MOD_CTRL) &&
       (kp->ch == 'l' || kp->ch == 'L' || kp->ch == 0x0c)) ||
      kp->type == CTUI_KEY_F6 || is_char(kp, 'g')) {
    ctui_wm_web_br_edit(ui, 1);
    return 1;
  }
  if (is_char(kp, 'q')) {
    ctui_app_quit();
    return 1;
  }
  if (is_char(kp, 'p')) {
    ctui_wm_web_br_logins(ui);
    return 1;
  }
  if (is_char(kp, 'K')) {
    ctui_wm_web_br_site_ask(ui);
    return 1;
  }
  if (is_char(kp, 'F')) {
    ctui_wm_web_br_filters_toggle(ui);
    return 1;
  }
  if (is_char(kp, 'S')) {
    ctui_wm_web_br_siteprefs_show(ui);
    return 1;
  }
  if (is_char(kp, 'U')) {
    ctui_wm_web_br_style_edit(ui);
    return 1;
  }
  if (is_char(kp, 'u')) {
    ctui_wm_web_br_styles_toggle(ui);
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC && !ui->wv->page.job && !ui->loading &&
      ctui_wm_appshell_esc_quits(ui->sh)) {
    ctui_app_quit();
    return 1;
  }
  char url[4096];
  CTUI_WM_PAGE *p = ctui_wm_web_br_pg(ui);
  if (is_char(kp, 'w') || is_char(kp, 'W')) {
    if (ctui_wm_panes_count(&ui->wv->panes)) {
      ctui_wm_panes_cycle(&ui->wv->panes, kp->ch == 'W' ? -1 : 1);
    } else {
      ctui_wm_iframes_cycle(&ui->wv->iframes, kp->ch == 'W' ? -1 : 1);
    }
    ctui_wm_web_br_status(ui, 0, "");
    return 1;
  }
  if (is_char(kp, 'o')) {
    if (p->err[0] && p->outside[0] && !p->job) {
      ctui_wm_web_br_open_outside(ui, p->outside);
    } else if (ctui_wm_page_link(p, url, sizeof url) == 0) {
      ctui_wm_web_br_open_outside(ui, url);
    }
    return 1;
  }
  if (is_char(kp, 'y')) {
    if (ctui_wm_page_link(p, url, sizeof url) == 0) {
      ctui_wm_web_br_copy(ui, url);
    }
    return 1;
  }
  if (is_char(kp, 'r')) {
    ctui_wm_web_br_reader(ui, p);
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
      ctui_wm_web_br_page_menu(ui, p->view.sel)) {
    return 1;
  }
  /* in frames: back and forward through the frames' history */
  int alt = (kp->mods & CTUI_MOD_ALT) != 0;
  if (p != &ui->wv->page && ((kp->type == CTUI_KEY_CHAR && !alt &&
                              (kp->ch == 0x7F || kp->ch == 0x08)) ||
                             (alt && kp->type == CTUI_KEY_LEFT))) {
    ctui_wm_web_br_did(ui, ctui_wm_web_br_page_back(ui) ? CTUI_WM_PAGE_DONE
                                                        : CTUI_WM_PAGE_START);
    return 1;
  }
  if (p != &ui->wv->page && alt && kp->type == CTUI_KEY_RIGHT) {
    ctui_wm_web_br_page_forward(ui);
    return 1;
  }
  int what = ctui_wm_page_key(p, kp);
  /* reload and Esc: the frameset's too */
  if (kp->type == CTUI_KEY_ESC && what == CTUI_WM_PAGE_NONE) {
    ctui_wm_web_br_stop_all(ui);
  }
  ctui_wm_web_br_did(ui, what);
  return what != CTUI_WM_PAGE_NONE;
}

/* a toolbar button pressed */
static void tb_act(WEB_UI *ui, int b) {
  switch (b) {
  case TB_BACK:
    ctui_wm_web_br_did(ui, ctui_wm_web_br_page_back(ui) ? CTUI_WM_PAGE_DONE
                                                        : CTUI_WM_PAGE_START);
    break;
  case TB_FWD:
    ctui_wm_web_br_page_forward(ui);
    break;
  case TB_RELOAD:
    ctui_wm_page_reload(&ui->wv->page);
    break;
  case TB_HOME:
    ctui_wm_web_br_go_home(ui);
    break;
  case TB_STOP:
    ctui_wm_web_br_stop_all(ui);
    break;
  default:
    break;
  }
}

/* the drawn chrome's toolbar: a button held down and let go over it (as
 * 95's), the field clicked into */
/* the toolbar button under the pointer lit (an enabled one, with the
 * hand), the address bar's I-beam; 1 if the lit one changed */
static int chrome_hover(WEB_UI *ui, const CTUI_MOUSE_EVENT_DATA *m) {
  int in = ctui_wm_web_br_chrome(ui->bar_w.w) &&
           ctui_widget_contains(&ui->bar_w, m->row, m->col);
  int row = m->row - ui->bar_w.y - MENU_ROWS, col = m->col - ui->bar_w.x;
  int b = in && row >= 0 && row < TB_ROWS && col < TBS * TB_COLS ? col / TB_COLS
                                                                 : -1;
  int lit = b >= 0 && ctui_wm_web_br_tb_enabled(ui, b) ? b + 1 : 0;
  if (lit) {
    ctui_pointer_shape("pointer");
  } else if (in && row == TB_ROWS && col > LOC_COL &&
             col < ui->bar_w.w - ctui_wm_web_br_throb_cols() - 1) {
    ctui_pointer_shape("text");
  }
  int changed = lit != ui->tb_hover;
  ui->tb_hover = lit;
  return changed;
}

static int chrome_mouse(WEB_UI *ui, const CTUI_MOUSE_EVENT_DATA *m) {
  int row = m->row - ui->bar_w.y - MENU_ROWS, col = m->col - ui->bar_w.x;
  int b = row >= 0 && row < TB_ROWS && col < TBS * TB_COLS ? col / TB_COLS : -1;
  if (m->action == CTUI_MOUSE_RELEASE && ui->pressed >= 0) {
    int was = ui->pressed;
    ui->pressed = -1;
    if (b == was && ctui_wm_web_br_tb_enabled(ui, b)) {
      tb_act(ui, b);
    }
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0 ||
      !ctui_widget_contains(&ui->bar_w, m->row, m->col)) {
    return 0;
  }
  if (b >= 0 && ctui_wm_web_br_tb_enabled(ui, b)) {
    ui->pressed = b;
  } else if (row == TB_ROWS && col > LOC_COL &&
             col < ui->bar_w.w - ctui_wm_web_br_throb_cols() - 1) {
    if (!ui->editing) {
      ctui_wm_web_br_edit(ui, 1);
    }
    ctui_entry_click(&ui->addr, col - LOC_COL - 1);
  }
  return 1;
}

/* the page drawn at screen cell (row, col): a frame's (focus: it gets
 * the keys), else the page's own; *w where it's drawn */
static CTUI_WM_PAGE *page_at(WEB_UI *ui, int row, int col, CTUI_WIDGET **w,
                             int focus) {
  return ctui_wm_webview_at(ui->wv, &ui->page_w, row, col, w, focus);
}

int ctui_wm_web_br_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  WEB_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;

  if (ui->dlg.open) {
    int r = ctui_dialog_mouse(&ui->dlg, m);
    if (r == CTUI_DIALOG_CHOSEN || r == CTUI_DIALOG_CANCEL) {
      ctui_wm_web_br_dlg_done(ui, r == CTUI_DIALOG_CHOSEN ? ui->dlg.focus : -1);
    }
    return 1;
  }
  if (ctui_wm_web_br_siteprefs_mouse(ui, m)) {
    return 1;
  }
  ctui_wm_panes_sync(&ui->wv->panes, &ui->wv->page);
  /* the mouse's own back / forward, anywhere in the window */
  if (m->button == CTUI_MOUSE_BUTTON_BACK ||
      m->button == CTUI_MOUSE_BUTTON_FORWARD) {
    if (m->action == CTUI_MOUSE_PRESS) {
      if (ui->editing) {
        ctui_wm_web_br_edit(ui, 0);
      }
      tb_act(ui, m->button == CTUI_MOUSE_BUTTON_BACK ? TB_BACK : TB_FWD);
    }
    return 1;
  }
  if (ctui_wm_web_br_menu_mouse(ui, m)) {
    return 1;
  }
  if (ctui_wm_web_br_tabs_mouse(ui, m)) {
    return 1;
  }
  if (ctui_wm_appshell_hovering(m) && chrome_hover(ui, m)) {
    /* the lit button changed: a redraw (the page's link followed too) */
    ctui_wm_webview_hover(ui->wv, &ui->page_w, m);
    return 1;
  }
  if (ui->editing == EDIT_INFIELD && m->action == CTUI_MOUSE_PRESS) {
    if (ui->infield_cols > 0 && m->row == ui->infield_row &&
        m->col >= ui->infield_col &&
        m->col < ui->infield_col + ui->infield_cols) {
      ctui_entry_click(&ui->infield, m->col - ui->infield_col);
      return 1;
    }
    /* a click away: what was typed kept */
    ui->editing = EDIT_NONE;
    ctui_wm_page_field_typed(&ui->wv->page, ui->infield.buf, 1);
  }
  CTUI_WIDGET *pw;
  CTUI_WM_PAGE *p = page_at(ui, m->row, m->col, &pw, 0);
  if (ui->wv->hover >= 0 && m->action != CTUI_MOUSE_MOTION &&
      ctui_widget_contains(&ui->page_w, m->row, m->col)) {
    ctui_pointer_shape(
        "pointer"); /* still over the link (a press, a release) */
  }
  if (m->action == CTUI_MOUSE_MOTION) {
    if (ctui_wm_webview_hover(ui->wv, &ui->page_w, m)) {
      return 1;
    }
    if (m->button < 0) {
      return 0; /* only a held one drags (the page's scrollbar) */
    }
  }
  if (ctui_wm_web_br_chrome(ui->bar_w.w) &&
      (ui->pressed >= 0 || ctui_widget_contains(&ui->bar_w, m->row, m->col))) {
    return chrome_mouse(ui, m);
  }
  if (ctui_widget_contains(&ui->bar_w, m->row, m->col)) {
    if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
      return 0;
    }
    int col = m->col - ui->bar_w.x;
    if (col < BTNS * BTN_COLS) {
      int b = col / BTN_COLS;
      if (b == BTN_BACK) {
        ctui_wm_web_br_did(ui, ctui_wm_web_br_page_back(ui)
                                   ? CTUI_WM_PAGE_DONE
                                   : CTUI_WM_PAGE_START);
      } else if (b == BTN_FWD) {
        ctui_wm_web_br_page_forward(ui);
      } else if (ui->wv->page.job || ui->loading) {
        ctui_wm_web_br_stop_all(ui);
      } else {
        ctui_wm_page_reload(&ui->wv->page);
      }
    } else if (col >= ADDR_COL) {
      if (!ui->editing) {
        ctui_wm_web_br_edit(ui, 1);
      }
      ctui_entry_click(&ui->addr, col - ADDR_COL);
    }
    return 1;
  }
  if (ui->editing && m->action == CTUI_MOUSE_PRESS) {
    ctui_wm_web_br_edit(ui, 0);
  }
  int shape = ctui_wm_inspector_shape(&ui->ins);
  if (ctui_wm_inspector_mouse(&ui->ins, &ui->tree_w, m)) {
    ctui_wm_web_br_console_moved(ui, shape);
    return 1;
  }
  CTUI_WM_PAGE *had = ctui_wm_web_br_pg(ui);
  if (m->action == CTUI_MOUSE_PRESS) {
    /* a click in a frame gives it the keys */
    p = page_at(ui, m->row, m->col, &pw, 1);
  }
  /* a middle click or Ctrl+click on a link: in a new tab, behind */
  if (m->action == CTUI_MOUSE_PRESS &&
      (m->button == 1 || (m->button == 0 && (m->mods & CTUI_MOD_CTRL))) &&
      ctui_wm_web_br_link_tab(
          ui, p, ctui_wm_markup_view_link_at(&p->view, pw, m->row, m->col),
          0)) {
    return 1;
  }
  /* a right click: the link's menu there, else the page's */
  if (m->action == CTUI_MOUSE_PRESS && m->button == 2 &&
      ctui_widget_contains(&ui->page_w, m->row, m->col)) {
    ctui_wm_web_br_context_menu(
        ui, ctui_wm_markup_view_link_at(&p->view, pw, m->row, m->col), m->row,
        m->col);
    return 1;
  }
  if (m->action == CTUI_MOUSE_PRESS && m->button == 0 &&
      ctui_wm_web_br_page_menu(
          ui, ctui_wm_markup_view_link_at(&p->view, pw, m->row, m->col))) {
    return 1;
  }
  if (m->action == CTUI_MOUSE_PRESS && m->button == 0 && p == &ui->wv->page) {
    /* the dev console open: the element clicked is the tree's cursor */
    ctui_wm_inspector_pick(&ui->ins,
                           ctui_wm_page_node_at(p, pw, m->row, m->col));
  }
  int what = ctui_wm_webview_mouse(ui->wv, &ui->page_w, &p, pw, m);
  ctui_wm_web_br_did(ui, what);
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    /* another link under the pointer, maybe */
    ctui_wm_webview_hover(ui->wv, &ui->page_w, m);
  }
  return what != CTUI_WM_PAGE_NONE || ctui_wm_web_br_pg(ui) != had;
}
