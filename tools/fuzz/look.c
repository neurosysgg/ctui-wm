/* Drawn controls told over ssh (ctui's look/wire.c and look/remote.c,
 * notes/remote-look.md): the stream through ctui-term's filter whole and in
 * pieces gives the same bytes and codes; a control that's taken is in its
 * ranges, written again reads back the same, and paints in every look at a
 * few sizes; an answer that's taken makes a look every kind paints in; and
 * the answer picked out of what a terminal sends lies inside it. Byte 0: the
 * piece size; the rest is the stream. */
#define _GNU_SOURCE

#include "fuzz.h"

#include "look/remote.h"
#include "look/wire.h"
#include "term/osc72.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
  uint8_t *bytes;
  size_t len, cap;
} OUT;

typedef struct {
  OUT rest, codes; /* each body and a NUL */
  int is_checked;  /* the bodies read too */
} SIDE;

static void add(OUT *out, const void *bytes, size_t len) {
  if (out->len + len > out->cap) {
    out->cap = (out->len + len) * 2 + 16;
    out->bytes = realloc(out->bytes, out->cap);
    FUZZ_CHECK(out->bytes != NULL, "out of memory");
  }

  if (len) {
    memcpy(out->bytes + out->len, bytes, len);
  }

  out->len += len;
}

static void paint(const CTUI_LOOK_CONTROL *control, const CTUI_LOOK *look) {
  static const int sizes[][2] = {{1, 1}, {9, 20}, {108, 20}, {18, 120}};
  static unsigned char rgba[108 * 120 * 4];

  for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
    ctui_look_control_paint(control, look, rgba, sizes[i][0], sizes[i][1]);
  }
}

static void check_control(const char *body, size_t len) {
  static CTUI_LOOK_WIRE_CONTROL in;
  static CTUI_LOOK_WIRE_CONTROL again;
  static char escape[CTUI_LOOK_WIRE_ESCAPE];

  if (ctui_look_wire_read_control(body, len, &in) != 0) {
    return;
  }

  FUZZ_CHECK(in.id >= 1 && in.id <= 0xffffff && in.cols >= 1 &&
                 in.cols <= CTUI_LOOK_WIRE_COLS && in.rows >= 1 &&
                 in.rows <= CTUI_LOOK_WIRE_ROWS,
             "a place in its ranges");
  size_t lead = strlen(CTUI_LOOK_WIRE_LEAD);
  size_t wrote = ctui_look_wire_control(&in.control, in.id, in.cols, in.rows,
                                        escape, sizeof escape);
  FUZZ_CHECK(wrote > lead + 2, "what was read can be written");
  FUZZ_CHECK(
      ctui_look_wire_read_control(escape + lead, wrote - lead - 2, &again) == 0,
      "and read again");
  /* every field is written, so the same text is the same control */
  static char escape_again[CTUI_LOOK_WIRE_ESCAPE];
  size_t wrote_again =
      ctui_look_wire_control(&again.control, again.id, again.cols, again.rows,
                             escape_again, sizeof escape_again);
  FUZZ_CHECK(wrote_again == wrote && memcmp(escape, escape_again, wrote) == 0 &&
                 memcmp(in.samples, again.samples, sizeof in.samples) == 0 &&
                 memcmp(in.samples2, again.samples2, sizeof in.samples2) == 0,
             "the same control");

  for (int i = 0; ctui_look_names[i]; i++) {
    CTUI_LOOK look;
    ctui_look_builtin(ctui_look_names[i], &look);
    paint(&in.control, &look);
  }
}

static void check_answer(const char *body, size_t len) {
  CTUI_LOOK_WIRE_PEER peer;
  if (ctui_look_wire_read_answer(body, len, &peer) != 0) {
    return;
  }

  for (int kind = 0; kind < CTUI_LOOK_CTL_KINDS; kind++) {
    CTUI_LOOK_CONTROL control = {.kind = (CTUI_LOOK_CTL_KIND)kind,
                                 .value = 3,
                                 .max = 7,
                                 .span = 2,
                                 .glyph = CTUI_LOOK_GLYPH_CLOSE,
                                 .box = CTUI_LOOK_BOX_SOLID,
                                 .sides = 15};
    paint(&control, &peer.look);
  }
}

static void got(void *ctx, const char *body, size_t len) {
  SIDE *side = ctx;
  add(&side->codes, body, len);
  add(&side->codes, "", 1);

  if (side->is_checked) {
    check_control(body, len);
    check_answer(body, len);
  }
}

static void rest(void *ctx, const uint8_t *bytes, size_t len) {
  add(&((SIDE *)ctx)->rest, bytes, len);
}

static int same(const OUT *a, const OUT *b) {
  return a->len == b->len &&
         (a->len == 0 || memcmp(a->bytes, b->bytes, a->len) == 0);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size < 1) {
    return 0;
  }

  size_t piece = (size_t)data[0] % 9 + 1;
  const uint8_t *in = data + 1;
  size_t len = size - 1;
  static CTUI_WM_TERM_OSC72 whole_state;
  static CTUI_WM_TERM_OSC72 parts_state;
  SIDE whole = {.is_checked = 1};
  SIDE parts = {0};
  memset(&whole_state, 0, sizeof whole_state);
  memset(&parts_state, 0, sizeof parts_state);

  ctui_wm_term_controls(&whole_state, in, len, rest, got, &whole);
  for (size_t i = 0; i < len; i += piece) {
    ctui_wm_term_controls(&parts_state, in + i,
                          len - i < piece ? len - i : piece, rest, got, &parts);
  }

  FUZZ_CHECK(same(&whole.rest, &parts.rest) && same(&whole.codes, &parts.codes),
             "whole and in pieces the same");

  CTUI_LOOK_REMOTE_REPLY reply;
  if (ctui_look_remote_reply((const char *)in, len, &reply)) {
    FUZZ_CHECK(reply.look_from <= reply.look_to &&
                   reply.look_to <= reply.from && reply.from < reply.to &&
                   reply.to <= len,
               "the answers in the input, in order");
    if (reply.body) {
      check_answer(reply.body, reply.body_len);
    }
  }

  free(whole.rest.bytes);
  free(whole.codes.bytes);
  free(parts.rest.bytes);
  free(parts.codes.bytes);
  return 0;
}
