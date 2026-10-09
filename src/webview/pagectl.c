/* access, unlink, mkdir are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "webview/pagectl.h"

#include "base/config.h"
#include "look/filter.h"
#include "look/icon.h"
#include "look/png.h"

#include "ctui.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

CTUI_LOOK_CONTROL ctui_wm_pagectl_control(int ctl, uint32_t paper) {
  CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_BUTTON,
                         .under = CTUI_LOOK_CTL_TINT | (paper & 0xffffffu)};
  switch (ctl & CTUI_WM_MARKUP_CTL_KIND) {
  case CTUI_WM_MARKUP_CTL_FIELD:
    c.kind = CTUI_LOOK_CTL_FIELD;
    break;
  case CTUI_WM_MARKUP_CTL_SELECT:
    c.kind = CTUI_LOOK_CTL_FIELD;
    c.glyph = CTUI_LOOK_GLYPH_DOWN;
    break;
  case CTUI_WM_MARKUP_CTL_CHECK:
    c.kind = CTUI_LOOK_CTL_CHECK;
    break;
  case CTUI_WM_MARKUP_CTL_RADIO:
    c.kind = CTUI_LOOK_CTL_RADIO;
    break;
  case CTUI_WM_MARKUP_CTL_CHIP:
    c.kind = CTUI_LOOK_CTL_FRAME;
    break;
  default:
    break;
  }
  c.flags = ((ctl & CTUI_WM_MARKUP_CTL_ON) ? CTUI_LOOK_CTL_CHECKED : 0) |
            ((ctl & CTUI_WM_MARKUP_CTL_OFF) ? CTUI_LOOK_CTL_OFF : 0) |
            ((ctl & CTUI_WM_MARKUP_CTL_SEL) ? CTUI_LOOK_CTL_FOCUSED : 0);
  return c;
}

CTUI_LOOK_CONTROL ctui_wm_pagectl_focus(uint32_t ink, uint32_t ground) {
  ground |= CTUI_LOOK_CTL_TINT;
  return (CTUI_LOOK_CONTROL){.kind = CTUI_LOOK_CTL_BOX,
                             .box = CTUI_LOOK_BOX_DOTTED,
                             .sides = 0xf,
                             .place = CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_BOTTOM |
                                      CTUI_LOOK_BOX_FLUSH |
                                      CTUI_LOOK_BOX_FLUSH_X,
                             .tint = ink & CTUI_LOOK_CTL_TINT ? ink : 0,
                             .under = ground,
                             .fill = ground};
}

_Static_assert((int)CTUI_LOOK_BOX_FIELD == (int)CTUI_WM_MARKUP_FRAME_FIELD &&
                   (int)CTUI_LOOK_BOX_ERROR ==
                       (int)CTUI_WM_MARKUP_FRAME_ERROR &&
                   (int)CTUI_LOOK_BOX_OUTSET == (int)CTUI_WM_CSS_BORDER_OUTSET,
               "a frame's style is its box");

/* the message boxes' icons: information blue, an error red */
#define INFO_BLUE 0x2058d0u
#define ERROR_RED 0xc82020u
/* a picture not there: its icon's hill */
#define HILL_GREEN 0x208020u

CTUI_LOOK_CONTROL ctui_wm_pagectl_frame(const CTUI_WM_MARKUP_FRAME *f, int line,
                                        uint32_t paper, uint32_t ink,
                                        uint32_t fill) {
  int top = line == f->first, bottom = line == f->last;
  int ft = f->flush & (CTUI_WM_MARKUP_FLUSH_ROWS | CTUI_WM_MARKUP_FLUSH_TOP);
  int fb = f->flush & (CTUI_WM_MARKUP_FLUSH_ROWS | CTUI_WM_MARKUP_FLUSH_BOTTOM);
  /* its edge rows along their outer side or through the middle, each by
   * its own (padding in the top edge's row, none in the bottom one's) */
  int flush = top && bottom ? ft && fb : top ? ft : bottom ? fb : 0;
  CTUI_LOOK_CONTROL c = {
      .kind = CTUI_LOOK_CTL_BOX,
      .span = f->cols,
      .box = f->style,
      .sides = f->sides,
      .place =
          (uint8_t)((top ? CTUI_LOOK_BOX_TOP : 0) |
                    (bottom ? CTUI_LOOK_BOX_BOTTOM : 0) |
                    (flush ? CTUI_LOOK_BOX_FLUSH : 0) |
                    (top && bottom && ft && !fb ? CTUI_LOOK_BOX_FLUSH_TOP : 0) |
                    (f->flush & CTUI_WM_MARKUP_FLUSH_COLS
                         ? CTUI_LOOK_BOX_FLUSH_X
                         : 0) |
                    (f->flush & CTUI_WM_MARKUP_FLUSH_LEFT
                         ? CTUI_LOOK_BOX_FLUSH_LEFT
                         : 0) |
                    (f->flush & CTUI_WM_MARKUP_FLUSH_RIGHT
                         ? CTUI_LOOK_BOX_FLUSH_RIGHT
                         : 0) |
                    (f->px >= 2 ? CTUI_LOOK_BOX_THICK : 0))};
  if (f->style >= CTUI_LOOK_BOX_INFO) {
    /* over the box it's in: clear around it */
    c.tint = f->style == CTUI_LOOK_BOX_ERROR  ? CTUI_LOOK_CTL_TINT | ERROR_RED
             : f->style == CTUI_LOOK_BOX_INFO ? CTUI_LOOK_CTL_TINT | INFO_BLUE
                                              : 0;
  } else {
    c.under = CTUI_LOOK_CTL_TINT | (paper & 0xffffffu);
    c.tint = ink & CTUI_LOOK_CTL_TINT ? ink : 0;
    c.fill = fill & CTUI_LOOK_CTL_TINT ? fill : 0;
  }
  return c;
}

/* a cell's foreground as CTUI_LOOK_CTL_TINT | 0xRRGGBB, 0 when it isn't
 * one in RGB */
static uint32_t fg_of(CTUI_CELL c) {
  return c.color_mode == CTUI_COLOR_MODE_RGB ||
                 c.color_mode == CTUI_COLOR_MODE_RGB_FG
             ? CTUI_LOOK_CTL_TINT | (uint32_t)c.fg_r << 16 |
                   (uint32_t)c.fg_g << 8 | c.fg_b
             : 0;
}

/* over (0xRRGGBB) a share of 256 over under */
static uint32_t mix(uint32_t over, int share, uint32_t under) {
  uint32_t out = 0;
  for (int s = 0; s < 24; s += 8) {
    int a = (int)(over >> s & 0xff), b = (int)(under >> s & 0xff);
    out |= (uint32_t)((a * share + b * (256 - share)) >> 8) << s;
  }
  return out;
}

/* --- pictures --- */

/* the picture files made, oldest first: past PICS_KEPT of them or
 * PICS_BYTES in all (they're in the runtime dir's tmpfs, a big one ~4
 * bytes a pixel: icons.h) the oldest go (kitty has read them; one asked
 * for again is made again) */
#define PICS_KEPT CTUI_WM_PAGECTL_PICS_KEPT
#define PICS_BYTES (64L << 20)

static void pics_note(CTUI_WM_PAGECTL_PICS *pf, const char *path) {
  struct stat st;
  long bytes = stat(path, &st) == 0 ? (long)st.st_size : 0;
  while (pf->n && (pf->n == PICS_KEPT || pf->total + bytes > PICS_BYTES)) {
    unlink(pf->files[0]);
    free(pf->files[0]);
    pf->total -= pf->bytes[0];
    memmove(pf->files, pf->files + 1, (size_t)(pf->n - 1) * sizeof *pf->files);
    memmove(pf->bytes, pf->bytes + 1, (size_t)(pf->n - 1) * sizeof *pf->bytes);
    pf->n--;
  }
  char *p = strdup(path);
  if (p) {
    pf->bytes[pf->n] = bytes;
    pf->files[pf->n++] = p;
    pf->total += bytes;
  }
}

/* the picture files that couldn't be made, newest last: not tried again
 * on every draw, said once */
#define FAILS_KEPT CTUI_WM_PAGECTL_FAILS_KEPT

static int failed_before(const CTUI_WM_PAGECTL_PICS *pf, const char *path) {
  for (int i = 0; i < pf->nfails; i++) {
    if (!strcmp(pf->fails[i], path)) {
      return 1;
    }
  }
  return 0;
}

static void fail_note(CTUI_WM_PAGECTL_PICS *pf, const char *path) {
  if (pf->nfails == FAILS_KEPT) {
    free(pf->fails[0]);
    memmove(pf->fails, pf->fails + 1, (FAILS_KEPT - 1) * sizeof *pf->fails);
    pf->nfails--;
  }
  char *p = strdup(path);
  if (p) {
    pf->fails[pf->nfails++] = p;
  }
  snprintf(pf->failed, sizeof pf->failed, "%s", path);
}

const char *ctui_wm_pagectl_failed(const CTUI_WM_PAGECTL_PICS *pf) {
  return pf->failed[0] ? pf->failed : NULL;
}

void ctui_wm_pagectl_pictures_clear(CTUI_WM_PAGECTL_PICS *pf) {
  for (int i = 0; i < pf->n; i++) {
    unlink(pf->files[i]);
    free(pf->files[i]);
  }
  pf->n = 0;
  pf->total = 0;
  for (int i = 0; i < pf->nfails; i++) {
    free(pf->fails[i]);
  }
  pf->nfails = 0;
  pf->failed[0] = 0;
}

/* rgba (w x h) into out (pw x ph) as CSS's object-fit says: stretched,
 * all of it with room round it (contain, scale-down: never bigger), or
 * cut to fill it (cover, none); through the web filter either way */
static int fitted(const unsigned char *rgba, int w, int h, int fit, int pw,
                  int ph, unsigned char *out) {
  if (fit == CTUI_WM_CSS_FIT_FILL || w <= 0 || h <= 0) {
    ctui_look_filter_web(rgba, w, h, out, pw, ph);
    return 0;
  }
  if (fit == CTUI_WM_CSS_FIT_COVER || fit == CTUI_WM_CSS_FIT_NONE) {
    /* the middle of it in the box's shape */
    int cw = w, ch = h;
    if ((long long)w * ph > (long long)h * pw) {
      cw = (int)((long long)h * pw / ph);
    } else {
      ch = (int)((long long)w * ph / pw);
    }
    cw = cw < 1 ? 1 : cw;
    ch = ch < 1 ? 1 : ch;
    unsigned char *cut = malloc((size_t)cw * (size_t)ch * 4);
    if (!cut) {
      return -1;
    }
    int x0 = (w - cw) / 2, y0 = (h - ch) / 2;
    for (int y = 0; y < ch; y++) {
      memcpy(cut + (size_t)y * (size_t)cw * 4,
             rgba + ((size_t)(y0 + y) * (size_t)w + (size_t)x0) * 4,
             (size_t)cw * 4);
    }
    ctui_look_filter_web(cut, cw, ch, out, pw, ph);
    free(cut);
    return 0;
  }
  /* contain: as big as the box allows, its shape kept, in its middle */
  int fw = pw, fh = (int)((long long)h * pw / w);
  if (fh > ph) {
    fh = ph;
    fw = (int)((long long)w * ph / h);
  }
  if (fit == CTUI_WM_CSS_FIT_SCALE_DOWN && w <= fw && h <= fh) {
    fw = w;
    fh = h;
  }
  fw = fw < 1 ? 1 : fw;
  fh = fh < 1 ? 1 : fh;
  unsigned char *small = malloc((size_t)fw * (size_t)fh * 4);
  if (!small) {
    return -1;
  }
  ctui_look_filter_web(rgba, w, h, small, fw, fh);
  memset(out, 0, (size_t)pw * (size_t)ph * 4);
  int x0 = (pw - fw) / 2, y0 = (ph - fh) / 2;
  for (int y = 0; y < fh; y++) {
    memcpy(out + ((size_t)(y0 + y) * (size_t)pw + (size_t)x0) * 4,
           small + (size_t)y * (size_t)fw * 4, (size_t)fw * 4);
  }
  free(small);
  return 0;
}

/* frame (0: the picture) of rgba as a file at the cells' pixels pw x ph,
 * fitted as fit says, its path into path: 0, -1 */
static int picture_file(CTUI_WM_PAGECTL_PICS *pf, const unsigned char *rgba,
                        int w, int h, uint64_t key, int frame, int fit, long pw,
                        long ph, char *path, size_t cap) {
  if (frame) {
    snprintf(path, cap, "%s/pic-%016" PRIx64 "-%ldx%ld-%d.png",
             ctui_wm_runtime_dir(), key, pw, ph, frame);
  } else {
    snprintf(path, cap, "%s/pic-%016" PRIx64 "-%ldx%ld.png",
             ctui_wm_runtime_dir(), key, pw, ph);
  }
  if (access(path, R_OK) == 0) {
    return 0;
  }
  if (failed_before(pf, path)) {
    return -1;
  }
  mkdir(ctui_wm_runtime_dir(), 0700);
  unsigned char *out = malloc((size_t)pw * (size_t)ph * 4);
  int rc = out ? fitted(rgba, w, h, fit, (int)pw, (int)ph, out) : -1;
  rc = rc ? rc : ctui_look_png_write(path, out, (int)pw, (int)ph);
  free(out);
  if (rc != 0) {
    ctui_logf(E_WRN,
              "[CTUI_WM:PAGECTL] - can't make %s (%dx%d px at %ldx%ld)\n", path,
              w, h, pw, ph);
    fail_note(pf, path);
    return -1;
  }
  pics_note(pf, path);
  return 0;
}

unsigned ctui_wm_pagectl_animation(CTUI_WM_PAGECTL_PICS *pf,
                                   const unsigned char *rgba, int w, int h,
                                   int gap0, const CTUI_WM_IMAGE_FRAME *more,
                                   int nmore, int fit, uint64_t key, int cols,
                                   int rows) {
  /* each fit its own files */
  key ^= (uint64_t)fit * 0x9e3779b97f4a7c15ULL;
  pf->failed[0] = 0;
  int cw, ch;
  if (!rgba || !ctui_drawn_on() || ctui_drawn_cell_px(&cw, &ch) != 0 ||
      cols < 1 || rows < 1) {
    return 0;
  }
  long pw = (long)cols * cw, ph = (long)rows * ch;
  if (pw > 8192 || ph > 8192) {
    return 0;
  }
  char path[4096];
  if (picture_file(pf, rgba, w, h, key, 0, fit, pw, ph, path, sizeof path) !=
      0) {
    return 0;
  }
  int placed;
  unsigned id = ctui_icon_id_placed(path, cols, rows, &placed);
  if (!id || !placed || nmore < 1) {
    return id;
  }
  /* kitty plays the frames itself: each sent once with the placement */
  int sent = 0;
  for (int i = 0; i < nmore; i++) {
    if (picture_file(pf, more[i].rgba, w, h, key, i + 1, fit, pw, ph, path,
                     sizeof path) != 0) {
      break;
    }
    ctui_gfx_kitty_frame_file(id, path, more[i].gap_ms);
    sent++;
  }
  if (sent) {
    ctui_gfx_kitty_animate(id, gap0);
  }
  return id;
}

unsigned ctui_wm_pagectl_picture(CTUI_WM_PAGECTL_PICS *pf,
                                 const unsigned char *rgba, int w, int h,
                                 uint64_t key, int cols, int rows) {
  return ctui_wm_pagectl_animation(pf, rgba, w, h, 0, NULL, 0,
                                   CTUI_WM_CSS_FIT_FILL, key, cols, rows);
}

void ctui_wm_pagectl_panels(const CTUI_WM_MARKUP_VIEW *v, uint32_t paper,
                            uint32_t *out) {
  const CTUI_LOOK *l = ctui_drawn_look();
  for (int i = 0; i < CTUI_WM_CSS_PANELS; i++) {
    out[i] = 0;
  }
  if (!l) {
    return;
  }
  paper &= 0xffffffu;
  const unsigned char *fc = l->color[CTUI_LOOK_FACE];
  uint32_t face = (uint32_t)fc[0] << 16 | (uint32_t)fc[1] << 8 | fc[2];
  out[CTUI_WM_CSS_PANEL_PAPER] = CTUI_LOOK_CTL_TINT | paper;
  out[CTUI_WM_CSS_PANEL_LIGHT] = CTUI_LOOK_CTL_TINT | mix(face, 128, paper);
  out[CTUI_WM_CSS_PANEL_FACE] = CTUI_LOOK_CTL_TINT | face;
  for (int h = CTUI_WM_CSS_HUE_RED; h <= CTUI_WM_CSS_HUE_MAGENTA; h++) {
    /* a hue's pale tint: the theme's colour for it, faint on the paper */
    uint32_t ink =
        fg_of(ctui_wm_markup_view_cell(v, ctui_wm_markup_hue_role(h)));
    out[CTUI_WM_CSS_PANEL_RED + h - CTUI_WM_CSS_HUE_RED] =
        ink ? CTUI_LOOK_CTL_TINT | mix(ink & 0xffffffu, 56, paper) : 0;
  }
}

/* the frames shown: a row each, nested ones over those they're in, all
 * under the controls */
static void frames_draw(const CTUI_WM_MARKUP_VIEW *v, const CTUI_WIDGET *self,
                        CTUI_DRAWN_UNDER *u, uint32_t paper) {
  int w = v->width < self->w ? v->width : self->w;
  /* flat lines in the ink the text tier's box drawing has, or the hue
   * the page gave them */
  uint32_t dim = fg_of(ctui_wm_markup_view_cell(v, CTUI_WM_MARKUP_DIM));
  /* the frames the next ones may be in, and what each has inside (its
   * fill, else what it is on): one inside a panel is on the panel */
  struct {
    const CTUI_WM_MARKUP_FRAME *f;
    uint32_t ground;
  } in[34];
  int nin = 0;
  for (int i = 0; i < v->lines.nframes; i++) {
    const CTUI_WM_MARKUP_FRAME *f = &v->lines.frames[i];
    if (f->first >= v->top + self->h) {
      break;
    }
    while (nin &&
           (in[nin - 1].f->last < f->first ||
            in[nin - 1].f->depth >= f->depth || in[nin - 1].f->col > f->col ||
            in[nin - 1].f->col + in[nin - 1].f->cols < f->col + f->cols)) {
      nin--;
    }
    uint32_t ground = nin ? in[nin - 1].ground : CTUI_LOOK_CTL_TINT | paper;
    uint32_t ink = f->ink ? fg_of(ctui_wm_markup_view_cell(
                                v, ctui_wm_markup_hue_role(f->ink)))
                          : dim;
    uint32_t fill = f->fill < CTUI_WM_CSS_PANELS ? v->panels[f->fill] : 0;
    if (nin < (int)(sizeof in / sizeof *in)) {
      in[nin].f = f;
      in[nin++].ground = fill ? fill : ground;
    }
    int cols = f->col + f->cols > w ? w - f->col : f->cols;
    CTUI_WM_MARKUP_FRAME pic;
    if (f->style == CTUI_WM_MARKUP_FRAME_IMAGE) {
      /* a picture over its cells (the view's), else a sunken box with
       * the broken picture's icon at its top left */
      if (ctui_wm_markup_view_picture(v, f)) {
        continue;
      }
      const CTUI_WM_MARKUP_IMAGE *im;
      int nim = v->doc ? ctui_wm_markup_images(v->doc, &im) : 0;
      int iframe = f->img >= 0 && f->img < nim && im[f->img].iframe;
      if (f->first >= v->top && f->cols >= CTUI_DRAWN_PICTO_COLS && !iframe) {
        CTUI_LOOK_CONTROL ic = {.kind = CTUI_LOOK_CTL_PICTO,
                                .picto = CTUI_LOOK_PICTO_IMAGE,
                                .tint = CTUI_LOOK_CTL_TINT | HILL_GREEN};
        ctui_drawn_under_z(u, self, f->first - v->top, f->col, &ic,
                           CTUI_DRAWN_PICTO_COLS, 1,
                           CTUI_DRAWN_UNDER_Z - 63 + f->depth);
      }
      pic = *f;
      pic.style = CTUI_LOOK_BOX_INSET;
      f = &pic;
    }
    for (int li = f->first > v->top ? f->first : v->top;
         li <= f->last && li < v->top + self->h && cols > 0; li++) {
      CTUI_LOOK_CONTROL c = ctui_wm_pagectl_frame(f, li, ground, ink, fill);
      ctui_drawn_under_z(u, self, li - v->top, f->col, &c, cols, 1,
                         CTUI_DRAWN_UNDER_Z - 64 + f->depth);
    }
  }
}

void ctui_wm_pagectl_draw(CTUI_WM_MARKUP_VIEW *v, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp, CTUI_DRAWN_UNDER *u,
                          uint32_t paper) {
  v->controls = ctui_drawn_on();
  ctui_wm_pagectl_panels(v, paper, v->panels);
  ctui_wm_markup_view_draw(v, self, comp);
  ctui_drawn_under_begin(u);
  if (v->controls) {
    frames_draw(v, self, u, paper);
  }
  for (int i = 0; v->controls && i < v->nctls; i++) {
    const CTUI_WM_MARKUP_VIEW_CTL *k = &v->ctls[i];
    CTUI_LOOK_CONTROL c =
        k->ctl == CTUI_WM_MARKUP_CTL_FOCUS
            ? ctui_wm_pagectl_focus(
                  k->ink, k->ground ? k->ground : CTUI_LOOK_CTL_TINT | paper)
            : ctui_wm_pagectl_control(k->ctl, paper);
    if (k->ctl == CTUI_WM_MARKUP_CTL_FOCUS) {
      c.span = k->cols;
    }
    ctui_drawn_under(u, self, k->row, k->col, &c, k->cols);
  }
  ctui_drawn_under_end(u);
}
