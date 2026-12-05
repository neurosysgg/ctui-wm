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

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static char replies[256];
static size_t nreplies;
static char title[256];

static void on_reply(void *ctx, const void *data, size_t n) {
  (void)ctx;
  if (nreplies + n < sizeof replies) {
    memcpy(replies + nreplies, data, n);
    nreplies += n;
    replies[nreplies] = '\0';
  }
}

static void on_title(void *ctx, const char *t) {
  (void)ctx;
  snprintf(title, sizeof title, "%s", t);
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

static void feed(CTUI_WM_TERM_VT *vt, const char *s) {
  ctui_wm_term_vt_feed(vt, s, strlen(s));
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
  int cr, cc, changed;
  ctui_wm_term_vt_cells(vt, &changed, &cr, &cc);
  CTUI_TEST_ASSERT(cr == 1 && cc == 5, "the cursor after the text (%d,%d)", cr,
                   cc);
  ctui_wm_term_vt_cells(vt, &changed, &cr, &cc);
  CTUI_TEST_ASSERT(!changed, "nothing changed: no rows redrawn");
  feed(vt, "\x1b[?25l");
  ctui_wm_term_vt_cells(vt, &changed, &cr, &cc);
  CTUI_TEST_ASSERT(cr == -1 && cc == -1, "a hidden cursor isn't drawn");

  /* a split UTF-8 sequence and a wide glyph */
  feed(vt, "\x1b[H\x1b[2J\xe6\x97");
  feed(vt, "\xa5x");
  const CTUI_CELL *g = cells(vt, &cr, &cc);
  CTUI_TEST_ASSERT(g[0].ch == 0x65e5 && g[1].ch == CTUI_CELL_CONT &&
                       g[2].ch == 'x',
                   "a wide glyph cut between writes: its cell, its tail, "
                   "then x (%x %x %x)",
                   g[0].ch, g[1].ch, g[2].ch);
  /* a cluster: e + combining acute */
  feed(vt, "\x1b[2;1He\xcc\x81!");
  g = cells(vt, &cr, &cc);
  int n = 0;
  const uint32_t *cl = ctui_cell_cluster(g[20].ch, &n);
  CTUI_TEST_ASSERT(cl && n == 2 && cl[0] == 'e' && cl[1] == 0x301 &&
                       g[21].ch == '!',
                   "a grapheme cluster as one of ctui's clusters");
  /* emoji sequences (grapheme clustering on): 👍🏽, then 🇩🇪, then ❤️,
   * each a cluster two cells wide */
  feed(vt, "\x1b[3;1H\xf0\x9f\x91\x8d\xf0\x9f\x8f\xbd"
           "\xf0\x9f\x87\xa9\xf0\x9f\x87\xaa\xe2\x9d\xa4\xef\xb8\x8f|");
  g = cells(vt, &cr, &cc);
  const uint32_t *t = ctui_cell_cluster(g[40].ch, &n);
  int nf = 0, nh = 0;
  const uint32_t *f = ctui_cell_cluster(g[42].ch, &nf);
  const uint32_t *h = ctui_cell_cluster(g[44].ch, &nh);
  CTUI_TEST_ASSERT(t && n == 2 && t[1] == 0x1f3fd &&
                       g[41].ch == CTUI_CELL_CONT && f && nf == 2 &&
                       f[0] == 0x1f1e9 && g[43].ch == CTUI_CELL_CONT && h &&
                       nh == 2 && h[0] == 0x2764 &&
                       g[45].ch == CTUI_CELL_CONT && g[46].ch == '|',
                   "👍🏽, 🇩🇪, ❤️: a cluster each, two cells wide (%x %x %x %x)",
                   g[40].ch, g[42].ch, g[44].ch, g[46].ch);
  ctui_wm_term_vt_free(vt);
}

static void test_style(void) {
  CTUI_WM_TERM_VT *vt = mk(2, 10, 0);
  feed(vt, "\x1b[1;3;4;9mA\x1b[0m\x1b[38;2;10;20;30mB\x1b[0m"
           "\x1b[38;2;1;2;3;48;2;4;5;6mC\x1b[0m\x1b[2mD\x1b[0;7mE\x1b[0mF");
  int cr, cc;
  const CTUI_CELL *g = cells(vt, &cr, &cc);
  CTUI_TEST_ASSERT(g[0].attr == (CTUI_ATTR_BOLD | CTUI_ATTR_ITALIC |
                                 CTUI_ATTR_UNDERLINE | CTUI_ATTR_STRIKE),
                   "bold, italic, underline and strike (%x)", g[0].attr);
  CTUI_TEST_ASSERT(g[1].color_mode == CTUI_COLOR_MODE_RGB_FG &&
                       g[1].fg_r == 10 && g[1].fg_g == 20 && g[1].fg_b == 30 &&
                       g[1].bg == CTUI_COLOR_DEFAULT,
                   "a truecolour fg over the default bg");
  CTUI_TEST_ASSERT(g[2].color_mode == CTUI_COLOR_MODE_RGB && g[2].fg_b == 3 &&
                       g[2].bg_r == 4 && g[2].bg_b == 6,
                   "a truecolour fg and bg");
  CTUI_TEST_ASSERT(g[3].attr == CTUI_ATTR_DIM, "faint is dim");
  CTUI_TEST_ASSERT(g[4].color_mode == CTUI_COLOR_MODE_RGB,
                   "inverse: the default colours swapped, as RGB");
  CTUI_TEST_ASSERT(g[5].color_mode == CTUI_COLOR_MODE_BASIC &&
                       g[5].fg == CTUI_COLOR_DEFAULT && g[5].attr == 0,
                   "plain text in the default colours");

  char text[128];
  ctui_wm_term_vt_text(vt, text, sizeof text);
  CTUI_TEST_ASSERT(strcmp(text, "ABCDEF\n\n") == 0, "the styled text (%s)",
                   text);
  feed(vt, "\r\n\x1b[31mred\x1b[0m x");
  ctui_wm_term_vt_text(vt, text, sizeof text);
  CTUI_TEST_ASSERT(strcmp(text, "ABCDEF\nred x\n") == 0,
                   "a space after a styled run stays (%s)", text);
  g = cells(vt, &cr, &cc);
  CTUI_TEST_ASSERT(g[13].ch == ' ' && g[13].color_mode == CTUI_COLOR_MODE_BASIC,
                   "the space a plain cell (%x mode %d)", g[13].ch,
                   g[13].color_mode);

  /* underlines' styles (4:N) and their colour (58) */
  CTUI_WM_TERM_VT *u = mk(1, 8, 0);
  feed(u, "\x1b[4:3;58;2;255;0;0ma\x1b[4:2;58;5;33mb\x1b[4:4;59mc"
          "\x1b[4:5md\x1b[4me\x1b[0mf");
  g = cells(u, &cr, &cc);
  CTUI_TEST_ASSERT(g[0].attr == CTUI_ATTR_UL(CTUI_UL_CURLY) &&
                       g[0].ul_mode == CTUI_COLOR_MODE_RGB &&
                       g[0].ul_r == 255 && g[0].ul_g == 0,
                   "curly in red (%x, mode %d)", g[0].attr, g[0].ul_mode);
  CTUI_TEST_ASSERT(g[1].attr == CTUI_ATTR_UL(CTUI_UL_DOUBLE) &&
                       g[1].ul_mode == CTUI_COLOR_MODE_256 && g[1].ul_r == 33,
                   "double in 256's 33");
  CTUI_TEST_ASSERT(g[2].attr == CTUI_ATTR_UL(CTUI_UL_DOTTED) &&
                       g[2].ul_mode == 0 &&
                       g[3].attr == CTUI_ATTR_UL(CTUI_UL_DASHED) &&
                       g[4].attr == CTUI_ATTR_UNDERLINE && g[5].attr == 0,
                   "dotted in the text's colour (59), dashed, single, none");
  ctui_wm_term_vt_free(u);

  /* the look's palette: index 1 resolved to its colour */
  uint32_t pal[18];
  for (int i = 0; i < 18; i++) {
    pal[i] = 0x010101u * (uint32_t)i;
  }
  pal[1] = 0xc04040;
  CTUI_WM_TERM_VT *p = ctui_wm_term_vt_new(1, 4, 0, pal, NULL);
  CTUI_TEST_ASSERT(p != NULL, "a terminal in the look's palette");
  if (p) {
    feed(p, "\x1b[31mR");
    g = cells(p, &cr, &cc);
    CTUI_TEST_ASSERT(g[0].color_mode == CTUI_COLOR_MODE_RGB_FG &&
                         g[0].fg_r == 0xc0 && g[0].fg_g == 0x40,
                     "red is the look's red");
    ctui_wm_term_vt_free(p);
  }
  ctui_wm_term_vt_free(vt);
}

static void test_resize_scrollback(void) {
  CTUI_WM_TERM_VT *vt = mk(3, 10, 100);
  for (int i = 0; i < 10; i++) {
    char l[16];
    snprintf(l, sizeof l, "line %d\r\n", i);
    feed(vt, l);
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
  CTUI_MOUSE_EVENT_DATA m = {
      .action = CTUI_MOUSE_SCROLL, .button = -1, .scroll_y = -30};
  int scrolled = 0;
  char mo[64];
  ctui_wm_term_vt_mouse(vt, &m, 0, 0, -1, -1, 8, 16, &scrolled, mo, sizeof mo);
  int short_of_a_line = scrolled;
  ctui_wm_term_vt_mouse(vt, &m, 0, 0, -1, -1, 8, 16, &scrolled, mo, sizeof mo);
  ctui_wm_term_vt_text(vt, text, sizeof text);
  CTUI_TEST_ASSERT(!short_of_a_line && scrolled &&
                       strcmp(text, "line 5\nline 6\nline 7\n") == 0,
                   "30 then 30 up: one line back (%s)", text);
  CTUI_KEYPRESS_EVENT_DATA k = {.type = CTUI_KEY_CHAR, .ch = 'a'};
  char out[64];
  ctui_wm_term_vt_key(vt, &k, 0, out, sizeof out);
  ctui_wm_term_vt_text(vt, text, sizeof text);
  CTUI_TEST_ASSERT(strcmp(text, "line 8\nline 9\n\n") == 0,
                   "typing brings the view back down (%s)", text);
  CTUI_TEST_ASSERT(ctui_wm_term_vt_resize(vt, 5, 20, 8, 16) == 0,
                   "resized to 20x5");
  int cr, cc;
  cells(vt, &cr, &cc);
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
    char l[16];
    snprintf(l, sizeof l, "line %d\r\n", i);
    feed(vt, l);
  }
  int cr, cc, most = -1;
  cells(vt, &cr, &cc);
  CTUI_TEST_ASSERT(ctui_wm_term_vt_back(vt, &most) == 0 && most == 8 &&
                       ctui_wm_term_vt_below(vt) == NULL,
                   "at the bottom: none back (8 at most), no row below (%d)",
                   most);
  ctui_wm_term_vt_scroll(vt, -3);
  cells(vt, &cr, &cc);
  const CTUI_CELL *below = ctui_wm_term_vt_below(vt);
  CTUI_TEST_ASSERT(ctui_wm_term_vt_back(vt, NULL) == 3 && below &&
                       below[0].ch == 'l' && below[5].ch == '8',
                   "3 back: the row below the screen is line 8's");
  ctui_wm_term_vt_scroll(vt, 3);
  cells(vt, &cr, &cc);
  CTUI_TEST_ASSERT(ctui_wm_term_vt_below(vt) == NULL, "down again: none below");
  ctui_wm_term_vt_free(vt);

  /* a click up at 20 px a row: 3 rows (60 px) back, eased there */
  CTUI_WM_TERM_GLIDE g = {0};
  uint64_t t = 1000000000ull;
  ctui_wm_term_glide_wheel(&g, -120, 20, 50, t);
  int back = 0, dy = 0;
  int moving = ctui_wm_term_glide_step(&g, t + 25000000ull, 20, &back, &dy);
  CTUI_TEST_ASSERT(moving && g.pos > 37 && g.pos < 39 && back == 2 &&
                       dy == back * 20 - (int)(g.pos + 0.5),
                   "25 ms on (one time constant): ~63 %% of the way (%.1f px), "
                   "2 rows back drawn %d px up",
                   g.pos, dy);
  int steps = 0;
  for (; ctui_wm_term_glide_step(
           &g, t + 25000000ull + 7000000ull * (uint64_t)(steps + 1), 20, &back,
           &dy);
       steps++) {
  }
  CTUI_TEST_ASSERT(
      back == 3 && dy == 0 && steps < 30,
      "then there: 3 rows back, no pixels over, settled (%d steps)", steps);
  /* an eighth of a click (a hi-res wheel) down: 7.5 px nearer */
  ctui_wm_term_glide_wheel(&g, 15, 20, 50, t);
  for (int i = 1; ctui_wm_term_glide_step(&g, t + 7000000ull * (uint64_t)i, 20,
                                          &back, &dy);
       i++) {
  }
  CTUI_TEST_ASSERT(
      back == 3 && dy == 7,
      "an eighth of a click down: 52.5 px back, 3 rows drawn 7 px up "
      "(%d, %d)",
      back, dy);
  ctui_wm_term_glide_wheel(&g, 120 * 100, 20, 50, t);
  CTUI_TEST_ASSERT(g.to == 0, "past the bottom: held at it");
  ctui_wm_term_glide_wheel(&g, -120 * 100, 20, 50, t);
  CTUI_TEST_ASSERT(g.to == 1000, "past the top: held at the history's 50 rows");
  ctui_wm_term_glide_sync(&g, 4, 20);
  CTUI_TEST_ASSERT(!ctui_wm_term_glide_moving(&g) && g.back == 4 && g.pos == 80,
                   "moved by something else: settled where it is");
}

static size_t key(CTUI_WM_TERM_VT *vt, CTUI_KEYTYPE t, uint32_t ch,
                  unsigned mods, char *out) {
  CTUI_KEYPRESS_EVENT_DATA k = {.type = t, .ch = ch, .mods = mods};
  size_t n = ctui_wm_term_vt_key(vt, &k, 0, out, 64);
  out[n] = '\0';
  return n;
}

static void test_keys(void) {
  CTUI_WM_TERM_VT *vt = mk(2, 10, 0);
  char o[65];
  key(vt, CTUI_KEY_CHAR, 'a', 0, o);
  CTUI_TEST_ASSERT(strcmp(o, "a") == 0, "a types a");
  key(vt, CTUI_KEY_CHAR, 0x03, 0, o);
  CTUI_TEST_ASSERT(strcmp(o, "\x03") == 0, "ctrl+c's byte stays ctrl+c");
  key(vt, CTUI_KEY_CHAR, 'x', CTUI_MOD_ALT, o);
  CTUI_TEST_ASSERT(strcmp(o, "\x1bx") == 0, "alt+x is ESC x");
  key(vt, CTUI_KEY_UP, 0, 0, o);
  CTUI_TEST_ASSERT(strcmp(o, "\x1b[A") == 0, "up, normal cursor keys");
  feed(vt, "\x1b[?1h");
  key(vt, CTUI_KEY_UP, 0, 0, o);
  CTUI_TEST_ASSERT(strcmp(o, "\x1bOA") == 0, "up, application cursor keys");
  key(vt, CTUI_KEY_UP, 0, CTUI_MOD_CTRL, o);
  CTUI_TEST_ASSERT(strcmp(o, "\x1b[1;5A") == 0, "ctrl+up");
  key(vt, CTUI_KEY_CHAR, 0x7f, 0, o);
  CTUI_TEST_ASSERT(strcmp(o, "\x7f") == 0, "backspace is DEL");
  key(vt, CTUI_KEY_F5, 0, 0, o);
  CTUI_TEST_ASSERT(strcmp(o, "\x1b[15~") == 0, "F5 (%s)", o + 1);
  key(vt, CTUI_KEY_BACKTAB, 0, 0, o);
  CTUI_TEST_ASSERT(strcmp(o, "\x1b[Z") == 0, "shift+tab");
  key(vt, CTUI_KEY_CHAR, 0xe9, 0, o);
  CTUI_TEST_ASSERT(strcmp(o, "\xc3\xa9") == 0, "é types its UTF-8");
  key(vt, CTUI_KEY_CHAR, 'A', 0, o);
  CTUI_TEST_ASSERT(strcmp(o, "A") == 0, "A types A");

  /* the program asks for the kitty protocol's disambiguation */
  feed(vt, "\x1b[>1u");
  key(vt, CTUI_KEY_ENTER, 0, CTUI_MOD_CTRL, o);
  CTUI_TEST_ASSERT(strcmp(o, "\x1b[13;5u") == 0, "ctrl+enter as CSI u (%s)",
                   o + 1);
  key(vt, CTUI_KEY_CHAR, 0x03, 0, o);
  CTUI_TEST_ASSERT(strcmp(o, "\x1b[99;5u") == 0, "ctrl+c as CSI u (%s)", o + 1);
  key(vt, CTUI_KEY_ESC, 0, 0, o);
  CTUI_TEST_ASSERT(strcmp(o, "\x1b[27u") == 0, "ESC as CSI u (%s)", o + 1);
  key(vt, CTUI_KEY_CHAR, 'a', 0, o);
  CTUI_TEST_ASSERT(strcmp(o, "a") == 0, "text stays text");
  /* releases, once asked for (flags 2) */
  feed(vt, "\x1b[=3;1u");
  CTUI_KEYPRESS_EVENT_DATA k = {.type = CTUI_KEY_CHAR, .ch = 'a'};
  size_t n = ctui_wm_term_vt_key(vt, &k, 1, o, 64);
  o[n] = '\0';
  CTUI_TEST_ASSERT(strcmp(o, "\x1b[97;1:3u") == 0, "a let go (%s)", o + 1);
  ctui_wm_term_vt_free(vt);
}

static void test_mouse_replies(void) {
  CTUI_WM_TERM_VT *vt = mk(5, 20, 100);
  char o[64];
  int scrolled = 0;
  CTUI_MOUSE_EVENT_DATA m = {.action = CTUI_MOUSE_PRESS, .button = 0};
  size_t n = ctui_wm_term_vt_mouse(vt, &m, 2, 3, -1, -1, 8, 16, &scrolled, o,
                                   sizeof o);
  CTUI_TEST_ASSERT(n == 0 && !scrolled,
                   "a click goes nowhere while the program doesn't track");
  feed(vt, "\x1b[?1000h\x1b[?1006h");
  n = ctui_wm_term_vt_mouse(vt, &m, 2, 3, -1, -1, 8, 16, &scrolled, o,
                            sizeof o);
  o[n] = '\0';
  CTUI_TEST_ASSERT(strcmp(o, "\x1b[<0;4;3M") == 0,
                   "an SGR press at column 4, row 3 (%s)", o + 1);
  m.action = CTUI_MOUSE_SCROLL_UP;
  m.button = -1;
  n = ctui_wm_term_vt_mouse(vt, &m, 0, 0, -1, -1, 8, 16, &scrolled, o,
                            sizeof o);
  o[n] = '\0';
  CTUI_TEST_ASSERT(strcmp(o, "\x1b[<64;1;1M") == 0, "the wheel up (%s)", o + 1);
  /* a hi-res wheel: a report per click's worth, several at once */
  m.action = CTUI_MOUSE_SCROLL;
  m.scroll_y = 90;
  n = ctui_wm_term_vt_mouse(vt, &m, 0, 0, -1, -1, 8, 16, &scrolled, o,
                            sizeof o);
  CTUI_TEST_ASSERT(n == 0 && !scrolled, "three eighths of a click: nothing");
  m.scroll_y = 150;
  n = ctui_wm_term_vt_mouse(vt, &m, 0, 0, -1, -1, 8, 16, &scrolled, o,
                            sizeof o);
  o[n] = '\0';
  CTUI_TEST_ASSERT(strcmp(o, "\x1b[<65;1;1M\x1b[<65;1;1M") == 0,
                   "two clicks' worth: two wheel downs (%s)", o + 1);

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
    struct pollfd p = {fd, POLLIN, 0};
    if (poll(&p, 1, 10) > 0) {
      char buf[4096];
      ssize_t n = read(fd, buf, sizeof buf);
      if (n > 0) {
        ctui_wm_term_vt_feed(vt, buf, (size_t)n);
      } else if (n == 0 || (n < 0 && errno != EAGAIN)) {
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
  char o[64];
  size_t n = key(vt, CTUI_KEY_CHAR, 'h', 0, o);
  n += key(vt, CTUI_KEY_CHAR, 'i', 0, o + n);
  n += key(vt, CTUI_KEY_ENTER, 0, 0, o + n);
  CTUI_TEST_ASSERT(ctui_wm_term_pty_write(fd, o, n) == (long)n,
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
  size_t n = 0;
  CTUI_TEST_ASSERT(ctui_wm_term_vt_selection(vt, &n) == NULL,
                   "nothing selected yet");
  uint64_t t = 1000000000u;
  ctui_wm_term_vt_select(vt, CTUI_WM_TERM_SEL_PRESS, 0, 0, -1, -1, 10, 20, t);
  /* a cell counts once the pointer is past its middle, as in kitty: the
   * drag ends at o's right edge */
  ctui_wm_term_vt_select(vt, CTUI_WM_TERM_SEL_DRAG, 0, 4, 48, 10, 10, 20, t);
  ctui_wm_term_vt_select(vt, CTUI_WM_TERM_SEL_RELEASE, 0, 4, 48, 10, 10, 20, t);
  char *s = ctui_wm_term_vt_selection(vt, &n);
  CTUI_TEST_ASSERT(s && strcmp(s, "hello") == 0 && n == 5,
                   "a drag over hello (%s)", s ? s : "-");
  free(s);
  int cr, cc;
  cells(vt, &cr, &cc);
  const unsigned char *m = ctui_wm_term_vt_marks(vt);
  CTUI_TEST_ASSERT(m[0] == CTUI_WM_TERM_MARK_SELECTED &&
                       m[4] == CTUI_WM_TERM_MARK_SELECTED &&
                       m[5] == CTUI_WM_TERM_MARK_NONE,
                   "its cells marked, the rest not");

  /* a double click on "world": the word */
  t += 2000000000u;
  for (int i = 0; i < 2; i++) {
    ctui_wm_term_vt_select(vt, CTUI_WM_TERM_SEL_PRESS, 0, 7, -1, -1, 10, 20,
                           t + (uint64_t)i * 100000000u);
    ctui_wm_term_vt_select(vt, CTUI_WM_TERM_SEL_RELEASE, 0, 7, -1, -1, 10, 20,
                           t + (uint64_t)i * 100000000u);
  }
  s = ctui_wm_term_vt_selection(vt, &n);
  CTUI_TEST_ASSERT(s && strcmp(s, "world") == 0, "a double click: a word (%s)",
                   s ? s : "-");
  free(s);
  /* across two lines */
  t += 2000000000u;
  ctui_wm_term_vt_select(vt, CTUI_WM_TERM_SEL_PRESS, 0, 6, -1, -1, 10, 20, t);
  ctui_wm_term_vt_select(vt, CTUI_WM_TERM_SEL_DRAG, 1, 5, 58, 30, 10, 20, t);
  s = ctui_wm_term_vt_selection(vt, &n);
  CTUI_TEST_ASSERT(s && strcmp(s, "world\nsecond") == 0,
                   "over a line's end (%s)", s ? s : "-");
  free(s);
  ctui_wm_term_vt_select_clear(vt);
  CTUI_TEST_ASSERT(ctui_wm_term_vt_selection(vt, &n) == NULL, "cleared");
  ctui_wm_term_vt_free(vt);
}

static void test_paste_focus_pointer(void) {
  CTUI_WM_TERM_VT *vt = mk(4, 20, 100);
  char text[] = "a\nb\x1b";
  char *out = NULL;
  size_t n = ctui_wm_term_vt_paste(vt, text, strlen(text), &out);
  CTUI_TEST_ASSERT(n == 4 && out && memcmp(out, "a\rb ", 4) == 0,
                   "a plain paste: newlines as CR, ESC blanked");
  free(out);
  feed(vt, "\x1b[?2004h");
  char text2[] = "ls";
  n = ctui_wm_term_vt_paste(vt, text2, 2, &out);
  CTUI_TEST_ASSERT(n == 14 && out &&
                       memcmp(out, "\x1b[200~ls\x1b[201~", 14) == 0,
                   "a bracketed paste");
  free(out);
  char o[16];
  CTUI_TEST_ASSERT(ctui_wm_term_vt_focus(vt, 1, o, sizeof o) == 0,
                   "no focus reports unless asked");
  feed(vt, "\x1b[?1004h");
  n = ctui_wm_term_vt_focus(vt, 0, o, sizeof o);
  CTUI_TEST_ASSERT(n == 3 && memcmp(o, "\x1b[O", 3) == 0, "the focus lost");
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
    char l[32];
    snprintf(l, sizeof l, "%s %d\r\n", i % 3 ? "info" : "error", i);
    feed(vt, l);
  }
  size_t idx = 0, total = 0;
  CTUI_TEST_ASSERT(ctui_wm_term_vt_search(vt, "error", 0, &idx, &total) == 0 &&
                       total == 3,
                   "three matches for error (%zu)", total);
  size_t first = idx;
  ctui_wm_term_vt_search(vt, "error", 1, &idx, &total);
  CTUI_TEST_ASSERT(idx != first, "the next match (%zu after %zu)", idx, first);
  int cr, cc;
  cells(vt, &cr, &cc);
  const unsigned char *m = ctui_wm_term_vt_marks(vt);
  int cur = 0;
  for (int i = 0; i < 60; i++) {
    cur += m[i] == CTUI_WM_TERM_MARK_CURRENT;
  }
  CTUI_TEST_ASSERT(cur == 5, "the match it's on, marked on screen (%d)", cur);
  CTUI_TEST_ASSERT(ctui_wm_term_vt_search(vt, "nothing", 0, &idx, &total) == -1,
                   "no matches");
  ctui_wm_term_vt_search_end(vt);
  cells(vt, &cr, &cc);
  m = ctui_wm_term_vt_marks(vt);
  cur = 0;
  for (int i = 0; i < 60; i++) {
    cur += m[i] != 0;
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
  int r, c;
  cells(vt, &r, &c);
  CTUI_TEST_ASSERT(ctui_wm_term_vt_cursor_blinks(vt),
                   "blinking from the start");
  feed(vt, "\x1b[2 q");
  cells(vt, &r, &c);
  CTUI_TEST_ASSERT(!ctui_wm_term_vt_cursor_blinks(vt), "CSI 2 q: steady");
  feed(vt, "\x1b[0 q");
  cells(vt, &r, &c);
  CTUI_TEST_ASSERT(ctui_wm_term_vt_cursor_blinks(vt),
                   "CSI 0 q: the default, blinking");
  feed(vt, "\x1b[?12l");
  cells(vt, &r, &c);
  CTUI_TEST_ASSERT(!ctui_wm_term_vt_cursor_blinks(vt), "mode 12 off: steady");
  ctui_wm_term_vt_free(vt);
}

/* base64 for the test's file path (a=T,t=f takes it encoded) */
static void b64(const char *in, char *out) {
  static const char A[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t n = strlen(in), o = 0;
  for (size_t i = 0; i < n; i += 3) {
    unsigned v = (unsigned char)in[i] << 16;
    v |= i + 1 < n ? (unsigned char)in[i + 1] << 8 : 0;
    v |= i + 2 < n ? (unsigned char)in[i + 2] : 0;
    out[o++] = A[v >> 18 & 63];
    out[o++] = A[v >> 12 & 63];
    out[o++] = i + 1 < n ? A[v >> 6 & 63] : '=';
    out[o++] = i + 2 < n ? A[v & 63] : '=';
  }
  out[o] = '\0';
}

/* t3: the kitty graphics protocol's pictures as the pane shows them */
static void test_images(void) {
  CTUI_WM_TERM_VT_IMAGE im = {.sw = 4, .sh = 4};
  CTUI_TEST_ASSERT(
      ctui_wm_term_vt_clip(&im, -5, 190, 40, 40, 10, 20, 10, 20) == 0 &&
          im.row == 9 && im.col == 0 && im.x == 0 && im.y == 10 && im.w == 35 &&
          im.h == 10 && im.cols == 4 && im.rows == 1 && im.sx == 0 &&
          im.sy == 0 && im.sh == 1,
      "clipped at the left and the bottom: the visible rect, its cells, "
      "its source rows (%d,%d %dx%d +%d+%d; src %d,%d %dx%d)",
      im.row, im.col, im.w, im.h, im.x, im.y, im.sx, im.sy, im.sw, im.sh);
  im = (CTUI_WM_TERM_VT_IMAGE){.sw = 4, .sh = 4};
  CTUI_TEST_ASSERT(
      ctui_wm_term_vt_clip(&im, 0, 200, 40, 40, 10, 20, 10, 20) == -1 &&
          ctui_wm_term_vt_clip(&im, 0, 0, 0, 40, 10, 20, 10, 20) == -1,
      "below the pane, or no size: nothing");

  CTUI_WM_TERM_VT *vt = mk(10, 20, 100);
  ctui_wm_term_vt_resize(vt, 10, 20, 10, 20);
  int r, c, changed = 0;
  /* 2x2 RGBA (red green / blue white) over 4x2 cells at row 3, col 4 */
  feed(vt, "\x1b[3;4H\x1b_Ga=T,f=32,s=2,v=2,i=7,c=4,r=2,q=2;"
           "/wAA/wD/AP8AAP///////w==\x1b\\");
  cells(vt, &r, &c);
  CTUI_WM_TERM_VT_IMAGE out[4];
  int n = ctui_wm_term_vt_images(vt, out, 4, &changed);
  CTUI_TEST_ASSERT(
      n == 1 && changed && out[0].id == 7 && out[0].row == 2 &&
          out[0].col == 3 && out[0].cols == 4 && out[0].rows == 2 &&
          out[0].x == 0 && out[0].y == 0 && out[0].w == 40 && out[0].h == 40 &&
          out[0].sw == 2 && out[0].sh == 2 && out[0].gen != 0,
      "a=T: placed at the cursor, scaled to its 4x2 cells (n %d)", n);
  int w = 0, h = 0;
  unsigned char *px =
      n ? ctui_wm_term_vt_image_rgba(vt, &out[0], &w, &h) : NULL;
  CTUI_TEST_ASSERT(px && w == 2 && h == 2 && px[0] == 255 && px[1] == 0 &&
                       px[5] == 255 && px[10] == 255 && px[12] == 255 &&
                       px[15] == 255,
                   "its pixels as RGBA");
  free(px);
  cells(vt, &r, &c);
  ctui_wm_term_vt_images(vt, out, 4, &changed);
  CTUI_TEST_ASSERT(!changed, "nothing new: unchanged");

  /* a PNG from a file (t=f), which ctui's reader decodes */
  char path[] = "/tmp/ctui-term-test-XXXXXX.png", enc[128], esc[256];
  int fd = mkstemps(path, 4);
  close(fd);
  unsigned char rgb3[3 * 4] = {0, 0, 255, 255, 0, 0, 255, 0, 0, 0, 255};
  CTUI_TEST_ASSERT(ctui_look_png_write(path, rgb3, 3, 1) == 0, "a PNG made");
  b64(path, enc);
  snprintf(esc, sizeof esc,
           "\x1b[1;1H\x1b_Ga=T,f=100,t=f,i=8,c=3,r=1,q=2;%s\x1b\\", enc);
  feed(vt, esc);
  cells(vt, &r, &c);
  n = ctui_wm_term_vt_images(vt, out, 4, &changed);
  int got = -1;
  for (int i = 0; i < n; i++) {
    got = out[i].id == 8 ? i : got;
  }
  px = got >= 0 ? ctui_wm_term_vt_image_rgba(vt, &out[got], &w, &h) : NULL;
  CTUI_TEST_ASSERT(changed && n == 2 && px && w == 3 && h == 1 && px[2] == 255,
                   "a PNG file: decoded, placed beside the other (n %d)", n);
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
  const CTUI_CELL *g = cells(vt, &r, &c);
  n = ctui_wm_term_vt_images(vt, out, 4, &changed);
  got = -1;
  for (int i = 0; i < n; i++) {
    got = out[i].id == 9 ? i : got;
  }
  CTUI_TEST_ASSERT(g[0].ch == ' ' && g[1].ch == ' ' && got >= 0 &&
                       out[got].row == 0 && out[got].col == 0 &&
                       out[got].z == -1,
                   "placeholders: blank cells, the picture over them "
                   "(n %d, cell 0x%x)",
                   n, g[0].ch);
  ctui_wm_term_vt_free(vt);
}

static char clipped[64], clipped_mime[64];
static int clips;

static int on_clip(void *ctx, const CTUI_WM_TERM_VT_CLIP *items, int n) {
  (void)ctx;
  clips++;
  clipped[0] = clipped_mime[0] = '\0';
  if (n > 0) {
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
  test_osc52();
  test_search_hold();
  test_pty();
  return ctui_test_summary();
}
