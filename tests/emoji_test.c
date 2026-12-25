/* ctui-host's colour emoji (plugins/lock/emoji.c): fontconfig's colour
 * font, sequences HarfBuzz joins into one glyph (a skin tone, a flag, a
 * ZWJ family, a keycap, VS16) drawn in colour and fit into the cells,
 * what the font doesn't join or lacks refused. Against the system's
 * colour emoji font; skipped without one. */
#include "emoji.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* two cells of a 10 x 22 grid, the baseline at row 17 */
#define W 20
#define H 22
#define BASE 17

static uint32_t g_px[W * H];

static int draw(CTUI_WM_EMOJI *emoji, const uint32_t *cps, int count) {
  memset(g_px, 0xab, sizeof g_px);
  return ctui_wm_emoji_draw(emoji, cps, count, g_px, W, H, BASE);
}

/* the drawn pixels: how many have any alpha, whether one is coloured
 * (not grey), whether each colour stays within its alpha */
static void look(int *inked, int *coloured, int *premul) {
  *inked = *coloured = 0;
  *premul = 1;

  for (int i = 0; i < W * H; i++) {
    unsigned r = g_px[i] >> 24;
    unsigned g = g_px[i] >> 16 & 0xffu;
    unsigned b = g_px[i] >> 8 & 0xffu;
    unsigned a = g_px[i] & 0xffu;

    *inked += a != 0;
    *coloured |= a > 128 && (r != g || g != b);
    *premul &= r <= a && g <= a && b <= a;
  }
}

static uint64_t hash(void) {
  uint64_t h = 0xcbf29ce484222325ull;
  for (int i = 0; i < W * H; i++) {
    h = (h ^ g_px[i]) * 0x100000001b3ull;
  }

  return h;
}

static void test_draw(CTUI_WM_EMOJI *emoji) {
  static const uint32_t grin[] = {0x1f600};
  static const uint32_t thumb[] = {0x1f44d};
  static const uint32_t thumb_tone[] = {0x1f44d, 0x1f3fd};
  static const uint32_t flag[] = {0x1f1e9, 0x1f1ea};
  static const uint32_t family[] = {0x1f468, 0x200d, 0x1f469, 0x200d, 0x1f467};
  static const uint32_t man[] = {0x1f468};
  static const uint32_t heart[] = {0x2764, 0xfe0f};
  static const uint32_t keycap[] = {'1', 0xfe0f, 0x20e3};
  static const uint32_t unjoined[] = {0x1f600, 0x200d, 0x1f40d};
  static const uint32_t letter[] = {'A'};
  static const uint32_t han[] = {0x4e2d};
  int inked;
  int coloured;
  int premul;

  CTUI_TEST_ASSERT(draw(emoji, grin, 1) == 0, "😀 drawn");
  look(&inked, &coloured, &premul);
  CTUI_TEST_ASSERT(inked > W * H / 4 && coloured && premul,
                   "😀: %d of %d pixels inked, in colour, premultiplied", inked,
                   W * H);
  int top = H;
  int bottom = -1;
  int left = W;
  int right = -1;

  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) {
      if (g_px[y * W + x] & 0xffu) {
        top = y < top ? y : top;
        bottom = y > bottom ? y : bottom;
        left = x < left ? x : left;
        right = x > right ? x : right;
      }
    }
  }

  CTUI_TEST_ASSERT(
      right - left + 1 >= W - 4 && bottom < H && top >= 0 &&
          abs((W - 1 - right) - left) <= 1,
      "😀 fills the two cells across, centred (columns %d..%d, rows %d..%d)",
      left, right, top, bottom);

  CTUI_TEST_ASSERT(draw(emoji, thumb, 1) == 0, "👍 drawn");
  uint64_t plain = hash();

  CTUI_TEST_ASSERT(draw(emoji, thumb_tone, 2) == 0 && hash() != plain,
                   "👍🏽 one glyph of its own, not 👍's");
  CTUI_TEST_ASSERT(draw(emoji, man, 1) == 0, "👨 drawn");
  plain = hash();
  CTUI_TEST_ASSERT(draw(emoji, family, 5) == 0 && hash() != plain,
                   "👨‍👩‍👧 (a ZWJ family) one glyph, not 👨's");
  CTUI_TEST_ASSERT(draw(emoji, flag, 2) == 0,
                   "🇩🇪 (two regional indicators) one glyph");
  look(&inked, &coloured, &premul);
  CTUI_TEST_ASSERT(coloured && premul, "🇩🇪 in colour");
  CTUI_TEST_ASSERT(draw(emoji, heart, 2) == 0 && draw(emoji, keycap, 3) == 0,
                   "❤️ (VS16) and 1️⃣ (a keycap) drawn");

  /* (two indicators that aren't a flag, 🇦🇦, are joined too: Noto has a
   * glyph for an unknown pair) */
  CTUI_TEST_ASSERT(
      draw(emoji, unjoined, 3) == -1,
      "refused: 😀‍🐍, a ZWJ the font doesn't join (two glyphs)");
  int clear = 1;

  for (int i = 0; i < W * H; i++) {
    clear &= g_px[i] == 0;
  }

  CTUI_TEST_ASSERT(clear, "a refused one leaves the pixels cleared");
  CTUI_TEST_ASSERT(draw(emoji, letter, 1) == -1 && draw(emoji, han, 1) == -1,
                   "refused: A and 中 (not the colour font's)");

  /* one pixel, and a box bigger than the font's strike */
  uint32_t one = 0x12345678u;
  CTUI_TEST_ASSERT(ctui_wm_emoji_draw(emoji, grin, 1, &one, 1, 1, 0) == 0 &&
                       (one & 0xffu) != 0,
                   "😀 into one pixel (%08x)", one);
  enum { BIG = 300 };
  uint32_t *big = calloc(BIG * BIG, 4);
  int rc =
      big ? ctui_wm_emoji_draw(emoji, grin, 1, big, BIG, BIG, BIG * 3 / 4) : -1;
  int bin = 0;

  for (int i = 0; big && i < BIG * BIG; i++) {
    bin += (big[i] & 0xffu) != 0;
  }

  CTUI_TEST_ASSERT(rc == 0 && bin > BIG * BIG / 4,
                   "😀 enlarged to %dx%d: %d px inked", BIG, BIG, bin);
  free(big);
  CTUI_TEST_ASSERT(ctui_wm_emoji_draw(emoji, grin, 0, g_px, W, H, BASE) == -1 &&
                       ctui_wm_emoji_draw(emoji, grin, 1, g_px, 0, H, BASE) ==
                           -1,
                   "no codepoints, no width: refused");
}

int main(void) {
  CTUI_WM_EMOJI *emoji = ctui_wm_emoji_open();
  if (!emoji) {
    printf("  --  no colour emoji font: skipped\n");
    return ctui_test_summary();
  }

  printf("  --  %s\n", ctui_wm_emoji_file(emoji));
  test_draw(emoji);
  ctui_wm_emoji_free(emoji);
  CTUI_TEST_ASSERT(1, "freed");
  ctui_wm_emoji_free(NULL);

  return ctui_test_summary();
}
