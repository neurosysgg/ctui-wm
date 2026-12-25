#include "widgets/frame.h"

#include <stdlib.h>

CTUI_WIDGET *ctui_wm_frame_wrap(CTUI_WIDGET *content,
                                const unsigned char rgb[3], int rounded,
                                unsigned char bg) {
  CTUI_WM_FRAME *frame = calloc(1, sizeof(*frame));
  frame->content = content;
  frame->bg = bg;
  /* text tier: plain bg cells (a block of color would be a thick bar) */
  frame->border = ctui_border_make(bg);
  frame->border.stroke_r = frame->border.accent_r = rgb[0];
  frame->border.stroke_g = frame->border.accent_g = rgb[1];
  frame->border.stroke_b = frame->border.accent_b = rgb[2];
  frame->border.rounded = rounded;
  frame->border_widget =
      ctui_widget_make(0, 0, 0, 0, &frame->border, ctui_border_render, NULL);
  /* only dispatched once kitty's tier is the negotiated one */
  ctui_widget_set_gfx_renderer(&frame->border_widget, CTUI_GFX_KITTY,
                               ctui_border_kitty_gfx_render);
  CTUI_WIDGET *widget = malloc(sizeof(*widget));

  *widget = ctui_widget_make(0, 0, 0, 0, frame, ctui_wm_frame_render,
                             ctui_wm_frame_layout);
  return widget;
}

void ctui_wm_frame_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_FRAME *frame = self->widget_data;
  CTUI_WIDGET *widget = &frame->border_widget;

  widget->x = self->x;
  widget->y = self->y;
  widget->w = self->w;
  widget->h = self->h;
  widget->parent = self;
  ctui_widget_init(widget, comp);

  if (ctui_util_inset(frame->content, self, CTUI_WM_FRAME_MARGIN) != 0) {
    /* too small for a frame: the content gets the whole box */
    frame->content->x = self->x;
    frame->content->y = self->y;
    frame->content->w = self->w;
    frame->content->h = self->h;
  }

  frame->content->parent = self;
  ctui_widget_init(frame->content, comp);
}

void ctui_wm_frame_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_FRAME *frame = self->widget_data;
  for (int row = 0; row < self->h; row++) {
    for (int col = 0; col < self->w; col++) {
      ctui_widget_putc(self, comp, row, col, ' ', CTUI_COLOR_DEFAULT,
                       frame->bg);
    }
  }

  /* the look's window: raised, flush with the cells' edges, the face
   * inside (the window's own background, which kitty shows only past the
   * cells, is the look's dark: one more px of the outer edge there) */
  const CTUI_LOOK *look = ctui_drawn_look();
  CTUI_LOOK_CONTROL edge = {
      .kind = CTUI_LOOK_CTL_BOX,
      .box = CTUI_LOOK_BOX_OUTSET,
      .sides = 0xf,
      .span = self->w,
      .place = CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_BOTTOM | CTUI_LOOK_BOX_FLUSH |
               CTUI_LOOK_BOX_FLUSH_X | CTUI_LOOK_BOX_THICK};

  if (look) {
    const unsigned char *face = look->color[CTUI_LOOK_FACE];
    edge.fill = CTUI_LOOK_CTL_TINT | (uint32_t)face[0] << 16 |
                (uint32_t)face[1] << 8 | face[2];
  }

  ctui_drawn_under_begin(&frame->under);
  int drawn = frame->drawn && frame->content->w < self->w &&
              ctui_drawn_under_z(&frame->under, self, 0, 0, &edge, self->w,
                                 self->h, CTUI_DRAWN_UNDER_Z - 1);

  ctui_drawn_under_end(&frame->under);
  if (!drawn && frame->content->w < self->w) {
    ctui_widget_dispatch_render(&frame->border_widget, comp);
  }

  ctui_widget_dispatch_render(frame->content, comp);
}
