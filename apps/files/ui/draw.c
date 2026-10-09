/* ctui-files: layout and drawing -- the frame, the header, the panes,
 * the status line, the table's cells */
#define _GNU_SOURCE

#include "files_internal.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define PV_IMAGE_ID 0x7F11E5u
static char g_placed[PATH_MAX];
static int g_placed_w, g_placed_h;
/* an unfocused pane's style: its selection as a muted bar (the focused
 * pane's alone is bright, so Tab shows where it went) */
static CTUI_STYLE g_blur;
static int g_iw, g_ih;
static CTUI_BORDER g_frame;
static int g_table_x, g_table_w, g_pv_x;
static int g_buttons_w;

static void dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (g_dlg.open) {
    ctui_dialog_render(self, comp);
  } else if (g_go.open) {
    ctui_wm_files_ui_go_render(self, comp);
  }
}

/* --- drawing --- */

static void layout_panes(int cols) {
  g_side_w = cols >= 50 ? (cols >= 100 ? 20 : 16) : 0;
  int rest = cols - (g_side_w ? g_side_w + 1 : 0);
  g_pv_w = cols >= 70 ? rest * (cols >= 100 ? 40 : 35) / 100 : 0;
  g_table_x = g_side_w ? g_side_w + 1 : 0;
  g_table_w = rest - (g_pv_w ? g_pv_w + 1 : 0);
  g_pv_x = g_table_x + g_table_w + 1;
}

/* the frame: the whole terminal, its ring drawn by the border widget
 * (kitty's pixel stroke, like the supervisor's popups: widgets/frame.h);
 * everything else inside it -- a row above and below, a ring plus a
 * column of padding at the sides */
static void frame_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  int framed = g_sh.frame && comp->cols >= 24 && comp->rows >= 8;
  g_ox = framed ? 2 : 0;
  g_oy = framed ? 1 : 0;
  g_iw = comp->cols - 2 * g_ox;
  g_ih = comp->rows - 2 * g_oy;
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
  (void)comp;
  layout_panes(g_iw);
  self->x = g_ox;
  self->y = g_oy;
  self->w = g_iw;
  self->h = 1;
}

static void side_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_ox;
  self->y = g_oy + 1 + tab_rows();
  self->w = g_side_w;
  self->h = g_ih - 2 - tab_rows();
}

static void table_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_ox + g_table_x;
  self->y = g_oy + 1 + tab_rows();
  self->w = g_pv_w && g_table_w > 1 ? g_table_w - 1 : g_table_w;
  self->h = g_ih - 2 - tab_rows();
}

/* rows above the body: name, the info's lines (two, or three with a
 * photo's camera line), a blank */
static int pv_info(void) {
  int lines = 1;
  for (const char *s = g_pv.info; *s; s++) {
    lines += *s == '\n';
  }
  return 2 + (lines < 2 ? 2 : lines > 3 ? 3 : lines);
}

static void pv_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_ox + g_pv_x;
  self->y = g_oy + 1 + tab_rows();
  self->w = g_pv_w;
  self->h = g_ih - 2 - tab_rows();
}

/* a column's margin from the rule */
static void text_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_ox + g_pv_x + 1;
  self->y = g_oy + 1 + tab_rows() + pv_info();
  self->w = g_pv_w > 1 ? g_pv_w - 1 : 0;
  self->h = g_ih - 2 - tab_rows() - pv_info();
  if (self->h < 0) {
    self->h = 0;
  }
}

/* the inner area whole: the rules between the panes, the dialog */
static void full_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_ox;
  self->y = g_oy;
  self->w = g_iw;
  self->h = g_ih;
}

static void status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_ox;
  self->y = g_oy + g_ih - 1;
  self->w = g_iw;
  self->h = 1;
}

static void header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  char path[PATH_MAX + 2];
  size_t hl = strlen(g_home);
  if (hl > 1 && !strncmp(g_dir.path, g_home, hl) &&
      (g_dir.path[hl] == '/' || !g_dir.path[hl])) {
    snprintf(path, sizeof path, "~%s", g_dir.path + hl);
  } else {
    snprintf(path, sizeof path, "%s", g_dir.path);
  }
  if (ctui_wm_files_ui_in_trash()) {
    snprintf(path, sizeof path, "Trash");
  }
  if (g_choose && g_choose_title && g_choose_title[0]) {
    char both[PATH_MAX + 256];
    snprintf(both, sizeof both, "%s \xc2\xb7 %s", g_choose_title, path);
    snprintf(path, sizeof path, "%.*s", (int)sizeof path - 1, both);
  }
  int hidden = 0;
  for (int i = 0; i < g_dir.all_count; i++) {
    hidden += g_dir.all[i].name[0] == '.';
  }
  char right[160];
  int marked = ctui_wm_files_marked(&g_dir);
  if (g_nfilters) {
    snprintf(right, sizeof right, "%s (f) \xc2\xb7 ",
             g_cur_filter < 0 ? "All files" : g_filters[g_cur_filter].name);
  } else {
    right[0] = '\0';
  }
  if (marked) {
    size_t l = strlen(right);
    snprintf(right + l, sizeof right - l, "%d marked \xc2\xb7 ", marked);
  }
  size_t rl = strlen(right);
  if (g_dir.filter[0]) {
    snprintf(right + rl, sizeof right - rl, "%d match%s of %d",
             g_dir.shown_count, g_dir.shown_count == 1 ? "" : "es",
             g_dir.all_count);
  } else if (!g_dir.hidden && hidden) {
    snprintf(right + rl, sizeof right - rl, "%d item%s \xc2\xb7 %d hidden",
             g_dir.shown_count, g_dir.shown_count == 1 ? "" : "s", hidden);
  } else {
    snprintf(right + rl, sizeof right - rl, "%d item%s", g_dir.shown_count,
             g_dir.shown_count == 1 ? "" : "s");
  }
  int rw = ctui_utf8_width(right);
  int room = self->w - rw - 2;
  /* in the look the path in a sunken field (an address bar) */
  CTUI_CONTROL field = {.kind = CTUI_CONTROL_FIELD};
  int in_field = room > 2 && ctui_wm_appshell_control(&g_sh, self, comp, 0, 1,
                                                      room - 1, &field, st->bg);
  ctui_widget_puts_cut(self, comp, 0, 1, path, room > 1 ? room - 1 : 0,
                       in_field ? st->fg : st->title_fg, st->bg);
  if (room > 8) {
    ctui_widget_puts(self, comp, 0, self->w - rw - 1, right, st->dim_fg,
                     st->bg);
  }
}

/* the colour that marks where the focus is */
static unsigned char focus_fg(void) {
  const CTUI_STYLE *st = &g_sh.style;
  return st->sel_bg != CTUI_COLOR_DEFAULT ? st->sel_bg : st->title_fg;
}

static int table_focused(void) {
  return g_focus == FOCUS_TABLE || g_focus == FOCUS_FILTER ||
         g_focus == FOCUS_NAME;
}

/* the panes' styles for where the focus is */
static void focus_styles(void) {
  /* a dark bar (the palette's black), its text in the focus colour: the
   * row stands out even where black is the background, and never looks
   * like the focused pane's bright bar (a theme's blue and cyan can be
   * one colour) */
  g_blur = g_sh.style;
  g_blur.sel_bg = CTUI_COLOR_BLACK;
  g_blur.sel_fg = focus_fg();
  ctui_wm_appshell_unfocused(&g_blur);
  g_table.style = table_focused() ? &g_sh.style : &g_blur;
  g_side.style = g_focus == FOCUS_PLACES ? &g_sh.style : &g_blur;
}

/* the rules between the panes, the focused pane's in the focus colour;
 * the tab row above them when there are tabs */
static void rules_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  /* a rule is lit when a pane beside it has the focus */
  int left = g_focus == FOCUS_PLACES || table_focused();
  int right = g_focus == FOCUS_PREVIEW || table_focused();
  int top = 1 + tab_rows(), rows = self->h - 1 - top;
  /* in the look a splitter; the focus shows in the panes' selection */
  int side = g_side_w &&
             ctui_wm_appshell_splitter(self, comp, top, g_side_w, rows, st->bg);
  int pv = g_pv_w &&
           ctui_wm_appshell_splitter(self, comp, top, g_pv_x - 1, rows, st->bg);
  for (int r = top; r < self->h - 1; r++) {
    if (g_side_w && !side) {
      ctui_widget_putc(self, comp, r, g_side_w, 0x2502,
                       left ? focus_fg() : st->dim_fg, st->bg);
    }
    if (g_pv_w && !pv) {
      ctui_widget_putc(self, comp, r, g_pv_x - 1, 0x2502,
                       right ? focus_fg() : st->dim_fg, st->bg);
    }
  }
  if (tab_rows()) {
    ctui_wm_files_ui_tabs_draw(self, comp);
  }
}

static void side_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  focus_styles();
  if (self->w > 0) {
    ctui_tabs_render(self, comp);
  }
}

static void table_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (g_dir.error) {
    ctui_widget_puts_cut(self, comp, 1, 1, strerror(g_dir.error), self->w - 1,
                         st->error_fg, st->bg);
    return;
  }
  focus_styles();
  ctui_table_render(self, comp);
  if (!g_dir.shown_count && self->h > 1) {
    ctui_widget_puts_cut(self, comp, 1, 1,
                         g_dir.filter[0] ? "nothing matches" : "empty",
                         self->w - 1, st->dim_fg, st->bg);
  }
}

static void pv_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (self->w <= 0 || !g_pv_name[0]) {
    return;
  }
  if (g_focus == FOCUS_PREVIEW) { /* focused: its title as a bar */
    ctui_wm_appshell_list_row(&g_sh, self, comp, 0, 0, self->w, g_pv_name, 1);
  } else {
    ctui_widget_puts_cut(self, comp, 0, 1, g_pv_name, self->w - 1, st->title_fg,
                         st->bg);
  }
  const char *s = g_pv.info;
  for (int r = 1; r < pv_info() - 1 && *s; r++) {
    size_t n = strcspn(s, "\n");
    char line[512];
    snprintf(line, sizeof line, "%.*s", (int)n, s);
    ctui_widget_puts_cut(self, comp, r, 1, line, self->w - 1, st->dim_fg,
                         st->bg);
    s += n + (s[n] == '\n');
  }
}

static void text_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  if (g_img[0]) {
    int h =
        self->h < CTUI_GFX_KITTY_MAX_ROWS ? self->h : CTUI_GFX_KITTY_MAX_ROWS;
    /* kitty fits the picture into the cells, keeping its shape */
    if (strcmp(g_placed, g_img) || g_placed_w != self->w || g_placed_h != h) {
      ctui_gfx_kitty_place_file(PV_IMAGE_ID, g_img, self->w, h);
      snprintf(g_placed, sizeof g_placed, "%s", g_img);
      g_placed_w = self->w;
      g_placed_h = h;
    }
    ctui_widget_put_kitty_placeholder(self, comp, 0, 0, PV_IMAGE_ID, self->w, h,
                                      st->bg);
    return;
  }
  if (g_thumb_pid > 0 && !strcmp(g_thumb_for, g_pv_path)) {
    ctui_widget_puts_cut(self, comp, 0, 0, "making a preview\xe2\x80\xa6",
                         self->w, st->dim_fg, st->bg);
    return;
  }
  if (g_md.doc) {
    ctui_wm_markup_view_draw(&g_md, self, comp);
  } else if (g_text.lines) {
    ctui_textview_render(self, comp);
  }
}

/* a chooser's footer: [a save's name], the hints or the status, and the
 * accept/cancel buttons on the right */
static void chooser_footer(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  char accept[64];
  snprintf(accept, sizeof accept, "[ %s ]", ctui_wm_files_ui_accept_label());
  const char *cancel = "[ Cancel ]";
  int aw = ctui_utf8_width(accept), cw = ctui_utf8_width(cancel);
  g_buttons_w = aw + cw + 3;
  g_cancel_x = self->w - cw - 1;
  g_accept_x = g_cancel_x - aw - 2;
  /* in the look raised buttons over the same cells, the label alone */
  CTUI_CONTROL ok = {.kind = CTUI_CONTROL_BUTTON, .focused = 1},
               no = {.kind = CTUI_CONTROL_BUTTON};
  if (ctui_wm_appshell_control(&g_sh, self, comp, 0, g_accept_x, aw, &ok,
                               st->bg) &&
      ctui_wm_appshell_control(&g_sh, self, comp, 0, g_cancel_x, cw, &no,
                               st->bg)) {
    accept[0] = accept[strlen(accept) - 1] = ' ';
    ctui_widget_puts(self, comp, 0, g_accept_x, accept, st->fg, st->bg);
    ctui_widget_puts(self, comp, 0, g_cancel_x, "  Cancel  ", st->fg, st->bg);
  } else {
    ctui_widget_puts(self, comp, 0, g_accept_x, accept, st->title_fg, st->bg);
    ctui_widget_puts(self, comp, 0, g_cancel_x, cancel, st->dim_fg, st->bg);
  }
  int x = 1, room = g_accept_x - 2;
  if (g_choose == CTUI_WM_FILES_CHOOSE_SAVE) {
    ctui_widget_puts(self, comp, 0, x, "name:", st->title_fg, st->bg);
    int ew = room / 2 > 12 ? room / 2 : 12;
    ctui_entry_draw(self, comp, 0, x + 6, ew, &g_save_entry,
                    g_focus == FOCUS_NAME);
    x += ew + 8;
  }
  const char *hint =
      g_status[0] ? g_status
      : g_choose == CTUI_WM_FILES_CHOOSE_SAVE
          ? "enter save \xc2\xb7 \xe2\x86\x92 into \xc2\xb7 tab list \xc2\xb7 "
            "n folder \xc2\xb7 esc cancel"
      : ctui_wm_files_ui_choosing_dir()
          ? "enter into \xc2\xb7 ctrl+s this folder \xc2\xb7 n folder "
            "\xc2\xb7 esc cancel"
      : g_choose == CTUI_WM_FILES_CHOOSE_OPEN_MULTI
          ? "enter pick \xc2\xb7 space mark \xc2\xb7 ctrl+s the marked "
            "\xc2\xb7 f filter \xc2\xb7 esc cancel"
          : "enter pick \xc2\xb7 / search \xc2\xb7 f filter \xc2\xb7 . "
            "hidden \xc2\xb7 esc cancel";
  if (room - x > 4) {
    ctui_widget_puts_cut(self, comp, 0, x, hint, room - x,
                         g_status[0] ? st->fg : st->dim_fg, st->bg);
  }
}

static void status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  const CTUI_STYLE *st = &g_sh.style;
  if (g_choose && g_focus != FOCUS_FILTER && !g_dir.filter[0]) {
    chooser_footer(self, comp);
    return;
  }
  if (g_focus == FOCUS_FILTER || g_dir.filter[0]) {
    ctui_widget_puts(self, comp, 0, 1, "/", st->title_fg, st->bg);
    ctui_entry_draw(self, comp, 0, 3, self->w / 2, &g_filter,
                    g_focus == FOCUS_FILTER);
    if (g_focus == FOCUS_FILTER) {
      const char *hint = "enter keep \xc2\xb7 esc clear";
      int hw = ctui_utf8_width(hint);
      if (self->w / 2 + 4 + hw < self->w) {
        ctui_widget_puts(self, comp, 0, self->w - hw - 1, hint, st->dim_fg,
                         st->bg);
      }
      return;
    }
  }
  const char *text =
      g_status[0] ? g_status
      : g_focus == FOCUS_PLACES
          ? "places: \xe2\x86\x91\xe2\x86\x93 pick \xc2\xb7 enter go there "
            "\xc2\xb7 tab next pane \xc2\xb7 esc back to the files"
      : g_focus == FOCUS_PREVIEW && g_md.doc
          ? "preview: \xe2\x86\x91\xe2\x86\x93 PgUp PgDn scroll \xc2\xb7 n p "
            "next/previous link \xc2\xb7 enter open it \xc2\xb7 tab next pane"
      : g_focus == FOCUS_PREVIEW
          ? "preview: \xe2\x86\x91\xe2\x86\x93 PgUp PgDn scroll \xc2\xb7 tab "
            "next pane \xc2\xb7 esc back to the files"
      : ctui_wm_files_ui_in_trash()
          ? "u restore \xc2\xb7 space mark \xc2\xb7 D delete for good "
            "\xc2\xb7 E empty the trash \xc2\xb7 y copy \xc2\xb7 / filter "
            "\xc2\xb7 q quit"
      : in_archive()
          ? "enter open \xc2\xb7 \xe2\x8c\xab up \xc2\xb7 space mark "
            "\xc2\xb7 X extract here \xc2\xb7 y copy out \xc2\xb7 / filter "
            "\xc2\xb7 q quit"
          : "enter open \xc2\xb7 \xe2\x8c\xab up \xc2\xb7 space mark "
            "\xc2\xb7 y x p copy cut paste \xc2\xb7 r rename "
            "\xc2\xb7 n folder \xc2\xb7 d trash \xc2\xb7 / filter "
            "\xc2\xb7 : go to \xc2\xb7 ctrl+t tab \xc2\xb7 q quit";
  int x = g_dir.filter[0] ? self->w / 2 + 5 : 1;
  ctui_widget_puts_cut(self, comp, 0, x, text, self->w - x - 1,
                       g_status[0] ? st->fg : st->dim_fg, st->bg);
}

/* --- the table's cells --- */

static const char *cell(void *ctx, int row, int col, char *scratch,
                        size_t cap) {
  (void)ctx;
  const CTUI_WM_FILE *f = ctui_wm_files_at(&g_dir, row);
  if (col == 0) {
    snprintf(scratch, cap, " %s%s", f->name, f->is_dir ? "/" : "");
  } else if (col == 1) {
    if (f->is_dir) {
      return "";
    }
    ctui_wm_files_size(f->size, scratch, cap);
  } else {
    ctui_wm_files_time(f->mtime, time(NULL), scratch, cap);
  }
  return scratch;
}

static unsigned char row_fg(void *ctx, int row) {
  (void)ctx;
  const CTUI_WM_FILE *f = ctui_wm_files_at(&g_dir, row);
  return f->broken    ? CTUI_COLOR_RED
         : f->is_dir  ? CTUI_COLOR_BLUE
         : f->is_link ? CTUI_COLOR_CYAN
         : f->exec    ? CTUI_COLOR_GREEN
                      : 0;
}

void ctui_wm_files_ui_widgets_make(void) {
  g_table.cell = cell;
  g_table.row_fg = row_fg;
  g_header_w = ctui_widget_make(0, 0, 0, 0, NULL, header_render, header_layout);
  g_side_w_ = ctui_widget_make(0, 0, 0, 0, &g_side, side_render, side_layout);
  g_table_w_ =
      ctui_widget_make(0, 0, 0, 0, &g_table, table_render, table_layout);
  g_pv_w_ = ctui_widget_make(0, 0, 0, 0, NULL, pv_render, pv_layout);
  g_text_w = ctui_widget_make(0, 0, 0, 0, &g_text, text_render, text_layout);
  g_status_w = ctui_widget_make(0, 0, 0, 0, NULL, status_render, status_layout);
  g_rules_w = ctui_widget_make(0, 0, 0, 0, NULL, rules_render, full_layout);
  g_dlg_w = ctui_widget_make(0, 0, 0, 0, &g_dlg, dlg_render, full_layout);
  g_frame = ctui_border_make(g_sh.style.bg);
  g_frame.stroke_r = g_frame.accent_r = g_sh.frame_rgb[0];
  g_frame.stroke_g = g_frame.accent_g = g_sh.frame_rgb[1];
  g_frame.stroke_b = g_frame.accent_b = g_sh.frame_rgb[2];
  g_frame.rounded = g_sh.frame_rounded;
  g_frame_w =
      ctui_widget_make(0, 0, 0, 0, &g_frame, frame_render, frame_layout);
  if (g_sh.frame) {
    /* only then: ctui refuses a top-level widget whose gfx mode wasn't
     * negotiated, and a window's ANSI16 isn't kitty's */
    ctui_widget_set_gfx_renderer(&g_frame_w, CTUI_GFX_KITTY, frame_gfx);
  }
}
