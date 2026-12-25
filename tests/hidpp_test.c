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

static int fake_v1(FAKE *fake, const unsigned char *cur, unsigned char *bytes) {
  int func = cur[3] >> 4;
  const unsigned char *args = cur + 4;

  if (cur[2] == 0 && func == 0) {
    int code = args[0] << 8 | args[1];
    bytes[0] = code == 0x2201   ? G_DPI
               : code == 0x8060 ? G_RATE
               : code == 0x8071 ? G_RGB
               : code == 0x8081 ? G_PERKEY
               : code == 0x8100 ? G_ONBOARD
               : code == 0x1d4b ? F_WSTATUS
                                : 0;
  }

  else if (cur[2] == G_DPI && func == 1) {
    bytes[0] = args[0];
    memcpy(bytes + 1, G_DPI_LIST, sizeof G_DPI_LIST);
  }

  else if (cur[2] == G_DPI && func == 2) {
    bytes[0] = args[0];
    bytes[1] = (unsigned char)(fake->dpi >> 8);
    bytes[2] = (unsigned char)fake->dpi;
    bytes[3] = 0x03; /* the default, 800 */
    bytes[4] = 0x20;
  }

  else if (cur[2] == G_DPI && func == 3) {
    fake->dpi = args[1] << 8 | args[2];
  }

  else if (cur[2] == G_RATE && func == 0) {
    bytes[0] = 0x8b; /* 1, 2, 4, 8 ms */
  }

  else if (cur[2] == G_RATE && func == 1) {
    bytes[0] = (unsigned char)fake->rate_ms;
  }

  else if (cur[2] == G_RATE && func == 2) {
    fake->rate_ms = args[0];
  }

  else if (cur[2] == G_ONBOARD && func == 1) {
    fake->mode = args[0];
  }

  else if (cur[2] == G_ONBOARD && func == 2) {
    bytes[0] = (unsigned char)fake->mode;
  }

  else if (cur[2] == G_ONBOARD && func == 4) {
    bytes[1] = (unsigned char)(fake->profile ? fake->profile : 1);
  }

  else if (cur[2] == G_ONBOARD && func == 0) {
    static const unsigned char desc[] = {1, 0x0a, 1, 5, 2, 11, 16, 0, 255};
    memcpy(bytes, desc, sizeof desc);
  }

  else if (cur[2] == G_ONBOARD && func == 3) {
    fake->profile = args[0] << 8 | args[1];
  }

  else if (cur[2] == G_ONBOARD && func == 5) {
    int sector = args[0] << 8 | args[1];
    int off = args[2] << 8 | args[3];
    const unsigned char *mask = sector == 0x0101 ? G_ROM
                                : sector <= 1    ? fake->mem[sector]
                                                 : NULL;

    if (!mask || off + 16 > 255) {
      return 0;
    }

    memcpy(bytes, mask + off, 16);
  }

  else if (cur[2] == G_ONBOARD && func == 6) {
    fake->wsector = args[0] << 8 | args[1];
    fake->wlen = args[4] << 8 | args[5];
    fake->wpos = 0;

    if (fake->wsector > 1 || fake->wlen != 255) {
      return 0;
    }
  }

  else if (cur[2] == G_ONBOARD && func == 7) {
    for (int i = 0; i < 16 && fake->wpos < fake->wlen; i++) {
      fake->mem[fake->wsector][fake->wpos++] = args[i];
    }
  }

  else if (cur[2] == G_ONBOARD && func == 8) {
    fake->writes += fake->wpos == fake->wlen;
  }

  else if (cur[2] == G_ONBOARD && func == 0xc) {
    fake->level = args[0];
    fake->level_sets++;
  }

  else if (cur[2] == G_RGB && func == 0) {
    int count = (int)(sizeof G_EFFECTS / sizeof *G_EFFECTS);
    bytes[0] = args[0];
    bytes[1] = args[1];

    if (args[0] == 0xff) {
      bytes[2] = 1; /* zones */
    }

    else if (args[0] != 0) {
      return 0;
    }

    else if (args[1] == 0xff) {
      bytes[2] = 0x00; /* location: primary */
      bytes[3] = 0x01;
      bytes[4] = (unsigned char)count;
    }

    else if (args[1] < count) {
      bytes[3] = (unsigned char)G_EFFECTS[args[1]];
    }

    else {
      return 0;
    }
  }

  else if (cur[2] == G_RGB && func == 1) {
    fake->effect = args[1];
    fake->color = args[2] << 16 | args[3] << 8 | args[4];
    fake->rgb_sets++;
  }

  else if (cur[2] == G_RGB && func == 5) {
    fake->sw_mode = args[1];
    fake->sw_flags = args[2];
  }

  else if (cur[2] == G_PERKEY && func == 0) {
    bytes[0] = 0; /* the real one's pages: keys 1-8 (and bit 0, key 0) */
    bytes[1] = args[1];

    if (args[1] == 0) {
      bytes[2] = 0xff;
      bytes[3] = 0x01;
    }
  }

  else if (cur[2] == G_PERKEY && func == 1) {
    for (int i = 0; i < 4 && args[i * 4]; i++) {
      fake->led[args[i * 4]] =
          args[i * 4 + 1] << 16 | args[i * 4 + 2] << 8 | args[i * 4 + 3];
    }
  }

  else if (cur[2] == G_PERKEY && func == 7) {
    for (int k = 1; k <= 8; k++) {
      fake->shown[k] = fake->led[k];
    }

    fake->frames++;
  }

  else {
    return 0;
  }

  return 1;
}

static void fake_answer(FAKE *fake, const unsigned char *cur) {
  unsigned char reply[20] = {0x11, cur[1], cur[2], cur[3]};
  unsigned char *bytes = reply + 4;
  int func = cur[3] >> 4;
  const unsigned char *args = cur + 4;

  fake->requests++;
  if (fake->mute) {
    return;
  }

  if (fake->asleep) {
    unsigned char error[7] = {0x10, cur[1], 0x8f, cur[2], cur[3], 0x09, 0};
    (void)!write(fake->fd, error, sizeof error);
    return;
  }

  if (fake->v1) {
    if (fake_v1(fake, cur, bytes)) {
      (void)!write(fake->fd, reply, sizeof reply);
    }

    else {
      unsigned char error[20] = {0x11, cur[1], 0xff, cur[2], cur[3], 0x02};
      (void)!write(fake->fd, error, sizeof error);
    }

    return;
  }

  if (cur[2] == 0 && func == 0) {
    int code = args[0] << 8 | args[1];
    bytes[0] = code == 0x2202   ? F_DPI
               : code == 0x8061 ? F_RATE
               : code == 0x8100 ? F_ONBOARD
               : code == 0x1d4b ? F_WSTATUS
                                : 0;
  }

  else if (cur[2] == F_DPI && func == 1) {
    bytes[1] = 5;
    bytes[2] = 0x0f; /* Y apart, lift-off distance */
  }

  else if (cur[2] == F_DPI && func == 2) {
    int page = args[2];
    bytes[2] = (unsigned char)page;

    for (int i = 0; i < 13 && page * 13 + i < (int)sizeof DPI_LIST; i++) {
      bytes[3 + i] = DPI_LIST[page * 13 + i];
    }
  }

  else if (cur[2] == F_DPI && func == 5) {
    bytes[1] = bytes[3] = bytes[5] = bytes[7] = (unsigned char)(fake->dpi >> 8);
    bytes[2] = bytes[4] = bytes[6] = bytes[8] = (unsigned char)fake->dpi;
    bytes[9] = (unsigned char)fake->lod;
  }

  else if (cur[2] == F_DPI && func == 6) {
    fake->dpi = args[1] << 8 | args[2];
    fake->lod = args[5];
  }

  else if (cur[2] == F_RATE && func == 1) {
    bytes[1] = 0x7f;
  }

  else if (cur[2] == F_RATE && func == 2) {
    bytes[0] = (unsigned char)fake->rate_bit;
  }

  else if (cur[2] == F_RATE && func == 3) {
    fake->rate_bit = args[0];
  }

  else if (cur[2] == F_ONBOARD && func == 1) {
    fake->mode = args[0];
  }

  else if (cur[2] == F_ONBOARD && func == 2) {
    bytes[0] = (unsigned char)fake->mode;
  }

  else if (cur[2] == F_ONBOARD && func == 4) {
    bytes[1] = 1;
  }

  else {
    unsigned char error[20] = {0x11, cur[1], 0xff, cur[2], cur[3], 0x02};
    (void)!write(fake->fd, error, sizeof error);
    return;
  }

  (void)!write(fake->fd, reply, sizeof reply);
}

/* answers what the store wrote and feeds the answers back, until quiet */
static void pump(CTUI_WM_HIDPP *hidpp, CTUI_WM_HIDPP_DEV *dev, FAKE *fake,
                 long now) {
  for (int round = 0; round < 512; round++) {
    unsigned char cur[64];
    ssize_t got = recv(fake->fd, cur, sizeof cur, MSG_DONTWAIT);

    if (got <= 0) {
      return;
    }

    fake_answer(fake, cur);
    ctui_wm_hidpp_read(hidpp, dev, now);
  }
}

static int changes;
static void on_changed(CTUI_WM_HIDPP *hidpp, void *userdata) {
  (void)hidpp;
  (void)userdata;
  changes++;
}

static void test_parsing(void) {
  int index;
  char serial[32];
  char name[64];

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

  CTUI_WM_HIDPP_DEV dev = {.dpi_n = 0};
  dev.dpi_n = ctui_wm_hidpp_dpi_ranges(DPI_LIST, sizeof DPI_LIST, dev.dpis,
                                       CTUI_WM_HIDPP_MAX_RANGES);
  CTUI_TEST_ASSERT(dev.dpi_n == 2 && dev.dpis[0].from == 100 &&
                       dev.dpis[0].to == 2000 && dev.dpis[0].step == 50 &&
                       dev.dpis[1].from == 3000 && dev.dpis[1].to == 32000 &&
                       dev.dpis[1].step == 100,
                   "DPI list: a value, a step to the next = a range");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_dpi_snap(&dev, 1625) == 1650 &&
                       ctui_wm_hidpp_dpi_snap(&dev, 40) == 100 &&
                       ctui_wm_hidpp_dpi_snap(&dev, 2800) == 3000 &&
                       ctui_wm_hidpp_dpi_snap(&dev, 99999) == 32000,
                   "snap: to the step, the ends, over the gap");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_dpi_step(&dev, 1600, 1) == 1700 &&
                       ctui_wm_hidpp_dpi_step(&dev, 1650, 1) == 1700 &&
                       ctui_wm_hidpp_dpi_step(&dev, 1650, -1) == 1600 &&
                       ctui_wm_hidpp_dpi_step(&dev, 950, 1) == 1000 &&
                       ctui_wm_hidpp_dpi_step(&dev, 1000, -1) == 950,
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
  CTUI_TEST_ASSERT(ctui_wm_hidpp_dpi_step(&dev, 2000, 1) == 3000 &&
                       ctui_wm_hidpp_dpi_step(&dev, 3000, -1) == 2000 &&
                       ctui_wm_hidpp_dpi_step(&dev, 32000, 1) == 32000 &&
                       ctui_wm_hidpp_dpi_step(&dev, 100, -1) == 100,
                   "step: across a gap in the list, stuck at its ends");
}

static void test_mouse(void) {
  char dir[] = "/tmp/hidpp_test.XXXXXX";
  CTUI_TEST_ASSERT(mkdtemp(dir) != NULL, "a scratch state dir");
  char config_text[700];
  snprintf(config_text, sizeof config_text,
           "{\"state\":\"%s/mouse.json\",\"presets\":[800,"
           "1625]}",
           dir);
  CTUI_JSON *section = parse(config_text);
  CTUI_WM_HIDPP hidpp;
  char err[256] = "";

  CTUI_TEST_ASSERT(ctui_wm_hidpp_init(&hidpp, section, err, sizeof err) == 0 &&
                       hidpp.preset_n == 2,
                   "init: the state path and presets");
  ctui_json_free(section);
  CTUI_JSON *bad = parse("{\"presets\":[5]}");
  CTUI_WM_HIDPP bad_hidpp;
  CTUI_TEST_ASSERT(ctui_wm_hidpp_init(&bad_hidpp, bad, err, sizeof err) == -1,
                   "init: a preset that isn't a DPI is refused");
  ctui_json_free(bad);
  hidpp.changed = on_changed;

  int pair[2];
  socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, pair);
  FAKE fake = {.fd = pair[1], .mode = 1, .dpi = 2800, .lod = 2, .rate_bit = 3};
  long now = 1000;
  CTUI_WM_HIDPP_DEV *dev = ctui_wm_hidpp_add(&hidpp, pair[0], 1, "54-71-1b-10",
                                             "Logitech PRO X 2", now);

  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(dev->ready && dev->online && !dev->probing &&
                       strcmp(dev->name, "PRO X 2") == 0,
                   "probe: read through, the name without \"Logitech \"");
  CTUI_TEST_ASSERT(dev->f_dpi == F_DPI && dev->f_rate == F_RATE &&
                       dev->f_onboard == F_ONBOARD &&
                       dev->f_wstatus == F_WSTATUS,
                   "probe: the features' indices");
  CTUI_TEST_ASSERT(dev->dpi == 2800 && dev->rate == 1000 && dev->lod == 2 &&
                       dev->has_y && dev->has_lod && dev->rates == 0x7f &&
                       dev->onboard && dev->profile == 1 && dev->dpi_n == 2 &&
                       dev->dpis[1].to == 32000,
                   "probe: settings, the rates, onboard profile 1, both "
                   "pages of the DPI list");
  CTUI_TEST_ASSERT(fake.mode == 1 && fake.dpi == 2800,
                   "no wants: the mouse is left as it is");

  CTUI_BUF buf = {0};
  int total = 0;

  ctui_wm_hidpp_extras(&hidpp, &buf, &total);
  CTUI_TEST_ASSERT(total == 1 && strstr(buf.s, "\"note\":\"2800 dpi\"") &&
                       strstr(buf.s, "\"widget\":\"hidpp\"") &&
                       strstr(buf.s, "\"mode\":\"onboard\"") &&
                       strstr(buf.s, "\"rates\":[125,250,500,1000,2000,4000,"
                                     "8000]") &&
                       strstr(buf.s, "\"presets\":[800,1650]") &&
                       strstr(buf.s, "\"dpi_min\":100,\"dpi_max\":32000") &&
                       strstr(buf.s, "\"lights\":false"),
                   "extras: the note, the popup, the state; presets snapped");
  free(buf.s);

  /* a change: host mode, then the settings, kept in the state file */
  CTUI_JSON *cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\","
                         "\"action\":\"set\",\"dpi\":1625}");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_command(&hidpp, cmd, now) == 1 &&
                       dev->dpi == 1650 && !dev->onboard,
                   "set dpi: snapped, the store in host mode at once");
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.mode == 2 && fake.dpi == 1650 && fake.lod == 2,
                   "set dpi: the mouse went to host mode with it (lift-off "
                   "kept)");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\",\"action\":"
              "\"set\",\"rate\":2000,\"lod\":0}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.rate_bit == 4 && fake.lod == 0 && fake.dpi == 1650,
                   "set rate + lift-off");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\",\"action\":"
              "\"set\",\"rate\":3000}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  CTUI_TEST_ASSERT(dev->rate == 2000, "a rate the mouse hasn't got is ignored");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\",\"action\":"
              "\"set\",\"dpi_step\":1}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(dev->dpi == 1700 && fake.dpi == 1700,
                   "dpi_step: the next one");

  CTUI_WM_HIDPP hidpp3;
  snprintf(config_text, sizeof config_text, "{\"state\":\"%s/mouse.json\"}",
           dir);
  section = parse(config_text);
  ctui_wm_hidpp_init(&hidpp3, section, err, sizeof err);
  ctui_json_free(section);
  const CTUI_WM_HIDPP_WANT *w = NULL;

  CTUI_TEST_ASSERT(ctui_wm_hidpp_load(&hidpp3) == 0 &&
                       (w = ctui_wm_hidpp_want(&hidpp3, "54-71-1b-10")) &&
                       w->dpi == 1700 && w->rate == 2000 && w->lod == 0,
                   "the wants are in the state file");
  ctui_wm_hidpp_free(&hidpp3);

  /* the mouse powered off and on: onboard again, then a (re)connect event
   * -> read again and set again */
  fake.mode = 1;
  fake.dpi = 2800;
  fake.rate_bit = 3;
  unsigned char event[20] = {0x11, 1, F_WSTATUS, 0x00, 1, 1};

  (void)!write(pair[1], event, sizeof event);
  ctui_wm_hidpp_read(&hidpp, dev, now);
  CTUI_TEST_ASSERT(dev->probing, "a connect event starts a probe");
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.mode == 2 && fake.dpi == 1700 && fake.rate_bit == 4 &&
                       fake.lod == 0 && !dev->onboard && dev->dpi == 1700,
                   "reconnected: host mode and the wants again");

  /* no answer: offline after the timeout, probed again later */
  fake.mute = 1;
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\",\"action\":"
              "\"set\",\"dpi\":800}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(ctui_wm_hidpp_next_ms(&hidpp, now) ==
                       CTUI_WM_HIDPP_TIMEOUT_MS,
                   "a request in flight: due at its timeout");
  changes = 0;
  now += CTUI_WM_HIDPP_TIMEOUT_MS;
  ctui_wm_hidpp_tick(&hidpp, now);
  CTUI_TEST_ASSERT(!dev->online && dev->queued == 0 && changes == 1 &&
                       ctui_wm_hidpp_next_ms(&hidpp, now) ==
                           CTUI_WM_HIDPP_RETRY_MS,
                   "timeout: offline, told, retried later");
  buf = (CTUI_BUF){0};
  total = 0;
  ctui_wm_hidpp_extras(&hidpp, &buf, &total);
  CTUI_TEST_ASSERT(total == 1 && strstr(buf.s, "\"note\":\"asleep\"") &&
                       strstr(buf.s, "\"online\":false"),
                   "extras: asleep");
  free(buf.s);
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\",\"action\":"
              "\"set\",\"dpi\":1200}");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_command(&hidpp, cmd, now) == 0 &&
                       ctui_wm_hidpp_want(&hidpp, "54-71-1b-10")->dpi == 1200,
                   "a change while asleep is kept for its wake");
  ctui_json_free(cmd);

  /* the receiver answers for it while it sleeps */
  fake.mute = 0;
  fake.asleep = 1;
  now += CTUI_WM_HIDPP_RETRY_MS;
  ctui_wm_hidpp_tick(&hidpp, now);
  CTUI_TEST_ASSERT(dev->probing, "retry: probed again");
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(!dev->online && !dev->probing && dev->retry_at > now,
                   "the receiver's 0x8f error: still asleep");
  fake.asleep = 0;
  now += CTUI_WM_HIDPP_RETRY_MS;
  ctui_wm_hidpp_tick(&hidpp, now);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(dev->online && fake.dpi == 1200 && fake.mode == 2,
                   "awake: the change made while asleep is set");

  /* back to the onboard profile: the wants forgotten */
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\",\"action\":"
              "\"onboard\"}");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_command(&hidpp, cmd, now) == 1 &&
                       dev->onboard &&
                       !ctui_wm_hidpp_want(&hidpp, "54-71-1b-10"),
                   "onboard: back to the profile, nothing kept");
  ctui_json_free(cmd);
  fake.dpi = 2800; /* the profile's */
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.mode == 1 && dev->dpi == 2800 && dev->profile == 1,
                   "onboard: the profile's values read back");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"nope\",\"action\":\"set\","
              "\"dpi\":800}");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_command(&hidpp, cmd, now) == 0,
                   "another serial isn't ours");
  ctui_json_free(cmd);

  /* a feature error mid-way doesn't stall the queue */
  unsigned char error[20] = {0x11, 1, 0xff, F_DPI, 0x5b, 0x02};
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"54-71-1b-10\",\"action\":"
              "\"set\",\"dpi\":800,\"rate\":500}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  unsigned char cur[64];

  while (recv(pair[1], cur, sizeof cur, MSG_DONTWAIT) > 0) {
    if (cur[2] == F_DPI) {
      error[4] = cur[3];
      (void)!write(pair[1], error, sizeof error); /* refused */
    }

    else {
      fake_answer(&fake, cur);
    }

    ctui_wm_hidpp_read(&hidpp, dev, now);
  }

  CTUI_TEST_ASSERT(fake.rate_bit == 2 && dev->queued == 0 && dev->online,
                   "a refused request is dropped, the next ones go");

  /* unplugged: the node goes away */
  close(pair[1]);
  ctui_wm_hidpp_read(&hidpp, dev, now);
  CTUI_TEST_ASSERT(hidpp.count == 0, "unplugged: dropped");
  ctui_wm_hidpp_free(&hidpp);
  char path[700];

  snprintf(path, sizeof path, "%s/mouse.json", dir);
  unlink(path);
  rmdir(dir);
}

/* the G502 X PLUS: 0x2201 / 0x8060 instead of 0x2202 / 0x8061 */
static void test_v1(void) {
  char dir[] = "/tmp/hidpp_test.XXXXXX";
  CTUI_TEST_ASSERT(mkdtemp(dir) != NULL, "v1: a scratch state dir");
  char config_text[700];
  snprintf(config_text, sizeof config_text, "{\"state\":\"%s/mouse.json\"}",
           dir);
  CTUI_JSON *section = parse(config_text);
  CTUI_WM_HIDPP hidpp;
  char err[256] = "";

  ctui_wm_hidpp_init(&hidpp, section, err, sizeof err);
  ctui_json_free(section);

  int pair[2];
  socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, pair);
  FAKE fake = {.fd = pair[1], .mode = 1, .dpi = 0, .rate_ms = 1, .v1 = 1};
  long now = 1000;
  CTUI_WM_HIDPP_DEV *dev =
      ctui_wm_hidpp_add(&hidpp, pair[0], 1, "C6884511", "G502 X PLUS", now);

  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(dev->ready && dev->online && dev->f_dpi == G_DPI &&
                       dev->f_rate == G_RATE && dev->dpi_v1 && dev->rate_v1 &&
                       dev->f_onboard == G_ONBOARD,
                   "v1: 0x2201 and 0x8060 found when 0x2202 / 0x8061 aren't");
  CTUI_TEST_ASSERT(dev->dpi == 800 && dev->lod == -1 && !dev->has_y &&
                       !dev->has_lod && dev->dpi_n == 1 &&
                       dev->dpis[0].from == 100 && dev->dpis[0].to == 25600 &&
                       dev->dpis[0].step == 50,
                   "v1: the list in one reply; DPI 0 = the default's");
  CTUI_TEST_ASSERT(dev->rates == 0x0f && dev->rate == 1000 && dev->onboard,
                   "v1: 1/2/4/8 ms as 1000..125 Hz");

  CTUI_BUF buf = {0};
  int count = 0;

  ctui_wm_hidpp_extras(&hidpp, &buf, &count);
  CTUI_TEST_ASSERT(count == 1 && strstr(buf.s, "\"note\":\"800 dpi\"") &&
                       strstr(buf.s, "\"rates\":[125,250,500,1000]") &&
                       strstr(buf.s, "\"lod\":-1") &&
                       strstr(buf.s, "\"dpi_max\":25600"),
                   "v1: shown (a mouse), no lift-off row");
  free(buf.s);

  CTUI_JSON *cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
                         "\"action\":\"set\",\"dpi\":1625,\"rate\":500,"
                         "\"lod\":1}");
  CTUI_TEST_ASSERT(ctui_wm_hidpp_command(&hidpp, cmd, now) == 1,
                   "v1: set taken");
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.mode == 2 && fake.dpi == 1650 && fake.rate_ms == 2 &&
                       dev->rate == 500 && dev->lod == -1 &&
                       ctui_wm_hidpp_want(&hidpp, "C6884511")->lod == -1,
                   "v1: host mode, DPI by 0x2201, 2 ms; lift-off ignored");

  /* power cycle: onboard again, the connect event sets it again */
  fake.mode = 1;
  fake.dpi = 0;
  fake.rate_ms = 1;
  unsigned char event[20] = {0x11, 1, F_WSTATUS, 0x00, 1, 1};

  (void)!write(pair[1], event, sizeof event);
  ctui_wm_hidpp_read(&hidpp, dev, now);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.mode == 2 && fake.dpi == 1650 && fake.rate_ms == 2 &&
                       dev->dpi_v1 && dev->rate_v1,
                   "v1: reconnected, the wants again");

  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"onboard\"}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  fake.dpi = 0;
  fake.rate_ms = 1;
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.mode == 1 && dev->dpi == 800 && dev->rate == 1000,
                   "v1: onboard, the profile's values read back by 0x2201 / "
                   "0x8060");

  /* the lights: taken (host mode with them), the accent on the zone */
  CTUI_TEST_ASSERT(dev->f_rgb == G_RGB && dev->zone_n == 1 &&
                       dev->zone_static[0] == 1 && dev->zone_off[0] == 2 &&
                       dev->light == CTUI_WM_HIDPP_LIGHT_PROFILE,
                   "lights: the zone's static and disabled effects found");
  buf = (CTUI_BUF){0};
  count = 0;
  ctui_wm_hidpp_extras(&hidpp, &buf, &count);
  CTUI_TEST_ASSERT(strstr(buf.s, "\"lights\":true,\"light\":-2"),
                   "lights: in the extras, the mouse's own");
  free(buf.s);
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":8411336}"); /* #8058c8 */
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.mode == 2 && fake.sw_mode == 3 && fake.sw_flags == 4 &&
                       fake.effect == 1 && fake.color == 0x8058c8 && dev->sw,
                   "lights: host mode, software control, static #8058c8");

  /* idle: off (the burst's repeats ignored), back when used */
  int sets = fake.rgb_sets;
  unsigned char idle[20] = {0x11, 1, G_RGB, 0x10, 0x00};

  (void)!write(pair[1], idle, sizeof idle);
  ctui_wm_hidpp_read(&hidpp, dev, now);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(dev->idle && fake.effect == 2 && fake.sw_flags == 2 &&
                       fake.rgb_sets == sets + 1,
                   "lights: idle -> off, told when it's used again");
  (void)!write(pair[1], idle, sizeof idle);
  ctui_wm_hidpp_read(&hidpp, dev, now);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.rgb_sets == sets + 1,
                   "lights: an idle repeat: nothing");
  unsigned char active[20] = {0x11, 1, G_RGB, 0x10, 0x01};

  (void)!write(pair[1], active, sizeof active);
  ctui_wm_hidpp_read(&hidpp, dev, now);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(!dev->idle && fake.effect == 1 && fake.color == 0x8058c8 &&
                       fake.sw_flags == 4,
                   "lights: used again -> the colour back");

  /* a power cycle: taken again with the rest */
  fake.mode = 1;
  fake.sw_mode = fake.sw_flags = 0;
  fake.effect = 3;
  (void)!write(pair[1], event, sizeof event);
  ctui_wm_hidpp_read(&hidpp, dev, now);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.mode == 2 && fake.sw_mode == 3 && fake.effect == 1 &&
                       fake.color == 0x8058c8 && fake.dpi == 800,
                   "lights: reconnected, taken and lit again");

  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":-1}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.sw_mode == 3 && fake.effect == 2 && dev->light == -1,
                   "lights: off");
  (void)!write(pair[1], active, sizeof active);
  sets = fake.rgb_sets;
  ctui_wm_hidpp_read(&hidpp, dev, now);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.rgb_sets == sets && fake.effect == 2,
                   "lights: off stays off whatever the mouse reports");

  CTUI_WM_HIDPP hidpp3;
  section = parse(config_text);
  ctui_wm_hidpp_init(&hidpp3, section, err, sizeof err);
  ctui_json_free(section);
  CTUI_TEST_ASSERT(ctui_wm_hidpp_load(&hidpp3) == 0 &&
                       ctui_wm_hidpp_want(&hidpp3, "C6884511")->light == -1,
                   "lights: kept in the state file");
  ctui_wm_hidpp_free(&hidpp3);

  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":-2}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.sw_mode == 0 && !dev->sw && fake.mode == 2,
                   "lights: the mouse's own again -- given back, still host");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":255}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"onboard\"}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.color == 255 && fake.sw_mode == 0 && fake.mode == 1 &&
                       dev->light == CTUI_WM_HIDPP_LIGHT_PROFILE,
                   "lights: onboard gives them back with the rest");

  /* the mouse's own DPI buttons (onboard): 0x2201's event, as the real
   * one sends it (2400) */
  unsigned char dpi_ev[20] = {0x11, 1,    G_DPI, 0x00, 0x00,
                              0x09, 0x60, 0x09,  0x60};
  changes = 0;
  hidpp.changed = on_changed;
  (void)!write(pair[1], dpi_ev, sizeof dpi_ev);
  ctui_wm_hidpp_read(&hidpp, dev, now);
  CTUI_TEST_ASSERT(dev->dpi == 2400 && changes == 1,
                   "dpi: the mouse's own button -- 2400, shown (%d)", dev->dpi);
  (void)!write(pair[1], dpi_ev, sizeof dpi_ev);
  ctui_wm_hidpp_read(&hidpp, dev, now);
  CTUI_TEST_ASSERT(changes == 1, "dpi: the same again: nothing to redraw");
  hidpp.changed = NULL;

  /* the LEDs one by one (0x8081): keys 1-8 */
  CTUI_TEST_ASSERT(dev->f_perkey == G_PERKEY && dev->led_n == 8 &&
                       dev->led_id[0] == 1 && dev->led_id[7] == 8,
                   "leds: eight, keys 1-8 (key 0's bit skipped)");
  buf = (CTUI_BUF){0};
  count = 0;
  ctui_wm_hidpp_extras(&hidpp, &buf, &count);
  CTUI_TEST_ASSERT(
      strstr(buf.s, "\"leds\":[-2,-2,-2,-2,-2,-2,-2,-2],\"mapping\""),
      "leds: in the extras, all as the light (%s)", buf.s);
  free(buf.s);
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":8411336,\"led\":[2,16711680]}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(
      fake.sw_mode == 3 && fake.effect == 1 && fake.color == 0x8058c8 &&
          fake.frames == 1 && fake.shown[3] == 0xff0000 &&
          fake.shown[1] == 0x8058c8 && fake.shown[8] == 0x8058c8,
      "leds: the third red, the rest the light's, one frame "
      "(%d %06x %06x)",
      fake.frames, (unsigned)fake.shown[3], (unsigned)fake.shown[1]);
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":-1}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.effect == 1 && fake.color == 0 &&
                       fake.shown[3] == 0xff0000 && fake.shown[1] == 0 &&
                       fake.frames == 2,
                   "leds: the light off -- the zone static black under them, "
                   "the red one stays");
  int frames = fake.frames;

  (void)!write(pair[1], idle, sizeof idle);
  ctui_wm_hidpp_read(&hidpp, dev, now);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(dev->idle && fake.effect == 2 && fake.frames == frames,
                   "leds: idle -> all off (an LED of its own counts as lit)");
  (void)!write(pair[1], active, sizeof active);
  ctui_wm_hidpp_read(&hidpp, dev, now);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(!dev->idle && fake.effect == 1 &&
                       fake.frames == frames + 1 && fake.shown[3] == 0xff0000,
                   "leds: used again -> the frame again");
  CTUI_WM_HIDPP hidpp4;

  section = parse(config_text);
  ctui_wm_hidpp_init(&hidpp4, section, err, sizeof err);
  ctui_json_free(section);
  const CTUI_WM_HIDPP_WANT *want4 =
      ctui_wm_hidpp_load(&hidpp4) == 0 ? ctui_wm_hidpp_want(&hidpp4, "C6884511")
                                       : NULL;

  CTUI_TEST_ASSERT(want4 && want4->leds[2] == 0xff0000 &&
                       want4->leds[0] == CTUI_WM_HIDPP_LED_SAME &&
                       want4->leds[15] == CTUI_WM_HIDPP_LED_SAME,
                   "leds: kept in the state file");
  ctui_wm_hidpp_free(&hidpp4);
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":-2}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(dev->sw && fake.sw_mode == 3 && fake.shown[3] == 0xff0000,
                   "leds: the mouse's own light with an LED set: still ours");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"leds\":[-2,-2,-2]}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(!dev->sw && fake.sw_mode == 0,
                   "leds: none set and the mouse's own: given back");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"led\":[9,255]}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(!dev->sw && !ctui_wm_hidpp_leds_set(dev->leds, dev->led_n),
                   "leds: an LED past the eighth ignored");

  ctui_wm_hidpp_free(&hidpp);
  close(pair[1]);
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
  char config_text[700];
  snprintf(config_text, sizeof config_text, "{\"state\":\"%s/mouse.json\"}",
           dir);
  CTUI_JSON *section = parse(config_text);
  CTUI_WM_HIDPP hidpp;
  char err[256] = "";

  ctui_wm_hidpp_init(&hidpp, section, err, sizeof err);
  ctui_json_free(section);

  /* the names */
  char name[48];
  int button_code = ctui_wm_hidpp_button_parse("key:ctrl+shift+t");

  ctui_wm_hidpp_button_name(button_code, name, sizeof name);
  CTUI_TEST_ASSERT(button_code == (CTUI_WM_HIDPP_BTN_KEY | 3 << 8 | 0x17) &&
                       strcmp(name, "key:ctrl+shift+t") == 0,
                   "names: a chord both ways (%s)", name);
  button_code = ctui_wm_hidpp_button_parse("key:super+f12");
  ctui_wm_hidpp_button_name(button_code, name, sizeof name);
  CTUI_TEST_ASSERT(strcmp(name, "key:super+f12") == 0, "names: f12 (%s)", name);
  button_code = ctui_wm_hidpp_button_parse("key:super");
  ctui_wm_hidpp_button_name(button_code, name, sizeof name);
  CTUI_TEST_ASSERT(button_code == (CTUI_WM_HIDPP_BTN_KEY | 8 << 8) &&
                       strcmp(name, "key:super") == 0,
                   "names: a modifier alone, held (%s)", name);
  CTUI_TEST_ASSERT(ctui_wm_hidpp_button_parse("key:meta") == button_code &&
                       ctui_wm_hidpp_button_parse("key:win+e") ==
                           (CTUI_WM_HIDPP_BTN_KEY | 8 << 8 | 0x08),
                   "names: meta and win are super");
  button_code = ctui_wm_hidpp_button_parse("key:ctrl+shift");
  ctui_wm_hidpp_button_name(button_code, name, sizeof name);
  CTUI_TEST_ASSERT(button_code == (CTUI_WM_HIDPP_BTN_KEY | 3 << 8) &&
                       strcmp(name, "key:ctrl+shift") == 0,
                   "names: two modifiers alone (%s)", name);
  CTUI_TEST_ASSERT(ctui_wm_hidpp_button_parse("back") ==
                           (CTUI_WM_HIDPP_BTN_MOUSE | 4) &&
                       ctui_wm_hidpp_button_parse("default") == 0 &&
                       ctui_wm_hidpp_button_parse("key:hyper+a") < 0 &&
                       ctui_wm_hidpp_button_parse("key:ctrl+") < 0 &&
                       ctui_wm_hidpp_button_parse("nonsense") < 0,
                   "names: buttons, default, refusals");

  int pair[2];
  socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, pair);
  FAKE fake = {.fd = pair[1], .mode = 2, .rate_ms = 1, .v1 = 1};
  memset(fake.mem, 0xff, sizeof fake.mem);
  long now = 1000;
  CTUI_WM_HIDPP_DEV *dev =
      ctui_wm_hidpp_add(&hidpp, pair[0], 1, "C6884511", "G502 X PLUS", now);

  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(dev->ready && dev->prof_format == 0x0a &&
                       dev->prof_size == 255 && dev->prof_buttons == 11 &&
                       memcmp(dev->prof_rom, G_ROM, 255) == 0 &&
                       !dev->slot_ok && !dev->dir_ok,
                   "profile: the description and the ROM profile read; slot 1 "
                   "blank");
  CTUI_TEST_ASSERT(fake.writes == 0 && fake.mode == 2,
                   "profile: nothing wanted, nothing written");
  CTUI_BUF buf = {0};
  int count = 0;

  ctui_wm_hidpp_extras(&hidpp, &buf, &count);
  CTUI_TEST_ASSERT(buf.s &&
                       strstr(buf.s, "\"levels\":[800,1200,1600,2400,"
                                     "3200]") &&
                       strstr(buf.s, "{\"now\":\"back\",\"factory\":\"back\","
                                     "\"want\":\"default\"}") &&
                       strstr(buf.s, "\"now\":\"dpi shift\""),
                   "profile: in the extras (%s)", buf.s ? buf.s : "");
  free(buf.s);

  /* the back button as ctrl+c: written, onboard on it */
  CTUI_JSON *cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
                         "\"action\":\"set\",\"button\":[3,\"key:ctrl+c\"]}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  unsigned char want[255];

  memcpy(want, G_ROM, 255);
  want[0x20 + 12] = 0x80;
  want[0x20 + 13] = 0x02;
  want[0x20 + 14] = 0x01;
  want[0x20 + 15] = 0x06;
  CTUI_TEST_ASSERT(fake.writes == 2 && memcmp(fake.mem[1], want, 253) == 0,
                   "profile: the ROM's with back = ctrl+c into slot 1 (%d)",
                   fake.writes);
  /* the CRC: the one the real G502 took for its ROM copy (94fb) is the
   * same function; here checked against a plain bitwise CCITT */
  unsigned crc = 0xffff;

  for (int i = 0; i < 253; i++) {
    crc ^= (unsigned)fake.mem[1][i] << 8;
    for (int k = 0; k < 8; k++) {
      crc = crc & 0x8000 ? (crc << 1 ^ 0x1021) & 0xffff : crc << 1 & 0xffff;
    }
  }

  CTUI_TEST_ASSERT(fake.mem[1][253] == crc >> 8 &&
                       fake.mem[1][254] == (crc & 0xff),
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
  CTUI_TEST_ASSERT(fake.mem[0][0] == 0 && fake.mem[0][1] == 1 &&
                       fake.mem[0][2] == 1 && fake.mem[0][4] == 0xff &&
                       fake.mem[0][5] == 0xff && fake.mem[0][6] == 0 &&
                       fake.mem[0][8] == 0xff,
                   "profile: the directory lists slot 1");
  CTUI_TEST_ASSERT(fake.mode == 1 && fake.profile == 1 && dev->onboard &&
                       dev->slot_ok && dev->dpi == 1600 && dev->level == 2,
                   "profile: onboard on slot 1, its default level (%d dpi)",
                   dev->dpi);

  /* the same again: nothing written; a level: no write either */
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"dpi_step\":1}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.writes == 2 && fake.level == 3 && dev->dpi == 2400,
                   "profile: a DPI step picks the next level, no write");

  /* the mouse's own buttons: 0x8100's event */
  unsigned char event[20] = {0x11, 1, G_ONBOARD, 0x10, 4};
  changes = 0;
  hidpp.changed = on_changed;
  (void)!write(pair[1], event, sizeof event);
  ctui_wm_hidpp_read(&hidpp, dev, now);
  CTUI_TEST_ASSERT(dev->level == 4 && changes == 1,
                   "profile: the mouse's level event");
  hidpp.changed = NULL;

  /* a new start: the slot read back as ours, nothing written */
  ctui_wm_hidpp_save(&hidpp);
  ctui_wm_hidpp_free(&hidpp);
  section = parse(config_text);
  ctui_wm_hidpp_init(&hidpp, section, err, sizeof err);
  ctui_json_free(section);
  CTUI_TEST_ASSERT(ctui_wm_hidpp_load(&hidpp) == 0, "profile: the state loads");
  const CTUI_WM_HIDPP_WANT *w = ctui_wm_hidpp_want(&hidpp, "C6884511");

  CTUI_TEST_ASSERT(w && w->buttons[3] == (CTUI_WM_HIDPP_BTN_KEY | 1 << 8 | 6) &&
                       w->level == 4,
                   "profile: the mapping and level kept");
  fake.mode = 2;
  close(pair[1]); /* pair[0] went with the store */
  socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, pair);
  fake.fd = pair[1];
  dev = ctui_wm_hidpp_add(&hidpp, pair[0], 1, "C6884511", "G502 X PLUS", now);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(dev->slot_ok && fake.writes == 2 && fake.mode == 1 &&
                       fake.profile == 1 && fake.level == 3,
                   "profile: a new start: no write, onboard again (%d)",
                   fake.writes);

  /* the popup's presets are the levels; one picks its level */
  CTUI_BUF err_buf = {0};
  int enabled_count = 0;

  ctui_wm_hidpp_extras(&hidpp, &err_buf, &enabled_count);
  CTUI_TEST_ASSERT(
      err_buf.s && strstr(err_buf.s, "\"presets\":[800,1200,1600,2400,3200]"),
      "profile: the presets are its levels");
  free(err_buf.s);
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"dpi\":1250}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.level == 1 && dev->dpi == 1200 && fake.writes == 2,
                   "profile: a DPI picks the nearest level");
  /* another change (the rate): the level as it is, not sent again (it
   * would play the DPI indicator over the lights) */
  ctui_wm_hidpp_tick(&hidpp, dev->relight_at); /* the step before's */
  pump(&hidpp, dev, &fake, now);
  int sets = fake.level_sets;

  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"light\":8411336}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.level_sets == sets && !dev->relight_at,
                   "profile: the same level isn't sent again");
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"dpi_step\":1}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.level_sets == sets + 1 && dev->relight_at > now,
                   "profile: a new level: the lights again after the "
                   "indicator");
  int rgb_sets = fake.rgb_sets;

  ctui_wm_hidpp_tick(&hidpp, dev->relight_at);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.rgb_sets > rgb_sets && !dev->relight_at,
                   "profile: ... and they're sent");

  /* back to defaults: host mode again */
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"set\",\"button\":[3,\"default\"]}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.mode == 2 && fake.writes == 2,
                   "profile: no mapping: host mode, the slot left");

  /* all back to the mouse's own: slot 1 unlisted, the ROM profile */
  cmd = parse("{\"cmd\":\"mouse\",\"serial\":\"C6884511\","
              "\"action\":\"onboard\"}");
  ctui_wm_hidpp_command(&hidpp, cmd, now);
  ctui_json_free(cmd);
  pump(&hidpp, dev, &fake, now);
  CTUI_TEST_ASSERT(fake.mode == 1 && fake.profile == 0x0101 &&
                       fake.writes == 3 && fake.mem[0][2] == 0 &&
                       !dev->dir_ok && !ctui_wm_hidpp_want(&hidpp, "C6884511"),
                   "profile: its own again: slot 1 unlisted, the wants gone");

  ctui_wm_hidpp_free(&hidpp);
  close(pair[1]);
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
  CTUI_WM_BATVIEW view = ctui_wm_batview_make();
  view.zone = "DP-1/widgets";
  CTUI_JSON *msg = parse(SNAPSHOT);

  CTUI_TEST_ASSERT(ctui_wm_batview_load(&view, msg) && view.count == 2 &&
                       view.devices[0].note &&
                       strcmp(view.devices[0].widget, "hidpp") == 0 &&
                       !view.devices[1].note,
                   "batview: the extra lands on the battery with its serial");
  ctui_json_free(msg);
  int rows = 3;
  int cols = 40;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, &view, ctui_wm_batview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "PRO X 2  2800 dpi") &&
                       ctui_test_row_contains(screen, 0, "44%"),
                   "batview: the note after the name");
  char cmd[512];

  CTUI_TEST_ASSERT(ctui_wm_batview_click(&view, 0, 5, cmd, sizeof cmd) &&
                       strstr(cmd, "\"widget_popup\"") &&
                       strstr(cmd, "\"widget\":\"hidpp\"") &&
                       strstr(cmd, "\"arg\":\"54-71-1b-10\"") &&
                       strstr(cmd, "\"row\":0"),
                   "batview: a click on it opens the mouse's popup, by its "
                   "row");
  CTUI_TEST_ASSERT(!ctui_wm_batview_click(&view, 1, 5, cmd, sizeof cmd),
                   "batview: a battery without an extra has no popup");
  ctui_app_free(&app);
  ctui_screen_free(screen);
  ctui_wm_batview_clear(&view);
}

static int find_col(CTUI_SCREEN *screen, int row, const char *text) {
  int cols = screen->cols;
  char line[512];
  int count = 0;

  for (int c = 0; c < cols && count < (int)sizeof line - 1; c++) {
    uint32_t ch = screen->cells[row * cols + c].ch;
    line[count++] = ch < 128 && ch ? (char)ch : '?';
  }

  line[count] = '\0';
  char *at = strstr(line, text);
  return at ? (int)(at - line) : -1;
}

static void test_view(void) {
  CTUI_WM_HIDPPVIEW view = ctui_wm_hidppview_make();
  view.want = strdup("54-71-1b-10");
  CTUI_JSON *msg = parse(SNAPSHOT);

  CTUI_TEST_ASSERT(ctui_wm_hidppview_load(&view, msg) && view.count == 1 &&
                       !view.want && view.mice[0].rate_n == 7 &&
                       view.mice[0].onboard && view.mice[0].lod == 2,
                   "view: the mice from the extras");
  ctui_json_free(msg);
  int rows = 5;
  int cols = 56;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget = ctui_widget_make(0, 0, 0, 0, &view,
                                        ctui_wm_hidppview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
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
  int found = find_col(screen, 2, "1600");

  CTUI_TEST_ASSERT(
      found > 0 &&
          ctui_wm_hidppview_mouse(&view, 2, found, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"cmd\":\"mouse\"") &&
          strstr(cmd, "\"serial\":\"54-71-1b-10\"") &&
          strstr(cmd, "\"dpi\":1600"),
      "view: a preset sets it");
  found = find_col(screen, 3, "2k");
  CTUI_TEST_ASSERT(
      ctui_wm_hidppview_mouse(&view, 3, found, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"rate\":2000"),
      "view: a rate sets it");
  CTUI_TEST_ASSERT(
      ctui_wm_hidppview_mouse(&view, 3, found, 1, cmd, sizeof cmd) &&
          strstr(cmd, "\"rate\":2000"),
      "view: the wheel on the rates steps from the one set");
  found = find_col(screen, 2, "2800");
  CTUI_TEST_ASSERT(
      ctui_wm_hidppview_mouse(&view, 2, found, -1, cmd, sizeof cmd) &&
          strstr(cmd, "\"dpi_step\":-1"),
      "view: the wheel on the value steps the dpi");
  found = find_col(screen, 0, "host");
  CTUI_TEST_ASSERT(
      ctui_wm_hidppview_mouse(&view, 0, found, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"action\":\"set\""),
      "view: host = host mode as it is");
  found = find_col(screen, 0, "onboard");
  CTUI_TEST_ASSERT(
      !ctui_wm_hidppview_mouse(&view, 0, found, 0, cmd, sizeof cmd),
      "view: onboard while onboard: nothing");
  found = find_col(screen, 4, "low");
  CTUI_TEST_ASSERT(
      ctui_wm_hidppview_mouse(&view, 4, found, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"lod\":0"),
      "view: a lift-off distance sets it");
  view.row = HIDPPVIEW_ROW_DPI;
  CTUI_TEST_ASSERT(
      ctui_wm_hidppview_key(&view, CTUI_KEY_RIGHT, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"dpi_step\":1"),
      "keys: right steps the dpi up");
  ctui_wm_hidppview_key(&view, CTUI_KEY_DOWN, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(
      view.row == HIDPPVIEW_ROW_RATE &&
          ctui_wm_hidppview_key(&view, CTUI_KEY_LEFT, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"rate\":500"),
      "keys: down to the rates, left = the next slower");
  ctui_wm_hidppview_key(&view, CTUI_KEY_DOWN, 0, cmd, sizeof cmd);
  ctui_wm_hidppview_key(&view, CTUI_KEY_DOWN, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(
      view.row == HIDPPVIEW_ROW_MODE &&
          ctui_wm_hidppview_key(&view, CTUI_KEY_ENTER, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"action\":\"set\""),
      "keys: enter on the mode row flips it");
  /* a mouse with lights: their row under lift-off */
  ctui_app_free(&app);
  ctui_screen_free(screen);
  rows = 6;
  screen = ctui_screen_create(rows, cols);
  ctui_app_init(&app, widgets, 1, rows, cols);
  view.mice[0].lights = 1;
  view.mice[0].light = -2;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 5, "light mouse  off  accent"),
      "view: the light row");
  found = find_col(screen, 5, "accent");
  CTUI_TEST_ASSERT(
      ctui_wm_hidppview_mouse(&view, 5, found, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"light\":16777215"),
      "view: accent sets the look's (white without one)");
  found = find_col(screen, 5, "off");
  CTUI_TEST_ASSERT(
      ctui_wm_hidppview_mouse(&view, 5, found, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"light\":-1"),
      "view: off");
  found = find_col(screen, 5, "mouse");
  CTUI_TEST_ASSERT(
      !ctui_wm_hidppview_mouse(&view, 5, found, 0, cmd, sizeof cmd),
      "view: the mouse's own while it is: nothing");
  view.mice[0].light = 0x123456;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 5, "accent  #123456"),
                   "view: a colour that isn't the accent shown as it is");
  view.row = HIDPPVIEW_ROW_LOD;
  ctui_wm_hidppview_key(&view, CTUI_KEY_DOWN, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(
      view.row == HIDPPVIEW_ROW_LIGHT &&
          ctui_wm_hidppview_key(&view, CTUI_KEY_LEFT, 0, cmd, sizeof cmd) &&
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
  view.mice[0].led_n = 8;

  for (int i = 0; i < 8; i++) {
    view.mice[0].leds[i] = -2;
  }

  view.mice[0].leds[2] = 0xff0000;
  view.mice[0].leds[5] = -1;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 6, "leds") &&
                       ctui_test_row_contains(screen, 7, "paint same off") &&
                       ctui_test_cell(screen, 6, 6) == 0x25a3 &&
                       ctui_test_cell(screen, 6, 12) == 0x2588 &&
                       ctui_test_cell(screen, 6, 21) == 0xb7 &&
                       ctui_test_cell(screen, 7, 43) == 0x2588,
                   "view: the LEDs (the picked one ▣, an off one ··) and the "
                   "paint row, the accent's swatch last, in 46 columns");
  CTUI_TEST_ASSERT(!ctui_wm_hidppview_mouse(&view, 6, 12, 0, cmd, sizeof cmd) &&
                       view.led == 2 && view.row == HIDPPVIEW_ROW_LEDS,
                   "view: a click on an LED picks it");
  found = find_col(screen, 7, "off");
  CTUI_TEST_ASSERT(
      ctui_wm_hidppview_mouse(&view, 7, found, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"led\":[2,-1]"),
      "view: off paints the picked LED off");
  CTUI_TEST_ASSERT(!ctui_wm_hidppview_mouse(&view, 7, 16, 0, cmd, sizeof cmd),
                   "view: red on the red one: nothing");
  CTUI_TEST_ASSERT(ctui_wm_hidppview_mouse(&view, 7, 19, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"led\":[2,16739840]"),
                   "view: a swatch paints it");
  view.row = HIDPPVIEW_ROW_PAINT;
  CTUI_TEST_ASSERT(
      ctui_wm_hidppview_key(&view, CTUI_KEY_LEFT, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"led\":[2,-1]"),
      "keys: paint, left from red = off");
  ctui_wm_hidppview_key(&view, CTUI_KEY_UP, 0, cmd, sizeof cmd);
  ctui_wm_hidppview_key(&view, CTUI_KEY_RIGHT, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(view.row == HIDPPVIEW_ROW_LEDS && view.led == 3,
                   "keys: up to the LEDs, right picks the next");
  view.mice[0].led_n = 0;
  view.row = HIDPPVIEW_ROW_LIGHT;
  ctui_wm_hidppview_key(&view, CTUI_KEY_DOWN, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(view.row == HIDPPVIEW_ROW_MODE,
                   "keys: no LEDs, their rows skipped");
  view.mice[0].online = 0;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "asleep") &&
                       !ctui_wm_hidppview_mouse(&view, 2,
                                                find_col(screen, 2, "1600"), 0,
                                                cmd, sizeof cmd),
                   "view: asleep, nothing to set");
  ctui_app_free(&app);
  ctui_screen_free(screen);
  ctui_wm_hidppview_clear(&view);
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
