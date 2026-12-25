/* strdup() and ioctl(TIOCGWINSZ) aren't C11 */
#define _DEFAULT_SOURCE

#include "widgets/batview.h"

#include "base/winsize.h"

#include "look/drawn.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define GLYPH_CHARGING "⚡"
#define GLYPH_BLOCK "☕"

CTUI_WM_BATVIEW ctui_wm_batview_make(void) {
  return (CTUI_WM_BATVIEW){.fg = CTUI_COLOR_DEFAULT,
                           .bg = CTUI_COLOR_DEFAULT,
                           .dim_fg = CTUI_COLOR_BLUE,
                           .good_fg = CTUI_COLOR_GREEN,
                           .warn_fg = CTUI_COLOR_YELLOW,
                           .bad_fg = CTUI_COLOR_RED,
                           .empty = "no batteries",
                           .step = 5,
                           .conn = {.fd = -1}};
}

void ctui_wm_batview_clear(CTUI_WM_BATVIEW *view) {
  for (int i = 0; i < view->count; i++) {
    free(view->devices[i].name);
    free(view->devices[i].note);
    free(view->devices[i].widget);
    free(view->devices[i].arg);
  }

  for (int i = 0; i < view->profile_count; i++) {
    free(view->profiles[i]);
  }

  for (int i = 0; i < view->blocker_count; i++) {
    free(view->blockers[i]);
  }

  free(view->blockers);
  view->blockers = NULL;

  for (int i = 0; i < view->display_count; i++) {
    free(view->displays[i].name);
    free(view->displays[i].label);
  }

  free(view->displays);
  view->displays = NULL;
  view->display_count = 0;
  view->blocker_count = 0;
  view->block_available = view->block = 0;
  free(view->devices);
  free(view->profile);
  view->devices = NULL;
  view->profile = NULL;
  view->count = view->profile_count = 0;
  view->loaded = 0;
}

static void copy(char *dst, size_t cap, const CTUI_JSON *value) {
  snprintf(dst, cap, "%s", ctui_json_str(value, ""));
}

int ctui_wm_batview_load(CTUI_WM_BATVIEW *view, const CTUI_JSON *msg) {
  const CTUI_JSON *body = ctui_json_get(msg, "battery");
  if (!body || body->type != CTUI_JSON_OBJECT) {
    return 0;
  }

  ctui_wm_batview_clear(view);
  view->loaded = ctui_json_bool(ctui_json_get(body, "loaded"), 0);
  const CTUI_JSON *devs = ctui_json_get(body, "devices");

  if (devs && devs->type == CTUI_JSON_ARRAY && devs->count) {
    view->devices = calloc((size_t)devs->count, sizeof *view->devices);
    for (int i = 0; i < devs->count; i++) {
      const CTUI_JSON *json = &devs->items[i];
      CTUI_WM_BATVIEW_DEV *device = &view->devices[view->count++];

      copy(device->kind, sizeof device->kind, ctui_json_get(json, "kind"));
      copy(device->level, sizeof device->level, ctui_json_get(json, "level"));
      copy(device->state, sizeof device->state, ctui_json_get(json, "state"));
      copy(device->warning, sizeof device->warning,
           ctui_json_get(json, "warning"));
      device->name = strdup(ctui_json_str(ctui_json_get(json, "name"), ""));
      device->percent = ctui_json_int(ctui_json_get(json, "percent"), 0);
      device->time = ctui_json_llong(ctui_json_get(json, "time"), 0);
      device->supply = ctui_json_bool(ctui_json_get(json, "supply"), 0);
    }
  }

  /* plugins' extras, onto their batteries */
  const CTUI_JSON *extras = ctui_json_get(body, "extras");
  for (int i = 0;
       devs && extras && extras->type == CTUI_JSON_ARRAY && i < extras->count;
       i++) {
    const CTUI_JSON *x = &extras->items[i];
    const char *serial = ctui_json_str(ctui_json_get(x, "serial"), "");

    for (int k = 0; *serial && k < view->count; k++) {
      const char *value =
          ctui_json_str(ctui_json_get(&devs->items[k], "serial"), "");
      CTUI_WM_BATVIEW_DEV *dev = &view->devices[k];

      if (strcasecmp(value, serial) != 0 || dev->note) {
        continue;
      }

      dev->note = strdup(ctui_json_str(ctui_json_get(x, "note"), ""));
      const char *w = ctui_json_str(ctui_json_get(x, "widget"), "");

      dev->widget = *w ? strdup(w) : NULL;
      dev->arg = strdup(ctui_json_str(ctui_json_get(x, "arg"), ""));
      break;
    }
  }

  view->profile = strdup(ctui_json_str(ctui_json_get(body, "profile"), ""));
  const CTUI_JSON *profiles = ctui_json_get(body, "profiles");

  for (int i = 0;
       profiles && profiles->type == CTUI_JSON_ARRAY && i < profiles->count &&
       view->profile_count < CTUI_WM_BATVIEW_MAX_PROFILES;
       i++) {
    view->profiles[view->profile_count++] =
        strdup(ctui_json_str(&profiles->items[i], ""));
  }

  const CTUI_JSON *displays = ctui_json_get(body, "displays");
  if (displays && displays->type == CTUI_JSON_ARRAY && displays->count) {
    view->displays = calloc((size_t)displays->count, sizeof *view->displays);
    for (int i = 0; i < displays->count; i++) {
      const CTUI_JSON *json = &displays->items[i];
      CTUI_WM_BATVIEW_DISPLAY *display = &view->displays[view->display_count++];

      display->name = strdup(ctui_json_str(ctui_json_get(json, "name"), ""));
      display->label = strdup(ctui_json_str(ctui_json_get(json, "label"), ""));
      display->percent = ctui_json_int(ctui_json_get(json, "percent"), 0);
      display->light =
          strcmp(ctui_json_str(ctui_json_get(json, "kind"), ""), "light") == 0;
      display->on = ctui_json_bool(ctui_json_get(json, "on"), 1);
      display->online = ctui_json_bool(ctui_json_get(json, "online"), 1);
      unsigned rgb = 0xffffff;

      sscanf(ctui_json_str(ctui_json_get(json, "rgb"), "#ffffff"), "#%6x",
             &rgb);
      display->rgb[0] = (unsigned char)(rgb >> 16);
      display->rgb[1] = (unsigned char)(rgb >> 8);
      display->rgb[2] = (unsigned char)rgb;
    }
  }

  const CTUI_JSON *block = ctui_json_get(body, "block");
  view->block_available = ctui_json_bool(ctui_json_get(block, "available"), 0);
  view->block = ctui_json_bool(ctui_json_get(block, "on"), 0);
  const CTUI_JSON *others = ctui_json_get(block, "others");

  if (others && others->type == CTUI_JSON_ARRAY && others->count) {
    view->blockers = calloc((size_t)others->count, sizeof *view->blockers);
    for (int i = 0; i < others->count; i++) {
      CTUI_BUF line = {0};
      ctui_buf_printf(
          &line, "%s: %s",
          ctui_json_str(ctui_json_get(&others->items[i], "app"), ""),
          ctui_json_str(ctui_json_get(&others->items[i], "reason"), ""));
      view->blockers[view->blocker_count++] = line.s;
    }
  }

  return 1;
}

/* a device's glyph, and its pictogram in a look (drawn.h) into *picto */
static const char *glyph(const CTUI_WM_BATVIEW_DEV *dev,
                         CTUI_LOOK_PICTO *picto) {
  static const struct {
    const char *kind, *glyph;
    CTUI_LOOK_PICTO picto;
  } glyphs[] = {
      {"battery", "🔋", CTUI_LOOK_PICTO_BATTERY},
      {"ups", "🔌", CTUI_LOOK_PICTO_PLUG},
      {"mouse", "🖱", CTUI_LOOK_PICTO_MOUSE},
      {"keyboard", "⌨", CTUI_LOOK_PICTO_KEYBOARD},
      {"headset", "🎧", CTUI_LOOK_PICTO_HEADPHONES},
      {"headphones", "🎧", CTUI_LOOK_PICTO_HEADPHONES},
      {"phone", "📱", CTUI_LOOK_PICTO_PHONE},
      {"tablet", "📱", CTUI_LOOK_PICTO_PHONE},
      {"gaming-input", "🎮", CTUI_LOOK_PICTO_GAMEPAD},
      {"speakers", "🔈", CTUI_LOOK_PICTO_SPEAKER},
      {"pen", "✎", CTUI_LOOK_PICTO_PEN},
      {"touchpad", "▭", CTUI_LOOK_PICTO_TOUCHPAD},
  };
  for (size_t i = 0; i < sizeof glyphs / sizeof *glyphs; i++) {
    if (strcmp(dev->kind, glyphs[i].kind) == 0) {
      *picto = glyphs[i].picto;
      return glyphs[i].glyph;
    }
  }

  *picto = CTUI_LOOK_PICTO_BATTERY;
  return "▮";
}

static int charging(const CTUI_WM_BATVIEW_DEV *dev) {
  return strcmp(dev->state, "charging") == 0 ||
         strcmp(dev->state, "pending-charge") == 0;
}

static unsigned char tone(const CTUI_WM_BATVIEW *view,
                          const CTUI_WM_BATVIEW_DEV *dev) {
  if (strcmp(dev->warning, "critical") == 0 ||
      strcmp(dev->warning, "action") == 0 ||
      strcmp(dev->level, "critical") == 0) {
    return view->bad_fg;
  }

  if (strcmp(dev->warning, "low") == 0 || strcmp(dev->level, "low") == 0) {
    return view->warn_fg;
  }

  return charging(dev) ? view->good_fg : view->fg;
}

/* "55%", or the level for devices that only report one */
static void amount(const CTUI_WM_BATVIEW_DEV *dev, char *out, size_t cap) {
  if (dev->level[0]) {
    snprintf(out, cap, "%s", dev->level);
  }

  else {
    snprintf(out, cap, "%d%%", dev->percent);
  }
}

/* one row: 🔋 80%⚡  🖱 55% */
static void render_bar(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_BATVIEW *view) {
  int col = 0;
  if (view->block) {
    col += ctui_drawn_picto(self, comp, 0, 0, CTUI_LOOK_PICTO_CUP, 0, 0, 0,
                            GLYPH_BLOCK, self->w, view->warn_fg, view->bg);
  }

  for (int i = 0; i < view->count && col < self->w; i++) {
    const CTUI_WM_BATVIEW_DEV *device = &view->devices[i];
    col += col ? 2 : 0;
    CTUI_LOOK_PICTO picto;
    const char *glyph_text = glyph(device, &picto);
    /* a battery drawn shows its charge; a level alone ("high") none */
    col += ctui_drawn_picto(self, comp, 0, col, picto, device->percent,
                            device->level[0] ? 0 : 100, 0, glyph_text,
                            self->w - col, view->fg, view->bg);
    char buf[24];

    amount(device, buf, sizeof buf);
    col += 1;
    col += ctui_widget_puts_cut(self, comp, 0, col, buf, self->w - col,
                                tone(view, device), view->bg);

    if (charging(device)) {
      col += ctui_drawn_picto(self, comp, 0, col, CTUI_LOOK_PICTO_BOLT, 0, 0, 0,
                              GLYPH_CHARGING, self->w - col, view->good_fg,
                              view->bg);
    }
  }
}

static void add_hit(CTUI_WM_BATVIEW *view, int row, int col0, int col1,
                    CTUI_WM_BATVIEW_WHAT what, int index) {
  if (view->hit_count < CTUI_WM_BATVIEW_MAX_HITS && col1 > col0) {
    view->hits[view->hit_count++] = (CTUI_WM_BATVIEW_HIT){
        .row = row, .col0 = col0, .col1 = col1, .what = what, .index = index};
  }
}

/* the names' column: as wide as the widest, at most a third, so every
 * display's bar starts in the same column */
static int display_name_width(const CTUI_WIDGET *self,
                              const CTUI_WM_BATVIEW *view) {
  int w = 0;
  for (int i = 0; i < view->display_count; i++) {
    int width = ctui_utf8_width(view->displays[i].label);
    w = width > w ? width : w;
  }

  return w < self->w / 3 ? w : self->w / 3;
}

/* ☀ Lenovo G27qc ━━━━━━━──── 80%: the name gets its column (name_w), the
 * level a 4-wide field, the bar what's between */
static void render_display(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                           CTUI_WM_BATVIEW *view, int row, int i, int name_w) {
  const CTUI_WM_BATVIEW_DISPLAY *display = &view->displays[i];
  int lit = !display->light || (display->on && display->online);

  if (ctui_drawn_on()) {
    /* the sun, or the lamp in the light's colour (its glass clear: off) */
    CTUI_LOOK_CONTROL control = {
        .kind = CTUI_LOOK_CTL_PICTO,
        .picto = display->light ? CTUI_LOOK_PICTO_LAMP : CTUI_LOOK_PICTO_SUN,
        .flags = lit ? 0 : CTUI_LOOK_CTL_OFF,
        .tint = display->light
                    ? CTUI_LOOK_CTL_TINT | (uint32_t)display->rgb[0] << 16 |
                          (uint32_t)display->rgb[1] << 8 | display->rgb[2]
                    : 0};
    ctui_drawn_or_text(self, comp, row, 0, &control, CTUI_DRAWN_PICTO_COLS,
                       lit ? "●" : "○", 2, lit ? view->fg : view->dim_fg,
                       view->bg);
  }

  else if (!display->light) {
    ctui_widget_puts_cut(self, comp, row, 0, "☀", 1, view->fg, view->bg);
  }

  else if (lit) {
    /* ● in the light's own colour */
    ctui_widget_putc_rgb_fg(self, comp, row, 0, 0x25cf, display->rgb[0],
                            display->rgb[1], display->rgb[2], view->bg);
  }

  else {
    ctui_widget_puts_cut(self, comp, row, 0, "○", 1, view->dim_fg, view->bg);
  }

  /* the name after the glyph and a space: a drawn one is 2 cells */
  int next_x = ctui_drawn_on() ? CTUI_DRAWN_PICTO_COLS + 1 : 2;
  int name_end = next_x + ctui_widget_puts_cut(
                              self, comp, row, next_x, display->label, name_w,
                              lit ? view->fg : view->dim_fg, view->bg);

  if (display->light && display->online) {
    add_hit(view, row, 0, next_x - 1, CTUI_WM_BATVIEW_LIGHT_SWITCH, i);
  }

  if (display->light) {
    add_hit(view, row, next_x, name_end, CTUI_WM_BATVIEW_LIGHT_NAME, i);
  }

  char pct[8];
  snprintf(pct, sizeof pct, "%d%%", display->percent);
  const char *level = !display->light || lit ? pct
                      : display->online      ? "off"
                                             : "offline";
  ctui_widget_puts_cut(self, comp, row, self->w - (int)strlen(level), level,
                       (int)strlen(level), view->dim_fg, view->bg);
  int bar0 = next_x + name_w + 1;
  int bar = self->w - 5 - bar0;

  if (display->light && !display->online) {
    /* nothing to set: no bar, no wheel */
  }

  else if (bar >= 3) {
    int filled = lit ? (int)((double)bar * display->percent / 100 + 0.5) : 0;
    CTUI_LOOK_CONTROL slider = {.kind = CTUI_LOOK_CTL_SLIDER,
                                .value = lit ? display->percent : 0,
                                .max = 100,
                                .flags = lit ? 0 : CTUI_LOOK_CTL_OFF};
    int drawn = ctui_drawn_or_text(self, comp, row, bar0, &slider, bar, NULL,
                                   bar, view->fg, view->bg);

    for (int k = 0; k < bar && !drawn; k++) {
      ctui_widget_puts(self, comp, row, bar0 + k, k < filled ? "━" : "─",
                       k < filled ? view->good_fg : view->dim_fg, view->bg);
    }

    add_hit(view, row, bar0, bar0 + bar, CTUI_WM_BATVIEW_DISPLAY_BAR, i);
  }

  if (!display->light || display->online) {
    add_hit(view, row, 0, self->w, CTUI_WM_BATVIEW_DISPLAY_ROW, i);
  }
}

/* "power-saver" -> "saver" */
static const char *profile_label(const char *profile) {
  return strcmp(profile, "power-saver") == 0 ? "saver" : profile;
}

/* saver  balanced  performance */
static void render_profiles(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                            CTUI_WM_BATVIEW *view, int row) {
  int col = 0;
  for (int i = 0; i < view->profile_count && col < self->w; i++) {
    col += i ? 2 : 0;
    int active = strcmp(view->profiles[i], view->profile) == 0;
    int w = ctui_widget_puts_cut(
        self, comp, row, col, profile_label(view->profiles[i]), self->w - col,
        active ? view->good_fg : view->dim_fg, view->bg);

    if (w > 0) {
      add_hit(view, row, col, col + w, CTUI_WM_BATVIEW_PROFILE, i);
    }

    col += w;
  }
}

/* 🖱 Logitech PRO X 2      ▰▰▰▱▱  55% */
static void render_device(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_BATVIEW *view, int row, int index) {
  const CTUI_WM_BATVIEW_DEV *device = &view->devices[index];
  unsigned char fg = tone(view, device);
  CTUI_LOOK_PICTO picto;
  const char *glyph_text = glyph(device, &picto);
  ctui_drawn_picto(self, comp, row, 0, picto, device->percent,
                   device->level[0] ? 0 : 100, 0, glyph_text, 2, view->fg,
                   view->bg);
  /* right to left: the amount (4 wide, or the level), the bar, ⚡, time */
  char buf[24];
  amount(device, buf, sizeof buf);
  int len = (int)strlen(buf) > 4 ? (int)strlen(buf) : 4;
  int end = self->w - len;

  if (end < 3) {
    return;
  }

  ctui_widget_puts_cut(self, comp, row, self->w - (int)strlen(buf), buf, len,
                       fg, view->bg);
  if (!device->level[0] && end - 6 > 8) {
    end -= 6;
    int filled = (device->percent + 10) / 20;
    CTUI_LOOK_CONTROL gauge = {
        .kind = CTUI_LOOK_CTL_LEVEL, .value = device->percent, .max = 100};
    int drawn = ctui_drawn_or_text(self, comp, row, end, &gauge, 5, NULL, 5, fg,
                                   view->bg);

    for (int i = 0; i < 5 && !drawn; i++) {
      ctui_widget_puts(self, comp, row, end + i, i < filled ? "▰" : "▱",
                       i < filled ? fg : view->dim_fg, view->bg);
    }
  }

  if (charging(device) && end - 3 > 8) {
    end -= 3;
    ctui_drawn_picto(self, comp, row, end, CTUI_LOOK_PICTO_BOLT, 0, 0, 0,
                     GLYPH_CHARGING, 2, view->good_fg, view->bg);
  }

  if (device->supply && device->time > 0) {
    char text[48];
    snprintf(text, sizeof text, "%lld:%02lld", device->time / 3600,
             device->time / 60 % 60);
    int text_w = (int)strlen(text) + 1;

    if (end - text_w > 8) {
      end -= text_w;
      ctui_widget_puts_cut(self, comp, row, end, text, text_w, view->dim_fg,
                           view->bg);
    }
  }

  int col = 3 + ctui_widget_puts_cut(self, comp, row, 3, device->name, end - 4,
                                     view->fg, view->bg);
  /* a plugin's note: "  1600 dpi" */
  if (device->note && device->note[0] && col + 2 < end - 1) {
    col += 2 + ctui_widget_puts_cut(self, comp, row, col + 2, device->note,
                                    end - 1 - col - 2, view->dim_fg, view->bg);
  }

  if (device->widget) {
    add_hit(view, row, 0, col, CTUI_WM_BATVIEW_DEVICE_NAME, index);
  }
}

void ctui_wm_batview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_BATVIEW *view = self->widget_data;
  view->hit_count = 0;
  view->x = self->x;
  view->y = self->y;

  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  if (self->h < 2) {
    if (view->count) {
      render_bar(self, comp, view);
    }

    else {
      ctui_widget_puts_cut(self, comp, 0, 0, view->empty, self->w, view->dim_fg,
                           view->bg);
    }

    return;
  }

  int row = 0;
  if (view->profile_count) {
    render_profiles(self, comp, view, row++);
  }

  if (view->block_available && row < self->h) {
    /* block sleep & lock: on */
    int col = ctui_widget_puts_cut(self, comp, row, 0,
                                   "block sleep & lock: ", self->w, view->fg,
                                   view->bg);
    CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_TOGGLE,
                                 .flags =
                                     view->block ? CTUI_LOOK_CTL_CHECKED : 0};

    col += ctui_drawn_or_text(
        self, comp, row, col, &control, CTUI_DRAWN_TOGGLE_COLS,
        view->block ? "on" : "off", self->w - col,
        view->block ? view->warn_fg : view->dim_fg, view->bg);
    add_hit(view, row, 0, col, CTUI_WM_BATVIEW_BLOCK, 0);
    row++;
  }

  int name_w = display_name_width(self, view);
  for (int i = 0; i < view->display_count && row < self->h; i++) {
    render_display(self, comp, view, row++, i, name_w);
  }

  if (!view->count && row < self->h && view->empty[0]) {
    ctui_widget_puts_cut(self, comp, row++, 0, view->empty, self->w,
                         view->dim_fg, view->bg);
  }

  for (int i = 0; i < view->count && row < self->h; i++) {
    render_device(self, comp, view, row++, i);
  }

  for (int i = 0; i < view->blocker_count && row < self->h; i++) {
    ctui_widget_puts_cut(self, comp, row++, 0, view->blockers[i], self->w,
                         view->dim_fg, view->bg);
  }
}

/* the level at col on a bar spanning hit's columns, clamped */
static int bar_value(const CTUI_WM_BATVIEW_HIT *hit, int col) {
  int count = hit->col1 - hit->col0;
  col = col < hit->col0 ? hit->col0 : col >= hit->col1 ? hit->col1 - 1 : col;
  return count > 1 ? (int)((double)(col - hit->col0) * 100 / (count - 1) + 0.5)
                   : 100;
}

int ctui_wm_batview_drag(CTUI_WM_BATVIEW *view, int action, int row, int col,
                         char *out, size_t cap) {
  if (action == CTUI_MOUSE_PRESS) {
    free(view->drag_display);
    view->drag_display = NULL;

    for (int h = 0; h < view->hit_count; h++) {
      const CTUI_WM_BATVIEW_HIT *hit = &view->hits[h];
      if (hit->what == CTUI_WM_BATVIEW_DISPLAY_BAR && row == hit->row &&
          col >= hit->col0 && col < hit->col1) {
        view->drag = *hit;
        view->drag_display = strdup(view->displays[hit->index].name);
        view->drag_value = bar_value(hit, col);
      }
    }

    return 0;
  }

  if (action == CTUI_MOUSE_RELEASE) {
    free(view->drag_display);
    view->drag_display = NULL;
    return 0;
  }

  if (action != CTUI_MOUSE_MOTION || !view->drag_display) {
    return 0;
  }

  int value = bar_value(&view->drag, col);
  if (value == view->drag_value) {
    return 0;
  }

  view->drag_value = value;
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf, "{\"cmd\":\"battery\",\"action\":\"brightness\","
                        "\"display\":");
  ctui_json_quote(&buf, view->drag_display);
  ctui_buf_printf(&buf, ",\"value\":%d}", value);

  return ctui_buf_move(&buf, out, cap);
}

int ctui_wm_batview_mouse(const CTUI_WM_BATVIEW *view, int row, int col,
                          int wheel, char *out, size_t cap) {
  for (int h = 0; h < view->hit_count; h++) {
    const CTUI_WM_BATVIEW_HIT *hit = &view->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }

    int is_display = hit->what == CTUI_WM_BATVIEW_DISPLAY_ROW ||
                     hit->what == CTUI_WM_BATVIEW_DISPLAY_BAR;
    if (wheel && !is_display) {
      continue; /* a light's name: its row's wheel is further on */
    }

    CTUI_BUF buf = {0};
    if (is_display && (wheel || hit->what == CTUI_WM_BATVIEW_DISPLAY_BAR)) {
      ctui_buf_printf(&buf, "{\"cmd\":\"battery\",\"action\":\"brightness\","
                            "\"display\":");
      ctui_json_quote(&buf, view->displays[hit->index].name);

      if (wheel) {
        ctui_buf_printf(&buf, ",\"delta\":%d}", wheel * view->step);
      }

      else {
        ctui_buf_printf(&buf, ",\"value\":%d}", bar_value(hit, col));
      }
    }

    else if (is_display) {
      /* a click on the rest of the row: try the next hit */
      continue;
    }

    else if (hit->what == CTUI_WM_BATVIEW_LIGHT_SWITCH) {
      ctui_buf_printf(&buf, "{\"cmd\":\"lights\",\"action\":\"toggle\","
                            "\"id\":");
      ctui_json_quote(&buf, view->displays[hit->index].name);
      ctui_buf_add(&buf, "}", 1);
    }

    else if (hit->what == CTUI_WM_BATVIEW_LIGHT_NAME ||
             hit->what == CTUI_WM_BATVIEW_DEVICE_NAME) {
      /* the lights' popup (or a battery's extra's), under (or over) this
       * row */
      if (!view->zone) {
        return 0;
      }

      int light = hit->what == CTUI_WM_BATVIEW_LIGHT_NAME;
      const CTUI_WM_BATVIEW_DEV *dev =
          light ? NULL : &view->devices[hit->index];

      ctui_buf_printf(&buf, "{\"cmd\":\"widget_popup\",\"widget\":");
      ctui_json_quote(&buf, light ? "wiz" : dev->widget);
      ctui_buf_add(&buf, ",\"arg\":", 7);
      ctui_json_quote(&buf, light ? view->displays[hit->index].name : dev->arg);
      ctui_buf_add(&buf, ",\"zone\":", 8);
      ctui_json_quote(&buf, view->zone);
      ctui_buf_printf(&buf,
                      ",\"col\":%d,\"row\":%d,\"cols\":%d,"
                      "\"rows\":%d,\"xpixel\":%d,\"ypixel\":%d}",
                      view->x + hit->col0, view->y + hit->row, view->cols,
                      view->rows, view->xpixel, view->ypixel);
    }

    else if (hit->what == CTUI_WM_BATVIEW_BLOCK) {
      ctui_buf_printf(&buf,
                      "{\"cmd\":\"battery\",\"action\":\"block\","
                      "\"value\":%d}",
                      !view->block);
    }

    else {
      ctui_buf_printf(&buf, "{\"cmd\":\"battery\",\"action\":\"profile\","
                            "\"value\":");
      ctui_json_quote(&buf, view->profiles[hit->index]);
      ctui_buf_add(&buf, "}", 1);
    }

    return ctui_buf_move(&buf, out, cap);
  }

  return 0;
}

int ctui_wm_batview_click(const CTUI_WM_BATVIEW *view, int row, int col,
                          char *out, size_t cap) {
  return ctui_wm_batview_mouse(view, row, col, 0, out, cap);
}

/* the pointer's shape: a brightness bar grabbed (held while dragged), a
 * hand on what a click works, the arrow on a display's row (its wheel) */
static void pointer(const CTUI_WM_BATVIEW *view, const CTUI_WIDGET *self,
                    const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (view->drag_display) {
    ctui_pointer_shape("grabbing");
    return;
  }

  int row = mouse->row - self->y;
  int col = mouse->col - self->x;

  for (int h = 0; ctui_widget_contains(self, mouse->row, mouse->col) &&
                  h < view->hit_count;
       h++) {
    const CTUI_WM_BATVIEW_HIT *hit = &view->hits[h];
    if (row == hit->row && col >= hit->col0 && col < hit->col1 &&
        hit->what != CTUI_WM_BATVIEW_DISPLAY_ROW) {
      ctui_pointer_shape(hit->what == CTUI_WM_BATVIEW_DISPLAY_BAR ? "grab"
                                                                  : "pointer");
    }
  }
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_BATVIEW *view = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];

  if (mouse->action == CTUI_MOUSE_MOTION && mouse->button < 0) {
    pointer(view, self, mouse);
    return 0;
  }

  /* a drag follows the pointer outside the widget too */
  if ((mouse->button == 0 && (mouse->action == CTUI_MOUSE_PRESS ||
                              mouse->action == CTUI_MOUSE_MOTION)) ||
      mouse->action == CTUI_MOUSE_RELEASE) {
    if (ctui_wm_batview_drag(view, mouse->action, mouse->row - self->y,
                             mouse->col - self->x, cmd, sizeof cmd)) {
      ctui_wm_hubconn_send(&view->conn, cmd);
    }
  }

  pointer(view, self, mouse);
  int wheel = mouse->action == CTUI_MOUSE_SCROLL_UP     ? 1
              : mouse->action == CTUI_MOUSE_SCROLL_DOWN ? -1
                                                        : 0;

  if (!ctui_widget_contains(self, mouse->row, mouse->col) ||
      (!wheel && (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0))) {
    return 0;
  }

  struct winsize size;
  if (ctui_wm_winsize(&size) == 0) {
    view->cols = size.ws_col;
    view->rows = size.ws_row;
    view->xpixel = size.ws_xpixel;
    view->ypixel = size.ws_ypixel;
  }

  if (ctui_wm_batview_mouse(view, mouse->row - self->y, mouse->col - self->x,
                            wheel, cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_BATVIEW *view = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_batview_clear(view);
    return 1;
  }

  return ctui_wm_batview_load(view, msg);
}

void ctui_wm_batview_setup(CTUI_WIDGET *self) {
  CTUI_WM_BATVIEW *view = self->widget_data;
  view->conn = (CTUI_WM_HUBCONN){
      .role = "battery", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* drags, the pointer's shape */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&view->conn);
}
