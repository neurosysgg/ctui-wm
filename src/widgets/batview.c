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

void ctui_wm_batview_clear(CTUI_WM_BATVIEW *bv) {
  for (int i = 0; i < bv->count; i++) {
    free(bv->devices[i].name);
    free(bv->devices[i].note);
    free(bv->devices[i].widget);
    free(bv->devices[i].arg);
  }
  for (int i = 0; i < bv->profile_count; i++) {
    free(bv->profiles[i]);
  }
  for (int i = 0; i < bv->blocker_count; i++) {
    free(bv->blockers[i]);
  }
  free(bv->blockers);
  bv->blockers = NULL;
  for (int i = 0; i < bv->display_count; i++) {
    free(bv->displays[i].name);
    free(bv->displays[i].label);
  }
  free(bv->displays);
  bv->displays = NULL;
  bv->display_count = 0;
  bv->blocker_count = 0;
  bv->block_available = bv->block = 0;
  free(bv->devices);
  free(bv->profile);
  bv->devices = NULL;
  bv->profile = NULL;
  bv->count = bv->profile_count = 0;
  bv->loaded = 0;
}

static void copy(char *dst, size_t cap, const CTUI_JSON *v) {
  snprintf(dst, cap, "%s", ctui_json_str(v, ""));
}

int ctui_wm_batview_load(CTUI_WM_BATVIEW *bv, const CTUI_JSON *msg) {
  const CTUI_JSON *b = ctui_json_get(msg, "battery");
  if (!b || b->type != CTUI_JSON_OBJECT) {
    return 0;
  }
  ctui_wm_batview_clear(bv);
  bv->loaded = ctui_json_bool(ctui_json_get(b, "loaded"), 0);
  const CTUI_JSON *devs = ctui_json_get(b, "devices");
  if (devs && devs->type == CTUI_JSON_ARRAY && devs->count) {
    bv->devices = calloc((size_t)devs->count, sizeof *bv->devices);
    for (int i = 0; i < devs->count; i++) {
      const CTUI_JSON *j = &devs->items[i];
      CTUI_WM_BATVIEW_DEV *d = &bv->devices[bv->count++];
      copy(d->kind, sizeof d->kind, ctui_json_get(j, "kind"));
      copy(d->level, sizeof d->level, ctui_json_get(j, "level"));
      copy(d->state, sizeof d->state, ctui_json_get(j, "state"));
      copy(d->warning, sizeof d->warning, ctui_json_get(j, "warning"));
      d->name = strdup(ctui_json_str(ctui_json_get(j, "name"), ""));
      d->percent = ctui_json_int(ctui_json_get(j, "percent"), 0);
      d->time = ctui_json_llong(ctui_json_get(j, "time"), 0);
      d->supply = ctui_json_bool(ctui_json_get(j, "supply"), 0);
    }
  }
  /* plugins' extras, onto their batteries */
  const CTUI_JSON *extras = ctui_json_get(b, "extras");
  for (int i = 0;
       devs && extras && extras->type == CTUI_JSON_ARRAY && i < extras->count;
       i++) {
    const CTUI_JSON *x = &extras->items[i];
    const char *serial = ctui_json_str(ctui_json_get(x, "serial"), "");
    for (int k = 0; *serial && k < bv->count; k++) {
      const char *ds =
          ctui_json_str(ctui_json_get(&devs->items[k], "serial"), "");
      CTUI_WM_BATVIEW_DEV *d = &bv->devices[k];
      if (strcasecmp(ds, serial) != 0 || d->note) {
        continue;
      }
      d->note = strdup(ctui_json_str(ctui_json_get(x, "note"), ""));
      const char *w = ctui_json_str(ctui_json_get(x, "widget"), "");
      d->widget = *w ? strdup(w) : NULL;
      d->arg = strdup(ctui_json_str(ctui_json_get(x, "arg"), ""));
      break;
    }
  }
  bv->profile = strdup(ctui_json_str(ctui_json_get(b, "profile"), ""));
  const CTUI_JSON *profiles = ctui_json_get(b, "profiles");
  for (int i = 0;
       profiles && profiles->type == CTUI_JSON_ARRAY && i < profiles->count &&
       bv->profile_count < CTUI_WM_BATVIEW_MAX_PROFILES;
       i++) {
    bv->profiles[bv->profile_count++] =
        strdup(ctui_json_str(&profiles->items[i], ""));
  }
  const CTUI_JSON *displays = ctui_json_get(b, "displays");
  if (displays && displays->type == CTUI_JSON_ARRAY && displays->count) {
    bv->displays = calloc((size_t)displays->count, sizeof *bv->displays);
    for (int i = 0; i < displays->count; i++) {
      const CTUI_JSON *j = &displays->items[i];
      CTUI_WM_BATVIEW_DISPLAY *d = &bv->displays[bv->display_count++];
      d->name = strdup(ctui_json_str(ctui_json_get(j, "name"), ""));
      d->label = strdup(ctui_json_str(ctui_json_get(j, "label"), ""));
      d->percent = ctui_json_int(ctui_json_get(j, "percent"), 0);
      d->light =
          strcmp(ctui_json_str(ctui_json_get(j, "kind"), ""), "light") == 0;
      d->on = ctui_json_bool(ctui_json_get(j, "on"), 1);
      d->online = ctui_json_bool(ctui_json_get(j, "online"), 1);
      unsigned rgb = 0xffffff;
      sscanf(ctui_json_str(ctui_json_get(j, "rgb"), "#ffffff"), "#%6x", &rgb);
      d->rgb[0] = (unsigned char)(rgb >> 16);
      d->rgb[1] = (unsigned char)(rgb >> 8);
      d->rgb[2] = (unsigned char)rgb;
    }
  }
  const CTUI_JSON *block = ctui_json_get(b, "block");
  bv->block_available = ctui_json_bool(ctui_json_get(block, "available"), 0);
  bv->block = ctui_json_bool(ctui_json_get(block, "on"), 0);
  const CTUI_JSON *others = ctui_json_get(block, "others");
  if (others && others->type == CTUI_JSON_ARRAY && others->count) {
    bv->blockers = calloc((size_t)others->count, sizeof *bv->blockers);
    for (int i = 0; i < others->count; i++) {
      CTUI_BUF line = {0};
      ctui_buf_printf(
          &line, "%s: %s",
          ctui_json_str(ctui_json_get(&others->items[i], "app"), ""),
          ctui_json_str(ctui_json_get(&others->items[i], "reason"), ""));
      bv->blockers[bv->blocker_count++] = line.s;
    }
  }
  return 1;
}

/* a device's glyph, and its pictogram in a look (drawn.h) into *picto */
static const char *glyph(const CTUI_WM_BATVIEW_DEV *d, CTUI_LOOK_PICTO *picto) {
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
    if (strcmp(d->kind, glyphs[i].kind) == 0) {
      *picto = glyphs[i].picto;
      return glyphs[i].glyph;
    }
  }
  *picto = CTUI_LOOK_PICTO_BATTERY;
  return "▮";
}

static int charging(const CTUI_WM_BATVIEW_DEV *d) {
  return strcmp(d->state, "charging") == 0 ||
         strcmp(d->state, "pending-charge") == 0;
}

static unsigned char tone(const CTUI_WM_BATVIEW *bv,
                          const CTUI_WM_BATVIEW_DEV *d) {
  if (strcmp(d->warning, "critical") == 0 ||
      strcmp(d->warning, "action") == 0 || strcmp(d->level, "critical") == 0) {
    return bv->bad_fg;
  }
  if (strcmp(d->warning, "low") == 0 || strcmp(d->level, "low") == 0) {
    return bv->warn_fg;
  }
  return charging(d) ? bv->good_fg : bv->fg;
}

/* "55%", or the level for devices that only report one */
static void amount(const CTUI_WM_BATVIEW_DEV *d, char *out, size_t cap) {
  if (d->level[0]) {
    snprintf(out, cap, "%s", d->level);
  } else {
    snprintf(out, cap, "%d%%", d->percent);
  }
}

/* one row: 🔋 80%⚡  🖱 55% */
static void render_bar(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_BATVIEW *bv) {
  int col = 0;
  if (bv->block) {
    col += ctui_drawn_picto(self, comp, 0, 0, CTUI_LOOK_PICTO_CUP, 0, 0, 0,
                            GLYPH_BLOCK, self->w, bv->warn_fg, bv->bg);
  }
  for (int i = 0; i < bv->count && col < self->w; i++) {
    const CTUI_WM_BATVIEW_DEV *d = &bv->devices[i];
    col += col ? 2 : 0;
    CTUI_LOOK_PICTO picto;
    const char *g = glyph(d, &picto);
    /* a battery drawn shows its charge; a level alone ("high") none */
    col += ctui_drawn_picto(self, comp, 0, col, picto, d->percent,
                            d->level[0] ? 0 : 100, 0, g, self->w - col, bv->fg,
                            bv->bg);
    char buf[24];
    amount(d, buf, sizeof buf);
    col += 1;
    col += ctui_widget_puts_cut(self, comp, 0, col, buf, self->w - col,
                                tone(bv, d), bv->bg);
    if (charging(d)) {
      col +=
          ctui_drawn_picto(self, comp, 0, col, CTUI_LOOK_PICTO_BOLT, 0, 0, 0,
                           GLYPH_CHARGING, self->w - col, bv->good_fg, bv->bg);
    }
  }
}

static void add_hit(CTUI_WM_BATVIEW *bv, int row, int col0, int col1,
                    CTUI_WM_BATVIEW_WHAT what, int index) {
  if (bv->hit_count < CTUI_WM_BATVIEW_MAX_HITS && col1 > col0) {
    bv->hits[bv->hit_count++] = (CTUI_WM_BATVIEW_HIT){
        .row = row, .col0 = col0, .col1 = col1, .what = what, .index = index};
  }
}

/* the names' column: as wide as the widest, at most a third, so every
 * display's bar starts in the same column */
static int display_name_width(const CTUI_WIDGET *self,
                              const CTUI_WM_BATVIEW *bv) {
  int w = 0;
  for (int i = 0; i < bv->display_count; i++) {
    int lw = ctui_utf8_width(bv->displays[i].label);
    w = lw > w ? lw : w;
  }
  return w < self->w / 3 ? w : self->w / 3;
}

/* ☀ Lenovo G27qc ━━━━━━━──── 80%: the name gets its column (name_w), the
 * level a 4-wide field, the bar what's between */
static void render_display(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                           CTUI_WM_BATVIEW *bv, int row, int i, int name_w) {
  const CTUI_WM_BATVIEW_DISPLAY *d = &bv->displays[i];
  int lit = !d->light || (d->on && d->online);
  if (ctui_drawn_on()) {
    /* the sun, or the lamp in the light's colour (its glass clear: off) */
    CTUI_LOOK_CONTROL c = {
        .kind = CTUI_LOOK_CTL_PICTO,
        .picto = d->light ? CTUI_LOOK_PICTO_LAMP : CTUI_LOOK_PICTO_SUN,
        .flags = lit ? 0 : CTUI_LOOK_CTL_OFF,
        .tint = d->light ? CTUI_LOOK_CTL_TINT | (uint32_t)d->rgb[0] << 16 |
                               (uint32_t)d->rgb[1] << 8 | d->rgb[2]
                         : 0};
    ctui_drawn_or_text(self, comp, row, 0, &c, CTUI_DRAWN_PICTO_COLS,
                       lit ? "●" : "○", 2, lit ? bv->fg : bv->dim_fg, bv->bg);
  } else if (!d->light) {
    ctui_widget_puts_cut(self, comp, row, 0, "☀", 1, bv->fg, bv->bg);
  } else if (lit) {
    /* ● in the light's own colour */
    ctui_widget_putc_rgb_fg(self, comp, row, 0, 0x25cf, d->rgb[0], d->rgb[1],
                            d->rgb[2], bv->bg);
  } else {
    ctui_widget_puts_cut(self, comp, row, 0, "○", 1, bv->dim_fg, bv->bg);
  }
  /* the name after the glyph and a space: a drawn one is 2 cells */
  int nx = ctui_drawn_on() ? CTUI_DRAWN_PICTO_COLS + 1 : 2;
  int name_end =
      nx + ctui_widget_puts_cut(self, comp, row, nx, d->label, name_w,
                                lit ? bv->fg : bv->dim_fg, bv->bg);
  if (d->light && d->online) {
    add_hit(bv, row, 0, nx - 1, CTUI_WM_BATVIEW_LIGHT_SWITCH, i);
  }
  if (d->light) {
    add_hit(bv, row, nx, name_end, CTUI_WM_BATVIEW_LIGHT_NAME, i);
  }
  char pct[8];
  snprintf(pct, sizeof pct, "%d%%", d->percent);
  const char *level = !d->light || lit ? pct : d->online ? "off" : "offline";
  ctui_widget_puts_cut(self, comp, row, self->w - (int)strlen(level), level,
                       (int)strlen(level), bv->dim_fg, bv->bg);
  int bar0 = nx + name_w + 1, bar = self->w - 5 - bar0;
  if (d->light && !d->online) {
    /* nothing to set: no bar, no wheel */
  } else if (bar >= 3) {
    int filled = lit ? (int)((double)bar * d->percent / 100 + 0.5) : 0;
    CTUI_LOOK_CONTROL slider = {.kind = CTUI_LOOK_CTL_SLIDER,
                                .value = lit ? d->percent : 0,
                                .max = 100,
                                .flags = lit ? 0 : CTUI_LOOK_CTL_OFF};
    int drawn = ctui_drawn_or_text(self, comp, row, bar0, &slider, bar, NULL,
                                   bar, bv->fg, bv->bg);
    for (int k = 0; k < bar && !drawn; k++) {
      ctui_widget_puts(self, comp, row, bar0 + k, k < filled ? "━" : "─",
                       k < filled ? bv->good_fg : bv->dim_fg, bv->bg);
    }
    add_hit(bv, row, bar0, bar0 + bar, CTUI_WM_BATVIEW_DISPLAY_BAR, i);
  }
  if (!d->light || d->online) {
    add_hit(bv, row, 0, self->w, CTUI_WM_BATVIEW_DISPLAY_ROW, i);
  }
}

/* "power-saver" -> "saver" */
static const char *profile_label(const char *profile) {
  return strcmp(profile, "power-saver") == 0 ? "saver" : profile;
}

/* saver  balanced  performance */
static void render_profiles(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                            CTUI_WM_BATVIEW *bv, int row) {
  int col = 0;
  for (int i = 0; i < bv->profile_count && col < self->w; i++) {
    col += i ? 2 : 0;
    int active = strcmp(bv->profiles[i], bv->profile) == 0;
    int w = ctui_widget_puts_cut(self, comp, row, col,
                                 profile_label(bv->profiles[i]), self->w - col,
                                 active ? bv->good_fg : bv->dim_fg, bv->bg);
    if (w > 0) {
      add_hit(bv, row, col, col + w, CTUI_WM_BATVIEW_PROFILE, i);
    }
    col += w;
  }
}

/* 🖱 Logitech PRO X 2      ▰▰▰▱▱  55% */
static void render_device(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_BATVIEW *bv, int row, int index) {
  const CTUI_WM_BATVIEW_DEV *d = &bv->devices[index];
  unsigned char fg = tone(bv, d);
  CTUI_LOOK_PICTO picto;
  const char *g = glyph(d, &picto);
  ctui_drawn_picto(self, comp, row, 0, picto, d->percent, d->level[0] ? 0 : 100,
                   0, g, 2, bv->fg, bv->bg);
  /* right to left: the amount (4 wide, or the level), the bar, ⚡, time */
  char buf[24];
  amount(d, buf, sizeof buf);
  int aw = (int)strlen(buf) > 4 ? (int)strlen(buf) : 4;
  int end = self->w - aw;
  if (end < 3) {
    return;
  }
  ctui_widget_puts_cut(self, comp, row, self->w - (int)strlen(buf), buf, aw, fg,
                       bv->bg);
  if (!d->level[0] && end - 6 > 8) {
    end -= 6;
    int filled = (d->percent + 10) / 20;
    CTUI_LOOK_CONTROL gauge = {
        .kind = CTUI_LOOK_CTL_LEVEL, .value = d->percent, .max = 100};
    int drawn = ctui_drawn_or_text(self, comp, row, end, &gauge, 5, NULL, 5, fg,
                                   bv->bg);
    for (int i = 0; i < 5 && !drawn; i++) {
      ctui_widget_puts(self, comp, row, end + i, i < filled ? "▰" : "▱",
                       i < filled ? fg : bv->dim_fg, bv->bg);
    }
  }
  if (charging(d) && end - 3 > 8) {
    end -= 3;
    ctui_drawn_picto(self, comp, row, end, CTUI_LOOK_PICTO_BOLT, 0, 0, 0,
                     GLYPH_CHARGING, 2, bv->good_fg, bv->bg);
  }
  if (d->supply && d->time > 0) {
    char t[48];
    snprintf(t, sizeof t, "%lld:%02lld", d->time / 3600, d->time / 60 % 60);
    int tw = (int)strlen(t) + 1;
    if (end - tw > 8) {
      end -= tw;
      ctui_widget_puts_cut(self, comp, row, end, t, tw, bv->dim_fg, bv->bg);
    }
  }
  int col = 3 + ctui_widget_puts_cut(self, comp, row, 3, d->name, end - 4,
                                     bv->fg, bv->bg);
  /* a plugin's note: "  1600 dpi" */
  if (d->note && d->note[0] && col + 2 < end - 1) {
    col += 2 + ctui_widget_puts_cut(self, comp, row, col + 2, d->note,
                                    end - 1 - col - 2, bv->dim_fg, bv->bg);
  }
  if (d->widget) {
    add_hit(bv, row, 0, col, CTUI_WM_BATVIEW_DEVICE_NAME, index);
  }
}

void ctui_wm_batview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_BATVIEW *bv = self->widget_data;
  bv->hit_count = 0;
  bv->x = self->x;
  bv->y = self->y;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  if (self->h < 2) {
    if (bv->count) {
      render_bar(self, comp, bv);
    } else {
      ctui_widget_puts_cut(self, comp, 0, 0, bv->empty, self->w, bv->dim_fg,
                           bv->bg);
    }
    return;
  }
  int row = 0;
  if (bv->profile_count) {
    render_profiles(self, comp, bv, row++);
  }
  if (bv->block_available && row < self->h) {
    /* block sleep & lock: on */
    int col = ctui_widget_puts_cut(
        self, comp, row, 0, "block sleep & lock: ", self->w, bv->fg, bv->bg);
    CTUI_LOOK_CONTROL sw = {.kind = CTUI_LOOK_CTL_TOGGLE,
                            .flags = bv->block ? CTUI_LOOK_CTL_CHECKED : 0};
    col += ctui_drawn_or_text(self, comp, row, col, &sw, CTUI_DRAWN_TOGGLE_COLS,
                              bv->block ? "on" : "off", self->w - col,
                              bv->block ? bv->warn_fg : bv->dim_fg, bv->bg);
    add_hit(bv, row, 0, col, CTUI_WM_BATVIEW_BLOCK, 0);
    row++;
  }
  int name_w = display_name_width(self, bv);
  for (int i = 0; i < bv->display_count && row < self->h; i++) {
    render_display(self, comp, bv, row++, i, name_w);
  }
  if (!bv->count && row < self->h && bv->empty[0]) {
    ctui_widget_puts_cut(self, comp, row++, 0, bv->empty, self->w, bv->dim_fg,
                         bv->bg);
  }
  for (int i = 0; i < bv->count && row < self->h; i++) {
    render_device(self, comp, bv, row++, i);
  }
  for (int i = 0; i < bv->blocker_count && row < self->h; i++) {
    ctui_widget_puts_cut(self, comp, row++, 0, bv->blockers[i], self->w,
                         bv->dim_fg, bv->bg);
  }
}

/* the level at col on a bar spanning hit's columns, clamped */
static int bar_value(const CTUI_WM_BATVIEW_HIT *hit, int col) {
  int n = hit->col1 - hit->col0;
  col = col < hit->col0 ? hit->col0 : col >= hit->col1 ? hit->col1 - 1 : col;
  return n > 1 ? (int)((double)(col - hit->col0) * 100 / (n - 1) + 0.5) : 100;
}

int ctui_wm_batview_drag(CTUI_WM_BATVIEW *bv, int action, int row, int col,
                         char *out, size_t cap) {
  if (action == CTUI_MOUSE_PRESS) {
    free(bv->drag_display);
    bv->drag_display = NULL;
    for (int h = 0; h < bv->hit_count; h++) {
      const CTUI_WM_BATVIEW_HIT *hit = &bv->hits[h];
      if (hit->what == CTUI_WM_BATVIEW_DISPLAY_BAR && row == hit->row &&
          col >= hit->col0 && col < hit->col1) {
        bv->drag = *hit;
        bv->drag_display = strdup(bv->displays[hit->index].name);
        bv->drag_value = bar_value(hit, col);
      }
    }
    return 0;
  }
  if (action == CTUI_MOUSE_RELEASE) {
    free(bv->drag_display);
    bv->drag_display = NULL;
    return 0;
  }
  if (action != CTUI_MOUSE_MOTION || !bv->drag_display) {
    return 0;
  }
  int value = bar_value(&bv->drag, col);
  if (value == bv->drag_value) {
    return 0;
  }
  bv->drag_value = value;
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"battery\",\"action\":\"brightness\","
                      "\"display\":");
  ctui_json_quote(&b, bv->drag_display);
  ctui_buf_printf(&b, ",\"value\":%d}", value);
  return ctui_buf_move(&b, out, cap);
}

int ctui_wm_batview_mouse(const CTUI_WM_BATVIEW *bv, int row, int col,
                          int wheel, char *out, size_t cap) {
  for (int h = 0; h < bv->hit_count; h++) {
    const CTUI_WM_BATVIEW_HIT *hit = &bv->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }
    int is_display = hit->what == CTUI_WM_BATVIEW_DISPLAY_ROW ||
                     hit->what == CTUI_WM_BATVIEW_DISPLAY_BAR;
    if (wheel && !is_display) {
      continue; /* a light's name: its row's wheel is further on */
    }
    CTUI_BUF b = {0};
    if (is_display && (wheel || hit->what == CTUI_WM_BATVIEW_DISPLAY_BAR)) {
      ctui_buf_printf(&b, "{\"cmd\":\"battery\",\"action\":\"brightness\","
                          "\"display\":");
      ctui_json_quote(&b, bv->displays[hit->index].name);
      if (wheel) {
        ctui_buf_printf(&b, ",\"delta\":%d}", wheel * bv->step);
      } else {
        ctui_buf_printf(&b, ",\"value\":%d}", bar_value(hit, col));
      }
    } else if (is_display) {
      /* a click on the rest of the row: try the next hit */
      continue;
    } else if (hit->what == CTUI_WM_BATVIEW_LIGHT_SWITCH) {
      ctui_buf_printf(&b, "{\"cmd\":\"lights\",\"action\":\"toggle\","
                          "\"id\":");
      ctui_json_quote(&b, bv->displays[hit->index].name);
      ctui_buf_add(&b, "}", 1);
    } else if (hit->what == CTUI_WM_BATVIEW_LIGHT_NAME ||
               hit->what == CTUI_WM_BATVIEW_DEVICE_NAME) {
      /* the lights' popup (or a battery's extra's), under (or over) this
       * row */
      if (!bv->zone) {
        return 0;
      }
      int light = hit->what == CTUI_WM_BATVIEW_LIGHT_NAME;
      const CTUI_WM_BATVIEW_DEV *d = light ? NULL : &bv->devices[hit->index];
      ctui_buf_printf(&b, "{\"cmd\":\"widget_popup\",\"widget\":");
      ctui_json_quote(&b, light ? "wiz" : d->widget);
      ctui_buf_add(&b, ",\"arg\":", 7);
      ctui_json_quote(&b, light ? bv->displays[hit->index].name : d->arg);
      ctui_buf_add(&b, ",\"zone\":", 8);
      ctui_json_quote(&b, bv->zone);
      ctui_buf_printf(&b,
                      ",\"col\":%d,\"row\":%d,\"cols\":%d,"
                      "\"rows\":%d,\"xpixel\":%d,\"ypixel\":%d}",
                      bv->x + hit->col0, bv->y + hit->row, bv->cols, bv->rows,
                      bv->xpixel, bv->ypixel);
    } else if (hit->what == CTUI_WM_BATVIEW_BLOCK) {
      ctui_buf_printf(&b,
                      "{\"cmd\":\"battery\",\"action\":\"block\","
                      "\"value\":%d}",
                      !bv->block);
    } else {
      ctui_buf_printf(&b, "{\"cmd\":\"battery\",\"action\":\"profile\","
                          "\"value\":");
      ctui_json_quote(&b, bv->profiles[hit->index]);
      ctui_buf_add(&b, "}", 1);
    }
    return ctui_buf_move(&b, out, cap);
  }
  return 0;
}

int ctui_wm_batview_click(const CTUI_WM_BATVIEW *bv, int row, int col,
                          char *out, size_t cap) {
  return ctui_wm_batview_mouse(bv, row, col, 0, out, cap);
}

/* the pointer's shape: a brightness bar grabbed (held while dragged), a
 * hand on what a click works, the arrow on a display's row (its wheel) */
static void pointer(const CTUI_WM_BATVIEW *bv, const CTUI_WIDGET *self,
                    const CTUI_MOUSE_EVENT_DATA *m) {
  if (bv->drag_display) {
    ctui_pointer_shape("grabbing");
    return;
  }
  int row = m->row - self->y, col = m->col - self->x;
  for (int h = 0;
       ctui_widget_contains(self, m->row, m->col) && h < bv->hit_count; h++) {
    const CTUI_WM_BATVIEW_HIT *hit = &bv->hits[h];
    if (row == hit->row && col >= hit->col0 && col < hit->col1 &&
        hit->what != CTUI_WM_BATVIEW_DISPLAY_ROW) {
      ctui_pointer_shape(hit->what == CTUI_WM_BATVIEW_DISPLAY_BAR ? "grab"
                                                                  : "pointer");
    }
  }
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_BATVIEW *bv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (m->action == CTUI_MOUSE_MOTION && m->button < 0) {
    pointer(bv, self, m);
    return 0;
  }
  /* a drag follows the pointer outside the widget too */
  if ((m->button == 0 &&
       (m->action == CTUI_MOUSE_PRESS || m->action == CTUI_MOUSE_MOTION)) ||
      m->action == CTUI_MOUSE_RELEASE) {
    if (ctui_wm_batview_drag(bv, m->action, m->row - self->y, m->col - self->x,
                             cmd, sizeof cmd)) {
      ctui_wm_hubconn_send(&bv->conn, cmd);
    }
  }
  pointer(bv, self, m);
  int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? 1
              : m->action == CTUI_MOUSE_SCROLL_DOWN ? -1
                                                    : 0;
  if (!ctui_widget_contains(self, m->row, m->col) ||
      (!wheel && (m->action != CTUI_MOUSE_PRESS || m->button != 0))) {
    return 0;
  }
  struct winsize ws;
  if (ctui_wm_winsize(&ws) == 0) {
    bv->cols = ws.ws_col;
    bv->rows = ws.ws_row;
    bv->xpixel = ws.ws_xpixel;
    bv->ypixel = ws.ws_ypixel;
  }
  if (ctui_wm_batview_mouse(bv, m->row - self->y, m->col - self->x, wheel, cmd,
                            sizeof cmd)) {
    ctui_wm_hubconn_send(&bv->conn, cmd);
  }
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_BATVIEW *bv = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_batview_clear(bv);
    return 1;
  }
  return ctui_wm_batview_load(bv, msg);
}

void ctui_wm_batview_setup(CTUI_WIDGET *self) {
  CTUI_WM_BATVIEW *bv = self->widget_data;
  bv->conn = (CTUI_WM_HUBCONN){
      .role = "battery", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* drags, the pointer's shape */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&bv->conn);
}
