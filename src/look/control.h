#ifndef CTUI_WM_CONTROL_H
#define CTUI_WM_CONTROL_H

#include "look/look.h"
#include "look/picto.h"

#include <stdint.h>

/* The drawn controls: each a pure function of its state, a box in device
 * pixels and a look -- no stored art (gui_overhaul.md). The widgets draw
 * them over the cells their glyphs took (widgets/drawn.h caches the
 * images); horizontal ones read left to right. */

typedef enum {
  CTUI_WM_CTL_SLIDER, /* a thumb on a groove at value of max, accent up to
                       * it (volume, brightness) */
  CTUI_WM_CTL_LEVEL,  /* value of max as a fill in a sunken field, in the
                       * look's chunks (battery, a progress bar) */
  CTUI_WM_CTL_SIGNAL, /* max bars rising left to right, value of them lit */
  CTUI_WM_CTL_CHECK,  /* a sunken square, ticked when CHECKED */
  CTUI_WM_CTL_TOGGLE, /* a groove with the thumb at the left, at the right
                       * (on the accent) when CHECKED */
  CTUI_WM_CTL_BUTTON, /* raised, sunken while PRESSED, its glyph (or its
                       * pictogram: the start button's logo) inside; with
                       * a pictogram and max > 0 a toolbar's: the
                       * pictogram in its top value of max, the rest left
                       * for a label (text over it), the pictogram's
                       * accent in the tint if one is given */
  CTUI_WM_CTL_CHIP,   /* the glyph alone: raised on HOVER, sunken while
                       * PRESSED (a 95 toolbar button) */
  CTUI_WM_CTL_SCROLL, /* a scrollbar, vertical when taller than wide:
                       * value = the first shown of max, span = how many
                       * show */
  CTUI_WM_CTL_PICTO,  /* a pictogram (picto.h) with its state in value of
                       * max; OFF greys it (a muted speaker is crossed) */
  CTUI_WM_CTL_RADIO,  /* a sunken round field, a dot in it when CHECKED */
  CTUI_WM_CTL_FIELD,  /* a sunken text field; with a glyph a button at its
                       * right end holds it (a drop-down's ▾) */
  CTUI_WM_CTL_FRAME,  /* an etched outline (95's group box; a flat look's
                       * a 1 px line), clear inside: a page's bordered
                       * badge or tag */
  CTUI_WM_CTL_PANEL,  /* a status bar's panel: a 1 px sunken edge, the
                       * face inside (text over it) */
  CTUI_WM_CTL_BOX,    /* a row of a page's frame (markup.h's: a bordered
                       * box, a table, a code block, a rule, a message
                       * box's icon) as box, sides and place say; span =
                       * the cells it is wide (where their middles are);
                       * the tint inks a flat style (solid, double,
                       * dashed, dotted: else the shadow) or an icon's
                       * accent */
  CTUI_WM_CTL_KINDS,
} CTUI_WM_CTL_KIND;

typedef enum {
  CTUI_WM_CTL_OFF = 1,     /* muted, disabled: marks in the disabled role */
  CTUI_WM_CTL_HOVER = 2,   /* the pointer is over it */
  CTUI_WM_CTL_PRESSED = 4, /* held down */
  CTUI_WM_CTL_CHECKED = 8, /* a check or toggle that is on */
  /* a check box or radio button with the keys' focus and no label to
   * carry it: 95's dotted rectangle round it; a button's inside its
   * bevel */
  CTUI_WM_CTL_FOCUSED = 16,
} CTUI_WM_CTL_FLAG;

typedef enum {
  CTUI_WM_GLYPH_NONE,
  CTUI_WM_GLYPH_CLOSE,   /* ✕ */
  CTUI_WM_GLYPH_EJECT,   /* ⏏ */
  CTUI_WM_GLYPH_PLAY,    /* ▶ */
  CTUI_WM_GLYPH_PAUSE,   /* ⏸ */
  CTUI_WM_GLYPH_PREV,    /* ⏮ */
  CTUI_WM_GLYPH_NEXT,    /* ⏭ */
  CTUI_WM_GLYPH_STOP,    /* ⏹ */
  CTUI_WM_GLYPH_REFRESH, /* ↻ */
  CTUI_WM_GLYPH_BUSY,    /* … */
  CTUI_WM_GLYPH_BACK,    /* ◀ (forward is PLAY's ▶) */
  CTUI_WM_GLYPH_DOWN,    /* ▾ */
  CTUI_WM_GLYPHS,
} CTUI_WM_GLYPH;

typedef struct {
  CTUI_WM_CTL_KIND kind;
  int value, max, span;
  unsigned flags; /* CTUI_WM_CTL_FLAG */
  CTUI_WM_GLYPH glyph;
  CTUI_WM_PICTO picto; /* CTUI_WM_CTL_PICTO's */
  /* a pictogram's own colour for its accent part, as 0xRRGGBB with
   * CTUI_WM_CTL_TINT set (a smart light's); 0 = the look's accent */
  uint32_t tint;
  /* painted where the control leaves the box clear, as 0xRRGGBB with
   * CTUI_WM_CTL_TINT set (the paper of a page it sits in: an image under
   * text covers the cells' background); 0 = left clear, or the look's
   * panel */
  uint32_t under;
  /* CTUI_WM_CTL_BOX's: its CTUI_WM_BOX_STYLE, the sides drawn (1 <<
   * top, right, bottom, left: CSS's order) and its place
   * (CTUI_WM_BOX_TOP, ...) */
  uint8_t box, sides, place;
  /* CTUI_WM_CTL_BOX's: painted inside its edges (a page's background),
   * as 0xRRGGBB with CTUI_WM_CTL_TINT set; 0 = what under paints */
  uint32_t fill;
  /* CTUI_WM_CTL_BOX's top row: its edge left open over gap_cols cells
   * from cell gap (a group box's heading, a window's title on it) */
  uint16_t gap, gap_cols;
} CTUI_WM_CONTROL;

#define CTUI_WM_CTL_TINT 0x1000000u

/* a CTUI_WM_CTL_BOX's box: CSS's border styles, then a code block's
 * field and a message box's icons (the numbers markup.h's frames have) */
typedef enum {
  CTUI_WM_BOX_SOLID = 1,
  CTUI_WM_BOX_DOUBLE,
  CTUI_WM_BOX_DASHED,
  CTUI_WM_BOX_DOTTED,
  CTUI_WM_BOX_GROOVE, /* 95's etched edge (a rule: shadow over highlight) */
  CTUI_WM_BOX_RIDGE,
  CTUI_WM_BOX_INSET,  /* sunken */
  CTUI_WM_BOX_OUTSET, /* raised */
  CTUI_WM_BOX_FIELD,  /* sunken 2 px, the groove inside (a text field) */
  CTUI_WM_BOX_INFO,   /* the pictogram alone over the box (2 rows high
                       * when place has only TOP or only BOTTOM) */
  CTUI_WM_BOX_WARNING,
  CTUI_WM_BOX_ERROR,
  CTUI_WM_BOXES,
} CTUI_WM_BOX_STYLE;

/* a CTUI_WM_CTL_BOX's place */
enum {
  CTUI_WM_BOX_TOP = 1,      /* the frame's first row: its top edge here */
  CTUI_WM_BOX_BOTTOM = 2,   /* its last row (both: a one-row frame) */
  CTUI_WM_BOX_FLUSH = 4,    /* top / bottom edges along the cells' outer
                             * side; else through the middle of the first /
                             * last row (where box drawing runs) */
  CTUI_WM_BOX_THICK = 8,    /* 2 px edges (else 1) */
  CTUI_WM_BOX_FLUSH_X = 16, /* the same for the left / right edges and the
                             * first / last column */
};

/* a CTUI_WM_CTL_BOX's place: FLUSH for the top edge alone, the bottom
 * one through the middle (a one-row frame; more rows say it per row) */
#define CTUI_WM_BOX_FLUSH_TOP 32
/* FLUSH_X for one side alone (a box bordered on the other only: its
 * background to the cells' outer side where there's no border) */
#define CTUI_WM_BOX_FLUSH_LEFT 64
#define CTUI_WM_BOX_FLUSH_RIGHT 128

/* rewrites c's numbers to the pixels they land on in a w x h box (a
 * slider's value = its thumb's x, max = the thumb's travel, ...), so
 * every state that looks the same is the same; painting the snapped
 * control gives the same pixels. Out-of-range numbers are clamped. */
void ctui_wm_control_snap(CTUI_WM_CONTROL *c, const CTUI_WM_LOOK *l, int w,
                          int h);

/* the cache key of c drawn w x h in l: equal for any two states that
 * snap alike */
uint64_t ctui_wm_control_key(const CTUI_WM_CONTROL *c, const CTUI_WM_LOOK *l,
                             int w, int h);

/* paints c into rgba (w x h, cleared first: what the control doesn't
 * cover stays transparent, or the face with the look's panel) */
void ctui_wm_control_paint(const CTUI_WM_CONTROL *c, const CTUI_WM_LOOK *l,
                           unsigned char *rgba, int w, int h);

#endif
