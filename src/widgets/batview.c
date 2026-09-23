/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/batview.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
                           .conn = {.fd = -1}};
}

void ctui_wm_batview_clear(CTUI_WM_BATVIEW *bv) {
  for (int i = 0; i < bv->count; i++) {
    free(bv->devices[i].name);
  }
  for (int i = 0; i < bv->profile_count; i++) {
    free(bv->profiles[i]);
  }
  for (int i = 0; i < bv->blocker_count; i++) {
    free(bv->blockers[i]);
  }
  free(bv->blockers);
  bv->blockers = NULL;
  bv->blocker_count = 0;
  bv->block_available = bv->block = 0;
  free(bv->devices);
  free(bv->profile);
  bv->devices = NULL;
  bv->profile = NULL;
  bv->count = bv->profile_count = 0;
  bv->loaded = 0;
}

static void copy(char *dst, size_t cap, const CTUI_WM_JSON *v) {
  snprintf(dst, cap, "%s", ctui_wm_json_str(v, ""));
}

int ctui_wm_batview_load(CTUI_WM_BATVIEW *bv, const CTUI_WM_JSON *msg) {
  const CTUI_WM_JSON *b = ctui_wm_json_get(msg, "battery");
  if (!b || b->type != CTUI_WM_JSON_OBJECT) {
    return 0;
  }
  ctui_wm_batview_clear(bv);
  bv->loaded = ctui_wm_json_bool(ctui_wm_json_get(b, "loaded"), 0);
  const CTUI_WM_JSON *devs = ctui_wm_json_get(b, "devices");
  if (devs && devs->type == CTUI_WM_JSON_ARRAY && devs->count) {
    bv->devices = calloc((size_t)devs->count, sizeof *bv->devices);
    for (int i = 0; i < devs->count; i++) {
      const CTUI_WM_JSON *j = &devs->items[i];
      CTUI_WM_BATVIEW_DEV *d = &bv->devices[bv->count++];
      copy(d->kind, sizeof d->kind, ctui_wm_json_get(j, "kind"));
      copy(d->level, sizeof d->level, ctui_wm_json_get(j, "level"));
      copy(d->state, sizeof d->state, ctui_wm_json_get(j, "state"));
      copy(d->warning, sizeof d->warning, ctui_wm_json_get(j, "warning"));
      d->name = strdup(ctui_wm_json_str(ctui_wm_json_get(j, "name"), ""));
      d->percent = (int)ctui_wm_json_num(ctui_wm_json_get(j, "percent"), 0);
      d->time = (long long)ctui_wm_json_num(ctui_wm_json_get(j, "time"), 0);
      d->supply = ctui_wm_json_bool(ctui_wm_json_get(j, "supply"), 0);
    }
  }
  bv->profile = strdup(ctui_wm_json_str(ctui_wm_json_get(b, "profile"), ""));
  const CTUI_WM_JSON *profiles = ctui_wm_json_get(b, "profiles");
  for (int i = 0;
       profiles && profiles->type == CTUI_WM_JSON_ARRAY &&
       i < profiles->count && bv->profile_count < CTUI_WM_BATVIEW_MAX_PROFILES;
       i++) {
    bv->profiles[bv->profile_count++] =
        strdup(ctui_wm_json_str(&profiles->items[i], ""));
  }
  const CTUI_WM_JSON *block = ctui_wm_json_get(b, "block");
  bv->block_available =
      ctui_wm_json_bool(ctui_wm_json_get(block, "available"), 0);
  bv->block = ctui_wm_json_bool(ctui_wm_json_get(block, "on"), 0);
  const CTUI_WM_JSON *others = ctui_wm_json_get(block, "others");
  if (others && others->type == CTUI_WM_JSON_ARRAY && others->count) {
    bv->blockers = calloc((size_t)others->count, sizeof *bv->blockers);
    for (int i = 0; i < others->count; i++) {
      CTUI_WM_BUF line = {0};
      ctui_wm_buf_printf(
          &line, "%s: %s",
          ctui_wm_json_str(ctui_wm_json_get(&others->items[i], "app"), ""),
          ctui_wm_json_str(ctui_wm_json_get(&others->items[i], "reason"), ""));
      bv->blockers[bv->blocker_count++] = line.s;
    }
  }
  return 1;
}

/* s cut to width columns, at (row, col); returns the columns used */
static int put_cut(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                   const char *s, int width, unsigned char fg,
                   unsigned char bg) {
  if (width <= 0) {
    return 0;
  }
  int w;
  size_t n = ctui_utf8_prefix(s, width, &w);
  char buf[n + 1];
  memcpy(buf, s, n);
  buf[n] = '\0';
  ctui_widget_puts(self, comp, row, col, buf, fg, bg);
  return w;
}

static const char *glyph(const CTUI_WM_BATVIEW_DEV *d) {
  static const struct {
    const char *kind, *glyph;
  } glyphs[] = {
      {"battery", "🔋"},  {"ups", "🔌"},     {"mouse", "🖱"},
      {"keyboard", "⌨"},  {"headset", "🎧"}, {"headphones", "🎧"},
      {"phone", "📱"},    {"tablet", "📱"},  {"gaming-input", "🎮"},
      {"speakers", "🔈"}, {"pen", "✎"},      {"touchpad", "▭"},
  };
  for (size_t i = 0; i < sizeof glyphs / sizeof *glyphs; i++) {
    if (strcmp(d->kind, glyphs[i].kind) == 0) {
      return glyphs[i].glyph;
    }
  }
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
    col += put_cut(self, comp, 0, 0, GLYPH_BLOCK, self->w, bv->warn_fg, bv->bg);
  }
  for (int i = 0; i < bv->count && col < self->w; i++) {
    const CTUI_WM_BATVIEW_DEV *d = &bv->devices[i];
    col += col ? 2 : 0;
    col += put_cut(self, comp, 0, col, glyph(d), self->w - col, bv->fg, bv->bg);
    char buf[24];
    amount(d, buf, sizeof buf);
    col += 1;
    col += put_cut(self, comp, 0, col, buf, self->w - col, tone(bv, d), bv->bg);
    if (charging(d)) {
      col += put_cut(self, comp, 0, col, GLYPH_CHARGING, self->w - col,
                     bv->good_fg, bv->bg);
    }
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
    int w = put_cut(self, comp, row, col, profile_label(bv->profiles[i]),
                    self->w - col, active ? bv->good_fg : bv->dim_fg, bv->bg);
    if (w > 0) {
      bv->hits[bv->hit_count++] = (CTUI_WM_BATVIEW_HIT){
          .row = row, .col0 = col, .col1 = col + w, .profile = i};
    }
    col += w;
  }
}

/* 🖱 Logitech PRO X 2      ▰▰▰▱▱  55% */
static void render_device(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_BATVIEW *bv, int row,
                          const CTUI_WM_BATVIEW_DEV *d) {
  unsigned char fg = tone(bv, d);
  put_cut(self, comp, row, 0, glyph(d), 2, bv->fg, bv->bg);
  /* right to left: the amount (4 wide, or the level), the bar, ⚡, time */
  char buf[24];
  amount(d, buf, sizeof buf);
  int aw = (int)strlen(buf) > 4 ? (int)strlen(buf) : 4;
  int end = self->w - aw;
  if (end < 3) {
    return;
  }
  put_cut(self, comp, row, self->w - (int)strlen(buf), buf, aw, fg, bv->bg);
  if (!d->level[0] && end - 6 > 8) {
    end -= 6;
    int filled = (d->percent + 10) / 20;
    for (int i = 0; i < 5; i++) {
      ctui_widget_puts(self, comp, row, end + i, i < filled ? "▰" : "▱",
                       i < filled ? fg : bv->dim_fg, bv->bg);
    }
  }
  if (charging(d) && end - 3 > 8) {
    end -= 3;
    put_cut(self, comp, row, end, GLYPH_CHARGING, 2, bv->good_fg, bv->bg);
  }
  if (d->supply && d->time > 0) {
    char t[48];
    snprintf(t, sizeof t, "%lld:%02lld", d->time / 3600, d->time / 60 % 60);
    int tw = (int)strlen(t) + 1;
    if (end - tw > 8) {
      end -= tw;
      put_cut(self, comp, row, end, t, tw, bv->dim_fg, bv->bg);
    }
  }
  put_cut(self, comp, row, 3, d->name, end - 4, bv->fg, bv->bg);
}

void ctui_wm_batview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_BATVIEW *bv = self->widget_data;
  bv->hit_count = 0;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  if (self->h < 2) {
    if (bv->count) {
      render_bar(self, comp, bv);
    } else {
      put_cut(self, comp, 0, 0, bv->empty, self->w, bv->dim_fg, bv->bg);
    }
    return;
  }
  int row = 0;
  if (bv->profile_count) {
    render_profiles(self, comp, bv, row++);
  }
  if (bv->block_available && row < self->h) {
    /* block sleep & lock: on */
    int col = put_cut(self, comp, row, 0, "block sleep & lock: ", self->w,
                      bv->fg, bv->bg);
    col += put_cut(self, comp, row, col, bv->block ? "on" : "off",
                   self->w - col, bv->block ? bv->warn_fg : bv->dim_fg, bv->bg);
    bv->hits[bv->hit_count++] = (CTUI_WM_BATVIEW_HIT){
        .row = row, .col0 = 0, .col1 = col, .profile = -1};
    row++;
  }
  if (!bv->count && row < self->h && bv->empty[0]) {
    put_cut(self, comp, row++, 0, bv->empty, self->w, bv->dim_fg, bv->bg);
  }
  for (int i = 0; i < bv->count && row < self->h; i++) {
    render_device(self, comp, bv, row++, &bv->devices[i]);
  }
  for (int i = 0; i < bv->blocker_count && row < self->h; i++) {
    put_cut(self, comp, row++, 0, bv->blockers[i], self->w, bv->dim_fg, bv->bg);
  }
}

int ctui_wm_batview_click(const CTUI_WM_BATVIEW *bv, int row, int col,
                          char *out, size_t cap) {
  for (int h = 0; h < bv->hit_count; h++) {
    const CTUI_WM_BATVIEW_HIT *hit = &bv->hits[h];
    if (row == hit->row && col >= hit->col0 && col < hit->col1 &&
        hit->profile < 0) {
      snprintf(out, cap,
               "{\"cmd\":\"battery\",\"action\":\"block\",\"value\":%d}",
               !bv->block);
      return 1;
    }
    if (row == hit->row && col >= hit->col0 && col < hit->col1) {
      CTUI_WM_BUF b = {0};
      ctui_wm_buf_printf(&b, "{\"cmd\":\"battery\",\"action\":\"profile\","
                             "\"value\":");
      ctui_wm_json_quote(&b, bv->profiles[hit->profile]);
      ctui_wm_buf_add(&b, "}", 1);
      snprintf(out, cap, "%s", b.s);
      free(b.s);
      return 1;
    }
  }
  return 0;
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_BATVIEW *bv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (!ctui_widget_contains(self, m->row, m->col) ||
      m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 0;
  }
  char cmd[256];
  if (ctui_wm_batview_click(bv, m->row - self->y, m->col - self->x, cmd,
                            sizeof cmd)) {
    ctui_wm_hubconn_send(&bv->conn, cmd);
  }
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_WM_JSON *msg) {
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
  ctui_mouse_enable(0);
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&bv->conn);
}
