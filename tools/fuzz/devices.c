/* What devices send back: a WiZ light's UDP replies (plugins/wiz), a
 * Logitech HID++ mouse's reports, DPI lists and uevents (plugins/hidpp),
 * the Apex keyboard's reports and uevents (plugins/apex). The first byte
 * picks which; the rest is the device's bytes. */
#include "fuzz.h"

#include "apex.h"
#include "ctui.h"
#include "hidpp.h"
#include "wiz.h"

#include <fcntl.h>
#include <unistd.h>

static int apex_send(CTUI_WM_APEX *apex, int feature, const unsigned char *buf,
                     size_t len) {
  (void)apex, (void)feature, (void)buf, (void)len;
  return 0;
}

static time_t apex_wall(void) { return 45290; }

static void wiz(const uint8_t *data, size_t size) {
  char err[256] = "";
  CTUI_JSON *section = ctui_json_parse(
      "{\"hosts\":[\"192.168.3.20\"],\"names\":{\"a8bb50aabbcc\":\"Desk\","
      "\"192.168.3.21\":\"Shelf\"}}",
      err, sizeof err);
  CTUI_WM_WIZ wiz;

  if (ctui_wm_wiz_init(&wiz, section, err, sizeof err) == 0) {
    char *part[2];
    fuzz_split(data, size, part, 2);
    /* the same text from a known host, an unknown one and the input's */
    ctui_wm_wiz_reply(&wiz, "192.168.3.20", part[1]);
    ctui_wm_wiz_reply(&wiz, "192.168.3.9", part[1]);
    ctui_wm_wiz_reply(&wiz, part[0], part[1]);
    CTUI_BUF buf = {0};
    int count = 0;

    ctui_wm_wiz_displays(&wiz, &buf, &count);
    FUZZ_CHECK(!buf.s || fuzz_utf8_ok(buf.s, strlen(buf.s)), "displays: UTF-8");
    free(buf.s);
    fuzz_free(part, 2);
    ctui_wm_wiz_free(&wiz);
  }

  ctui_json_free(section);
}

static void hidpp_reports(const uint8_t *data, size_t size) {
  char err[256] = "";
  CTUI_JSON *section = ctui_json_parse(
      "{\"state\":\"/nonexistent/mouse.json\",\"presets\":[800,1625]}", err,
      sizeof err);
  CTUI_WM_HIDPP hidpp;

  if (ctui_wm_hidpp_init(&hidpp, section, err, sizeof err) == 0) {
    /* the requests it writes go nowhere */
    int fd = open("/dev/null", O_WRONLY | O_CLOEXEC);
    long now = 1000;
    CTUI_WM_HIDPP_DEV *dev = ctui_wm_hidpp_add(&hidpp, fd, 1, "54-71-1b-10",
                                               "Logitech PRO X 2", now);

    /* the input as reports of 7 or 20 bytes (short, long), each one's
     * length its first byte's low bit */
    for (size_t at = 0; dev && at < size;) {
      size_t len = (data[at] & 1) ? 20 : 7;
      if (len > size - at) {
        len = size - at;
      }

      ctui_wm_hidpp_input(&hidpp, dev, data + at, (int)len, now);
      now += 10;
      at += len;
    }

    CTUI_BUF buf = {0};
    int count = 0;

    ctui_wm_hidpp_extras(&hidpp, &buf, &count);
    FUZZ_CHECK(!buf.s || fuzz_utf8_ok(buf.s, strlen(buf.s)), "extras: UTF-8");
    free(buf.s);
    ctui_wm_hidpp_free(&hidpp);
  }

  ctui_json_free(section);
}

static void hidpp_bits(const uint8_t *data, size_t size) {
  CTUI_WM_HIDPP_RANGE ranges[16];
  int count = ctui_wm_hidpp_dpi_ranges(data, (int)size, ranges, 16);

  FUZZ_CHECK(count >= 0 && count <= 16, "dpi ranges: %d of 16", count);
  for (int i = 0; i < count; i++) {
    FUZZ_CHECK(ranges[i].from <= ranges[i].to, "dpi range %d: %d > %d", i,
               ranges[i].from, ranges[i].to);
  }

  char *text = fuzz_str(data, size);
  int index = -1;
  char serial[32];
  char name[64];

  if (ctui_wm_hidpp_uevent(text, &index, serial, sizeof serial, name,
                           sizeof name) == 0) {
    FUZZ_CHECK(memchr(serial, 0, sizeof serial) && memchr(name, 0, sizeof name),
               "uevent: serial and name ended");
  }

  ctui_wm_apex_uevent(text);
  free(text);
}

static void apex_reports(const uint8_t *data, size_t size) {
  char err[256] = "";
  CTUI_WM_APEX apex;
  ctui_wm_apex_init(&apex, NULL, err, sizeof err);
  apex.send = apex_send;
  apex.wall = apex_wall;
  long now = 1000;

  ctui_wm_apex_attach(&apex, now);
  /* reports of 64 bytes, each one's node its first byte */
  for (size_t at = 0; at < size;) {
    int iface = data[at] % 5;
    at++;
    size_t len = size - at < 64 ? size - at : 64;

    ctui_wm_apex_input(&apex, iface, data + at, (int)len, now);
    ctui_wm_apex_draw(&apex, now);
    now += 500;
    at += len;
  }

  ctui_wm_apex_free(&apex);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static int once;
  if (!once) {
    ctui_log_init(0);
    once = 1;
  }

  if (size < 1) {
    return 0;
  }

  switch (data[0] % 4) {
  case 0:
    wiz(data + 1, size - 1);
    break;
  case 1:
    hidpp_reports(data + 1, size - 1);
    break;
  case 2:
    hidpp_bits(data + 1, size - 1);
    break;
  default:
    apex_reports(data + 1, size - 1);
  }

  return 0;
}
