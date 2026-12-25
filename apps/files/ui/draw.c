/* ctui-files: layout and drawing -- the frame, the header, the panes,
 * the status line, the table's cells */
#define _GNU_SOURCE

#include "files_internal.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define PV_IMAGE_ID 0x7F11E5u
/* an unfocused pane's style: its selection as a muted bar (the focused
 * pane's alone is bright, so Tab shows where it went) */

static void dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = FILES_UI_OF(self, dlg_w);
  if (ui->dlg.open) {
    ctui_dialog_render(self, comp);
  }

  else if (ui->go.open) {
    ctui_wm_files_ui_go_render(ui, self, comp);
  }

  else if (ui->sf.open) {
    ctui_wm_files_ui_form_render(ui, self, comp);
  }

  else if (ui->tg.open) {
    ctui_wm_files_ui_tags_render(ui, self, comp);
  }

  else {
    ctui_wm_files_ui_compl_render(ui, self, comp, ui->compl.ax, ui->compl.ay,
                                  ui->focus == FOCUS_SEARCH ? COMPL_SEARCH
                                                            : COMPL_FILTER);
  }
}

/* --- drawing --- */

static void layout_panes(FILES_UI *ui, int cols) {
  ui->side_cols = cols >= 50 ? (cols >= 100 ? 20 : 16) : 0;
  if (ui->side_cols) {
    /* where its splitter was dragged */
    ui->side_cols =
        ctui_wm_appshell_split_at(&ui->split_side, ui->side_cols, 8, cols / 2);
  }

  int rest = cols - (ui->side_cols ? ui->side_cols + 1 : 0);
  ui->pv_cols = cols >= 70 ? rest * (cols >= 100 ? 40 : 35) / 100 : 0;

  if (ui->pv_cols) {
    /* its splitter's column from the left, as dragged */
    int table_x = ui->side_cols ? ui->side_cols + 1 : 0;
    ui->pv_cols =
        cols - 1 -
        ctui_wm_appshell_split_at(&ui->split_pv, cols - 1 - ui->pv_cols,
                                  table_x + 20, cols - 12);
  }

  ui->table_x = ui->side_cols ? ui->side_cols + 1 : 0;
  ui->table_cols = rest - (ui->pv_cols ? ui->pv_cols + 1 : 0);
  ui->pv_x = ui->table_x + ui->table_cols + 1;
}

/* the frame: the whole terminal, its ring drawn by the border widget
 * (kitty's pixel stroke, like the supervisor's popups: widgets/frame.h);
 * everything else inside it -- a row above and below, a ring plus a
 * column of padding at the sides */
static void frame_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = FILES_UI_OF(self, frame_w);
  int framed = ui->sh.frame && comp->cols >= 24 && comp->rows >= 8;

  ui->ox = framed ? 2 : 0;
  ui->oy = framed ? 1 : 0;
  ui->iw = comp->cols - 2 * ui->ox;
  ui->ih = comp->rows - 2 * ui->oy;
  self->x = 0;
  self->y = 0;
  self->w = framed ? comp->cols : 0;
  self->h = framed ? comp->rows : 0;
}

static void frame_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (self->w > 0) {
    ctui_border_render(self, comp);
  }
}

static void frame_gfx(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (self->w > 0) {
    ctui_border_kitty_gfx_render(self, comp);
  }
}

/* the first of the rest: the panes' columns for the layouts after it */
static void header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = self->widget_data;
  (void)comp;
  layout_panes(ui, ui->iw);
  self->x = ui->ox;
  self->y = ui->oy;
  self->w = ui->iw;
  self->h = 1;
}

static void side_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = FILES_UI_OF(self, side_w);
  (void)comp;
  self->x = ui->ox;
  self->y = ui->oy + 1 + tab_rows(ui);
  self->w = ui->side_cols;
  self->h = ui->ih - 2 - tab_rows(ui);
}

static void table_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = FILES_UI_OF(self, table_w);
  (void)comp;
  self->x = ui->ox + ui->table_x;
  self->y = ui->oy + 1 + tab_rows(ui);
  self->w =
      ui->pv_cols && ui->table_cols > 1 ? ui->table_cols - 1 : ui->table_cols;
  self->h = ui->ih - 2 - tab_rows(ui);
}

/* rows above the body: name, the info's lines (two; a photo's camera
 * line, a song's or a picture's card from plugins/meta after them: seven
 * at most), a blank */
static int pv_info(FILES_UI *ui) {
  int lines = 1;
  for (const char *text = ui->pv.info; *text; text++) {
    lines += *text == '\n';
  }

  return 2 + (lines < 2 ? 2 : lines > 7 ? 7 : lines);
}

static void pv_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = self->widget_data;
  (void)comp;
  self->x = ui->ox + ui->pv_x;
  self->y = ui->oy + 1 + tab_rows(ui);
  self->w = ui->pv_cols;
  self->h = ui->ih - 2 - tab_rows(ui);
}

/* a column's margin from the rule */
static void text_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = FILES_UI_OF(self, text_w);
  (void)comp;
  self->x = ui->ox + ui->pv_x + 1;
  self->y = ui->oy + 1 + tab_rows(ui) + pv_info(ui);
  self->w = ui->pv_cols > 1 ? ui->pv_cols - 1 : 0;
  self->h = ui->ih - 2 - tab_rows(ui) - pv_info(ui);

  if (self->h < 0) {
    self->h = 0;
  }
}

/* the inner area whole: the rules between the panes, the dialog */
/* the whole inner area: the rules' and the dialog's */
static void full_place(FILES_UI *ui, CTUI_WIDGET *self) {
  self->x = ui->ox;
  self->y = ui->oy;
  self->w = ui->iw;
  self->h = ui->ih;
}

static void rules_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = self->widget_data;
  (void)comp;
  full_place(ui, self);
}

static void dlg_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = FILES_UI_OF(self, dlg_w);
  (void)comp;
  full_place(ui, self);
}

static void status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = self->widget_data;
  (void)comp;
  self->x = ui->ox;
  self->y = ui->oy + ui->ih - 1;
  self->w = ui->iw;
  self->h = 1;
}

static void header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = self->widget_data;
  const CTUI_STYLE *style = &ui->sh.style;
  char path[PATH_MAX + 2];
  size_t len = strlen(ui->home);

  if (len > 1 && !strncmp(ui->dir.path, ui->home, len) &&
      (ui->dir.path[len] == '/' || !ui->dir.path[len])) {
    snprintf(path, sizeof path, "~%s", ui->dir.path + len);
  }

  else {
    snprintf(path, sizeof path, "%s", ui->dir.path);
  }

  if (ctui_wm_files_ui_in_trash(ui)) {
    snprintf(path, sizeof path, "Trash");
  }

  if (ui->srch.active) {
    ctui_wm_files_ui_search_title(ui, path, sizeof path);
  }

  if (ui->choose && ui->choose_title && ui->choose_title[0]) {
    char both[PATH_MAX + 256];
    snprintf(both, sizeof both, "%s \xc2\xb7 %s", ui->choose_title, path);
    snprintf(path, sizeof path, "%.*s", (int)sizeof path - 1, both);
  }

  int hidden = 0;
  for (int i = 0; i < ui->dir.all_count; i++) {
    hidden += ui->dir.all[i].name[0] == '.';
  }

  char right[160];
  int marked = ctui_wm_files_marked(&ui->dir);

  if (ui->nfilters) {
    snprintf(right, sizeof right, "%s (f) \xc2\xb7 ",
             ui->cur_filter < 0 ? "All files"
                                : ui->filters[ui->cur_filter].name);
  }

  else {
    right[0] = '\0';
  }

  if (marked) {
    size_t text_len = strlen(right);
    snprintf(right + text_len, sizeof right - text_len, "%d marked \xc2\xb7 ",
             marked);
  }

  size_t rest_len = strlen(right);
  if (ui->srch.active) {
    ctui_wm_files_ui_search_counts(ui, right + rest_len,
                                   sizeof right - rest_len);
  }

  else if (ui->dir.filter[0]) {
    snprintf(right + rest_len, sizeof right - rest_len, "%d match%s of %d",
             ui->dir.shown_count, ui->dir.shown_count == 1 ? "" : "es",
             ui->dir.all_count);
  }

  else if (!ui->dir.hidden && hidden) {
    snprintf(right + rest_len, sizeof right - rest_len,
             "%d item%s \xc2\xb7 %d hidden", ui->dir.shown_count,
             ui->dir.shown_count == 1 ? "" : "s", hidden);
  }

  else {
    snprintf(right + rest_len, sizeof right - rest_len, "%d item%s",
             ui->dir.shown_count, ui->dir.shown_count == 1 ? "" : "s");
  }

  int width = ctui_utf8_width(right);
  int room = self->w - width - 2;
  /* in the look the path in a sunken field (an address bar) */
  CTUI_CONTROL field = {.kind = CTUI_CONTROL_FIELD};
  int in_field =
      room > 2 && ctui_wm_appshell_control(&ui->sh, self, comp, 0, 1, room - 1,
                                           &field, style->bg);

  ctui_widget_puts_cut(self, comp, 0, 1, path, room > 1 ? room - 1 : 0,
                       in_field ? style->fg : style->title_fg, style->bg);
  if (room > 8) {
    ctui_widget_puts(self, comp, 0, self->w - width - 1, right, style->dim_fg,
                     style->bg);
  }
}

/* the colour that marks where the focus is */
static unsigned char focus_fg(FILES_UI *ui) {
  const CTUI_STYLE *style = &ui->sh.style;
  return style->sel_bg != CTUI_COLOR_DEFAULT ? style->sel_bg : style->title_fg;
}

static int table_focused(FILES_UI *ui) {
  return ui->focus == FOCUS_TABLE || ui->focus == FOCUS_FILTER ||
         ui->focus == FOCUS_NAME;
}

/* the panes' styles for where the focus is */
static void focus_styles(FILES_UI *ui) {
  /* a dark bar (the palette's black), its text in the focus colour: the
   * row stands out even where black is the background, and never looks
   * like the focused pane's bright bar (a theme's blue and cyan can be
   * one colour) */
  ui->blur = ui->sh.style;
  ui->blur.sel_bg = CTUI_COLOR_BLACK;
  ui->blur.sel_fg = focus_fg(ui);
  ctui_wm_appshell_unfocused(&ui->blur);
  ui->table.style = table_focused(ui) ? &ui->sh.style : &ui->blur;
  ui->side.style = ui->focus == FOCUS_PLACES ? &ui->sh.style : &ui->blur;
}

/* the rules between the panes, the focused pane's in the focus colour;
 * the tab row above them when there are tabs */
static void rules_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = self->widget_data;
  const CTUI_STYLE *style = &ui->sh.style;
  /* a rule is lit when a pane beside it has the focus */
  int left = ui->focus == FOCUS_PLACES || table_focused(ui);
  int right = ui->focus == FOCUS_PREVIEW || table_focused(ui);
  int top = 1 + tab_rows(ui);
  int rows = self->h - 1 - top;
  /* in the look a splitter; the focus shows in the panes' selection */
  int side =
      ui->side_cols && ctui_wm_appshell_splitter(self, comp, top, ui->side_cols,
                                                 rows, style->bg);
  int on_splitter =
      ui->pv_cols &&
      ctui_wm_appshell_splitter(self, comp, top, ui->pv_x - 1, rows, style->bg);

  for (int r = top; r < self->h - 1; r++) {
    if (ui->side_cols && !side) {
      ctui_widget_putc(self, comp, r, ui->side_cols, 0x2502,
                       left ? focus_fg(ui) : style->dim_fg, style->bg);
    }

    if (ui->pv_cols && !on_splitter) {
      ctui_widget_putc(self, comp, r, ui->pv_x - 1, 0x2502,
                       right ? focus_fg(ui) : style->dim_fg, style->bg);
    }
  }

  if (tab_rows(ui)) {
    ctui_wm_files_ui_tabs_draw(ui, self, comp);
  }
}

static void side_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = FILES_UI_OF(self, side_w);
  focus_styles(ui);

  if (self->w > 0) {
    ctui_tabs_render(self, comp);
  }
}

static void table_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = FILES_UI_OF(self, table_w);
  const CTUI_STYLE *style = &ui->sh.style;

  if (ui->dir.error) {
    ctui_widget_puts_cut(self, comp, 1, 1, strerror(ui->dir.error), self->w - 1,
                         style->error_fg, style->bg);
    return;
  }

  focus_styles(ui);
  ctui_table_render(self, comp);

  if (!ui->dir.shown_count && self->h > 1) {
    ctui_widget_puts_cut(self, comp, 1, 1,
                         ui->dir.filter[0] ? "nothing matches" : "empty",
                         self->w - 1, style->dim_fg, style->bg);
  }
}

static void pv_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = self->widget_data;
  const CTUI_STYLE *style = &ui->sh.style;

  if (self->w <= 0 || !ui->pv_name[0]) {
    return;
  }

  if (ui->focus == FOCUS_PREVIEW) {
    /* focused: its title as a bar */
    ctui_wm_appshell_list_row(&ui->sh, self, comp, 0, 0, self->w, ui->pv_name,
                              1);
  }

  else {
    ctui_widget_puts_cut(self, comp, 0, 1, ui->pv_name, self->w - 1,
                         style->title_fg, style->bg);
  }

  const char *text = ui->pv.info;
  for (int r = 1; r < pv_info(ui) - 1 && *text; r++) {
    size_t len = strcspn(text, "\n");
    char line[512];

    snprintf(line, sizeof line, "%.*s", (int)len, text);
    ctui_widget_puts_cut(self, comp, r, 1, line, self->w - 1, style->dim_fg,
                         style->bg);
    text += len + (text[len] == '\n');
  }
}

static void text_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = FILES_UI_OF(self, text_w);
  const CTUI_STYLE *style = &ui->sh.style;

  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  if (ui->img[0]) {
    int h =
        self->h < CTUI_GFX_KITTY_MAX_ROWS ? self->h : CTUI_GFX_KITTY_MAX_ROWS;
    /* kitty fits the picture into the cells, keeping its shape */
    if (strcmp(ui->placed, ui->img) || ui->placed_w != self->w ||
        ui->placed_h != h) {
      ctui_gfx_kitty_place_file(PV_IMAGE_ID, ui->img, self->w, h);
      snprintf(ui->placed, sizeof ui->placed, "%s", ui->img);
      ui->placed_w = self->w;
      ui->placed_h = h;
    }

    ctui_widget_put_kitty_placeholder(self, comp, 0, 0, PV_IMAGE_ID, self->w, h,
                                      style->bg);
    return;
  }

  if (ui->thumb_pid > 0 && !strcmp(ui->thumb_for, ui->pv_path)) {
    ctui_widget_puts_cut(self, comp, 0, 0, "making a preview\xe2\x80\xa6",
                         self->w, style->dim_fg, style->bg);
    return;
  }

  if (ui->md.doc) {
    ctui_wm_markup_view_draw(&ui->md, self, comp);
  }

  else if (ui->text.lines) {
    ctui_textview_render(self, comp);
  }
}

/* a chooser's footer: [a save's name], the hints or the status, and the
 * accept/cancel buttons on the right */
static void chooser_footer(FILES_UI *ui, CTUI_WIDGET *self,
                           CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  char accept[64];
  snprintf(accept, sizeof accept, "[ %s ]", ctui_wm_files_ui_accept_label(ui));
  const char *cancel = "[ Cancel ]";
  int width = ctui_utf8_width(accept);
  int cell_w = ctui_utf8_width(cancel);

  ui->cancel_x = self->w - cell_w - 1;
  ui->accept_x = ui->cancel_x - width - 2;
  /* in the look raised buttons over the same cells, the label alone */
  CTUI_CONTROL ok = {.kind = CTUI_CONTROL_BUTTON, .focused = 1};
  CTUI_CONTROL cancel_button = {.kind = CTUI_CONTROL_BUTTON};

  if (ctui_wm_appshell_control(&ui->sh, self, comp, 0, ui->accept_x, width, &ok,
                               style->bg) &&
      ctui_wm_appshell_control(&ui->sh, self, comp, 0, ui->cancel_x, cell_w,
                               &cancel_button, style->bg)) {
    accept[0] = accept[strlen(accept) - 1] = ' ';
    ctui_widget_puts(self, comp, 0, ui->accept_x, accept, style->fg, style->bg);
    ctui_widget_puts(self, comp, 0, ui->cancel_x, "  Cancel  ", style->fg,
                     style->bg);
  }

  else {
    ctui_widget_puts(self, comp, 0, ui->accept_x, accept, style->title_fg,
                     style->bg);
    ctui_widget_puts(self, comp, 0, ui->cancel_x, cancel, style->dim_fg,
                     style->bg);
  }

  int x = 1;
  int room = ui->accept_x - 2;

  if (ui->choose == CTUI_WM_FILES_CHOOSE_SAVE) {
    ctui_widget_puts(self, comp, 0, x, "name:", style->title_fg, style->bg);
    int entry_w = room / 2 > 12 ? room / 2 : 12;

    ctui_entry_draw(self, comp, 0, x + 6, entry_w, &ui->save_entry,
                    ui->focus == FOCUS_NAME);
    x += entry_w + 8;
  }

  const char *hint =
      ui->status[0] ? ui->status
      : ui->srch.active && ctui_wm_files_ui_choosing_dir(ui)
          ? "ctrl+s pick the selected \xc2\xb7 enter into \xc2\xb7 o its "
            "folder \xc2\xb7 \xe2\x8c\xab back \xc2\xb7 esc cancel"
      : ui->srch.active && ui->choose == CTUI_WM_FILES_CHOOSE_SAVE
          ? "enter its folder \xc2\xb7 \xe2\x8c\xab back \xc2\xb7 / search "
            "again \xc2\xb7 esc cancel"
      : ui->srch.active
          ? "enter pick \xc2\xb7 o its folder \xc2\xb7 \xe2\x8c\xab back "
            "\xc2\xb7 / search again \xc2\xb7 esc cancel"
      : ui->choose == CTUI_WM_FILES_CHOOSE_SAVE
          ? "enter save \xc2\xb7 \xe2\x86\x92 into \xc2\xb7 tab list \xc2\xb7 "
            "n folder \xc2\xb7 esc cancel"
      : ctui_wm_files_ui_choosing_dir(ui)
          ? "enter into \xc2\xb7 ctrl+s this folder \xc2\xb7 n folder "
            "\xc2\xb7 esc cancel"
      : ui->choose == CTUI_WM_FILES_CHOOSE_OPEN_MULTI
          ? "enter pick \xc2\xb7 space mark \xc2\xb7 ctrl+s the marked "
            "\xc2\xb7 f filter \xc2\xb7 esc cancel"
          : "enter pick \xc2\xb7 / search \xc2\xb7 f filter \xc2\xb7 . "
            "hidden \xc2\xb7 esc cancel";
  if (room - x > 4) {
    ctui_widget_puts_cut(self, comp, 0, x, hint, room - x,
                         ui->status[0] ? style->fg : style->dim_fg, style->bg);
  }
}

static void status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = self->widget_data;
  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  const CTUI_STYLE *style = &ui->sh.style;

  if (ui->choose && ui->focus != FOCUS_FILTER && ui->focus != FOCUS_SEARCH &&
      !ui->dir.filter[0]) {
    chooser_footer(ui, self, comp);
    return;
  }

  if (ui->focus == FOCUS_SEARCH) {
    /* the scope as a chip, the query after it */
    const char *scope = ui->srch.active  ? "/ again:"
                        : ui->srch.scope ? "/ home \xe2\x86\x93"
                                         : "/ this folder \xe2\x86\x93";
    int width = ctui_utf8_width(scope);
    ctui_widget_puts(self, comp, 0, 1, scope, style->title_fg, style->bg);
    int entry_w = self->w * 2 / 3 - width - 2;

    ctui_entry_draw(self, comp, 0, width + 2, entry_w > 8 ? entry_w : 8,
                    &ui->srch.entry, 1);
    ui->compl.ax = self->x + width + 2;
    ui->compl.ay = self->y;
    const char *hint = ui->status[0] ? ui->status
                       : ui->srch.active
                           ? "enter search \xc2\xb7 esc cancel"
                           : "enter search \xc2\xb7 tab where \xc2\xb7 esc "
                             "cancel";
    int half_w = ctui_utf8_width(hint);
    int at = width + 2 + (entry_w > 8 ? entry_w : 8) + 2;

    if (at + 4 < self->w) {
      ctui_widget_puts_cut(
          self, comp, 0, at > self->w - half_w - 1 ? at : self->w - half_w - 1,
          hint, self->w - at - 1, ui->status[0] ? style->fg : style->dim_fg,
          style->bg);
    }

    return;
  }

  if (ui->focus == FOCUS_FILTER || ui->dir.filter[0]) {
    ctui_widget_puts(self, comp, 0, 1, "\xe2\x96\xbe", style->title_fg,
                     style->bg);
    ctui_entry_draw(self, comp, 0, 3, self->w / 2, &ui->filter,
                    ui->focus == FOCUS_FILTER);
    ui->compl.ax = self->x + 3;
    ui->compl.ay = self->y;

    if (ui->focus == FOCUS_FILTER) {
      const char *hint = "enter keep \xc2\xb7 esc clear";
      int half_w = ctui_utf8_width(hint);

      if (self->w / 2 + 4 + half_w < self->w) {
        ctui_widget_puts(self, comp, 0, self->w - half_w - 1, hint,
                         style->dim_fg, style->bg);
      }

      return;
    }
  }

  int on_search = ui->side.selected >= 0 &&
                  ui->side.selected < ui->places.count &&
                  ui->places.items[ui->side.selected].search;
  const char *text =
      ui->status[0] ? ui->status
      : ui->focus == FOCUS_PLACES && on_search
          ? "searches: \xe2\x86\x91\xe2\x86\x93 pick \xc2\xb7 enter run "
            "it \xc2\xb7 del remove it \xc2\xb7 tab next pane \xc2\xb7 esc "
            "back to the files"
      : ui->focus == FOCUS_PLACES
          ? "places: \xe2\x86\x91\xe2\x86\x93 pick \xc2\xb7 enter go there "
            "\xc2\xb7 tab next pane \xc2\xb7 esc back to the files"
      : ui->focus == FOCUS_PREVIEW && ui->md.doc
          ? "preview: \xe2\x86\x91\xe2\x86\x93 PgUp PgDn scroll \xc2\xb7 n p "
            "next/previous link \xc2\xb7 enter open it \xc2\xb7 tab next pane"
      : ui->focus == FOCUS_PREVIEW
          ? "preview: \xe2\x86\x91\xe2\x86\x93 PgUp PgDn scroll \xc2\xb7 tab "
            "next pane \xc2\xb7 esc back to the files"
      : ctui_wm_files_ui_in_trash(ui)
          ? "u restore \xc2\xb7 space mark \xc2\xb7 D delete for good "
            "\xc2\xb7 E empty the trash \xc2\xb7 y copy \xc2\xb7 ^f filter "
            "\xc2\xb7 q quit"
      : in_archive(ui)
          ? "enter open \xc2\xb7 \xe2\x8c\xab up \xc2\xb7 space mark "
            "\xc2\xb7 X extract here \xc2\xb7 y copy out \xc2\xb7 ^f filter "
            "\xc2\xb7 q quit"
      : ui->srch.running
          ? "esc stop \xc2\xb7 enter open \xc2\xb7 o its folder \xc2\xb7 "
            "\xe2\x8c\xab back \xc2\xb7 / search again"
      : ui->srch.active
          ? "enter open \xc2\xb7 o its folder \xc2\xb7 \xe2\x8c\xab esc back "
            "\xc2\xb7 / search again \xc2\xb7 F form \xc2\xb7 ^s save it "
            "\xc2\xb7 ^r run again \xc2\xb7 space mark \xc2\xb7 y x copy "
            "cut \xc2\xb7 d trash \xc2\xb7 t tags \xc2\xb7 ^f filter"
          : "enter open \xc2\xb7 \xe2\x8c\xab up \xc2\xb7 space mark "
            "\xc2\xb7 y x p copy cut paste \xc2\xb7 r rename "
            "\xc2\xb7 n folder \xc2\xb7 d trash \xc2\xb7 t tags \xc2\xb7 "
            "/ search \xc2\xb7 "
            "^f filter \xc2\xb7 F form \xc2\xb7 : go to \xc2\xb7 ctrl+t tab \xc2\xb7 q quit";
  int x = ui->dir.filter[0] ? self->w / 2 + 5 : 1;

  ctui_widget_puts_cut(self, comp, 0, x, text, self->w - x - 1,
                       ui->status[0] ? style->fg : style->dim_fg, style->bg);
}

/* --- the table's cells --- */

static const char *cell(void *ctx, int row, int col, char *scratch,
                        size_t cap) {
  FILES_UI *ui = ctx;
  const CTUI_WM_FILE *file = ctui_wm_files_at(&ui->dir, row);

  if (ui->dir.results) {
    /* Name Folder Size Modified: the name's last part, its folder */
    const char *slash = strrchr(file->name, '/');
    if (col == 0) {
      snprintf(scratch, cap, " %s%s", slash ? slash + 1 : file->name,
               file->is_dir ? "/" : "");
      return scratch;
    }

    if (col == 1) {
      snprintf(scratch, cap, "%.*s", slash ? (int)(slash - file->name) : 0,
               file->name);
      return scratch;
    }

    if (col >= 4) {
      /* the search's fields */
      const char *text = file->cols ? file->cols : "";
      for (int k = col - 4; k > 0 && *text; k--) {
        const char *sep = strchr(text, '\x1f');
        text = sep ? sep + 1 : text + strlen(text);
      }

      snprintf(scratch, cap, "%.*s", (int)strcspn(text, "\x1f"), text);
      return scratch;
    }

    col--;
  }

  if (col == 0) {
    snprintf(scratch, cap, " %s%s", file->name, file->is_dir ? "/" : "");
  }

  else if (col == 1) {
    if (file->is_dir) {
      return "";
    }

    ctui_wm_files_size(file->size, scratch, cap);
  }

  else {
    ctui_wm_files_time(file->mtime, time(NULL), scratch, cap);
  }

  return scratch;
}

static unsigned char row_fg(void *ctx, int row) {
  FILES_UI *ui = ctx;
  const CTUI_WM_FILE *file = ctui_wm_files_at(&ui->dir, row);
  return file->broken    ? CTUI_COLOR_RED
         : file->is_dir  ? CTUI_COLOR_BLUE
         : file->is_link ? CTUI_COLOR_CYAN
         : file->exec    ? CTUI_COLOR_GREEN
                         : 0;
}

void ctui_wm_files_ui_widgets_make(FILES_UI *ui) {
  ui->table.cell = cell;
  ui->table.row_fg = row_fg;
  ui->header_w = ctui_widget_make(0, 0, 0, 0, ui, header_render, header_layout);
  ui->side_w =
      ctui_widget_make(0, 0, 0, 0, &ui->side, side_render, side_layout);
  ui->table_w =
      ctui_widget_make(0, 0, 0, 0, &ui->table, table_render, table_layout);
  ui->pv_w = ctui_widget_make(0, 0, 0, 0, ui, pv_render, pv_layout);
  ui->text_w =
      ctui_widget_make(0, 0, 0, 0, &ui->text, text_render, text_layout);
  ui->status_w = ctui_widget_make(0, 0, 0, 0, ui, status_render, status_layout);
  ui->rules_w = ctui_widget_make(0, 0, 0, 0, ui, rules_render, rules_layout);
  ui->dlg_w = ctui_widget_make(0, 0, 0, 0, &ui->dlg, dlg_render, dlg_layout);
  ui->sf.form_w = ctui_widget_make(0, 0, 0, 0, &ui->sf.form, ctui_form_render,
                                   ctui_wm_files_ui_form_layout);
  ui->tg.form_w = ctui_widget_make(0, 0, 0, 0, &ui->tg.form, ctui_form_render,
                                   ctui_wm_files_ui_tags_layout);
  ui->frame = ctui_border_make(ui->sh.style.bg);
  ui->frame.stroke_r = ui->frame.accent_r = ui->sh.frame_rgb[0];
  ui->frame.stroke_g = ui->frame.accent_g = ui->sh.frame_rgb[1];
  ui->frame.stroke_b = ui->frame.accent_b = ui->sh.frame_rgb[2];
  ui->frame.rounded = ui->sh.frame_rounded;
  ui->frame_w =
      ctui_widget_make(0, 0, 0, 0, &ui->frame, frame_render, frame_layout);

  if (ui->sh.frame) {
    /* only then: ctui refuses a top-level widget whose gfx mode wasn't
     * negotiated, and a window's ANSI16 isn't kitty's */
    ctui_widget_set_gfx_renderer(&ui->frame_w, CTUI_GFX_KITTY, frame_gfx);
  }
}
