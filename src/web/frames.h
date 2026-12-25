#ifndef CTUI_WM_WEB_FRAMES_H
#define CTUI_WM_WEB_FRAMES_H

#include "json/buf.h"

#include <stddef.h>
#include <stdint.h>

/* Frames (PLAN.md "ctui-web as a 90s browser", the 90s gaps): a document
 * made of <frameset>s instead of a body, read into its tree -- sets that
 * split their room into rows or columns (rows= / cols=: px, %, n*), the
 * frames in them (a name, a src as written) -- and placed in a page's
 * cells as Netscape did: each frame a pane of its own, a cell between
 * neighbours where they have a border. The browser shows each pane as a
 * page of its own (apps/web/ui/browser.c). Pure: the tests and the fuzzer
 * take it as is. */

#define CTUI_WM_FRAMES_MAX 48 /* sets and frames, all told */
#define CTUI_WM_FRAMES_DEPTH 8
#define CTUI_WM_FRAMES_SIZES 16 /* a set's rows / columns */

enum {
  CTUI_WM_FRAME_PANE = 0, /* a <frame> */
  CTUI_WM_FRAME_SET,      /* a <frameset> */
};

enum {                       /* a length in rows= / cols= */
       CTUI_WM_FRAME_PX = 0, /* px: 8 a column, 16 a row */
       CTUI_WM_FRAME_PCT,    /* a percentage of the set's room */
       CTUI_WM_FRAME_STAR,   /* n*: a share of what's left (* is 1*) */
};

typedef struct {
  uint8_t kind;            /* CTUI_WM_FRAME_* */
  uint8_t cols;            /* a set: side by side (cols=), else rows */
  uint8_t border;          /* a cell between it and its neighbours */
  int parent, first, next; /* indexes, -1 none */
  /* a set's lengths (its rows or columns), each kind and value */
  int nsizes;
  uint8_t unit[CTUI_WM_FRAMES_SIZES];
  int value[CTUI_WM_FRAMES_SIZES];
  /* a frame's name, src (as written: resolved against the page's base by
   * whoever loads it) and title, offsets in the pool ("" none) */
  uint32_t name, src, title;
} CTUI_WM_FRAME;

typedef struct {
  CTUI_WM_FRAME f[CTUI_WM_FRAMES_MAX];
  int n;         /* f[0] the top set */
  int panes;     /* the frames, f's order */
  CTUI_BUF pool; /* "" at offset 0, NUL after each */
} CTUI_WM_FRAMES;

/* the frame set html[0..len) is made of, in out: 1, or 0 if it has none
 * (a body before it, or a frameset only inside <noframes> / a body) --
 * out freed either way by ctui_wm_frames_free() */
int ctui_wm_frames_parse(const char *html, size_t len, CTUI_WM_FRAMES *out);
void ctui_wm_frames_free(CTUI_WM_FRAMES *frames);

/* a string of f's (its pool's offset) */
static inline const char *ctui_wm_frames_str(const CTUI_WM_FRAMES *f,
                                             uint32_t at) {
  return f->pool.s && at < f->pool.len ? f->pool.s + at : "";
}

typedef struct {
  int frame;      /* its index in f */
  int x, y, w, h; /* cells, from the page's top left; w or h 0: not shown */
} CTUI_WM_FRAME_PANE_AT;

/* f's frames placed in w x h cells, in document order: how many (at most
 * cap) -- a set's rows / columns sized from their lengths (px first,
 * then percentages, the shares of what's left; too many, all scaled
 * down), a cell between two with a border, every one at least a cell
 * while there's room */
int ctui_wm_frames_place(const CTUI_WM_FRAMES *frames, int w, int h,
                         CTUI_WM_FRAME_PANE_AT *out, int cap);

/* the frame named name (target=), -1 if none */
int ctui_wm_frames_named(const CTUI_WM_FRAMES *frames, const char *name);

#endif
