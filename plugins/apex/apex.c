/* strcasecmp(), localtime_r() and the epoll/dirent/ioctl bits are
 * POSIX/Linux, not C11 */
#define _DEFAULT_SOURCE

#include "apex.h"

#include "ctui.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/hidraw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* --- the picture --- */

void ctui_wm_apex_px(CTUI_WM_APEX_BITS *b, int x, int y, int on) {
  if (x < 0 || y < 0 || x >= CTUI_WM_APEX_W || y >= CTUI_WM_APEX_H) {
    return;
  }
  unsigned char bit = (unsigned char)(0x80 >> (x % 8));
  unsigned char *p = &b->px[y * CTUI_WM_APEX_ROW + x / 8];
  *p = on ? (unsigned char)(*p | bit) : (unsigned char)(*p & ~bit);
}

int ctui_wm_apex_px_get(const CTUI_WM_APEX_BITS *b, int x, int y) {
  if (x < 0 || y < 0 || x >= CTUI_WM_APEX_W || y >= CTUI_WM_APEX_H) {
    return 0;
  }
  return (b->px[y * CTUI_WM_APEX_ROW + x / 8] >> (7 - x % 8)) & 1;
}

void ctui_wm_apex_fill(CTUI_WM_APEX_BITS *b, int x, int y, int w, int h,
                       int on) {
  for (int j = y; j < y + h; j++) {
    for (int i = x; i < x + w; i++) {
      ctui_wm_apex_px(b, i, j, on);
    }
  }
}

/* 5x7 digits, a row a byte (the low five bits, the leftmost the highest) */
static const unsigned char DIGITS[10][7] = {
    {0x0e, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0e},
    {0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e},
    {0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f},
    {0x1f, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0e},
    {0x02, 0x06, 0x0a, 0x12, 0x1f, 0x02, 0x02},
    {0x1f, 0x10, 0x1e, 0x01, 0x01, 0x11, 0x0e},
    {0x06, 0x08, 0x10, 0x1e, 0x11, 0x11, 0x0e},
    {0x1f, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    {0x0e, 0x11, 0x11, 0x0e, 0x11, 0x11, 0x0e},
    {0x0e, 0x11, 0x11, 0x0f, 0x01, 0x02, 0x0c},
};

enum { SCALE = 4, DIGIT_W = 5 * SCALE, DIGIT_H = 7 * SCALE, GAP = SCALE };

static void digit(CTUI_WM_APEX_BITS *b, int x, int y, int d) {
  for (int row = 0; row < 7; row++) {
    for (int col = 0; col < 5; col++) {
      if (DIGITS[d][row] & (0x10 >> col)) {
        ctui_wm_apex_fill(b, x + col * SCALE, y + row * SCALE, SCALE, SCALE, 1);
      }
    }
  }
}

void ctui_wm_apex_clock(CTUI_WM_APEX_BITS *b, int hour, int minute) {
  memset(b, 0, sizeof *b);
  /* HH:MM: four digits, the colon one scaled pixel wide, a gap between */
  int w = 4 * DIGIT_W + 4 * GAP + SCALE;
  int x = (CTUI_WM_APEX_W - w) / 2, y = (CTUI_WM_APEX_H - DIGIT_H) / 2;
  int d[4] = {hour / 10 % 10, hour % 10, minute / 10 % 10, minute % 10};
  for (int i = 0; i < 4; i++) {
    digit(b, x, y, d[i]);
    x += DIGIT_W + GAP;
    if (i == 1) {
      ctui_wm_apex_fill(b, x, y + 2 * SCALE, SCALE, SCALE, 1);
      ctui_wm_apex_fill(b, x, y + 4 * SCALE, SCALE, SCALE, 1);
      x += SCALE + GAP;
    }
  }
}

void ctui_wm_apex_shift(int n, int *dx, int *dy) {
  static const signed char STEPS[9][2] = {{0, 0},   {1, 0},  {1, 1},
                                          {0, 1},   {-1, 1}, {-1, 0},
                                          {-1, -1}, {0, -1}, {1, -1}};
  int i = ((n % 9) + 9) % 9;
  *dx = STEPS[i][0];
  *dy = STEPS[i][1];
}

/* --- the reports --- */

void ctui_wm_apex_oled_report(const CTUI_WM_APEX_BITS *b, int dx, int dy,
                              unsigned char out[CTUI_WM_APEX_OLED_REPORT]) {
  memset(out, 0, CTUI_WM_APEX_OLED_REPORT);
  out[0] = CTUI_WM_APEX_OLED_ID;
  CTUI_WM_APEX_BITS *moved = (CTUI_WM_APEX_BITS *)(out + 1);
  if (dx == 0 && dy == 0) {
    memcpy(moved->px, b->px, CTUI_WM_APEX_FRAME);
    return;
  }
  for (int y = 0; y < CTUI_WM_APEX_H; y++) {
    for (int x = 0; x < CTUI_WM_APEX_W; x++) {
      if (ctui_wm_apex_px_get(b, x, y)) {
        ctui_wm_apex_px(moved, x + dx, y + dy, 1);
      }
    }
  }
}

int ctui_wm_apex_rgb_report(const unsigned char *keys,
                            const unsigned char (*rgb)[3], int n,
                            unsigned char out[CTUI_WM_APEX_RGB_REPORT]) {
  memset(out, 0, CTUI_WM_APEX_RGB_REPORT);
  if (n > CTUI_WM_APEX_RGB_KEYS) {
    n = CTUI_WM_APEX_RGB_KEYS;
  }
  if (n < 0) {
    n = 0;
  }
  out[0] = 0; /* no report ids */
  out[1] = CTUI_WM_APEX_DIRECT;
  out[2] = (unsigned char)n;
  for (int i = 0; i < n; i++) {
    unsigned char *p = out + 3 + i * 4;
    p[0] = keys[i];
    memcpy(p + 1, rgb[i], 3);
  }
  return n;
}

/* OpenRGB's SteelSeriesApexController keys[]: HID usages, 0xf0 and 0xfb
 * the board's own (Fn? the logo?) */
static const unsigned char KEYS[] = {
    0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b,
    0x1c, 0x1d, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27,
    0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f, 0x30, 0x32, 0x33, 0x34,
    0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f, 0x40,
    0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c,
    0x4d, 0x4e, 0x4f, 0x50, 0x51, 0x52, 0x64, 0xe0, 0xe1, 0xe2, 0xe3, 0xe4,
    0xe5, 0xe6, 0xe7, 0xf0, 0x31, 0x87, 0x88, 0x89, 0x8a, 0x8b, 0x53, 0x54,
    0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f, 0x60,
    0x61, 0x62, 0x63, 0xfb,
};

int ctui_wm_apex_keys(const unsigned char **keys) {
  *keys = KEYS;
  return (int)sizeof KEYS;
}

static int hex(int c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}

int ctui_wm_apex_color(const char *s, unsigned char rgb[3]) {
  if (!s || s[0] != '#' || strlen(s) != 7) {
    return -1;
  }
  for (int i = 0; i < 3; i++) {
    int hi = hex(s[1 + 2 * i]), lo = hex(s[2 + 2 * i]);
    if (hi < 0 || lo < 0) {
      return -1;
    }
    rgb[i] = (unsigned char)(hi << 4 | lo);
  }
  return 0;
}

int ctui_wm_apex_uevent(const char *text) {
  int ours = 0, iface = -1;
  char want[64];
  snprintf(want, sizeof want, "HID_ID=0003:%08X:%08X", CTUI_WM_APEX_VENDOR,
           CTUI_WM_APEX_PRODUCT);
  for (const char *l = text; *l;) {
    const char *e = strchr(l, '\n');
    int len = e ? (int)(e - l) : (int)strlen(l);
    if (len == (int)strlen(want) && strncasecmp(l, want, (size_t)len) == 0) {
      ours = 1;
    } else if (strncmp(l, "HID_PHYS=", 9) == 0) {
      /* "usb-0000:0d:00.3-3/input1" */
      const char *in = NULL;
      for (const char *p = l; p + 6 <= l + len; p++) {
        if (strncmp(p, "/input", 6) == 0) {
          in = p + 6;
        }
      }
      if (in && in < l + len && *in >= '0' && *in <= '9') {
        iface = atoi(in);
      }
    }
    l += len + (e != NULL);
  }
  return ours && iface >= 0 && iface < CTUI_WM_APEX_MAX_FDS ? iface : -1;
}

/* --- the store --- */

static int send_hidraw(CTUI_WM_APEX *k, int feature, const unsigned char *buf,
                       size_t n) {
  int fd = k->fds[1];
  if (fd < 0) {
    return -1;
  }
  if (feature) {
    return ioctl(fd, HIDIOCSFEATURE(n), buf) < 0 ? -1 : 0;
  }
  return write(fd, buf, n) == (ssize_t)n ? 0 : -1;
}

static long seconds(const CTUI_WM_JSON *settings, const char *key, long dflt,
                    char *err, size_t cap, int *bad) {
  const CTUI_WM_JSON *v = ctui_wm_json_get(settings, key);
  if (!v) {
    return dflt * 1000;
  }
  int s = ctui_wm_json_int(v, -1);
  if (s < 0 || s > 86400) {
    snprintf(err, cap, "keyboard: \"%s\" is seconds, 0-86400", key);
    *bad = 1;
  }
  return (long)s * 1000;
}

int ctui_wm_apex_init(CTUI_WM_APEX *k, const CTUI_WM_JSON *settings, char *err,
                      size_t cap) {
  *k = (CTUI_WM_APEX){.epfd = -1,
                      .sysfs = "/sys/class/hidraw",
                      .send = send_hidraw,
                      .shown_minute = -1};
  for (int i = 0; i < CTUI_WM_APEX_MAX_FDS; i++) {
    k->fds[i] = -1;
  }
  if (settings && settings->type != CTUI_WM_JSON_OBJECT) {
    snprintf(err, cap, "keyboard: must be an object");
    return -1;
  }
  const char *show =
      ctui_wm_json_str(ctui_wm_json_get(settings, "show"), "clock");
  if (strcmp(show, "clock") == 0) {
    k->show = CTUI_WM_APEX_SHOW_CLOCK;
  } else if (strcmp(show, "none") == 0) {
    k->show = CTUI_WM_APEX_SHOW_NONE;
  } else {
    snprintf(err, cap, "keyboard: \"show\" is \"clock\" or \"none\"");
    return -1;
  }
  int bad = 0;
  k->blank_ms =
      seconds(settings, "blank_after", CTUI_WM_APEX_BLANK_S, err, cap, &bad);
  k->shift_ms =
      seconds(settings, "shift_every", CTUI_WM_APEX_SHIFT_S, err, cap, &bad);
  if (bad) {
    return -1;
  }
  const char *color = ctui_wm_json_str(ctui_wm_json_get(settings, "color"), "");
  if (*color) {
    if (ctui_wm_apex_color(color, k->color) != 0) {
      snprintf(err, cap, "keyboard: \"color\" is \"#rrggbb\"");
      return -1;
    }
    k->has_color = 1;
  }
  return 0;
}

static int present(const CTUI_WM_APEX *k) { return k->fds[1] >= 0; }

static void send_colors(CTUI_WM_APEX *k) {
  if (!present(k)) {
    return;
  }
  unsigned char out[CTUI_WM_APEX_OUT_REPORT > CTUI_WM_APEX_RGB_REPORT
                        ? CTUI_WM_APEX_OUT_REPORT
                        : CTUI_WM_APEX_RGB_REPORT];
  if (k->has_color) {
    const unsigned char *keys;
    int n = ctui_wm_apex_keys(&keys);
    unsigned char rgb[CTUI_WM_APEX_RGB_KEYS][3];
    for (int i = 0; i < n; i++) {
      memcpy(rgb[i], k->color, 3);
    }
    ctui_wm_apex_rgb_report(keys, (const unsigned char (*)[3])rgb, n, out);
    if (k->send(k, 1, out, CTUI_WM_APEX_RGB_REPORT) == 0) {
      k->lit_rgb = 1;
    } else {
      ctui_logf(E_WRN, "[CTUI_WM:APEX] - colours: %s\n", strerror(errno));
    }
  } else if (k->lit_rgb) {
    memset(out, 0, CTUI_WM_APEX_OUT_REPORT);
    out[1] = CTUI_WM_APEX_ONBOARD;
    k->send(k, 0, out, CTUI_WM_APEX_OUT_REPORT);
    k->lit_rgb = 0;
  }
}

static int dark(const CTUI_WM_APEX *k) {
  return k->held_dark || k->blanked || k->show == CTUI_WM_APEX_SHOW_NONE;
}

static struct tm local(const CTUI_WM_APEX *k) {
  time_t t = k->wall ? k->wall() : time(NULL);
  struct tm tm = {0};
  localtime_r(&t, &tm);
  return tm;
}

void ctui_wm_apex_draw(CTUI_WM_APEX *k, long now_ms) {
  if (!present(k)) {
    return;
  }
  CTUI_WM_APEX_BITS b = {0};
  int dx = 0, dy = 0;
  if (!dark(k)) {
    struct tm tm = local(k);
    ctui_wm_apex_clock(&b, tm.tm_hour, tm.tm_min);
    k->shown_minute = tm.tm_hour * 60 + tm.tm_min;
    k->minute_at = now_ms + (60 - tm.tm_sec) * 1000L;
    ctui_wm_apex_shift(k->shift_n, &dx, &dy);
  } else {
    k->shown_minute = -1;
  }
  unsigned char out[CTUI_WM_APEX_OLED_REPORT];
  ctui_wm_apex_oled_report(&b, dx, dy, out);
  if (k->send(k, 1, out, sizeof out) != 0) {
    ctui_logf(E_DBG, "[CTUI_WM:APEX] - frame: %s\n", strerror(errno));
  }
}

static void wake(CTUI_WM_APEX *k, long now_ms) {
  k->blanked = 0;
  k->last_key = now_ms;
  ctui_wm_apex_draw(k, now_ms);
}

static void firmware(CTUI_WM_APEX *k) {
  unsigned char out[CTUI_WM_APEX_OUT_REPORT] = {0, CTUI_WM_APEX_FIRMWARE};
  k->send(k, 0, out, sizeof out);
}

void ctui_wm_apex_attach(CTUI_WM_APEX *k, long now_ms) {
  k->last_key = now_ms;
  k->blanked = 0;
  k->shift_at = now_ms + k->shift_ms;
  firmware(k);
  send_colors(k);
  ctui_wm_apex_draw(k, now_ms);
}

void ctui_wm_apex_input(CTUI_WM_APEX *k, int iface, const unsigned char *r,
                        int n, long now_ms) {
  if (iface == 1) {
    /* the answers on the command node: the firmware's is its text */
    if (n > 0 && r[0] >= '0' && r[0] <= '9' && !k->firmware[0]) {
      snprintf(k->firmware, sizeof k->firmware, "%.*s", n > 31 ? 31 : n,
               (const char *)r);
      ctui_logf(E_INF, "[CTUI_WM:APEX] - Apex Pro, firmware %s\n", k->firmware);
    }
    return;
  }
  if (iface == 4) {
    /* undecoded: each new kind (its first four bytes) logged once */
    unsigned char kind[4] = {0};
    memcpy(kind, r, n < 4 ? (size_t)n : 4);
    for (int i = 0; i < k->event_n; i++) {
      if (memcmp(k->event_kinds[i], kind, 4) == 0) {
        return;
      }
    }
    if (k->event_n < CTUI_WM_APEX_EVENTS) {
      memcpy(k->event_kinds[k->event_n++], kind, 4);
      char hexs[3 * 16 + 1] = "";
      for (int i = 0; i < n && i < 16; i++) {
        snprintf(hexs + 3 * i, 4, "%02x ", r[i]);
      }
      ctui_logf(E_INF, "[CTUI_WM:APEX] - event (iface 4): %s\n", hexs);
    }
    return;
  }
  /* a key or the roller: only when, never what */
  k->last_key = now_ms;
  if (k->blanked && !k->held_dark) {
    wake(k, now_ms);
  }
}

int ctui_wm_apex_command(CTUI_WM_APEX *k, const CTUI_WM_JSON *msg,
                         long now_ms) {
  const char *action = ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "");
  if (strcmp(action, "blank") == 0) {
    k->held_dark = 1;
  } else if (strcmp(action, "wake") == 0) {
    k->held_dark = 0;
    k->blanked = 0;
    k->last_key = now_ms;
  } else if (strcmp(action, "show") == 0) {
    const char *what = ctui_wm_json_str(ctui_wm_json_get(msg, "what"), "");
    if (strcmp(what, "clock") == 0) {
      k->show = CTUI_WM_APEX_SHOW_CLOCK;
    } else if (strcmp(what, "none") == 0) {
      k->show = CTUI_WM_APEX_SHOW_NONE;
    } else {
      return 0;
    }
  } else if (strcmp(action, "color") == 0) {
    const char *v = ctui_wm_json_str(ctui_wm_json_get(msg, "value"), "");
    if (!*v) {
      k->has_color = 0;
    } else if (ctui_wm_apex_color(v, k->color) == 0) {
      k->has_color = 1;
    } else {
      return 0;
    }
    send_colors(k);
    return 1;
  } else {
    return 0;
  }
  ctui_wm_apex_draw(k, now_ms);
  return 1;
}

/* --- the board --- */

static void close_all(CTUI_WM_APEX *k) {
  for (int i = 0; i < CTUI_WM_APEX_MAX_FDS; i++) {
    if (k->fds[i] >= 0) {
      if (k->epfd >= 0) {
        epoll_ctl(k->epfd, EPOLL_CTL_DEL, k->fds[i], NULL);
      }
      close(k->fds[i]);
      k->fds[i] = -1;
    }
  }
  k->firmware[0] = '\0';
  k->lit_rgb = 0;
}

void ctui_wm_apex_free(CTUI_WM_APEX *k) {
  if (present(k)) {
    CTUI_WM_APEX_BITS b = {0};
    unsigned char out[CTUI_WM_APEX_OLED_REPORT];
    ctui_wm_apex_oled_report(&b, 0, 0, out);
    k->send(k, 1, out, sizeof out);
    k->has_color = 0;
    send_colors(k); /* the board's own lighting, if we'd taken it */
  }
  close_all(k);
  if (k->epfd >= 0) {
    close(k->epfd);
    k->epfd = -1;
  }
}

static void rescan(CTUI_WM_APEX *k, long now_ms) {
  k->rescan_at = now_ms + CTUI_WM_APEX_RESCAN_MS;
  if (present(k)) {
    return;
  }
  DIR *dir = opendir(k->sysfs);
  if (!dir) {
    return;
  }
  char nodes[CTUI_WM_APEX_MAX_FDS][64] = {{0}};
  struct dirent *e;
  while ((e = readdir(dir))) {
    if (strncmp(e->d_name, "hidraw", 6) != 0) {
      continue;
    }
    char path[512], text[2048];
    snprintf(path, sizeof path, "%s/%s/device/uevent", k->sysfs, e->d_name);
    FILE *f = fopen(path, "r");
    if (!f) {
      continue;
    }
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = '\0';
    int iface = ctui_wm_apex_uevent(text);
    if (iface >= 0) {
      snprintf(nodes[iface], sizeof nodes[iface], "/dev/%.50s", e->d_name);
    }
  }
  closedir(dir);
  if (!nodes[1][0]) {
    return;
  }
  for (int i = 0; i < CTUI_WM_APEX_MAX_FDS; i++) {
    if (!nodes[i][0]) {
      continue;
    }
    int fd =
        open(nodes[i], (i == 1 ? O_RDWR : O_RDONLY) | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
      ctui_logf(E_WRN, "[CTUI_WM:APEX] - %s: %s\n", nodes[i], strerror(errno));
      continue;
    }
    k->fds[i] = fd;
    struct epoll_event ev = {.events = EPOLLIN, .data.u32 = (uint32_t)i};
    epoll_ctl(k->epfd, EPOLL_CTL_ADD, fd, &ev);
  }
  if (present(k)) {
    ctui_logf(E_DBG, "[CTUI_WM:APEX] - the board on %s\n", nodes[1]);
    ctui_wm_apex_attach(k, now_ms);
  }
}

int ctui_wm_apex_open(CTUI_WM_APEX *k, long now_ms) {
  k->epfd = epoll_create1(EPOLL_CLOEXEC);
  if (k->epfd < 0) {
    return -1;
  }
  rescan(k, now_ms);
  return 0;
}

int ctui_wm_apex_prepare(CTUI_WM_APEX *k, struct pollfd *pfd) {
  if (k->epfd < 0) {
    return 0;
  }
  *pfd = (struct pollfd){.fd = k->epfd, .events = POLLIN};
  return 1;
}

static void read_node(CTUI_WM_APEX *k, int iface, long now_ms) {
  unsigned char r[64];
  for (;;) {
    ssize_t n = read(k->fds[iface], r, sizeof r);
    if (n > 0) {
      ctui_wm_apex_input(k, iface, r, (int)n, now_ms);
      continue;
    }
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
      return;
    }
    ctui_logf(E_INF, "[CTUI_WM:APEX] - the board is gone\n");
    close_all(k); /* unplugged: the rescan finds it again */
    return;
  }
}

void ctui_wm_apex_dispatch(CTUI_WM_APEX *k, const struct pollfd *pfd,
                           long now_ms) {
  if (!(pfd->revents & POLLIN)) {
    return;
  }
  struct epoll_event evs[CTUI_WM_APEX_MAX_FDS];
  int n = epoll_wait(k->epfd, evs, CTUI_WM_APEX_MAX_FDS, 0);
  for (int i = 0; i < n; i++) {
    int iface = (int)evs[i].data.u32;
    if (iface < CTUI_WM_APEX_MAX_FDS && k->fds[iface] >= 0) {
      read_node(k, iface, now_ms);
    }
  }
}

static long sooner(long a, long b) {
  return a < 0 || (b >= 0 && b < a) ? b : a;
}

long ctui_wm_apex_next_ms(const CTUI_WM_APEX *k, long now_ms) {
  long at = k->epfd >= 0 && !present(k) ? k->rescan_at : -1;
  if (present(k)) {
    if (!dark(k)) {
      at = sooner(at, k->minute_at);
      if (k->shift_ms) {
        at = sooner(at, k->shift_at);
      }
    }
    if (k->blank_ms && !k->blanked && !k->held_dark) {
      at = sooner(at, k->last_key + k->blank_ms);
    }
  }
  return at < 0 ? -1 : at > now_ms ? at - now_ms : 0;
}

void ctui_wm_apex_tick(CTUI_WM_APEX *k, long now_ms) {
  if (!present(k)) {
    if (k->epfd >= 0 && now_ms >= k->rescan_at) {
      rescan(k, now_ms);
    }
    return;
  }
  int redraw = 0;
  if (k->blank_ms && !k->blanked && now_ms - k->last_key >= k->blank_ms) {
    k->blanked = 1;
    redraw = 1;
  }
  if (!dark(k)) {
    if (k->shift_ms && now_ms >= k->shift_at) {
      k->shift_n++;
      k->shift_at = now_ms + k->shift_ms;
      redraw = 1; /* a resend too, if the board took the OLED back */
    }
    if (now_ms >= k->minute_at) {
      redraw = 1;
    }
  }
  if (redraw) {
    ctui_wm_apex_draw(k, now_ms);
  }
}
