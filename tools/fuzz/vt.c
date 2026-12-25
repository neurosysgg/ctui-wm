/* ctui's VT parser (ctui/tools/harness/vt.c: the screens harness reads
 * apps' output with it): the input fed whole and in pieces must give the
 * same cells, every wide glyph keeps its right half, and a resize, the
 * text and a search hold. Bytes 0-2: rows, columns, piece size; the rest
 * is the stream. */
#include "fuzz.h"

#include "harness/vt.h"

static int same_cell(const CTUI_CELL *a, const CTUI_CELL *b) {
  return a->ch == b->ch && a->fg == b->fg && a->bg == b->bg &&
         a->color_mode == b->color_mode && a->fg_r == b->fg_r &&
         a->fg_g == b->fg_g && a->fg_b == b->fg_b && a->bg_r == b->bg_r &&
         a->bg_g == b->bg_g && a->bg_b == b->bg_b &&
         a->kitty_row == b->kitty_row && a->attr == b->attr;
}

static void check_pairs(CTUI_VT *vt) {
  for (int r = 0; r < ctui_vt_rows(vt); r++) {
    for (int c = 0; c < ctui_vt_cols(vt); c++) {
      uint32_t ch = ctui_vt_cell(vt, r, c)->ch;
      int lead = c > 0 && ctui_cell_width(ctui_vt_cell(vt, r, c - 1)->ch) == 2;

      FUZZ_CHECK((ch == CTUI_CELL_CONT) == lead,
                 "a wide glyph and its right half paired at %d,%d", r, c);
    }
  }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size < 3) {
    return 0;
  }

  int rows = 1 + data[0] % 40;
  int cols = 1 + data[1] % 120;
  size_t piece = 1 + data[2] % 64;
  const char *str = (const char *)data + 3;
  size_t len = size - 3;

  CTUI_VT *whole = ctui_vt_new(rows, cols);
  CTUI_VT *pieces = ctui_vt_new(rows, cols);

  ctui_vt_answer_kitty_shm(pieces, 1);
  ctui_vt_feed(whole, str, len);

  for (size_t i = 0; i < len; i += piece) {
    ctui_vt_feed(pieces, str + i, len - i < piece ? len - i : piece);
    size_t new_row;
    ctui_vt_replies(pieces, &new_row);
  }

  for (int r = 0; r < rows; r++) {
    for (int c = 0; c < cols; c++) {
      FUZZ_CHECK(
          same_cell(ctui_vt_cell(whole, r, c), ctui_vt_cell(pieces, r, c)),
          "fed whole and in pieces of %zu: the same cell at %d,%d", piece, r,
          c);
    }
  }

  check_pairs(whole);
  char *text = ctui_vt_text(whole);

  FUZZ_CHECK(text != NULL, "the text made");
  free(text);
  ctui_vt_find(whole, "a");

  ctui_vt_resize(whole, 1 + data[1] % 40, 1 + data[0] % 120);
  check_pairs(whole);
  ctui_vt_feed(whole, str, len);
  check_pairs(whole);
  ctui_vt_free(whole);
  ctui_vt_free(pieces);

  return 0;
}
