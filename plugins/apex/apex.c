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

void ctui_wm_apex_px(CTUI_WM_APEX_BITS *bits, int x, int y, int on) {
  if (x < 0 || y < 0 || x >= CTUI_WM_APEX_W || y >= CTUI_WM_APEX_H) {
    return;
  }

  unsigned char bit = (unsigned char)(0x80 >> (x % 8));
  unsigned char *bytes = &bits->px[y * CTUI_WM_APEX_ROW + x / 8];

  *bytes = on ? (unsigned char)(*bytes | bit) : (unsigned char)(*bytes & ~bit);
}

int ctui_wm_apex_px_get(const CTUI_WM_APEX_BITS *bits, int x, int y) {
  if (x < 0 || y < 0 || x >= CTUI_WM_APEX_W || y >= CTUI_WM_APEX_H) {
    return 0;
  }

  return (bits->px[y * CTUI_WM_APEX_ROW + x / 8] >> (7 - x % 8)) & 1;
}

void ctui_wm_apex_fill(CTUI_WM_APEX_BITS *bits, int x, int y, int w, int h,
                       int on) {
  for (int j = y; j < y + h; j++) {
    for (int i = x; i < x + w; i++) {
      ctui_wm_apex_px(bits, i, j, on);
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

static void digit(CTUI_WM_APEX_BITS *bits, int x, int y, int digit_value) {
  for (int row = 0; row < 7; row++) {
    for (int col = 0; col < 5; col++) {
      if (DIGITS[digit_value][row] & (0x10 >> col)) {
        ctui_wm_apex_fill(bits, x + col * SCALE, y + row * SCALE, SCALE, SCALE,
                          1);
      }
    }
  }
}

void ctui_wm_apex_clock(CTUI_WM_APEX_BITS *bits, int hour, int minute) {
  memset(bits, 0, sizeof *bits);
  /* HH:MM: four digits, the colon one scaled pixel wide, a gap between */
  int w = 4 * DIGIT_W + 4 * GAP + SCALE;
  int x = (CTUI_WM_APEX_W - w) / 2;
  int y = (CTUI_WM_APEX_H - DIGIT_H) / 2;
  int digits[4] = {hour / 10 % 10, hour % 10, minute / 10 % 10, minute % 10};

  for (int i = 0; i < 4; i++) {
    digit(bits, x, y, digits[i]);
    x += DIGIT_W + GAP;

    if (i == 1) {
      ctui_wm_apex_fill(bits, x, y + 2 * SCALE, SCALE, SCALE, 1);
      ctui_wm_apex_fill(bits, x, y + 4 * SCALE, SCALE, SCALE, 1);
      x += SCALE + GAP;
    }
  }
}

void ctui_wm_apex_shift(int step, int *dx, int *dy) {
  static const signed char STEPS[9][2] = {{0, 0},   {1, 0},  {1, 1},
                                          {0, 1},   {-1, 1}, {-1, 0},
                                          {-1, -1}, {0, -1}, {1, -1}};
  int i = ((step % 9) + 9) % 9;

  *dx = STEPS[i][0];
  *dy = STEPS[i][1];
}

/* --- the reports --- */

void ctui_wm_apex_oled_report(const CTUI_WM_APEX_BITS *bits, int dx, int dy,
                              unsigned char out[CTUI_WM_APEX_OLED_REPORT]) {
  memset(out, 0, CTUI_WM_APEX_OLED_REPORT);
  out[0] = CTUI_WM_APEX_OLED_ID;
  CTUI_WM_APEX_BITS *moved = (CTUI_WM_APEX_BITS *)(out + 1);

  if (dx == 0 && dy == 0) {
    memcpy(moved->px, bits->px, CTUI_WM_APEX_FRAME);
    return;
  }

  for (int y = 0; y < CTUI_WM_APEX_H; y++) {
    for (int x = 0; x < CTUI_WM_APEX_W; x++) {
      if (ctui_wm_apex_px_get(bits, x, y)) {
        ctui_wm_apex_px(moved, x + dx, y + dy, 1);
      }
    }
  }
}

int ctui_wm_apex_rgb_report(const unsigned char *keys,
                            const unsigned char (*rgb)[3], int count,
                            unsigned char out[CTUI_WM_APEX_RGB_REPORT]) {
  memset(out, 0, CTUI_WM_APEX_RGB_REPORT);
  if (count > CTUI_WM_APEX_RGB_KEYS) {
    count = CTUI_WM_APEX_RGB_KEYS;
  }

  if (count < 0) {
    count = 0;
  }

  out[0] = 0; /* no report ids */
  out[1] = CTUI_WM_APEX_DIRECT;
  out[2] = (unsigned char)count;

  for (int i = 0; i < count; i++) {
    unsigned char *bytes = out + 3 + i * 4;
    bytes[0] = keys[i];
    memcpy(bytes + 1, rgb[i], 3);
  }

  return count;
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

static int hex(int ch) {
  return ch >= '0' && ch <= '9'   ? ch - '0'
         : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
         : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                  : -1;
}

int ctui_wm_apex_color(const char *text, unsigned char rgb[3]) {
  if (!text || text[0] != '#' || strlen(text) != 7) {
    return -1;
  }

  for (int i = 0; i < 3; i++) {
    int hi = hex(text[1 + 2 * i]);
    int lo = hex(text[2 + 2 * i]);

    if (hi < 0 || lo < 0) {
      return -1;
    }

    rgb[i] = (unsigned char)(hi << 4 | lo);
  }

  return 0;
}

int ctui_wm_apex_uevent(const char *text) {
  int ours = 0;
  int iface = -1;
  char want[64];

  snprintf(want, sizeof want, "HID_ID=0003:%08X:%08X", CTUI_WM_APEX_VENDOR,
           CTUI_WM_APEX_PRODUCT);
  for (const char *line = text; *line;) {
    const char *end = strchr(line, '\n');
    int len = end ? (int)(end - line) : (int)strlen(line);

    if (len == (int)strlen(want) && strncasecmp(line, want, (size_t)len) == 0) {
      ours = 1;
    }

    else if (strncmp(line, "HID_PHYS=", 9) == 0) {
      /* "usb-0000:0d:00.3-3/input1" */
      const char *in = NULL;
      for (const char *cur = line; cur + 6 <= line + len; cur++) {
        if (strncmp(cur, "/input", 6) == 0) {
          in = cur + 6;
        }
      }

      if (in && in < line + len && *in >= '0' && *in <= '9') {
        iface = atoi(in);
      }
    }

    line += len + (end != NULL);
  }

  return ours && iface >= 0 && iface < CTUI_WM_APEX_MAX_FDS ? iface : -1;
}

/* --- the store --- */

static int send_hidraw(CTUI_WM_APEX *apex, int feature,
                       const unsigned char *buf, size_t len) {
  int fd = apex->fds[1];
  if (fd < 0) {
    return -1;
  }

  if (feature) {
    return ioctl(fd, HIDIOCSFEATURE(len), buf) < 0 ? -1 : 0;
  }

  return write(fd, buf, len) == (ssize_t)len ? 0 : -1;
}

static long seconds(const CTUI_JSON *settings, const char *key, long dflt,
                    char *err, size_t cap, int *bad) {
  const CTUI_JSON *value = ctui_json_get(settings, key);
  if (!value) {
    return dflt * 1000;
  }

  int number = ctui_json_int(value, -1);
  if (number < 0 || number > 86400) {
    snprintf(err, cap, "keyboard: \"%s\" is seconds, 0-86400", key);
    *bad = 1;
  }

  return (long)number * 1000;
}

int ctui_wm_apex_init(CTUI_WM_APEX *apex, const CTUI_JSON *settings, char *err,
                      size_t cap) {
  *apex = (CTUI_WM_APEX){.epfd = -1,
                         .sysfs = "/sys/class/hidraw",
                         .send = send_hidraw,
                         .shown_minute = -1};
  for (int i = 0; i < CTUI_WM_APEX_MAX_FDS; i++) {
    apex->fds[i] = -1;
  }

  if (settings && settings->type != CTUI_JSON_OBJECT) {
    snprintf(err, cap, "keyboard: must be an object");
    return -1;
  }

  const char *show = ctui_json_str(ctui_json_get(settings, "show"), "clock");
  if (strcmp(show, "clock") == 0) {
    apex->show = CTUI_WM_APEX_SHOW_CLOCK;
  }

  else if (strcmp(show, "none") == 0) {
    apex->show = CTUI_WM_APEX_SHOW_NONE;
  }

  else {
    snprintf(err, cap, "keyboard: \"show\" is \"clock\" or \"none\"");
    return -1;
  }

  int bad = 0;
  apex->blank_ms =
      seconds(settings, "blank_after", CTUI_WM_APEX_BLANK_S, err, cap, &bad);
  apex->shift_ms =
      seconds(settings, "shift_every", CTUI_WM_APEX_SHIFT_S, err, cap, &bad);

  if (bad) {
    return -1;
  }

  const char *color = ctui_json_str(ctui_json_get(settings, "color"), "");
  if (*color) {
    if (ctui_wm_apex_color(color, apex->color) != 0) {
      snprintf(err, cap, "keyboard: \"color\" is \"#rrggbb\"");
      return -1;
    }

    apex->has_color = 1;
  }

  return 0;
}

static int present(const CTUI_WM_APEX *apex) { return apex->fds[1] >= 0; }

static void send_colors(CTUI_WM_APEX *apex) {
  if (!present(apex)) {
    return;
  }

  unsigned char out[CTUI_WM_APEX_OUT_REPORT > CTUI_WM_APEX_RGB_REPORT
                        ? CTUI_WM_APEX_OUT_REPORT
                        : CTUI_WM_APEX_RGB_REPORT];
  if (apex->has_color) {
    const unsigned char *keys;
    int count = ctui_wm_apex_keys(&keys);
    unsigned char rgb[CTUI_WM_APEX_RGB_KEYS][3];

    for (int i = 0; i < count; i++) {
      memcpy(rgb[i], apex->color, 3);
    }

    ctui_wm_apex_rgb_report(keys, (const unsigned char (*)[3])rgb, count, out);
    if (apex->send(apex, 1, out, CTUI_WM_APEX_RGB_REPORT) == 0) {
      apex->lit_rgb = 1;
    }

    else {
      ctui_logf(E_WRN, "[CTUI_WM:APEX] - colours: %s\n", strerror(errno));
    }
  }

  else if (apex->lit_rgb) {
    memset(out, 0, CTUI_WM_APEX_OUT_REPORT);
    out[1] = CTUI_WM_APEX_ONBOARD;
    apex->send(apex, 0, out, CTUI_WM_APEX_OUT_REPORT);
    apex->lit_rgb = 0;
  }
}

static int dark(const CTUI_WM_APEX *apex) {
  return apex->held_dark || apex->blanked ||
         apex->show == CTUI_WM_APEX_SHOW_NONE;
}

static struct tm local(const CTUI_WM_APEX *apex) {
  time_t when = apex->wall ? apex->wall() : time(NULL);
  struct tm tm = {0};

  localtime_r(&when, &tm);
  return tm;
}

void ctui_wm_apex_draw(CTUI_WM_APEX *apex, long now_ms) {
  if (!present(apex)) {
    return;
  }

  CTUI_WM_APEX_BITS bits = {0};
  int dx = 0;
  int dy = 0;

  if (!dark(apex)) {
    struct tm tm = local(apex);
    ctui_wm_apex_clock(&bits, tm.tm_hour, tm.tm_min);
    apex->shown_minute = tm.tm_hour * 60 + tm.tm_min;
    apex->minute_at = now_ms + (60 - tm.tm_sec) * 1000L;
    ctui_wm_apex_shift(apex->shift_n, &dx, &dy);
  }

  else {
    apex->shown_minute = -1;
  }

  unsigned char out[CTUI_WM_APEX_OLED_REPORT];
  ctui_wm_apex_oled_report(&bits, dx, dy, out);

  if (apex->send(apex, 1, out, sizeof out) != 0) {
    ctui_logf(E_DBG, "[CTUI_WM:APEX] - frame: %s\n", strerror(errno));
  }
}

static void wake(CTUI_WM_APEX *apex, long now_ms) {
  apex->blanked = 0;
  apex->last_key = now_ms;
  ctui_wm_apex_draw(apex, now_ms);
}

static void firmware(CTUI_WM_APEX *apex) {
  unsigned char out[CTUI_WM_APEX_OUT_REPORT] = {0, CTUI_WM_APEX_FIRMWARE};
  apex->send(apex, 0, out, sizeof out);
}

void ctui_wm_apex_attach(CTUI_WM_APEX *apex, long now_ms) {
  apex->last_key = now_ms;
  apex->blanked = 0;
  apex->shift_at = now_ms + apex->shift_ms;
  firmware(apex);
  send_colors(apex);
  ctui_wm_apex_draw(apex, now_ms);
}

void ctui_wm_apex_input(CTUI_WM_APEX *apex, int iface,
                        const unsigned char *report, int len, long now_ms) {
  if (iface == 1) {
    /* the answers on the command node: the firmware's is its text */
    if (len > 0 && report[0] >= '0' && report[0] <= '9' && !apex->firmware[0]) {
      snprintf(apex->firmware, sizeof apex->firmware, "%.*s",
               len > 31 ? 31 : len, (const char *)report);
      ctui_logf(E_INF, "[CTUI_WM:APEX] - Apex Pro, firmware %s\n",
                apex->firmware);
    }

    return;
  }

  if (iface == 4) {
    /* undecoded: each new kind (its first four bytes) logged once */
    unsigned char kind[4] = {0};
    memcpy(kind, report, len < 4 ? (size_t)len : 4);

    for (int i = 0; i < apex->event_n; i++) {
      if (memcmp(apex->event_kinds[i], kind, 4) == 0) {
        return;
      }
    }

    if (apex->event_n < CTUI_WM_APEX_EVENTS) {
      memcpy(apex->event_kinds[apex->event_n++], kind, 4);
      char hexs[3 * 16 + 1] = "";

      for (int i = 0; i < len && i < 16; i++) {
        snprintf(hexs + 3 * i, 4, "%02x ", report[i]);
      }

      ctui_logf(E_INF, "[CTUI_WM:APEX] - event (iface 4): %s\n", hexs);
    }

    return;
  }

  /* a key or the roller: only when, never what */
  apex->last_key = now_ms;
  if (apex->blanked && !apex->held_dark) {
    wake(apex, now_ms);
  }
}

int ctui_wm_apex_command(CTUI_WM_APEX *apex, const CTUI_JSON *msg,
                         long now_ms) {
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");
  if (strcmp(action, "blank") == 0) {
    apex->held_dark = 1;
  }

  else if (strcmp(action, "wake") == 0) {
    apex->held_dark = 0;
    apex->blanked = 0;
    apex->last_key = now_ms;
  }

  else if (strcmp(action, "show") == 0) {
    const char *what = ctui_json_str(ctui_json_get(msg, "what"), "");
    if (strcmp(what, "clock") == 0) {
      apex->show = CTUI_WM_APEX_SHOW_CLOCK;
    }

    else if (strcmp(what, "none") == 0) {
      apex->show = CTUI_WM_APEX_SHOW_NONE;
    }

    else {
      return 0;
    }
  }

  else if (strcmp(action, "color") == 0) {
    const char *value = ctui_json_str(ctui_json_get(msg, "value"), "");
    if (!*value) {
      apex->has_color = 0;
    }

    else if (ctui_wm_apex_color(value, apex->color) == 0) {
      apex->has_color = 1;
    }

    else {
      return 0;
    }

    send_colors(apex);
    return 1;
  }

  else {
    return 0;
  }

  ctui_wm_apex_draw(apex, now_ms);
  return 1;
}

/* --- the board --- */

static void close_all(CTUI_WM_APEX *apex) {
  for (int i = 0; i < CTUI_WM_APEX_MAX_FDS; i++) {
    if (apex->fds[i] >= 0) {
      if (apex->epfd >= 0) {
        epoll_ctl(apex->epfd, EPOLL_CTL_DEL, apex->fds[i], NULL);
      }

      close(apex->fds[i]);
      apex->fds[i] = -1;
    }
  }

  apex->firmware[0] = '\0';
  apex->lit_rgb = 0;
}

void ctui_wm_apex_free(CTUI_WM_APEX *apex) {
  if (present(apex)) {
    CTUI_WM_APEX_BITS bits = {0};
    unsigned char out[CTUI_WM_APEX_OLED_REPORT];

    ctui_wm_apex_oled_report(&bits, 0, 0, out);
    apex->send(apex, 1, out, sizeof out);
    apex->has_color = 0;
    send_colors(apex); /* the board's own lighting, if we'd taken it */
  }

  close_all(apex);
  if (apex->epfd >= 0) {
    close(apex->epfd);
    apex->epfd = -1;
  }
}

static void rescan(CTUI_WM_APEX *apex, long now_ms) {
  apex->rescan_at = now_ms + CTUI_WM_APEX_RESCAN_MS;
  if (present(apex)) {
    return;
  }

  DIR *dir = opendir(apex->sysfs);
  if (!dir) {
    return;
  }

  char nodes[CTUI_WM_APEX_MAX_FDS][64] = {{0}};
  struct dirent *entry;

  while ((entry = readdir(dir))) {
    if (strncmp(entry->d_name, "hidraw", 6) != 0) {
      continue;
    }

    char path[512];
    char text[2048];
    snprintf(path, sizeof path, "%s/%s/device/uevent", apex->sysfs,
             entry->d_name);
    FILE *file = fopen(path, "r");

    if (!file) {
      continue;
    }

    size_t got = fread(text, 1, sizeof text - 1, file);
    fclose(file);
    text[got] = '\0';
    int iface = ctui_wm_apex_uevent(text);

    if (iface >= 0) {
      snprintf(nodes[iface], sizeof nodes[iface], "/dev/%.50s", entry->d_name);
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

    apex->fds[i] = fd;
    struct epoll_event event = {.events = EPOLLIN, .data.u32 = (uint32_t)i};

    epoll_ctl(apex->epfd, EPOLL_CTL_ADD, fd, &event);
  }

  if (present(apex)) {
    ctui_logf(E_DBG, "[CTUI_WM:APEX] - the board on %s\n", nodes[1]);
    ctui_wm_apex_attach(apex, now_ms);
  }
}

int ctui_wm_apex_open(CTUI_WM_APEX *apex, long now_ms) {
  apex->epfd = epoll_create1(EPOLL_CLOEXEC);
  if (apex->epfd < 0) {
    return -1;
  }

  rescan(apex, now_ms);
  return 0;
}

int ctui_wm_apex_prepare(CTUI_WM_APEX *apex, struct pollfd *poll_fds) {
  if (apex->epfd < 0) {
    return 0;
  }

  *poll_fds = (struct pollfd){.fd = apex->epfd, .events = POLLIN};
  return 1;
}

static void read_node(CTUI_WM_APEX *apex, int iface, long now_ms) {
  unsigned char report[64];
  for (;;) {
    ssize_t got = read(apex->fds[iface], report, sizeof report);
    if (got > 0) {
      ctui_wm_apex_input(apex, iface, report, (int)got, now_ms);
      continue;
    }

    if (got < 0 && (errno == EAGAIN || errno == EINTR)) {
      return;
    }

    ctui_logf(E_INF, "[CTUI_WM:APEX] - the board is gone\n");
    close_all(apex); /* unplugged: the rescan finds it again */
    return;
  }
}

void ctui_wm_apex_dispatch(CTUI_WM_APEX *apex, const struct pollfd *poll_fds,
                           long now_ms) {
  if (!(poll_fds->revents & POLLIN)) {
    return;
  }

  struct epoll_event evs[CTUI_WM_APEX_MAX_FDS];
  int count = epoll_wait(apex->epfd, evs, CTUI_WM_APEX_MAX_FDS, 0);

  for (int i = 0; i < count; i++) {
    int iface = (int)evs[i].data.u32;
    if (iface < CTUI_WM_APEX_MAX_FDS && apex->fds[iface] >= 0) {
      read_node(apex, iface, now_ms);
    }
  }
}

static long sooner(long a, long b) {
  return a < 0 || (b >= 0 && b < a) ? b : a;
}

long ctui_wm_apex_next_ms(const CTUI_WM_APEX *apex, long now_ms) {
  long at = apex->epfd >= 0 && !present(apex) ? apex->rescan_at : -1;
  if (present(apex)) {
    if (!dark(apex)) {
      at = sooner(at, apex->minute_at);
      if (apex->shift_ms) {
        at = sooner(at, apex->shift_at);
      }
    }

    if (apex->blank_ms && !apex->blanked && !apex->held_dark) {
      at = sooner(at, apex->last_key + apex->blank_ms);
    }
  }

  return at < 0 ? -1 : at > now_ms ? at - now_ms : 0;
}

void ctui_wm_apex_tick(CTUI_WM_APEX *apex, long now_ms) {
  if (!present(apex)) {
    if (apex->epfd >= 0 && now_ms >= apex->rescan_at) {
      rescan(apex, now_ms);
    }

    return;
  }

  int redraw = 0;
  if (apex->blank_ms && !apex->blanked &&
      now_ms - apex->last_key >= apex->blank_ms) {
    apex->blanked = 1;
    redraw = 1;
  }

  if (!dark(apex)) {
    if (apex->shift_ms && now_ms >= apex->shift_at) {
      apex->shift_n++;
      apex->shift_at = now_ms + apex->shift_ms;
      redraw = 1; /* a resend too, if the board took the OLED back */
    }

    if (now_ms >= apex->minute_at) {
      redraw = 1;
    }
  }

  if (redraw) {
    ctui_wm_apex_draw(apex, now_ms);
  }
}
