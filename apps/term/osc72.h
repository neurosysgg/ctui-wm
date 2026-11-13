#ifndef CTUI_WM_TERM_OSC72_H
#define CTUI_WM_TERM_OSC72_H

/* kitty's OSC 72 (drag and drop, its dnd-protocol) taken out of a pane's
 * output before libghostty sees it: each "ESC ] 72 ; BODY" up to its ST
 * (ESC \) or BEL handed over whole, the rest passed on as it is. A stream
 * filter: a code split over reads comes out all the same. A body past
 * CTUI_WM_TERM_OSC72_MAX is dropped (kitty's chunks are 4096 bytes and a
 * few keys). Pure, for the tests and a fuzzer. */

#include <stddef.h>
#include <stdint.h>

#define CTUI_WM_TERM_OSC72_MAX 8192

/* where the stream is, zeroed to start */
typedef struct {
  int at;   /* the lead's bytes matched (1-4), 5 in a body, 6 at its ESC */
  int over; /* the body went past the limit: dropped at its end */
  size_t len;
  char body[CTUI_WM_TERM_OSC72_MAX + 1];
} CTUI_WM_TERM_OSC72;

/* the bytes that aren't OSC 72, in runs (n may be 0) */
typedef void (*CTUI_WM_TERM_OSC72_OUT)(void *ctx, const uint8_t *p, size_t n);
/* a code's body (after "72;", NUL-terminated at n) */
typedef void (*CTUI_WM_TERM_OSC72_CODE)(void *ctx, const char *body, size_t n);

/* p's n bytes through the filter: the rest into out, codes into code */
void ctui_wm_term_osc72(CTUI_WM_TERM_OSC72 *s, const uint8_t *p, size_t n,
                        CTUI_WM_TERM_OSC72_OUT out,
                        CTUI_WM_TERM_OSC72_CODE code, void *ctx);

#endif
