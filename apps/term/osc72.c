/* kitty's OSC 72 out of the stream (osc72.h). s->at counts the lead
 * "\e]72;" matched; bytes of a lead that then doesn't match go out late
 * (they're always the lead's own: nothing kept but the count). */
#include "osc72.h"

enum { BODY = 5, BODY_ESC };

static const char LEAD[] = "\x1b]72;";

static void done(CTUI_WM_TERM_OSC72 *s, CTUI_WM_TERM_OSC72_CODE code,
                 void *ctx) {
  if (!s->over) {
    s->body[s->len] = '\0';
    code(ctx, s->body, s->len);
  }
  s->over = 0;
  s->len = 0;
}

void ctui_wm_term_osc72(CTUI_WM_TERM_OSC72 *s, const uint8_t *p, size_t n,
                        CTUI_WM_TERM_OSC72_OUT out,
                        CTUI_WM_TERM_OSC72_CODE code, void *ctx) {
  size_t from = 0; /* the run of p still to go out */
  for (size_t i = 0; i < n; i++) {
    uint8_t c = p[i];
    if (s->at == BODY_ESC) {
      /* ST ends the code; any other ESC ends it too and starts its own */
      done(s, code, ctx);
      if (c == '\\') {
        s->at = 0;
        from = i + 1;
        continue;
      }
      s->at = 1; /* that ESC as a lead's first byte */
      from = i + 1;
    }
    if (s->at == BODY) {
      if (c == 0x07) {
        done(s, code, ctx);
        s->at = 0;
        from = i + 1;
      } else if (c == 0x1b) {
        s->at = BODY_ESC;
      } else if (s->len < CTUI_WM_TERM_OSC72_MAX) {
        s->body[s->len++] = (char)c;
      } else {
        s->over = 1;
      }
      continue;
    }
    if (c == (uint8_t)LEAD[s->at]) {
      if (s->at == 0) {
        out(ctx, p + from, i - from); /* what came before it */
      }
      s->at++;
      from = i + 1;
      if (s->at == BODY) {
        s->len = 0;
        s->over = 0;
      }
      continue;
    }
    if (s->at > 0) {
      /* not ours: the lead's bytes held back go now, this one again */
      out(ctx, (const uint8_t *)LEAD, (size_t)s->at);
      s->at = 0;
      from = i;
      if (c == 0x1b) { /* a lead again */
        s->at = 1;
        from = i + 1;
      }
    }
  }
  if (s->at == 0) {
    out(ctx, p + from, n - from);
  }
}
