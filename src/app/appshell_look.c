#include "app/appshell_internal.h"

#include "look/drawn.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* a view's scrollbar down control->rows cells of col: the first row shown
 * snapped to a quarter of a cell, so scrolling through a long text paints
 * rows * 4 images at most, not one per pixel */
static int draw_scrollbar(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                          int col, const CTUI_CONTROL *control,
                          unsigned char bg) {
  int rows = control->rows > 0 ? control->rows : 1;
  int room = control->max - control->span;
  long long steps = rows * 4LL;
  long long first = control->value;

  if (room > steps) {
    first = (first * steps + room / 2) / room * room / steps;
  }

  CTUI_LOOK_CONTROL look_control = {.kind = CTUI_LOOK_CTL_SCROLL,
                                    .value = (int)first,
                                    .max = control->max,
                                    .span = control->span};
  unsigned int id = ctui_drawn_id(&look_control, ctui_drawn_look(), 1, rows);

  ctui_drawn_put(self, comp, row, col, id, 1, rows, bg);
  return id != 0;
}

/* --- controls under text --- */

/* What the app widgets put under their text (buttons, fields, group
 * boxes, a dialog's frame): one list for the whole frame, set up by the
 * app's render hooks (setup). Every placement is noted with the cells over
 * it once the widget that put it is drawn; one whose cells a later widget
 * draws over (a dialog over a form: the app's cells are all on the
 * terminal's background, so the image would show through) is dropped
 * before the frame goes out. */
typedef struct {
  size_t at; /* its cells in g_under.snap */
  /* its text in this look role (a button's, a field's: the look's text),
   * -1 = left as it is; with title the style's title colour too (a
   * window's: everything on its face), with all every basic colour (a
   * selection's: a directory's blue too); keep: a background for widgets
   * drawn over it (a sunken panel's: what covers it later, a dialog or a
   * menu, paints its own face over it at a higher z), not dropped */
  int ink, title, all, keep;
} UNDER_NOTE;

/* the frame's, one a process: ctui's style draws controls through a hook
 * with no context to carry it */
static struct {
  CTUI_DRAWN_UNDER u;
  UNDER_NOTE *note;
  int cap_note, noted;
  CTUI_CELL *snap;
  size_t nsnap, cap_snap;
  int hooked; /* the app's render hooks are ours */
  /* the style's: the look's text, its disabled marks; a window's title */
  unsigned char fg, dim, title;
} g_under;

/* the cells under the placements put since the last call, as they are */
static void under_note(const CTUI_COMPOSITOR *comp) {
  CTUI_DRAWN_UNDER *drawn_under = &g_under.u;
  for (; g_under.noted < drawn_under->nnext; g_under.noted++) {
    const CTUI_DRAWN_PUT *put = &drawn_under->next[g_under.noted];
    size_t len = (size_t)put->cols * (size_t)put->rows;

    if (g_under.nsnap + len > g_under.cap_snap) {
      size_t cap = (g_under.nsnap + len) * 2;
      CTUI_CELL *cell = realloc(g_under.snap, cap * sizeof *cell);

      if (!cell) {
        return;
      }

      g_under.snap = cell;
      g_under.cap_snap = cap;
    }

    UNDER_NOTE *under = &g_under.note[g_under.noted];
    under->at = g_under.nsnap;

    for (int r = 0; r < put->rows; r++) {
      int y = put->row - 1 + r;
      for (int c = 0; c < put->cols; c++) {
        int x = put->col - 1 + c;
        g_under.snap[g_under.nsnap++] = y < comp->rows && x < comp->cols
                                            ? comp->cells[y * comp->cols + x]
                                            : (CTUI_CELL){0};
      }
    }
  }
}

static void under_begin(void *arg) {
  (void)arg;
  ctui_drawn_under_begin(&g_under.u);
  g_under.noted = 0;
  g_under.nsnap = 0;
}

static void under_rendered(CTUI_WIDGET *widget, CTUI_COMPOSITOR *comp,
                           void *arg) {
  (void)widget, (void)arg;
  under_note(comp);
}

/* `put`'s cells as noted (still the widget's own): 1 */
static int under_kept(const CTUI_COMPOSITOR *comp, const CTUI_DRAWN_PUT *put,
                      const UNDER_NOTE *note) {
  const CTUI_CELL *was = g_under.snap + note->at;
  for (int r = 0; r < put->rows; r++) {
    int y = put->row - 1 + r;
    for (int c = 0; c < put->cols; c++, was++) {
      int x = put->col - 1 + c;
      if (y >= comp->rows || x >= comp->cols ||
          memcmp(was, &comp->cells[y * comp->cols + x], sizeof *was) != 0) {
        return 0;
      }
    }
  }

  return 1;
}

/* the text over a button, a field or a panel in the look's ink: the
 * terminal's own would be on the look's face (a dark terminal's light text
 * on 95's silver). The style's plain and dim text become the note's role
 * (the look's text), faint text (ctui's mark of something off: a menu
 * item that can't be chosen) the look's disabled colour; other colours
 * (an error's) and cells with a background of their own (an entry's
 * cursor) stay, and so do cells inked already: the innermost control's
 * ink wins (under_end goes from the last put). */
static void under_recolour(CTUI_COMPOSITOR *comp, const CTUI_DRAWN_PUT *put,
                           const UNDER_NOTE *note) {
  const CTUI_LOOK *look = ctui_drawn_look();
  const unsigned char *ink = look->color[note->ink];

  for (int r = 0; r < put->rows; r++) {
    int y = put->row - 1 + r;
    for (int c = 0; c < put->cols; c++) {
      int x = put->col - 1 + c;
      if (y >= comp->rows || x >= comp->cols) {
        continue;
      }

      CTUI_CELL *cell = &comp->cells[y * comp->cols + x];
      if (cell->color_mode != CTUI_COLOR_MODE_BASIC ||
          cell->bg != CTUI_COLOR_DEFAULT ||
          (!note->all && cell->fg != g_under.fg && cell->fg != g_under.dim &&
           cell->fg != CTUI_COLOR_DEFAULT &&
           !(note->title && cell->fg == g_under.title))) {
        continue;
      }

      /* something off (drawn faint: a menu item that can't be chosen)
       * in the look's disabled colour, which greys it already */
      const unsigned char *rgb = ink;
      if ((cell->attr & CTUI_ATTR_DIM) && note->ink == CTUI_LOOK_TEXT) {
        rgb = look->color[CTUI_LOOK_DISABLED];
        cell->attr &= (unsigned char)~CTUI_ATTR_DIM;
      }

      cell->color_mode = CTUI_COLOR_MODE_RGB_FG;
      cell->fg_r = rgb[0];
      cell->fg_g = rgb[1];
      cell->fg_b = rgb[2];
    }
  }
}

static void under_end(CTUI_COMPOSITOR *comp, void *arg) {
  (void)arg;
  under_note(comp);
  CTUI_DRAWN_UNDER *drawn_under = &g_under.u;
  int count =
      drawn_under->nnext < g_under.noted ? drawn_under->nnext : g_under.noted;

  for (int i = 0; i < count; i++) {
    if (!g_under.note[i].keep &&
        !under_kept(comp, &drawn_under->next[i], &g_under.note[i])) {
      g_under.note[i].ink = -2; /* drawn over: dropped */
    }
  }

  /* inner controls are put after what holds them (a dialog's buttons
   * after its frame): theirs first */
  for (int i = count - 1; i >= 0; i--) {
    if (g_under.note[i].ink >= 0) {
      under_recolour(comp, &drawn_under->next[i], &g_under.note[i]);
    }
  }

  int kept = 0;
  for (int i = 0; i < count; i++) {
    if (g_under.note[i].ink != -2) {
      drawn_under->next[kept++] = drawn_under->next[i];
    }
  }

  drawn_under->nnext = kept;
  ctui_drawn_under_end(drawn_under);
}

/* `control` under rows rows of cols cells from (row, col) at z, its text in the
 * look's role ink (-1: as it is): 1 if it will be */
static int under(CTUI_WIDGET *self, int row, int col, int cols, int rows,
                 const CTUI_LOOK_CONTROL *control, int z, int ink) {
  int count = g_under.u.nnext;
  if (count >= g_under.cap_note) {
    int cap = g_under.cap_note ? g_under.cap_note * 2 : 32;
    UNDER_NOTE *grown = realloc(g_under.note, (size_t)cap * sizeof *grown);

    if (!grown) {
      return 0;
    }

    g_under.note = grown;
    g_under.cap_note = cap;
  }

  if (!ctui_drawn_under_z(&g_under.u, self, row, col, control, cols, rows, z)) {
    return 0;
  }

  g_under.note[count] = (UNDER_NOTE){.ink = ink};
  return 1;
}

/* the look's text, or its disabled marks for `control` off */
static int ink_of(const CTUI_LOOK_CONTROL *control) {
  return control->flags & CTUI_LOOK_CTL_OFF ? CTUI_LOOK_DISABLED
                                            : CTUI_LOOK_TEXT;
}

/* the look's role colour as a control's tint */
static uint32_t tint(int role) {
  const unsigned char *bytes = ctui_drawn_look()->color[role];
  return CTUI_LOOK_CTL_TINT | (uint32_t)bytes[0] << 16 |
         (uint32_t)bytes[1] << 8 | bytes[2];
}

/* a group box's or a dialog frame's rows: box, its heading's opening. A
 * frame is a window: the face inside, everything on it in the look's
 * text (its title too); a group box stays clear. */
static int under_box(CTUI_WIDGET *self, int row, int col, int cols,
                     const CTUI_CONTROL *control, int box, int z) {
  int rows = control->rows > 1 ? control->rows : 1;
  int window = box == CTUI_LOOK_BOX_OUTSET;

  for (int r = 0; r < rows; r++) {
    CTUI_LOOK_CONTROL look_control = ctui_look_box_row(
        box, cols, r, rows, control->label, control->label_cols);
    if (window) {
      look_control.under = look_control.fill = tint(CTUI_LOOK_FACE);
    }

    if (!under(self, row + r, col, cols, 1, &look_control, z,
               window ? CTUI_LOOK_TEXT : -1)) {
      return r > 0; /* the rows put stay; a first that won't: the glyphs */
    }

    g_under.note[g_under.u.nnext - 1].title = window;
  }

  return 1;
}

/* a selected line's bar in the accent over cols cells, its text in
 * accent_text (all of it: with all, the row's own colours too); blur: an
 * unfocused list's, the face under the look's text */
static int accent_bar(CTUI_WIDGET *self, int row, int col, int cols, int all,
                      int blur) {
  CTUI_LOOK_CONTROL bar = {.kind = CTUI_LOOK_CTL_BOX,
                           .box = CTUI_LOOK_BOX_SOLID,
                           .span = cols,
                           .fill =
                               tint(blur ? CTUI_LOOK_FACE : CTUI_LOOK_ACCENT)};
  if (all) {
    /* a table's row: across its cells, to their outer sides */
    bar.place = CTUI_LOOK_BOX_FLUSH_X;
  }

  if (!under(self, row, col, cols, 1, &bar, CTUI_DRAWN_UNDER_Z,
             !all   ? -1
             : blur ? CTUI_LOOK_TEXT
                    : CTUI_LOOK_ACCENT_TEXT)) {
    return 0;
  }

  g_under.note[g_under.u.nnext - 1].all = all;
  return 1;
}

/* the role's colour moved part of the way (num / den) to another's, as a
 * control's tint */
static uint32_t mix(int role, int to, int num, int den) {
  const unsigned char *a = ctui_drawn_look()->color[role];
  const unsigned char *b = ctui_drawn_look()->color[to];
  uint32_t tint_at = CTUI_LOOK_CTL_TINT;

  for (int i = 0; i < 3; i++) {
    tint_at |= (uint32_t)(a[i] + (b[i] - a[i]) * num / den) << (16 - 8 * i);
  }

  return tint_at;
}

/* the row under the pointer in a list (not its cursor): a faint bar, the
 * list's well a quarter of the way to the accent, the row's text as it
 * is (an unfocused list's cursor has the face: this stays apart) */
static int hover_bar(CTUI_WIDGET *self, int row, int col, int cols) {
  CTUI_LOOK_CONTROL bar = {.kind = CTUI_LOOK_CTL_BOX,
                           .box = CTUI_LOOK_BOX_SOLID,
                           .span = cols,
                           .place = CTUI_LOOK_BOX_FLUSH_X,
                           .fill =
                               mix(CTUI_LOOK_GROOVE, CTUI_LOOK_ACCENT, 1, 4)};
  return under(self, row, col, cols, 1, &bar, CTUI_DRAWN_UNDER_Z, -1);
}

/* an unfocused pane's style's control_arg (ctui_wm_appshell_unfocused) */
static const char g_blur_arg;

void ctui_wm_appshell_unfocused(CTUI_STYLE *style) {
  style->control_arg = (void *)&g_blur_arg;
}

/* the kinds ctui's widgets draw under their text (style.h); blur: for an
 * unfocused pane */
static int draw_under(CTUI_WIDGET *self, int row, int col, int cols,
                      const CTUI_CONTROL *control, int blur) {
  if (!g_under.hooked) {
    return 0;
  }

  CTUI_LOOK_CONTROL look_control = {0};
  unsigned off = control->disabled ? CTUI_LOOK_CTL_OFF : 0;

  switch (control->kind) {
  case CTUI_CONTROL_BUTTON:
    look_control.kind = CTUI_LOOK_CTL_BUTTON;
    look_control.flags = off | (control->focused ? CTUI_LOOK_CTL_FOCUSED : 0) |
                         (control->hover ? CTUI_LOOK_CTL_HOVER : 0);
    return under(self, row, col, cols, 1, &look_control, CTUI_DRAWN_UNDER_Z,
                 ink_of(&look_control));
  case CTUI_CONTROL_CHOICE:
    look_control.glyph = CTUI_LOOK_GLYPH_DOWN;
    /* fall through */
  case CTUI_CONTROL_FIELD:
    look_control.kind = CTUI_LOOK_CTL_FIELD;
    look_control.flags = off;

    if (control->kind == CTUI_CONTROL_FIELD && col > 0) {
      /* a cell's margin before the text, where there's room for it */
      col--;
      cols++;
    }

    return under(self, row, col, cols, 1, &look_control, CTUI_DRAWN_UNDER_Z,
                 ink_of(&look_control));
  case CTUI_CONTROL_GROUP:
    return under_box(self, row, col, cols, control, CTUI_LOOK_BOX_GROOVE,
                     CTUI_DRAWN_UNDER_Z - 8);
  case CTUI_CONTROL_FRAME:
    return under_box(self, row, col, cols, control, CTUI_LOOK_BOX_OUTSET,
                     CTUI_DRAWN_UNDER_Z - 4);
  case CTUI_CONTROL_HEADER: /* a list view's header: a row of buttons */
    look_control.kind = CTUI_LOOK_CTL_BUTTON;
    look_control.flags = control->hover ? CTUI_LOOK_CTL_HOVER : 0;
    return under(self, row, col, cols, 1, &look_control, CTUI_DRAWN_UNDER_Z,
                 CTUI_LOOK_TEXT);
  case CTUI_CONTROL_TAB:
    return ctui_wm_appshell_sheet_tab(self, row, col, cols, control->value,
                                      control->hover);
  case CTUI_CONTROL_SELECTION:
    return cols > 0 && accent_bar(self, row, col, cols, 1, blur);
  case CTUI_CONTROL_HOVER:
    return cols > 0 && hover_bar(self, row, col, cols);
  default:
    return 0;
  }
}

/* the style's control hook (ctui's widgets/style.h): an app widget's
 * control as the look draws it, over the cells its glyphs would take --
 * or under its text */
int ctui_wm_appshell_draw_control(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                                  int row, int col, int cols,
                                  const CTUI_CONTROL *control, unsigned char bg,
                                  void *arg) {
  if (!ctui_drawn_on()) {
    return 0;
  }

  if (control->kind >= CTUI_CONTROL_BUTTON) {
    return draw_under(self, row, col, cols, control, arg == &g_blur_arg);
  }

  CTUI_LOOK_CONTROL look_control = {.value = control->value,
                                    .max = control->max};
  switch (control->kind) {
  case CTUI_CONTROL_TOGGLE:
    look_control.kind = CTUI_LOOK_CTL_TOGGLE;
    look_control.flags = control->value ? CTUI_LOOK_CTL_CHECKED : 0;
    break;
  case CTUI_CONTROL_SLIDER:
    look_control.kind = CTUI_LOOK_CTL_SLIDER;
    break;
  case CTUI_CONTROL_PROGRESS:
    look_control.kind = CTUI_LOOK_CTL_LEVEL;
    break;
  case CTUI_CONTROL_SCROLLBAR:
    return draw_scrollbar(self, comp, row, col, control, bg);
  default:
    return 0;
  }

  look_control.flags |= (control->disabled ? CTUI_LOOK_CTL_OFF : 0) |
                        (control->focused ? CTUI_LOOK_CTL_HOVER : 0);
  return ctui_drawn_or_text(self, comp, row, col, &look_control, cols, NULL,
                            cols, 0, bg) > 0;
}

void ctui_wm_appshell_under_hooks(const CTUI_WM_APPSHELL *shell,
                                  CTUI_APP *app) {
  app->render_begin = under_begin;
  app->rendered = under_rendered;
  app->render_end = under_end;
  g_under.hooked = 1;
  g_under.fg = shell->style.fg;
  g_under.dim = shell->style.dim_fg;
  g_under.title = shell->style.title_fg;
}

int ctui_wm_appshell_under_shown(void) { return g_under.u.nput; }

int ctui_wm_appshell_panel(CTUI_WIDGET *self, int row, int col, int cols,
                           int rows) {
  CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_PANEL};
  return g_under.hooked && ctui_drawn_on() &&
         under(self, row, col, cols, rows, &control, CTUI_DRAWN_UNDER_Z,
               CTUI_LOOK_TEXT);
}

int ctui_wm_appshell_control(const CTUI_WM_APPSHELL *shell, CTUI_WIDGET *self,
                             CTUI_COMPOSITOR *comp, int row, int col, int cols,
                             const CTUI_CONTROL *control, unsigned char bg) {
  return ctui_style_control(&shell->style, self, comp, row, col, cols, control,
                            bg);
}

/* --- the apps' own chrome --- */

static int chrome_on(void) { return g_under.hooked && ctui_drawn_on(); }

int ctui_wm_appshell_splitter(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                              int col, int rows, unsigned char bg) {
  if (!ctui_drawn_on() || rows < 1) {
    return 0;
  }

  CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_SPLITTER};
  unsigned int id = ctui_drawn_id(&control, ctui_drawn_look(), 1, rows);

  ctui_drawn_put(self, comp, row, col, id, 1, rows, bg);
  return id != 0;
}

int ctui_wm_appshell_box(const CTUI_WM_APPSHELL *shell, CTUI_WIDGET *self,
                         CTUI_COMPOSITOR *comp, int row, int col, int cols,
                         int rows, const char *title, const char *hint) {
  const CTUI_STYLE *style = &shell->style;
  int text_w = title && title[0] ? ctui_utf8_width(title) + 2 : 0;
  text_w = text_w > cols - 4 ? cols - 4 : text_w;
  CTUI_CONTROL frame = {.kind = CTUI_CONTROL_FRAME,
                        .rows = rows,
                        .label = 2,
                        .label_cols = text_w > 0 ? text_w : 0};
  int drawn = chrome_on() && ctui_style_control(style, self, comp, row, col,
                                                cols, &frame, style->bg);

  for (int r = 0; r < rows; r++) {
    for (int c = 0; c < cols; c++) {
      int top = r == 0;
      int bot = r == rows - 1;
      int lft = c == 0;
      int rgt = c == cols - 1;
      uint32_t ch = drawn        ? ' '
                    : top && lft ? 0x256d /* ╭ */
                    : top && rgt ? 0x256e
                    : bot && lft ? 0x2570
                    : bot && rgt ? 0x256f
                    : top || bot ? 0x2500
                    : lft || rgt ? 0x2502
                                 : ' ';

      ctui_widget_putc(self, comp, row + r, col + c, ch, style->dim_fg,
                       style->bg);
    }
  }

  if (text_w > 0) {
    char text[256];
    snprintf(text, sizeof text, " %s ", title);
    ctui_widget_puts_cut(self, comp, row, col + 2, text, text_w,
                         style->title_fg, style->bg);
  }

  int width = hint ? ctui_utf8_width(hint) : 0;
  if (width && rows > 2 && width + 4 <= cols) {
    ctui_widget_puts(self, comp, row + rows - 2, col + cols - width - 2, hint,
                     style->dim_fg, style->bg);
  }

  return drawn;
}

/* the face alone over rows rows of cols cells from (row, col), the text
 * on it in the look's (a heading's too): a sunken panel's, kept */
static int face(CTUI_WIDGET *self, int row, int col, int cols, int rows) {
  CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_BOX,
                               .box = CTUI_LOOK_BOX_SOLID,
                               .span = cols,
                               .under = tint(CTUI_LOOK_FACE)};
  if (!under(self, row, col, cols, rows, &control, CTUI_DRAWN_UNDER_Z - 8,
             CTUI_LOOK_TEXT)) {
    return 0;
  }

  g_under.note[g_under.u.nnext - 1].title = 1;
  g_under.note[g_under.u.nnext - 1].keep = 1;
  return 1;
}

int ctui_wm_appshell_sunken(CTUI_WIDGET *self, int row, int col, int cols,
                            int rows) {
  if (!chrome_on() || cols < 4 || rows < 3) {
    return 0;
  }

  CTUI_LOOK_CONTROL well = {
      .kind = CTUI_LOOK_CTL_BOX,
      .box = CTUI_LOOK_BOX_INSET,
      .sides = 0xf,
      .span = cols - 2,
      .place = CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_BOTTOM | CTUI_LOOK_BOX_FLUSH |
               CTUI_LOOK_BOX_FLUSH_X | CTUI_LOOK_BOX_THICK};
  if (!face(self, row, col, cols, 1) ||
      !face(self, row + 1, col, 1, rows - 1) ||
      !face(self, row + 1, col + cols - 1, 1, rows - 1) ||
      !under(self, row + 1, col + 1, cols - 2, rows - 1, &well,
             CTUI_DRAWN_UNDER_Z - 8, -1)) {
    return 0;
  }

  /* its own widgets (a table) draw inside it afterwards */
  g_under.note[g_under.u.nnext - 1].keep = 1;
  return 1;
}

int ctui_wm_appshell_listbox(CTUI_WIDGET *self, int row, int col, int cols,
                             int rows) {
  if (!chrome_on() || cols < 3 || rows < 1) {
    return 0;
  }

  CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_BOX,
                               .box = CTUI_LOOK_BOX_FIELD,
                               .sides = 0xf,
                               .span = cols,
                               .place =
                                   CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_BOTTOM |
                                   CTUI_LOOK_BOX_FLUSH | CTUI_LOOK_BOX_FLUSH_X};
  return under(self, row, col, cols, rows, &control, CTUI_DRAWN_UNDER_Z - 1,
               CTUI_LOOK_TEXT);
}

void ctui_wm_appshell_list_row(const CTUI_WM_APPSHELL *shell, CTUI_WIDGET *self,
                               CTUI_COMPOSITOR *comp, int row, int col,
                               int cols, const char *text, int sel) {
  const CTUI_STYLE *style = &shell->style;
  if (!sel) {
    ctui_widget_puts_cut(self, comp, row, col + 1, text, cols - 1, style->fg,
                         style->bg);
    return;
  }

  if (!chrome_on() || !accent_bar(self, row, col, cols, 0, 0)) {
    for (int c = 0; c < cols; c++) {
      ctui_widget_putc(self, comp, row, col + c, ' ', style->sel_fg,
                       style->sel_bg);
    }

    ctui_widget_puts_cut(self, comp, row, col + 1, text, cols - 1,
                         style->sel_fg, style->sel_bg);
    return;
  }

  const unsigned char *accent = ctui_drawn_look()->color[CTUI_LOOK_ACCENT_TEXT];
  CTUI_CELL pen = {.color_mode = CTUI_COLOR_MODE_RGB_FG,
                   .fg_r = accent[0],
                   .fg_g = accent[1],
                   .fg_b = accent[2],
                   .bg = style->bg};

  for (int c = 0; c < cols; c++) {
    ctui_widget_puts_cell(self, comp, row, col + c, " ", 1, &pen);
  }

  ctui_widget_puts_cut_cell(self, comp, row, col + 1, text, cols - 1, &pen);
}

int ctui_wm_appshell_picto(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                           int col, int max_w, CTUI_LOOK_PICTO look_picto,
                           int value, int max, int off, long tint,
                           const char *text, unsigned char fg,
                           unsigned char bg) {
  CTUI_LOOK_CONTROL control = {
      .kind = CTUI_LOOK_CTL_PICTO,
      .picto = look_picto,
      .value = value,
      .max = max,
      .flags = (off ? CTUI_LOOK_CTL_OFF : 0) | CTUI_LOOK_CTL_BARE,
      .tint = tint < 0 ? 0 : (uint32_t)tint | CTUI_LOOK_CTL_TINT};
  return ctui_drawn_or_text(self, comp, row, col,
                            ctui_drawn_on() ? &control : NULL,
                            CTUI_DRAWN_PICTO_COLS, text, max_w, fg, bg);
}

int ctui_wm_appshell_bar(CTUI_WIDGET *self, int row, int col, int cols) {
  CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_BAR};
  if (!chrome_on() || cols < 1 ||
      !under(self, row, col, cols, 1, &control, CTUI_DRAWN_UNDER_Z - 2,
             CTUI_LOOK_TEXT)) {
    return 0;
  }

  g_under.note[g_under.u.nnext - 1].title = 1; /* a breadcrumb on it */
  return 1;
}

int ctui_wm_appshell_sheet_tab(CTUI_WIDGET *self, int row, int col, int cols,
                               int cur, int hover) {
  if (!chrome_on() || cols < 3) {
    return 0;
  }

  /* the shown one raised, its sides down to the pane it's open to; the
   * others behind the sheet: its lit edge under them (web's tabs) */
  CTUI_LOOK_CONTROL control = {
      .kind = CTUI_LOOK_CTL_BOX,
      .box = cur ? CTUI_LOOK_BOX_OUTSET : CTUI_LOOK_BOX_INSET,
      .sides = cur ? 1 | 2 | 8 : 4, /* top, right, left; the bottom */
      .place = cur ? CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_FLUSH_TOP |
                         CTUI_LOOK_BOX_FLUSH_X
                   : CTUI_LOOK_BOX_BOTTOM | CTUI_LOOK_BOX_FLUSH |
                         CTUI_LOOK_BOX_FLUSH_X,
      .span = cols,
      .under = hover && !cur ? mix(CTUI_LOOK_FACE, CTUI_LOOK_HIGHLIGHT, 1, 3)
                             : tint(CTUI_LOOK_FACE)};
  return under(self, row, col, cols, 1, &control, CTUI_DRAWN_UNDER_Z - 1,
               CTUI_LOOK_TEXT);
}

int ctui_wm_appshell_groove(CTUI_WIDGET *self, int row, int col, int cols) {
  /* shadow over highlight through the middle of the row */
  CTUI_LOOK_CONTROL control = {
      .kind = CTUI_LOOK_CTL_BOX,
      .box = CTUI_LOOK_BOX_GROOVE,
      .sides = 1,
      .span = cols,
      .place = CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_BOTTOM | CTUI_LOOK_BOX_THICK};
  return chrome_on() && cols > 0 &&
         under(self, row, col, cols, 1, &control, CTUI_DRAWN_UNDER_Z, -1);
}
