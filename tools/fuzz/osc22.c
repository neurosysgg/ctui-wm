/* ctui-term's OSC 22 filter (apps/term/osc22.c: kitty's pointer-shape
 * operators into the bare name libghostty takes): the stream fed whole
 * and in pieces must give the same bytes, no "=", ">" or "<" may follow
 * an "\e]22;" on the way out, no comma inside its name, and a stream
 * without "\e]22;" passes untouched. Byte 0: the piece size; the rest is
 * the stream. */
#define _GNU_SOURCE

#include "fuzz.h"

#include "term/osc22.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
  uint8_t *p;
  size_t n, cap;
} OUT;

static void put(void *ctx, const uint8_t *bytes, size_t len) {
  OUT *out = ctx;
  if (out->n + len > out->cap) {
    out->cap = (out->n + len) * 2 + 16;
    out->p = realloc(out->p, out->cap);
    FUZZ_CHECK(out->p != NULL, "out of memory");
  }

  if (len) {
    memcpy(out->p + out->n, bytes, len);
  }

  out->n += len;
}

static const uint8_t *find(const uint8_t *bytes, size_t len, const char *text) {
  return memmem(bytes, len, text, strlen(text));
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size < 1) {
    return 0;
  }

  size_t piece = (size_t)data[0] % 9 + 1;
  const uint8_t *in = data + 1;
  size_t len = size - 1;

  OUT whole = {0};
  OUT parts = {0};
  CTUI_WM_TERM_OSC22 a = {0};
  CTUI_WM_TERM_OSC22 b = {0};

  ctui_wm_term_osc22(&a, in, len, put, &whole);
  for (size_t i = 0; i < len; i += piece) {
    size_t take = len - i < piece ? len - i : piece;
    ctui_wm_term_osc22(&b, in + i, take, put, &parts);
  }

  FUZZ_CHECK(whole.n == parts.n &&
                 (whole.n == 0 || memcmp(whole.p, parts.p, whole.n) == 0),
             "whole and in pieces the same");
  FUZZ_CHECK(a.at == b.at, "the same state after");

  /* every OSC 22 on the way out: a bare name, up to its terminator */
  const uint8_t *bytes = whole.p;
  size_t left = whole.n;
  const uint8_t *at;

  while (bytes && (at = find(bytes, left, "\x1b]22;")) != NULL) {
    size_t off = (size_t)(at - bytes) + 5;
    bytes += off;
    left -= off;

    if (left) {
      FUZZ_CHECK(bytes[0] != '=' && bytes[0] != '>' && bytes[0] != '<',
                 "no operator left after OSC 22");
    }

    for (size_t i = 0; i < left && bytes[i] != 0x1b && bytes[i] != 0x07; i++) {
      FUZZ_CHECK(bytes[i] != ',', "no fallback list left in OSC 22");
    }
  }

  if (!find(in, len, "\x1b]22;")) {
    FUZZ_CHECK(whole.n == len && (len == 0 || memcmp(whole.p, in, len) == 0),
               "no OSC 22: untouched");
  }

  free(whole.p);
  free(parts.p);
  return 0;
}
