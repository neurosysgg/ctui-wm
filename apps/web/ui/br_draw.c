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
                         int col, int count, const CTUI_CELL *cell) {
  for (int i = 0; i < count; i++) {
    ctui_widget_putc_cell(self, comp, row, col + i, ' ', cell);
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
                     int count, uint32_t fg, uint32_t bg, int sel_fg,
                     int sel_bg, uint32_t cur_fg, uint32_t cur_bg) {
  int y = self->y + row;
  if (y < 0 || y >= comp->rows) {
    return;
  }

  for (int i = 0; i < count; i++) {
    int x = self->x + col + i;
    if (x < 0 || x >= comp->cols || col + i >= self->w) {
      continue;
    }

    CTUI_CELL *cell = &comp->cells[y * comp->cols + x];
    uint32_t flags = fg;
    uint32_t back = bg;

    if (cell->color_mode == CTUI_COLOR_MODE_BASIC && cell->fg == sel_fg &&
        cell->bg == sel_bg) {
      flags = cur_fg;
      back = cur_bg;
    }

    if (cell->color_mode != CTUI_COLOR_MODE_RGB_FG) {
      cell->fg_r = (unsigned char)(flags >> 16);
      cell->fg_g = (unsigned char)(flags >> 8);
      cell->fg_b = (unsigned char)flags;
    }

    cell->bg_r = (unsigned char)(back >> 16);
    cell->bg_g = (unsigned char)(back >> 8);
    cell->bg_b = (unsigned char)back;
    cell->color_mode = CTUI_COLOR_MODE_RGB;
  }
}

/* the same over the terminal's own background, where an image under the
 * text shows (a button, a field, a panel): text in fg, the selection's
 * cells (sel_fg on sel_bg) in the look's accent */
void ctui_wm_web_br_bare(WEB_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         int row, int col, int count, uint32_t fg, int sel_fg,
                         int sel_bg) {
  int y = self->y + row;
  for (int i = 0; i < count && y >= 0 && y < comp->rows; i++) {
    int x = self->x + col + i;
    if (x < 0 || x >= comp->cols || col + i >= self->w) {
      continue;
    }

    CTUI_CELL *cell = &comp->cells[y * comp->cols + x];
    int sel = cell->color_mode == CTUI_COLOR_MODE_BASIC && cell->fg == sel_fg &&
              cell->bg == sel_bg;
    uint32_t flags = sel ? ui->accent_text : fg;

    cell->fg_r = (unsigned char)(flags >> 16);
    cell->fg_g = (unsigned char)(flags >> 8);
    cell->fg_b = (unsigned char)flags;

    if (sel) {
      cell->bg_r = (unsigned char)(ui->accent >> 16);
      cell->bg_g = (unsigned char)(ui->accent >> 8);
      cell->bg_b = (unsigned char)ui->accent;
      cell->color_mode = CTUI_COLOR_MODE_RGB;
    }

    else {
      cell->color_mode = CTUI_COLOR_MODE_RGB_FG;
      cell->bg = CTUI_COLOR_DEFAULT;
    }
  }
}

static int btn_enabled(WEB_UI *ui, int button) {
  return button == BTN_BACK  ? ctui_wm_web_br_can_back(ui)
         : button == BTN_FWD ? ctui_wm_web_br_can_forward(ui)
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
  int cell_w;
  int cell_h;

  if (ctui_drawn_cell_px(&cell_w, &cell_h) != 0) {
    return 6;
  }

  int count = (CHROME_ROWS * cell_h + cell_w / 2) / cell_w;
  return count < 4 ? 4 : count > 12 ? 12 : count;
}

int ctui_wm_web_br_tb_enabled(WEB_UI *ui, int button) {
  switch (button) {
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
  const CTUI_STYLE *style = &ui->sh->style;
  CTUI_CELL face = ctui_wm_pagelook_cell(ui->text, ui->face, 0);

  for (int r = 0; r < MENU_ROWS + CHROME_ROWS; r++) {
    ctui_wm_web_br_fill(self, comp, r, 0, self->w, &face);
  }

  ctui_wm_web_br_menu_bar_draw(ui, self, comp);
  const int bar_row = MENU_ROWS; /* the toolbar's first row */

  ctui_drawn_under_begin(&ui->bar_under);
  for (int button = 0; button < TBS; button++) {
    int on = ctui_wm_web_br_tb_enabled(ui, button);
    int col = button * TB_COLS;
    CTUI_LOOK_CONTROL control = {
        .kind = CTUI_LOOK_CTL_BUTTON,
        .picto = pictos[button],
        .value = 1,
        .max = TB_ROWS,
        .flags = (on ? 0u : CTUI_LOOK_CTL_OFF) |
                 (ui->pressed == button ? CTUI_LOOK_CTL_PRESSED : 0u) |
                 (on && ui->tb_hover == button + 1 ? CTUI_LOOK_CTL_HOVER : 0u),
        .tint = button == TB_STOP ? CTUI_LOOK_CTL_TINT | STOP_RED : 0};
    int width = ctui_utf8_width(labels[button]);

    ctui_widget_puts_cell(self, comp, bar_row + 1, col + (TB_COLS - width) / 2,
                          labels[button], strlen(labels[button]), &face);
    if (ctui_drawn_under_rows(&ui->bar_under, self, bar_row, col, &control,
                              TB_COLS, TB_ROWS)) {
      for (int r = 0; r < TB_ROWS; r++) {
        ctui_wm_web_br_bare(ui, self, comp, bar_row + r, col, TB_COLS,
                            on ? ui->text : ui->dim, -1, -1);
      }
    }

    else if (!on) {
      recolour(self, comp, bar_row + 1, col, TB_COLS, ui->dim, ui->face, -1, -1,
               0, 0);
    }
  }

  int throb_cols = ctui_wm_web_br_throb_cols();
  int tcol = self->w - throb_cols;
  /* a field being typed in: what it is, in the label's place */
  const char *loc = ui->editing == EDIT_FIELD ? ui->field_label : LOC_LABEL;
  size_t len = 0;

  for (int w = 0, cell_w; loc[len];) {
    size_t cluster_len =
        ctui_utf8_cluster(loc + len, strlen(loc + len), NULL, &cell_w);
    if (cluster_len == 0 || w + cell_w > LOC_COL - 2) {
      break;
    }

    w += cell_w;
    len += cluster_len;
  }

  ctui_widget_puts_cell(self, comp, bar_row + 2, 1, loc, len, &face);
  int frame_w = tcol - 1 - LOC_COL;
  CTUI_LOOK_CONTROL field = {.kind = CTUI_LOOK_CTL_FIELD};

  ctui_wm_web_br_addr_follow(ui);
  ui->addr.style = style;
  ui->addr.secret = ui->editing == EDIT_FIELD && ui->field_secret;
  ui->addr.placeholder = ui->editing == EDIT_FIELD
                             ? ui->field_label
                             : "an address, or words to search";
  ctui_entry_draw(self, comp, bar_row + 2, LOC_COL + 1, frame_w - 2, &ui->addr,
                  in_bar(ui));

  if (ctui_drawn_under(&ui->bar_under, self, bar_row + 2, LOC_COL, &field,
                       frame_w)) {
    ctui_wm_web_br_bare(ui, self, comp, bar_row + 2, LOC_COL, frame_w,
                        in_bar(ui) ? ui->text : ui->dim, style->sel_fg,
                        style->sel_bg);
  }

  else {
    recolour(self, comp, bar_row + 2, LOC_COL, frame_w,
             in_bar(ui) ? ui->text : ui->dim, ui->field, style->sel_fg,
             style->sel_bg, ui->accent_text, ui->accent);
  }

  ctui_drawn_under_end(&ui->bar_under);
  /* the throbber: the logo, busy while the page's fetches run */
  const CTUI_LOOK *look = ctui_drawn_look();
  CTUI_LOOK_CONTROL look_control = {
      .kind = CTUI_LOOK_CTL_PICTO,
      .picto = CTUI_LOOK_PICTO_LOGO,
      .value = ui->loading ? (int)(ui->frame % THROB_FRAMES) + 1 : 0,
      .max = THROB_FRAMES};
  unsigned id =
      look ? ctui_drawn_id(&look_control, look, throb_cols, CHROME_ROWS) : 0;

  ctui_drawn_put(self, comp, bar_row, tcol, id, throb_cols, CHROME_ROWS,
                 style->bg);
  for (int r = 0; r < CHROME_ROWS; r++) {
    recolour(self, comp, bar_row + r, tcol, throb_cols, ui->text, ui->face, -1,
             -1, 0, 0);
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

  const CTUI_STYLE *style = &ui->sh->style;
  CTUI_CELL face = ui->look ? ctui_wm_pagelook_cell(ui->text, ui->face, 0)
                            : (CTUI_CELL){.fg = style->fg, .bg = style->bg};
  ctui_wm_web_br_fill(self, comp, 0, 0, self->w, &face);
  static const CTUI_LOOK_GLYPH glyphs[BTNS] = {
      CTUI_LOOK_GLYPH_BACK, CTUI_LOOK_GLYPH_PLAY, CTUI_LOOK_GLYPH_REFRESH};
  static const char *const texts[BTNS] = {"◀", "▶", "↻"};

  for (int button = 0; button < BTNS; button++) {
    int loading = button == BTN_LOAD && (ui->wv->page.job || ui->loading);
    CTUI_LOOK_CONTROL control = {
        .kind = CTUI_LOOK_CTL_BUTTON,
        .glyph = loading ? CTUI_LOOK_GLYPH_CLOSE : glyphs[button],
        .flags = btn_enabled(ui, button) ? 0 : CTUI_LOOK_CTL_OFF};
    int col = button * BTN_COLS;
    int drawn = ctui_drawn_or_text(self, comp, 0, col, &control, BTN_COLS, NULL,
                                   BTN_COLS, style->fg, style->bg);

    if (drawn) {
      if (ui->look) {
        recolour(self, comp, 0, col, BTN_COLS, ui->text, ui->face, -1, -1, 0,
                 0);
      }
    }

    else {
      CTUI_CELL cell = face;
      if (!btn_enabled(ui, button)) {
        cell = ui->look ? ctui_wm_pagelook_cell(ui->dim, ui->face, 0)
                        : (CTUI_CELL){.fg = style->dim_fg, .bg = style->bg};
      }

      const char *text = loading ? "✕" : texts[button];
      ctui_widget_puts_cell(self, comp, 0, col, text, strlen(text), &cell);
    }
  }

  int w = self->w - ADDR_COL - 1;
  if (w < 1) {
    return;
  }

  ctui_wm_web_br_addr_follow(ui);
  ui->addr.style = style;
  ui->addr.secret = ui->editing == EDIT_FIELD && ui->field_secret;
  ui->addr.placeholder = ui->editing == EDIT_FIELD
                             ? ui->field_label
                             : "an address, or words to search";
  ctui_entry_draw(self, comp, 0, ADDR_COL, w, &ui->addr, in_bar(ui));

  if (ui->look) {
    /* the sunken field: the page's paper, a margin of it either side */
    recolour(self, comp, 0, ADDR_COL - 1, 1, ui->text, ui->field, -1, -1, 0, 0);
    recolour(self, comp, 0, ADDR_COL, w + 1, in_bar(ui) ? ui->text : ui->dim,
             ui->field, style->sel_fg, style->sel_bg, ui->accent_text,
             ui->accent);
  }
}

/* the field typed into in place: an entry over its text */
static void infield_draw(WEB_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_PAGE *page = &ui->wv->page;
  int field_row;
  int field_col;
  int w;

  ui->infield_cols = 0;
  if (ui->editing != EDIT_INFIELD ||
      ctui_wm_markup_view_link_box(&page->view, page->view.sel, &field_row,
                                   &field_col, &w) != 0 ||
      field_col >= self->w) {
    return;
  }

  w = w < 1 ? 1 : w > self->w - field_col ? self->w - field_col : w;
  /* the field's own text (a placeholder, what it had) blanked, in its
   * colours */
  if (self->y + field_row < comp->rows && self->x + field_col < comp->cols) {
    CTUI_CELL blank =
        comp->cells[(self->y + field_row) * comp->cols + self->x + field_col];
    for (int k = 0; k < w; k++) {
      ctui_widget_puts_cell(self, comp, field_row, field_col + k, " ", 1,
                            &blank);
    }
  }

  ui->infield.style = &ui->sh->style;
  ui->infield.placeholder = "";
  ctui_entry_draw(self, comp, field_row, field_col, w, &ui->infield, 1);
  ui->infield_row = self->y + field_row;
  ui->infield_col = self->x + field_col;
  ui->infield_cols = w;
}

void ctui_wm_web_br_page_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WEB_UI *ui = self->widget_data;
  if (ctui_wm_webview_draw(ui->wv, self, comp)) {
    infield_draw(ui, self, comp);
    return;
  }

  CTUI_CELL paper =
      ui->look ? ui->wv->roles[CMARKUP_TEXT]
               : (CTUI_CELL){.fg = ui->sh->style.fg, .bg = ui->sh->style.bg};
  CTUI_CELL dim = ui->look ? ui->wv->roles[CMARKUP_DIM]
                           : (CTUI_CELL){.fg = ui->sh->style.dim_fg,
                                         .bg = ui->sh->style.bg};

  for (int r = 0; r < self->h; r++) {
    ctui_wm_web_br_fill(self, comp, r, 0, self->w, &paper);
  }

  const char *text = ui->wv->page.job ? "fetching…"
                     : ui->wv->page.err[0]
                         ? ui->wv->page.err
                         : "ctrl+l: an address, or words to search the default "
                           "site (`gh ctui` searches GitHub)";
  ctui_widget_puts_cell(self, comp, 1, 2, text, strlen(text), &dim);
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
static int status_link(WEB_UI *ui, CTUI_WM_PAGE **page) {
  CTUI_WM_PAGE *h = ui->wv->hover_pg ? ui->wv->hover_pg : ctui_wm_web_br_pg(ui);
  if (ctui_wm_markup_view_link_url(&h->view, ui->wv->hover)) {
    *page = h;
    return ui->wv->hover;
  }

  *page = ctui_wm_web_br_pg(ui);
  return ctui_wm_markup_view_link_url(&ctui_wm_web_br_pg(ui)->view,
                                      ctui_wm_web_br_pg(ui)->view.sel)
             ? ctui_wm_web_br_pg(ui)->view.sel
             : -1;
}

/* `count` bytes as Netscape counted them */
static long long kilo(long long count) { return (count + 1023) / 1024; }

/* what control link `line` does, as the status line says it: 1, or 0 when
 * it's a plain link */
static int control_says(CTUI_WM_PAGE *page, int line, char *what, size_t cap) {
  const CMARKUP_MARKUP *doc = page->view.doc;
  int elem = doc ? cmarkup_control(doc, line) : -1;
  const CMARKUP_DOM *dom = doc ? cmarkup_dom(doc) : NULL;

  if (elem < 0 || !dom) {
    return 0;
  }

  const char *name = cmarkup_dom_name(dom, elem);
  int w = cmarkup_widget_kind(dom, elem);

  if (w) {
    snprintf(what, cap, "%s",
             w == CMARKUP_WIDGET_OPEN    ? "▸ opens this section"
             : w == CMARKUP_WIDGET_CLOSE ? "▾ closes this section"
                                         : "a tab: Enter or a click "
                                           "shows it");
    return 1;
  }

  static const char *const forms[] = {"input", "select",  "textarea", "button",
                                      "label", "summary", NULL};
  int form = 0;

  for (int i = 0; forms[i]; i++) {
    form |= !strcmp(name, forms[i]);
  }

  if (!form) {
    /* what a page's script listens to clicks on (its scripts run) */
    CTUI_BUF buf = {0};
    cmarkup_dom_text(dom, elem, &buf, 40);
    snprintf(what, cap, "\"%s\": the page's script does what a click does",
             buf.s ? buf.s : "");
    free(buf.s);

    return 1;
  }

  if (!strcmp(name, "summary")) {
    int open = cmarkup_dom_attr(dom, dom->nodes[elem].parent, "open") != NULL;
    snprintf(what, cap,
             open ? "▾ closes this section" : "▸ opens this section");
    return 1;
  }

  if (!strcmp(name, "label")) {
    int label_elem = cmarkup_label_for(dom, elem);
    elem = label_elem >= 0 ? label_elem : elem;
    name = cmarkup_dom_name(dom, elem);
  }

  const char *text = cmarkup_dom_attr(dom, elem, "type");
  text = text ? text : !strcmp(name, "button") ? "submit" : "text";
  char abs[4096];
  int field_elem = elem;

  while (field_elem > 0 && strcmp(cmarkup_dom_name(dom, field_elem), "form")) {
    field_elem = dom->nodes[field_elem].parent;
  }

  const char *action =
      field_elem > 0 ? cmarkup_dom_attr(dom, field_elem, "action") : NULL;
  if (!strcmp(name, "select")) {
    snprintf(what, cap, "a drop-down: Enter or a click shows its choices");
  }

  else if (!strcmp(name, "textarea")) {
    snprintf(what, cap, "a text area: Enter or a click to type in it");
  }

  else if (!strcasecmp(text, "checkbox")) {
    snprintf(what, cap, "a check box: Enter or a click ticks it");
  }

  else if (!strcasecmp(text, "radio")) {
    snprintf(what, cap, "a radio button: Enter or a click chooses it");
  }

  else if (!strcasecmp(text, "reset")) {
    snprintf(what, cap, "Reset: the form back as it came");
  }

  else if (!strcasecmp(text, "button")) {
    /* one only a script makes do something (a control when they run) */
    snprintf(what, cap, "a button: the page's script does what it does");
  }

  else if (!strcasecmp(text, "submit") || !strcasecmp(text, "image")) {
    snprintf(
        what, cap, "Submit: sends the form to %s",
        ctui_wm_page_resolve(page, action ? action : "", abs, sizeof abs) == 0
            ? abs
            : "this page");
  }

  else {
    snprintf(what, cap, "a text field: Enter or a click to type in it");
  }

  return 1;
}

/* what the status line says into what (cap bytes); 1 if it's an error.
 * netscape: a 90s browser's words while a page comes and once it's done */
static int status_what(WEB_UI *ui, char *what, size_t cap, int netscape) {
  CTUI_WM_PAGE *link_page;
  int line = status_link(ui, &link_page);
  const char *link = ctui_wm_markup_view_link_url(&link_page->view, line);
  /* its title= first, as a tooltip would say it */
  const char *ctui_wm_web_br_title =
      ctui_wm_markup_view_link_title(&link_page->view, line);
  char abs[4096];
  const char *found = ctui_wm_inspector_status(&ui->ins);
  long long got;
  long long total;
  int left = ctui_wm_page_loading(&ui->wv->page, &got, &total);

  left += ctui_wm_panes_loading(&ui->wv->panes, &got, &total);
  left += ctui_wm_iframes_loading(&ui->wv->iframes, &got, &total);
  const char *err =
      ui->wv->page.err[0] ? ui->wv->page.err : ctui_wm_web_br_pg(ui)->err;

  if (ui->status[0]) {
    snprintf(what, cap, "%s", ui->status);
    return ui->status_err;
  }

  /* what the filter lists kept the page from fetching */
  char blocked[64] = "";
  int field_count = ui->wv->page.shows_blocked ? 0 : ui->wv->page.filtered;

  if (ctui_wm_web_br_filters_off(ui)) {
    snprintf(blocked, sizeof blocked, " — filters off here (F)");
  }

  else if (field_count) {
    snprintf(blocked, sizeof blocked, " — %d blocked (F12)", field_count);
  }

  if (found) {
    snprintf(what, cap, "%s", found);
  }

  else if (err[0]) {
    snprintf(what, cap, "%s", err);
    return 1;
  }

  else if (ui->wv->page.job && !netscape) {
    snprintf(what, cap, "fetching %s…", ui->wv->page.want);
  }

  else if (ui->wv->page.job || (left && netscape)) {
    char host[256];
    if (ctui_wm_fetch_host(ui->wv->page.want ? ui->wv->page.want
                                             : ui->wv->page.cur.url,
                           host, sizeof host) != 0) {
      snprintf(host, sizeof host, "the host");
    }

    if (!got) {
      snprintf(what, cap, "Connect: Contacting host: %s...", host);
    }

    else if (total > got) {
      snprintf(what, cap, "Transferring data from %s... %lldK of %lldK", host,
               kilo(got), kilo(total));
    }

    else {
      snprintf(what, cap, "Transferring data from %s... %lldK read", host,
               kilo(got));
    }
  }

  else if (control_says(link_page, line, what, cap)) {
    return 0;
  }

  else if (link &&
           ctui_wm_page_resolve(link_page, link, abs, sizeof abs) == 0) {
    snprintf(what, cap, "%s%s%s%s", netscape ? "" : "→ ",
             ctui_wm_web_br_title ? ctui_wm_web_br_title : "",
             ctui_wm_web_br_title ? " — " : "", abs);
  }

  else if (ctui_wm_iframes_name(&ui->wv->iframes)[0]) {
    snprintf(what, cap, "%s — in the frame: %s  (w: the next one)",
             ui->wv->page.title, ctui_wm_iframes_name(&ui->wv->iframes));
  }

  else if (ui->wv->page.cur.url && netscape) {
    snprintf(what, cap, "Document: Done%s", blocked);
  }

  else if (ctui_wm_panes_count(&ui->wv->panes)) {
    snprintf(what, cap, "%s — frame: %s  (w: the next frame)",
             ui->wv->page.title, ctui_wm_panes_name(&ui->wv->panes));
  }

  else if (ui->wv->page.cur.url && ui->wv->page.app) {
    snprintf(what, cap, "%s — an app: it needs JavaScript", ui->wv->page.title);
  }

  else if (ui->wv->page.cur.url) {
    snprintf(what, cap, "%s%s%s", ui->wv->page.title, blocked,
             ui->wv->page.reader ? ""
                                 : "  (the whole page: r for reader mode)");
  }

  else {
    what[0] = '\0';
  }

  return 0;
}

/* a sunken panel over cols cells at col with text in it (from one in);
 * 1 if it's drawn, else the text alone */
static int panel(WEB_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int col,
                 int cols, const char *text, uint32_t fg) {
  const CTUI_STYLE *style = &ui->sh->style;
  CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_PANEL};

  ctui_widget_puts_cut(self, comp, 0, col + 1, text, cols - 2, style->fg,
                       style->bg);
  if (ctui_drawn_under(&ui->status_under, self, 0, col, &control, cols)) {
    ctui_wm_web_br_bare(ui, self, comp, 0, col, cols, fg, -1, -1);
    return 1;
  }

  recolour(self, comp, 0, col, cols, fg, ui->face, -1, -1, 0, 0);
  return 0;
}

static void status_render_chrome(WEB_UI *ui, CTUI_WIDGET *self,
                                 CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh->style;
  CTUI_CELL face = ctui_wm_pagelook_cell(ui->text, ui->face, 0);

  ctui_wm_web_br_fill(self, comp, 0, 0, self->w, &face);
  ctui_drawn_under_begin(&ui->status_under);

  /* the key: whole for https, broken for http */
  if (ui->wv->page.cur.url) {
    int https = !strncmp(ui->wv->page.cur.url, "https:", 6);
    ctui_drawn_picto(self, comp, 0, 0, CTUI_LOOK_PICTO_KEY, 0, 0, !https,
                     https ? "🔒" : " ", CTUI_DRAWN_PICTO_COLS, style->fg,
                     style->bg);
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

  int hint_cols = ctui_utf8_width(hint) + 2;
  int hcol = self->w - hint_cols;
  int pcol = hcol - 1 - PROG_COLS;
  int tcol = CTUI_DRAWN_PICTO_COLS + 1;
  int text_w = pcol - 1 - tcol;
  char what[1200];
  int err = status_what(ui, what, sizeof what, 1);

  if (text_w > 4 && ctui_wm_inspector_prompting(&ui->ins)) {
    panel(ui, self, comp, tcol, text_w, "", ui->text);
    ctui_wm_inspector_prompt(&ui->ins, self, comp, tcol + 1, text_w - 2);
  }

  else if (text_w > 4) {
    panel(ui, self, comp, tcol, text_w, what, err ? 0xe07a7a : ui->text);
  }

  panel(ui, self, comp, hcol, hint_cols, hint, ui->dim);
  ctui_drawn_under_end(&ui->status_under);
  /* the progress bar: the page's bytes and its sheets', or busy when
   * their sizes aren't known */
  long long got;
  long long total;
  int left = ctui_wm_page_loading(&ui->wv->page, &got, &total);

  left += ctui_wm_panes_loading(&ui->wv->panes, &got, &total);
  left += ctui_wm_iframes_loading(&ui->wv->iframes, &got, &total);
  CTUI_LOOK_CONTROL bar = {.kind = CTUI_LOOK_CTL_LEVEL, .max = 1};

  if (left && total > got) {
    bar.value = (int)(got * 1000 / total);
    bar.max = 1000;
  }

  else if (left) {
    bar.value = (int)(ui->frame % 8) + 1;
    bar.max = 8;
  }

  if (pcol > tcol &&
      ctui_drawn_or_text(self, comp, 0, pcol, &bar, PROG_COLS, NULL, PROG_COLS,
                         style->fg, style->bg)) {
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

  const CTUI_STYLE *style = &ui->sh->style;
  CTUI_CELL face = ui->look ? ctui_wm_pagelook_cell(ui->text, ui->face, 0)
                            : (CTUI_CELL){.fg = style->fg, .bg = style->bg};
  CTUI_CELL dim = ui->look ? ctui_wm_pagelook_cell(ui->dim, ui->face, 0)
                           : (CTUI_CELL){.fg = style->dim_fg, .bg = style->bg};
  ctui_wm_web_br_fill(self, comp, 0, 0, self->w, &face);
  const char *hint = status_hint(ui, self->w);
  int width = ctui_utf8_width(hint);
  int left = self->w - width - 2;
  char what[1200];
  int is_err = status_what(ui, what, sizeof what, 0);

  if (left > 4 && ctui_wm_inspector_prompting(&ui->ins)) {
    ctui_wm_inspector_prompt(&ui->ins, self, comp, 1, left);
  }

  else if (left > 4) {
    ctui_widget_puts_cut(self, comp, 0, 1, what, left,
                         is_err ? style->error_fg : style->fg, style->bg);
    if (ui->look) {
      recolour(self, comp, 0, 1, left, is_err ? 0xe07a7a : ui->text, ui->face,
               -1, -1, 0, 0);
    }
  }

  if (width < self->w - 1) {
    ctui_widget_puts_cell(self, comp, 0, self->w - width - 1, hint,
                          strlen(hint), &dim);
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
  int rows = page_rows(ui, comp);
  int under = ctui_wm_inspector_height(&ui->ins, rows);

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
