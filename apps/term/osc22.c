/* kitty's OSC 22 rewritten to the bare name libghostty takes (osc22.h).
 * s->at counts the "\e]22;" matched (1-4), then NAME at the name's first
 * byte, IN in the name, DROP past a comma (dropped up to the
 * terminator). */
#include "osc22.h"

#include <string.h>

enum { NAME = 5, IN, DROP };

void ctui_wm_term_osc22(CTUI_WM_TERM_OSC22 *s, const uint8_t *p, size_t n,
                        CTUI_WM_TERM_OSC22_OUT out, void *ctx) {
  static const char lead[] = "\x1b]22;";
  size_t from = 0;
  for (size_t i = 0; i < n; i++) {
    uint8_t c = p[i];
    int at = s->at;
    if (at < NAME) {
      s->at = c == (uint8_t)lead[at] ? at + 1 : c == 0x1b ? 1 : 0;
      continue;
    }
    if (c == 0x1b || c == 0x07) { /* the terminator (or a new sequence) */
      s->at = c == 0x1b ? 1 : 0;
      continue;
    }
    const char *put = NULL;
    int drop = 1;
    if (at == NAME && (c == '=' || c == '>')) {
      /* still at the name's start */
    } else if (at == NAME && c == '<') {
      put = "default", s->at = IN;
    } else if (at == DROP || c == ',') {
      s->at = DROP;
    } else {
      drop = 0, s->at = IN;
    }
    if (drop) {
      out(ctx, p + from, i - from);
      if (put) {
        out(ctx, (const uint8_t *)put, strlen(put));
      }
      from = i + 1;
    }
  }
  out(ctx, p + from, n - from);
}
