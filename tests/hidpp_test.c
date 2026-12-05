/* The hidpp plugin without a real mouse: the uevent parser and the DPI
 * lists, a fake HID++ mouse on a socketpair driving the store (the probe,
 * host mode with the wants, a reconnect, timeouts and the receiver's
 * errors), the popup widget (hidppview.c), and the extras by a battery in
 * the battery widget (widgets/batview.c). */
/* strdup(), mkdtemp() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "hidpp_internal.h"
#include "hidppview.h"
#include "widgets/batview.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static CTUI_JSON *parse(const char *text) {
  char err[128] = "";
  return ctui_json_parse(text, err, sizeof err);
}

/* --- a fake mouse: the Superlight 2's features at its indices --- */

enum { F_WSTATUS = 4, F_DPI = 9, F_RATE = 12, F_ONBOARD = 13 };
/* the G502 X PLUS's (Solaar's dump): the older 0x2201 / 0x8060 */
enum { G_DPI = 7, G_RGB = 9, G_PERKEY = 10, G_ONBOARD = 11, G_RATE = 13 };
/* its one zone's effects: cycle, static, disabled, breathe */
static const int G_EFFECTS[] = {0x03, 0x01, 0x00, 0x0a};

/* the G502 X PLUS's ROM profile 1 as read from a real one (255 bytes:
 * 1 ms, DPI level 2 of 800/1200/1600/2400/3200, 11 buttons) */
static const unsigned char G_ROM[255] = {
    0x01, 0x02, 0x00, 0x20, 0x03, 0xb0, 0x04, 0x40, 0x06, 0x60, 0x09, 0x80,
    0x0c, 0xff, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0x3c, 0x00, 0x2c, 0x01, 0x80, 0x01, 0x00, 0x01,
    0x80, 0x01, 0x00, 0x02, 0x80, 0x01, 0x00, 0x04, 0x80, 0x01, 0x00, 0x08,
    0x90, 0x07, 0x00, 0x00, 0x80, 0x01, 0x00, 0x10, 0x90, 0x01, 0x00, 0x00,
    0x90, 0x02, 0x00, 0x00, 0x90, 0x0a, 0x00, 0x00, 0x90, 0x03, 0x00, 0x00,
    0x90, 0x04, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x64, 0x00, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x64,
    0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x64, 0x00,
    0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x64, 0x00, 0x00,
    0x03, 0xff, 0xff,
};

/* 100..25600 by 50, in one reply */
static const unsigned char G_DPI_LIST[] = {0x00, 0x64, 0xe0, 0x32,
                                           0x64, 0x00, 0x00, 0x00};

/* 100..2000 by 50, 3000..32000 by 100: two pages of 13 bytes */
static const unsigned char DPI_LIST[] = {0x00, 0x64, 0xe0, 0x32, 0x07,
                                         0xd0, 0x0b, 0xb8, 0xe0, 0x64,
                                         0x7d, 0x00, 0x00, 0x00};

typedef struct {
  int fd;
  int asleep; /* answer as the receiver does for a device that isn't there */
  int mute;   /* don't answer at all */
  int mode;   /* 1 onboard, 2 host */
  int dpi, lod, rate_bit;
  int requests;
  int v1;                /* the G502: 0x2201 + 0x8060, no 0x2202 / 0x8061 */
  int rate_ms;           /* v1's rate */
  int sw_mode, sw_flags; /* 0x8071's software control */
  int effect, color;     /* the zone's effect (index) and colour */
  int rgb_sets;          /* effects set */
  int led[256];          /* 0x8081: each key's colour as set */
  int shown[9];          /* keys 1-8 as the last frame showed them */
  int frames;
  /* 0x8100's memory: the ROM profile, sector 0 (the directory), 1 (slot
   * 1); the write going on; the profile and DPI level picked */
  unsigned char mem[2][255];
  int wsector, wlen, wpos, writes;
  int profile, level, level_sets;
} FAKE;

static int fake_v1(FAKE *f, const unsigned char *q, unsigned char *p) {
  int func = q[3] >> 4;
  const unsigned char *a = q + 4;
  if (q[2] == 0 && func == 0) {
    int code = a[0] << 8 | a[1];
    p[0] = code == 0x2201   ? G_DPI
           : code == 0x8060 ? G_RATE
           : code == 0x8071 ? G_RGB
           : code == 0x8081 ? G_PERKEY
           : code == 0x8100 ? G_ONBOARD
           : code == 0x1d4b ? F_WSTATUS
                            : 0;
  } else if (q[2] == G_DPI && func == 1) {
    p[0] = a[0];
    memcpy(p + 1, G_DPI_LIST, sizeof G_DPI_LIST);
  } else if (q[2] == G_DPI && func == 2) {
    p[0] = a[0];
    p[1] = (unsigned char)(f->dpi >> 8);
    p[2] = (unsigned char)f->dpi;
    p[3] = 0x03; /* the default, 800 */
    p[4] = 0x20;
  } else if (q[2] == G_DPI && func == 3) {
    f->dpi = a[1] << 8 | a[2];
  } else if (q[2] == G_RATE && func == 0) {
    p[0] = 0x8b; /* 1, 2, 4, 8 ms */
  } else if (q[2] == G_RATE && func == 1) {
    p[0] = (unsigned char)f->rate_ms;
  } else if (q[2] == G_RATE && func == 2) {
    f->rate_ms = a[0];
  } else if (q[2] == G_ONBOARD && func == 1) {
    f->mode = a[0];
  } else if (q[2] == G_ONBOARD && func == 2) {
    p[0] = (unsigned char)f->mode;
  } else if (q[2] == G_ONBOARD && func == 4) {
    p[1] = (unsigned char)(f->profile ? f->profile : 1);
  } else if (q[2] == G_ONBOARD && func == 0) {
    static const unsigned char desc[] = {1, 0x0a, 1, 5, 2, 11, 16, 0, 255};
    memcpy(p, desc, sizeof desc);
  } else if (q[2] == G_ONBOARD && func == 3) {
    f->profile = a[0] << 8 | a[1];
  } else if (q[2] == G_ONBOARD && func == 5) {
    int sector = a[0] << 8 | a[1], off = a[2] << 8 | a[3];
    const unsigned char *m = sector == 0x0101 ? G_ROM
                             : sector <= 1    ? f->mem[sector]
                                              : NULL;
    if (!m || off + 16 > 255) {
      return 0;
    }
    memcpy(p, m + off, 16);
  } else if (q[2] == G_ONBOARD && func == 6) {
    f->wsector = a[0] << 8 | a[1];
    f->wlen = a[4] << 8 | a[5];
    f->wpos = 0;
    if (f->wsector > 1 || f->wlen != 255) {
      return 0;
    }
  } else if (q[2] == G_ONBOARD && func == 7) {
    for (int i = 0; i < 16 && f->wpos < f->wlen; i++) {
      f->mem[f->wsector][f->wpos++] = a[i];
    }
  } else if (q[2] == G_ONBOARD && func == 8) {
    f->writes += f->wpos == f->wlen;
  } else if (q[2] == G_ONBOARD && func == 0xc) {
    f->level = a[0];
    f->level_sets++;
  } else if (q[2] == G_RGB && func == 0) {
    int n = (int)(sizeof G_EFFECTS / sizeof *G_EFFECTS);
    p[0] = a[0];
    p[1] = a[1];
    if (a[0] == 0xff) {
      p[2] = 1; /* zones */
    } else if (a[0] != 0) {
      return 0;
    } else if (a[1] == 0xff) {
      p[2] = 0x00; /* location: primary */
      p[3] = 0x01;
      p[4] = (unsigned char)n;
    } else if (a[1] < n) {
      p[3] = (unsigned char)G_EFFECTS[a[1]];
    } else {
      return 0;
    }
  } else if (q[2] == G_RGB && func == 1) {
    f->effect = a[1];
    f->color = a[2] << 16 | a[3] << 8 | a[4];
    f->rgb_sets++;
  } else if (q[2] == G_RGB && func == 5) {
    f->sw_mode = a[1];
    f->sw_flags = a[2];
  } else if (q[2] == G_PERKEY && func == 0) {
    p[0] = 0; /* the real one's pages: keys 1-8 (and bit 0, key 0) */
    p[1] = a[1];
    if (a[1] == 0) {
      p[2] = 0xff;
      p[3] = 0x01;
    }
  } else if (q[2] == G_PERKEY && func == 1) {
    for (int i = 0; i < 4 && a[i * 4]; i++) {
      f->led[a[i * 4]] = a[i * 4 + 1] << 16 | a[i * 4 + 2] << 8 | a[i * 4 + 3];
    }
  } else if (q[2] == G_PERKEY && func == 7) {
    for (int k = 1; k <= 8; k++) {
      f->shown[k] = f->led[k];
    }
    f->frames++;
  } else {
    return 0;
  }
  return 1;
}

static void fake_answer(FAKE *f, const unsigned char *q) {
  unsigned char r[20] = {0x11, q[1], q[2], q[3]};
  unsigned char *p = r + 4;
  int func = q[3] >> 4;
  const unsigned char *a = q + 4;
  f->requests++;
  if (f->mute) {
    return;
  }
  if (f->asleep) {
    unsigned char e[7] = {0x10, q[1], 0x8f, q[2], q[3], 0x09, 0};
    (void)!write(f->fd, e, sizeof e);
    return;
  }
  if (f->v1) {
    if (fake_v1(f, q, p)) {
      (void)!write(f->fd, r, sizeof r);
    } else {
      unsigned char e[20] = {0x11, q[1], 0xff, q[2], q[3], 0x02};
      (void)!write(f->fd, e, sizeof e);
    }
    return;
  }
  if (q[2] == 0 && func == 0) {
    int code = a[0] << 8 | a[1];
    p[0] = code == 0x2202   ? F_DPI
           : code == 0x8061 ? F_RATE
           : code == 0x8100 ? F_ONBOARD
           : code == 0x1d4b ? F_WSTATUS
                            : 0;
  } else if (q[2] == F_DPI && func == 1) {
    p[1] = 5;
    p[2] = 0x0f; /* Y apart, lift-off distance */
  } else if (q[2] == F_DPI && func == 2) {
    int page = a[2];
    p[2] = (unsigned char)page;
    for (int i = 0; i < 13 && page * 13 + i < (int)sizeof DPI_LIST; i++) {
      p[3 + i] = DPI_LIST[page * 13 + i];
    }
  } else if (q[2] == F_DPI && func == 5) {
    p[1] = p[3] = p[5] = p[7] = (unsigned char)(f->dpi >> 8);
    p[2] = p[4] = p[6] = p[8] = (unsigned char)f->dpi;
    p[9] = (unsigned char)f->lod;
  } else if (q[2] == F_DPI && func == 6) {
    f->dpi = a[1] << 8 | a[2];
    f->lod = a[5];
  } else if (q[2] == F_RATE && func == 1) {
    p[1] = 0x7f;
  } else if (q[2] == F_RATE && func == 2) {
    p[0] = (unsigned char)f->rate_bit;
  } else if (q[2] == F_RATE && func == 3) {
    f->rate_bit = a[0];
  } else if (q[2] == F_ONBOARD && func == 1) {
    f->mode = a[0];
  } else if (q[2] == F_ONBOARD && func == 2) {
    p[0] = (unsigned char)f->mode;
  } else if (q[2] == F_ONBOARD && func == 4) {
    p[1] = 1;
  } else {
    unsigned char e[20] = {0x11, q[1], 0xff, q[2], q[3], 0x02};
    (void)!write(f->fd, e, sizeof e);
    return;
  }
  (void)!write(f->fd, r, sizeof r);
}

/* answers what the store wrote and feeds the answers back, until quiet */
static void pump(CTUI_WM_HIDPP *h, CTUI_WM_HIDPP_DEV *d, FAKE *f, long now) {
  for (int round = 0; round < 512; round++) {
    unsigned char q[64];
    ssize_t n = recv(f->fd, q, sizeof q, MSG_DONTWAIT);
    if (n <= 0) {
      return;
    }
    fake_answer(f, q);
    ctui_wm_hidpp_read(h, d, now);
  }
}

static int changes;
static void on_changed(CTUI_WM_HIDPP *h, void *userdata) {
  (void)h;
  (void)userdata;
  changes++;
}

static void test_parsing(void) {
  int index;
  char serial[32], name[64];
  CTUI_TEST_ASSERT(
      ctui_wm_hidpp_uevent("DRIVER=logitech-hidpp-device\nHID_ID=0003:0000046D:"
                           "000040A9\nHID_NAME=Logitech PRO X 2\nHID_PHYS=usb-"
                           "0000:0d:00.3-4/input2:1\nHID_UNIQ=54-71-1b-10\n",
                           &index, serial, sizeof serial, name, sizeof name) &&
          index == 1 && strcmp(serial, "54-71-1b-10") == 0 &&
          strcmp(name, "Logitech PRO X 2") == 0,
      "uevent: a mouse behind a receiver is device 1, serial = HID_UNIQ");
  CTUI_TEST_ASSERT(
      ctui_wm_hidpp_uevent("DRIVER=logitech-hidpp-device\nHID_PHYS=usb-0000:"
                           "0d:00.3-2/input2\nHID_NAME=G502\n",
                           &index, serial, sizeof serial, name, sizeof name) &&
          index == 0xff && !*serial,
      "uevent: wired is device 0xff");
  CTUI_TEST_ASSERT(
      !ctui_wm_hidpp_uevent("DRIVER=hid-generic\nHID_NAME=Logitech USB "
                            "Receiver\n",
                            &index, serial, sizeof serial, name, sizeof name),
      "uevent: the receiver itself (hid-generic) isn't one");

  CTUI_WM_HIDPP_DEV d = {.dpi_n = 0};
  d.dpi_n = ctui_wm_hidpp_dpi_ranges(DPI_LIST, sizeof DPI_LIST, d.dpis,
                                     CTUI_WM_HIDPP_MAX_RANGES);
  CTUI_TEST_ASSERT(d.dpi_n == 2 && d.dpis[0].from == 100 &&
                       d.dpis[0].to == 2000 && d.dpis[0].step == 50 &&
                       d.dpis[1].from == 3000 && d.dpis[1].to == 32000 &&
                       d.dpis[1].step == 100,
                   "DPI list: a value, a step to the next = a range");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_dpi_snap(&d, 1625) == 1650 &&
                       ctui_wm_hidpp_dpi_snap(&d, 40) == 100 &&
                       ctui_wm_hidpp_dpi_snap(&d, 2800) == 3000 &&
                       ctui_wm_hidpp_dpi_snap(&d, 99999) == 32000,
                   "snap: to the step, the ends, over the gap");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_dpi_step(&d, 1600, 1) == 1700 &&
                       ctui_wm_hidpp_dpi_step(&d, 1650, 1) == 1700 &&
                       ctui_wm_hidpp_dpi_step(&d, 1650, -1) == 1600 &&
                       ctui_wm_hidpp_dpi_step(&d, 950, 1) == 1000 &&
                       ctui_wm_hidpp_dpi_step(&d, 1000, -1) == 950,
                   "step: 50s below 1000, 100s above, on their grid");
  /* the PRO X Superlight 2's own list: steps chained off each other */
  static const unsigned char REAL[] = {
      0x00, 0x64, 0xe0, 0x01, 0x00, 0xc8, 0xe0, 0x02, 0x01, 0xf4,
      0xe0, 0x05, 0x03, 0xe8, 0xe0, 0x0a, 0x07, 0xd0, 0xe0, 0x14,
      0x13, 0x88, 0xe0, 0x32, 0x27, 0x10, 0xe0, 0x64, 0x4e, 0x20,
      0xe0, 0x7d, 0x7d, 0x00, 0xe0, 0xc8, 0xab, 0xe0, 0x00, 0x00};
  CTUI_WM_HIDPP_DEV real = {0};
  real.dpi_n = ctui_wm_hidpp_dpi_ranges(REAL, sizeof REAL, real.dpis,
                                        CTUI_WM_HIDPP_MAX_RANGES);
  CTUI_TEST_ASSERT(real.dpi_n == 9 && real.dpis[0].step == 1 &&
                       real.dpis[1].from == 200 && real.dpis[1].step == 2 &&
                       real.dpis[8].from == 32000 && real.dpis[8].to == 44000 &&
                       real.dpis[8].step == 200,
                   "DPI list: chained steps, 100 +1 200 +2 500 ... 44000");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_dpi_snap(&real, 2803) == 2800 &&
                       ctui_wm_hidpp_dpi_snap(&real, 33050) == 33000 &&
                       ctui_wm_hidpp_dpi_step(&real, 2800, 1) == 2900 &&
                       ctui_wm_hidpp_dpi_step(&real, 5000, 1) == 5500,
                   "chained: snapped and stepped on the grid");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_dpi_step(&d, 2000, 1) == 3000 &&
                       ctui_wm_hidpp_dpi_step(&d, 3000, -1) == 2000 &&
                       ctui_wm_hidpp_dpi_step(&d, 32000, 1) == 32000 &&
                       ctui_wm_hidpp_dpi_step(&d, 100, -1) == 100,
                   "step: across a gap in the list, stuck at its ends");
}

static void test_mouse(void) {
  char dir[] = "/tmp/hidpp_test.XXXXXX";
  CTUI_TEST_ASSERT(mkdtemp(dir) != NULL, "a scratch state dir");
  char cfg[700];
  snprintf(cfg, sizeof cfg,
           "{\"state\":\"%s/mouse.json\",\"presets\":[800,"
           "1625]}",
           dir);
  CTUI_JSON *s = parse(cfg);
  CTUI_WM_HIDPP h;
  char err[256] = "";
  CTUI_TEST_ASSERT(ctui_wm_hidpp_init(&h, s, err, sizeof err) == 0 &&
                       h.preset_n == 2,
                   "init: the state path and presets");
  ctui_json_free(s);
  CTUI_JSON *bad = parse("{\"presets\":[5]}");
  CTUI_WM_HIDPP h2;
  CTUI_TEST_ASSERT(ctui_wm_hidpp_init(&h2, bad, err, sizeof err) == -1,
                   "init: a preset that isn't a DPI is refused");
  ctui_json_free(bad);
  h.changed = on_changed;

  int sp[2];
  socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, sp);
  FAKE f = {.fd = sp[1], .mode = 1, .dpi = 2800, .lod = 2, .rate_bit = 3};
  long now = 1000;
  CTUI_WM_HIDPP_DEV *d =
      ctui_wm_hidpp_add(&h, sp[0], 1, "54-71-1b-10", "Logitech PRO X 2", now);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(d->ready && d->online && !d->probing &&
                       strcmp(d->name, "PRO X 2") == 0,
                   "probe: read through, the name without \"Logitech \"");
  CTUI_TEST_ASSERT(d->f_dpi == F_DPI && d->f_rate == F_RATE &&
                       d->f_onboard == F_ONBOARD && d->f_wstatus == F_WSTATUS,
                   "probe: the features' indices");
  CTUI_TEST_ASSERT(d->dpi == 2800 && d->rate == 1000 && d->lod == 2 &&
                       d->has_y && d->has_lod && d->rates == 0x7f &&
                       d->onboard && d->profile == 1 && d->dpi_n == 2 &&
                       d->dpis[1].to == 32000,
                   "probe: settings, the rates, onboard profile 1, both "
                   "pages of the DPI list");
  CTUI_TEST_ASSERT(f.mode == 1 && f.dpi == 2800,
                   "no wants: the mouse is left as it is");

  CTUI_BUF b = {0};
  int n = 0;
  ctui_wm_hidpp_extras(&h, &b, &n);
  CTUI_TEST_ASSERT(n == 1 && strstr(b.s, "\"note\":\"2800 dpi\"") &&
                       strstr(b.s, "\"widget\":\"hidpp\"") &&
                       strstr(b.s, "\"mode\":\"onboard\"") &&
                       strstr(b.s, "\"rates\":[125,250,500,1000,2000,4000,"
                                   "8000]") &&
                       strstr(b.s, "\"presets\":[800,1650]") &&
                       strstr(b.s, "\"dpi_min\":100,\"dpi_max\":32000") &&
                       strstr(b.s, "\"lights\":false"),
                   "extras: the note, the popup, the state; presets snapped");
  free(b.s);

  /* a change: host mode, then the settings, kept in the state file */
  CTUI_JSON *cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\","
                         "\"action\":\"set\",\"dpi\":1625}");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_command(&h, cmd, now) == 1 && d->dpi == 1650 &&
                       !d->onboard,
                   "set dpi: snapped, the store in host mode at once");
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.mode == 2 && f.dpi == 1650 && f.lod == 2,
                   "set dpi: the mouse went to host mode with it (lift-off "
                   "kept)");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\",\"action\":"
              "\"set\",\"rate\":2000,\"lod\":0}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.rate_bit == 4 && f.lod == 0 && f.dpi == 1650,
                   "set rate + lift-off");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\",\"action\":"
              "\"set\",\"rate\":3000}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  CTUI_TEST_ASSERT(d->rate == 2000, "a rate the mouse hasn't got is ignored");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\",\"action\":"
              "\"set\",\"dpi_step\":1}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(d->dpi == 1700 && f.dpi == 1700, "dpi_step: the next one");

  CTUI_WM_HIDPP h3;
  snprintf(cfg, sizeof cfg, "{\"state\":\"%s/mouse.json\"}", dir);
  s = parse(cfg);
  ctui_wm_hidpp_init(&h3, s, err, sizeof err);
  ctui_json_free(s);
  const CTUI_WM_HIDPP_WANT *w = NULL;
  CTUI_TEST_ASSERT(ctui_wm_hidpp_load(&h3) == 0 &&
                       (w = ctui_wm_hidpp_want(&h3, "54-71-1b-10")) &&
                       w->dpi == 1700 && w->rate == 2000 && w->lod == 0,
                   "the wants are in the state file");
  ctui_wm_hidpp_free(&h3);

  /* the mouse powered off and on: onboard again, then a (re)connect event
   * -> read again and set again */
  f.mode = 1;
  f.dpi = 2800;
  f.rate_bit = 3;
  unsigned char ev[20] = {0x11, 1, F_WSTATUS, 0x00, 1, 1};
  (void)!write(sp[1], ev, sizeof ev);
  ctui_wm_hidpp_read(&h, d, now);
  CTUI_TEST_ASSERT(d->probing, "a connect event starts a probe");
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.mode == 2 && f.dpi == 1700 && f.rate_bit == 4 &&
                       f.lod == 0 && !d->onboard && d->dpi == 1700,
                   "reconnected: host mode and the wants again");

  /* no answer: offline after the timeout, probed again later */
  f.mute = 1;
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\",\"action\":"
              "\"set\",\"dpi\":800}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(ctui_wm_hidpp_next_ms(&h, now) == CTUI_WM_HIDPP_TIMEOUT_MS,
                   "a request in flight: due at its timeout");
  changes = 0;
  now += CTUI_WM_HIDPP_TIMEOUT_MS;
  ctui_wm_hidpp_tick(&h, now);
  CTUI_TEST_ASSERT(!d->online && d->queued == 0 && changes == 1 &&
                       ctui_wm_hidpp_next_ms(&h, now) == CTUI_WM_HIDPP_RETRY_MS,
                   "timeout: offline, told, retried later");
  b = (CTUI_BUF){0};
  n = 0;
  ctui_wm_hidpp_extras(&h, &b, &n);
  CTUI_TEST_ASSERT(n == 1 && strstr(b.s, "\"note\":\"asleep\"") &&
                       strstr(b.s, "\"online\":false"),
                   "extras: asleep");
  free(b.s);
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\",\"action\":"
              "\"set\",\"dpi\":1200}");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_command(&h, cmd, now) == 0 &&
                       ctui_wm_hidpp_want(&h, "54-71-1b-10")->dpi == 1200,
                   "a change while asleep is kept for its wake");
  ctui_json_free(cmd);

  /* the receiver answers for it while it sleeps */
  f.mute = 0;
  f.asleep = 1;
  now += CTUI_WM_HIDPP_RETRY_MS;
  ctui_wm_hidpp_tick(&h, now);
  CTUI_TEST_ASSERT(d->probing, "retry: probed again");
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(!d->online && !d->probing && d->retry_at > now,
                   "the receiver's 0x8f error: still asleep");
  f.asleep = 0;
  now += CTUI_WM_HIDPP_RETRY_MS;
  ctui_wm_hidpp_tick(&h, now);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(d->online && f.dpi == 1200 && f.mode == 2,
                   "awake: the change made while asleep is set");

  /* back to the onboard profile: the wants forgotten */
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\",\"action\":"
              "\"onboard\"}");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_command(&h, cmd, now) == 1 && d->onboard &&
                       !ctui_wm_hidpp_want(&h, "54-71-1b-10"),
                   "onboard: back to the profile, nothing kept");
  ctui_json_free(cmd);
  f.dpi = 2800; /* the profile's */
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.mode == 1 && d->dpi == 2800 && d->profile == 1,
                   "onboard: the profile's values read back");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"nope\",\"action\":\"set\","
              "\"dpi\":800}");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_command(&h, cmd, now) == 0,
                   "another serial isn't ours");
  ctui_json_free(cmd);

  /* a feature error mid-way doesn't stall the queue */
  unsigned char e[20] = {0x11, 1, 0xff, F_DPI, 0x5b, 0x02};
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\",\"action\":"
              "\"set\",\"dpi\":800,\"rate\":500}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  unsigned char q[64];
  while (recv(sp[1], q, sizeof q, MSG_DONTWAIT) > 0) {
    if (q[2] == F_DPI) {
      e[4] = q[3];
      (void)!write(sp[1], e, sizeof e); /* refused */
    } else {
      fake_answer(&f, q);
    }
    ctui_wm_hidpp_read(&h, d, now);
  }
  CTUI_TEST_ASSERT(f.rate_bit == 2 && d->queued == 0 && d->online,
                   "a refused request is dropped, the next ones go");

  /* unplugged: the node goes away */
  close(sp[1]);
  ctui_wm_hidpp_read(&h, d, now);
  CTUI_TEST_ASSERT(h.count == 0, "unplugged: dropped");
  ctui_wm_hidpp_free(&h);
  char path[700];
  snprintf(path, sizeof path, "%s/mouse.json", dir);
  unlink(path);
  rmdir(dir);
}

/* the G502 X PLUS: 0x2201 / 0x8060 instead of 0x2202 / 0x8061 */
static void test_v1(void) {
  char dir[] = "/tmp/hidpp_test.XXXXXX";
  CTUI_TEST_ASSERT(mkdtemp(dir) != NULL, "v1: a scratch state dir");
  char cfg[700];
  snprintf(cfg, sizeof cfg, "{\"state\":\"%s/mouse.json\"}", dir);
  CTUI_JSON *s = parse(cfg);
  CTUI_WM_HIDPP h;
  char err[256] = "";
  ctui_wm_hidpp_init(&h, s, err, sizeof err);
  ctui_json_free(s);

  int sp[2];
  socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, sp);
  FAKE f = {.fd = sp[1], .mode = 1, .dpi = 0, .rate_ms = 1, .v1 = 1};
  long now = 1000;
  CTUI_WM_HIDPP_DEV *d =
      ctui_wm_hidpp_add(&h, sp[0], 1, "C6884511", "G502 X PLUS", now);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(d->ready && d->online && d->f_dpi == G_DPI &&
                       d->f_rate == G_RATE && d->dpi_v1 && d->rate_v1 &&
                       d->f_onboard == G_ONBOARD,
                   "v1: 0x2201 and 0x8060 found when 0x2202 / 0x8061 aren't");
  CTUI_TEST_ASSERT(d->dpi == 800 && d->lod == -1 && !d->has_y && !d->has_lod &&
                       d->dpi_n == 1 && d->dpis[0].from == 100 &&
                       d->dpis[0].to == 25600 && d->dpis[0].step == 50,
                   "v1: the list in one reply; DPI 0 = the default's");
  CTUI_TEST_ASSERT(d->rates == 0x0f && d->rate == 1000 && d->onboard,
                   "v1: 1/2/4/8 ms as 1000..125 Hz");

  CTUI_BUF b = {0};
  int n = 0;
  ctui_wm_hidpp_extras(&h, &b, &n);
  CTUI_TEST_ASSERT(n == 1 && strstr(b.s, "\"note\":\"800 dpi\"") &&
                       strstr(b.s, "\"rates\":[125,250,500,1000]") &&
                       strstr(b.s, "\"lod\":-1") &&
                       strstr(b.s, "\"dpi_max\":25600"),
                   "v1: shown (a mouse), no lift-off row");
  free(b.s);

  CTUI_JSON *cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
                         "\"action\":\"set\",\"dpi\":1625,\"rate\":500,"
                         "\"lod\":1}");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_command(&h, cmd, now) == 1, "v1: set taken");
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.mode == 2 && f.dpi == 1650 && f.rate_ms == 2 &&
                       d->rate == 500 && d->lod == -1 &&
                       ctui_wm_hidpp_want(&h, "C6884511")->lod == -1,
                   "v1: host mode, DPI by 0x2201, 2 ms; lift-off ignored");

  /* power cycle: onboard again, the connect event sets it again */
  f.mode = 1;
  f.dpi = 0;
  f.rate_ms = 1;
  unsigned char ev[20] = {0x11, 1, F_WSTATUS, 0x00, 1, 1};
  (void)!write(sp[1], ev, sizeof ev);
  ctui_wm_hidpp_read(&h, d, now);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.mode == 2 && f.dpi == 1650 && f.rate_ms == 2 &&
                       d->dpi_v1 && d->rate_v1,
                   "v1: reconnected, the wants again");

  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"onboard\"}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  f.dpi = 0;
  f.rate_ms = 1;
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.mode == 1 && d->dpi == 800 && d->rate == 1000,
                   "v1: onboard, the profile's values read back by 0x2201 / "
                   "0x8060");

  /* the lights: taken (host mode with them), the accent on the zone */
  CTUI_TEST_ASSERT(d->f_rgb == G_RGB && d->zone_n == 1 &&
                       d->zone_static[0] == 1 && d->zone_off[0] == 2 &&
                       d->light == CTUI_WM_HIDPP_LIGHT_PROFILE,
                   "lights: the zone's static and disabled effects found");
  b = (CTUI_BUF){0};
  n = 0;
  ctui_wm_hidpp_extras(&h, &b, &n);
  CTUI_TEST_ASSERT(strstr(b.s, "\"lights\":true,\"light\":-2"),
                   "lights: in the extras, the mouse's own");
  free(b.s);
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":8411336}"); /* #8058c8 */
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.mode == 2 && f.sw_mode == 3 && f.sw_flags == 4 &&
                       f.effect == 1 && f.color == 0x8058c8 && d->sw,
                   "lights: host mode, software control, static #8058c8");

  /* idle: off (the burst's repeats ignored), back when used */
  int sets = f.rgb_sets;
  unsigned char idle[20] = {0x11, 1, G_RGB, 0x10, 0x00};
  (void)!write(sp[1], idle, sizeof idle);
  ctui_wm_hidpp_read(&h, d, now);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(d->idle && f.effect == 2 && f.sw_flags == 2 &&
                       f.rgb_sets == sets + 1,
                   "lights: idle -> off, told when it's used again");
  (void)!write(sp[1], idle, sizeof idle);
  ctui_wm_hidpp_read(&h, d, now);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.rgb_sets == sets + 1, "lights: an idle repeat: nothing");
  unsigned char active[20] = {0x11, 1, G_RGB, 0x10, 0x01};
  (void)!write(sp[1], active, sizeof active);
  ctui_wm_hidpp_read(&h, d, now);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(!d->idle && f.effect == 1 && f.color == 0x8058c8 &&
                       f.sw_flags == 4,
                   "lights: used again -> the colour back");

  /* a power cycle: taken again with the rest */
  f.mode = 1;
  f.sw_mode = f.sw_flags = 0;
  f.effect = 3;
  (void)!write(sp[1], ev, sizeof ev);
  ctui_wm_hidpp_read(&h, d, now);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.mode == 2 && f.sw_mode == 3 && f.effect == 1 &&
                       f.color == 0x8058c8 && f.dpi == 800,
                   "lights: reconnected, taken and lit again");

  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":-1}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.sw_mode == 3 && f.effect == 2 && d->light == -1,
                   "lights: off");
  (void)!write(sp[1], active, sizeof active);
  sets = f.rgb_sets;
  ctui_wm_hidpp_read(&h, d, now);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.rgb_sets == sets && f.effect == 2,
                   "lights: off stays off whatever the mouse reports");

  CTUI_WM_HIDPP h3;
  s = parse(cfg);
  ctui_wm_hidpp_init(&h3, s, err, sizeof err);
  ctui_json_free(s);
  CTUI_TEST_ASSERT(ctui_wm_hidpp_load(&h3) == 0 &&
                       ctui_wm_hidpp_want(&h3, "C6884511")->light == -1,
                   "lights: kept in the state file");
  ctui_wm_hidpp_free(&h3);

  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":-2}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.sw_mode == 0 && !d->sw && f.mode == 2,
                   "lights: the mouse's own again -- given back, still host");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":255}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"onboard\"}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.color == 255 && f.sw_mode == 0 && f.mode == 1 &&
                       d->light == CTUI_WM_HIDPP_LIGHT_PROFILE,
                   "lights: onboard gives them back with the rest");

  /* the mouse's own DPI buttons (onboard): 0x2201's event, as the real
   * one sends it (2400) */
  unsigned char dpi_ev[20] = {0x11, 1,    G_DPI, 0x00, 0x00,
                              0x09, 0x60, 0x09,  0x60};
  changes = 0;
  h.changed = on_changed;
  (void)!write(sp[1], dpi_ev, sizeof dpi_ev);
  ctui_wm_hidpp_read(&h, d, now);
  CTUI_TEST_ASSERT(d->dpi == 2400 && changes == 1,
                   "dpi: the mouse's own button -- 2400, shown (%d)", d->dpi);
  (void)!write(sp[1], dpi_ev, sizeof dpi_ev);
  ctui_wm_hidpp_read(&h, d, now);
  CTUI_TEST_ASSERT(changes == 1, "dpi: the same again: nothing to redraw");
  h.changed = NULL;

  /* the LEDs one by one (0x8081): keys 1-8 */
  CTUI_TEST_ASSERT(d->f_perkey == G_PERKEY && d->led_n == 8 &&
                       d->led_id[0] == 1 && d->led_id[7] == 8,
                   "leds: eight, keys 1-8 (key 0's bit skipped)");
  b = (CTUI_BUF){0};
  n = 0;
  ctui_wm_hidpp_extras(&h, &b, &n);
  CTUI_TEST_ASSERT(
      strstr(b.s, "\"leds\":[-2,-2,-2,-2,-2,-2,-2,-2],\"mapping\""),
      "leds: in the extras, all as the light (%s)", b.s);
  free(b.s);
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":8411336,\"led\":[2,16711680]}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.sw_mode == 3 && f.effect == 1 && f.color == 0x8058c8 &&
                       f.frames == 1 && f.shown[3] == 0xff0000 &&
                       f.shown[1] == 0x8058c8 && f.shown[8] == 0x8058c8,
                   "leds: the third red, the rest the light's, one frame "
                   "(%d %06x %06x)",
                   f.frames, (unsigned)f.shown[3], (unsigned)f.shown[1]);
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":-1}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.effect == 1 && f.color == 0 && f.shown[3] == 0xff0000 &&
                       f.shown[1] == 0 && f.frames == 2,
                   "leds: the light off -- the zone static black under them, "
                   "the red one stays");
  int frames = f.frames;
  (void)!write(sp[1], idle, sizeof idle);
  ctui_wm_hidpp_read(&h, d, now);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(d->idle && f.effect == 2 && f.frames == frames,
                   "leds: idle -> all off (an LED of its own counts as lit)");
  (void)!write(sp[1], active, sizeof active);
  ctui_wm_hidpp_read(&h, d, now);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(!d->idle && f.effect == 1 && f.frames == frames + 1 &&
                       f.shown[3] == 0xff0000,
                   "leds: used again -> the frame again");
  CTUI_WM_HIDPP h4;
  s = parse(cfg);
  ctui_wm_hidpp_init(&h4, s, err, sizeof err);
  ctui_json_free(s);
  const CTUI_WM_HIDPP_WANT *w4 =
      ctui_wm_hidpp_load(&h4) == 0 ? ctui_wm_hidpp_want(&h4, "C6884511") : NULL;
  CTUI_TEST_ASSERT(w4 && w4->leds[2] == 0xff0000 &&
                       w4->leds[0] == CTUI_WM_HIDPP_LED_SAME &&
                       w4->leds[15] == CTUI_WM_HIDPP_LED_SAME,
                   "leds: kept in the state file");
  ctui_wm_hidpp_free(&h4);
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":-2}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(d->sw && f.sw_mode == 3 && f.shown[3] == 0xff0000,
                   "leds: the mouse's own light with an LED set: still ours");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"leds\":[-2,-2,-2]}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(!d->sw && f.sw_mode == 0,
                   "leds: none set and the mouse's own: given back");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"led\":[9,255]}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(!d->sw && !ctui_wm_hidpp_leds_set(d->leds, d->led_n),
                   "leds: an LED past the eighth ignored");

  ctui_wm_hidpp_free(&h);
  close(sp[1]);
  char path[700];
  snprintf(path, sizeof path, "%s/mouse.json", dir);
  unlink(path);
  rmdir(dir);
}

/* the onboard profiles: the memory read, a mapping written once, onboard
 * on it, the DPI levels */
static void test_profile(void) {
  char dir[] = "/tmp/hidpp_test.XXXXXX";
  CTUI_TEST_ASSERT(mkdtemp(dir) != NULL, "profile: a scratch state dir");
  char cfg[700];
  snprintf(cfg, sizeof cfg, "{\"state\":\"%s/mouse.json\"}", dir);
  CTUI_JSON *s = parse(cfg);
  CTUI_WM_HIDPP h;
  char err[256] = "";
  ctui_wm_hidpp_init(&h, s, err, sizeof err);
  ctui_json_free(s);

  /* the names */
  char name[48];
  int c = ctui_wm_hidpp_button_parse("key:ctrl+shift+t");
  ctui_wm_hidpp_button_name(c, name, sizeof name);
  CTUI_TEST_ASSERT(c == (CTUI_WM_HIDPP_BTN_KEY | 3 << 8 | 0x17) &&
                       strcmp(name, "key:ctrl+shift+t") == 0,
                   "names: a chord both ways (%s)", name);
  c = ctui_wm_hidpp_button_parse("key:super+f12");
  ctui_wm_hidpp_button_name(c, name, sizeof name);
  CTUI_TEST_ASSERT(strcmp(name, "key:super+f12") == 0, "names: f12 (%s)", name);
  c = ctui_wm_hidpp_button_parse("key:super");
  ctui_wm_hidpp_button_name(c, name, sizeof name);
  CTUI_TEST_ASSERT(c == (CTUI_WM_HIDPP_BTN_KEY | 8 << 8) &&
                       strcmp(name, "key:super") == 0,
                   "names: a modifier alone, held (%s)", name);
  CTUI_TEST_ASSERT(ctui_wm_hidpp_button_parse("key:meta") == c &&
                       ctui_wm_hidpp_button_parse("key:win+e") ==
                           (CTUI_WM_HIDPP_BTN_KEY | 8 << 8 | 0x08),
                   "names: meta and win are super");
  c = ctui_wm_hidpp_button_parse("key:ctrl+shift");
  ctui_wm_hidpp_button_name(c, name, sizeof name);
  CTUI_TEST_ASSERT(c == (CTUI_WM_HIDPP_BTN_KEY | 3 << 8) &&
                       strcmp(name, "key:ctrl+shift") == 0,
                   "names: two modifiers alone (%s)", name);
  CTUI_TEST_ASSERT(ctui_wm_hidpp_button_parse("back") ==
                           (CTUI_WM_HIDPP_BTN_MOUSE | 4) &&
                       ctui_wm_hidpp_button_parse("default") == 0 &&
                       ctui_wm_hidpp_button_parse("key:hyper+a") < 0 &&
                       ctui_wm_hidpp_button_parse("key:ctrl+") < 0 &&
                       ctui_wm_hidpp_button_parse("nonsense") < 0,
                   "names: buttons, default, refusals");

  int sp[2];
  socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, sp);
  FAKE f = {.fd = sp[1], .mode = 2, .rate_ms = 1, .v1 = 1};
  memset(f.mem, 0xff, sizeof f.mem);
  long now = 1000;
  CTUI_WM_HIDPP_DEV *d =
      ctui_wm_hidpp_add(&h, sp[0], 1, "C6884511", "G502 X PLUS", now);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(d->ready && d->prof_format == 0x0a && d->prof_size == 255 &&
                       d->prof_buttons == 11 &&
                       memcmp(d->prof_rom, G_ROM, 255) == 0 && !d->slot_ok &&
                       !d->dir_ok,
                   "profile: the description and the ROM profile read; slot 1 "
                   "blank");
  CTUI_TEST_ASSERT(f.writes == 0 && f.mode == 2,
                   "profile: nothing wanted, nothing written");
  CTUI_BUF b = {0};
  int n = 0;
  ctui_wm_hidpp_extras(&h, &b, &n);
  CTUI_TEST_ASSERT(b.s &&
                       strstr(b.s, "\"levels\":[800,1200,1600,2400,"
                                   "3200]") &&
                       strstr(b.s, "{\"now\":\"back\",\"factory\":\"back\","
                                   "\"want\":\"default\"}") &&
                       strstr(b.s, "\"now\":\"dpi shift\""),
                   "profile: in the extras (%s)", b.s ? b.s : "");
  free(b.s);

  /* the back button as ctrl+c: written, onboard on it */
  CTUI_JSON *cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
                         "\"action\":\"set\",\"button\":[3,\"key:ctrl+c\"]}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  unsigned char want[255];
  memcpy(want, G_ROM, 255);
  want[0x20 + 12] = 0x80;
  want[0x20 + 13] = 0x02;
  want[0x20 + 14] = 0x01;
  want[0x20 + 15] = 0x06;
  CTUI_TEST_ASSERT(f.writes == 2 && memcmp(f.mem[1], want, 253) == 0,
                   "profile: the ROM's with back = ctrl+c into slot 1 (%d)",
                   f.writes);
  /* the CRC: the one the real G502 took for its ROM copy (94fb) is the
   * same function; here checked against a plain bitwise CCITT */
  unsigned crc = 0xffff;
  for (int i = 0; i < 253; i++) {
    crc ^= (unsigned)f.mem[1][i] << 8;
    for (int k = 0; k < 8; k++) {
      crc = crc & 0x8000 ? (crc << 1 ^ 0x1021) & 0xffff : crc << 1 & 0xffff;
    }
  }
  CTUI_TEST_ASSERT(f.mem[1][253] == crc >> 8 && f.mem[1][254] == (crc & 0xff),
                   "profile: its CRC");
  memcpy(want, G_ROM, 255);
  crc = 0xffff;
  for (int i = 0; i < 253; i++) {
    crc ^= (unsigned)want[i] << 8;
    for (int k = 0; k < 8; k++) {
      crc = crc & 0x8000 ? (crc << 1 ^ 0x1021) & 0xffff : crc << 1 & 0xffff;
    }
  }
  CTUI_TEST_ASSERT(crc == 0x94fb,
                   "profile: the real G502's CRC for its ROM copy (%04x)", crc);
  CTUI_TEST_ASSERT(f.mem[0][0] == 0 && f.mem[0][1] == 1 && f.mem[0][2] == 1 &&
                       f.mem[0][4] == 0xff && f.mem[0][5] == 0xff &&
                       f.mem[0][6] == 0 && f.mem[0][8] == 0xff,
                   "profile: the directory lists slot 1");
  CTUI_TEST_ASSERT(f.mode == 1 && f.profile == 1 && d->onboard && d->slot_ok &&
                       d->dpi == 1600 && d->level == 2,
                   "profile: onboard on slot 1, its default level (%d dpi)",
                   d->dpi);

  /* the same again: nothing written; a level: no write either */
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"dpi_step\":1}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.writes == 2 && f.level == 3 && d->dpi == 2400,
                   "profile: a DPI step picks the next level, no write");

  /* the mouse's own buttons: 0x8100's event */
  unsigned char ev[20] = {0x11, 1, G_ONBOARD, 0x10, 4};
  changes = 0;
  h.changed = on_changed;
  (void)!write(sp[1], ev, sizeof ev);
  ctui_wm_hidpp_read(&h, d, now);
  CTUI_TEST_ASSERT(d->level == 4 && changes == 1,
                   "profile: the mouse's level event");
  h.changed = NULL;

  /* a new start: the slot read back as ours, nothing written */
  ctui_wm_hidpp_save(&h);
  ctui_wm_hidpp_free(&h);
  s = parse(cfg);
  ctui_wm_hidpp_init(&h, s, err, sizeof err);
  ctui_json_free(s);
  CTUI_TEST_ASSERT(ctui_wm_hidpp_load(&h) == 0, "profile: the state loads");
  const CTUI_WM_HIDPP_WANT *w = ctui_wm_hidpp_want(&h, "C6884511");
  CTUI_TEST_ASSERT(w && w->buttons[3] == (CTUI_WM_HIDPP_BTN_KEY | 1 << 8 | 6) &&
                       w->level == 4,
                   "profile: the mapping and level kept");
  f.mode = 2;
  close(sp[1]); /* sp[0] went with the store */
  socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, sp);
  f.fd = sp[1];
  d = ctui_wm_hidpp_add(&h, sp[0], 1, "C6884511", "G502 X PLUS", now);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(d->slot_ok && f.writes == 2 && f.mode == 1 &&
                       f.profile == 1 && f.level == 3,
                   "profile: a new start: no write, onboard again (%d)",
                   f.writes);

  /* the popup's presets are the levels; one picks its level */
  CTUI_BUF eb = {0};
  int en = 0;
  ctui_wm_hidpp_extras(&h, &eb, &en);
  CTUI_TEST_ASSERT(eb.s &&
                       strstr(eb.s, "\"presets\":[800,1200,1600,2400,3200]"),
                   "profile: the presets are its levels");
  free(eb.s);
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"dpi\":1250}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.level == 1 && d->dpi == 1200 && f.writes == 2,
                   "profile: a DPI picks the nearest level");
  /* another change (the rate): the level as it is, not sent again (it
   * would play the DPI indicator over the lights) */
  ctui_wm_hidpp_tick(&h, d->relight_at); /* the step before's */
  pump(&h, d, &f, now);
  int sets = f.level_sets;
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":8411336}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.level_sets == sets && !d->relight_at,
                   "profile: the same level isn't sent again");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"dpi_step\":1}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.level_sets == sets + 1 && d->relight_at > now,
                   "profile: a new level: the lights again after the "
                   "indicator");
  int rgb_sets = f.rgb_sets;
  ctui_wm_hidpp_tick(&h, d->relight_at);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.rgb_sets > rgb_sets && !d->relight_at,
                   "profile: ... and they're sent");

  /* back to defaults: host mode again */
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"button\":[3,\"default\"]}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.mode == 2 && f.writes == 2,
                   "profile: no mapping: host mode, the slot left");

  /* all back to the mouse's own: slot 1 unlisted, the ROM profile */
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"onboard\"}");
  ctui_wm_hidpp_command(&h, cmd, now);
  ctui_json_free(cmd);
  pump(&h, d, &f, now);
  CTUI_TEST_ASSERT(f.mode == 1 && f.profile == 0x0101 && f.writes == 3 &&
                       f.mem[0][2] == 0 && !d->dir_ok &&
                       !ctui_wm_hidpp_want(&h, "C6884511"),
                   "profile: its own again: slot 1 unlisted, the wants gone");

  ctui_wm_hidpp_free(&h);
  close(sp[1]);
  char path[700];
  snprintf(path, sizeof path, "%s/mouse.json", dir);
  unlink(path);
  rmdir(dir);
}

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static const char SNAPSHOT[] =
    "{\"battery\":{\"loaded\":true,\"devices\":["
    "{\"kind\":\"mouse\",\"name\":\"PRO X 2\",\"serial\":\"54-71-1b-10\","
    "\"percent\":44,\"level\":\"\",\"state\":\"discharging\"},"
    "{\"kind\":\"keyboard\",\"name\":\"K\",\"serial\":\"\",\"percent\":80,"
    "\"level\":\"\",\"state\":\"discharging\"}],"
    "\"extras\":[{\"serial\":\"54-71-1b-10\",\"note\":\"2800 dpi\","
    "\"widget\":\"hidpp\",\"arg\":\"54-71-1b-10\",\"mouse\":{\"name\":"
    "\"PRO X 2\",\"online\":true,\"mode\":\"onboard\",\"profile\":1,"
    "\"dpi\":2800,\"dpi_min\":100,\"dpi_max\":32000,\"rate\":1000,\"lod\":2,"
    "\"rates\":[125,250,500,1000,2000,4000,8000],\"presets\":[400,800,1600,"
    "3200]}}],\"displays\":[]}}";

static void test_batview(void) {
  CTUI_WM_BATVIEW bv = ctui_wm_batview_make();
  bv.zone = "DP-1/widgets";
  CTUI_JSON *msg = parse(SNAPSHOT);
  CTUI_TEST_ASSERT(
      ctui_wm_batview_load(&bv, msg) && bv.count == 2 && bv.devices[0].note &&
          strcmp(bv.devices[0].widget, "hidpp") == 0 && !bv.devices[1].note,
      "batview: the extra lands on the battery with its serial");
  ctui_json_free(msg);
  int rows = 3, cols = 40;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, &bv, ctui_wm_batview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "PRO X 2  2800 dpi") &&
                       ctui_test_row_contains(screen, 0, "44%"),
                   "batview: the note after the name");
  char cmd[512];
  CTUI_TEST_ASSERT(ctui_wm_batview_click(&bv, 0, 5, cmd, sizeof cmd) &&
                       strstr(cmd, "\"widget_popup\"") &&
                       strstr(cmd, "\"widget\":\"hidpp\"") &&
                       strstr(cmd, "\"arg\":\"54-71-1b-10\"") &&
                       strstr(cmd, "\"row\":0"),
                   "batview: a click on it opens the mouse's popup, by its "
                   "row");
  CTUI_TEST_ASSERT(!ctui_wm_batview_click(&bv, 1, 5, cmd, sizeof cmd),
                   "batview: a battery without an extra has no popup");
  ctui_app_free(&app);
  ctui_screen_free(screen);
  ctui_wm_batview_clear(&bv);
}

static int find_col(CTUI_SCREEN *screen, int row, const char *text) {
  int cols = screen->cols;
  char line[512];
  int n = 0;
  for (int c = 0; c < cols && n < (int)sizeof line - 1; c++) {
    uint32_t ch = screen->cells[row * cols + c].ch;
    line[n++] = ch < 128 && ch ? (char)ch : '?';
  }
  line[n] = '\0';
  char *at = strstr(line, text);
  return at ? (int)(at - line) : -1;
}

static void test_view(void) {
  CTUI_WM_HIDPPVIEW v = ctui_wm_hidppview_make();
  v.want = strdup("54-71-1b-10");
  CTUI_JSON *msg = parse(SNAPSHOT);
  CTUI_TEST_ASSERT(ctui_wm_hidppview_load(&v, msg) && v.count == 1 && !v.want &&
                       v.mice[0].rate_n == 7 && v.mice[0].onboard &&
                       v.mice[0].lod == 2,
                   "view: the mice from the extras");
  ctui_json_free(msg);
  int rows = 5, cols = 56;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, &v, ctui_wm_hidppview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "PRO X 2") &&
                       ctui_test_row_contains(screen, 0, "host  onboard 1") &&
                       ctui_test_row_contains(screen, 2, " 2800 ") &&
                       ctui_test_row_contains(screen, 2, "400  800  1600") &&
                       ctui_test_row_contains(screen, 3,
                                              "125  250  500  1k  "
                                              "2k  4k  8k  Hz") &&
                       ctui_test_row_contains(screen, 4, "low  medium  high"),
                   "view: mode, dpi, rate and lift rows");
  char cmd[512];
  int c = find_col(screen, 2, "1600");
  CTUI_TEST_ASSERT(c > 0 &&
                       ctui_wm_hidppview_mouse(&v, 2, c, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"cmd\":\"mouse\"") &&
                       strstr(cmd, "\"serial\":\"54-71-1b-10\"") &&
                       strstr(cmd, "\"dpi\":1600"),
                   "view: a preset sets it");
  c = find_col(screen, 3, "2k");
  CTUI_TEST_ASSERT(ctui_wm_hidppview_mouse(&v, 3, c, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"rate\":2000"),
                   "view: a rate sets it");
  CTUI_TEST_ASSERT(ctui_wm_hidppview_mouse(&v, 3, c, 1, cmd, sizeof cmd) &&
                       strstr(cmd, "\"rate\":2000"),
                   "view: the wheel on the rates steps from the one set");
  c = find_col(screen, 2, "2800");
  CTUI_TEST_ASSERT(ctui_wm_hidppview_mouse(&v, 2, c, -1, cmd, sizeof cmd) &&
                       strstr(cmd, "\"dpi_step\":-1"),
                   "view: the wheel on the value steps the dpi");
  c = find_col(screen, 0, "host");
  CTUI_TEST_ASSERT(ctui_wm_hidppview_mouse(&v, 0, c, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"set\""),
                   "view: host = host mode as it is");
  c = find_col(screen, 0, "onboard");
  CTUI_TEST_ASSERT(!ctui_wm_hidppview_mouse(&v, 0, c, 0, cmd, sizeof cmd),
                   "view: onboard while onboard: nothing");
  c = find_col(screen, 4, "low");
  CTUI_TEST_ASSERT(ctui_wm_hidppview_mouse(&v, 4, c, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"lod\":0"),
                   "view: a lift-off distance sets it");
  v.row = HIDPPVIEW_ROW_DPI;
  CTUI_TEST_ASSERT(
      ctui_wm_hidppview_key(&v, CTUI_KEY_RIGHT, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"dpi_step\":1"),
      "keys: right steps the dpi up");
  ctui_wm_hidppview_key(&v, CTUI_KEY_DOWN, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(
      v.row == HIDPPVIEW_ROW_RATE &&
          ctui_wm_hidppview_key(&v, CTUI_KEY_LEFT, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"rate\":500"),
      "keys: down to the rates, left = the next slower");
  ctui_wm_hidppview_key(&v, CTUI_KEY_DOWN, 0, cmd, sizeof cmd);
  ctui_wm_hidppview_key(&v, CTUI_KEY_DOWN, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(
      v.row == HIDPPVIEW_ROW_MODE &&
          ctui_wm_hidppview_key(&v, CTUI_KEY_ENTER, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"action\":\"set\""),
      "keys: enter on the mode row flips it");
  /* a mouse with lights: their row under lift-off */
  ctui_app_free(&app);
  ctui_screen_free(screen);
  rows = 6;
  screen = ctui_screen_create(rows, cols);
  ctui_app_init(&app, widgets, 1, rows, cols);
  v.mice[0].lights = 1;
  v.mice[0].light = -2;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 5, "light mouse  off  accent"),
      "view: the light row");
  c = find_col(screen, 5, "accent");
  CTUI_TEST_ASSERT(ctui_wm_hidppview_mouse(&v, 5, c, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"light\":16777215"),
                   "view: accent sets the look's (white without one)");
  c = find_col(screen, 5, "off");
  CTUI_TEST_ASSERT(ctui_wm_hidppview_mouse(&v, 5, c, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"light\":-1"),
                   "view: off");
  c = find_col(screen, 5, "mouse");
  CTUI_TEST_ASSERT(!ctui_wm_hidppview_mouse(&v, 5, c, 0, cmd, sizeof cmd),
                   "view: the mouse's own while it is: nothing");
  v.mice[0].light = 0x123456;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 5, "accent  #123456"),
                   "view: a colour that isn't the accent shown as it is");
  v.row = HIDPPVIEW_ROW_LOD;
  ctui_wm_hidppview_key(&v, CTUI_KEY_DOWN, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(
      v.row == HIDPPVIEW_ROW_LIGHT &&
          ctui_wm_hidppview_key(&v, CTUI_KEY_LEFT, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"light\":-1"),
      "keys: the light row, left from a colour = off");

  /* a mouse with LEDs of its own (the G502's 8): leds and paint, in the
   * popup's 46 columns */
  ctui_app_free(&app);
  ctui_screen_free(screen);
  rows = 8;
  cols = 46;
  screen = ctui_screen_create(rows, cols);
  ctui_app_init(&app, widgets, 1, rows, cols);
  v.mice[0].led_n = 8;
  for (int i = 0; i < 8; i++) {
    v.mice[0].leds[i] = -2;
  }
  v.mice[0].leds[2] = 0xff0000;
  v.mice[0].leds[5] = -1;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 6, "leds") &&
                       ctui_test_row_contains(screen, 7, "paint same off") &&
                       ctui_test_cell(screen, 6, 6) == 0x25a3 &&
                       ctui_test_cell(screen, 6, 12) == 0x2588 &&
                       ctui_test_cell(screen, 6, 21) == 0xb7 &&
                       ctui_test_cell(screen, 7, 43) == 0x2588,
                   "view: the LEDs (the picked one ▣, an off one ··) and the "
                   "paint row, the accent's swatch last, in 46 columns");
  CTUI_TEST_ASSERT(!ctui_wm_hidppview_mouse(&v, 6, 12, 0, cmd, sizeof cmd) &&
                       v.led == 2 && v.row == HIDPPVIEW_ROW_LEDS,
                   "view: a click on an LED picks it");
  c = find_col(screen, 7, "off");
  CTUI_TEST_ASSERT(ctui_wm_hidppview_mouse(&v, 7, c, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"led\":[2,-1]"),
                   "view: off paints the picked LED off");
  CTUI_TEST_ASSERT(!ctui_wm_hidppview_mouse(&v, 7, 16, 0, cmd, sizeof cmd),
                   "view: red on the red one: nothing");
  CTUI_TEST_ASSERT(ctui_wm_hidppview_mouse(&v, 7, 19, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"led\":[2,16739840]"),
                   "view: a swatch paints it");
  v.row = HIDPPVIEW_ROW_PAINT;
  CTUI_TEST_ASSERT(
      ctui_wm_hidppview_key(&v, CTUI_KEY_LEFT, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"led\":[2,-1]"),
      "keys: paint, left from red = off");
  ctui_wm_hidppview_key(&v, CTUI_KEY_UP, 0, cmd, sizeof cmd);
  ctui_wm_hidppview_key(&v, CTUI_KEY_RIGHT, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(v.row == HIDPPVIEW_ROW_LEDS && v.led == 3,
                   "keys: up to the LEDs, right picks the next");
  v.mice[0].led_n = 0;
  v.row = HIDPPVIEW_ROW_LIGHT;
  ctui_wm_hidppview_key(&v, CTUI_KEY_DOWN, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(v.row == HIDPPVIEW_ROW_MODE,
                   "keys: no LEDs, their rows skipped");
  v.mice[0].online = 0;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "asleep") &&
                       !ctui_wm_hidppview_mouse(&v, 2,
                                                find_col(screen, 2, "1600"), 0,
                                                cmd, sizeof cmd),
                   "view: asleep, nothing to set");
  ctui_app_free(&app);
  ctui_screen_free(screen);
  ctui_wm_hidppview_clear(&v);
}

int main(void) {
  ctui_log_init(E_WRN | E_ERR);
  test_parsing();
  test_mouse();
  test_v1();
  test_profile();
  test_batview();
  test_view();
  ctui_log_shutdown();
  return ctui_test_summary();
}
