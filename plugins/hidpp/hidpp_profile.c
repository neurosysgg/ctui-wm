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
static int key_usage(const char *text, size_t len) {
  if (len == 1 && text[0] >= 'a' && text[0] <= 'z') {
    return 0x04 + text[0] - 'a';
  }

  if (len == 1 && text[0] >= '1' && text[0] <= '9') {
    return 0x1e + text[0] - '1';
  }

  if (len == 1 && text[0] == '0') {
    return 0x27;
  }

  if ((len == 2 || len == 3) && text[0] == 'f' && text[1] >= '1' &&
      text[1] <= '9') {
    int fn_key = text[1] - '0';
    if (len == 3) {
      fn_key =
          text[2] >= '0' && text[2] <= '9' ? fn_key * 10 + text[2] - '0' : 0;
    }

    if (fn_key >= 1 && fn_key <= 12) {
      return 0x3a + fn_key - 1;
    }

    return -1;
  }

  for (int i = 0; i < NKEYS; i++) {
    if (strlen(KEYS[i].name) == len &&
        strncasecmp(KEYS[i].name, text, len) == 0) {
      return KEYS[i].usage;
    }
  }

  return -1;
}

static void usage_name(int usage, char *out, size_t cap) {
  if (usage >= 0x04 && usage <= 0x1d) {
    snprintf(out, cap, "%c", 'a' + usage - 0x04);
  }

  else if (usage >= 0x1e && usage <= 0x26) {
    snprintf(out, cap, "%c", '1' + usage - 0x1e);
  }

  else if (usage == 0x27) {
    snprintf(out, cap, "0");
  }

  else if (usage >= 0x3a && usage <= 0x45) {
    snprintf(out, cap, "f%d", usage - 0x3a + 1);
  }

  else {
    for (int i = 0; i < NKEYS; i++) {
      if (KEYS[i].usage == usage) {
        snprintf(out, cap, "%s", KEYS[i].name);
        return;
      }
    }

    snprintf(out, cap, "0x%02x", usage);
  }
}

int ctui_wm_hidpp_button_parse(const char *text) {
  if (!text || !*text) {
    return -1;
  }

  if (strcasecmp(text, "default") == 0) {
    return 0;
  }

  for (int i = 0; i < 5; i++) {
    if (strcasecmp(text, MOUSE_NAMES[i]) == 0) {
      return CTUI_WM_HIDPP_BTN_MOUSE | (i + 1);
    }
  }

  if (strncasecmp(text, "key:", 4) != 0) {
    return -1;
  }

  int mods = 0;
  const char *cur = text + 4;

  for (;;) {
    const char *plus = strchr(cur, '+');
    size_t len = plus ? (size_t)(plus - cur) : strlen(cur);
    int bit = 0;

    if (!plus || len == 0) {
      /* the last part (a "+" key alone: len == 0) */
      int usage = key_usage(cur, strlen(cur));
      for (int i = 0; usage < 0 && i < NMODS; i++) {
        /* a modifier alone */
        if (strcasecmp(MODS[i].name, cur) == 0) {
          bit = MODS[i].bit;
        }
      }

      if (usage < 0 && bit) {
        return CTUI_WM_HIDPP_BTN_KEY | (mods | bit) << 8;
      }

      return usage < 0 ? -1 : CTUI_WM_HIDPP_BTN_KEY | mods << 8 | usage;
    }

    for (int i = 0; i < NMODS; i++) {
      if (strlen(MODS[i].name) == len &&
          strncasecmp(MODS[i].name, cur, len) == 0) {
        bit = MODS[i].bit;
      }
    }

    if (!bit) {
      return -1;
    }

    mods |= bit;
    cur = plus + 1;
  }
}

void ctui_wm_hidpp_button_name(int code, char *out, size_t cap) {
  if (code == 0) {
    snprintf(out, cap, "default");
  }

  else if ((code & ~0xffff) == CTUI_WM_HIDPP_BTN_MOUSE) {
    int count = code & 0xffff;
    if (count >= 1 && count <= 5) {
      snprintf(out, cap, "%s", MOUSE_NAMES[count - 1]);
    }

    else {
      snprintf(out, cap, "button %d", count);
    }
  }

  else if ((code & ~0xffff) == CTUI_WM_HIDPP_BTN_KEY) {
    int mods = code >> 8 & 0xff;
    size_t written = (size_t)snprintf(out, cap, "key:");

    for (int i = 0; i < 4 && written < cap; i++) {
      if (mods & MODS[i].bit) {
        written +=
            (size_t)snprintf(out + written, cap - written, "%s+", MODS[i].name);
      }
    }

    if ((code & 0xff) == 0 && written > 4 && written < cap) {
      out[written - 1] = '\0'; /* modifiers alone: no "+" after the last */
    }

    else if (written < cap) {
      usage_name(code & 0xff, out + written, cap - written);
    }
  }

  else {
    snprintf(out, cap, "?");
  }
}

/* a profile's 4 binding bytes as text: a want's name where there is one,
 * else what the mouse does ("dpi up", "disabled", ...) */
static void binding_name(const unsigned char *bytes, char *out, size_t cap) {
  if (bytes[0] == 0x80 && bytes[1] == 0x01) {
    int mask = bytes[2] << 8 | bytes[3];
    int count = 0;

    while (mask && !(mask & 1 << count)) {
      count++;
    }

    ctui_wm_hidpp_button_name(mask ? CTUI_WM_HIDPP_BTN_MOUSE | (count + 1) : 0,
                              out, cap);
    if (!mask) {
      snprintf(out, cap, "nothing");
    }
  }

  else if (bytes[0] == 0x80 && bytes[1] == 0x02) {
    ctui_wm_hidpp_button_name(CTUI_WM_HIDPP_BTN_KEY | bytes[2] << 8 | bytes[3],
                              out, cap);
  }

  else if (bytes[0] == 0x80 && bytes[1] == 0x03) {
    snprintf(out, cap, "media 0x%04x", bytes[2] << 8 | bytes[3]);
  }

  else if (bytes[0] == 0x90) {
    int total = bytes[1];
    if (total < (int)(sizeof SPECIALS / sizeof *SPECIALS) && SPECIALS[total]) {
      snprintf(out, cap, "%s", SPECIALS[total]);
    }

    else {
      snprintf(out, cap, "special %d", total);
    }
  }

  else if (bytes[0] == 0xff) {
    snprintf(out, cap, "disabled");
  }

  else if (bytes[0] == 0x00) {
    snprintf(out, cap, "macro");
  }

  else {
    snprintf(out, cap, "?");
  }
}

/* --- the CRC, the sectors --- */

static unsigned crc_ccitt(const unsigned char *bytes, int len) {
  unsigned crc = 0xffff;
  for (int i = 0; i < len; i++) {
    unsigned t = (crc >> 8 ^ bytes[i]) & 0xff;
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

static int crc_ok(const unsigned char *bytes, int size) {
  return (unsigned)ctui_wm_hidpp_be16(bytes + size - 2) ==
         crc_ccitt(bytes, size - 2);
}

static void crc_set(unsigned char *bytes, int size) {
  unsigned crc = crc_ccitt(bytes, size - 2);
  bytes[size - 2] = (unsigned char)(crc >> 8);
  bytes[size - 1] = (unsigned char)crc;
}

static void push_read(CTUI_WM_HIDPP_DEV *dev, int sector, int offset) {
  unsigned char bytes[4] = {(unsigned char)(sector >> 8), (unsigned char)sector,
                            (unsigned char)(offset >> 8),
                            (unsigned char)offset};
  ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_PROF_READ, dev->f_onboard, 5, bytes, 4);
}

static unsigned char *sector_buf(CTUI_WM_HIDPP_DEV *dev, int sector) {
  return sector == SECTOR_ROM   ? dev->prof_rom
         : sector == SECTOR_DIR ? dev->prof_dir
                                : dev->prof_slot;
}

/* whether the directory lists slot 1, enabled, and the slot is a good
 * profile */
static void check_slot(CTUI_WM_HIDPP_DEV *dev) {
  int count = dev->prof_size;
  dev->dir_ok = (dev->prof_read & READ_DIR) && crc_ok(dev->prof_dir, count) &&
                ctui_wm_hidpp_be16(dev->prof_dir) == SECTOR_SLOT &&
                dev->prof_dir[2] != 0;
  dev->slot_ok = dev->dir_ok && (dev->prof_read & READ_SLOT) &&
                 crc_ok(dev->prof_slot, count);
}

void ctui_wm_hidpp_profile_probe(CTUI_WM_HIDPP_DEV *dev) {
  dev->prof_format = dev->prof_buttons = dev->prof_size = dev->prof_read = 0;
  dev->slot_ok = dev->dir_ok = 0;
  dev->level = -1;

  if (dev->f_onboard) {
    ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_PROF_INFO, dev->f_onboard, 0, NULL,
                       0);
  }
}

int ctui_wm_hidpp_profile_ready(const CTUI_WM_HIDPP_DEV *dev) {
  return dev->prof_size && (dev->prof_read & READ_ROM);
}

int ctui_wm_hidpp_profile_reply(CTUI_WM_HIDPP_DEV *dev,
                                const CTUI_WM_HIDPP_REQ *req,
                                const unsigned char *bytes) {
  switch (req->kind) {
  case CTUI_WM_HIDPP_PROF_INFO: {
    int size = ctui_wm_hidpp_be16(bytes + 7);
    /* the layout checked: libratbag's formats 1-5 and the G502's 0x0a */
    if (bytes[0] == 1 &&
        ((bytes[1] >= 1 && bytes[1] <= 5) || bytes[1] == 0x0a) && size >= 64 &&
        size <= CTUI_WM_HIDPP_SECTOR_MAX && bytes[5] >= 1) {
      dev->prof_format = bytes[1];
      dev->prof_size = size;
      dev->prof_buttons = bytes[5] < CTUI_WM_HIDPP_MAX_BUTTONS
                              ? bytes[5]
                              : CTUI_WM_HIDPP_MAX_BUTTONS;
      push_read(dev, SECTOR_ROM, 0);
    }

    return 1;
  }

  case CTUI_WM_HIDPP_PROF_READ: {
    int sector = ctui_wm_hidpp_be16(req->msg + 4);
    int off = ctui_wm_hidpp_be16(req->msg + 6);
    int size = dev->prof_size;

    if (!size || off + 16 > size) {
      return 1;
    }

    memcpy(sector_buf(dev, sector) + off, bytes, 16);
    if (off + 16 < size) {
      /* the next 16, the last one from size - 16 */
      push_read(dev, sector, off + 32 > size ? size - 16 : off + 16);
      return 1;
    }

    if (sector == SECTOR_ROM) {
      dev->prof_read |= READ_ROM;
      push_read(dev, SECTOR_DIR, 0);
    }

    else if (sector == SECTOR_DIR) {
      dev->prof_read |= READ_DIR;
      push_read(dev, SECTOR_SLOT, 0);
    }

    else {
      dev->prof_read |= READ_SLOT;
      check_slot(dev);
    }

    return 1;
  }

  case CTUI_WM_HIDPP_PROF_LEVEL:
    dev->level = req->msg[4];
    return 1;
  case CTUI_WM_HIDPP_PROF_WRITE:
  case CTUI_WM_HIDPP_PROF_SELECT:
    return 1;
  default:
    return 0;
  }
}

int ctui_wm_hidpp_profile_ours(const CTUI_WM_HIDPP_DEV *dev) {
  return dev->slot_ok && dev->onboard && dev->profile == 1;
}

/* the profile the mouse runs on now: ours when it's onboard on slot 1 */
static const unsigned char *in_use(const CTUI_WM_HIDPP_DEV *dev) {
  return ctui_wm_hidpp_profile_ours(dev) ? dev->prof_slot : dev->prof_rom;
}

int ctui_wm_hidpp_profile_level_of(const CTUI_WM_HIDPP_DEV *dev, int dpi) {
  int best = -1;
  int gap = 0;

  for (int i = 0; i < CTUI_WM_HIDPP_LEVELS; i++) {
    int value = ctui_wm_hidpp_profile_level_dpi(dev, i);
    int distance = value > dpi ? value - dpi : dpi - value;

    if (value > 0 && (best < 0 || distance < gap)) {
      best = i;
      gap = distance;
    }
  }

  return best;
}

int ctui_wm_hidpp_profile_level_dpi(const CTUI_WM_HIDPP_DEV *dev, int level) {
  if (!ctui_wm_hidpp_profile_ready(dev) || level < 0 ||
      level >= CTUI_WM_HIDPP_LEVELS) {
    return 0;
  }

  const unsigned char *bytes = in_use(dev) + OFF_DPI + 2 * level;
  return bytes[0] | bytes[1] << 8;
}

int ctui_wm_hidpp_profile_wanted(const CTUI_WM_HIDPP_DEV *dev,
                                 const CTUI_WM_HIDPP_WANT *w) {
  if (!w || !ctui_wm_hidpp_profile_ready(dev)) {
    return 0;
  }

  for (int i = 0; i < dev->prof_buttons; i++) {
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
void ctui_wm_hidpp_profile_build(const CTUI_WM_HIDPP_DEV *dev,
                                 const CTUI_WM_HIDPP_WANT *w,
                                 unsigned char *out) {
  int size = dev->prof_size;
  memcpy(out, dev->prof_rom, (size_t)size);

  if (w->rate >= 125 && w->rate <= 1000) {
    out[OFF_RATE] = (unsigned char)(1000 / w->rate);
  }

  for (int i = 0; i < CTUI_WM_HIDPP_LEVELS; i++) {
    if (w->levels[i] > 0 && w->levels[i] < 0x10000) {
      out[OFF_DPI + 2 * i] = (unsigned char)w->levels[i];
      out[OFF_DPI + 2 * i + 1] = (unsigned char)(w->levels[i] >> 8);
    }
  }

  for (int i = 0; i < dev->prof_buttons; i++) {
    unsigned char *bytes = out + OFF_BUTTONS + 4 * i;
    int button = w->buttons[i];

    if ((button & ~0xffff) == CTUI_WM_HIDPP_BTN_MOUSE &&
        (button & 0xffff) >= 1 && (button & 0xffff) <= 16) {
      int mask = 1 << ((button & 0xffff) - 1);
      bytes[0] = 0x80;
      bytes[1] = 0x01;
      bytes[2] = (unsigned char)(mask >> 8);
      bytes[3] = (unsigned char)mask;
    }

    else if ((button & ~0xffff) == CTUI_WM_HIDPP_BTN_KEY) {
      bytes[0] = 0x80;
      bytes[1] = 0x02;
      bytes[2] = (unsigned char)(button >> 8);
      bytes[3] = (unsigned char)button;
    }
  }

  crc_set(out, size);
}

static void push_write(CTUI_WM_HIDPP_DEV *dev, int sector,
                       const unsigned char *bytes) {
  int size = dev->prof_size;
  unsigned char start[6] = {
      (unsigned char)(sector >> 8), (unsigned char)sector, 0, 0,
      (unsigned char)(size >> 8),   (unsigned char)size};

  ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_PROF_WRITE, dev->f_onboard, 6, start,
                     6);
  for (int off = 0; off < size; off += 16) {
    ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_PROF_WRITE, dev->f_onboard, 7,
                       bytes + off, size - off < 16 ? size - off : 16);
  }

  ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_PROF_WRITE, dev->f_onboard, 8, NULL, 0);
}

int ctui_wm_hidpp_profile_apply(CTUI_WM_HIDPP_DEV *dev,
                                const CTUI_WM_HIDPP_WANT *w) {
  if (!ctui_wm_hidpp_profile_wanted(dev, w)) {
    return 0;
  }

  int size = dev->prof_size;
  unsigned char built[CTUI_WM_HIDPP_SECTOR_MAX];

  ctui_wm_hidpp_profile_build(dev, w, built);
  if (!dev->slot_ok || memcmp(built, dev->prof_slot, (size_t)size) != 0) {
    ctui_logf(E_INF, "[CTUI_WM:MOUSE] - %s: writing the profile into slot 1\n",
              dev->serial);
    push_write(dev, SECTOR_SLOT, built);
    memcpy(dev->prof_slot, built, (size_t)size);
    dev->prof_read |= READ_SLOT;
  }

  if (!dev->dir_ok) {
    memset(dev->prof_dir, 0xff, (size_t)size);
    static const unsigned char entry[8] = {0x00, 0x01, 0x01, 0x00,
                                           0xff, 0xff, 0x00, 0x00};

    memcpy(dev->prof_dir, entry, sizeof entry);
    crc_set(dev->prof_dir, size);
    push_write(dev, SECTOR_DIR, dev->prof_dir);
    dev->prof_read |= READ_DIR;
  }

  check_slot(dev);
  int shown = 1; /* nothing the DPI indicator follows */

  if (!dev->onboard || dev->profile != 1) {
    unsigned char onboard = 1;
    unsigned char select[2] = {0, 1};

    ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_MODE_SET, dev->f_onboard, 1, &onboard,
                       1);
    ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_PROF_SELECT, dev->f_onboard, 3,
                       select, 2);
    dev->onboard = 1;
    dev->profile = 1;
    dev->level = in_use(dev)[1];
    shown = 2;
  }

  /* only a change: setting a level plays the mouse's DPI indicator over
   * the lights */
  if (w->level >= 1 && w->level <= CTUI_WM_HIDPP_LEVELS &&
      w->level - 1 != dev->level) {
    ctui_wm_hidpp_profile_level(dev, w->level - 1);
    shown = 2;
  }

  if (dev->level >= 0) {
    dev->dpi = dev->dpi_y = ctui_wm_hidpp_profile_level_dpi(dev, dev->level);
  }

  return shown;
}

void ctui_wm_hidpp_profile_drop(CTUI_WM_HIDPP_DEV *dev) {
  if (!dev->f_onboard || !dev->prof_size) {
    return;
  }

  if (dev->dir_ok) {
    /* slot 1 unlisted: the mouse starts on its own again */
    dev->prof_dir[2] = 0;
    crc_set(dev->prof_dir, dev->prof_size);
    push_write(dev, SECTOR_DIR, dev->prof_dir);
    check_slot(dev);
  }

  unsigned char rom[2] = {SECTOR_ROM >> 8, SECTOR_ROM & 0xff};
  ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_PROF_SELECT, dev->f_onboard, 3, rom, 2);
  dev->profile = 0;
}

void ctui_wm_hidpp_profile_level(CTUI_WM_HIDPP_DEV *dev, int level) {
  unsigned char param = (unsigned char)level;
  ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_PROF_LEVEL, dev->f_onboard, 0xc, &param,
                     1);
  dev->level = level;
  dev->dpi = dev->dpi_y = ctui_wm_hidpp_profile_level_dpi(dev, level);
}

void ctui_wm_hidpp_profile_extras(const CTUI_WM_HIDPP_DEV *dev,
                                  const CTUI_WM_HIDPP_WANT *w, CTUI_BUF *out) {
  if (!ctui_wm_hidpp_profile_ready(dev)) {
    return;
  }

  const unsigned char *bytes = in_use(dev);
  ctui_buf_printf(out, ",\"mapping\":{\"slot\":%s,\"level\":%d,\"levels\":[",
                  bytes == dev->prof_slot ? "true" : "false",
                  dev->onboard ? dev->level : -1);

  for (int i = 0; i < CTUI_WM_HIDPP_LEVELS; i++) {
    ctui_buf_printf(out, "%s%d", i ? "," : "",
                    bytes[OFF_DPI + 2 * i] | bytes[OFF_DPI + 2 * i + 1] << 8);
  }

  ctui_buf_add(out, "],\"buttons\":[", 13);
  for (int i = 0; i < dev->prof_buttons; i++) {
    char now[48];
    char factory[48];
    char want[48];

    binding_name(bytes + OFF_BUTTONS + 4 * i, now, sizeof now);
    binding_name(dev->prof_rom + OFF_BUTTONS + 4 * i, factory, sizeof factory);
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
