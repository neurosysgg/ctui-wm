/* The lock screen's pieces that need no compositor: the password field
 * (widgets/lockview.c: typing, backspace over UTF-8, clearing, wiping,
 * ignoring keys while checking, the attempt count), its layout (the big
 * clock's size, what the primary and the other outputs show), the palette
 * (kitty's get-colors text, how cells resolve through it) and the
 * rasterizer (raster.c: a cell's pixels, block elements exact, wide
 * glyphs, only changed cells redrawn), the password checker (lockauth.c:
 * a forked child with a stub check, one attempt at a time, a dead checker
 * noticed) and the "lock" config. */
/* mkstemp() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "base/config.h"
#include "lockauth.h"
#include "lockview.h"
#include "raster.h"

#include "ctui.h"
#include "ctui_test.h"

#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int key(CTUI_WM_LOCKVIEW *lv, CTUI_KEYTYPE type, uint32_t ch,
               unsigned mods) {
  CTUI_KEYPRESS_EVENT_DATA kp = {.type = type, .ch = ch, .mods = mods};
  return ctui_wm_lockview_key(lv, &kp);
}

static int all_zero(const char *p, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (p[i]) {
      return 0;
    }
  }
  return 1;
}

static void test_field(void) {
  CTUI_WM_LOCKVIEW lv = ctui_wm_lockview_make(1);
  CTUI_TEST_ASSERT(key(&lv, CTUI_KEY_ENTER, 0, 0) == 0,
                   "Enter on an empty field does nothing");
  key(&lv, CTUI_KEY_CHAR, 'a', 0);
  key(&lv, CTUI_KEY_CHAR, 0xe9, 0); /* é: two bytes */
  key(&lv, CTUI_KEY_CHAR, 'b', CTUI_MOD_SHIFT);
  CTUI_TEST_ASSERT(strcmp(lv.input, "a\xc3\xa9"
                                    "b") == 0,
                   "typing appends UTF-8 (shift is just a letter)");
  key(&lv, CTUI_KEY_CHAR, 0x7f, 0);
  key(&lv, CTUI_KEY_CHAR, 0x7f, 0);
  CTUI_TEST_ASSERT(strcmp(lv.input, "a") == 0 &&
                       all_zero(lv.input + 1, sizeof lv.input - 1),
                   "backspace takes a whole character, the bytes zeroed");
  CTUI_TEST_ASSERT(key(&lv, CTUI_KEY_CHAR, 'x', CTUI_MOD_ALT) == 0 &&
                       key(&lv, CTUI_KEY_CHAR, 'c', CTUI_MOD_CTRL) == 0 &&
                       strcmp(lv.input, "a") == 0,
                   "alt/ctrl chords type nothing");
  key(&lv, CTUI_KEY_CHAR, 0x15, CTUI_MOD_CTRL);
  CTUI_TEST_ASSERT(lv.input[0] == '\0', "ctrl+u clears");
  key(&lv, CTUI_KEY_CHAR, 'z', 0);
  CTUI_TEST_ASSERT(key(&lv, CTUI_KEY_ESC, 0, 0) == CTUI_WM_LOCKVIEW_REDRAW &&
                       lv.input[0] == '\0',
                   "Esc clears");

  for (const char *p = "hunter2"; *p; p++) {
    key(&lv, CTUI_KEY_CHAR, (uint32_t)*p, 0);
  }
  int res = key(&lv, CTUI_KEY_ENTER, 0, 0);
  CTUI_TEST_ASSERT(res & CTUI_WM_LOCKVIEW_SUBMIT && lv.checking &&
                       strcmp(lv.input, "hunter2") == 0,
                   "Enter submits what's typed");
  CTUI_TEST_ASSERT(key(&lv, CTUI_KEY_CHAR, 'q', 0) == 0 &&
                       key(&lv, CTUI_KEY_ESC, 0, 0) == 0 &&
                       strcmp(lv.input, "hunter2") == 0,
                   "keys are ignored while checking");
  ctui_wm_lockview_result(&lv, 0, NULL);
  CTUI_TEST_ASSERT(!lv.checking && lv.attempts == 1 &&
                       all_zero(lv.input, sizeof lv.input) &&
                       strcmp(lv.message, "wrong password") == 0,
                   "a wrong attempt: wiped, counted, said");
  key(&lv, CTUI_KEY_CHAR, 'x', 0);
  key(&lv, CTUI_KEY_ENTER, 0, 0);
  ctui_wm_lockview_result(&lv, 0, "The account is locked");
  CTUI_TEST_ASSERT(lv.attempts == 2 &&
                       strcmp(lv.message, "The account is locked") == 0,
                   "PAM's own words are shown");
  key(&lv, CTUI_KEY_CHAR, 'y', 0);
  key(&lv, CTUI_KEY_ENTER, 0, 0);
  ctui_wm_lockview_result(&lv, 1, NULL);
  CTUI_TEST_ASSERT(lv.attempts == 0 && !lv.message[0] && !lv.input[0],
                   "success resets the count");

  for (int i = 0; i < 300; i++) {
    key(&lv, CTUI_KEY_CHAR, 'k', 0);
  }
  CTUI_TEST_ASSERT(strlen(lv.input) == sizeof lv.input - 1,
                   "the field stops at its size");

  CTUI_WM_LOCKVIEW side = ctui_wm_lockview_make(0);
  CTUI_TEST_ASSERT(key(&side, CTUI_KEY_CHAR, 'a', 0) == 0 && !side.input[0],
                   "an output without the field takes no keys");
}

static CTUI_SCREEN *render(CTUI_WM_LOCKVIEW *lv, int rows, int cols) {
  CTUI_COMPOSITOR *comp = ctui_compositor_create(rows, cols);
  CTUI_SCREEN *s = ctui_screen_create(rows, cols);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, cols, rows, lv, ctui_wm_lockview_render, NULL);
  ctui_widget_init(&w, comp);
  ctui_compositor_clear(comp);
  ctui_widget_dispatch_render(&w, comp);
  ctui_compositor_blit(comp, s);
  ctui_compositor_free(comp);
  return s;
}

static int screen_has(const CTUI_SCREEN *s, const char *text) {
  for (int r = 0; r < s->rows; r++) {
    if (ctui_test_row_contains((CTUI_SCREEN *)s, r, text)) {
      return 1;
    }
  }
  return 0;
}

static int count_ch(const CTUI_SCREEN *s, uint32_t ch) {
  int n = 0;
  for (int i = 0; i < s->rows * s->cols; i++) {
    n += s->cells[i].ch == ch;
  }
  return n;
}

static void test_layout(void) {
  int w, h;
  int s = ctui_wm_lockview_big_size("12:34", 200, 100, &w, &h);
  /* 4 digits of 5 + a colon of 1 + 4 gaps = 25 pixels wide, 7 tall */
  CTUI_TEST_ASSERT(s == 8 && w == 200 && h == 28,
                   "the big clock grows until the width runs out (s=%d)", s);
  s = ctui_wm_lockview_big_size("12:34", 200, 10, &w, &h);
  CTUI_TEST_ASSERT(s == 2 && h == 7, "... or the height");
  CTUI_TEST_ASSERT(ctui_wm_lockview_big_size("12:34", 20, 10, &w, &h) == 0,
                   "too small: no big clock");
  CTUI_TEST_ASSERT(ctui_wm_lockview_big_size("PM", 200, 100, &w, &h) == 0,
                   "letters aren't drawn big");

  CTUI_WM_LOCKVIEW lv = ctui_wm_lockview_make(1);
  lv.clock_format = "%H:%M";
  lv.date_format = "%Y";
  ctui_wm_lockview_tick(&lv, 0);
  strcpy(lv.input, "abc");
  lv.caps = 1;
  strcpy(lv.layout, "German");
  CTUI_SCREEN *scr = render(&lv, 40, 120);
  CTUI_TEST_ASSERT(count_ch(scr, 0x2588) > 20, "the big clock is drawn");
  CTUI_TEST_ASSERT(screen_has(scr, "1970"), "the date under it");
  CTUI_TEST_ASSERT(count_ch(scr, 0x25cf) == 3, "a dot per character typed");
  int dot = -1;
  for (int i = 0; i < scr->rows * scr->cols && dot < 0; i++) {
    dot = scr->cells[i].ch == 0x25cf ? i : -1;
  }
  CTUI_TEST_ASSERT(scr->cells[dot + 1].ch == ' ' &&
                       scr->cells[dot + 2].ch == 0x25cf,
                   "the dots are a cell apart");
  CTUI_TEST_ASSERT(!screen_has(scr, "abc"), "never the password itself");
  CTUI_TEST_ASSERT(screen_has(scr, "type your password"), "the hint");
  CTUI_TEST_ASSERT(screen_has(scr, "caps lock \xc2\xb7 German"),
                   "caps lock and the layout");
  ctui_screen_free(scr);

  lv.checking = 1;
  scr = render(&lv, 40, 120);
  CTUI_TEST_ASSERT(screen_has(scr, "checking"), "checking...");
  ctui_screen_free(scr);
  ctui_wm_lockview_result(&lv, 0, NULL);
  ctui_wm_lockview_result(&lv, 0, NULL);
  scr = render(&lv, 40, 120);
  CTUI_TEST_ASSERT(screen_has(scr, "wrong password (2)"),
                   "wrong, with the count from the second on");
  ctui_screen_free(scr);

  scr = render(&lv, 8, 30);
  CTUI_TEST_ASSERT(count_ch(scr, 0x2588) == 0 && screen_has(scr, "00:00"),
                   "no room: the clock as text");
  ctui_screen_free(scr);

  CTUI_WM_LOCKVIEW side = ctui_wm_lockview_make(0);
  ctui_wm_lockview_tick(&side, 0);
  scr = render(&side, 40, 120);
  CTUI_TEST_ASSERT(count_ch(scr, 0x2588) > 20 && count_ch(scr, 0x256d) == 0 &&
                       !screen_has(scr, "password"),
                   "another output: the clock and date only");
  ctui_screen_free(scr);
}

static void test_palette(void) {
  CTUI_WM_PALETTE p;
  ctui_wm_palette_default(&p);
  CTUI_TEST_ASSERT(p.color[1] == 0xcc0403 && p.color[16] == 0x000000 &&
                       p.color[231] == 0xffffff && p.color[255] == 0xeeeeee,
                   "defaults: kitty's 16, the cube, the greys");
  int n = ctui_wm_palette_parse(&p, "active_border_color #515053\n"
                                    "background           #1e1e1f\n"
                                    "color1               #a17efc\n"
                                    "color300             #ffffff\n"
                                    "cursor               none\n"
                                    "foreground           #97959d");
  CTUI_TEST_ASSERT(n == 3 && p.bg == 0x1e1e1f && p.fg == 0x97959d &&
                       p.color[1] == 0xa17efc,
                   "get-colors: colours, background, foreground (%d)", n);

  CTUI_CELL basic = {.fg = CTUI_COLOR_RED, .bg = CTUI_COLOR_DEFAULT};
  CTUI_CELL c256 = {.color_mode = CTUI_COLOR_MODE_256, .fg = 8, .bg = 232};
  CTUI_CELL rgb = {.color_mode = CTUI_COLOR_MODE_RGB,
                   .fg_r = 1,
                   .fg_g = 2,
                   .fg_b = 3,
                   .bg_r = 4,
                   .bg_g = 5,
                   .bg_b = 6};
  CTUI_CELL rgb_fg = {
      .color_mode = CTUI_COLOR_MODE_RGB_FG, .fg_r = 9, .bg = CTUI_COLOR_BLACK};
  CTUI_TEST_ASSERT(ctui_wm_palette_fg(&p, &basic) == 0xa17efc &&
                       ctui_wm_palette_bg(&p, &basic) == 0x1e1e1f,
                   "basic: colour N is paletteN-1, default is fg/bg");
  CTUI_TEST_ASSERT(ctui_wm_palette_fg(&p, &c256) == p.color[8] &&
                       ctui_wm_palette_bg(&p, &c256) == 0x080808,
                   "256: the index");
  CTUI_TEST_ASSERT(ctui_wm_palette_fg(&p, &rgb) == 0x010203 &&
                       ctui_wm_palette_bg(&p, &rgb) == 0x040506,
                   "rgb");
  CTUI_TEST_ASSERT(ctui_wm_palette_fg(&p, &rgb_fg) == 0x090000 &&
                       ctui_wm_palette_bg(&p, &rgb_fg) == p.color[0],
                   "rgb fg over a basic bg");
}

static void test_raster(void) {
  CTUI_WM_RASTER *r = ctui_wm_raster_open("monospace", 20);
  if (!r) {
    printf("  --  no monospace font: raster skipped\n");
    return;
  }
  int cw, ch;
  ctui_wm_raster_cell(r, &cw, &ch);
  CTUI_TEST_ASSERT(cw >= 8 && cw <= 16 && ch >= 18 && ch <= 32,
                   "a 20 px font: cells %dx%d", cw, ch);

  CTUI_WM_PALETTE pal;
  ctui_wm_palette_default(&pal);
  pal.fg = 0xffffff;
  pal.bg = 0x000000;
  CTUI_SCREEN *s = ctui_screen_create(1, 4);
  s->cells[0] = (CTUI_CELL){.ch = 0x2580}; /* upper half */
  s->cells[1] = (CTUI_CELL){.ch = 'M'};
  s->cells[2] = (CTUI_CELL){.ch = 0x4e2d}; /* wide */
  s->cells[3] = (CTUI_CELL){.ch = CTUI_CELL_CONT};
  int pw = cw * 4 + 2, ph = ch + 2;
  uint32_t *px = calloc((size_t)pw * (size_t)ph, 4);
  CTUI_CELL shown[4];
  memset(shown, 0xff, sizeof shown);
  ctui_wm_raster_fill(px, pw, pw, ph, 0, 0, pw, ph, 0x123456);
  ctui_wm_raster_draw(r, s, shown, &pal, px, pw, pw, ph, 1, 1);
#define PX(x, y) px[(size_t)(y) * (size_t)pw + (size_t)(x)]
  CTUI_TEST_ASSERT(PX(0, 0) == 0x123456 && PX(pw - 1, ph - 1) == 0x123456,
                   "the margin is left alone");
  CTUI_TEST_ASSERT(PX(1, 1) == 0xffffff && PX(cw, ch / 2) == 0xffffff &&
                       PX(1, ch / 2 + 1) == 0x000000 && PX(cw, ch) == 0,
                   "U+2580 is exactly the upper half");
  int lit = 0;
  for (int y = 1; y <= ch; y++) {
    for (int x = 1 + cw; x < 1 + 2 * cw; x++) {
      lit += PX(x, y) != 0;
    }
  }
  CTUI_TEST_ASSERT(lit > cw * ch / 8 && lit < cw * ch,
                   "M is drawn inside its cell (%d px)", lit);
  CTUI_TEST_ASSERT(memcmp(shown, s->cells, sizeof shown) == 0,
                   "shown is brought up to date");

  /* only a changed cell is redrawn: paint over M's cell, change the
   * first cell only, and the paint on M survives */
  ctui_wm_raster_fill(px, pw, pw, ph, 1 + cw, 1, cw, ch, 0x00ff00);
  s->cells[0].ch = 0x2584; /* lower half */
  ctui_wm_raster_draw(r, s, shown, &pal, px, pw, pw, ph, 1, 1);
  CTUI_TEST_ASSERT(PX(1 + cw, 1) == 0x00ff00 && PX(1, 1) == 0 &&
                       PX(1, ch) == 0xffffff,
                   "only changed cells are redrawn");
  CTUI_CELL wide_changed = s->cells[3];
  ctui_wm_raster_fill(px, pw, pw, ph, 1 + 2 * cw, 1, 2 * cw, ch, 0x00ff00);
  shown[3].ch = 'x'; /* as if the continuation had changed */
  ctui_wm_raster_draw(r, s, shown, &pal, px, pw, pw, ph, 1, 1);
  CTUI_TEST_ASSERT(PX(1 + 2 * cw, 1) == 0 && PX(4 * cw, ch) == 0 &&
                       shown[3].ch == wide_changed.ch,
                   "a wide glyph is redrawn over both its cells");

  /* clipped: a grid bigger than the pixels */
  ctui_wm_raster_draw(r, s, NULL, &pal, px, pw, cw, ch, 0, 0);
  CTUI_TEST_ASSERT(1, "a grid past the pixels is clipped (no crash)");
  free(px);
  ctui_screen_free(s);
  /* ctui-host's provider: a glyph's coverage centred in a buffer */
  unsigned char cov[24 * 40];
  int rc = ctui_wm_raster_coverage(r, 'M', cov, 24, 40, 30);
  int ink = 0, left = 0, right = 0, below = 0;
  for (int y = 0; y < 40; y++) {
    for (int x = 0; x < 24; x++) {
      int a = cov[y * 24 + x] > 128;
      ink += a;
      left += a && x < 2;
      right += a && x >= 22;
      below += a && y > 30;
    }
  }
  CTUI_TEST_ASSERT(rc == 0 && ink > 20 && !left && !right && !below,
                   "M's coverage: inked (%d px), centred, on the baseline",
                   ink);
  unsigned char tiny[2 * 2];
  CTUI_TEST_ASSERT(ctui_wm_raster_coverage(r, 'M', tiny, 2, 2, 1) == 0,
                   "into a buffer smaller than the glyph: clipped");
  memset(cov, 0xff, sizeof cov);
  rc = ctui_wm_raster_coverage(r, ' ', cov, 24, 40, 30);
  int clear = 1;
  for (size_t i = 0; i < sizeof cov; i++) {
    clear &= cov[i] == 0;
  }
  CTUI_TEST_ASSERT(rc == 0 && clear, "a space: had, and blank");
  ctui_wm_raster_free(r);
#undef PX
}

/* "right" is right, "locked" gets faillock's words, else wrong */
static int stub_check(const char *service, const char *user,
                      const char *password, char *msg, size_t cap) {
  snprintf(msg, cap, "%s", "");
  if (strcmp(service, "stub") != 0 || !user || !*user) {
    snprintf(msg, cap, "bad service/user");
    return 0;
  }
  if (strcmp(password, "locked") == 0) {
    snprintf(msg, cap, "The account is locked due to 3 failed logins.");
  }
  return strcmp(password, "right") == 0;
}

static int attempt(CTUI_WM_LOCKAUTH *a, const char *password, char *msg,
                   size_t cap) {
  if (ctui_wm_lockauth_send(a, password) != 0) {
    return -2;
  }
  struct pollfd p = {.fd = a->fd, .events = POLLIN};
  if (poll(&p, 1, 2000) != 1) {
    return -3;
  }
  int ok = -1;
  int rc = ctui_wm_lockauth_read(a, &ok, msg, cap);
  return rc == 1 ? ok : rc;
}

static void test_auth(void) {
  CTUI_WM_LOCKAUTH a;
  char msg[256];
  CTUI_TEST_ASSERT(ctui_wm_lockauth_start(&a, "stub", stub_check) == 0 &&
                       a.pid > 0 && a.fd >= 0,
                   "the checker forks");
  CTUI_TEST_ASSERT(attempt(&a, "wrong", msg, sizeof msg) == 0 && !msg[0],
                   "a wrong password: no, nothing said");
  CTUI_TEST_ASSERT(!a.waiting, "the answer ends the wait");
  CTUI_TEST_ASSERT(attempt(&a, "locked", msg, sizeof msg) == 0 &&
                       strstr(msg, "account is locked"),
                   "PAM's message comes back: %s", msg);
  CTUI_TEST_ASSERT(attempt(&a, "right", msg, sizeof msg) == 1,
                   "the right one: yes (user and service passed on)");
  char longpw[400];
  memset(longpw, 'x', sizeof longpw - 1);
  longpw[sizeof longpw - 1] = '\0';
  CTUI_TEST_ASSERT(attempt(&a, longpw, msg, sizeof msg) == 0,
                   "an overlong password is cut, not a crash");

  /* dead but not yet reaped (WNOWAIT): a send only fails once the child
   * is gone -- right after the kill it may still land, and then the read
   * notices instead (both paths end in lock.c's checker_lost()) */
  pid_t dead = a.pid;
  kill(dead, SIGKILL);
  siginfo_t si;
  waitid(P_PID, (id_t)dead, &si, WEXITED | WNOWAIT);
  CTUI_TEST_ASSERT(ctui_wm_lockauth_send(&a, "right") != 0,
                   "a dead checker is noticed");
  ctui_wm_lockauth_stop(&a);
  CTUI_TEST_ASSERT(a.fd < 0 && a.pid < 0 && kill(dead, 0) != 0, "and reaped");

  ctui_wm_lockauth_start(&a, "stub", stub_check);
  pid_t pid = a.pid;
  ctui_wm_lockauth_stop(&a);
  CTUI_TEST_ASSERT(kill(pid, 0) != 0 && a.fd < 0,
                   "stop ends the checker and reaps it");

  CTUI_TEST_ASSERT(!ctui_wm_lockauth_service_ok("ctui-wm-no-such-service"),
                   "a missing PAM service is spotted");
  CTUI_TEST_ASSERT(ctui_wm_lockauth_service_ok("other") ||
                       ctui_wm_lockauth_service_ok("login"),
                   "an installed one is found");
}

static CTUI_WM_CONFIG *load(const char *json, char *err, size_t cap) {
  char path[] = "/tmp/ctui-wm-lock-test-XXXXXX";
  int fd = mkstemp(path);
  if (fd < 0) {
    return NULL;
  }
  if (write(fd, json, strlen(json)) < 0) {
    close(fd);
    return NULL;
  }
  close(fd);
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(path, err, cap);
  unlink(path);
  return cfg;
}

static void test_config(void) {
  char err[512] = "";
  const char *screens = "\"screens\": {}";
  char json[512];
  snprintf(json, sizeof json, "{%s}", screens);
  CTUI_WM_CONFIG *cfg = load(json, err, sizeof err);
  CTUI_TEST_ASSERT(cfg && !cfg->lock.font && cfg->lock.size == 0 &&
                       !cfg->lock.clock,
                   "no \"lock\": kitty's font, the widget's formats (%s)", err);
  ctui_wm_config_free(cfg);
  snprintf(json, sizeof json,
           "{%s, \"lock\": {\"font\": \"Iosevka\", \"size\": 16, "
           "\"clock\": \"%%I:%%M\", \"date\": \"%%p\", "
           "\"pam_service\": \"swaylock\"}}",
           screens);
  cfg = load(json, err, sizeof err);
  CTUI_TEST_ASSERT(cfg && strcmp(cfg->lock.font, "Iosevka") == 0 &&
                       cfg->lock.size == 16 &&
                       strcmp(cfg->lock.clock, "%I:%M") == 0 &&
                       strcmp(cfg->lock.date, "%p") == 0 &&
                       strcmp(cfg->lock.pam_service, "swaylock") == 0,
                   "\"lock\" read (%s)", err);
  ctui_wm_config_free(cfg);
  snprintf(json, sizeof json, "{%s, \"lock\": {\"size\": 1}}", screens);
  cfg = load(json, err, sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "size"), "a silly size: %s", err);
  snprintf(json, sizeof json, "{%s, \"lock\": {\"font\": 3}}", screens);
  cfg = load(json, err, sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "font"), "a font that isn't a name");
}

int main(void) {
  /* the clock tests format the epoch */
  setenv("TZ", "UTC", 1);
  tzset();
  ctui_log_init(E_ALL);
  test_field();
  test_layout();
  test_palette();
  test_raster();
  test_auth();
  test_config();
  return ctui_test_summary();
}
