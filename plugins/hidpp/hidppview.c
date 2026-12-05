/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "hidppview.h"

#include "look/drawn.h"
#include "widgets/runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const LODS[] = {"low", "medium", "high"};
/* the light row's choices, in order: what each sets */
static const char *const LIGHTS[] = {"mouse", "off", "accent"};
#define LIGHT_ACCENT_FALLBACK 0xffffff
/* the paint row's swatches (wiz's), after "same" and "off", before the
 * accent */
static const int SWATCHES[] = {0xff0000, 0xff6e00, 0xffd200, 0x00ff3c, 0x00dcff,
                               0x003cff, 0x9600ff, 0xff00aa, 0xffffff};
#define NSWATCHES (int)(sizeof SWATCHES / sizeof *SWATCHES)
#define PAINTS (2 + NSWATCHES + 1)

CTUI_WM_HIDPPVIEW ctui_wm_hidppview_make(void) {
  return (CTUI_WM_HIDPPVIEW){.fg = CTUI_COLOR_DEFAULT,
                             .bg = CTUI_COLOR_DEFAULT,
                             .dim_fg = CTUI_COLOR_BLUE,
                             .sel_fg = CTUI_COLOR_CYAN,
                             .accent = LIGHT_ACCENT_FALLBACK,
                             .conn = {.fd = -1}};
}

void ctui_wm_hidppview_clear(CTUI_WM_HIDPPVIEW *v) {
  for (int i = 0; i < v->count; i++) {
    free(v->mice[i].serial);
    free(v->mice[i].name);
  }
  v->count = 0;
}

static CTUI_WM_HIDPPVIEW_MOUSE *shown(CTUI_WM_HIDPPVIEW *v) {
  return v->at < v->count ? &v->mice[v->at] : NULL;
}

static int read_ints(const CTUI_JSON *a, int *out, int cap) {
  int n = 0;
  for (int i = 0; a && a->type == CTUI_JSON_ARRAY && i < a->count && n < cap;
       i++) {
    out[n++] = ctui_json_int(&a->items[i], 0);
  }
  return n;
}

int ctui_wm_hidppview_load(CTUI_WM_HIDPPVIEW *v, const CTUI_JSON *msg) {
  const CTUI_JSON *b = ctui_json_get(msg, "battery");
  if (!b || b->type != CTUI_JSON_OBJECT) {
    return 0;
  }
  /* stay on the mouse shown, wherever it is now */
  char was[64] = "";
  if (shown(v)) {
    snprintf(was, sizeof was, "%s", shown(v)->serial);
  }
  ctui_wm_hidppview_clear(v);
  const CTUI_JSON *xs = ctui_json_get(b, "extras");
  for (int i = 0; xs && xs->type == CTUI_JSON_ARRAY && i < xs->count &&
                  v->count < CTUI_WM_HIDPPVIEW_MAX;
       i++) {
    const CTUI_JSON *x = &xs->items[i];
    const CTUI_JSON *j = ctui_json_get(x, "mouse");
    if (strcmp(ctui_json_str(ctui_json_get(x, "widget"), ""), "hidpp") || !j) {
      continue;
    }
    CTUI_WM_HIDPPVIEW_MOUSE *m = &v->mice[v->count++];
    m->serial = strdup(ctui_json_str(ctui_json_get(x, "serial"), ""));
    m->name = strdup(ctui_json_str(ctui_json_get(j, "name"), "mouse"));
    m->online = ctui_json_bool(ctui_json_get(j, "online"), 0);
    m->onboard =
        strcmp(ctui_json_str(ctui_json_get(j, "mode"), ""), "onboard") == 0;
    m->profile = ctui_json_int(ctui_json_get(j, "profile"), 0);
    m->dpi = ctui_json_int(ctui_json_get(j, "dpi"), 0);
    m->dpi_min = ctui_json_int(ctui_json_get(j, "dpi_min"), 0);
    m->dpi_max = ctui_json_int(ctui_json_get(j, "dpi_max"), 0);
    m->rate = ctui_json_int(ctui_json_get(j, "rate"), 0);
    m->lod = ctui_json_int(ctui_json_get(j, "lod"), -1);
    m->rate_n = read_ints(ctui_json_get(j, "rates"), m->rates, 8);
    m->preset_n = read_ints(ctui_json_get(j, "presets"), m->presets, 8);
    m->lights = ctui_json_bool(ctui_json_get(j, "lights"), 0);
    m->light = ctui_json_int(ctui_json_get(j, "light"), -2);
    m->led_n = read_ints(ctui_json_get(j, "leds"), m->leds, 16);
  }
  const char *want = v->want ? v->want : was;
  if (shown(v) && v->led >= shown(v)->led_n) {
    v->led = 0;
  }
  v->at = v->at < v->count ? v->at : 0;
  for (int i = 0; *want && i < v->count; i++) {
    if (strcmp(v->mice[i].serial, want) == 0) {
      v->at = i;
      free(v->want); /* found: from now on, whatever is shown */
      v->want = NULL;
      break;
    }
  }
  return 1;
}

static void add_hit(CTUI_WM_HIDPPVIEW *v, int row, int col0, int col1,
                    CTUI_WM_HIDPPVIEW_WHAT what, int index) {
  if (v->hit_count < CTUI_WM_HIDPPVIEW_MAX_HITS && col1 > col0) {
    v->hits[v->hit_count++] = (CTUI_WM_HIDPPVIEW_HIT){
        .row = row, .col0 = col0, .col1 = col1, .what = what, .index = index};
  }
}

#define LABEL_W 6 /* "rate  " */

/* "1k" for 1000 Hz, "125" for 125 */
static void rate_label(int hz, char *out, size_t cap) {
  if (hz >= 1000 && hz % 1000 == 0) {
    snprintf(out, cap, "%dk", hz / 1000);
  } else {
    snprintf(out, cap, "%d", hz);
  }
}

/* a choice at col: lit when on, a hit when live; the next col */
static int choice(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                  CTUI_WM_HIDPPVIEW *v, int row, int col, const char *text,
                  int on, int live, CTUI_WM_HIDPPVIEW_WHAT what, int index) {
  int w = (int)strlen(text);
  if (col + w > self->w) {
    return col;
  }
  ctui_widget_puts_cut(self, comp, row, col, text, w,
                       on     ? v->sel_fg
                       : live ? v->fg
                              : v->dim_fg,
                       v->bg);
  if (live) {
    add_hit(v, row, col, col + w, what, index);
  }
  return col + w + 2;
}

static void label(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                  CTUI_WM_HIDPPVIEW *v, int row, const char *text, int sel) {
  ctui_widget_puts_cut(self, comp, row, 0, text, LABEL_W - 1,
                       sel ? v->sel_fg : v->dim_fg, v->bg);
}

/* the light a choice sets: -2 the mouse's, -1 off, the accent */
static int light_value(const CTUI_WM_HIDPPVIEW *v, int i) {
  return i == 0 ? -2 : i == 1 ? -1 : v->accent;
}

/* the choice lit for m's light, or -1 (a colour that isn't the accent) */
static int light_index(const CTUI_WM_HIDPPVIEW *v,
                       const CTUI_WM_HIDPPVIEW_MOUSE *m) {
  for (int i = 0; i < 3; i++) {
    if (light_value(v, i) == m->light) {
      return i;
    }
  }
  return -1;
}

/* what paint choice i sets: -2 as the light, -1 off, a swatch, the accent */
static int paint_value(const CTUI_WM_HIDPPVIEW *v, int i) {
  return i == 0           ? -2
         : i == 1         ? -1
         : i < PAINTS - 1 ? SWATCHES[i - 2]
                          : v->accent;
}

/* the paint choice lit for the picked LED, or -1 (another colour) */
static int paint_index(const CTUI_WM_HIDPPVIEW *v,
                       const CTUI_WM_HIDPPVIEW_MOUSE *m) {
  if (v->led >= m->led_n) {
    return -1;
  }
  for (int i = 0; i < PAINTS; i++) {
    if (paint_value(v, i) == m->leds[v->led]) {
      return i;
    }
  }
  return -1;
}

/* whether the keys skip row r for m */
static int row_hidden(const CTUI_WM_HIDPPVIEW_MOUSE *m, int r) {
  return (r == HIDPPVIEW_ROW_LOD && m->lod < 0) ||
         (r == HIDPPVIEW_ROW_LIGHT && !m->lights) ||
         ((r == HIDPPVIEW_ROW_LEDS || r == HIDPPVIEW_ROW_PAINT) &&
          (!m->lights || !m->led_n));
}

/* a two-cell swatch at col in rgb: ▣▣ when picked, ██ else */
static void swatch(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   const CTUI_WM_HIDPPVIEW *v, int row, int col, int rgb,
                   int picked) {
  uint32_t glyph = picked ? 0x25a3 : 0x2588; /* ▣ / █ */
  for (int i = 0; i < 2; i++) {
    ctui_widget_putc_rgb_fg(
        self, comp, row, col + i, glyph, (unsigned char)(rgb >> 16),
        (unsigned char)(rgb >> 8), (unsigned char)rgb, v->bg);
  }
}

/* leds  ██ ██ ▣▣ ...: each LED as it shows (as the light: the light's
 * colour; nothing lit: ··), the picked one ▣▣; then paint same off ██ ... */
static int render_leds(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_HIDPPVIEW *v, const CTUI_WM_HIDPPVIEW_MOUSE *m,
                       int row, int live) {
  label(self, comp, v, row, "leds", v->row == HIDPPVIEW_ROW_LEDS);
  for (int i = 0; i < m->led_n; i++) {
    int col = LABEL_W + i * 3;
    if (col + 2 > self->w) {
      break;
    }
    int c = m->leds[i] == -2 ? m->light : m->leds[i];
    if (c >= 0) {
      swatch(self, comp, v, row, col, c, i == v->led);
    } else {
      ctui_widget_puts(self, comp, row, col, i == v->led ? "▣▣" : "··",
                       i == v->led ? v->sel_fg : v->dim_fg, v->bg);
    }
    if (live) {
      add_hit(v, row, col, col + 2, CTUI_WM_HIDPPVIEW_LED, i);
    }
  }
  if (++row >= self->h) {
    return row;
  }
  label(self, comp, v, row, "paint", v->row == HIDPPVIEW_ROW_PAINT);
  int lit = paint_index(v, m);
  int col = LABEL_W;
  static const char *const WORDS[] = {"same", "off"};
  for (int i = 0; i < 2; i++) {
    int w = (int)strlen(WORDS[i]);
    if (col + w > self->w) {
      return row;
    }
    ctui_widget_puts(self, comp, row, col, WORDS[i],
                     lit == i ? v->sel_fg
                     : live   ? v->fg
                              : v->dim_fg,
                     v->bg);
    if (live) {
      add_hit(v, row, col, col + w, CTUI_WM_HIDPPVIEW_PAINT, i);
    }
    col += w + (i ? 2 : 1);
  }
  for (int i = 2; i < PAINTS && col + 2 <= self->w; i++, col += 3) {
    swatch(self, comp, v, row, col, paint_value(v, i), lit == i);
    if (live) {
      add_hit(v, row, col, col + 2, CTUI_WM_HIDPPVIEW_PAINT, i);
    }
  }
  return row;
}

void ctui_wm_hidppview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_HIDPPVIEW *v = self->widget_data;
  v->hit_count = 0;
  const CTUI_LOOK *look = ctui_drawn_look();
  if (look) {
    const unsigned char *a = look->color[CTUI_LOOK_ACCENT];
    v->accent = a[0] << 16 | a[1] << 8 | a[2];
  }
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  const CTUI_WM_HIDPPVIEW_MOUSE *m = shown(v);
  if (!m) {
    ctui_widget_puts_cut(self, comp, 0, 0, "no mice found", self->w, v->dim_fg,
                         v->bg);
    return;
  }
  int live = m->online;
  /* PRO X 2 (1/2)                          host  onboard 1 */
  char right[32];
  if (m->onboard && m->profile) {
    snprintf(right, sizeof right, "onboard %d", m->profile);
  } else {
    snprintf(right, sizeof right, "onboard");
  }
  int rw = live ? 6 + (int)strlen(right) : 6;
  int col = ctui_widget_puts_cut(self, comp, 0, 0, m->name, self->w - rw - 1,
                                 v->fg, v->bg);
  if (v->count > 1) {
    char n[16];
    snprintf(n, sizeof n, " %d/%d", v->at + 1, v->count);
    ctui_widget_puts_cut(self, comp, 0, col, n, self->w - rw - 1 - col,
                         v->dim_fg, v->bg);
  }
  if (!live) {
    ctui_widget_puts(self, comp, 0, self->w - 6, "asleep", v->dim_fg, v->bg);
  } else {
    int sel = v->row == HIDPPVIEW_ROW_MODE;
    int c = self->w - rw;
    c = choice(self, comp, v, 0, c, "host", !m->onboard, 1,
               CTUI_WM_HIDPPVIEW_HOST, 0);
    choice(self, comp, v, 0, c, right, m->onboard, 1, CTUI_WM_HIDPPVIEW_ONBOARD,
           0);
    if (sel) {
      ctui_widget_puts(self, comp, 0, self->w - rw - 2, "›", v->sel_fg, v->bg);
    }
  }

  int row = 1 + (self->h > 4);
  if (row >= self->h) {
    return;
  }
  /* dpi   ‹ 1600 ›   400  800  1600 ... */
  label(self, comp, v, row, "dpi", v->row == HIDPPVIEW_ROW_DPI);
  col = LABEL_W;
  char val[16];
  snprintf(val, sizeof val, "%5d", m->dpi);
  ctui_widget_puts(self, comp, row, col, "‹", live ? v->sel_fg : v->dim_fg,
                   v->bg);
  if (live) {
    add_hit(v, row, col, col + 2, CTUI_WM_HIDPPVIEW_DPI_DOWN, 0);
  }
  col += 2;
  ctui_widget_puts_cut(self, comp, row, col, val, 5, live ? v->fg : v->dim_fg,
                       v->bg);
  if (live) {
    add_hit(v, row, col, col + 5, CTUI_WM_HIDPPVIEW_DPI, 0);
  }
  col += 6;
  ctui_widget_puts(self, comp, row, col, "›", live ? v->sel_fg : v->dim_fg,
                   v->bg);
  if (live) {
    add_hit(v, row, col, col + 2, CTUI_WM_HIDPPVIEW_DPI_UP, 0);
  }
  col += 4;
  for (int i = 0; i < m->preset_n; i++) {
    char p[16];
    snprintf(p, sizeof p, "%d", m->presets[i]);
    col = choice(self, comp, v, row, col, p, m->presets[i] == m->dpi, live,
                 CTUI_WM_HIDPPVIEW_PRESET, i);
  }
  if (++row >= self->h) {
    return;
  }
  /* rate  125  250  500  1k ... */
  label(self, comp, v, row, "rate", v->row == HIDPPVIEW_ROW_RATE);
  col = LABEL_W;
  for (int i = 0; i < m->rate_n; i++) {
    char r[16];
    rate_label(m->rates[i], r, sizeof r);
    col = choice(self, comp, v, row, col, r, m->rates[i] == m->rate, live,
                 CTUI_WM_HIDPPVIEW_RATE, i);
  }
  if (m->rate_n && col + 2 < self->w) {
    ctui_widget_puts_cut(self, comp, row, col, "Hz", self->w - col, v->dim_fg,
                         v->bg);
  }
  if (m->lod >= 0) {
    if (++row >= self->h) {
      return;
    }
    /* lift  low  medium  high */
    label(self, comp, v, row, "lift", v->row == HIDPPVIEW_ROW_LOD);
    col = LABEL_W;
    for (int i = 0; i < 3; i++) {
      col = choice(self, comp, v, row, col, LODS[i], m->lod == i, live,
                   CTUI_WM_HIDPPVIEW_LOD, i);
    }
  }
  if (!m->lights || ++row >= self->h) {
    return;
  }
  /* light mouse  off  accent  [#rrggbb] */
  label(self, comp, v, row, "light", v->row == HIDPPVIEW_ROW_LIGHT);
  col = LABEL_W;
  int lit = light_index(v, m);
  for (int i = 0; i < 3; i++) {
    col = choice(self, comp, v, row, col, LIGHTS[i], lit == i, live,
                 CTUI_WM_HIDPPVIEW_LIGHT, i);
  }
  if (lit < 0 && m->light >= 0) {
    char hex[8];
    snprintf(hex, sizeof hex, "#%06x", (unsigned)m->light);
    choice(self, comp, v, row, col, hex, 1, 0, CTUI_WM_HIDPPVIEW_LIGHT, 3);
  }
  if (m->led_n && ++row < self->h) {
    render_leds(self, comp, v, m, row, live);
  }
}

/* {"cmd":"mouse","serial","action":"set",<what>} */
static int set_cmd(const CTUI_WM_HIDPPVIEW_MOUSE *m, const char *what,
                   char *out, size_t cap) {
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"mouse\",\"serial\":");
  ctui_json_quote(&b, m->serial);
  ctui_buf_printf(&b, ",\"action\":\"set\",%s}", what);
  return ctui_buf_move(&b, out, cap);
}

static int onboard_cmd(const CTUI_WM_HIDPPVIEW_MOUSE *m, char *out,
                       size_t cap) {
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"mouse\",\"action\":\"onboard\","
                      "\"serial\":");
  ctui_json_quote(&b, m->serial);
  ctui_buf_add(&b, "}", 1);
  return ctui_buf_move(&b, out, cap);
}

static int dpi_step_cmd(const CTUI_WM_HIDPPVIEW_MOUSE *m, int dir, char *out,
                        size_t cap) {
  char p[32];
  snprintf(p, sizeof p, "\"dpi_step\":%d", dir < 0 ? -1 : 1);
  return set_cmd(m, p, out, cap);
}

static int int_cmd(const CTUI_WM_HIDPPVIEW_MOUSE *m, const char *key, int value,
                   char *out, size_t cap) {
  char p[48];
  snprintf(p, sizeof p, "\"%s\":%d", key, value);
  return set_cmd(m, p, out, cap);
}

static int light_cmd(const CTUI_WM_HIDPPVIEW *v,
                     const CTUI_WM_HIDPPVIEW_MOUSE *m, int i, char *out,
                     size_t cap) {
  if (i < 0 || i > 2 || light_value(v, i) == m->light) {
    return 0;
  }
  return int_cmd(m, "light", light_value(v, i), out, cap);
}

/* the picked LED painted with choice i */
static int paint_cmd(const CTUI_WM_HIDPPVIEW *v,
                     const CTUI_WM_HIDPPVIEW_MOUSE *m, int i, char *out,
                     size_t cap) {
  if (i < 0 || i >= PAINTS || v->led >= m->led_n ||
      paint_value(v, i) == m->leds[v->led]) {
    return 0;
  }
  char p[48];
  snprintf(p, sizeof p, "\"led\":[%d,%d]", v->led, paint_value(v, i));
  return set_cmd(m, p, out, cap);
}

static void step_led(CTUI_WM_HIDPPVIEW *v, const CTUI_WM_HIDPPVIEW_MOUSE *m,
                     int d) {
  if (m->led_n) {
    v->led = ((v->led + d) % m->led_n + m->led_n) % m->led_n;
  }
}

static int mode_cmd(const CTUI_WM_HIDPPVIEW_MOUSE *m, int onboard, char *out,
                    size_t cap) {
  if (onboard == m->onboard) {
    return 0;
  }
  return onboard ? onboard_cmd(m, out, cap)
                 : set_cmd(m, "\"host\":1", out, cap);
}

static int rate_index(const CTUI_WM_HIDPPVIEW_MOUSE *m) {
  for (int i = 0; i < m->rate_n; i++) {
    if (m->rates[i] == m->rate) {
      return i;
    }
  }
  return 0;
}

static void step_mouse(CTUI_WM_HIDPPVIEW *v, int d) {
  if (v->count) {
    v->at = ((v->at + d) % v->count + v->count) % v->count;
  }
}

int ctui_wm_hidppview_mouse(CTUI_WM_HIDPPVIEW *v, int row, int col, int wheel,
                            char *out, size_t cap) {
  CTUI_WM_HIDPPVIEW_MOUSE *m = shown(v);
  if (!m) {
    return 0;
  }
  for (int h = 0; h < v->hit_count; h++) {
    const CTUI_WM_HIDPPVIEW_HIT *hit = &v->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }
    switch (hit->what) {
    case CTUI_WM_HIDPPVIEW_HOST:
    case CTUI_WM_HIDPPVIEW_ONBOARD:
      v->row = HIDPPVIEW_ROW_MODE;
      return wheel ? 0
                   : mode_cmd(m, hit->what == CTUI_WM_HIDPPVIEW_ONBOARD, out,
                              cap);
    case CTUI_WM_HIDPPVIEW_DPI_DOWN:
    case CTUI_WM_HIDPPVIEW_DPI_UP:
    case CTUI_WM_HIDPPVIEW_DPI:
      v->row = HIDPPVIEW_ROW_DPI;
      if (wheel) {
        return dpi_step_cmd(m, wheel, out, cap);
      }
      if (hit->what == CTUI_WM_HIDPPVIEW_DPI) {
        return 0;
      }
      return dpi_step_cmd(m, hit->what == CTUI_WM_HIDPPVIEW_DPI_UP ? 1 : -1,
                          out, cap);
    case CTUI_WM_HIDPPVIEW_PRESET:
      v->row = HIDPPVIEW_ROW_DPI;
      if (wheel) {
        return dpi_step_cmd(m, wheel, out, cap);
      }
      return int_cmd(m, "dpi", m->presets[hit->index], out, cap);
    case CTUI_WM_HIDPPVIEW_RATE: {
      v->row = HIDPPVIEW_ROW_RATE;
      int i = wheel ? rate_index(m) + wheel : hit->index;
      if (i < 0 || i >= m->rate_n || m->rates[i] == m->rate) {
        return 0;
      }
      return int_cmd(m, "rate", m->rates[i], out, cap);
    }
    case CTUI_WM_HIDPPVIEW_LOD: {
      v->row = HIDPPVIEW_ROW_LOD;
      int i = wheel ? m->lod + wheel : hit->index;
      if (i < 0 || i > 2 || i == m->lod) {
        return 0;
      }
      return int_cmd(m, "lod", i, out, cap);
    }
    case CTUI_WM_HIDPPVIEW_LIGHT: {
      v->row = HIDPPVIEW_ROW_LIGHT;
      int at = light_index(v, m);
      return light_cmd(v, m, wheel ? (at < 0 ? 2 : at) + wheel : hit->index,
                       out, cap);
    }
    case CTUI_WM_HIDPPVIEW_LED:
      v->row = HIDPPVIEW_ROW_LEDS;
      if (wheel) {
        step_led(v, m, -wheel);
      } else {
        v->led = hit->index;
      }
      return 0;
    case CTUI_WM_HIDPPVIEW_PAINT: {
      v->row = HIDPPVIEW_ROW_PAINT;
      int at = paint_index(v, m);
      return paint_cmd(v, m, wheel ? (at < 0 ? 0 : at) - wheel : hit->index,
                       out, cap);
    }
    }
  }
  /* the wheel anywhere on the first row: the other mice */
  if (wheel && row == 0) {
    step_mouse(v, -wheel);
  }
  return 0;
}

int ctui_wm_hidppview_key(CTUI_WM_HIDPPVIEW *v, int type, uint32_t ch,
                          char *out, size_t cap) {
  CTUI_WM_HIDPPVIEW_MOUSE *m = shown(v);
  if (!m) {
    return 0;
  }
  if (type == CTUI_KEY_UP || type == CTUI_KEY_DOWN) {
    int n = type == CTUI_KEY_DOWN ? 1 : -1;
    do {
      v->row =
          ((v->row + n) % HIDPPVIEW_ROWS + HIDPPVIEW_ROWS) % HIDPPVIEW_ROWS;
    } while (row_hidden(m, v->row));
    return 0;
  }
  if (type == CTUI_KEY_TAB || type == CTUI_KEY_BACKTAB) {
    step_mouse(v, type == CTUI_KEY_TAB ? 1 : -1);
    return 0;
  }
  if (!m->online) {
    return 0;
  }
  int act = type == CTUI_KEY_ENTER || (type == CTUI_KEY_CHAR && ch == ' ');
  int d = type == CTUI_KEY_RIGHT ? 1 : type == CTUI_KEY_LEFT ? -1 : 0;
  switch (v->row) {
  case HIDPPVIEW_ROW_MODE:
    return act || d ? mode_cmd(m, !m->onboard, out, cap) : 0;
  case HIDPPVIEW_ROW_DPI:
    return d ? dpi_step_cmd(m, d, out, cap) : 0;
  case HIDPPVIEW_ROW_RATE: {
    int i = rate_index(m) + d;
    return d && i >= 0 && i < m->rate_n
               ? int_cmd(m, "rate", m->rates[i], out, cap)
               : 0;
  }
  case HIDPPVIEW_ROW_LIGHT: {
    int at = light_index(v, m);
    return d ? light_cmd(v, m, (at < 0 ? 2 : at) + d, out, cap) : 0;
  }
  case HIDPPVIEW_ROW_LEDS:
    step_led(v, m, d);
    return 0;
  case HIDPPVIEW_ROW_PAINT: {
    int at = paint_index(v, m);
    return d ? paint_cmd(v, m, (at < 0 ? 0 : at) + d, out, cap) : 0;
  }
  default: {
    int i = m->lod + d;
    return d && i >= 0 && i <= 2 ? int_cmd(m, "lod", i, out, cap) : 0;
  }
  }
}

/* --- the widget --- */

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_HIDPPVIEW *v = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? 1
              : m->action == CTUI_MOUSE_SCROLL_DOWN ? -1
                                                    : 0;
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  int row = m->row - self->y, col = m->col - self->x;
  for (int h = 0; h < v->hit_count; h++) {
    const CTUI_WM_HIDPPVIEW_HIT *hit = &v->hits[h];
    if (row == hit->row && col >= hit->col0 && col < hit->col1 &&
        hit->what != CTUI_WM_HIDPPVIEW_DPI) { /* (the value: its wheel) */
      ctui_pointer_shape("pointer");
    }
  }
  if (!wheel && (m->action != CTUI_MOUSE_PRESS || m->button != 0)) {
    return 0;
  }
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_hidppview_mouse(v, m->row - self->y, m->col - self->x, wheel, cmd,
                              sizeof cmd)) {
    ctui_wm_hubconn_send(&v->conn, cmd);
  }
  return 1;
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_HIDPPVIEW *v = self->widget_data;
  CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (kp->type == CTUI_KEY_ESC) {
    return 0; /* the popup's */
  }
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_hidppview_key(v, kp->type, kp->ch, cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&v->conn, cmd);
  }
  return 1;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_HIDPPVIEW *v = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_hidppview_clear(v);
    return 1;
  }
  return ctui_wm_hidppview_load(v, msg);
}

static void setup(CTUI_WIDGET *self) {
  CTUI_WM_HIDPPVIEW *v = self->widget_data;
  v->conn = (CTUI_WM_HUBCONN){
      .role = "battery", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* the hand */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
  ctui_wm_hubconn_start(&v->conn);
}

CTUI_WIDGET *ctui_wm_hidppview_build(const CTUI_JSON *s, char *err,
                                     size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_HIDPPVIEW *v = malloc(sizeof *v);
  *v = ctui_wm_hidppview_make();
  const char *arg = ctui_json_str(ctui_json_get(s, "arg"), "");
  v->want = *arg ? strdup(arg) : NULL;
  v->fg = ctui_wm_color(ctui_json_get(s, "fg"), v->fg);
  v->bg = ctui_wm_color(ctui_json_get(s, "bg"), v->bg);
  v->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), v->dim_fg);
  v->sel_fg = ctui_wm_color(ctui_json_get(s, "sel_fg"), v->sel_fg);
  CTUI_WIDGET *w = malloc(sizeof *w);
  *w = ctui_widget_make(0, 0, 0, 0, v, ctui_wm_hidppview_render, NULL);
  ctui_wm_after_init(w, setup);
  return w;
}
