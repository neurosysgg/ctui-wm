#ifndef CTUI_WM_APP_PAGECTL_H
#define CTUI_WM_APP_PAGECTL_H

#include "base/plugin.h"
#include "look/drawn.h"
#include "markup/view.h"
#include "web/fetch.h"

#include "ctui.h"

#include <stdint.h>

/* A page's form controls drawn in the look (a markup view in ctui-web):
 * where controls are drawn (a look, in kitty) the view leaves their
 * edges blank and their text on the terminal's background, and each one
 * -- a button raised, a text field or a drop-down sunken, a check box, a
 * radio button, a bordered one-line box's frame (a badge, a tag: laid
 * out as a chip) -- is put under its text (widgets/drawn.h); elsewhere
 * the text as it is ("[ Go ]", ☐, three lines of box drawing). Where they
 * are drawn, so are the page's frames (markup.h): bordered boxes, tables
 * (raised round sunken cells), code blocks on a sunken field, rules
 * etched, alerts as message boxes with their icons, backgrounds as
 * panels (the look's face, a hue's tint), shadows raised, fieldsets as
 * group boxes. */

/* `view` drawn into self (as ctui_wm_markup_view_draw()), its controls under
 * their text through `under`, on paper (0xRRGGBB: the page's, around a check
 * box) */
void ctui_wm_pagectl_draw(CTUI_WM_MARKUP_VIEW *view, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp, CTUI_DRAWN_UNDER *under,
                          uint32_t paper);

/* the look's control for a view's (CMARKUP_CTL_* bits), on paper */
CTUI_LOOK_CONTROL ctui_wm_pagectl_control(int ctl, uint32_t paper);
/* the look's focus rectangle round a selected link's text in ink (95's
 * dotted one, at the cells' edges), on ground (CTUI_LOOK_CTL_TINT |
 * 0xRRGGBB: the paper, a panel) */
CTUI_LOOK_CONTROL ctui_wm_pagectl_focus(uint32_t ink, uint32_t ground);
/* the look's control for frame f's row on the layout's line (a box's
 * edges, a table's, a code block's field, an icon), on paper, a flat
 * line in ink (CTUI_LOOK_CTL_TINT | 0xRRGGBB; 0: the look's shadow), fill
 * inside (the same; 0: the paper) */
CTUI_LOOK_CONTROL ctui_wm_pagectl_frame(const CMARKUP_FRAME *frame, int line,
                                        uint32_t paper, uint32_t ink,
                                        uint32_t fill);
/* the picture files a program made ($XDG_RUNTIME_DIR/ctui-wm/pic-*.png,
 * oldest first, the oldest dropped past CTUI_WM_PAGECTL_PICS_KEPT or 64
 * MB) and those that couldn't be (not tried again); zeroed to start,
 * ctui_wm_pagectl_pictures_clear() at the end. With fx set, a big
 * picture's files are made on its work thread (fetch.h) while the box
 * is drawn without it; their result goes through
 * ctui_wm_pagectl_take(), and the next draw shows them */
#define CTUI_WM_PAGECTL_PICS_KEPT 256
#define CTUI_WM_PAGECTL_FAILS_KEPT 64
#define CTUI_WM_PAGECTL_MAKING 32
typedef struct {
  CTUI_WM_FETCH *fx; /* NULL: every file made at once, while drawing */
  /* the files being made (frame 0's path) and their jobs */
  char *making[CTUI_WM_PAGECTL_MAKING];
  unsigned making_job[CTUI_WM_PAGECTL_MAKING];
  int nmaking;
  /* the one that couldn't be made on the work thread, not said yet */
  char *unsaid;
  char *files[CTUI_WM_PAGECTL_PICS_KEPT];
  long bytes[CTUI_WM_PAGECTL_PICS_KEPT];
  int n;
  long total;
  char *fails[CTUI_WM_PAGECTL_FAILS_KEPT];
  int nfails;
  /* the one the last ctui_wm_pagectl_animation() failed on first */
  char failed[4096];
} CTUI_WM_PAGECTL_PICS;

/* a page's picture (rgba, w x h) as kitty's image id for a box cols x
 * rows cells big (a markup view's picture), drawn the way a 90s browser
 * showed it (look/filter.h: the web colours, dithered) at the cells'
 * pixels into a PNG named by key (the picture's: its URL's hash) and the
 * size, which kitty loads (made again when gone; kept in `pics`); 0 when
 * controls aren't drawn or the cell size isn't known, or while its file
 * is being made */
unsigned ctui_wm_pagectl_picture(CTUI_WM_PAGECTL_PICS *pics,
                                 const unsigned char *rgba, int w, int h,
                                 uint64_t key, int cols, int rows);
/* the same for an animation: rgba its first frame (shown gap0 ms), more
 * the nmore after it (w x h each); when it's placed, each frame's file
 * too (pic-KEY-WxH-N.png) as kitty's frames of it, which kitty plays.
 * fit: CSS's object-fit (CMARKUP_CSS_FIT_*; FILL stretches) */
unsigned ctui_wm_pagectl_animation(CTUI_WM_PAGECTL_PICS *pics,
                                   const unsigned char *rgba, int w, int h,
                                   int gap0, const CTUI_WM_IMAGE_FRAME *more,
                                   int nmore, int fit, uint64_t key, int cols,
                                   int rows);
/* the file the last ctui_wm_pagectl_animation() couldn't make, the
 * first time it couldn't (later calls skip it: 0 without trying), else
 * NULL: what a caller says once */
const char *ctui_wm_pagectl_failed(const CTUI_WM_PAGECTL_PICS *pics);
/* a fetch result: 1 if it was one of pf's files made (noted, or failed:
 * said by the next draw asking for it; the caller draws again) */
int ctui_wm_pagectl_take(CTUI_WM_PAGECTL_PICS *pics, CTUI_WM_FETCHED *fetched);
/* the picture files `pics` made removed (at exit), the failed ones
 * forgotten, those being made dropped */
void ctui_wm_pagectl_pictures_clear(CTUI_WM_PAGECTL_PICS *pics);

/* the colours a page's backgrounds are painted in, on paper, by their
 * CMARKUP_CSS_PANEL_* (out: CMARKUP_CSS_PANELS of them, CTUI_LOOK_CTL_TINT
 * | 0xRRGGBB, 0 none): the paper, the look's face and halfway to it, a
 * hue's colour (v's) faint on the paper; all 0 without a look */
void ctui_wm_pagectl_panels(const CTUI_WM_MARKUP_VIEW *view, uint32_t paper,
                            uint32_t *out);

#endif
