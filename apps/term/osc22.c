/* kitty's OSC 22 rewritten to the bare name libghostty takes (osc22.h).
 * s->at counts the "\e]22;" matched (1-4), then NAME at the name's first
 * byte, IN in the name, DROP past a comma (dropped up to the
 * terminator). */
#include "osc22.h"

#include <string.h>

enum { NAME = 5, IN, DROP };

void ctui_wm_term_osc22(CTUI_WM_TERM_OSC22 *osc22, const uint8_t *bytes,
                        size_t len, CTUI_WM_TERM_OSC22_OUT out, void *ctx) {
  static const char lead[] = "\x1b]22;";
  size_t from = 0;

  for (size_t i = 0; i < len; i++) {
    uint8_t byte = bytes[i];
    int at = osc22->at;

    if (at < NAME) {
      osc22->at = byte == (uint8_t)lead[at] ? at + 1 : byte == 0x1b ? 1 : 0;
      continue;
    }

    if (byte == 0x1b || byte == 0x07) {
      /* the terminator (or a new sequence) */
      osc22->at = byte == 0x1b ? 1 : 0;
      continue;
    }

    const char *put = NULL;
    int drop = 1;

    if (at == NAME && (byte == '=' || byte == '>')) {
      /* still at the name's start */
    }

    else if (at == NAME && byte == '<') {
      put = "default";
      osc22->at = IN;
    }

    else if (at == DROP || byte == ',') {
      osc22->at = DROP;
    }

    else {
      drop = 0;
      osc22->at = IN;
    }

    if (drop) {
      out(ctx, bytes + from, i - from);
      if (put) {
        out(ctx, (const uint8_t *)put, strlen(put));
      }

      from = i + 1;
    }
  }

  out(ctx, bytes + from, len - from);
}
