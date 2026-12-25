/* ctui-term's drag and drop: the OSC 72 filter (apps/term/osc72.c) and the
 * protocol (apps/term/termdnd.c) behind it. The stream fed whole and in
 * pieces must give the same bytes and the same codes, a stream without
 * an OSC 72 passes untouched (but a lead it ends on, held) -- with one, a
 * broken "\e]" just before a code and "72;" just after it make one on the
 * way out, as they would in any terminal: not checked --; every code goes into
 * the protocol, from one of two panes, with the host's messages and the mouse
 * between them (picked by the code's bytes), and what it writes to the panes
 * must be whole codes: "\e]72;", no ESC or BEL, ST. Byte 0: the piece size; the
 * rest is the stream. */
#define _GNU_SOURCE

#include "fuzz.h"

#include "term/osc72.h"
#include "term/termdnd.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
  uint8_t *p;
  size_t n, cap;
} OUT;

static void add(OUT *out, const void *ptr, size_t len) {
  if (out->n + len > out->cap) {
    out->cap = (out->n + len) * 2 + 16;
    out->p = realloc(out->p, out->cap);
    FUZZ_CHECK(out->p != NULL, "out of memory");
  }

  if (len) {
    memcpy(out->p + out->n, ptr, len);
  }

  out->n += len;
}

typedef struct {
  OUT rest;
  OUT codes; /* each body and a NUL */
  int ncodes;
} SIDE;

static void got(void *ctx, const char *body, size_t len) {
  SIDE *side = ctx;
  FUZZ_CHECK(strlen(body) <= len, "a body NUL-terminated at its length");
  add(&side->codes, body, len);
  add(&side->codes, "", 1);
  side->ncodes++;
}

static void rest(void *ctx, const uint8_t *bytes, size_t len) {
  add(&((SIDE *)ctx)->rest, bytes, len);
}

/* --- the protocol against a fake host --- */

static OUT pane_out[3];

static long to_pane(void *ctx, int pane, const char *buf, size_t len) {
  (void)ctx;
  FUZZ_CHECK(pane == 1 || pane == 2, "a pane that said something");
  /* a pty that's full now and then: the queue's way */
  size_t take = len > 7 && (len & 3) == 0 ? len / 2 : len;

  add(&pane_out[pane], buf, take);
  return (long)take;
}

static void writable(void *ctx, int pane, int on) {
  (void)ctx, (void)pane, (void)on;
}

static int host(void *ctx, const CTUI_LINK_DND *dnd, const char *mimes) {
  (void)ctx;
  FUZZ_CHECK(dnd->kind >= CTUI_LINK_DND_ACCEPT &&
                 dnd->kind <= CTUI_LINK_DND_CANCEL,
             "only the app's kinds to the host");
  FUZZ_CHECK(strlen(mimes) < CTUI_LINK_DND_MIMES, "types within the limit");

  return 0;
}

static int locate(void *ctx, int row, int col, int px, int py,
                  CTUI_WM_TERM_DND_AT *at) {
  (void)ctx;
  if (row < 0 || col < 0) {
    return -1;
  }

  *at = (CTUI_WM_TERM_DND_AT){col < 40 ? 1 : 2, row, col % 40, px, py};
  return 0;
}

static void watch(void *ctx, int fd, unsigned events) {
  (void)ctx, (void)fd, (void)events;
}

static const CTUI_WM_TERM_DND_OPS OPS = {.to_pane = to_pane,
                                         .pane_writable = writable,
                                         .host = host,
                                         .locate = locate,
                                         .watch = watch};

/* the pane's output: whole codes back to back */
static void check_codes(const OUT *out) {
  size_t i = 0;
  while (i < out->n) {
    FUZZ_CHECK(out->n - i >= 7 && memcmp(out->p + i, "\x1b]72;", 5) == 0,
               "a code starts there");
    i += 5;

    while (i < out->n && out->p[i] != 0x1b) {
      FUZZ_CHECK(out->p[i] != 0x07, "no BEL inside a code");
      i++;
    }

    FUZZ_CHECK(i + 1 < out->n && out->p[i + 1] == '\\', "a code ends on ST");
    i += 2;
  }
}

static void protocol(const SIDE *side) {
  for (int pane_at = 0; pane_at < 3; pane_at++) {
    pane_out[pane_at].n = 0;
  }

  CTUI_WM_TERM_DND *dnd = ctui_wm_term_dnd_new(&OPS);
  CTUI_LINK_DND cancel = {.kind = CTUI_LINK_DND_CAN};
  ctui_wm_term_dnd_host(dnd, &cancel, "", -1);
  const char *body = (const char *)side->codes.p;

  for (int i = 0; i < side->ncodes; i++) {
    size_t len = strlen(body);
    unsigned h = 0;

    for (size_t k = 0; k < len; k++) {
      h = h * 31 + (unsigned char)body[k];
    }

    ctui_wm_term_dnd_code(dnd, 1 + (int)(h & 1), body, len);
    /* the host's word, or the mouse, picked by the body */
    unsigned kind = (h >> 1) % 16;

    if (kind >= CTUI_LINK_DND_CAN && kind <= CTUI_LINK_DND_S_STARTED &&
        kind != CTUI_LINK_DND_DATA && kind != CTUI_LINK_DND_SEND) {
      CTUI_LINK_DND link_dnd = {.kind = kind,
                                .actions = (h >> 5) & 7,
                                .row = (int)((h >> 8) % 30),
                                .col = (int)((h >> 13) % 80),
                                .px = (int)((h >> 3) % 800),
                                .py = (int)((h >> 9) % 600)};
      ctui_wm_term_dnd_host(
          dnd, &link_dnd, (h >> 20) & 1 ? "text/uri-list text/plain" : "", -1);
    }

    else if (kind == 14) {
      CTUI_WM_TERM_DND_AT at = {1 + (int)((h >> 6) & 1), 1, 2, 20, 30};
      ctui_wm_term_dnd_mouse(dnd, CTUI_MOUSE_PRESS, &at, 10, 10);
      ctui_wm_term_dnd_mouse(dnd, CTUI_MOUSE_MOTION, &at, 40, 10);
    }

    else if (kind == 15) {
      ctui_wm_term_dnd_write(dnd, 1, "k", 1);
      ctui_wm_term_dnd_pane_writable(dnd, 1 + (int)((h >> 6) & 1));
    }

    body += len + 1;
  }

  for (int pane_at = 1; pane_at <= 2; pane_at++) {
    for (int k = 0; k < 64 && ctui_wm_term_dnd_pending(dnd, pane_at); k++) {
      ctui_wm_term_dnd_pane_writable(dnd, pane_at);
    }
  }

  /* what the queue's keys put between codes: taken out before the check */
  for (int pane_at = 1; pane_at <= 2; pane_at++) {
    OUT *out = &pane_out[pane_at];
    size_t w = 0;

    for (size_t r = 0; r < out->n; r++) {
      if (out->p[r] == 'k' && (r == 0 || out->p[r - 1] == '\\')) {
        size_t end = r;
        while (end < out->n && out->p[end] == 'k') {
          end++;
        }

        r = end - 1;
        continue;
      }

      out->p[w++] = out->p[r];
    }

    out->n = w;
    check_codes(out);
  }

  ctui_wm_term_dnd_pane_gone(dnd, 1);
  ctui_wm_term_dnd_free(dnd);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size < 1) {
    return 0;
  }

  size_t piece = (size_t)data[0] % 9 + 1;
  const uint8_t *in = data + 1;
  size_t len = size - 1;

  SIDE whole = {0};
  SIDE parts = {0};
  static CTUI_WM_TERM_OSC72 a;
  static CTUI_WM_TERM_OSC72 b;

  memset(&a, 0, sizeof a);
  memset(&b, 0, sizeof b);
  ctui_wm_term_osc72(&a, in, len, rest, got, &whole);

  for (size_t i = 0; i < len; i += piece) {
    size_t take = len - i < piece ? len - i : piece;
    ctui_wm_term_osc72(&b, in + i, take, rest, got, &parts);
  }

  FUZZ_CHECK(whole.rest.n == parts.rest.n &&
                 (whole.rest.n == 0 ||
                  memcmp(whole.rest.p, parts.rest.p, whole.rest.n) == 0),
             "whole and in pieces the same bytes");
  FUZZ_CHECK(whole.ncodes == parts.ncodes && whole.codes.n == parts.codes.n &&
                 (whole.codes.n == 0 ||
                  memcmp(whole.codes.p, parts.codes.p, whole.codes.n) == 0),
             "whole and in pieces the same codes");
  FUZZ_CHECK(a.at == b.at, "the same state after");

  if (!memmem(in, len, "\x1b]72;", 5)) {
    size_t held = a.at < 5 ? (size_t)a.at : 0;
    FUZZ_CHECK(
        whole.rest.n + held == len &&
            (whole.rest.n == 0 || memcmp(whole.rest.p, in, whole.rest.n) == 0),
        "no OSC 72: untouched (a lead at the end held)");
  }

  protocol(&whole);
  free(whole.rest.p);
  free(whole.codes.p);
  free(parts.rest.p);
  free(parts.codes.p);

  return 0;
}
