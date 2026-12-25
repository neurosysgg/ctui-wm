#ifndef CTUI_WM_TERM_OSC22_H
#define CTUI_WM_TERM_OSC22_H

/* kitty's OSC 22 (the pointer's shape) into the form libghostty takes: a
 * bare name. kitty's has operators -- "=name" sets and ">name" pushes
 * (both the name here), "<" pops (the terminal's own shape, "default",
 * here) -- and "a,b" lists fallbacks (the first kept). ctui's apps send
 * "=name". Everything else passes as it is. A stream filter: an OSC split
 * over reads is rewritten all the same. Pure, for the tests and a
 * fuzzer. */

#include <stddef.h>
#include <stdint.h>

/* where the stream is, 0 to start */
typedef struct {
  int at;
} CTUI_WM_TERM_OSC22;

/* the filtered bytes, in runs (`len` may be 0) */
typedef void (*CTUI_WM_TERM_OSC22_OUT)(void *ctx, const uint8_t *bytes,
                                       size_t len);

/* p's `len` bytes through the filter into out */
void ctui_wm_term_osc22(CTUI_WM_TERM_OSC22 *osc22, const uint8_t *bytes,
                        size_t len, CTUI_WM_TERM_OSC22_OUT out, void *ctx);

#endif
