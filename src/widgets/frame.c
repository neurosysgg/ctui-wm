#include "widgets/frame.h"

#include <stdlib.h>

CTUI_WIDGET *ctui_wm_frame_wrap(CTUI_WIDGET *content,
                                const unsigned char rgb[3], int rounded,
                                unsigned char bg) {
  CTUI_WM_FRAME *f = calloc(1, sizeof(*f));
  f->content = content;
  f->bg = bg;
  /* text tier: plain bg cells (a block of color would be a thick bar) */
  f->border = ctui_border_make(bg);
  f->border.stroke_r = f->border.accent_r = rgb[0];
  f->border.stroke_g = f->border.accent_g = rgb[1];
  f->border.stroke_b = f->border.accent_b = rgb[2];
  f->border.rounded = rounded;
  f->border_widget =
      ctui_widget_make(0, 0, 0, 0, &f->border, ctui_border_render, NULL);
  /* only dispatched once kitty's tier is the negotiated one */
  ctui_widget_set_gfx_renderer(&f->border_widget, CTUI_GFX_KITTY,
                               ctui_border_kitty_gfx_render);
  CTUI_WIDGET *w = malloc(sizeof(*w));
  *w = ctui_widget_make(0, 0, 0, 0, f, ctui_wm_frame_render,
                        ctui_wm_frame_layout);
  return w;
}

void ctui_wm_frame_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_FRAME *f = self->widget_data;
  CTUI_WIDGET *b = &f->border_widget;
  b->x = self->x;
  b->y = self->y;
  b->w = self->w;
  b->h = self->h;
  b->parent = self;
  ctui_widget_init(b, comp);
  if (ctui_util_inset(f->content, self, CTUI_WM_FRAME_MARGIN) != 0) {
    /* too small for a frame: the content gets the whole box */
    f->content->x = self->x;
    f->content->y = self->y;
    f->content->w = self->w;
    f->content->h = self->h;
  }
  f->content->parent = self;
  ctui_widget_init(f->content, comp);
}

void ctui_wm_frame_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_FRAME *f = self->widget_data;
  for (int row = 0; row < self->h; row++) {
    for (int col = 0; col < self->w; col++) {
      ctui_widget_putc(self, comp, row, col, ' ', CTUI_COLOR_DEFAULT, f->bg);
    }
  }
  /* the look's window: raised, flush with the cells' edges, the face
   * inside (the window's own background, which kitty shows only past the
   * cells, is the look's dark: one more px of the outer edge there) */
  const CTUI_LOOK *l = ctui_drawn_look();
  CTUI_LOOK_CONTROL edge = {
      .kind = CTUI_LOOK_CTL_BOX,
      .box = CTUI_LOOK_BOX_OUTSET,
      .sides = 0xf,
      .span = self->w,
      .place = CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_BOTTOM | CTUI_LOOK_BOX_FLUSH |
               CTUI_LOOK_BOX_FLUSH_X | CTUI_LOOK_BOX_THICK};
  if (l) {
    const unsigned char *face = l->color[CTUI_LOOK_FACE];
    edge.fill = CTUI_LOOK_CTL_TINT | (uint32_t)face[0] << 16 |
                (uint32_t)face[1] << 8 | face[2];
  }
  ctui_drawn_under_begin(&f->under);
  int drawn = f->drawn && f->content->w < self->w &&
              ctui_drawn_under_z(&f->under, self, 0, 0, &edge, self->w, self->h,
                                 CTUI_DRAWN_UNDER_Z - 1);
  ctui_drawn_under_end(&f->under);
  if (!drawn && f->content->w < self->w) {
    ctui_widget_dispatch_render(&f->border_widget, comp);
  }
  ctui_widget_dispatch_render(f->content, comp);
}
