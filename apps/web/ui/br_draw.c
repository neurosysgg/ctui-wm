/* ctui-web's page view: the chrome drawn and laid out -- the toolbar
 * (a 90s browser's where controls are drawn, one row of glyphs else),
 * the page, the dev console's pane, the status bar (browser_internal.h) */
#define _GNU_SOURCE

#include "browser_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* --- drawing --- */

void ctui_wm_web_br_fill(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                         int col, int n, const CTUI_CELL *c) {
  for (int i = 0; i < n; i++) {
    ctui_widget_putc_cell(self, comp, row, col + i, ' ', c);
  }
}

/* the cells from (row, col) on: their background made bg, a placeholder's
 * too (its image's id rides in its fg), text on basic colours given fg --
 * the look's RGB over what a ctui widget drew in the app colours */
/* the address bar has the keys (its own, or a frame's field's) */
static int in_bar(WEB_UI *ui) {
  return ui->editing == EDIT_ADDR || ui->editing == EDIT_FIELD;
}

static void recolour(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                     int n, uint32_t fg, uint32_t bg, int sel_fg, int sel_bg,
                     uint32_t cur_fg, uint32_t cur_bg) {
  int y = self->y + row;
  if (y < 0 || y >= comp->rows) {
    return;
  }
  for (int i = 0; i < n; i++) {
    int x = self->x + col + i;
    if (x < 0 || x >= comp->cols || col + i >= self->w) {
      continue;
    }
    CTUI_CELL *c = &comp->cells[y * comp->cols + x];
    uint32_t f = fg, b = bg;
    if (c->color_mode == CTUI_COLOR_MODE_BASIC && c->fg == sel_fg &&
        c->bg == sel_bg) {
      f = cur_fg;
      b = cur_bg;
    }
    if (c->color_mode != CTUI_COLOR_MODE_RGB_FG) {
      c->fg_r = (unsigned char)(f >> 16);
      c->fg_g = (unsigned char)(f >> 8);
      c->fg_b = (unsigned char)f;
    }
    c->bg_r = (unsigned char)(b >> 16);
    c->bg_g = (unsigned char)(b >> 8);
    c->bg_b = (unsigned char)b;
    c->color_mode = CTUI_COLOR_MODE_RGB;
  }
}

/* the same over the terminal's own background, where an image under the
 * text shows (a button, a field, a panel): text in fg, the selection's
 * cells (sel_fg on sel_bg) in the look's accent */
void ctui_wm_web_br_bare(WEB_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         int row, int col, int n, uint32_t fg, int sel_fg,
                         int sel_bg) {
  int y = self->y + row;
  for (int i = 0; i < n && y >= 0 && y < comp->rows; i++) {
    int x = self->x + col + i;
    if (x < 0 || x >= comp->cols || col + i >= self->w) {
      continue;
    }
    CTUI_CELL *c = &comp->cells[y * comp->cols + x];
    int sel = c->color_mode == CTUI_COLOR_MODE_BASIC && c->fg == sel_fg &&
              c->bg == sel_bg;
    uint32_t f = sel ? ui->accent_text : fg;
    c->fg_r = (unsigned char)(f >> 16);
    c->fg_g = (unsigned char)(f >> 8);
    c->fg_b = (unsigned char)f;
    if (sel) {
      c->bg_r = (unsigned char)(ui->accent >> 16);
      c->bg_g = (unsigned char)(ui->accent >> 8);
      c->bg_b = (unsigned char)ui->accent;
      c->color_mode = CTUI_COLOR_MODE_RGB;
    } else {
      c->color_mode = CTUI_COLOR_MODE_RGB_FG;
      c->bg = CTUI_COLOR_DEFAULT;
    }
  }
}

static int btn_enabled(WEB_UI *ui, int b) {
  return b == BTN_BACK  ? ctui_wm_web_br_can_back(ui)
         : b == BTN_FWD ? ctui_wm_web_br_can_forward(ui)
                        : ui->wv->page.cur.url || ui->wv->page.job;
}

/* --- the drawn chrome (a 90s browser's) --- */

/* whether the chrome is drawn at this width */
int ctui_wm_web_br_chrome(int cols) {
  return ctui_drawn_on() && cols >= CHROME_MIN_COLS;
}

int ctui_wm_web_br_top_rows(int cols) {
  return ctui_wm_web_br_chrome(cols) ? MENU_ROWS + CHROME_ROWS : 1;
}

/* the toolbar's, the tabs' row's: where the page starts */
static int top_rows(WEB_UI *ui, int cols) {
  return ctui_wm_web_br_top_rows(cols) + ctui_wm_web_br_tabs_rows(ui);
}

/* the throbber's columns: about square over the chrome's rows */
int ctui_wm_web_br_throb_cols(void) {
  int cw, ch;
  if (ctui_drawn_cell_px(&cw, &ch) != 0) {
    return 6;
  }
  int n = (CHROME_ROWS * ch + cw / 2) / cw;
  return n < 4 ? 4 : n > 12 ? 12 : n;
}

int ctui_wm_web_br_tb_enabled(WEB_UI *ui, int b) {
  switch (b) {
  case TB_BACK:
    return ctui_wm_web_br_can_back(ui);
  case TB_FWD:
    return ctui_wm_web_br_can_forward(ui);
  case TB_RELOAD:
    return ui->wv->page.cur.url != NULL;
  case TB_STOP:
    return ui->wv->page.job != 0 || ui->loading;
  default:
    return 1;
  }
}

/* the stop sign's red */
#define STOP_RED 0xc02020u

static void bar_render_chrome(WEB_UI *ui, CTUI_WIDGET *self,
                              CTUI_COMPOSITOR *comp) {
  static const char *const labels[TBS] = {"Back", "Forward", "Reload", "Home",
                                          "Stop"};
  static const CTUI_LOOK_PICTO pictos[TBS] = {
      CTUI_LOOK_PICTO_BACK, CTUI_LOOK_PICTO_FORWARD, CTUI_LOOK_PICTO_RELOAD,
      CTUI_LOOK_PICTO_HOME, CTUI_LOOK_PICTO_STOP};
  const CTUI_STYLE *st = &ui->sh->style;
  CTUI_CELL face = ctui_wm_pagelook_cell(ui->text, ui->face, 0);
  for (int r = 0; r < MENU_ROWS + CHROME_ROWS; r++) {
    ctui_wm_web_br_fill(self, comp, r, 0, self->w, &face);
  }
  ctui_wm_web_br_menu_bar_draw(ui, self, comp);
  const int R = MENU_ROWS; /* the toolbar's first row */
  ctui_drawn_under_begin(&ui->bar_under);
  for (int b = 0; b < TBS; b++) {
    int on = ctui_wm_web_br_tb_enabled(ui, b), col = b * TB_COLS;
    CTUI_LOOK_CONTROL c = {
        .kind = CTUI_LOOK_CTL_BUTTON,
        .picto = pictos[b],
        .value = 1,
        .max = TB_ROWS,
        .flags = (on ? 0u : CTUI_LOOK_CTL_OFF) |
                 (ui->pressed == b ? CTUI_LOOK_CTL_PRESSED : 0u) |
                 (on && ui->tb_hover == b + 1 ? CTUI_LOOK_CTL_HOVER : 0u),
        .tint = b == TB_STOP ? CTUI_LOOK_CTL_TINT | STOP_RED : 0};
    int lw = ctui_utf8_width(labels[b]);
    ctui_widget_puts_cell(self, comp, R + 1, col + (TB_COLS - lw) / 2,
                          labels[b], strlen(labels[b]), &face);
    if (ctui_drawn_under_rows(&ui->bar_under, self, R, col, &c, TB_COLS,
                              TB_ROWS)) {
      for (int r = 0; r < TB_ROWS; r++) {
        ctui_wm_web_br_bare(ui, self, comp, R + r, col, TB_COLS,
                            on ? ui->text : ui->dim, -1, -1);
      }
    } else if (!on) {
      recolour(self, comp, R + 1, col, TB_COLS, ui->dim, ui->face, -1, -1, 0,
               0);
    }
  }
  int tc = ctui_wm_web_br_throb_cols(), tcol = self->w - tc;
  /* a field being typed in: what it is, in the label's place */
  const char *loc = ui->editing == EDIT_FIELD ? ui->field_label : LOC_LABEL;
  size_t n = 0;
  for (int w = 0, cw; loc[n];) {
    size_t k = ctui_utf8_cluster(loc + n, strlen(loc + n), NULL, &cw);
    if (k == 0 || w + cw > LOC_COL - 2) {
      break;
    }
    w += cw;
    n += k;
  }
  ctui_widget_puts_cell(self, comp, R + 2, 1, loc, n, &face);
  int fw = tcol - 1 - LOC_COL;
  CTUI_LOOK_CONTROL field = {.kind = CTUI_LOOK_CTL_FIELD};
  ctui_wm_web_br_addr_follow(ui);
  ui->addr.style = st;
  ui->addr.secret = ui->editing == EDIT_FIELD && ui->field_secret;
  ui->addr.placeholder = ui->editing == EDIT_FIELD
                             ? ui->field_label
                             : "an address, or words to search";
  ctui_entry_draw(self, comp, R + 2, LOC_COL + 1, fw - 2, &ui->addr,
                  in_bar(ui));
  if (ctui_drawn_under(&ui->bar_under, self, R + 2, LOC_COL, &field, fw)) {
    ctui_wm_web_br_bare(ui, self, comp, R + 2, LOC_COL, fw,
                        in_bar(ui) ? ui->text : ui->dim, st->sel_fg,
                        st->sel_bg);
  } else {
    recolour(self, comp, R + 2, LOC_COL, fw, in_bar(ui) ? ui->text : ui->dim,
             ui->field, st->sel_fg, st->sel_bg, ui->accent_text, ui->accent);
  }
  ctui_drawn_under_end(&ui->bar_under);
  /* the throbber: the logo, busy while the page's fetches run */
  const CTUI_LOOK *l = ctui_drawn_look();
  CTUI_LOOK_CONTROL t = {
      .kind = CTUI_LOOK_CTL_PICTO,
      .picto = CTUI_LOOK_PICTO_LOGO,
      .value = ui->loading ? (int)(ui->frame % THROB_FRAMES) + 1 : 0,
      .max = THROB_FRAMES};
  unsigned id = l ? ctui_drawn_id(&t, l, tc, CHROME_ROWS) : 0;
  ctui_drawn_put(self, comp, R, tcol, id, tc, CHROME_ROWS, st->bg);
  for (int r = 0; r < CHROME_ROWS; r++) {
    recolour(self, comp, R + r, tcol, tc, ui->text, ui->face, -1, -1, 0, 0);
  }
}

void ctui_wm_web_br_bar_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WEB_UI *ui = self->widget_data;
  if (ctui_wm_web_br_chrome(self->w)) {
    bar_render_chrome(ui, self, comp);
    return;
  }
  if (ui->bar_under.nput) {
    ctui_drawn_under_clear(&ui->bar_under);
  }
  if (ui->menus.open >= 0 && ui->menus.open != CTUI_WM_WEB_MENU_PAGE) {
    ctui_wm_web_br_menu_bar_text(ui, self, comp);
    return;
  }
  const CTUI_STYLE *st = &ui->sh->style;
  CTUI_CELL face = ui->look ? ctui_wm_pagelook_cell(ui->text, ui->face, 0)
                            : (CTUI_CELL){.fg = st->fg, .bg = st->bg};
  ctui_wm_web_br_fill(self, comp, 0, 0, self->w, &face);
  static const CTUI_LOOK_GLYPH glyphs[BTNS] = {
      CTUI_LOOK_GLYPH_BACK, CTUI_LOOK_GLYPH_PLAY, CTUI_LOOK_GLYPH_REFRESH};
  static const char *const texts[BTNS] = {"◀", "▶", "↻"};
  for (int b = 0; b < BTNS; b++) {
    int loading = b == BTN_LOAD && (ui->wv->page.job || ui->loading);
    CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_BUTTON,
                           .glyph = loading ? CTUI_LOOK_GLYPH_CLOSE : glyphs[b],
                           .flags = btn_enabled(ui, b) ? 0 : CTUI_LOOK_CTL_OFF};
    int col = b * BTN_COLS;
    int drawn = ctui_drawn_or_text(self, comp, 0, col, &c, BTN_COLS, NULL,
                                   BTN_COLS, st->fg, st->bg);
    if (drawn) {
      if (ui->look) {
        recolour(self, comp, 0, col, BTN_COLS, ui->text, ui->face, -1, -1, 0,
                 0);
      }
    } else {
      CTUI_CELL t = face;
      if (!btn_enabled(ui, b)) {
        t = ui->look ? ctui_wm_pagelook_cell(ui->dim, ui->face, 0)
                     : (CTUI_CELL){.fg = st->dim_fg, .bg = st->bg};
      }
      const char *s = loading ? "✕" : texts[b];
      ctui_widget_puts_cell(self, comp, 0, col, s, strlen(s), &t);
    }
  }
  int w = self->w - ADDR_COL - 1;
  if (w < 1) {
    return;
  }
  ctui_wm_web_br_addr_follow(ui);
  ui->addr.style = st;
  ui->addr.secret = ui->editing == EDIT_FIELD && ui->field_secret;
  ui->addr.placeholder = ui->editing == EDIT_FIELD
                             ? ui->field_label
                             : "an address, or words to search";
  ctui_entry_draw(self, comp, 0, ADDR_COL, w, &ui->addr, in_bar(ui));
  if (ui->look) {
    /* the sunken field: the page's paper, a margin of it either side */
    recolour(self, comp, 0, ADDR_COL - 1, 1, ui->text, ui->field, -1, -1, 0, 0);
    recolour(self, comp, 0, ADDR_COL, w + 1, in_bar(ui) ? ui->text : ui->dim,
             ui->field, st->sel_fg, st->sel_bg, ui->accent_text, ui->accent);
  }
}

/* the field typed into in place: an entry over its text */
static void infield_draw(WEB_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_PAGE *p = &ui->wv->page;
  int r, c, w;
  ui->infield_cols = 0;
  if (ui->editing != EDIT_INFIELD ||
      ctui_wm_markup_view_link_box(&p->view, p->view.sel, &r, &c, &w) != 0 ||
      c >= self->w) {
    return;
  }
  w = w < 1 ? 1 : w > self->w - c ? self->w - c : w;
  /* the field's own text (a placeholder, what it had) blanked, in its
   * colours */
  if (self->y + r < comp->rows && self->x + c < comp->cols) {
    CTUI_CELL blank = comp->cells[(self->y + r) * comp->cols + self->x + c];
    for (int k = 0; k < w; k++) {
      ctui_widget_puts_cell(self, comp, r, c + k, " ", 1, &blank);
    }
  }
  ui->infield.style = &ui->sh->style;
  ui->infield.placeholder = "";
  ctui_entry_draw(self, comp, r, c, w, &ui->infield, 1);
  ui->infield_row = self->y + r;
  ui->infield_col = self->x + c;
  ui->infield_cols = w;
}

void ctui_wm_web_br_page_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WEB_UI *ui = self->widget_data;
  if (ctui_wm_webview_draw(ui->wv, self, comp)) {
    infield_draw(ui, self, comp);
    return;
  }
  CTUI_CELL paper =
      ui->look ? ui->wv->roles[CTUI_WM_MARKUP_TEXT]
               : (CTUI_CELL){.fg = ui->sh->style.fg, .bg = ui->sh->style.bg};
  CTUI_CELL dim = ui->look ? ui->wv->roles[CTUI_WM_MARKUP_DIM]
                           : (CTUI_CELL){.fg = ui->sh->style.dim_fg,
                                         .bg = ui->sh->style.bg};
  for (int r = 0; r < self->h; r++) {
    ctui_wm_web_br_fill(self, comp, r, 0, self->w, &paper);
  }
  const char *s = ui->wv->page.job ? "fetching…"
                  : ui->wv->page.err[0]
                      ? ui->wv->page.err
                      : "ctrl+l: an address, or words to search the default "
                        "site (`gh ctui` searches GitHub)";
  ctui_widget_puts_cell(self, comp, 1, 2, s, strlen(s), &dim);
}

/* the keys, as many as w columns leave the left side room for */
static const char *status_hint(WEB_UI *ui, int w) {
  const char *ihint = ctui_wm_inspector_hint(&ui->ins, w >= 130);
  return ui->editing == EDIT_FIELD || ui->editing == EDIT_INFIELD
             ? "the page's field: Enter sets it (a form with one sends it) · "
               "Tab next · Esc leaves it"
         : ui->editing ? "Enter go · Esc back to the page"
         : ihint       ? ihint
         : w >= 130
             ? "Tab links · Enter follow · ⌫ back · r reader · s select · "
               "t console · F10 menus · ^L address · q quit"
         : w >= 90 ? "Tab links · ⌫ back · r reader · s select · t console"
                   : "⌫ back · ^L go";
}

/* the link the status line names: the pointer's, else the selected one
 * (-1 none) */
static int status_link(WEB_UI *ui, CTUI_WM_PAGE **p) {
  CTUI_WM_PAGE *h = ui->wv->hover_pg ? ui->wv->hover_pg : ctui_wm_web_br_pg(ui);
  if (ctui_wm_markup_view_link_url(&h->view, ui->wv->hover)) {
    *p = h;
    return ui->wv->hover;
  }
  *p = ctui_wm_web_br_pg(ui);
  return ctui_wm_markup_view_link_url(&ctui_wm_web_br_pg(ui)->view,
                                      ctui_wm_web_br_pg(ui)->view.sel)
             ? ctui_wm_web_br_pg(ui)->view.sel
             : -1;
}

/* n bytes as Netscape counted them */
static long long kilo(long long n) { return (n + 1023) / 1024; }

/* what control link ln does, as the status line says it: 1, or 0 when
 * it's a plain link */
static int control_says(CTUI_WM_PAGE *p, int ln, char *what, size_t cap) {
  const CTUI_WM_MARKUP *doc = p->view.doc;
  int e = doc ? ctui_wm_markup_control(doc, ln) : -1;
  const CTUI_WM_DOM *d = doc ? ctui_wm_markup_dom(doc) : NULL;
  if (e < 0 || !d) {
    return 0;
  }
  const char *nm = ctui_wm_dom_name(d, e);
  int w = ctui_wm_markup_widget_kind(d, e);
  if (w) {
    snprintf(what, cap, "%s",
             w == CTUI_WM_MARKUP_WIDGET_OPEN    ? "▸ opens this section"
             : w == CTUI_WM_MARKUP_WIDGET_CLOSE ? "▾ closes this section"
                                                : "a tab: Enter or a click "
                                                  "shows it");
    return 1;
  }
  static const char *const forms[] = {"input", "select",  "textarea", "button",
                                      "label", "summary", NULL};
  int form = 0;
  for (int i = 0; forms[i]; i++) {
    form |= !strcmp(nm, forms[i]);
  }
  if (!form) {
    /* what a page's script listens to clicks on (its scripts run) */
    CTUI_BUF t = {0};
    ctui_wm_dom_text(d, e, &t, 40);
    snprintf(what, cap, "\"%s\": the page's script does what a click does",
             t.s ? t.s : "");
    free(t.s);
    return 1;
  }
  if (!strcmp(nm, "summary")) {
    int open = ctui_wm_dom_attr(d, d->nodes[e].parent, "open") != NULL;
    snprintf(what, cap,
             open ? "▾ closes this section" : "▸ opens this section");
    return 1;
  }
  if (!strcmp(nm, "label")) {
    int c = ctui_wm_markup_label_for(d, e);
    e = c >= 0 ? c : e;
    nm = ctui_wm_dom_name(d, e);
  }
  const char *t = ctui_wm_dom_attr(d, e, "type");
  t = t ? t : !strcmp(nm, "button") ? "submit" : "text";
  char abs[4096];
  int f = e;
  while (f > 0 && strcmp(ctui_wm_dom_name(d, f), "form")) {
    f = d->nodes[f].parent;
  }
  const char *action = f > 0 ? ctui_wm_dom_attr(d, f, "action") : NULL;
  if (!strcmp(nm, "select")) {
    snprintf(what, cap, "a drop-down: Enter or a click shows its choices");
  } else if (!strcmp(nm, "textarea")) {
    snprintf(what, cap, "a text area: Enter or a click to type in it");
  } else if (!strcasecmp(t, "checkbox")) {
    snprintf(what, cap, "a check box: Enter or a click ticks it");
  } else if (!strcasecmp(t, "radio")) {
    snprintf(what, cap, "a radio button: Enter or a click chooses it");
  } else if (!strcasecmp(t, "reset")) {
    snprintf(what, cap, "Reset: the form back as it came");
  } else if (!strcasecmp(t, "button")) {
    /* one only a script makes do something (a control when they run) */
    snprintf(what, cap, "a button: the page's script does what it does");
  } else if (!strcasecmp(t, "submit") || !strcasecmp(t, "image")) {
    snprintf(what, cap, "Submit: sends the form to %s",
             ctui_wm_page_resolve(p, action ? action : "", abs, sizeof abs) == 0
                 ? abs
                 : "this page");
  } else {
    snprintf(what, cap, "a text field: Enter or a click to type in it");
  }
  return 1;
}

/* what the status line says into what (cap bytes); 1 if it's an error.
 * netscape: a 90s browser's words while a page comes and once it's done */
static int status_what(WEB_UI *ui, char *what, size_t cap, int netscape) {
  CTUI_WM_PAGE *lp;
  int ln = status_link(ui, &lp);
  const char *link = ctui_wm_markup_view_link_url(&lp->view, ln);
  /* its title= first, as a tooltip would say it */
  const char *ctui_wm_web_br_title =
      ctui_wm_markup_view_link_title(&lp->view, ln);
  char abs[4096];
  const char *found = ctui_wm_inspector_status(&ui->ins);
  long long got, total;
  int left = ctui_wm_page_loading(&ui->wv->page, &got, &total);
  left += ctui_wm_panes_loading(&ui->views.panes, &got, &total);
  left += ctui_wm_iframes_loading(&ui->views.iframes, &got, &total);
  const char *err =
      ui->wv->page.err[0] ? ui->wv->page.err : ctui_wm_web_br_pg(ui)->err;
  if (ui->status[0]) {
    snprintf(what, cap, "%s", ui->status);
    return ui->status_err;
  }
  /* what the filter lists kept the page from fetching */
  char blocked[64] = "";
  int nf = ui->wv->page.shows_blocked ? 0 : ui->wv->page.filtered;
  if (ctui_wm_web_br_filters_off(ui)) {
    snprintf(blocked, sizeof blocked, " — filters off here (F)");
  } else if (nf) {
    snprintf(blocked, sizeof blocked, " — %d blocked (F12)", nf);
  }
  if (found) {
    snprintf(what, cap, "%s", found);
  } else if (err[0]) {
    snprintf(what, cap, "%s", err);
    return 1;
  } else if (ui->wv->page.job && !netscape) {
    snprintf(what, cap, "fetching %s…", ui->wv->page.want);
  } else if (ui->wv->page.job || (left && netscape)) {
    char host[256];
    if (ctui_wm_fetch_host(ui->wv->page.want ? ui->wv->page.want
                                             : ui->wv->page.cur.url,
                           host, sizeof host) != 0) {
      snprintf(host, sizeof host, "the host");
    }
    if (!got) {
      snprintf(what, cap, "Connect: Contacting host: %s...", host);
    } else if (total > got) {
      snprintf(what, cap, "Transferring data from %s... %lldK of %lldK", host,
               kilo(got), kilo(total));
    } else {
      snprintf(what, cap, "Transferring data from %s... %lldK read", host,
               kilo(got));
    }
  } else if (control_says(lp, ln, what, cap)) {
    return 0;
  } else if (link && ctui_wm_page_resolve(lp, link, abs, sizeof abs) == 0) {
    snprintf(what, cap, "%s%s%s%s", netscape ? "" : "→ ",
             ctui_wm_web_br_title ? ctui_wm_web_br_title : "",
             ctui_wm_web_br_title ? " — " : "", abs);
  } else if (ctui_wm_iframes_name(&ui->views.iframes)[0]) {
    snprintf(what, cap, "%s — in the frame: %s  (w: the next one)",
             ui->wv->page.title, ctui_wm_iframes_name(&ui->views.iframes));
  } else if (ui->wv->page.cur.url && netscape) {
    snprintf(what, cap, "Document: Done%s", blocked);
  } else if (ctui_wm_panes_count(&ui->views.panes)) {
    snprintf(what, cap, "%s — frame: %s  (w: the next frame)",
             ui->wv->page.title, ctui_wm_panes_name(&ui->views.panes));

  } else if (ui->wv->page.cur.url && ui->wv->page.app) {
    snprintf(what, cap, "%s — an app: it needs JavaScript", ui->wv->page.title);
  } else if (ui->wv->page.cur.url) {
    snprintf(what, cap, "%s%s%s", ui->wv->page.title, blocked,
             ui->wv->page.reader ? ""
                                 : "  (the whole page: r for reader mode)");
  } else {
    what[0] = '\0';
  }
  return 0;
}

/* a sunken panel over cols cells at col with text in it (from one in);
 * 1 if it's drawn, else the text alone */
static int panel(WEB_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int col,
                 int cols, const char *text, uint32_t fg) {
  const CTUI_STYLE *st = &ui->sh->style;
  CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_PANEL};
  ctui_widget_puts_cut(self, comp, 0, col + 1, text, cols - 2, st->fg, st->bg);
  if (ctui_drawn_under(&ui->status_under, self, 0, col, &c, cols)) {
    ctui_wm_web_br_bare(ui, self, comp, 0, col, cols, fg, -1, -1);
    return 1;
  }
  recolour(self, comp, 0, col, cols, fg, ui->face, -1, -1, 0, 0);
  return 0;
}

static void status_render_chrome(WEB_UI *ui, CTUI_WIDGET *self,
                                 CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &ui->sh->style;
  CTUI_CELL face = ctui_wm_pagelook_cell(ui->text, ui->face, 0);
  ctui_wm_web_br_fill(self, comp, 0, 0, self->w, &face);
  ctui_drawn_under_begin(&ui->status_under);
  /* the key: whole for https, broken for http */
  if (ui->wv->page.cur.url) {
    int https = !strncmp(ui->wv->page.cur.url, "https:", 6);
    ctui_drawn_picto(self, comp, 0, 0, CTUI_LOOK_PICTO_KEY, 0, 0, !https,
                     https ? "🔒" : " ", CTUI_DRAWN_PICTO_COLS, st->fg, st->bg);
    recolour(self, comp, 0, 0, CTUI_DRAWN_PICTO_COLS, ui->text, ui->face, -1,
             -1, 0, 0);
  }
  /* the keys leave what's going on two thirds of the bar */
  const int widths[] = {self->w, 90, 0};
  const char *hint = NULL;
  for (int i = 0; i < 3 && (!hint || ctui_utf8_width(hint) > self->w / 3);
       i++) {
    hint = status_hint(ui, widths[i]);
  }
  int hc = ctui_utf8_width(hint) + 2;
  int hcol = self->w - hc, pcol = hcol - 1 - PROG_COLS;
  int tcol = CTUI_DRAWN_PICTO_COLS + 1, tw = pcol - 1 - tcol;
  char what[1200];
  int err = status_what(ui, what, sizeof what, 1);
  if (tw > 4 && ctui_wm_inspector_prompting(&ui->ins)) {
    panel(ui, self, comp, tcol, tw, "", ui->text);
    ctui_wm_inspector_prompt(&ui->ins, self, comp, tcol + 1, tw - 2);
  } else if (tw > 4) {
    panel(ui, self, comp, tcol, tw, what, err ? 0xe07a7a : ui->text);
  }
  panel(ui, self, comp, hcol, hc, hint, ui->dim);
  ctui_drawn_under_end(&ui->status_under);
  /* the progress bar: the page's bytes and its sheets', or busy when
   * their sizes aren't known */
  long long got, total;
  int left = ctui_wm_page_loading(&ui->wv->page, &got, &total);
  left += ctui_wm_panes_loading(&ui->views.panes, &got, &total);
  left += ctui_wm_iframes_loading(&ui->views.iframes, &got, &total);
  CTUI_LOOK_CONTROL bar = {.kind = CTUI_LOOK_CTL_LEVEL, .max = 1};
  if (left && total > got) {
    bar.value = (int)(got * 1000 / total);
    bar.max = 1000;
  } else if (left) {
    bar.value = (int)(ui->frame % 8) + 1;
    bar.max = 8;
  }
  if (pcol > tcol && ctui_drawn_or_text(self, comp, 0, pcol, &bar, PROG_COLS,
                                        NULL, PROG_COLS, st->fg, st->bg)) {
    recolour(self, comp, 0, pcol, PROG_COLS, ui->text, ui->face, -1, -1, 0, 0);
  }
}

void ctui_wm_web_br_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WEB_UI *ui = self->widget_data;
  if (ctui_wm_web_br_chrome(self->w)) {
    status_render_chrome(ui, self, comp);
    return;
  }
  if (ui->status_under.nput) {
    ctui_drawn_under_clear(&ui->status_under);
  }
  const CTUI_STYLE *st = &ui->sh->style;
  CTUI_CELL face = ui->look ? ctui_wm_pagelook_cell(ui->text, ui->face, 0)
                            : (CTUI_CELL){.fg = st->fg, .bg = st->bg};
  CTUI_CELL dim = ui->look ? ctui_wm_pagelook_cell(ui->dim, ui->face, 0)
                           : (CTUI_CELL){.fg = st->dim_fg, .bg = st->bg};
  ctui_wm_web_br_fill(self, comp, 0, 0, self->w, &face);
  const char *hint = status_hint(ui, self->w);
  int hw = ctui_utf8_width(hint);
  int left = self->w - hw - 2;
  char what[1200];
  int is_err = status_what(ui, what, sizeof what, 0);
  if (left > 4 && ctui_wm_inspector_prompting(&ui->ins)) {
    ctui_wm_inspector_prompt(&ui->ins, self, comp, 1, left);
  } else if (left > 4) {
    ctui_widget_puts_cut(self, comp, 0, 1, what, left,
                         is_err ? st->error_fg : st->fg, st->bg);
    if (ui->look) {
      recolour(self, comp, 0, 1, left, is_err ? 0xe07a7a : ui->text, ui->face,
               -1, -1, 0, 0);
    }
  }
  if (hw < self->w - 1) {
    ctui_widget_puts_cell(self, comp, 0, self->w - hw - 1, hint, strlen(hint),
                          &dim);
  }
}

void ctui_wm_web_br_bar_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = self->y = 0;
  self->w = comp->cols;
  self->h = ctui_wm_web_br_top_rows(comp->cols);
}

/* the rows between the toolbar and the status line */
static int page_rows(WEB_UI *ui, const CTUI_COMPOSITOR *comp) {
  int h = comp->rows - top_rows(ui, comp->cols) - 1;
  return h > 0 ? h : 1;
}

void ctui_wm_web_br_page_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WEB_UI *ui = self->widget_data;
  ctui_wm_webview_layout(ui->wv);
  self->x = 0;
  self->y = top_rows(ui, comp->cols);
  self->w = comp->cols - ctui_wm_inspector_width(&ui->ins, comp->cols);
  self->h = page_rows(ui, comp) -
            ctui_wm_inspector_height(&ui->ins, page_rows(ui, comp));
}

/* the dev console: under the page (the default), or at its right */
void ctui_wm_web_br_tree_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WEB_UI *ui = self->widget_data;
  int rows = page_rows(ui, comp),
      under = ctui_wm_inspector_height(&ui->ins, rows);
  self->w = under ? comp->cols : ctui_wm_inspector_width(&ui->ins, comp->cols);
  self->x = comp->cols - self->w;
  self->h = under ? under : self->w ? rows : 0;
  self->y = top_rows(ui, comp->cols) + rows - self->h;
}

/* the page and the console laid out again if the console came, went or
 * moved since shape */
void ctui_wm_web_br_console_moved(WEB_UI *ui, int shape) {
  if (ctui_wm_inspector_shape(&ui->ins) != shape) {
    ctui_widget_init(&ui->page_w, ui->app.comp);
    ctui_widget_init(&ui->tree_w, ui->app.comp);
  }
}

void ctui_wm_web_br_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = comp->rows > 1 ? comp->rows - 1 : 0;
  self->w = comp->cols;
  self->h = 1;
}
