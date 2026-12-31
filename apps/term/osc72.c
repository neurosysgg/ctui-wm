/* kitty's OSC 72, and ctui's controls, out of the stream (osc72.h). s->at
 * counts the lead ("\e]72;", "\e_ctui;") matched, one past it at the body's
 * ESC; bytes of a lead that then doesn't match go out late (they're always
 * the lead's own: nothing kept but the count). */
#include "osc72.h"

#include "look/wire.h"

#include <string.h>

_Static_assert(CTUI_WM_TERM_OSC72_MAX >= CTUI_LOOK_WIRE_MAX,
               "a control's longest body fits");

static void done(CTUI_WM_TERM_OSC72 *osc72, CTUI_WM_TERM_OSC72_CODE code,
                 void *ctx) {
  if (!osc72->over) {
    osc72->body[osc72->len] = '\0';
    code(ctx, osc72->body, osc72->len);
  }

  osc72->over = 0;
  osc72->len = 0;
}

/* the codes that start with lead (an ESC first, none after it) */
static void take(CTUI_WM_TERM_OSC72 *osc72, const char *lead,
                 const uint8_t *bytes, size_t text_len,
                 CTUI_WM_TERM_OSC72_OUT out, CTUI_WM_TERM_OSC72_CODE code,
                 void *ctx) {
  const int BODY = (int)strlen(lead);
  const int BODY_ESC = BODY + 1;
  size_t from = 0; /* the run of `bytes` still to go out */
  for (size_t i = 0; i < text_len; i++) {
    uint8_t byte = bytes[i];
    if (osc72->at == BODY_ESC) {
      /* ST ends the code; any other ESC ends it too and starts its own */
      done(osc72, code, ctx);
      if (byte == '\\') {
        osc72->at = 0;
        from = i + 1;
        continue;
      }

      osc72->at = 1; /* that ESC as a lead's first byte */
      from = i + 1;
    }

    if (osc72->at == BODY) {
      if (byte == 0x07) {
        done(osc72, code, ctx);
        osc72->at = 0;
        from = i + 1;
      }

      else if (byte == 0x1b) {
        osc72->at = BODY_ESC;
      }

      else if (osc72->len < CTUI_WM_TERM_OSC72_MAX) {
        osc72->body[osc72->len++] = (char)byte;
      }

      else {
        osc72->over = 1;
      }

      continue;
    }

    if (byte == (uint8_t)lead[osc72->at]) {
      if (osc72->at == 0) {
        out(ctx, bytes + from, i - from); /* what came before it */
      }

      osc72->at++;
      from = i + 1;

      if (osc72->at == BODY) {
        osc72->len = 0;
        osc72->over = 0;
      }

      continue;
    }

    if (osc72->at > 0) {
      /* not ours: the lead's bytes held back go now, this one again */
      out(ctx, (const uint8_t *)lead, (size_t)osc72->at);
      osc72->at = 0;
      from = i;

      if (byte == 0x1b) {
        /* a lead again */
        osc72->at = 1;
        from = i + 1;
      }
    }
  }

  if (osc72->at == 0) {
    out(ctx, bytes + from, text_len - from);
  }
}

void ctui_wm_term_osc72(CTUI_WM_TERM_OSC72 *osc72, const uint8_t *bytes,
                        size_t text_len, CTUI_WM_TERM_OSC72_OUT out,
                        CTUI_WM_TERM_OSC72_CODE code, void *ctx) {
  take(osc72, "\x1b]72;", bytes, text_len, out, code, ctx);
}

void ctui_wm_term_controls(CTUI_WM_TERM_OSC72 *state, const uint8_t *bytes,
                           size_t text_len, CTUI_WM_TERM_OSC72_OUT out,
                           CTUI_WM_TERM_OSC72_CODE code, void *ctx) {
  take(state, CTUI_LOOK_WIRE_LEAD, bytes, text_len, out, code, ctx);
}
