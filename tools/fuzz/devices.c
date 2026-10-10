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

static int apex_send(CTUI_WM_APEX *k, int feature, const unsigned char *buf,
                     size_t n) {
  (void)k, (void)feature, (void)buf, (void)n;
  return 0;
}

static time_t apex_wall(void) { return 45290; }

static void wiz(const uint8_t *data, size_t size) {
  char err[256] = "";
  CTUI_JSON *s = ctui_json_parse(
      "{\"hosts\":[\"192.168.3.20\"],\"names\":{\"a8bb50aabbcc\":\"Desk\","
      "\"192.168.3.21\":\"Shelf\"}}",
      err, sizeof err);
  CTUI_WM_WIZ w;
  if (ctui_wm_wiz_init(&w, s, err, sizeof err) == 0) {
    char *part[2];
    fuzz_split(data, size, part, 2);
    /* the same text from a known host, an unknown one and the input's */
    ctui_wm_wiz_reply(&w, "192.168.3.20", part[1]);
    ctui_wm_wiz_reply(&w, "192.168.3.9", part[1]);
    ctui_wm_wiz_reply(&w, part[0], part[1]);
    CTUI_BUF b = {0};
    int n = 0;
    ctui_wm_wiz_displays(&w, &b, &n);
    FUZZ_CHECK(!b.s || fuzz_utf8_ok(b.s, strlen(b.s)), "displays: UTF-8");
    free(b.s);
    fuzz_free(part, 2);
    ctui_wm_wiz_free(&w);
  }
  ctui_json_free(s);
}

static void hidpp_reports(const uint8_t *data, size_t size) {
  char err[256] = "";
  CTUI_JSON *s = ctui_json_parse(
      "{\"state\":\"/nonexistent/mouse.json\",\"presets\":[800,1625]}", err,
      sizeof err);
  CTUI_WM_HIDPP h;
  if (ctui_wm_hidpp_init(&h, s, err, sizeof err) == 0) {
    /* the requests it writes go nowhere */
    int fd = open("/dev/null", O_WRONLY | O_CLOEXEC);
    long now = 1000;
    CTUI_WM_HIDPP_DEV *d =
        ctui_wm_hidpp_add(&h, fd, 1, "54-71-1b-10", "Logitech PRO X 2", now);
    /* the input as reports of 7 or 20 bytes (short, long), each one's
     * length its first byte's low bit */
    for (size_t at = 0; d && at < size;) {
      size_t n = (data[at] & 1) ? 20 : 7;
      if (n > size - at) {
        n = size - at;
      }
      ctui_wm_hidpp_input(&h, d, data + at, (int)n, now);
      now += 10;
      at += n;
    }
    CTUI_BUF b = {0};
    int n = 0;
    ctui_wm_hidpp_extras(&h, &b, &n);
    FUZZ_CHECK(!b.s || fuzz_utf8_ok(b.s, strlen(b.s)), "extras: UTF-8");
    free(b.s);
    ctui_wm_hidpp_free(&h);
  }
  ctui_json_free(s);
}

static void hidpp_bits(const uint8_t *data, size_t size) {
  CTUI_WM_HIDPP_RANGE r[16];
  int n = ctui_wm_hidpp_dpi_ranges(data, (int)size, r, 16);
  FUZZ_CHECK(n >= 0 && n <= 16, "dpi ranges: %d of 16", n);
  for (int i = 0; i < n; i++) {
    FUZZ_CHECK(r[i].from <= r[i].to, "dpi range %d: %d > %d", i, r[i].from,
               r[i].to);
  }
  char *text = fuzz_str(data, size);
  int index = -1;
  char serial[32], name[64];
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
  CTUI_WM_APEX k;
  ctui_wm_apex_init(&k, NULL, err, sizeof err);
  k.send = apex_send;
  k.wall = apex_wall;
  long now = 1000;
  ctui_wm_apex_attach(&k, now);
  /* reports of 64 bytes, each one's node its first byte */
  for (size_t at = 0; at < size;) {
    int iface = data[at] % 5;
    at++;
    size_t n = size - at < 64 ? size - at : 64;
    ctui_wm_apex_input(&k, iface, data + at, (int)n, now);
    ctui_wm_apex_draw(&k, now);
    now += 500;
    at += n;
  }
  ctui_wm_apex_free(&k);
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
