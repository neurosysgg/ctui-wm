#include "widgets/lookbits.h"

#include "widgets/scrollbar.h"

static int under(CTUI_DRAWN_UNDER *drawn_under, const CTUI_WIDGET *self,
                 int row, int col, const CTUI_LOOK_CONTROL *control, int cols) {
  return ctui_drawn_on() && row >= 0 && row < self->h && cols > 0 &&
         ctui_drawn_under(drawn_under, self, row, col, control, cols);
}

const unsigned char *ctui_wm_look_accent_bar(CTUI_DRAWN_UNDER *drawn_under,
                                             const CTUI_WIDGET *self, int row,
                                             int col, int cols) {
  const CTUI_LOOK *look = ctui_drawn_look();
  if (!look) {
    return NULL;
  }

  const unsigned char *accent = look->color[CTUI_LOOK_ACCENT];
  CTUI_LOOK_CONTROL bar = {.kind = CTUI_LOOK_CTL_BOX,
                           .box = CTUI_LOOK_BOX_SOLID,
                           .span = cols,
                           .fill = CTUI_LOOK_CTL_TINT |
                                   (uint32_t)accent[0] << 16 |
                                   (uint32_t)accent[1] << 8 | accent[2]};
  return under(drawn_under, self, row, col, &bar, cols)
             ? look->color[CTUI_LOOK_ACCENT_TEXT]
             : NULL;
}

int ctui_wm_look_groove(CTUI_DRAWN_UNDER *drawn_under, const CTUI_WIDGET *self,
                        int row, int col, int cols) {
  /* a page's rule: shadow over highlight through the middle of the row */
  CTUI_LOOK_CONTROL rule = {.kind = CTUI_LOOK_CTL_BOX,
                            .box = CTUI_LOOK_BOX_GROOVE,
                            .sides = 1,
                            .span = cols,
                            .place = CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_BOTTOM |
                                     CTUI_LOOK_BOX_THICK};
  return under(drawn_under, self, row, col, &rule, cols);
}

int ctui_wm_look_field(CTUI_DRAWN_UNDER *drawn_under, const CTUI_WIDGET *self,
                       int row, int col, int cols) {
  CTUI_LOOK_CONTROL field = {.kind = CTUI_LOOK_CTL_FIELD};
  return under(drawn_under, self, row, col, &field, cols);
}

int ctui_wm_look_button(CTUI_DRAWN_UNDER *drawn_under, const CTUI_WIDGET *self,
                        int row, int col, int cols, unsigned flags) {
  CTUI_LOOK_CONTROL button = {.kind = CTUI_LOOK_CTL_BUTTON, .flags = flags};
  return under(drawn_under, self, row, col, &button, cols);
}

void ctui_wm_look_end_chip(const CTUI_WM_HOVER *h, CTUI_WIDGET *self,
                           CTUI_COMPOSITOR *comp, int row,
                           CTUI_LOOK_GLYPH glyph, const char *text,
                           unsigned char fg, unsigned char bg) {
  int col = self->w - CTUI_DRAWN_PICTO_COLS;
  unsigned flags =
      ctui_wm_hover_on(h, row, col, self->w) ? CTUI_LOOK_CTL_HOVER : 0;

  if (col < 0 || !ctui_drawn_chip(self, comp, row, col, glyph, flags, NULL,
                                  CTUI_DRAWN_PICTO_COLS, fg, bg)) {
    ctui_widget_puts_cut(self, comp, row, self->w - 1, text, 1, fg, bg);
  }
}

void ctui_wm_look_scrollbar(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                            int col, int rows, int total, int first,
                            unsigned char fg, unsigned char dim_fg,
                            unsigned char bg) {
  ctui_wm_look_scrollbar_span(self, comp, row, col, rows, total, rows, first,
                              fg, dim_fg, bg);
}

void ctui_wm_look_scrollbar_span(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                                 int row, int col, int rows, int total,
                                 int span, int first, unsigned char fg,
                                 unsigned char dim_fg, unsigned char bg) {
  int room = total - span;
  if (rows <= 0 || span <= 0 || room <= 0) {
    return;
  }

  first = first < 0 ? 0 : first > room ? room : first;
  if (ctui_drawn_on()) {
    long long steps = rows * 4LL;
    long long at = first;

    if (room > steps) {
      at = (at * steps + room / 2) / room * room / steps;
    }

    CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_SCROLL,
                                 .value = (int)at,
                                 .max = total,
                                 .span = span};
    unsigned int id = ctui_drawn_id(&control, ctui_drawn_look(), 1, rows);

    if (id) {
      ctui_drawn_put(self, comp, row, col, id, 1, rows, bg);
      return;
    }
  }

  int at;
  int len;
  ctui_scrollbar_thumb(rows, total, span, first, &at, &len);

  for (int i = 0; i < rows; i++) {
    int thumb = i >= at && i < at + len;
    ctui_widget_puts_cut(self, comp, row + i, col,
                         thumb ? "\xe2\x94\x83" : "\xe2\x94\x82", 1,
                         thumb ? fg : dim_fg, bg); /* ┃ │ */
  }
}

int ctui_wm_look_puts_cut(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                          int col, const char *text, int width,
                          unsigned char fg, unsigned char bg,
                          const unsigned char *rgb) {
  if (!rgb) {
    return ctui_widget_puts_cut(self, comp, row, col, text, width, fg, bg);
  }

  CTUI_CELL pen = {.color_mode = CTUI_COLOR_MODE_RGB_FG,
                   .fg_r = rgb[0],
                   .fg_g = rgb[1],
                   .fg_b = rgb[2],
                   .bg = bg};
  return ctui_widget_puts_cut_cell(self, comp, row, col, text, width, &pen);
}
