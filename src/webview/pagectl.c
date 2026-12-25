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
  CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_BUTTON,
                               .under =
                                   CTUI_LOOK_CTL_TINT | (paper & 0xffffffu)};
  switch (ctl & CMARKUP_CTL_KIND) {
  case CMARKUP_CTL_FIELD:
    control.kind = CTUI_LOOK_CTL_FIELD;
    break;
  case CMARKUP_CTL_SELECT:
    control.kind = CTUI_LOOK_CTL_FIELD;
    control.glyph = CTUI_LOOK_GLYPH_DOWN;
    break;
  case CMARKUP_CTL_CHECK:
    control.kind = CTUI_LOOK_CTL_CHECK;
    break;
  case CMARKUP_CTL_RADIO:
    control.kind = CTUI_LOOK_CTL_RADIO;
    break;
  case CMARKUP_CTL_CHIP:
    control.kind = CTUI_LOOK_CTL_FRAME;
    break;
  default:
    break;
  }

  control.flags = ((ctl & CMARKUP_CTL_ON) ? CTUI_LOOK_CTL_CHECKED : 0) |
                  ((ctl & CMARKUP_CTL_OFF) ? CTUI_LOOK_CTL_OFF : 0) |
                  ((ctl & CMARKUP_CTL_SEL) ? CTUI_LOOK_CTL_FOCUSED : 0);
  return control;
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

_Static_assert((int)CTUI_LOOK_BOX_FIELD == (int)CMARKUP_FRAME_FIELD &&
                   (int)CTUI_LOOK_BOX_ERROR == (int)CMARKUP_FRAME_ERROR &&
                   (int)CTUI_LOOK_BOX_OUTSET == (int)CMARKUP_CSS_BORDER_OUTSET,
               "a frame's style is its box");

/* the message boxes' icons: information blue, an error red */
#define INFO_BLUE 0x2058d0u
#define ERROR_RED 0xc82020u
/* a picture not there: its icon's hill */
#define HILL_GREEN 0x208020u

CTUI_LOOK_CONTROL ctui_wm_pagectl_frame(const CMARKUP_FRAME *frame, int line,
                                        uint32_t paper, uint32_t ink,
                                        uint32_t fill) {
  int top = line == frame->first;
  int bottom = line == frame->last;
  int flush_top = frame->flush & (CMARKUP_FLUSH_ROWS | CMARKUP_FLUSH_TOP);
  int flush_bottom = frame->flush & (CMARKUP_FLUSH_ROWS | CMARKUP_FLUSH_BOTTOM);
  /* its edge rows along their outer side or through the middle, each by
   * its own (padding in the top edge's row, none in the bottom one's) */
  int flush = top && bottom ? flush_top && flush_bottom
              : top         ? flush_top
              : bottom      ? flush_bottom
                            : 0;
  CTUI_LOOK_CONTROL control = {
      .kind = CTUI_LOOK_CTL_BOX,
      .span = frame->cols,
      .box = frame->style,
      .sides = frame->sides,
      .place =
          (uint8_t)((top ? CTUI_LOOK_BOX_TOP : 0) |
                    (bottom ? CTUI_LOOK_BOX_BOTTOM : 0) |
                    (flush ? CTUI_LOOK_BOX_FLUSH : 0) |
                    (top && bottom && flush_top && !flush_bottom
                         ? CTUI_LOOK_BOX_FLUSH_TOP
                         : 0) |
                    (frame->flush & CMARKUP_FLUSH_COLS ? CTUI_LOOK_BOX_FLUSH_X
                                                       : 0) |
                    (frame->flush & CMARKUP_FLUSH_LEFT
                         ? CTUI_LOOK_BOX_FLUSH_LEFT
                         : 0) |
                    (frame->flush & CMARKUP_FLUSH_RIGHT
                         ? CTUI_LOOK_BOX_FLUSH_RIGHT
                         : 0) |
                    (frame->px >= 2 ? CTUI_LOOK_BOX_THICK : 0))};

  if (frame->style >= CTUI_LOOK_BOX_INFO) {
    /* over the box it's in: clear around it */
    control.tint =
        frame->style == CTUI_LOOK_BOX_ERROR  ? CTUI_LOOK_CTL_TINT | ERROR_RED
        : frame->style == CTUI_LOOK_BOX_INFO ? CTUI_LOOK_CTL_TINT | INFO_BLUE
                                             : 0;
  }

  else {
    control.under = CTUI_LOOK_CTL_TINT | (paper & 0xffffffu);
    control.tint = ink & CTUI_LOOK_CTL_TINT ? ink : 0;
    control.fill = fill & CTUI_LOOK_CTL_TINT ? fill : 0;
  }

  return control;
}

/* a cell's foreground as CTUI_LOOK_CTL_TINT | 0xRRGGBB, 0 when it isn't
 * one in RGB */
static uint32_t fg_of(CTUI_CELL cell) {
  return cell.color_mode == CTUI_COLOR_MODE_RGB ||
                 cell.color_mode == CTUI_COLOR_MODE_RGB_FG
             ? CTUI_LOOK_CTL_TINT | (uint32_t)cell.fg_r << 16 |
                   (uint32_t)cell.fg_g << 8 | cell.fg_b
             : 0;
}

/* over (0xRRGGBB) a share of 256 over under */
static uint32_t mix(uint32_t over, int share, uint32_t under) {
  uint32_t out = 0;
  for (int sum = 0; sum < 24; sum += 8) {
    int a = (int)(over >> sum & 0xff);
    int b = (int)(under >> sum & 0xff);

    out |= (uint32_t)((a * share + b * (256 - share)) >> 8) << sum;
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

static void pics_note(CTUI_WM_PAGECTL_PICS *pics, const char *path) {
  struct stat file_info;
  long bytes = stat(path, &file_info) == 0 ? (long)file_info.st_size : 0;

  while (pics->n &&
         (pics->n == PICS_KEPT || pics->total + bytes > PICS_BYTES)) {
    unlink(pics->files[0]);
    free(pics->files[0]);
    pics->total -= pics->bytes[0];
    memmove(pics->files, pics->files + 1,
            (size_t)(pics->n - 1) * sizeof *pics->files);
    memmove(pics->bytes, pics->bytes + 1,
            (size_t)(pics->n - 1) * sizeof *pics->bytes);
    pics->n--;
  }

  char *copy = strdup(path);
  if (copy) {
    pics->bytes[pics->n] = bytes;
    pics->files[pics->n++] = copy;
    pics->total += bytes;
  }
}

/* the picture files that couldn't be made, newest last: not tried again
 * on every draw, said once */
#define FAILS_KEPT CTUI_WM_PAGECTL_FAILS_KEPT

static int failed_before(const CTUI_WM_PAGECTL_PICS *pics, const char *path) {
  for (int i = 0; i < pics->nfails; i++) {
    if (!strcmp(pics->fails[i], path)) {
      return 1;
    }
  }

  return 0;
}

static void fail_note(CTUI_WM_PAGECTL_PICS *pics, const char *path) {
  if (pics->nfails == FAILS_KEPT) {
    free(pics->fails[0]);
    memmove(pics->fails, pics->fails + 1,
            (FAILS_KEPT - 1) * sizeof *pics->fails);
    pics->nfails--;
  }

  char *copy = strdup(path);
  if (copy) {
    pics->fails[pics->nfails++] = copy;
  }

  snprintf(pics->failed, sizeof pics->failed, "%s", path);
}

const char *ctui_wm_pagectl_failed(const CTUI_WM_PAGECTL_PICS *pics) {
  return pics->failed[0] ? pics->failed : NULL;
}

void ctui_wm_pagectl_pictures_clear(CTUI_WM_PAGECTL_PICS *pics) {
  /* those being made: their files unlinked by their job's drop */
  for (int i = 0; i < pics->nmaking; i++) {
    ctui_wm_fetch_cancel(pics->fx, pics->making_job[i]);
    free(pics->making[i]);
  }

  pics->nmaking = 0;
  free(pics->unsaid);
  pics->unsaid = NULL;

  for (int i = 0; i < pics->n; i++) {
    unlink(pics->files[i]);
    free(pics->files[i]);
  }

  pics->n = 0;
  pics->total = 0;

  for (int i = 0; i < pics->nfails; i++) {
    free(pics->fails[i]);
  }

  pics->nfails = 0;
  pics->failed[0] = 0;
}

/* rgba (w x h) into out (`px_w` x `px_h`) as CSS's object-fit says: stretched,
 * all of it with room round it (contain, scale-down: never bigger), or
 * cut to fill it (cover, none); through the web filter either way */
static int fitted(const unsigned char *rgba, int w, int h, int fit, int px_w,
                  int px_h, unsigned char *out) {
  if (fit == CMARKUP_CSS_FIT_FILL || w <= 0 || h <= 0) {
    ctui_look_filter_web(rgba, w, h, out, px_w, px_h);
    return 0;
  }

  if (fit == CMARKUP_CSS_FIT_COVER || fit == CMARKUP_CSS_FIT_NONE) {
    /* the middle of it in the box's shape */
    int cell_w = w;
    int cell_h = h;

    if ((long long)w * px_h > (long long)h * px_w) {
      cell_w = (int)((long long)h * px_w / px_h);
    }

    else {
      cell_h = (int)((long long)w * px_h / px_w);
    }

    cell_w = cell_w < 1 ? 1 : cell_w;
    cell_h = cell_h < 1 ? 1 : cell_h;
    unsigned char *cut = malloc((size_t)cell_w * (size_t)cell_h * 4);

    if (!cut) {
      return -1;
    }

    int x0 = (w - cell_w) / 2;
    int y0 = (h - cell_h) / 2;

    for (int y = 0; y < cell_h; y++) {
      memcpy(cut + (size_t)y * (size_t)cell_w * 4,
             rgba + ((size_t)(y0 + y) * (size_t)w + (size_t)x0) * 4,
             (size_t)cell_w * 4);
    }

    ctui_look_filter_web(cut, cell_w, cell_h, out, px_w, px_h);
    free(cut);
    return 0;
  }

  /* contain: as big as the box allows, its shape kept, in its middle */
  int frame_w = px_w;
  int fit_h = (int)((long long)h * px_w / w);

  if (fit_h > px_h) {
    fit_h = px_h;
    frame_w = (int)((long long)w * px_h / h);
  }

  if (fit == CMARKUP_CSS_FIT_SCALE_DOWN && w <= frame_w && h <= fit_h) {
    frame_w = w;
    fit_h = h;
  }

  frame_w = frame_w < 1 ? 1 : frame_w;
  fit_h = fit_h < 1 ? 1 : fit_h;
  unsigned char *small = malloc((size_t)frame_w * (size_t)fit_h * 4);

  if (!small) {
    return -1;
  }

  ctui_look_filter_web(rgba, w, h, small, frame_w, fit_h);
  memset(out, 0, (size_t)px_w * (size_t)px_h * 4);
  int x0 = (px_w - frame_w) / 2;
  int y0 = (px_h - fit_h) / 2;

  for (int y = 0; y < fit_h; y++) {
    memcpy(out + ((size_t)(y0 + y) * (size_t)px_w + (size_t)x0) * 4,
           small + (size_t)y * (size_t)frame_w * 4, (size_t)frame_w * 4);
  }

  free(small);
  return 0;
}

/* frame (0: the picture)'s file at the cells' pixels `px_w` x `px_h` into
 * path */
static void picture_path(uint64_t key, int frame, long px_w, long px_h,
                         char *path, size_t cap) {
  if (frame) {
    snprintf(path, cap, "%s/pic-%016" PRIx64 "-%ldx%ld-%d.png",
             ctui_wm_runtime_dir(), key, px_w, px_h, frame);
  }

  else {
    snprintf(path, cap, "%s/pic-%016" PRIx64 "-%ldx%ld.png",
             ctui_wm_runtime_dir(), key, px_w, px_h);
  }
}

/* rgba fitted as fit says into the file path, at `px_w` x `px_h`: 0, -1 (any
 * thread: the filter and the PNG writer are reentrant) */
static int picture_make(const unsigned char *rgba, int w, int h, int fit,
                        long px_w, long px_h, const char *path) {
  unsigned char *out = malloc((size_t)px_w * (size_t)px_h * 4);
  int rc = out ? fitted(rgba, w, h, fit, (int)px_w, (int)px_h, out) : -1;

  rc = rc ? rc : ctui_look_png_write(path, out, (int)px_w, (int)px_h);
  free(out);
  return rc;
}

static void make_failed(CTUI_WM_PAGECTL_PICS *pics, const char *path, int w,
                        int h, long px_w, long px_h) {
  ctui_logf(E_WRN, "[CTUI_WM:PAGECTL] - can't make %s (%dx%d px at %ldx%ld)\n",
            path, w, h, px_w, px_h);
  fail_note(pics, path);
}

/* frame (0: the picture) of rgba as a file at the cells' pixels `px_w` x
 * `px_h`, fitted as fit says, its path into path: 0, -1 */
static int picture_file(CTUI_WM_PAGECTL_PICS *pics, const unsigned char *rgba,
                        int w, int h, uint64_t key, int frame, int fit,
                        long px_w, long px_h, char *path, size_t cap) {
  picture_path(key, frame, px_w, px_h, path, cap);
  if (access(path, R_OK) == 0) {
    return 0;
  }

  if (failed_before(pics, path)) {
    return -1;
  }

  mkdir(ctui_wm_runtime_dir(), 0700);
  if (picture_make(rgba, w, h, fit, px_w, px_h, path) != 0) {
    make_failed(pics, path, w, h, px_w, px_h);
    return -1;
  }

  pics_note(pics, path);
  return 0;
}

/* --- made on the work thread --- */

/* pictures this many pixels or fewer (the picture's and the box's) are
 * made at once (a ms or so), bigger ones on the work thread */
#define MAKE_AT_ONCE (128 * 128)

/* a picture's files being made: its frames copied (the page may drop
 * its own meanwhile), each one's path; made says how many were */
typedef struct {
  unsigned char **rgba;
  char **paths;
  int n, w, h, fit;
  long pw, ph;
  int made;
} MAKING;

static void making_free(void *arg) {
  MAKING *making = arg;
  for (int i = 0; i < making->n; i++) {
    free(making->rgba ? making->rgba[i] : NULL);
    if (making->paths && making->paths[i]) {
      /* a result never taken: its files with it (not noted anywhere) */
      if (i < making->made) {
        unlink(making->paths[i]);
      }

      free(making->paths[i]);
    }
  }

  free(making->rgba);
  free(making->paths);
  free(making);
}

static void making_run(void *arg) {
  MAKING *making = arg;
  while (making->made < making->n &&
         picture_make(making->rgba[making->made], making->w, making->h,
                      making->fit, making->pw, making->ph,
                      making->paths[making->made]) == 0) {
    free(making->rgba[making->made]);
    making->rgba[making->made++] = NULL;
  }
}

static int making_at(const CTUI_WM_PAGECTL_PICS *pics, const char *path) {
  for (int i = 0; i < pics->nmaking; i++) {
    if (!strcmp(pics->making[i], path)) {
      return i;
    }
  }

  return -1;
}

/* the picture's files (frame 0's path0, its frames') made on the work
 * thread: 1 if it took them, 0 to make them at once */
static int make_later(CTUI_WM_PAGECTL_PICS *pics, const unsigned char *rgba,
                      int w, int h, const CTUI_WM_IMAGE_FRAME *more, int nmore,
                      int fit, uint64_t key, long px_w, long px_h,
                      const char *path0) {
  if (!pics->fx || pics->nmaking == CTUI_WM_PAGECTL_MAKING ||
      (long)w * h + px_w * px_h <= MAKE_AT_ONCE) {
    return 0;
  }

  mkdir(ctui_wm_runtime_dir(), 0700);
  MAKING *making = calloc(1, sizeof *making);
  char *mine = strdup(path0);
  int count = 1 + (nmore > 0 ? nmore : 0);
  int ok = making && mine;

  if (ok) {
    *making = (MAKING){
        .n = count, .w = w, .h = h, .fit = fit, .pw = px_w, .ph = px_h};
    making->rgba = calloc((size_t)count, sizeof *making->rgba);
    making->paths = calloc((size_t)count, sizeof *making->paths);
    ok = making->rgba && making->paths;
  }

  size_t bytes = (size_t)w * (size_t)h * 4;
  for (int i = 0; ok && i < count; i++) {
    char path[4096];
    picture_path(key, i, px_w, px_h, path, sizeof path);
    making->paths[i] = strdup(path);
    making->rgba[i] = malloc(bytes);
    ok = making->paths[i] && making->rgba[i];

    if (ok) {
      memcpy(making->rgba[i], i ? more[i - 1].rgba : rgba, bytes);
    }
  }

  unsigned job =
      ok ? ctui_wm_fetch_work(pics->fx, making_run, making_free, making, NULL)
         : 0;
  if (!job) {
    if (making) {
      making_free(making);
    }

    free(mine);
    return 0;
  }

  pics->making[pics->nmaking] = mine;
  pics->making_job[pics->nmaking++] = job;
  return 1;
}

int ctui_wm_pagectl_take(CTUI_WM_PAGECTL_PICS *pics, CTUI_WM_FETCHED *fetched) {
  int i = 0;
  while (i < pics->nmaking && pics->making_job[i] != fetched->id) {
    i++;
  }

  if (!fetched->id || i == pics->nmaking || !fetched->work) {
    return 0;
  }

  MAKING *making = fetched->work;
  for (int k = 0; k < making->made; k++) {
    pics_note(pics, making->paths[k]);
  }

  if (making->made < making->n) {
    /* frame 0's failing says so; a later one's: the frames stop there */
    make_failed(pics, making->paths[making->made], making->w, making->h,
                making->pw, making->ph);
    if (!making->made) {
      free(pics->unsaid);
      pics->unsaid = strdup(making->paths[0]);
    }
  }

  making->made = 0; /* kept: noted now */
  free(pics->making[i]);
  pics->nmaking--;
  memmove(pics->making + i, pics->making + i + 1,
          (size_t)(pics->nmaking - i) * sizeof *pics->making);
  memmove(pics->making_job + i, pics->making_job + i + 1,
          (size_t)(pics->nmaking - i) * sizeof *pics->making_job);
  ctui_wm_fetched_free(fetched);

  return 1;
}

unsigned ctui_wm_pagectl_animation(CTUI_WM_PAGECTL_PICS *pics,
                                   const unsigned char *rgba, int w, int h,
                                   int gap0, const CTUI_WM_IMAGE_FRAME *more,
                                   int nmore, int fit, uint64_t key, int cols,
                                   int rows) {
  /* each fit its own files */
  key ^= (uint64_t)fit * 0x9e3779b97f4a7c15ULL;
  pics->failed[0] = 0;
  int cell_w;
  int cell_h;

  if (!rgba || !ctui_drawn_on() || ctui_drawn_cell_px(&cell_w, &cell_h) != 0 ||
      cols < 1 || rows < 1) {
    return 0;
  }

  long px_w = (long)cols * cell_w;
  long px_h = (long)rows * cell_h;

  if (px_w > 8192 || px_h > 8192) {
    return 0;
  }

  char path[4096];
  picture_path(key, 0, px_w, px_h, path, sizeof path);

  if (making_at(pics, path) >= 0) {
    return 0; /* the box meanwhile */
  }

  if (pics->unsaid && !strcmp(pics->unsaid, path)) {
    /* the work thread couldn't: said now, by this caller */
    snprintf(pics->failed, sizeof pics->failed, "%s", path);
    free(pics->unsaid);
    pics->unsaid = NULL;

    return 0;
  }

  if (access(path, R_OK) != 0 && !failed_before(pics, path) &&
      make_later(pics, rgba, w, h, more, nmore, fit, key, px_w, px_h, path)) {
    return 0;
  }

  if (picture_file(pics, rgba, w, h, key, 0, fit, px_w, px_h, path,
                   sizeof path) != 0) {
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
    if (picture_file(pics, more[i].rgba, w, h, key, i + 1, fit, px_w, px_h,
                     path, sizeof path) != 0) {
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

unsigned ctui_wm_pagectl_picture(CTUI_WM_PAGECTL_PICS *pics,
                                 const unsigned char *rgba, int w, int h,
                                 uint64_t key, int cols, int rows) {
  return ctui_wm_pagectl_animation(pics, rgba, w, h, 0, NULL, 0,
                                   CMARKUP_CSS_FIT_FILL, key, cols, rows);
}

void ctui_wm_pagectl_panels(const CTUI_WM_MARKUP_VIEW *view, uint32_t paper,
                            uint32_t *out) {
  const CTUI_LOOK *look = ctui_drawn_look();
  for (int i = 0; i < CMARKUP_CSS_PANELS; i++) {
    out[i] = 0;
  }

  if (!look) {
    return;
  }

  paper &= 0xffffffu;
  const unsigned char *face_rgb = look->color[CTUI_LOOK_FACE];
  uint32_t face =
      (uint32_t)face_rgb[0] << 16 | (uint32_t)face_rgb[1] << 8 | face_rgb[2];

  out[CMARKUP_CSS_PANEL_PAPER] = CTUI_LOOK_CTL_TINT | paper;
  out[CMARKUP_CSS_PANEL_LIGHT] = CTUI_LOOK_CTL_TINT | mix(face, 128, paper);
  out[CMARKUP_CSS_PANEL_FACE] = CTUI_LOOK_CTL_TINT | face;

  for (int h = CMARKUP_CSS_HUE_RED; h <= CMARKUP_CSS_HUE_MAGENTA; h++) {
    /* a hue's pale tint: the theme's colour for it, faint on the paper */
    uint32_t ink = fg_of(ctui_wm_markup_view_cell(view, cmarkup_hue_role(h)));
    out[CMARKUP_CSS_PANEL_RED + h - CMARKUP_CSS_HUE_RED] =
        ink ? CTUI_LOOK_CTL_TINT | mix(ink & 0xffffffu, 56, paper) : 0;
  }
}

/* the frames shown: a row each, nested ones over those they're in, all
 * under the controls */
static void frames_draw(const CTUI_WM_MARKUP_VIEW *view,
                        const CTUI_WIDGET *self, CTUI_DRAWN_UNDER *under,
                        uint32_t paper) {
  int w = view->width < self->w ? view->width : self->w;
  /* flat lines in the ink the text tier's box drawing has, or the hue
   * the page gave them */
  uint32_t dim = fg_of(ctui_wm_markup_view_cell(view, CMARKUP_DIM));
  /* the frames the next ones may be in, and what each has inside (its
   * fill, else what it is on): one inside a panel is on the panel */
  struct {
    const CMARKUP_FRAME *f;
    uint32_t ground;
  } in[34];
  int nin = 0;

  for (int i = 0; i < view->lines.nframes; i++) {
    const CMARKUP_FRAME *frame = &view->lines.frames[i];
    if (frame->first >= view->top + self->h) {
      break;
    }

    while (nin && (in[nin - 1].f->last < frame->first ||
                   in[nin - 1].f->depth >= frame->depth ||
                   in[nin - 1].f->col > frame->col ||
                   in[nin - 1].f->col + in[nin - 1].f->cols <
                       frame->col + frame->cols)) {
      nin--;
    }

    uint32_t ground = nin ? in[nin - 1].ground : CTUI_LOOK_CTL_TINT | paper;
    uint32_t ink = frame->ink ? fg_of(ctui_wm_markup_view_cell(
                                    view, cmarkup_hue_role(frame->ink)))
                              : dim;
    uint32_t fill =
        frame->fill < CMARKUP_CSS_PANELS ? view->panels[frame->fill] : 0;

    if (nin < (int)(sizeof in / sizeof *in)) {
      in[nin].f = frame;
      in[nin++].ground = fill ? fill : ground;
    }

    int cols = frame->col + frame->cols > w ? w - frame->col : frame->cols;
    CMARKUP_FRAME pic;

    if (frame->style == CMARKUP_FRAME_IMAGE) {
      /* a picture over its cells (the view's), else a sunken box with
       * the broken picture's icon at its top left */
      if (ctui_wm_markup_view_picture(view, frame)) {
        continue;
      }

      const CMARKUP_IMAGE *image;
      int count = view->doc ? cmarkup_images(view->doc, &image) : 0;
      int iframe =
          frame->img >= 0 && frame->img < count && image[frame->img].iframe;

      if (frame->first >= view->top && frame->cols >= CTUI_DRAWN_PICTO_COLS &&
          !iframe) {
        CTUI_LOOK_CONTROL icon = {.kind = CTUI_LOOK_CTL_PICTO,
                                  .picto = CTUI_LOOK_PICTO_IMAGE,
                                  .tint = CTUI_LOOK_CTL_TINT | HILL_GREEN};
        ctui_drawn_under_z(under, self, frame->first - view->top, frame->col,
                           &icon, CTUI_DRAWN_PICTO_COLS, 1,
                           CTUI_DRAWN_UNDER_Z - 63 + frame->depth);
      }

      pic = *frame;
      pic.style = CTUI_LOOK_BOX_INSET;
      frame = &pic;
    }

    for (int line = frame->first > view->top ? frame->first : view->top;
         line <= frame->last && line < view->top + self->h && cols > 0;
         line++) {
      CTUI_LOOK_CONTROL control =
          ctui_wm_pagectl_frame(frame, line, ground, ink, fill);
      ctui_drawn_under_z(under, self, line - view->top, frame->col, &control,
                         cols, 1, CTUI_DRAWN_UNDER_Z - 64 + frame->depth);
    }
  }
}

void ctui_wm_pagectl_draw(CTUI_WM_MARKUP_VIEW *view, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp, CTUI_DRAWN_UNDER *under,
                          uint32_t paper) {
  view->controls = ctui_drawn_on();
  ctui_wm_pagectl_panels(view, paper, view->panels);
  ctui_wm_markup_view_draw(view, self, comp);
  ctui_drawn_under_begin(under);

  if (view->controls) {
    frames_draw(view, self, under, paper);
  }

  for (int i = 0; view->controls && i < view->nctls; i++) {
    const CTUI_WM_MARKUP_VIEW_CTL *view_ctl = &view->ctls[i];
    CTUI_LOOK_CONTROL control =
        view_ctl->ctl == CMARKUP_CTL_FOCUS
            ? ctui_wm_pagectl_focus(
                  view_ctl->ink, view_ctl->ground ? view_ctl->ground
                                                  : CTUI_LOOK_CTL_TINT | paper)
            : ctui_wm_pagectl_control(view_ctl->ctl, paper);

    if (view_ctl->ctl == CMARKUP_CTL_FOCUS) {
      control.span = view_ctl->cols;
    }

    ctui_drawn_under(under, self, view_ctl->row, view_ctl->col, &control,
                     view_ctl->cols);
  }

  ctui_drawn_under_end(under);
}
