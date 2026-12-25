#include "webview/pagelook.h"

#include <stdlib.h>

uint32_t ctui_wm_pagelook_rgb(const CTUI_LOOK *look, int role) {
  const unsigned char *bytes = look->color[role];
  return (uint32_t)bytes[0] << 16 | (uint32_t)bytes[1] << 8 | bytes[2];
}

uint32_t ctui_wm_pagelook_mix(uint32_t a, uint32_t b, int pct) {
  uint32_t out = 0;
  for (int shift = 16; shift >= 0; shift -= 8) {
    int x = (int)(a >> shift & 0xff);
    int y = (int)(b >> shift & 0xff);

    out |= (uint32_t)(x + (y - x) * pct / 100) << shift;
  }

  return out;
}

CTUI_CELL ctui_wm_pagelook_cell(uint32_t fg, uint32_t bg, int attr) {
  return (CTUI_CELL){.color_mode = CTUI_COLOR_MODE_RGB,
                     .fg_r = (unsigned char)(fg >> 16),
                     .fg_g = (unsigned char)(fg >> 8),
                     .fg_b = (unsigned char)fg,
                     .bg_r = (unsigned char)(bg >> 16),
                     .bg_g = (unsigned char)(bg >> 8),
                     .bg_b = (unsigned char)bg,
                     .attr = (unsigned char)attr};
}

/* how light a colour is, 0-255 (Rec. 601 weights: enough to tell a dark
 * look from a light one) */
static int luma(uint32_t rgb) {
  return (int)((rgb >> 16 & 0xff) * 299 + (rgb >> 8 & 0xff) * 587 +
               (rgb & 0xff) * 114) /
         1000;
}

void ctui_wm_pagelook_roles(const CTUI_LOOK *look,
                            CTUI_CELL roles[CMARKUP_ROLES]) {
  uint32_t paper = ctui_wm_pagelook_rgb(look, CTUI_LOOK_GROOVE);
  uint32_t text = ctui_wm_pagelook_rgb(look, CTUI_LOOK_TEXT);
  uint32_t accent = ctui_wm_pagelook_rgb(look, CTUI_LOOK_ACCENT);
  uint32_t face = ctui_wm_pagelook_rgb(look, CTUI_LOOK_FACE);
  int dark = luma(paper) < 128;
  /* the accent moved toward the text until it reads on the paper (a
   * purple on near-black is too dim as text) */
  uint32_t ink = accent;

  for (int pct = 10; pct <= 60 && abs(luma(ink) - luma(paper)) < 110;
       pct += 10) {
    ink = ctui_wm_pagelook_mix(accent, dark ? 0xffffff : 0x000000, pct);
  }

  uint32_t dim = ctui_wm_pagelook_mix(text, paper, 45);
  uint32_t code_bg = dark ? ctui_wm_pagelook_mix(paper, face, 70)
                          : ctui_wm_pagelook_mix(paper, face, 40);
  /* the alerts and quote levels keep their meaning, toned to the paper */
  uint32_t note = dark ? 0x7aa7e0 : 0x1f5fa8;
  uint32_t tip = dark ? 0x7cc47c : 0x2e7d32;
  uint32_t warn = dark ? 0xe0c060 : 0x8a6d00;
  uint32_t caution = dark ? 0xe07a7a : 0xb03030;

  for (int r = 0; r < CMARKUP_ROLES; r++) {
    roles[r] = ctui_wm_pagelook_cell(text, paper, 0);
  }

  roles[CMARKUP_HEADING] = ctui_wm_pagelook_cell(ink, paper, 0);
  roles[CMARKUP_HEADING3] = ctui_wm_pagelook_cell(text, paper, 0);
  roles[CMARKUP_CODE] = ctui_wm_pagelook_cell(text, code_bg, 0);
  /* links as Netscape's pair: blue, purple once followed -- the accent's
   * ink where it is a purple (red and blue over green), else Netscape's */
  int accent_r = (int)(accent >> 16 & 0xff);
  int accent_g = (int)(accent >> 8 & 0xff);
  int accent_b = (int)(accent & 0xff);
  uint32_t purple = accent_r > accent_g + 30 && accent_b > accent_g + 30 ? ink
                    : dark ? 0xc090f0
                           : 0x551a8b;

  roles[CMARKUP_LINK] = ctui_wm_pagelook_cell(dark ? 0x80a8ff : 0x0000ee, paper,
                                              CTUI_ATTR_UNDERLINE);
  roles[CMARKUP_VISITED] =
      ctui_wm_pagelook_cell(purple, paper, CTUI_ATTR_UNDERLINE);
  roles[CMARKUP_MARK] = ctui_wm_pagelook_cell(ink, paper, 0);
  roles[CMARKUP_DIM] = ctui_wm_pagelook_cell(dim, paper, 0);
  roles[CMARKUP_NOTE] = ctui_wm_pagelook_cell(note, paper, 0);
  roles[CMARKUP_TIP] = ctui_wm_pagelook_cell(tip, paper, 0);
  roles[CMARKUP_IMPORTANT] = ctui_wm_pagelook_cell(ink, paper, 0);
  roles[CMARKUP_WARNING] = ctui_wm_pagelook_cell(warn, paper, 0);
  roles[CMARKUP_CAUTION] = ctui_wm_pagelook_cell(caution, paper, 0);
  roles[CMARKUP_QUOTE1] = ctui_wm_pagelook_cell(ink, paper, 0);
  roles[CMARKUP_QUOTE2] = ctui_wm_pagelook_cell(tip, paper, 0);
  roles[CMARKUP_QUOTE3] = ctui_wm_pagelook_cell(note, paper, 0);
  /* an author's colours: the same tones, cyan and magenta beside them */
  roles[CMARKUP_RED] = ctui_wm_pagelook_cell(caution, paper, 0);
  roles[CMARKUP_YELLOW] = ctui_wm_pagelook_cell(warn, paper, 0);
  roles[CMARKUP_GREEN] = ctui_wm_pagelook_cell(tip, paper, 0);
  roles[CMARKUP_CYAN] =
      ctui_wm_pagelook_cell(dark ? 0x6cc8c8 : 0x00796b, paper, 0);
  roles[CMARKUP_BLUE] = ctui_wm_pagelook_cell(note, paper, 0);
  roles[CMARKUP_MAGENTA] =
      ctui_wm_pagelook_cell(dark ? 0xd889c4 : 0x9c2f7e, paper, 0);
  /* a control's label: on the face, in the field (pagectl.h) */
  roles[CMARKUP_CONTROL] = ctui_wm_pagelook_cell(text, paper, 0);
  roles[CMARKUP_SEL] = ctui_wm_pagelook_cell(
      ctui_wm_pagelook_rgb(look, CTUI_LOOK_ACCENT_TEXT), accent, 0);
}
