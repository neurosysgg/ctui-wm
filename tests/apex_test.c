/* The apex plugin without the keyboard: the picture (pixels, the clock,
 * the burn-in shift), the reports (OLED, colours), the config and the
 * uevent parser, and the service on a fake transport (what it sends when
 * the board comes, idles, wakes, takes commands and goes). */
/* setenv(), tzset() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "apex.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static CTUI_WM_JSON *parse(const char *text) {
  char err[128] = "";
  return ctui_wm_json_parse(text, err, sizeof err);
}

/* --- a fake board: what was sent --- */

typedef struct {
  int feature;
  unsigned char buf[CTUI_WM_APEX_RGB_REPORT];
  size_t n;
} SENT;

static SENT sent[64];
static int sent_n;
static int fail_sends;

static int fake_send(CTUI_WM_APEX *k, int feature, const unsigned char *buf,
                     size_t n) {
  (void)k;
  if (fail_sends) {
    return -1;
  }
  if (sent_n < (int)(sizeof sent / sizeof *sent)) {
    SENT *s = &sent[sent_n++];
    s->feature = feature;
    s->n = n < sizeof s->buf ? n : sizeof s->buf;
    memcpy(s->buf, buf, s->n);
  }
  return 0;
}

/* 12:34:50 UTC */
static time_t fake_wall(void) { return 45290; }

/* the last frame sent, or NULL */
static const SENT *last_frame(void) {
  for (int i = sent_n - 1; i >= 0; i--) {
    if (sent[i].feature && sent[i].buf[0] == CTUI_WM_APEX_OLED_ID) {
      return &sent[i];
    }
  }
  return NULL;
}

static int lit(const SENT *s) {
  int on = 0;
  for (int i = 1; i <= CTUI_WM_APEX_FRAME; i++) {
    on += s->buf[i] != 0;
  }
  return on;
}

static void test_picture(void) {
  CTUI_WM_APEX_BITS b = {0};
  ctui_wm_apex_px(&b, 0, 0, 1);
  ctui_wm_apex_px(&b, 9, 1, 1);
  ctui_wm_apex_px(&b, 127, 39, 1);
  ctui_wm_apex_px(&b, 128, 0, 1); /* off the screen: nothing */
  ctui_wm_apex_px(&b, -1, 5, 1);
  CTUI_TEST_ASSERT(b.px[0] == 0x80 && b.px[16 + 1] == 0x40 &&
                       b.px[CTUI_WM_APEX_FRAME - 1] == 0x01 &&
                       ctui_wm_apex_px_get(&b, 9, 1) &&
                       !ctui_wm_apex_px_get(&b, 8, 1) &&
                       !ctui_wm_apex_px_get(&b, 200, 1),
                   "pixels: row-major, 16 bytes a row, leftmost the top bit");
  ctui_wm_apex_px(&b, 9, 1, 0);
  CTUI_TEST_ASSERT(b.px[17] == 0, "pixels: cleared");
  ctui_wm_apex_fill(&b, 120, 36, 20, 20, 1);
  CTUI_TEST_ASSERT(ctui_wm_apex_px_get(&b, 127, 39) &&
                       ctui_wm_apex_px_get(&b, 120, 36) &&
                       !ctui_wm_apex_px_get(&b, 119, 36),
                   "fill: clipped at the edge");

  ctui_wm_apex_clock(&b, 12, 34);
  /* HH:MM is 100 px wide from x 14, 28 px high from y 6; "1"'s top row is
   * its middle column: x 14 + 2*4 */
  CTUI_TEST_ASSERT(
      ctui_wm_apex_px_get(&b, 22, 6) && ctui_wm_apex_px_get(&b, 25, 9) &&
          !ctui_wm_apex_px_get(&b, 14, 6) && !ctui_wm_apex_px_get(&b, 0, 0) &&
          !ctui_wm_apex_px_get(&b, 13, 20) && !ctui_wm_apex_px_get(&b, 114, 20),
      "clock: \"1\" where it belongs, nothing outside");
  /* the colon: x 14 + 2*24 = 62, rows 2 and 4 of 7 */
  CTUI_TEST_ASSERT(ctui_wm_apex_px_get(&b, 62, 14) &&
                       ctui_wm_apex_px_get(&b, 65, 22) &&
                       !ctui_wm_apex_px_get(&b, 62, 18),
                   "clock: the colon's two dots");
  CTUI_WM_APEX_BITS b2;
  ctui_wm_apex_clock(&b2, 12, 35);
  CTUI_TEST_ASSERT(memcmp(&b, &b2, sizeof b) != 0 &&
                       memcmp(b.px, b2.px, 16 * 6) == 0,
                   "clock: another minute, another picture");

  int seen[3][3] = {{0}}, dx, dy;
  for (int n = 0; n < 9; n++) {
    ctui_wm_apex_shift(n, &dx, &dy);
    seen[dy + 1][dx + 1]++;
  }
  ctui_wm_apex_shift(9, &dx, &dy);
  int all = 1;
  for (int y = 0; y < 3; y++) {
    for (int x = 0; x < 3; x++) {
      all &= seen[y][x] == 1;
    }
  }
  CTUI_TEST_ASSERT(all && dx == 0 && dy == 0,
                   "shift: each of the nine offsets once, then round again");
}

static void test_reports(void) {
  CTUI_WM_APEX_BITS b = {0};
  ctui_wm_apex_px(&b, 0, 0, 1);
  ctui_wm_apex_px(&b, 127, 39, 1);
  ctui_wm_apex_px(&b, 64, 20, 1);
  unsigned char r[CTUI_WM_APEX_OLED_REPORT];
  ctui_wm_apex_oled_report(&b, 0, 0, r);
  CTUI_TEST_ASSERT(r[0] == 0x61 && r[1] == 0x80 && r[640] == 0x01 &&
                       r[641] == 0 && r[1 + 20 * 16 + 8] == 0x80,
                   "OLED: 0x61, the 640 bytes as they are, one spare");
  ctui_wm_apex_oled_report(&b, 1, -1, r);
  CTUI_WM_APEX_BITS *m = (CTUI_WM_APEX_BITS *)(r + 1);
  CTUI_TEST_ASSERT(r[0] == 0x61 && ctui_wm_apex_px_get(m, 65, 19) &&
                       !ctui_wm_apex_px_get(m, 64, 20) &&
                       ctui_wm_apex_px_get(m, 1, 0) == 0 &&
                       !ctui_wm_apex_px_get(m, 127, 38),
                   "OLED: shifted, what leaves the screen is lost");

  unsigned char rgb[2][3] = {{1, 2, 3}, {0xff, 0x80, 0}};
  unsigned char keys[2] = {0x04, 0xe0};
  unsigned char c[CTUI_WM_APEX_RGB_REPORT];
  int n = ctui_wm_apex_rgb_report(keys, (const unsigned char (*)[3])rgb, 2, c);
  CTUI_TEST_ASSERT(n == 2 && c[0] == 0 && c[1] == 0x3a && c[2] == 2 &&
                       c[3] == 0x04 && c[4] == 1 && c[6] == 3 && c[7] == 0xe0 &&
                       c[8] == 0xff && c[9] == 0x80 && c[11] == 0,
                   "colours: 0 0x3a count, then usage R G B per key");
  const unsigned char *all;
  int kn = ctui_wm_apex_keys(&all);
  CTUI_TEST_ASSERT(kn == 112 && kn <= CTUI_WM_APEX_RGB_KEYS && all[0] == 0x04 &&
                       all[kn - 1] == 0xfb,
                   "colours: the board's 112 keys fit one report");

  unsigned char col[3];
  CTUI_TEST_ASSERT(ctui_wm_apex_color("#ff8000", col) == 0 && col[0] == 0xff &&
                       col[1] == 0x80 && col[2] == 0 &&
                       ctui_wm_apex_color("#FfA0b1", col) == 0 &&
                       col[2] == 0xb1 &&
                       ctui_wm_apex_color("ff8000", col) < 0 &&
                       ctui_wm_apex_color("#ff80", col) < 0 &&
                       ctui_wm_apex_color("#ff800g", col) < 0 &&
                       ctui_wm_apex_color(NULL, col) < 0,
                   "colour: #rrggbb only");

  CTUI_TEST_ASSERT(
      ctui_wm_apex_uevent("DRIVER=hid-generic\nHID_ID=0003:00001038:00001610\n"
                          "HID_NAME=SteelSeries SteelSeries Apex Pro\n"
                          "HID_PHYS=usb-0000:0d:00.3-3/input1\nHID_UNIQ=\n") ==
              1 &&
          ctui_wm_apex_uevent("HID_PHYS=usb-0000:0d:00.3-3/input4\n"
                              "HID_ID=0003:00001038:00001610") == 4 &&
          ctui_wm_apex_uevent("HID_ID=0003:00001038:00001614\n"
                              "HID_PHYS=usb-0000:0d:00.3-3/input1\n") < 0 &&
          ctui_wm_apex_uevent("HID_ID=0003:00001038:00001610\n") < 0 &&
          ctui_wm_apex_uevent("HID_ID=0003:00001038:00001610\n"
                              "HID_PHYS=usb-0000:0d:00.3-3/input9\n") < 0 &&
          ctui_wm_apex_uevent("") < 0,
      "uevent: the 1610's nodes by interface, nothing else");
}

static void test_config(void) {
  static const struct {
    const char *text;
    int ok;
  } CASES[] = {
      {"{}", 1},
      {"{\"show\":\"none\",\"blank_after\":0,\"shift_every\":0}", 1},
      {"{\"color\":\"#102030\"}", 1},
      {"{\"show\":\"weather\"}", 0},
      {"{\"blank_after\":-5}", 0},
      {"{\"shift_every\":\"often\"}", 0},
      {"{\"color\":\"red\"}", 0},
      {"[]", 0},
  };
  for (size_t i = 0; i < sizeof CASES / sizeof *CASES; i++) {
    CTUI_WM_JSON *s = parse(CASES[i].text);
    CTUI_WM_APEX k;
    char err[128] = "";
    int r = ctui_wm_apex_init(&k, s, err, sizeof err);
    char what[160];
    snprintf(what, sizeof what, "config %s: %s", CASES[i].text,
             CASES[i].ok ? "fine" : "refused with why");
    CTUI_TEST_ASSERT(CASES[i].ok ? r == 0 : r < 0 && err[0], "%s", what);
    ctui_wm_json_free(s);
  }
  CTUI_WM_APEX k;
  char err[128];
  ctui_wm_apex_init(&k, NULL, err, sizeof err);
  CTUI_TEST_ASSERT(k.show == CTUI_WM_APEX_SHOW_CLOCK && k.blank_ms == 300000 &&
                       k.shift_ms == 60000 && !k.has_color && k.epfd < 0 &&
                       k.fds[1] < 0,
                   "config: the defaults (clock, dark after 5 min, shift a "
                   "minute, the board's own colours)");
}

static void test_service(void) {
  setenv("TZ", "UTC", 1);
  tzset();
  CTUI_WM_JSON *s =
      parse("{\"blank_after\":60,\"shift_every\":30,\"color\":\"#0000ff\"}");
  CTUI_WM_APEX k;
  char err[128];
  ctui_wm_apex_init(&k, s, err, sizeof err);
  ctui_wm_json_free(s);
  k.send = fake_send;
  k.wall = fake_wall;
  sent_n = 0;
  CTUI_TEST_ASSERT(ctui_wm_apex_next_ms(&k, 0) == -1,
                   "no board, not opened: nothing to wait for");
  ctui_wm_apex_draw(&k, 0);
  CTUI_TEST_ASSERT(sent_n == 0, "no board: nothing sent");

  int p[2];
  CTUI_TEST_ASSERT(pipe(p) == 0, "a stand-in fd for the command node");
  close(p[1]);
  k.fds[1] = p[0];
  long now = 1000;
  ctui_wm_apex_attach(&k, now);
  const SENT *f = last_frame();
  CTUI_TEST_ASSERT(sent_n == 3 && !sent[0].feature && sent[0].n == 65 &&
                       sent[0].buf[1] == 0x90 && sent[1].feature &&
                       sent[1].n == 643 && sent[1].buf[1] == 0x3a &&
                       sent[1].buf[2] == 112 && sent[1].buf[4] == 0 &&
                       sent[1].buf[6] == 0xff && f && f->n == 642 && lit(f),
                   "attach: the firmware asked, the colours, the clock");
  unsigned char fw[64] = "4.16.6";
  ctui_wm_apex_input(&k, 1, fw, 64, now);
  CTUI_TEST_ASSERT(strcmp(k.firmware, "4.16.6") == 0,
                   "the firmware's answer read");
  /* 12:34:50: the next minute in 10 s, before the shift (30 s) */
  CTUI_TEST_ASSERT(ctui_wm_apex_next_ms(&k, now) == 10000,
                   "next: the clock's next minute");
  ctui_wm_apex_tick(&k, now + 5000);
  CTUI_TEST_ASSERT(sent_n == 3, "tick: nothing due, nothing sent");
  now += 10000;
  ctui_wm_apex_tick(&k, now);
  CTUI_TEST_ASSERT(sent_n == 4 && last_frame() == &sent[3],
                   "tick: a new minute, a new frame");

  /* the shift at 31 s: the same picture a pixel over */
  unsigned char before[CTUI_WM_APEX_OLED_REPORT];
  memcpy(before, sent[3].buf, sizeof before);
  ctui_wm_apex_tick(&k, 31000);
  CTUI_TEST_ASSERT(sent_n == 5 && k.shift_n == 1 &&
                       memcmp(before, sent[4].buf, sizeof before) != 0 &&
                       lit(&sent[4]) > 0,
                   "tick: the burn-in shift moves the picture");

  /* no key for 60 s: dark, then nothing more to do but wait for a key */
  ctui_wm_apex_tick(&k, 61000);
  f = last_frame();
  CTUI_TEST_ASSERT(k.blanked && f && lit(f) == 0 &&
                       ctui_wm_apex_next_ms(&k, 61000) == -1,
                   "idle: the OLED goes dark, no timer runs");
  int n = sent_n;
  ctui_wm_apex_tick(&k, 200000);
  CTUI_TEST_ASSERT(sent_n == n, "idle: dark stays dark quietly");
  unsigned char key[8] = {0, 0, 0x04};
  ctui_wm_apex_input(&k, 2, key, 8, 200000);
  f = last_frame();
  CTUI_TEST_ASSERT(!k.blanked && f && lit(f) > 0 && k.last_key == 200000,
                   "a key wakes it");
  ctui_wm_apex_input(&k, 3, key, 3, 230000);
  CTUI_TEST_ASSERT(k.last_key == 230000, "the roller counts as activity");

  /* iface 4: each new kind logged once */
  unsigned char ev[64] = {0x05, 0x01};
  ctui_wm_apex_input(&k, 4, ev, 64, 230000);
  ctui_wm_apex_input(&k, 4, ev, 64, 230001);
  ev[1] = 0x02;
  ctui_wm_apex_input(&k, 4, ev, 64, 230002);
  CTUI_TEST_ASSERT(k.event_n == 2 && k.last_key == 230000,
                   "events: kinds kept once each, not activity");

  /* commands */
  CTUI_WM_JSON *m = parse("{\"cmd\":\"keyboard\",\"action\":\"blank\"}");
  CTUI_TEST_ASSERT(ctui_wm_apex_command(&k, m, 231000) && k.held_dark &&
                       lit(last_frame()) == 0,
                   "blank: dark at once");
  ctui_wm_json_free(m);
  ctui_wm_apex_input(&k, 2, key, 8, 232000);
  CTUI_TEST_ASSERT(lit(last_frame()) == 0, "blank: keys don't wake it");
  m = parse("{\"cmd\":\"keyboard\",\"action\":\"wake\"}");
  CTUI_TEST_ASSERT(ctui_wm_apex_command(&k, m, 233000) && !k.held_dark &&
                       lit(last_frame()) > 0,
                   "wake: the clock back");
  ctui_wm_json_free(m);
  m = parse("{\"cmd\":\"keyboard\",\"action\":\"show\",\"what\":\"none\"}");
  CTUI_TEST_ASSERT(ctui_wm_apex_command(&k, m, 234000) &&
                       lit(last_frame()) == 0,
                   "show none: dark");
  ctui_wm_json_free(m);
  m = parse("{\"cmd\":\"keyboard\",\"action\":\"show\",\"what\":\"x\"}");
  CTUI_TEST_ASSERT(!ctui_wm_apex_command(&k, m, 234000),
                   "show: an unknown program isn't ours");
  ctui_wm_json_free(m);
  m = parse(
      "{\"cmd\":\"keyboard\",\"action\":\"color\",\"value\":\"#ff0000\"}");
  n = sent_n;
  CTUI_TEST_ASSERT(ctui_wm_apex_command(&k, m, 235000) && sent_n == n + 1 &&
                       sent[n].buf[1] == 0x3a && sent[n].buf[4] == 0xff,
                   "color: every key red");
  ctui_wm_json_free(m);
  m = parse("{\"cmd\":\"keyboard\",\"action\":\"color\",\"value\":\"\"}");
  CTUI_TEST_ASSERT(ctui_wm_apex_command(&k, m, 235000) && sent_n == n + 2 &&
                       !sent[n + 1].feature && sent[n + 1].buf[1] == 0x3b &&
                       !k.lit_rgb,
                   "color \"\": the board's own lighting back (0x3b)");
  ctui_wm_json_free(m);
  m = parse("{\"cmd\":\"keyboard\",\"action\":\"reboot\"}");
  CTUI_TEST_ASSERT(!ctui_wm_apex_command(&k, m, 235000),
                   "an unknown action isn't ours");
  ctui_wm_json_free(m);

  m = parse(
      "{\"cmd\":\"keyboard\",\"action\":\"color\",\"value\":\"#00ff00\"}");
  ctui_wm_apex_command(&k, m, 236000);
  ctui_wm_json_free(m);
  n = sent_n;
  ctui_wm_apex_free(&k);
  CTUI_TEST_ASSERT(sent_n == n + 2 && sent[n].buf[0] == 0x61 &&
                       lit(&sent[n]) == 0 && sent[n + 1].buf[1] == 0x3b &&
                       k.fds[1] < 0,
                   "free: the OLED dark, the lighting handed back, closed");

  /* a board that refuses: nothing breaks */
  ctui_wm_apex_init(&k, NULL, err, sizeof err);
  k.send = fake_send;
  k.wall = fake_wall;
  CTUI_TEST_ASSERT(pipe(p) == 0, "another stand-in");
  close(p[1]);
  k.fds[1] = p[0];
  fail_sends = 1;
  ctui_wm_apex_attach(&k, 0);
  CTUI_TEST_ASSERT(!k.lit_rgb, "failed sends: no colours claimed");
  fail_sends = 0;
  ctui_wm_apex_free(&k);
}

int main(void) {
  ctui_log_init(E_WRN | E_ERR);
  test_picture();
  test_reports();
  test_config();
  test_service();
  ctui_log_shutdown();
  return ctui_test_summary();
}
