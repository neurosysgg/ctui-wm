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

void ctui_wm_hidppview_clear(CTUI_WM_HIDPPVIEW *view) {
  for (int i = 0; i < view->count; i++) {
    free(view->mice[i].serial);
    free(view->mice[i].name);
  }

  view->count = 0;
}

static CTUI_WM_HIDPPVIEW_MOUSE *shown(CTUI_WM_HIDPPVIEW *view) {
  return view->at < view->count ? &view->mice[view->at] : NULL;
}

static int read_ints(const CTUI_JSON *array, int *out, int cap) {
  int total = 0;
  for (int i = 0; array && array->type == CTUI_JSON_ARRAY && i < array->count &&
                  total < cap;
       i++) {
    out[total++] = ctui_json_int(&array->items[i], 0);
  }

  return total;
}

int ctui_wm_hidppview_load(CTUI_WM_HIDPPVIEW *view, const CTUI_JSON *msg) {
  const CTUI_JSON *body = ctui_json_get(msg, "battery");
  if (!body || body->type != CTUI_JSON_OBJECT) {
    return 0;
  }

  /* stay on the mouse shown, wherever it is now */
  char was[64] = "";
  if (shown(view)) {
    snprintf(was, sizeof was, "%s", shown(view)->serial);
  }

  ctui_wm_hidppview_clear(view);
  const CTUI_JSON *extras = ctui_json_get(body, "extras");

  for (int i = 0; extras && extras->type == CTUI_JSON_ARRAY &&
                  i < extras->count && view->count < CTUI_WM_HIDPPVIEW_MAX;
       i++) {
    const CTUI_JSON *x = &extras->items[i];
    const CTUI_JSON *json = ctui_json_get(x, "mouse");

    if (strcmp(ctui_json_str(ctui_json_get(x, "widget"), ""), "hidpp") ||
        !json) {
      continue;
    }

    CTUI_WM_HIDPPVIEW_MOUSE *mouse = &view->mice[view->count++];
    mouse->serial = strdup(ctui_json_str(ctui_json_get(x, "serial"), ""));
    mouse->name = strdup(ctui_json_str(ctui_json_get(json, "name"), "mouse"));
    mouse->online = ctui_json_bool(ctui_json_get(json, "online"), 0);
    mouse->onboard =
        strcmp(ctui_json_str(ctui_json_get(json, "mode"), ""), "onboard") == 0;
    mouse->profile = ctui_json_int(ctui_json_get(json, "profile"), 0);
    mouse->dpi = ctui_json_int(ctui_json_get(json, "dpi"), 0);
    mouse->dpi_min = ctui_json_int(ctui_json_get(json, "dpi_min"), 0);
    mouse->dpi_max = ctui_json_int(ctui_json_get(json, "dpi_max"), 0);
    mouse->rate = ctui_json_int(ctui_json_get(json, "rate"), 0);
    mouse->lod = ctui_json_int(ctui_json_get(json, "lod"), -1);
    mouse->rate_n = read_ints(ctui_json_get(json, "rates"), mouse->rates, 8);
    mouse->preset_n =
        read_ints(ctui_json_get(json, "presets"), mouse->presets, 8);
    mouse->lights = ctui_json_bool(ctui_json_get(json, "lights"), 0);
    mouse->light = ctui_json_int(ctui_json_get(json, "light"), -2);
    mouse->led_n = read_ints(ctui_json_get(json, "leds"), mouse->leds, 16);
  }

  const char *want = view->want ? view->want : was;
  if (shown(view) && view->led >= shown(view)->led_n) {
    view->led = 0;
  }

  view->at = view->at < view->count ? view->at : 0;
  for (int i = 0; *want && i < view->count; i++) {
    if (strcmp(view->mice[i].serial, want) == 0) {
      view->at = i;
      free(view->want); /* found: from now on, whatever is shown */
      view->want = NULL;
      break;
    }
  }

  return 1;
}

static void add_hit(CTUI_WM_HIDPPVIEW *view, int row, int col0, int col1,
                    CTUI_WM_HIDPPVIEW_WHAT what, int index) {
  if (view->hit_count < CTUI_WM_HIDPPVIEW_MAX_HITS && col1 > col0) {
    view->hits[view->hit_count++] = (CTUI_WM_HIDPPVIEW_HIT){
        .row = row, .col0 = col0, .col1 = col1, .what = what, .index = index};
  }
}

#define LABEL_W 6 /* "rate  " */

/* "1k" for 1000 Hz, "125" for 125 */
static void rate_label(int hz, char *out, size_t cap) {
  if (hz >= 1000 && hz % 1000 == 0) {
    snprintf(out, cap, "%dk", hz / 1000);
  }

  else {
    snprintf(out, cap, "%d", hz);
  }
}

/* a choice at col: lit when on, a hit when live; the next col */
static int choice(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                  CTUI_WM_HIDPPVIEW *view, int row, int col, const char *text,
                  int on, int live, CTUI_WM_HIDPPVIEW_WHAT what, int index) {
  int w = (int)strlen(text);
  if (col + w > self->w) {
    return col;
  }

  ctui_widget_puts_cut(self, comp, row, col, text, w,
                       on     ? view->sel_fg
                       : live ? view->fg
                              : view->dim_fg,
                       view->bg);
  if (live) {
    add_hit(view, row, col, col + w, what, index);
  }

  return col + w + 2;
}

static void label(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                  CTUI_WM_HIDPPVIEW *view, int row, const char *text, int sel) {
  ctui_widget_puts_cut(self, comp, row, 0, text, LABEL_W - 1,
                       sel ? view->sel_fg : view->dim_fg, view->bg);
}

/* the light a choice sets: -2 the mouse's, -1 off, the accent */
static int light_value(const CTUI_WM_HIDPPVIEW *view, int i) {
  return i == 0 ? -2 : i == 1 ? -1 : view->accent;
}

/* the choice lit for `mouse`'s light, or -1 (a colour that isn't the accent) */
static int light_index(const CTUI_WM_HIDPPVIEW *view,
                       const CTUI_WM_HIDPPVIEW_MOUSE *mouse) {
  for (int i = 0; i < 3; i++) {
    if (light_value(view, i) == mouse->light) {
      return i;
    }
  }

  return -1;
}

/* what paint choice i sets: -2 as the light, -1 off, a swatch, the accent */
static int paint_value(const CTUI_WM_HIDPPVIEW *view, int i) {
  return i == 0           ? -2
         : i == 1         ? -1
         : i < PAINTS - 1 ? SWATCHES[i - 2]
                          : view->accent;
}

/* the paint choice lit for the picked LED, or -1 (another colour) */
static int paint_index(const CTUI_WM_HIDPPVIEW *view,
                       const CTUI_WM_HIDPPVIEW_MOUSE *mouse) {
  if (view->led >= mouse->led_n) {
    return -1;
  }

  for (int i = 0; i < PAINTS; i++) {
    if (paint_value(view, i) == mouse->leds[view->led]) {
      return i;
    }
  }

  return -1;
}

/* whether the keys skip row `row_at` for `mouse` */
static int row_hidden(const CTUI_WM_HIDPPVIEW_MOUSE *mouse, int row_at) {
  return (row_at == HIDPPVIEW_ROW_LOD && mouse->lod < 0) ||
         (row_at == HIDPPVIEW_ROW_LIGHT && !mouse->lights) ||
         ((row_at == HIDPPVIEW_ROW_LEDS || row_at == HIDPPVIEW_ROW_PAINT) &&
          (!mouse->lights || !mouse->led_n));
}

/* a two-cell swatch at col in rgb: ▣▣ when picked, ██ else */
static void swatch(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   const CTUI_WM_HIDPPVIEW *view, int row, int col, int rgb,
                   int picked) {
  uint32_t glyph = picked ? 0x25a3 : 0x2588; /* ▣ / █ */
  for (int i = 0; i < 2; i++) {
    ctui_widget_putc_rgb_fg(
        self, comp, row, col + i, glyph, (unsigned char)(rgb >> 16),
        (unsigned char)(rgb >> 8), (unsigned char)rgb, view->bg);
  }
}

/* leds  ██ ██ ▣▣ ...: each LED as it shows (as the light: the light's
 * colour; nothing lit: ··), the picked one ▣▣; then paint same off ██ ... */
static int render_leds(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_HIDPPVIEW *view,
                       const CTUI_WM_HIDPPVIEW_MOUSE *mouse, int row,
                       int live) {
  label(self, comp, view, row, "leds", view->row == HIDPPVIEW_ROW_LEDS);
  for (int i = 0; i < mouse->led_n; i++) {
    int col = LABEL_W + i * 3;
    if (col + 2 > self->w) {
      break;
    }

    int colour = mouse->leds[i] == -2 ? mouse->light : mouse->leds[i];
    if (colour >= 0) {
      swatch(self, comp, view, row, col, colour, i == view->led);
    }

    else {
      ctui_widget_puts(self, comp, row, col, i == view->led ? "▣▣" : "··",
                       i == view->led ? view->sel_fg : view->dim_fg, view->bg);
    }

    if (live) {
      add_hit(view, row, col, col + 2, CTUI_WM_HIDPPVIEW_LED, i);
    }
  }

  if (++row >= self->h) {
    return row;
  }

  label(self, comp, view, row, "paint", view->row == HIDPPVIEW_ROW_PAINT);
  int lit = paint_index(view, mouse);
  int col = LABEL_W;
  static const char *const WORDS[] = {"same", "off"};

  for (int i = 0; i < 2; i++) {
    int w = (int)strlen(WORDS[i]);
    if (col + w > self->w) {
      return row;
    }

    ctui_widget_puts(self, comp, row, col, WORDS[i],
                     lit == i ? view->sel_fg
                     : live   ? view->fg
                              : view->dim_fg,
                     view->bg);
    if (live) {
      add_hit(view, row, col, col + w, CTUI_WM_HIDPPVIEW_PAINT, i);
    }

    col += w + (i ? 2 : 1);
  }

  for (int i = 2; i < PAINTS && col + 2 <= self->w; i++, col += 3) {
    swatch(self, comp, view, row, col, paint_value(view, i), lit == i);
    if (live) {
      add_hit(view, row, col, col + 2, CTUI_WM_HIDPPVIEW_PAINT, i);
    }
  }

  return row;
}

void ctui_wm_hidppview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_HIDPPVIEW *view = self->widget_data;
  view->hit_count = 0;
  const CTUI_LOOK *look = ctui_drawn_look();

  if (look) {
    const unsigned char *accent = look->color[CTUI_LOOK_ACCENT];
    view->accent = accent[0] << 16 | accent[1] << 8 | accent[2];
  }

  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  const CTUI_WM_HIDPPVIEW_MOUSE *mouse = shown(view);
  if (!mouse) {
    ctui_widget_puts_cut(self, comp, 0, 0, "no mice found", self->w,
                         view->dim_fg, view->bg);
    return;
  }

  int live = mouse->online;
  /* PRO X 2 (1/2)                          host  onboard 1 */
  char right[32];

  if (mouse->onboard && mouse->profile) {
    snprintf(right, sizeof right, "onboard %d", mouse->profile);
  }

  else {
    snprintf(right, sizeof right, "onboard");
  }

  int right_w = live ? 6 + (int)strlen(right) : 6;
  int col = ctui_widget_puts_cut(self, comp, 0, 0, mouse->name,
                                 self->w - right_w - 1, view->fg, view->bg);

  if (view->count > 1) {
    char count_text[16];
    snprintf(count_text, sizeof count_text, " %d/%d", view->at + 1,
             view->count);
    ctui_widget_puts_cut(self, comp, 0, col, count_text,
                         self->w - right_w - 1 - col, view->dim_fg, view->bg);
  }

  if (!live) {
    ctui_widget_puts(self, comp, 0, self->w - 6, "asleep", view->dim_fg,
                     view->bg);
  }

  else {
    int sel = view->row == HIDPPVIEW_ROW_MODE;
    int col_at = self->w - right_w;

    col_at = choice(self, comp, view, 0, col_at, "host", !mouse->onboard, 1,
                    CTUI_WM_HIDPPVIEW_HOST, 0);
    choice(self, comp, view, 0, col_at, right, mouse->onboard, 1,
           CTUI_WM_HIDPPVIEW_ONBOARD, 0);

    if (sel) {
      ctui_widget_puts(self, comp, 0, self->w - right_w - 2, "›", view->sel_fg,
                       view->bg);
    }
  }

  int row = 1 + (self->h > 4);
  if (row >= self->h) {
    return;
  }

  /* dpi   ‹ 1600 ›   400  800  1600 ... */
  label(self, comp, view, row, "dpi", view->row == HIDPPVIEW_ROW_DPI);
  col = LABEL_W;
  char val[16];

  snprintf(val, sizeof val, "%5d", mouse->dpi);
  ctui_widget_puts(self, comp, row, col, "‹",
                   live ? view->sel_fg : view->dim_fg, view->bg);

  if (live) {
    add_hit(view, row, col, col + 2, CTUI_WM_HIDPPVIEW_DPI_DOWN, 0);
  }

  col += 2;
  ctui_widget_puts_cut(self, comp, row, col, val, 5,
                       live ? view->fg : view->dim_fg, view->bg);

  if (live) {
    add_hit(view, row, col, col + 5, CTUI_WM_HIDPPVIEW_DPI, 0);
  }

  col += 6;
  ctui_widget_puts(self, comp, row, col, "›",
                   live ? view->sel_fg : view->dim_fg, view->bg);

  if (live) {
    add_hit(view, row, col, col + 2, CTUI_WM_HIDPPVIEW_DPI_UP, 0);
  }

  col += 4;
  for (int i = 0; i < mouse->preset_n; i++) {
    char path[16];
    snprintf(path, sizeof path, "%d", mouse->presets[i]);
    col = choice(self, comp, view, row, col, path,
                 mouse->presets[i] == mouse->dpi, live,
                 CTUI_WM_HIDPPVIEW_PRESET, i);
  }

  if (++row >= self->h) {
    return;
  }

  /* rate  125  250  500  1k ... */
  label(self, comp, view, row, "rate", view->row == HIDPPVIEW_ROW_RATE);
  col = LABEL_W;

  for (int i = 0; i < mouse->rate_n; i++) {
    char rest[16];
    rate_label(mouse->rates[i], rest, sizeof rest);
    col =
        choice(self, comp, view, row, col, rest, mouse->rates[i] == mouse->rate,
               live, CTUI_WM_HIDPPVIEW_RATE, i);
  }

  if (mouse->rate_n && col + 2 < self->w) {
    ctui_widget_puts_cut(self, comp, row, col, "Hz", self->w - col,
                         view->dim_fg, view->bg);
  }

  if (mouse->lod >= 0) {
    if (++row >= self->h) {
      return;
    }

    /* lift  low  medium  high */
    label(self, comp, view, row, "lift", view->row == HIDPPVIEW_ROW_LOD);
    col = LABEL_W;

    for (int i = 0; i < 3; i++) {
      col = choice(self, comp, view, row, col, LODS[i], mouse->lod == i, live,
                   CTUI_WM_HIDPPVIEW_LOD, i);
    }
  }

  if (!mouse->lights || ++row >= self->h) {
    return;
  }

  /* light mouse  off  accent  [#rrggbb] */
  label(self, comp, view, row, "light", view->row == HIDPPVIEW_ROW_LIGHT);
  col = LABEL_W;
  int lit = light_index(view, mouse);

  for (int i = 0; i < 3; i++) {
    col = choice(self, comp, view, row, col, LIGHTS[i], lit == i, live,
                 CTUI_WM_HIDPPVIEW_LIGHT, i);
  }

  if (lit < 0 && mouse->light >= 0) {
    char hex[8];
    snprintf(hex, sizeof hex, "#%06x", (unsigned)mouse->light);
    choice(self, comp, view, row, col, hex, 1, 0, CTUI_WM_HIDPPVIEW_LIGHT, 3);
  }

  if (mouse->led_n && ++row < self->h) {
    render_leds(self, comp, view, mouse, row, live);
  }
}

/* {"cmd":"mouse","serial","action":"set",<what>} */
static int set_cmd(const CTUI_WM_HIDPPVIEW_MOUSE *mouse, const char *what,
                   char *out, size_t cap) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"cmd\":\"mouse\",\"serial\":");
  ctui_json_quote(&buf, mouse->serial);
  ctui_buf_printf(&buf, ",\"action\":\"set\",%s}", what);

  return ctui_buf_move(&buf, out, cap);
}

static int onboard_cmd(const CTUI_WM_HIDPPVIEW_MOUSE *mouse, char *out,
                       size_t cap) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"cmd\":\"mouse\",\"action\":\"onboard\","
                        "\"serial\":");
  ctui_json_quote(&buf, mouse->serial);
  ctui_buf_add(&buf, "}", 1);

  return ctui_buf_move(&buf, out, cap);
}

static int dpi_step_cmd(const CTUI_WM_HIDPPVIEW_MOUSE *mouse, int dir,
                        char *out, size_t cap) {
  char path[32];
  snprintf(path, sizeof path, "\"dpi_step\":%d", dir < 0 ? -1 : 1);
  return set_cmd(mouse, path, out, cap);
}

static int int_cmd(const CTUI_WM_HIDPPVIEW_MOUSE *mouse, const char *key,
                   int value, char *out, size_t cap) {
  char path[48];
  snprintf(path, sizeof path, "\"%s\":%d", key, value);
  return set_cmd(mouse, path, out, cap);
}

static int light_cmd(const CTUI_WM_HIDPPVIEW *view,
                     const CTUI_WM_HIDPPVIEW_MOUSE *mouse, int i, char *out,
                     size_t cap) {
  if (i < 0 || i > 2 || light_value(view, i) == mouse->light) {
    return 0;
  }

  return int_cmd(mouse, "light", light_value(view, i), out, cap);
}

/* the picked LED painted with choice i */
static int paint_cmd(const CTUI_WM_HIDPPVIEW *view,
                     const CTUI_WM_HIDPPVIEW_MOUSE *mouse, int i, char *out,
                     size_t cap) {
  if (i < 0 || i >= PAINTS || view->led >= mouse->led_n ||
      paint_value(view, i) == mouse->leds[view->led]) {
    return 0;
  }

  char path[48];
  snprintf(path, sizeof path, "\"led\":[%d,%d]", view->led,
           paint_value(view, i));
  return set_cmd(mouse, path, out, cap);
}

static void step_led(CTUI_WM_HIDPPVIEW *view,
                     const CTUI_WM_HIDPPVIEW_MOUSE *mouse, int step) {
  if (mouse->led_n) {
    view->led =
        ((view->led + step) % mouse->led_n + mouse->led_n) % mouse->led_n;
  }
}

static int mode_cmd(const CTUI_WM_HIDPPVIEW_MOUSE *mouse, int onboard,
                    char *out, size_t cap) {
  if (onboard == mouse->onboard) {
    return 0;
  }

  return onboard ? onboard_cmd(mouse, out, cap)
                 : set_cmd(mouse, "\"host\":1", out, cap);
}

static int rate_index(const CTUI_WM_HIDPPVIEW_MOUSE *mouse) {
  for (int i = 0; i < mouse->rate_n; i++) {
    if (mouse->rates[i] == mouse->rate) {
      return i;
    }
  }

  return 0;
}

static void step_mouse(CTUI_WM_HIDPPVIEW *view, int step) {
  if (view->count) {
    view->at = ((view->at + step) % view->count + view->count) % view->count;
  }
}

int ctui_wm_hidppview_mouse(CTUI_WM_HIDPPVIEW *view, int row, int col,
                            int wheel, char *out, size_t cap) {
  CTUI_WM_HIDPPVIEW_MOUSE *mouse = shown(view);
  if (!mouse) {
    return 0;
  }

  for (int h = 0; h < view->hit_count; h++) {
    const CTUI_WM_HIDPPVIEW_HIT *hit = &view->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }

    switch (hit->what) {
    case CTUI_WM_HIDPPVIEW_HOST:
    case CTUI_WM_HIDPPVIEW_ONBOARD:
      view->row = HIDPPVIEW_ROW_MODE;
      return wheel ? 0
                   : mode_cmd(mouse, hit->what == CTUI_WM_HIDPPVIEW_ONBOARD,
                              out, cap);
    case CTUI_WM_HIDPPVIEW_DPI_DOWN:
    case CTUI_WM_HIDPPVIEW_DPI_UP:
    case CTUI_WM_HIDPPVIEW_DPI:
      view->row = HIDPPVIEW_ROW_DPI;
      if (wheel) {
        return dpi_step_cmd(mouse, wheel, out, cap);
      }

      if (hit->what == CTUI_WM_HIDPPVIEW_DPI) {
        return 0;
      }

      return dpi_step_cmd(mouse, hit->what == CTUI_WM_HIDPPVIEW_DPI_UP ? 1 : -1,
                          out, cap);
    case CTUI_WM_HIDPPVIEW_PRESET:
      view->row = HIDPPVIEW_ROW_DPI;
      if (wheel) {
        return dpi_step_cmd(mouse, wheel, out, cap);
      }

      return int_cmd(mouse, "dpi", mouse->presets[hit->index], out, cap);
    case CTUI_WM_HIDPPVIEW_RATE: {
      view->row = HIDPPVIEW_ROW_RATE;
      int i = wheel ? rate_index(mouse) + wheel : hit->index;

      if (i < 0 || i >= mouse->rate_n || mouse->rates[i] == mouse->rate) {
        return 0;
      }

      return int_cmd(mouse, "rate", mouse->rates[i], out, cap);
    }

    case CTUI_WM_HIDPPVIEW_LOD: {
      view->row = HIDPPVIEW_ROW_LOD;
      int i = wheel ? mouse->lod + wheel : hit->index;

      if (i < 0 || i > 2 || i == mouse->lod) {
        return 0;
      }

      return int_cmd(mouse, "lod", i, out, cap);
    }

    case CTUI_WM_HIDPPVIEW_LIGHT: {
      view->row = HIDPPVIEW_ROW_LIGHT;
      int at = light_index(view, mouse);
      return light_cmd(view, mouse,
                       wheel ? (at < 0 ? 2 : at) + wheel : hit->index, out,
                       cap);
    }

    case CTUI_WM_HIDPPVIEW_LED:
      view->row = HIDPPVIEW_ROW_LEDS;
      if (wheel) {
        step_led(view, mouse, -wheel);
      }

      else {
        view->led = hit->index;
      }

      return 0;
    case CTUI_WM_HIDPPVIEW_PAINT: {
      view->row = HIDPPVIEW_ROW_PAINT;
      int at = paint_index(view, mouse);
      return paint_cmd(view, mouse,
                       wheel ? (at < 0 ? 0 : at) - wheel : hit->index, out,
                       cap);
    }
    }
  }

  /* the wheel anywhere on the first row: the other mice */
  if (wheel && row == 0) {
    step_mouse(view, -wheel);
  }

  return 0;
}

int ctui_wm_hidppview_key(CTUI_WM_HIDPPVIEW *view, int type, uint32_t ch,
                          char *out, size_t cap) {
  CTUI_WM_HIDPPVIEW_MOUSE *mouse = shown(view);
  if (!mouse) {
    return 0;
  }

  if (type == CTUI_KEY_UP || type == CTUI_KEY_DOWN) {
    int count = type == CTUI_KEY_DOWN ? 1 : -1;
    do {
      view->row = ((view->row + count) % HIDPPVIEW_ROWS + HIDPPVIEW_ROWS) %
                  HIDPPVIEW_ROWS;
    } while (row_hidden(mouse, view->row));

    return 0;
  }

  if (type == CTUI_KEY_TAB || type == CTUI_KEY_BACKTAB) {
    step_mouse(view, type == CTUI_KEY_TAB ? 1 : -1);
    return 0;
  }

  if (!mouse->online) {
    return 0;
  }

  int act = type == CTUI_KEY_ENTER || (type == CTUI_KEY_CHAR && ch == ' ');
  int step = type == CTUI_KEY_RIGHT ? 1 : type == CTUI_KEY_LEFT ? -1 : 0;

  switch (view->row) {
  case HIDPPVIEW_ROW_MODE:
    return act || step ? mode_cmd(mouse, !mouse->onboard, out, cap) : 0;
  case HIDPPVIEW_ROW_DPI:
    return step ? dpi_step_cmd(mouse, step, out, cap) : 0;
  case HIDPPVIEW_ROW_RATE: {
    int i = rate_index(mouse) + step;
    return step && i >= 0 && i < mouse->rate_n
               ? int_cmd(mouse, "rate", mouse->rates[i], out, cap)
               : 0;
  }

  case HIDPPVIEW_ROW_LIGHT: {
    int at = light_index(view, mouse);
    return step ? light_cmd(view, mouse, (at < 0 ? 2 : at) + step, out, cap)
                : 0;
  }

  case HIDPPVIEW_ROW_LEDS:
    step_led(view, mouse, step);
    return 0;
  case HIDPPVIEW_ROW_PAINT: {
    int at = paint_index(view, mouse);
    return step ? paint_cmd(view, mouse, (at < 0 ? 0 : at) + step, out, cap)
                : 0;
  }

  default: {
    int i = mouse->lod + step;
    return step && i >= 0 && i <= 2 ? int_cmd(mouse, "lod", i, out, cap) : 0;
  }
  }
}

/* --- the widget --- */

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_HIDPPVIEW *view = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;
  int wheel = mouse->action == CTUI_MOUSE_SCROLL_UP     ? 1
              : mouse->action == CTUI_MOUSE_SCROLL_DOWN ? -1
                                                        : 0;

  if (!ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  int row = mouse->row - self->y;
  int col = mouse->col - self->x;

  for (int h = 0; h < view->hit_count; h++) {
    const CTUI_WM_HIDPPVIEW_HIT *hit = &view->hits[h];
    if (row == hit->row && col >= hit->col0 && col < hit->col1 &&
        hit->what != CTUI_WM_HIDPPVIEW_DPI) {
      /* (the value: its wheel) */
      ctui_pointer_shape("pointer");
    }
  }

  if (!wheel && (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0)) {
    return 0;
  }

  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_hidppview_mouse(view, mouse->row - self->y, mouse->col - self->x,
                              wheel, cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  return 1;
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_HIDPPVIEW *view = self->widget_data;
  CTUI_KEYPRESS_EVENT_DATA *keypress = event->event_data;

  if (keypress->type == CTUI_KEY_ESC) {
    return 0; /* the popup's */
  }

  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_hidppview_key(view, keypress->type, keypress->ch, cmd,
                            sizeof cmd)) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  return 1;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_HIDPPVIEW *view = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_hidppview_clear(view);
    return 1;
  }

  return ctui_wm_hidppview_load(view, msg);
}

static void setup(CTUI_WIDGET *self) {
  CTUI_WM_HIDPPVIEW *view = self->widget_data;
  view->conn = (CTUI_WM_HUBCONN){
      .role = "battery", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* the hand */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
  ctui_wm_hubconn_start(&view->conn);
}

CTUI_WIDGET *ctui_wm_hidppview_build(const CTUI_JSON *section, char *err,
                                     size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_HIDPPVIEW *view = malloc(sizeof *view);
  *view = ctui_wm_hidppview_make();
  const char *arg = ctui_json_str(ctui_json_get(section, "arg"), "");

  view->want = *arg ? strdup(arg) : NULL;
  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->dim_fg = ctui_wm_color(ctui_json_get(section, "dim_fg"), view->dim_fg);
  view->sel_fg = ctui_wm_color(ctui_json_get(section, "sel_fg"), view->sel_fg);
  CTUI_WIDGET *widget = malloc(sizeof *widget);

  *widget = ctui_widget_make(0, 0, 0, 0, view, ctui_wm_hidppview_render, NULL);
  ctui_wm_after_init(widget, setup);
  return widget;
}
