#include "webview/pagelook.h"

#include <stdlib.h>

uint32_t ctui_wm_pagelook_rgb(const CTUI_WM_LOOK *l, int r) {
  const unsigned char *c = l->color[r];
  return (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
}

uint32_t ctui_wm_pagelook_mix(uint32_t a, uint32_t b, int pct) {
  uint32_t out = 0;
  for (int s = 16; s >= 0; s -= 8) {
    int x = (int)(a >> s & 0xff), y = (int)(b >> s & 0xff);
    out |= (uint32_t)(x + (y - x) * pct / 100) << s;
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
static int luma(uint32_t c) {
  return (int)((c >> 16 & 0xff) * 299 + (c >> 8 & 0xff) * 587 +
               (c & 0xff) * 114) /
         1000;
}

void ctui_wm_pagelook_roles(const CTUI_WM_LOOK *l,
                            CTUI_CELL roles[CTUI_WM_MARKUP_ROLES]) {
  uint32_t paper = ctui_wm_pagelook_rgb(l, CTUI_WM_LOOK_GROOVE);
  uint32_t text = ctui_wm_pagelook_rgb(l, CTUI_WM_LOOK_TEXT);
  uint32_t accent = ctui_wm_pagelook_rgb(l, CTUI_WM_LOOK_ACCENT);
  uint32_t face = ctui_wm_pagelook_rgb(l, CTUI_WM_LOOK_FACE);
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
  uint32_t note = dark ? 0x7aa7e0 : 0x1f5fa8, tip = dark ? 0x7cc47c : 0x2e7d32,
           warn = dark ? 0xe0c060 : 0x8a6d00,
           caution = dark ? 0xe07a7a : 0xb03030;
  for (int r = 0; r < CTUI_WM_MARKUP_ROLES; r++) {
    roles[r] = ctui_wm_pagelook_cell(text, paper, 0);
  }
  roles[CTUI_WM_MARKUP_HEADING] = ctui_wm_pagelook_cell(ink, paper, 0);
  roles[CTUI_WM_MARKUP_HEADING3] = ctui_wm_pagelook_cell(text, paper, 0);
  roles[CTUI_WM_MARKUP_CODE] = ctui_wm_pagelook_cell(text, code_bg, 0);
  /* links as Netscape's pair: blue, purple once followed -- the accent's
   * ink where it is a purple (red and blue over green), else Netscape's */
  int ar = (int)(accent >> 16 & 0xff), ag = (int)(accent >> 8 & 0xff),
      ab = (int)(accent & 0xff);
  uint32_t purple = ar > ag + 30 && ab > ag + 30 ? ink
                    : dark                       ? 0xc090f0
                                                 : 0x551a8b;
  roles[CTUI_WM_MARKUP_LINK] = ctui_wm_pagelook_cell(
      dark ? 0x80a8ff : 0x0000ee, paper, CTUI_ATTR_UNDERLINE);
  roles[CTUI_WM_MARKUP_VISITED] =
      ctui_wm_pagelook_cell(purple, paper, CTUI_ATTR_UNDERLINE);
  roles[CTUI_WM_MARKUP_MARK] = ctui_wm_pagelook_cell(ink, paper, 0);
  roles[CTUI_WM_MARKUP_DIM] = ctui_wm_pagelook_cell(dim, paper, 0);
  roles[CTUI_WM_MARKUP_NOTE] = ctui_wm_pagelook_cell(note, paper, 0);
  roles[CTUI_WM_MARKUP_TIP] = ctui_wm_pagelook_cell(tip, paper, 0);
  roles[CTUI_WM_MARKUP_IMPORTANT] = ctui_wm_pagelook_cell(ink, paper, 0);
  roles[CTUI_WM_MARKUP_WARNING] = ctui_wm_pagelook_cell(warn, paper, 0);
  roles[CTUI_WM_MARKUP_CAUTION] = ctui_wm_pagelook_cell(caution, paper, 0);
  roles[CTUI_WM_MARKUP_QUOTE1] = ctui_wm_pagelook_cell(ink, paper, 0);
  roles[CTUI_WM_MARKUP_QUOTE2] = ctui_wm_pagelook_cell(tip, paper, 0);
  roles[CTUI_WM_MARKUP_QUOTE3] = ctui_wm_pagelook_cell(note, paper, 0);
  /* an author's colours: the same tones, cyan and magenta beside them */
  roles[CTUI_WM_MARKUP_RED] = ctui_wm_pagelook_cell(caution, paper, 0);
  roles[CTUI_WM_MARKUP_YELLOW] = ctui_wm_pagelook_cell(warn, paper, 0);
  roles[CTUI_WM_MARKUP_GREEN] = ctui_wm_pagelook_cell(tip, paper, 0);
  roles[CTUI_WM_MARKUP_CYAN] =
      ctui_wm_pagelook_cell(dark ? 0x6cc8c8 : 0x00796b, paper, 0);
  roles[CTUI_WM_MARKUP_BLUE] = ctui_wm_pagelook_cell(note, paper, 0);
  roles[CTUI_WM_MARKUP_MAGENTA] =
      ctui_wm_pagelook_cell(dark ? 0xd889c4 : 0x9c2f7e, paper, 0);
  /* a control's label: on the face, in the field (pagectl.h) */
  roles[CTUI_WM_MARKUP_CONTROL] = ctui_wm_pagelook_cell(text, paper, 0);
  roles[CTUI_WM_MARKUP_SEL] = ctui_wm_pagelook_cell(
      ctui_wm_pagelook_rgb(l, CTUI_WM_LOOK_ACCENT_TEXT), accent, 0);
}
