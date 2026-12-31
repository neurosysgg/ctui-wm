/* ctui-term's pane (notes/terminal.md t1): libghostty-vt's screen as
 * ctui cells (text, colours, attributes, wide glyphs, the cursor, a
 * resize), the keys and the mouse as the program asked for them (legacy,
 * the kitty keyboard protocol, SGR), replies to queries, scrollback, and
 * a real program on a pty */
#define _GNU_SOURCE

#include "term/pty.h"
#include "term/termglide.h"
#include "term/vt.h"

#include "ctui.h"
#include "ctui_test.h"
#include "look/png.h"
#include "look/remote.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static char replies[1024];
static size_t nreplies;
static char title[256];

static void on_reply(void *ctx, const void *data, size_t len) {
  (void)ctx;
  if (nreplies + len < sizeof replies) {
    memcpy(replies + nreplies, data, len);
    nreplies += len;
    replies[nreplies] = '\0';
  }
}

static void on_title(void *ctx, const char *text) {
  (void)ctx;
  snprintf(title, sizeof title, "%s", text);
}

static CTUI_WM_TERM_VT *mk(int rows, int cols, size_t lines) {
  CTUI_WM_TERM_VT_HOOKS h = {on_reply, on_title, NULL, NULL, NULL};
  CTUI_WM_TERM_VT *vt = ctui_wm_term_vt_new(rows, cols, lines, NULL, &h);

  if (!vt) {
    fprintf(stderr, "no terminal\n");
    exit(1);
  }

  return vt;
}

static void feed(CTUI_WM_TERM_VT *vt, const char *text) {
  ctui_wm_term_vt_feed(vt, text, strlen(text));
}

static const CTUI_CELL *cells(CTUI_WM_TERM_VT *vt, int *crow, int *ccol) {
  int changed;
  return ctui_wm_term_vt_cells(vt, &changed, crow, ccol);
}

static void test_text(void) {
  CTUI_WM_TERM_VT *vt = mk(4, 20, 100);
  feed(vt, "hello\r\nworld");
  char text[512];

  ctui_wm_term_vt_text(vt, text, sizeof text);
  CTUI_TEST_ASSERT(strcmp(text, "hello\nworld\n\n\n") == 0,
                   "its text, a line a row (%s)", text);
  int corner;
  int cc;
  int changed;
  ctui_wm_term_vt_cells(vt, &changed, &corner, &cc);
  CTUI_TEST_ASSERT(corner == 1 && cc == 5, "the cursor after the text (%d,%d)",
                   corner, cc);
  ctui_wm_term_vt_cells(vt, &changed, &corner, &cc);
  CTUI_TEST_ASSERT(!changed, "nothing changed: no rows redrawn");
  feed(vt, "\x1b[?25l");
  ctui_wm_term_vt_cells(vt, &changed, &corner, &cc);
  CTUI_TEST_ASSERT(corner == -1 && cc == -1, "a hidden cursor isn't drawn");

  /* a split UTF-8 sequence and a wide glyph */
  feed(vt, "\x1b[H\x1b[2J\xe6\x97");
  feed(vt, "\xa5x");
  const CTUI_CELL *cell = cells(vt, &corner, &cc);

  CTUI_TEST_ASSERT(cell[0].ch == 0x65e5 && cell[1].ch == CTUI_CELL_CONT &&
                       cell[2].ch == 'x',
                   "a wide glyph cut between writes: its cell, its tail, "
                   "then x (%x %x %x)",
                   cell[0].ch, cell[1].ch, cell[2].ch);
  /* a cluster: e + combining acute */
  feed(vt, "\x1b[2;1He\xcc\x81!");
  cell = cells(vt, &corner, &cc);
  int count = 0;
  const uint32_t *clusters = ctui_cell_cluster(cell[20].ch, &count);

  CTUI_TEST_ASSERT(clusters && count == 2 && clusters[0] == 'e' &&
                       clusters[1] == 0x301 && cell[21].ch == '!',
                   "a grapheme cluster as one of ctui's clusters");
  /* emoji sequences (grapheme clustering on): 👍🏽, then 🇩🇪, then ❤️,
   * each a cluster two cells wide */
  feed(vt, "\x1b[3;1H\xf0\x9f\x91\x8d\xf0\x9f\x8f\xbd"
           "\xf0\x9f\x87\xa9\xf0\x9f\x87\xaa\xe2\x9d\xa4\xef\xb8\x8f|");
  cell = cells(vt, &corner, &cc);
  const uint32_t *thumb = ctui_cell_cluster(cell[40].ch, &count);
  int field_count = 0;
  int new_h = 0;
  const uint32_t *family = ctui_cell_cluster(cell[42].ch, &field_count);
  const uint32_t *h = ctui_cell_cluster(cell[44].ch, &new_h);

  CTUI_TEST_ASSERT(thumb && count == 2 && thumb[1] == 0x1f3fd &&
                       cell[41].ch == CTUI_CELL_CONT && family &&
                       field_count == 2 && family[0] == 0x1f1e9 &&
                       cell[43].ch == CTUI_CELL_CONT && h && new_h == 2 &&
                       h[0] == 0x2764 && cell[45].ch == CTUI_CELL_CONT &&
                       cell[46].ch == '|',
                   "👍🏽, 🇩🇪, ❤️: a cluster each, two cells wide (%x %x %x %x)",
                   cell[40].ch, cell[42].ch, cell[44].ch, cell[46].ch);
  ctui_wm_term_vt_free(vt);
}

static void test_style(void) {
  CTUI_WM_TERM_VT *vt = mk(2, 10, 0);
  feed(vt, "\x1b[1;3;4;9mA\x1b[0m\x1b[38;2;10;20;30mB\x1b[0m"
           "\x1b[38;2;1;2;3;48;2;4;5;6mC\x1b[0m\x1b[2mD\x1b[0;7mE\x1b[0mF");
  int corner;
  int cc;
  const CTUI_CELL *cell = cells(vt, &corner, &cc);

  CTUI_TEST_ASSERT(cell[0].attr == (CTUI_ATTR_BOLD | CTUI_ATTR_ITALIC |
                                    CTUI_ATTR_UNDERLINE | CTUI_ATTR_STRIKE),
                   "bold, italic, underline and strike (%x)", cell[0].attr);
  CTUI_TEST_ASSERT(cell[1].color_mode == CTUI_COLOR_MODE_RGB_FG &&
                       cell[1].fg_r == 10 && cell[1].fg_g == 20 &&
                       cell[1].fg_b == 30 && cell[1].bg == CTUI_COLOR_DEFAULT,
                   "a truecolour fg over the default bg");
  CTUI_TEST_ASSERT(cell[2].color_mode == CTUI_COLOR_MODE_RGB &&
                       cell[2].fg_b == 3 && cell[2].bg_r == 4 &&
                       cell[2].bg_b == 6,
                   "a truecolour fg and bg");
  CTUI_TEST_ASSERT(cell[3].attr == CTUI_ATTR_DIM, "faint is dim");
  CTUI_TEST_ASSERT(cell[4].color_mode == CTUI_COLOR_MODE_RGB,
                   "inverse: the default colours swapped, as RGB");
  CTUI_TEST_ASSERT(cell[5].color_mode == CTUI_COLOR_MODE_BASIC &&
                       cell[5].fg == CTUI_COLOR_DEFAULT && cell[5].attr == 0,
                   "plain text in the default colours");

  char text[128];
  ctui_wm_term_vt_text(vt, text, sizeof text);
  CTUI_TEST_ASSERT(strcmp(text, "ABCDEF\n\n") == 0, "the styled text (%s)",
                   text);
  feed(vt, "\r\n\x1b[31mred\x1b[0m x");
  ctui_wm_term_vt_text(vt, text, sizeof text);
  CTUI_TEST_ASSERT(strcmp(text, "ABCDEF\nred x\n") == 0,
                   "a space after a styled run stays (%s)", text);
  cell = cells(vt, &corner, &cc);
  CTUI_TEST_ASSERT(
      cell[13].ch == ' ' && cell[13].color_mode == CTUI_COLOR_MODE_BASIC,
      "the space a plain cell (%x mode %d)", cell[13].ch, cell[13].color_mode);

  /* underlines' styles (4:N) and their colour (58) */
  CTUI_WM_TERM_VT *term_vt = mk(1, 8, 0);
  feed(term_vt, "\x1b[4:3;58;2;255;0;0ma\x1b[4:2;58;5;33mb\x1b[4:4;59mc"
                "\x1b[4:5md\x1b[4me\x1b[0mf");
  cell = cells(term_vt, &corner, &cc);
  CTUI_TEST_ASSERT(cell[0].attr == CTUI_ATTR_UL(CTUI_UL_CURLY) &&
                       cell[0].ul_mode == CTUI_COLOR_MODE_RGB &&
                       cell[0].ul_r == 255 && cell[0].ul_g == 0,
                   "curly in red (%x, mode %d)", cell[0].attr, cell[0].ul_mode);
  CTUI_TEST_ASSERT(cell[1].attr == CTUI_ATTR_UL(CTUI_UL_DOUBLE) &&
                       cell[1].ul_mode == CTUI_COLOR_MODE_256 &&
                       cell[1].ul_r == 33,
                   "double in 256's 33");
  CTUI_TEST_ASSERT(cell[2].attr == CTUI_ATTR_UL(CTUI_UL_DOTTED) &&
                       cell[2].ul_mode == 0 &&
                       cell[3].attr == CTUI_ATTR_UL(CTUI_UL_DASHED) &&
                       cell[4].attr == CTUI_ATTR_UNDERLINE && cell[5].attr == 0,
                   "dotted in the text's colour (59), dashed, single, none");
  ctui_wm_term_vt_free(term_vt);

  /* the look's palette: index 1 resolved to its colour */
  uint32_t pal[18];
  for (int i = 0; i < 18; i++) {
    pal[i] = 0x010101u * (uint32_t)i;
  }

  pal[1] = 0xc04040;
  CTUI_WM_TERM_VT *plain = ctui_wm_term_vt_new(1, 4, 0, pal, NULL);

  CTUI_TEST_ASSERT(plain != NULL, "a terminal in the look's palette");
  if (plain) {
    feed(plain, "\x1b[31mR");
    cell = cells(plain, &corner, &cc);
    CTUI_TEST_ASSERT(cell[0].color_mode == CTUI_COLOR_MODE_RGB_FG &&
                         cell[0].fg_r == 0xc0 && cell[0].fg_g == 0x40,
                     "red is the look's red");
    ctui_wm_term_vt_free(plain);
  }

  ctui_wm_term_vt_free(vt);
}

static void test_resize_scrollback(void) {
  CTUI_WM_TERM_VT *vt = mk(3, 10, 100);
  for (int i = 0; i < 10; i++) {
    char line[16];
    snprintf(line, sizeof line, "line %d\r\n", i);
    feed(vt, line);
  }

  char text[512];
  ctui_wm_term_vt_text(vt, text, sizeof text);
  CTUI_TEST_ASSERT(strcmp(text, "line 8\nline 9\n\n") == 0,
                   "the last lines on screen (%s)", text);
  ctui_wm_term_vt_scroll(vt, -2);
  ctui_wm_term_vt_text(vt, text, sizeof text);
  CTUI_TEST_ASSERT(strcmp(text, "line 6\nline 7\nline 8\n") == 0,
                   "scrolled back two rows (%s)", text);
  /* a hi-res wheel or a touchpad: a line per 40 */
  CTUI_MOUSE_EVENT_DATA mouse = {
      .action = CTUI_MOUSE_SCROLL, .button = -1, .scroll_y = -30};
  int scrolled = 0;
  char mouse_out[64];
  ctui_wm_term_vt_mouse(vt, &mouse, 0, 0, -1, -1, 8, 16, &scrolled, mouse_out,
                        sizeof mouse_out);
  int short_of_a_line = scrolled;
  ctui_wm_term_vt_mouse(vt, &mouse, 0, 0, -1, -1, 8, 16, &scrolled, mouse_out,
                        sizeof mouse_out);
  ctui_wm_term_vt_text(vt, text, sizeof text);
  CTUI_TEST_ASSERT(!short_of_a_line && scrolled &&
                       strcmp(text, "line 5\nline 6\nline 7\n") == 0,
                   "30 then 30 up: one line back (%s)", text);
  CTUI_KEYPRESS_EVENT_DATA data = {.type = CTUI_KEY_CHAR, .ch = 'a'};
  char out[64];

  ctui_wm_term_vt_key(vt, &data, 0, out, sizeof out);
  ctui_wm_term_vt_text(vt, text, sizeof text);
  CTUI_TEST_ASSERT(strcmp(text, "line 8\nline 9\n\n") == 0,
                   "typing brings the view back down (%s)", text);
  CTUI_TEST_ASSERT(ctui_wm_term_vt_resize(vt, 5, 20, 8, 16) == 0,
                   "resized to 20x5");
  int corner;
  int cc;
  cells(vt, &corner, &cc);
  ctui_wm_term_vt_text(vt, text, sizeof text);
  CTUI_TEST_ASSERT(
      strstr(text, "line 9\n") != NULL && strstr(text, "line 6\n") != NULL,
      "the history comes back down into a taller screen (%s)", text);
  ctui_wm_term_vt_free(vt);
}

/* the view between rows (notes/mouse.md s4): how far back it is, the row
 * below it, and the glide's easing */
static void test_glide(void) {
  CTUI_WM_TERM_VT *vt = mk(3, 10, 100);
  for (int i = 0; i < 10; i++) {
    char line[16];
    snprintf(line, sizeof line, "line %d\r\n", i);
    feed(vt, line);
  }

  int corner;
  int cc;
  int most = -1;

  cells(vt, &corner, &cc);
  CTUI_TEST_ASSERT(ctui_wm_term_vt_back(vt, &most) == 0 && most == 8 &&
                       ctui_wm_term_vt_below(vt) == NULL,
                   "at the bottom: none back (8 at most), no row below (%d)",
                   most);
  ctui_wm_term_vt_scroll(vt, -3);
  cells(vt, &corner, &cc);
  const CTUI_CELL *below = ctui_wm_term_vt_below(vt);

  CTUI_TEST_ASSERT(ctui_wm_term_vt_back(vt, NULL) == 3 && below &&
                       below[0].ch == 'l' && below[5].ch == '8',
                   "3 back: the row below the screen is line 8's");
  ctui_wm_term_vt_scroll(vt, 3);
  cells(vt, &corner, &cc);
  CTUI_TEST_ASSERT(ctui_wm_term_vt_below(vt) == NULL, "down again: none below");
  ctui_wm_term_vt_free(vt);

  /* a click up at 20 px a row: 3 rows (60 px) back, eased there */
  CTUI_WM_TERM_GLIDE glide = {0};
  uint64_t clock_ns = 1000000000ull;
  ctui_wm_term_glide_wheel(&glide, -120, 20, 50, clock_ns);
  int back = 0;
  int dy = 0;
  int moving =
      ctui_wm_term_glide_step(&glide, clock_ns + 25000000ull, 20, &back, &dy);
  CTUI_TEST_ASSERT(moving && glide.pos > 37 && glide.pos < 39 && back == 2 &&
                       dy == back * 20 - (int)(glide.pos + 0.5),
                   "25 ms on (one time constant): ~63 %% of the way (%.1f px), "
                   "2 rows back drawn %d px up",
                   glide.pos, dy);
  int steps = 0;

  for (; ctui_wm_term_glide_step(
           &glide, clock_ns + 25000000ull + 7000000ull * (uint64_t)(steps + 1),
           20, &back, &dy);
       steps++) {
  }

  CTUI_TEST_ASSERT(
      back == 3 && dy == 0 && steps < 30,
      "then there: 3 rows back, no pixels over, settled (%d steps)", steps);
  /* an eighth of a click (a hi-res wheel) down: 7.5 px nearer */
  ctui_wm_term_glide_wheel(&glide, 15, 20, 50, clock_ns);

  for (int i = 1; ctui_wm_term_glide_step(
           &glide, clock_ns + 7000000ull * (uint64_t)i, 20, &back, &dy);
       i++) {
  }

  CTUI_TEST_ASSERT(
      back == 3 && dy == 7,
      "an eighth of a click down: 52.5 px back, 3 rows drawn 7 px up "
      "(%d, %d)",
      back, dy);
  ctui_wm_term_glide_wheel(&glide, 120 * 100, 20, 50, clock_ns);
  CTUI_TEST_ASSERT(glide.to == 0, "past the bottom: held at it");
  ctui_wm_term_glide_wheel(&glide, -120 * 100, 20, 50, clock_ns);
  CTUI_TEST_ASSERT(glide.to == 1000,
                   "past the top: held at the history's 50 rows");
  ctui_wm_term_glide_sync(&glide, 4, 20);
  CTUI_TEST_ASSERT(!ctui_wm_term_glide_moving(&glide) && glide.back == 4 &&
                       glide.pos == 80,
                   "moved by something else: settled where it is");
}

static size_t key(CTUI_WM_TERM_VT *vt, CTUI_KEYTYPE key_type, uint32_t ch,
                  unsigned mods, char *out) {
  CTUI_KEYPRESS_EVENT_DATA data = {.type = key_type, .ch = ch, .mods = mods};
  size_t len = ctui_wm_term_vt_key(vt, &data, 0, out, 64);

  out[len] = '\0';
  return len;
}

static void test_keys(void) {
  CTUI_WM_TERM_VT *vt = mk(2, 10, 0);
  char out[65];

  key(vt, CTUI_KEY_CHAR, 'a', 0, out);
  CTUI_TEST_ASSERT(strcmp(out, "a") == 0, "a types a");
  key(vt, CTUI_KEY_CHAR, 0x03, 0, out);
  CTUI_TEST_ASSERT(strcmp(out, "\x03") == 0, "ctrl+c's byte stays ctrl+c");
  key(vt, CTUI_KEY_CHAR, 'x', CTUI_MOD_ALT, out);
  CTUI_TEST_ASSERT(strcmp(out, "\x1bx") == 0, "alt+x is ESC x");
  key(vt, CTUI_KEY_UP, 0, 0, out);
  CTUI_TEST_ASSERT(strcmp(out, "\x1b[A") == 0, "up, normal cursor keys");
  feed(vt, "\x1b[?1h");
  key(vt, CTUI_KEY_UP, 0, 0, out);
  CTUI_TEST_ASSERT(strcmp(out, "\x1bOA") == 0, "up, application cursor keys");
  key(vt, CTUI_KEY_UP, 0, CTUI_MOD_CTRL, out);
  CTUI_TEST_ASSERT(strcmp(out, "\x1b[1;5A") == 0, "ctrl+up");
  key(vt, CTUI_KEY_CHAR, 0x7f, 0, out);
  CTUI_TEST_ASSERT(strcmp(out, "\x7f") == 0, "backspace is DEL");
  key(vt, CTUI_KEY_F5, 0, 0, out);
  CTUI_TEST_ASSERT(strcmp(out, "\x1b[15~") == 0, "F5 (%s)", out + 1);
  key(vt, CTUI_KEY_BACKTAB, 0, 0, out);
  CTUI_TEST_ASSERT(strcmp(out, "\x1b[Z") == 0, "shift+tab");
  key(vt, CTUI_KEY_CHAR, 0xe9, 0, out);
  CTUI_TEST_ASSERT(strcmp(out, "\xc3\xa9") == 0, "é types its UTF-8");
  key(vt, CTUI_KEY_CHAR, 'A', 0, out);
  CTUI_TEST_ASSERT(strcmp(out, "A") == 0, "A types A");

  /* the program asks for the kitty protocol's disambiguation */
  feed(vt, "\x1b[>1u");
  key(vt, CTUI_KEY_ENTER, 0, CTUI_MOD_CTRL, out);
  CTUI_TEST_ASSERT(strcmp(out, "\x1b[13;5u") == 0, "ctrl+enter as CSI u (%s)",
                   out + 1);
  key(vt, CTUI_KEY_CHAR, 0x03, 0, out);
  CTUI_TEST_ASSERT(strcmp(out, "\x1b[99;5u") == 0, "ctrl+c as CSI u (%s)",
                   out + 1);
  key(vt, CTUI_KEY_ESC, 0, 0, out);
  CTUI_TEST_ASSERT(strcmp(out, "\x1b[27u") == 0, "ESC as CSI u (%s)", out + 1);
  key(vt, CTUI_KEY_CHAR, 'a', 0, out);
  CTUI_TEST_ASSERT(strcmp(out, "a") == 0, "text stays text");
  /* releases, once asked for (flags 2) */
  feed(vt, "\x1b[=3;1u");
  CTUI_KEYPRESS_EVENT_DATA data = {.type = CTUI_KEY_CHAR, .ch = 'a'};
  size_t len = ctui_wm_term_vt_key(vt, &data, 1, out, 64);

  out[len] = '\0';
  CTUI_TEST_ASSERT(strcmp(out, "\x1b[97;1:3u") == 0, "a let go (%s)", out + 1);
  ctui_wm_term_vt_free(vt);
}

static void test_mouse_replies(void) {
  CTUI_WM_TERM_VT *vt = mk(5, 20, 100);
  char out[64];
  int scrolled = 0;
  CTUI_MOUSE_EVENT_DATA mouse = {.action = CTUI_MOUSE_PRESS, .button = 0};
  size_t len = ctui_wm_term_vt_mouse(vt, &mouse, 2, 3, -1, -1, 8, 16, &scrolled,
                                     out, sizeof out);

  CTUI_TEST_ASSERT(len == 0 && !scrolled,
                   "a click goes nowhere while the program doesn't track");
  feed(vt, "\x1b[?1000h\x1b[?1006h");
  len = ctui_wm_term_vt_mouse(vt, &mouse, 2, 3, -1, -1, 8, 16, &scrolled, out,
                              sizeof out);
  out[len] = '\0';
  CTUI_TEST_ASSERT(strcmp(out, "\x1b[<0;4;3M") == 0,
                   "an SGR press at column 4, row 3 (%s)", out + 1);
  mouse.action = CTUI_MOUSE_SCROLL_UP;
  mouse.button = -1;
  len = ctui_wm_term_vt_mouse(vt, &mouse, 0, 0, -1, -1, 8, 16, &scrolled, out,
                              sizeof out);
  out[len] = '\0';
  CTUI_TEST_ASSERT(strcmp(out, "\x1b[<64;1;1M") == 0, "the wheel up (%s)",
                   out + 1);
  /* a hi-res wheel: a report per click's worth, several at once */
  mouse.action = CTUI_MOUSE_SCROLL;
  mouse.scroll_y = 90;
  len = ctui_wm_term_vt_mouse(vt, &mouse, 0, 0, -1, -1, 8, 16, &scrolled, out,
                              sizeof out);
  CTUI_TEST_ASSERT(len == 0 && !scrolled, "three eighths of a click: nothing");
  mouse.scroll_y = 150;
  len = ctui_wm_term_vt_mouse(vt, &mouse, 0, 0, -1, -1, 8, 16, &scrolled, out,
                              sizeof out);
  out[len] = '\0';
  CTUI_TEST_ASSERT(strcmp(out, "\x1b[<65;1;1M\x1b[<65;1;1M") == 0,
                   "two clicks' worth: two wheel downs (%s)", out + 1);

  feed(vt, "\x1b[c");
  CTUI_TEST_ASSERT(nreplies > 0 && strncmp(replies, "\x1b[?", 3) == 0,
                   "primary device attributes answered (%s)", replies + 1);
  nreplies = 0;
  feed(vt, "\x1b[6n");
  CTUI_TEST_ASSERT(strcmp(replies, "\x1b[1;1R") == 0,
                   "the cursor position reported (%s)", replies + 1);
  feed(vt, "\x1b]2;my title\x07");
  CTUI_TEST_ASSERT(strcmp(title, "my title") == 0, "the title (%s)", title);
  ctui_wm_term_vt_free(vt);
}

static int read_until(int fd, CTUI_WM_TERM_VT *vt, const char *want) {
  char text[2048];
  for (int i = 0; i < 300; i++) {
    struct pollfd poll_fd = {fd, POLLIN, 0};
    if (poll(&poll_fd, 1, 10) > 0) {
      char buf[4096];
      ssize_t got = read(fd, buf, sizeof buf);

      if (got > 0) {
        ctui_wm_term_vt_feed(vt, buf, (size_t)got);
      }

      else if (got == 0 || (got < 0 && errno != EAGAIN)) {
        break;
      }
    }

    ctui_wm_term_vt_text(vt, text, sizeof text);
    if (strstr(text, want)) {
      return 1;
    }
  }

  return 0;
}

static void test_pty(void) {
  CTUI_WM_TERM_VT *vt = mk(6, 40, 100);
  pid_t pid = 0;
  char *argv[] = {"sh", "-c",
                  "stty size; printf '%s\\n' \"$TERM:$TERM_PROGRAM\"; read l; "
                  "echo got:$l",
                  NULL};
  int fd = ctui_wm_term_pty_spawn(argv, "/", NULL, 6, 40, 8, 16, &pid);

  CTUI_TEST_ASSERT(fd >= 0 && pid > 0, "sh on a pty");
  CTUI_TEST_ASSERT(read_until(fd, vt, "6 40"), "it sees a 40x6 terminal");
  CTUI_TEST_ASSERT(read_until(fd, vt, "xterm-256color:ctui-term"),
                   "TERM and TERM_PROGRAM set");
  char out[64];
  size_t len = key(vt, CTUI_KEY_CHAR, 'h', 0, out);

  len += key(vt, CTUI_KEY_CHAR, 'i', 0, out + len);
  len += key(vt, CTUI_KEY_ENTER, 0, 0, out + len);
  CTUI_TEST_ASSERT(ctui_wm_term_pty_write(fd, out, len) == (long)len,
                   "keys written to it");
  CTUI_TEST_ASSERT(read_until(fd, vt, "got:hi"), "it read them");
  int st = 0;

  waitpid(pid, &st, 0);
  CTUI_TEST_ASSERT(WIFEXITED(st) && WEXITSTATUS(st) == 0, "it ended well");
  close(fd);
  ctui_wm_term_vt_free(vt);
}

static void test_select(void) {
  CTUI_WM_TERM_VT *vt = mk(4, 20, 100);
  feed(vt, "hello world\r\nsecond line");
  size_t len = 0;
  CTUI_TEST_ASSERT(ctui_wm_term_vt_selection(vt, &len) == NULL,
                   "nothing selected yet");
  uint64_t clock_ns = 1000000000u;

  ctui_wm_term_vt_select(vt, CTUI_WM_TERM_SEL_PRESS, 0, 0, -1, -1, 10, 20,
                         clock_ns);
  /* a cell counts once the pointer is past its middle, as in kitty: the
   * drag ends at o's right edge */
  ctui_wm_term_vt_select(vt, CTUI_WM_TERM_SEL_DRAG, 0, 4, 48, 10, 10, 20,
                         clock_ns);
  ctui_wm_term_vt_select(vt, CTUI_WM_TERM_SEL_RELEASE, 0, 4, 48, 10, 10, 20,
                         clock_ns);
  char *text = ctui_wm_term_vt_selection(vt, &len);

  CTUI_TEST_ASSERT(text && strcmp(text, "hello") == 0 && len == 5,
                   "a drag over hello (%s)", text ? text : "-");
  free(text);
  int corner;
  int cc;
  cells(vt, &corner, &cc);

  const unsigned char *mask = ctui_wm_term_vt_marks(vt);
  CTUI_TEST_ASSERT(mask[0] == CTUI_WM_TERM_MARK_SELECTED &&
                       mask[4] == CTUI_WM_TERM_MARK_SELECTED &&
                       mask[5] == CTUI_WM_TERM_MARK_NONE,
                   "its cells marked, the rest not");

  /* a double click on "world": the word */
  clock_ns += 2000000000u;
  for (int i = 0; i < 2; i++) {
    ctui_wm_term_vt_select(vt, CTUI_WM_TERM_SEL_PRESS, 0, 7, -1, -1, 10, 20,
                           clock_ns + (uint64_t)i * 100000000u);
    ctui_wm_term_vt_select(vt, CTUI_WM_TERM_SEL_RELEASE, 0, 7, -1, -1, 10, 20,
                           clock_ns + (uint64_t)i * 100000000u);
  }

  text = ctui_wm_term_vt_selection(vt, &len);
  CTUI_TEST_ASSERT(text && strcmp(text, "world") == 0,
                   "a double click: a word (%s)", text ? text : "-");
  free(text);
  /* across two lines */
  clock_ns += 2000000000u;
  ctui_wm_term_vt_select(vt, CTUI_WM_TERM_SEL_PRESS, 0, 6, -1, -1, 10, 20,
                         clock_ns);
  ctui_wm_term_vt_select(vt, CTUI_WM_TERM_SEL_DRAG, 1, 5, 58, 30, 10, 20,
                         clock_ns);
  text = ctui_wm_term_vt_selection(vt, &len);
  CTUI_TEST_ASSERT(text && strcmp(text, "world\nsecond") == 0,
                   "over a line's end (%s)", text ? text : "-");
  free(text);
  ctui_wm_term_vt_select_clear(vt);
  CTUI_TEST_ASSERT(ctui_wm_term_vt_selection(vt, &len) == NULL, "cleared");
  ctui_wm_term_vt_free(vt);
}

static void test_paste_focus_pointer(void) {
  CTUI_WM_TERM_VT *vt = mk(4, 20, 100);
  char text[] = "a\nb\x1b";
  char *out = NULL;
  size_t len = ctui_wm_term_vt_paste(vt, text, strlen(text), &out);

  CTUI_TEST_ASSERT(len == 4 && out && memcmp(out, "a\rb ", 4) == 0,
                   "a plain paste: newlines as CR, ESC blanked");
  free(out);
  feed(vt, "\x1b[?2004h");
  char text2[] = "ls";

  len = ctui_wm_term_vt_paste(vt, text2, 2, &out);
  CTUI_TEST_ASSERT(len == 14 && out &&
                       memcmp(out, "\x1b[200~ls\x1b[201~", 14) == 0,
                   "a bracketed paste");
  free(out);
  char out_text[16];

  CTUI_TEST_ASSERT(ctui_wm_term_vt_focus(vt, 1, out_text, sizeof out_text) == 0,
                   "no focus reports unless asked");
  feed(vt, "\x1b[?1004h");
  len = ctui_wm_term_vt_focus(vt, 0, out_text, sizeof out_text);
  CTUI_TEST_ASSERT(len == 3 && memcmp(out_text, "\x1b[O", 3) == 0,
                   "the focus lost");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_vt_pointer(vt), "text") == 0,
                   "the I-beam over text");
  feed(vt, "\x1b]22;pointer\x1b\\");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_vt_pointer(vt), "pointer") == 0,
                   "OSC 22's hand (%s)", ctui_wm_term_vt_pointer(vt));
  /* kitty's form, which ctui's apps send: "=" sets the shape */
  feed(vt, "\x1b]22;=grab\x1b\\");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_vt_pointer(vt), "grab") == 0,
                   "OSC 22 =grab (%s)", ctui_wm_term_vt_pointer(vt));
  feed(vt, "\x1b]22;=default\x1b\\");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_vt_pointer(vt), "text") == 0,
                   "OSC 22 =default: the terminal's own (%s)",
                   ctui_wm_term_vt_pointer(vt));
  feed(vt, "\x1b]2");
  feed(vt, "2;=col-res");
  feed(vt, "ize\x1b\\");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_vt_pointer(vt), "col-resize") == 0,
                   "OSC 22 split over three reads (%s)",
                   ctui_wm_term_vt_pointer(vt));
  feed(vt, "\x1b]22;>grabbing,grab\x07");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_vt_pointer(vt), "grabbing") == 0,
                   "a push, its fallbacks dropped (%s)",
                   ctui_wm_term_vt_pointer(vt));
  feed(vt, "\x1b]22;<\x1b\\");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_vt_pointer(vt), "text") == 0,
                   "a pop: the terminal's own (%s)",
                   ctui_wm_term_vt_pointer(vt));
  feed(vt, "\x1b]2;=title\x1b\\\x1b]22;=wait\x1b\\");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_term_vt_pointer(vt), "wait") == 0,
                   "another OSC's = left alone, the next 22 taken (%s)",
                   ctui_wm_term_vt_pointer(vt));
  ctui_wm_term_vt_free(vt);
}

static void test_search_hold(void) {
  CTUI_WM_TERM_VT *vt = mk(3, 20, 100);
  for (int i = 0; i < 8; i++) {
    char line[32];
    snprintf(line, sizeof line, "%s %d\r\n", i % 3 ? "info" : "error", i);
    feed(vt, line);
  }

  size_t idx = 0;
  size_t total = 0;
  CTUI_TEST_ASSERT(ctui_wm_term_vt_search(vt, "error", 0, &idx, &total) == 0 &&
                       total == 3,
                   "three matches for error (%zu)", total);
  size_t first = idx;
  ctui_wm_term_vt_search(vt, "error", 1, &idx, &total);
  CTUI_TEST_ASSERT(idx != first, "the next match (%zu after %zu)", idx, first);
  int corner;
  int cc;
  cells(vt, &corner, &cc);

  const unsigned char *mask = ctui_wm_term_vt_marks(vt);
  int cur = 0;

  for (int i = 0; i < 60; i++) {
    cur += mask[i] == CTUI_WM_TERM_MARK_CURRENT;
  }

  CTUI_TEST_ASSERT(cur == 5, "the match it's on, marked on screen (%d)", cur);
  CTUI_TEST_ASSERT(ctui_wm_term_vt_search(vt, "nothing", 0, &idx, &total) == -1,
                   "no matches");
  ctui_wm_term_vt_search_end(vt);
  cells(vt, &corner, &cc);
  mask = ctui_wm_term_vt_marks(vt);
  cur = 0;

  for (int i = 0; i < 60; i++) {
    cur += mask[i] != 0;
  }

  CTUI_TEST_ASSERT(cur == 0, "the marks gone with the search");

  /* synchronized output: the screen waits for the end of the update */
  feed(vt, "\x1b[2J\x1b[H\x1b[?2026hhalf");
  char text[256];

  ctui_wm_term_vt_text(vt, text, sizeof text);
  CTUI_TEST_ASSERT(strstr(text, "half") == NULL,
                   "held: the half-drawn frame not shown (%s)", text);
  feed(vt, " done\x1b[?2026l");
  ctui_wm_term_vt_text(vt, text, sizeof text);
  CTUI_TEST_ASSERT(strncmp(text, "half done", 9) == 0,
                   "released: the whole frame (%s)", text);
  ctui_wm_term_vt_free(vt);
}

static void test_cursor_blink(void) {
  CTUI_WM_TERM_VT *vt = mk(4, 20, 100);
  int row_at;
  int col_at;
  cells(vt, &row_at, &col_at);
  CTUI_TEST_ASSERT(ctui_wm_term_vt_cursor_blinks(vt),
                   "blinking from the start");
  feed(vt, "\x1b[2 q");
  cells(vt, &row_at, &col_at);
  CTUI_TEST_ASSERT(!ctui_wm_term_vt_cursor_blinks(vt), "CSI 2 q: steady");
  feed(vt, "\x1b[0 q");
  cells(vt, &row_at, &col_at);
  CTUI_TEST_ASSERT(ctui_wm_term_vt_cursor_blinks(vt),
                   "CSI 0 q: the default, blinking");
  feed(vt, "\x1b[?12l");
  cells(vt, &row_at, &col_at);
  CTUI_TEST_ASSERT(!ctui_wm_term_vt_cursor_blinks(vt), "mode 12 off: steady");
  ctui_wm_term_vt_free(vt);
}

/* base64 for the test's file path (a=T,t=f takes it encoded) */
static void b64(const char *in, char *out) {
  static const char ALPHABET[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t len = strlen(in);
  size_t off = 0;

  for (size_t i = 0; i < len; i += 3) {
    unsigned value = (unsigned char)in[i] << 16;
    value |= i + 1 < len ? (unsigned char)in[i + 1] << 8 : 0;
    value |= i + 2 < len ? (unsigned char)in[i + 2] : 0;
    out[off++] = ALPHABET[value >> 18 & 63];
    out[off++] = ALPHABET[value >> 12 & 63];
    out[off++] = i + 1 < len ? ALPHABET[value >> 6 & 63] : '=';
    out[off++] = i + 2 < len ? ALPHABET[value & 63] : '=';
  }

  out[off] = '\0';
}

/* t3: the kitty graphics protocol's pictures as the pane shows them */
static void test_images(void) {
  CTUI_WM_TERM_VT_IMAGE image = {.sw = 4, .sh = 4};
  CTUI_TEST_ASSERT(
      ctui_wm_term_vt_clip(&image, -5, 190, 40, 40, 10, 20, 10, 20) == 0 &&
          image.row == 9 && image.col == 0 && image.x == 0 && image.y == 10 &&
          image.w == 35 && image.h == 10 && image.cols == 4 &&
          image.rows == 1 && image.sx == 0 && image.sy == 0 && image.sh == 1,
      "clipped at the left and the bottom: the visible rect, its cells, "
      "its source rows (%d,%d %dx%d +%d+%d; src %d,%d %dx%d)",
      image.row, image.col, image.w, image.h, image.x, image.y, image.sx,
      image.sy, image.sw, image.sh);
  image = (CTUI_WM_TERM_VT_IMAGE){.sw = 4, .sh = 4};
  CTUI_TEST_ASSERT(
      ctui_wm_term_vt_clip(&image, 0, 200, 40, 40, 10, 20, 10, 20) == -1 &&
          ctui_wm_term_vt_clip(&image, 0, 0, 0, 40, 10, 20, 10, 20) == -1,
      "below the pane, or no size: nothing");

  CTUI_WM_TERM_VT *vt = mk(10, 20, 100);
  ctui_wm_term_vt_resize(vt, 10, 20, 10, 20);
  int row_at;
  int col_at;
  int changed = 0;

  /* 2x2 RGBA (red green / blue white) over 4x2 cells at row 3, col 4 */
  feed(vt, "\x1b[3;4H\x1b_Ga=T,f=32,s=2,v=2,i=7,c=4,r=2,q=2;"
           "/wAA/wD/AP8AAP///////w==\x1b\\");
  cells(vt, &row_at, &col_at);
  CTUI_WM_TERM_VT_IMAGE out[4];
  int count = ctui_wm_term_vt_images(vt, out, 4, &changed);
  CTUI_TEST_ASSERT(
      count == 1 && changed && out[0].id == 7 && out[0].row == 2 &&
          out[0].col == 3 && out[0].cols == 4 && out[0].rows == 2 &&
          out[0].x == 0 && out[0].y == 0 && out[0].w == 40 && out[0].h == 40 &&
          out[0].sw == 2 && out[0].sh == 2 && out[0].gen != 0,
      "a=T: placed at the cursor, scaled to its 4x2 cells (n %d)", count);
  int w = 0;
  int h = 0;
  unsigned char *px =
      count ? ctui_wm_term_vt_image_rgba(vt, &out[0], &w, &h) : NULL;

  CTUI_TEST_ASSERT(px && w == 2 && h == 2 && px[0] == 255 && px[1] == 0 &&
                       px[5] == 255 && px[10] == 255 && px[12] == 255 &&
                       px[15] == 255,
                   "its pixels as RGBA");
  free(px);
  cells(vt, &row_at, &col_at);
  ctui_wm_term_vt_images(vt, out, 4, &changed);
  CTUI_TEST_ASSERT(!changed, "nothing new: unchanged");

  /* a PNG from a file (t=f), which ctui's reader decodes */
  char path[] = "/tmp/ctui-term-test-XXXXXX.png";
  char enc[128];
  char esc[256];
  int fd = mkstemps(path, 4);
  close(fd);
  unsigned char rgb3[3 * 4] = {0, 0, 255, 255, 0, 0, 255, 0, 0, 0, 255};

  CTUI_TEST_ASSERT(ctui_look_png_write(path, rgb3, 3, 1) == 0, "a PNG made");
  b64(path, enc);
  snprintf(esc, sizeof esc,
           "\x1b[1;1H\x1b_Ga=T,f=100,t=f,i=8,c=3,r=1,q=2;%s\x1b\\", enc);
  feed(vt, esc);
  cells(vt, &row_at, &col_at);
  count = ctui_wm_term_vt_images(vt, out, 4, &changed);
  int got = -1;

  for (int i = 0; i < count; i++) {
    got = out[i].id == 8 ? i : got;
  }

  px = got >= 0 ? ctui_wm_term_vt_image_rgba(vt, &out[got], &w, &h) : NULL;
  CTUI_TEST_ASSERT(
      changed && count == 2 && px && w == 3 && h == 1 && px[2] == 255,
      "a PNG file: decoded, placed beside the other (n %d)", count);
  free(px);
  /* termpics reads a pane's placements on the stack, then all of them
   * when the count says there are more (ctui-top's look: well over 64) */
  CTUI_TEST_ASSERT(ctui_wm_term_vt_images(vt, out, 1, &changed) == 2,
                   "past the cap: the whole count");
  unlink(path);

  /* a virtual placement shown by placeholder cells: blank in the grid */
  feed(vt, "\x1b[2J\x1b[1;1H\x1b_Ga=T,U=1,f=32,s=2,v=2,i=9,c=2,r=1,q=2;"
           "/wAA/wD/AP8AAP///////w==\x1b\\"
           "\x1b[38;5;9m\xf4\x8e\xbb\xae\xcc\x85\xcc\x85"
           "\xf4\x8e\xbb\xae\xcc\x85\xcc\x8d\x1b[m");
  const CTUI_CELL *cell = cells(vt, &row_at, &col_at);

  count = ctui_wm_term_vt_images(vt, out, 4, &changed);
  got = -1;

  for (int i = 0; i < count; i++) {
    got = out[i].id == 9 ? i : got;
  }

  CTUI_TEST_ASSERT(cell[0].ch == ' ' && cell[1].ch == ' ' && got >= 0 &&
                       out[got].row == 0 && out[got].col == 0 &&
                       out[got].z == -1,
                   "placeholders: blank cells, the picture over them "
                   "(n %d, cell 0x%x)",
                   count, cell[0].ch);
  ctui_wm_term_vt_free(vt);
}

static char clipped[64], clipped_mime[64];
static int clips;

static int on_clip(void *ctx, const CTUI_WM_TERM_VT_CLIP *items, int count) {
  (void)ctx;
  clips++;
  clipped[0] = clipped_mime[0] = '\0';

  if (count > 0) {
    snprintf(clipped, sizeof clipped, "%.*s", (int)items[0].len, items[0].data);
    snprintf(clipped_mime, sizeof clipped_mime, "%s", items[0].mime);
  }

  return 0;
}

/* OSC 52: a program setting the clipboard, decoded, to the hook */
static void test_osc52(void) {
  CTUI_WM_TERM_VT_HOOKS h = {on_reply, on_title, NULL, on_clip, NULL};
  CTUI_WM_TERM_VT *vt = ctui_wm_term_vt_new(4, 20, 10, NULL, &h);

  feed(vt, "\x1b]52;c;aGVsbG8gd29ybGQ=\x07");
  CTUI_TEST_ASSERT(clips == 1 && strcmp(clipped, "hello world") == 0 &&
                       strncmp(clipped_mime, "text/plain", 10) == 0,
                   "OSC 52 c: the text, decoded, as text/plain (%s, %s)",
                   clipped, clipped_mime);
  feed(vt, "\x1b]52;p;b3RoZXI=\x07");
  CTUI_TEST_ASSERT(clips == 1, "OSC 52 p (primary): not served");
  ctui_wm_term_vt_free(vt);
}

/* an app over ssh (notes/remote-look.md): its question answered with the
 * look, its control painted in it as the picture its cells show */
static void test_controls(void) {
  CTUI_WM_TERM_VT *vt = mk(10, 20, 100);
  CTUI_LOOK look;
  CTUI_WM_TERM_VT_IMAGE out[4];
  char escape[CTUI_LOOK_WIRE_ESCAPE];
  char ask[64];
  int row_at;
  int col_at;
  int changed = 0;
  ctui_wm_term_vt_resize(vt, 10, 20, 10, 20);
  ctui_look_builtin(ctui_look_names[0], &look);
  ctui_look_wire_ask(ask, sizeof ask);
  CTUI_LOOK_CONTROL slider = {
      .kind = CTUI_LOOK_CTL_SLIDER, .value = 60, .max = 100};
  ctui_look_wire_control(&slider, 9, 2, 1, escape, sizeof escape);
  /* the control shown by its two placeholder cells */
  const char *shown = "\x1b[2J\x1b[1;1H\x1b[38;5;9m"
                      "\xf4\x8e\xbb\xae\xcc\x85\xcc\x85"
                      "\xf4\x8e\xbb\xae\xcc\x85\xcc\x8d\x1b[m";

  nreplies = 0;
  replies[0] = '\0';
  feed(vt, ask);
  feed(vt, escape);
  feed(vt, shown);
  cells(vt, &row_at, &col_at);
  CTUI_TEST_ASSERT(nreplies == 0 &&
                       ctui_wm_term_vt_images(vt, out, 4, &changed) == 0,
                   "no look: no answer, nothing drawn");

  ctui_wm_term_vt_set_look(vt, &look);
  feed(vt, ask);
  feed(vt, "\x1b[c");
  CTUI_LOOK_REMOTE_REPLY reply;
  CTUI_LOOK_WIRE_PEER peer;
  CTUI_TEST_ASSERT(
      ctui_look_remote_reply(replies, nreplies, &reply) && reply.body &&
          reply.from == reply.look_to &&
          ctui_look_wire_read_answer(reply.body, reply.body_len, &peer) == 0 &&
          memcmp(peer.look.color, look.color, sizeof look.color) == 0,
      "asked: the look, then the device attributes");

  int bad = 0;
  size_t len = strlen(escape);
  for (size_t cut = 1; cut < len; cut++) {
    feed(vt, "\x1b_Ga=d,d=A,q=2\x1b\\");
    ctui_wm_term_vt_feed(vt, escape, cut);
    ctui_wm_term_vt_feed(vt, escape + cut, len - cut);
    feed(vt, shown);
    cells(vt, &row_at, &col_at);

    int count = ctui_wm_term_vt_images(vt, out, 4, &changed);
    int w = 0;
    int h = 0;
    unsigned char want[20 * 20 * 4];
    unsigned char *px =
        count == 1 ? ctui_wm_term_vt_image_rgba(vt, &out[0], &w, &h) : NULL;
    ctui_look_control_paint(&slider, &look, want, 20, 20);
    bad += !px || w != 20 || h != 20 || out[0].id != 9 ||
           memcmp(px, want, sizeof want) != 0;
    free(px);
  }

  CTUI_TEST_ASSERT(bad == 0,
                   "the control: its own pixels where its cells are, cut "
                   "anywhere (%d wrong)",
                   bad);

  /* a flood of the biggest: over in the time a few take */
  slider.kind = CTUI_LOOK_CTL_PICTO;
  ctui_look_wire_control(&slider, 9, 900, 290, escape, sizeof escape);
  struct timespec from;
  struct timespec to;
  clock_gettime(CLOCK_MONOTONIC, &from);
  for (int i = 0; i < 2000; i++) {
    feed(vt, escape);
  }

  clock_gettime(CLOCK_MONOTONIC, &to);
  long ms =
      (to.tv_sec - from.tv_sec) * 1000 + (to.tv_nsec - from.tv_nsec) / 1000000;
  CTUI_TEST_ASSERT(ms < 2000, "2000 screenfuls asked for: dropped (%ld ms)",
                   ms);
  ctui_wm_term_vt_free(vt);
}

int main(void) {
  ctui_log_init(E_WRN | E_ERR);
  test_text();
  test_style();
  test_resize_scrollback();
  test_glide();
  test_keys();
  test_mouse_replies();
  test_select();
  test_paste_focus_pointer();
  test_cursor_blink();
  test_images();
  test_controls();
  test_osc52();
  test_search_hold();
  test_pty();

  return ctui_test_summary();
}
