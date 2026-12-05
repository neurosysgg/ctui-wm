/* the onboard profiles: 0x8100's memory read, a mapping written into user
 * slot 1, the DPI levels (hidpp.h says the protocol) */

/* strncasecmp() is POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "hidpp_internal.h"

#include "ctui.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

enum {
  SECTOR_DIR = 0x0000,
  SECTOR_SLOT = 0x0001,
  SECTOR_ROM = 0x0101,
  READ_ROM = 1,
  READ_DIR = 2,
  READ_SLOT = 4,
  OFF_RATE = 0,
  OFF_DPI = 3,
  OFF_BUTTONS = 0x20,
};

/* --- names: buttons and keys --- */

static const char *const MOUSE_NAMES[] = {"left", "right", "middle", "back",
                                          "forward"};

static const char *const SPECIALS[] = {
    NULL,         "tilt left",    "tilt right",    "dpi up",
    "dpi down",   "dpi cycle",    "dpi default",   "dpi shift",
    "profile up", "profile down", "profile cycle", "g-shift"};

/* HID keyboard usages by name */
static const struct {
  const char *name;
  unsigned char usage;
} KEYS[] = {
    {"enter", 0x28},      {"esc", 0x29},      {"backspace", 0x2a},
    {"tab", 0x2b},        {"space", 0x2c},    {"-", 0x2d},
    {"=", 0x2e},          {"[", 0x2f},        {"]", 0x30},
    {"\\", 0x31},         {";", 0x33},        {"'", 0x34},
    {"`", 0x35},          {",", 0x36},        {".", 0x37},
    {"/", 0x38},          {"capslock", 0x39}, {"print", 0x46},
    {"scrolllock", 0x47}, {"pause", 0x48},    {"insert", 0x49},
    {"home", 0x4a},       {"pageup", 0x4b},   {"delete", 0x4c},
    {"end", 0x4d},        {"pagedown", 0x4e}, {"right", 0x4f},
    {"left", 0x50},       {"down", 0x51},     {"up", 0x52},
    {"menu", 0x65},
};
#define NKEYS (int)(sizeof KEYS / sizeof *KEYS)

static const struct {
  const char *name;
  int bit;
} MODS[] = {{"ctrl", 1},
            {"shift", 2},
            {"alt", 4},
            {"super", 8},
            /* other names for them, only read */
            {"control", 1},
            {"meta", 8},
            {"win", 8},
            {"logo", 8}};
#define NMODS (int)(sizeof MODS / sizeof *MODS)

/* a key's name (no modifiers): its HID usage, or -1 */
static int key_usage(const char *s, size_t n) {
  if (n == 1 && s[0] >= 'a' && s[0] <= 'z') {
    return 0x04 + s[0] - 'a';
  }
  if (n == 1 && s[0] >= '1' && s[0] <= '9') {
    return 0x1e + s[0] - '1';
  }
  if (n == 1 && s[0] == '0') {
    return 0x27;
  }
  if ((n == 2 || n == 3) && s[0] == 'f' && s[1] >= '1' && s[1] <= '9') {
    int f = s[1] - '0';
    if (n == 3) {
      f = s[2] >= '0' && s[2] <= '9' ? f * 10 + s[2] - '0' : 0;
    }
    if (f >= 1 && f <= 12) {
      return 0x3a + f - 1;
    }
    return -1;
  }
  for (int i = 0; i < NKEYS; i++) {
    if (strlen(KEYS[i].name) == n && strncasecmp(KEYS[i].name, s, n) == 0) {
      return KEYS[i].usage;
    }
  }
  return -1;
}

static void usage_name(int usage, char *out, size_t cap) {
  if (usage >= 0x04 && usage <= 0x1d) {
    snprintf(out, cap, "%c", 'a' + usage - 0x04);
  } else if (usage >= 0x1e && usage <= 0x26) {
    snprintf(out, cap, "%c", '1' + usage - 0x1e);
  } else if (usage == 0x27) {
    snprintf(out, cap, "0");
  } else if (usage >= 0x3a && usage <= 0x45) {
    snprintf(out, cap, "f%d", usage - 0x3a + 1);
  } else {
    for (int i = 0; i < NKEYS; i++) {
      if (KEYS[i].usage == usage) {
        snprintf(out, cap, "%s", KEYS[i].name);
        return;
      }
    }
    snprintf(out, cap, "0x%02x", usage);
  }
}

int ctui_wm_hidpp_button_parse(const char *s) {
  if (!s || !*s) {
    return -1;
  }
  if (strcasecmp(s, "default") == 0) {
    return 0;
  }
  for (int i = 0; i < 5; i++) {
    if (strcasecmp(s, MOUSE_NAMES[i]) == 0) {
      return CTUI_WM_HIDPP_BTN_MOUSE | (i + 1);
    }
  }
  if (strncasecmp(s, "key:", 4) != 0) {
    return -1;
  }
  int mods = 0;
  const char *p = s + 4;
  for (;;) {
    const char *plus = strchr(p, '+');
    size_t n = plus ? (size_t)(plus - p) : strlen(p);
    int bit = 0;
    if (!plus || n == 0) { /* the last part (a "+" key alone: n == 0) */
      int u = key_usage(p, strlen(p));
      for (int i = 0; u < 0 && i < NMODS; i++) { /* a modifier alone */
        if (strcasecmp(MODS[i].name, p) == 0) {
          bit = MODS[i].bit;
        }
      }
      if (u < 0 && bit) {
        return CTUI_WM_HIDPP_BTN_KEY | (mods | bit) << 8;
      }
      return u < 0 ? -1 : CTUI_WM_HIDPP_BTN_KEY | mods << 8 | u;
    }
    for (int i = 0; i < NMODS; i++) {
      if (strlen(MODS[i].name) == n && strncasecmp(MODS[i].name, p, n) == 0) {
        bit = MODS[i].bit;
      }
    }
    if (!bit) {
      return -1;
    }
    mods |= bit;
    p = plus + 1;
  }
}

void ctui_wm_hidpp_button_name(int code, char *out, size_t cap) {
  if (code == 0) {
    snprintf(out, cap, "default");
  } else if ((code & ~0xffff) == CTUI_WM_HIDPP_BTN_MOUSE) {
    int n = code & 0xffff;
    if (n >= 1 && n <= 5) {
      snprintf(out, cap, "%s", MOUSE_NAMES[n - 1]);
    } else {
      snprintf(out, cap, "button %d", n);
    }
  } else if ((code & ~0xffff) == CTUI_WM_HIDPP_BTN_KEY) {
    int mods = code >> 8 & 0xff;
    size_t n = (size_t)snprintf(out, cap, "key:");
    for (int i = 0; i < 4 && n < cap; i++) {
      if (mods & MODS[i].bit) {
        n += (size_t)snprintf(out + n, cap - n, "%s+", MODS[i].name);
      }
    }
    if ((code & 0xff) == 0 && n > 4 && n < cap) {
      out[n - 1] = '\0'; /* modifiers alone: no "+" after the last */
    } else if (n < cap) {
      usage_name(code & 0xff, out + n, cap - n);
    }
  } else {
    snprintf(out, cap, "?");
  }
}

/* a profile's 4 binding bytes as text: a want's name where there is one,
 * else what the mouse does ("dpi up", "disabled", ...) */
static void binding_name(const unsigned char *b, char *out, size_t cap) {
  if (b[0] == 0x80 && b[1] == 0x01) {
    int mask = b[2] << 8 | b[3], n = 0;
    while (mask && !(mask & 1 << n)) {
      n++;
    }
    ctui_wm_hidpp_button_name(mask ? CTUI_WM_HIDPP_BTN_MOUSE | (n + 1) : 0, out,
                              cap);
    if (!mask) {
      snprintf(out, cap, "nothing");
    }
  } else if (b[0] == 0x80 && b[1] == 0x02) {
    ctui_wm_hidpp_button_name(CTUI_WM_HIDPP_BTN_KEY | b[2] << 8 | b[3], out,
                              cap);
  } else if (b[0] == 0x80 && b[1] == 0x03) {
    snprintf(out, cap, "media 0x%04x", b[2] << 8 | b[3]);
  } else if (b[0] == 0x90) {
    int n = b[1];
    if (n < (int)(sizeof SPECIALS / sizeof *SPECIALS) && SPECIALS[n]) {
      snprintf(out, cap, "%s", SPECIALS[n]);
    } else {
      snprintf(out, cap, "special %d", n);
    }
  } else if (b[0] == 0xff) {
    snprintf(out, cap, "disabled");
  } else if (b[0] == 0x00) {
    snprintf(out, cap, "macro");
  } else {
    snprintf(out, cap, "?");
  }
}

/* --- the CRC, the sectors --- */

static unsigned crc_ccitt(const unsigned char *p, int n) {
  unsigned crc = 0xffff;
  for (int i = 0; i < n; i++) {
    unsigned t = (crc >> 8 ^ p[i]) & 0xff;
    crc = crc << 8 & 0xffff;
    unsigned q = t ^ t >> 4;
    crc ^= q;
    q = q << 5 & 0xffff;
    crc ^= q;
    q = q << 7 & 0xffff;
    crc ^= q;
  }
  return crc;
}

static int crc_ok(const unsigned char *s, int size) {
  return (unsigned)ctui_wm_hidpp_be16(s + size - 2) == crc_ccitt(s, size - 2);
}

static void crc_set(unsigned char *s, int size) {
  unsigned c = crc_ccitt(s, size - 2);
  s[size - 2] = (unsigned char)(c >> 8);
  s[size - 1] = (unsigned char)c;
}

static void push_read(CTUI_WM_HIDPP_DEV *d, int sector, int offset) {
  unsigned char p[4] = {(unsigned char)(sector >> 8), (unsigned char)sector,
                        (unsigned char)(offset >> 8), (unsigned char)offset};
  ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_PROF_READ, d->f_onboard, 5, p, 4);
}

static unsigned char *sector_buf(CTUI_WM_HIDPP_DEV *d, int sector) {
  return sector == SECTOR_ROM   ? d->prof_rom
         : sector == SECTOR_DIR ? d->prof_dir
                                : d->prof_slot;
}

/* whether the directory lists slot 1, enabled, and the slot is a good
 * profile */
static void check_slot(CTUI_WM_HIDPP_DEV *d) {
  int n = d->prof_size;
  d->dir_ok = (d->prof_read & READ_DIR) && crc_ok(d->prof_dir, n) &&
              ctui_wm_hidpp_be16(d->prof_dir) == SECTOR_SLOT &&
              d->prof_dir[2] != 0;
  d->slot_ok =
      d->dir_ok && (d->prof_read & READ_SLOT) && crc_ok(d->prof_slot, n);
}

void ctui_wm_hidpp_profile_probe(CTUI_WM_HIDPP_DEV *d) {
  d->prof_format = d->prof_buttons = d->prof_size = d->prof_read = 0;
  d->slot_ok = d->dir_ok = 0;
  d->level = -1;
  if (d->f_onboard) {
    ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_PROF_INFO, d->f_onboard, 0, NULL, 0);
  }
}

int ctui_wm_hidpp_profile_ready(const CTUI_WM_HIDPP_DEV *d) {
  return d->prof_size && (d->prof_read & READ_ROM);
}

int ctui_wm_hidpp_profile_reply(CTUI_WM_HIDPP_DEV *d,
                                const CTUI_WM_HIDPP_REQ *q,
                                const unsigned char *p) {
  switch (q->kind) {
  case CTUI_WM_HIDPP_PROF_INFO: {
    int size = ctui_wm_hidpp_be16(p + 7);
    /* the layout checked: libratbag's formats 1-5 and the G502's 0x0a */
    if (p[0] == 1 && ((p[1] >= 1 && p[1] <= 5) || p[1] == 0x0a) && size >= 64 &&
        size <= CTUI_WM_HIDPP_SECTOR_MAX && p[5] >= 1) {
      d->prof_format = p[1];
      d->prof_size = size;
      d->prof_buttons =
          p[5] < CTUI_WM_HIDPP_MAX_BUTTONS ? p[5] : CTUI_WM_HIDPP_MAX_BUTTONS;
      push_read(d, SECTOR_ROM, 0);
    }
    return 1;
  }
  case CTUI_WM_HIDPP_PROF_READ: {
    int sector = ctui_wm_hidpp_be16(q->msg + 4);
    int off = ctui_wm_hidpp_be16(q->msg + 6), size = d->prof_size;
    if (!size || off + 16 > size) {
      return 1;
    }
    memcpy(sector_buf(d, sector) + off, p, 16);
    if (off + 16 < size) { /* the next 16, the last one from size - 16 */
      push_read(d, sector, off + 32 > size ? size - 16 : off + 16);
      return 1;
    }
    if (sector == SECTOR_ROM) {
      d->prof_read |= READ_ROM;
      push_read(d, SECTOR_DIR, 0);
    } else if (sector == SECTOR_DIR) {
      d->prof_read |= READ_DIR;
      push_read(d, SECTOR_SLOT, 0);
    } else {
      d->prof_read |= READ_SLOT;
      check_slot(d);
    }
    return 1;
  }
  case CTUI_WM_HIDPP_PROF_LEVEL:
    d->level = q->msg[4];
    return 1;
  case CTUI_WM_HIDPP_PROF_WRITE:
  case CTUI_WM_HIDPP_PROF_SELECT:
    return 1;
  default:
    return 0;
  }
}

int ctui_wm_hidpp_profile_ours(const CTUI_WM_HIDPP_DEV *d) {
  return d->slot_ok && d->onboard && d->profile == 1;
}

/* the profile the mouse runs on now: ours when it's onboard on slot 1 */
static const unsigned char *in_use(const CTUI_WM_HIDPP_DEV *d) {
  return ctui_wm_hidpp_profile_ours(d) ? d->prof_slot : d->prof_rom;
}

int ctui_wm_hidpp_profile_level_of(const CTUI_WM_HIDPP_DEV *d, int dpi) {
  int best = -1, gap = 0;
  for (int i = 0; i < CTUI_WM_HIDPP_LEVELS; i++) {
    int v = ctui_wm_hidpp_profile_level_dpi(d, i);
    int g = v > dpi ? v - dpi : dpi - v;
    if (v > 0 && (best < 0 || g < gap)) {
      best = i;
      gap = g;
    }
  }
  return best;
}

int ctui_wm_hidpp_profile_level_dpi(const CTUI_WM_HIDPP_DEV *d, int level) {
  if (!ctui_wm_hidpp_profile_ready(d) || level < 0 ||
      level >= CTUI_WM_HIDPP_LEVELS) {
    return 0;
  }
  const unsigned char *s = in_use(d) + OFF_DPI + 2 * level;
  return s[0] | s[1] << 8;
}

int ctui_wm_hidpp_profile_wanted(const CTUI_WM_HIDPP_DEV *d,
                                 const CTUI_WM_HIDPP_WANT *w) {
  if (!w || !ctui_wm_hidpp_profile_ready(d)) {
    return 0;
  }
  for (int i = 0; i < d->prof_buttons; i++) {
    if (w->buttons[i]) {
      return 1;
    }
  }
  for (int i = 0; i < CTUI_WM_HIDPP_LEVELS; i++) {
    if (w->levels[i]) {
      return 1;
    }
  }
  return 0;
}

/* the ROM profile with w's buttons, DPI levels and rate, its CRC set */
void ctui_wm_hidpp_profile_build(const CTUI_WM_HIDPP_DEV *d,
                                 const CTUI_WM_HIDPP_WANT *w,
                                 unsigned char *out) {
  int size = d->prof_size;
  memcpy(out, d->prof_rom, (size_t)size);
  if (w->rate >= 125 && w->rate <= 1000) {
    out[OFF_RATE] = (unsigned char)(1000 / w->rate);
  }
  for (int i = 0; i < CTUI_WM_HIDPP_LEVELS; i++) {
    if (w->levels[i] > 0 && w->levels[i] < 0x10000) {
      out[OFF_DPI + 2 * i] = (unsigned char)w->levels[i];
      out[OFF_DPI + 2 * i + 1] = (unsigned char)(w->levels[i] >> 8);
    }
  }
  for (int i = 0; i < d->prof_buttons; i++) {
    unsigned char *b = out + OFF_BUTTONS + 4 * i;
    int c = w->buttons[i];
    if ((c & ~0xffff) == CTUI_WM_HIDPP_BTN_MOUSE && (c & 0xffff) >= 1 &&
        (c & 0xffff) <= 16) {
      int mask = 1 << ((c & 0xffff) - 1);
      b[0] = 0x80;
      b[1] = 0x01;
      b[2] = (unsigned char)(mask >> 8);
      b[3] = (unsigned char)mask;
    } else if ((c & ~0xffff) == CTUI_WM_HIDPP_BTN_KEY) {
      b[0] = 0x80;
      b[1] = 0x02;
      b[2] = (unsigned char)(c >> 8);
      b[3] = (unsigned char)c;
    }
  }
  crc_set(out, size);
}

static void push_write(CTUI_WM_HIDPP_DEV *d, int sector,
                       const unsigned char *s) {
  int size = d->prof_size;
  unsigned char start[6] = {
      (unsigned char)(sector >> 8), (unsigned char)sector, 0, 0,
      (unsigned char)(size >> 8),   (unsigned char)size};
  ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_PROF_WRITE, d->f_onboard, 6, start, 6);
  for (int o = 0; o < size; o += 16) {
    ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_PROF_WRITE, d->f_onboard, 7, s + o,
                       size - o < 16 ? size - o : 16);
  }
  ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_PROF_WRITE, d->f_onboard, 8, NULL, 0);
}

int ctui_wm_hidpp_profile_apply(CTUI_WM_HIDPP_DEV *d,
                                const CTUI_WM_HIDPP_WANT *w) {
  if (!ctui_wm_hidpp_profile_wanted(d, w)) {
    return 0;
  }
  int size = d->prof_size;
  unsigned char built[CTUI_WM_HIDPP_SECTOR_MAX];
  ctui_wm_hidpp_profile_build(d, w, built);
  if (!d->slot_ok || memcmp(built, d->prof_slot, (size_t)size) != 0) {
    ctui_logf(E_INF, "[CTUI_WM:MOUSE] - %s: writing the profile into slot 1\n",
              d->serial);
    push_write(d, SECTOR_SLOT, built);
    memcpy(d->prof_slot, built, (size_t)size);
    d->prof_read |= READ_SLOT;
  }
  if (!d->dir_ok) {
    memset(d->prof_dir, 0xff, (size_t)size);
    static const unsigned char entry[8] = {0x00, 0x01, 0x01, 0x00,
                                           0xff, 0xff, 0x00, 0x00};
    memcpy(d->prof_dir, entry, sizeof entry);
    crc_set(d->prof_dir, size);
    push_write(d, SECTOR_DIR, d->prof_dir);
    d->prof_read |= READ_DIR;
  }
  check_slot(d);
  int shown = 1; /* nothing the DPI indicator follows */
  if (!d->onboard || d->profile != 1) {
    unsigned char onboard = 1, select[2] = {0, 1};
    ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_MODE_SET, d->f_onboard, 1, &onboard, 1);
    ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_PROF_SELECT, d->f_onboard, 3, select,
                       2);
    d->onboard = 1;
    d->profile = 1;
    d->level = in_use(d)[1];
    shown = 2;
  }
  /* only a change: setting a level plays the mouse's DPI indicator over
   * the lights */
  if (w->level >= 1 && w->level <= CTUI_WM_HIDPP_LEVELS &&
      w->level - 1 != d->level) {
    ctui_wm_hidpp_profile_level(d, w->level - 1);
    shown = 2;
  }
  if (d->level >= 0) {
    d->dpi = d->dpi_y = ctui_wm_hidpp_profile_level_dpi(d, d->level);
  }
  return shown;
}

void ctui_wm_hidpp_profile_drop(CTUI_WM_HIDPP_DEV *d) {
  if (!d->f_onboard || !d->prof_size) {
    return;
  }
  if (d->dir_ok) { /* slot 1 unlisted: the mouse starts on its own again */
    d->prof_dir[2] = 0;
    crc_set(d->prof_dir, d->prof_size);
    push_write(d, SECTOR_DIR, d->prof_dir);
    check_slot(d);
  }
  unsigned char rom[2] = {SECTOR_ROM >> 8, SECTOR_ROM & 0xff};
  ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_PROF_SELECT, d->f_onboard, 3, rom, 2);
  d->profile = 0;
}

void ctui_wm_hidpp_profile_level(CTUI_WM_HIDPP_DEV *d, int level) {
  unsigned char p = (unsigned char)level;
  ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_PROF_LEVEL, d->f_onboard, 0xc, &p, 1);
  d->level = level;
  d->dpi = d->dpi_y = ctui_wm_hidpp_profile_level_dpi(d, level);
}

void ctui_wm_hidpp_profile_extras(const CTUI_WM_HIDPP_DEV *d,
                                  const CTUI_WM_HIDPP_WANT *w, CTUI_BUF *out) {
  if (!ctui_wm_hidpp_profile_ready(d)) {
    return;
  }
  const unsigned char *s = in_use(d);
  ctui_buf_printf(out, ",\"mapping\":{\"slot\":%s,\"level\":%d,\"levels\":[",
                  s == d->prof_slot ? "true" : "false",
                  d->onboard ? d->level : -1);
  for (int i = 0; i < CTUI_WM_HIDPP_LEVELS; i++) {
    ctui_buf_printf(out, "%s%d", i ? "," : "",
                    s[OFF_DPI + 2 * i] | s[OFF_DPI + 2 * i + 1] << 8);
  }
  ctui_buf_add(out, "],\"buttons\":[", 13);
  for (int i = 0; i < d->prof_buttons; i++) {
    char now[48], factory[48], want[48];
    binding_name(s + OFF_BUTTONS + 4 * i, now, sizeof now);
    binding_name(d->prof_rom + OFF_BUTTONS + 4 * i, factory, sizeof factory);
    ctui_wm_hidpp_button_name(w ? w->buttons[i] : 0, want, sizeof want);
    ctui_buf_add(out, i ? ",{\"now\":" : "{\"now\":", i ? 8 : 7);
    ctui_json_quote(out, now);
    ctui_buf_add(out, ",\"factory\":", 11);
    ctui_json_quote(out, factory);
    ctui_buf_add(out, ",\"want\":", 8);
    ctui_json_quote(out, want);
    ctui_buf_add(out, "}", 1);
  }
  ctui_buf_add(out, "]}", 2);
}
