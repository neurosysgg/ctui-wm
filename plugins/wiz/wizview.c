/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "wizview.h"

#include "widgets/runtime.h"
#include "wiz.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCENES 32

/* the colour row's swatches */
static const unsigned char SWATCHES[][3] = {
    {255, 0, 0},  {255, 110, 0}, {255, 210, 0}, {0, 255, 60},   {0, 220, 255},
    {0, 60, 255}, {150, 0, 255}, {255, 0, 170}, {255, 255, 255}};
#define NSWATCHES (int)(sizeof SWATCHES / sizeof *SWATCHES)

CTUI_WM_WIZVIEW ctui_wm_wizview_make(void) {
  return (CTUI_WM_WIZVIEW){.fg = CTUI_COLOR_DEFAULT,
                           .bg = CTUI_COLOR_DEFAULT,
                           .dim_fg = CTUI_COLOR_BLUE,
                           .sel_fg = CTUI_COLOR_CYAN,
                           .scene = 6, /* Cozy */
                           .conn = {.fd = -1}};
}

void ctui_wm_wizview_clear(CTUI_WM_WIZVIEW *v) {
  for (int i = 0; i < v->count; i++) {
    free(v->lights[i].id);
    free(v->lights[i].label);
  }
  v->count = 0;
}

static CTUI_WM_WIZVIEW_LIGHT *shown(CTUI_WM_WIZVIEW *v) {
  return v->at < v->count ? &v->lights[v->at] : NULL;
}

int ctui_wm_wizview_load(CTUI_WM_WIZVIEW *v, const CTUI_JSON *msg) {
  const CTUI_JSON *b = ctui_json_get(msg, "battery");
  if (!b || b->type != CTUI_JSON_OBJECT) {
    return 0;
  }
  /* stay on the light shown, wherever it is now */
  char was[64] = "";
  if (shown(v)) {
    snprintf(was, sizeof was, "%s", shown(v)->id);
  }
  ctui_wm_wizview_clear(v);
  const CTUI_JSON *ds = ctui_json_get(b, "displays");
  for (int i = 0; ds && ds->type == CTUI_JSON_ARRAY && i < ds->count &&
                  v->count < CTUI_WM_WIZVIEW_MAX;
       i++) {
    const CTUI_JSON *j = &ds->items[i];
    if (strcmp(ctui_json_str(ctui_json_get(j, "kind"), ""), "light")) {
      continue;
    }
    CTUI_WM_WIZVIEW_LIGHT *l = &v->lights[v->count++];
    l->id = strdup(ctui_json_str(ctui_json_get(j, "name"), ""));
    l->label = strdup(ctui_json_str(ctui_json_get(j, "label"), ""));
    l->on = ctui_json_bool(ctui_json_get(j, "on"), 0);
    l->online = ctui_json_bool(ctui_json_get(j, "online"), 0);
    l->dimming = ctui_json_int(ctui_json_get(j, "percent"), 0);
    l->temp = ctui_json_int(ctui_json_get(j, "temp"), 0);
    l->temp_min = ctui_json_int(ctui_json_get(j, "temp_min"), 2200);
    l->temp_max = ctui_json_int(ctui_json_get(j, "temp_max"), 6500);
    snprintf(l->scene, sizeof l->scene, "%s",
             ctui_json_str(ctui_json_get(j, "scene"), ""));
    unsigned rgb = 0xffffff;
    sscanf(ctui_json_str(ctui_json_get(j, "rgb"), "#ffffff"), "#%6x", &rgb);
    l->rgb[0] = (unsigned char)(rgb >> 16);
    l->rgb[1] = (unsigned char)(rgb >> 8);
    l->rgb[2] = (unsigned char)rgb;
  }
  const char *want = v->want ? v->want : was;
  v->at = v->at < v->count ? v->at : 0;
  for (int i = 0; *want && i < v->count; i++) {
    if (strcmp(v->lights[i].id, want) == 0) {
      v->at = i;
      free(v->want); /* found: from now on, whatever is shown */
      v->want = NULL;
      break;
    }
  }
  return 1;
}

static void add_hit(CTUI_WM_WIZVIEW *v, int row, int col0, int col1,
                    CTUI_WM_WIZVIEW_WHAT what, int index) {
  if (v->hit_count < CTUI_WM_WIZVIEW_MAX_HITS && col1 > col0) {
    v->hits[v->hit_count++] = (CTUI_WM_WIZVIEW_HIT){
        .row = row, .col0 = col0, .col1 = col1, .what = what, .index = index};
  }
}

#define LABEL_W 11 /* "brightness " */

/* label, then a bar from LABEL_W to the value's field; each cell's colour
 * from paint (NULL: the plain one) */
static void bar_row(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    CTUI_WM_WIZVIEW *v, int row, const char *label, int percent,
                    const char *value, CTUI_WM_WIZVIEW_WHAT what,
                    const CTUI_WM_WIZVIEW_LIGHT *l, int lit) {
  int sel = v->row ==
            (what == CTUI_WM_WIZVIEW_DIM ? WIZVIEW_ROW_DIM : WIZVIEW_ROW_TEMP);
  ctui_widget_puts_cut(self, comp, row, 0, label, LABEL_W - 1,
                       sel ? v->sel_fg : v->dim_fg, v->bg);
  int vw = 6;
  ctui_widget_puts_cut(self, comp, row, self->w - (int)strlen(value), value, vw,
                       v->dim_fg, v->bg);
  int bar = self->w - vw - LABEL_W;
  if (bar < 3) {
    return;
  }
  int filled = (int)((double)bar * percent / 100 + 0.5);
  for (int k = 0; k < bar; k++) {
    int col = LABEL_W + k;
    if (what == CTUI_WM_WIZVIEW_TEMP) {
      /* the whites themselves, warm to cool; the level as ━ vs ─ */
      unsigned char rgb[3];
      int kelvin = l->temp_min +
                   (l->temp_max - l->temp_min) * k / (bar > 1 ? bar - 1 : 1);
      ctui_wm_wiz_kelvin_rgb(kelvin, rgb);
      if (!lit) {
        rgb[0] /= 3, rgb[1] /= 3, rgb[2] /= 3;
      }
      ctui_widget_putc_rgb_fg(self, comp, row, col,
                              k < filled ? 0x2501 : 0x2500, rgb[0], rgb[1],
                              rgb[2], v->bg);
    } else {
      ctui_widget_puts(self, comp, row, col, k < filled ? "━" : "─",
                       k < filled && lit ? v->fg : v->dim_fg, v->bg);
    }
  }
  add_hit(v, row, LABEL_W, LABEL_W + bar, what, 0);
}

void ctui_wm_wizview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_WIZVIEW *v = self->widget_data;
  v->hit_count = 0;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  const CTUI_WM_WIZVIEW_LIGHT *l = shown(v);
  if (!l) {
    ctui_widget_puts_cut(self, comp, 0, 0, "no lights found", self->w,
                         v->dim_fg, v->bg);
    return;
  }
  int lit = l->on && l->online;
  /* ‹ Desk lamp 2/3 ›                    ● on */
  int col = 0;
  if (v->count > 1) {
    ctui_widget_puts(self, comp, 0, 0, "‹", v->sel_fg, v->bg);
    add_hit(v, 0, 0, 2, CTUI_WM_WIZVIEW_PREV, 0);
    col = 2;
  }
  const char *state = !l->online ? "offline" : l->on ? "on" : "off";
  int right = 2 + (int)strlen(state);
  col += ctui_widget_puts_cut(self, comp, 0, col, l->label,
                              self->w - right - col - 8, v->fg, v->bg);
  if (v->count > 1) {
    char n[16];
    snprintf(n, sizeof n, " %d/%d", v->at + 1, v->count);
    col += ctui_widget_puts_cut(self, comp, 0, col, n, 8, v->dim_fg, v->bg);
    ctui_widget_puts(self, comp, 0, col + 1, "›", v->sel_fg, v->bg);
    add_hit(v, 0, col, col + 2, CTUI_WM_WIZVIEW_NEXT, 0);
  }
  int sw = self->w - right;
  if (lit) {
    ctui_widget_putc_rgb_fg(self, comp, 0, sw, 0x25cf, l->rgb[0], l->rgb[1],
                            l->rgb[2], v->bg);
  } else {
    ctui_widget_puts(self, comp, 0, sw, "○", v->dim_fg, v->bg);
  }
  ctui_widget_puts(self, comp, 0, sw + 2, state, lit ? v->fg : v->dim_fg,
                   v->bg);
  if (l->online) {
    add_hit(v, 0, sw, self->w, CTUI_WM_WIZVIEW_SWITCH, 0);
  }

  int row = 1 + (self->h > 6);
  if (row >= self->h) {
    return;
  }
  char pct[8];
  snprintf(pct, sizeof pct, "%d%%", l->dimming);
  bar_row(self, comp, v, row++, "brightness", l->dimming, pct,
          CTUI_WM_WIZVIEW_DIM, l, lit);
  if (row >= self->h) {
    return;
  }
  char k[16] = "colour";
  int span = l->temp_max - l->temp_min;
  int tp = l->temp && span > 0 ? (l->temp - l->temp_min) * 100 / span : 0;
  if (l->temp) {
    snprintf(k, sizeof k, "%dK", l->temp);
  }
  bar_row(self, comp, v, row++, "white",
          tp < 0     ? 0
          : tp > 100 ? 100
                     : tp,
          l->temp ? k : "", CTUI_WM_WIZVIEW_TEMP, l, lit && l->temp);
  if (row >= self->h) {
    return;
  }
  /* colour   ██ ██ ██ ...: on the keys' row, their swatch as ▣▣ */
  int sel = v->row == WIZVIEW_ROW_COLOUR;
  ctui_widget_puts_cut(self, comp, row, 0, "colour", LABEL_W - 1,
                       sel ? v->sel_fg : v->dim_fg, v->bg);
  for (int i = 0; i < NSWATCHES; i++) {
    int c = LABEL_W + i * 3;
    if (c + 2 > self->w) {
      break;
    }
    const unsigned char *s = SWATCHES[i];
    uint32_t glyph = sel && v->swatch == i ? 0x25a3 : 0x2588; /* ▣ / █ */
    ctui_widget_putc_rgb_fg(self, comp, row, c, glyph, s[0], s[1], s[2], v->bg);
    ctui_widget_putc_rgb_fg(self, comp, row, c + 1, glyph, s[0], s[1], s[2],
                            v->bg);
    add_hit(v, row, c, c + 2, CTUI_WM_WIZVIEW_SWATCH, i);
  }
  row++;
  if (row >= self->h) {
    return;
  }
  /* scene    ‹ Fireplace ›   (the light's own, if it runs one: "now") */
  sel = v->row == WIZVIEW_ROW_SCENE;
  ctui_widget_puts_cut(self, comp, row, 0, "scene", LABEL_W - 1,
                       sel ? v->sel_fg : v->dim_fg, v->bg);
  const char *name = ctui_wm_wiz_scene_name(v->scene);
  col = LABEL_W;
  ctui_widget_puts(self, comp, row, col, "‹", v->sel_fg, v->bg);
  add_hit(v, row, col, col + 2, CTUI_WM_WIZVIEW_SCENE_PREV, 0);
  col += 2;
  int w = ctui_widget_puts_cut(
      self, comp, row, col, name ? name : "?", self->w - col - 2,
      strcmp(l->scene, name ? name : "") == 0 && lit ? v->sel_fg : v->fg,
      v->bg);
  add_hit(v, row, col, col + w, CTUI_WM_WIZVIEW_SCENE, 0);
  col += w + 1;
  ctui_widget_puts(self, comp, row, col, "›", v->sel_fg, v->bg);
  add_hit(v, row, col, col + 2, CTUI_WM_WIZVIEW_SCENE_NEXT, 0);
  row++;
  if (row < self->h && l->scene[0] && lit) {
    char now[64];
    snprintf(now, sizeof now, "playing %s", l->scene);
    ctui_widget_puts_cut(self, comp, row, LABEL_W, now, self->w - LABEL_W,
                         v->dim_fg, v->bg);
  }
}

/* {"cmd":"lights","id","action":"set",<what>} */
static int set_cmd(const CTUI_WM_WIZVIEW_LIGHT *l, const char *what, char *out,
                   size_t cap) {
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"lights\",\"id\":");
  ctui_json_quote(&b, l->id);
  ctui_buf_printf(&b, ",\"action\":\"set\",%s}", what);
  return ctui_buf_move(&b, out, cap);
}

static int bar_value(const CTUI_WM_WIZVIEW_HIT *hit, int col) {
  int n = hit->col1 - hit->col0;
  col = col < hit->col0 ? hit->col0 : col >= hit->col1 ? hit->col1 - 1 : col;
  return n > 1 ? (int)((double)(col - hit->col0) * 100 / (n - 1) + 0.5) : 100;
}

static int bar_cmd(const CTUI_WM_WIZVIEW_LIGHT *l, CTUI_WM_WIZVIEW_WHAT what,
                   int percent, char *out, size_t cap) {
  char p[48];
  percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
  if (what == CTUI_WM_WIZVIEW_DIM) {
    snprintf(p, sizeof p, "\"dimming\":%d", percent < 10 ? 10 : percent);
  } else {
    snprintf(p, sizeof p, "\"temp\":%d",
             l->temp_min + (l->temp_max - l->temp_min) * percent / 100);
  }
  return set_cmd(l, p, out, cap);
}

static int toggle_cmd(const CTUI_WM_WIZVIEW_LIGHT *l, char *out, size_t cap) {
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"lights\",\"action\":\"toggle\",\"id\":");
  ctui_json_quote(&b, l->id);
  ctui_buf_add(&b, "}", 1);
  return ctui_buf_move(&b, out, cap);
}

static int swatch_cmd(const CTUI_WM_WIZVIEW_LIGHT *l, int i, char *out,
                      size_t cap) {
  char p[48];
  snprintf(p, sizeof p, "\"rgb\":\"#%02x%02x%02x\"", SWATCHES[i][0],
           SWATCHES[i][1], SWATCHES[i][2]);
  return set_cmd(l, p, out, cap);
}

static int scene_cmd(CTUI_WM_WIZVIEW *v, const CTUI_WM_WIZVIEW_LIGHT *l,
                     char *out, size_t cap) {
  char p[32];
  snprintf(p, sizeof p, "\"scene\":%d", v->scene);
  return set_cmd(l, p, out, cap);
}

static void step_light(CTUI_WM_WIZVIEW *v, int d) {
  if (v->count) {
    v->at = ((v->at + d) % v->count + v->count) % v->count;
  }
}

static void step_scene(CTUI_WM_WIZVIEW *v, int d) {
  v->scene = ((v->scene - 1 + d) % SCENES + SCENES) % SCENES + 1;
}

int ctui_wm_wizview_mouse(CTUI_WM_WIZVIEW *v, int action, int row, int col,
                          int wheel, char *out, size_t cap) {
  CTUI_WM_WIZVIEW_LIGHT *l = shown(v);
  if (!l) {
    return 0;
  }
  if (v->dragging) {
    if (action == CTUI_MOUSE_RELEASE) {
      v->dragging = 0;
      return 0;
    }
    if (action == CTUI_MOUSE_MOTION) {
      int value = bar_value(&v->drag, col);
      if (value == v->drag_value) {
        return 0;
      }
      v->drag_value = value;
      return bar_cmd(l, v->drag.what, value, out, cap);
    }
  }
  if (action != CTUI_MOUSE_PRESS && !wheel) {
    return 0;
  }
  for (int h = 0; h < v->hit_count; h++) {
    const CTUI_WM_WIZVIEW_HIT *hit = &v->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }
    switch (hit->what) {
    case CTUI_WM_WIZVIEW_PREV:
    case CTUI_WM_WIZVIEW_NEXT:
      step_light(v, wheel                               ? -wheel
                    : hit->what == CTUI_WM_WIZVIEW_NEXT ? 1
                                                        : -1);
      return 0;
    case CTUI_WM_WIZVIEW_SWITCH:
      return wheel ? 0 : toggle_cmd(l, out, cap);
    case CTUI_WM_WIZVIEW_DIM:
    case CTUI_WM_WIZVIEW_TEMP:
      v->row =
          hit->what == CTUI_WM_WIZVIEW_DIM ? WIZVIEW_ROW_DIM : WIZVIEW_ROW_TEMP;
      if (wheel) {
        int now = bar_value(hit, col);
        if (hit->what == CTUI_WM_WIZVIEW_DIM) {
          now = l->dimming;
        } else if (l->temp && l->temp_max > l->temp_min) {
          now = (l->temp - l->temp_min) * 100 / (l->temp_max - l->temp_min);
        }
        return bar_cmd(l, hit->what, now + wheel * 5, out, cap);
      }
      v->drag = *hit;
      v->dragging = 1;
      v->drag_value = bar_value(hit, col);
      return bar_cmd(l, hit->what, v->drag_value, out, cap);
    case CTUI_WM_WIZVIEW_SWATCH:
      v->row = WIZVIEW_ROW_COLOUR;
      if (wheel) {
        v->swatch = ((v->swatch - wheel) % NSWATCHES + NSWATCHES) % NSWATCHES;
        return 0;
      }
      v->swatch = hit->index;
      return swatch_cmd(l, hit->index, out, cap);
    case CTUI_WM_WIZVIEW_SCENE_PREV:
    case CTUI_WM_WIZVIEW_SCENE_NEXT:
    case CTUI_WM_WIZVIEW_SCENE:
      v->row = WIZVIEW_ROW_SCENE;
      if (wheel) {
        step_scene(v, -wheel);
        return 0;
      }
      if (hit->what == CTUI_WM_WIZVIEW_SCENE) {
        return scene_cmd(v, l, out, cap);
      }
      step_scene(v, hit->what == CTUI_WM_WIZVIEW_SCENE_NEXT ? 1 : -1);
      return 0;
    }
  }
  /* the wheel anywhere on the first row: the other lights */
  if (wheel && row == 0) {
    step_light(v, -wheel);
  }
  return 0;
}

int ctui_wm_wizview_key(CTUI_WM_WIZVIEW *v, int type, uint32_t ch, char *out,
                        size_t cap) {
  CTUI_WM_WIZVIEW_LIGHT *l = shown(v);
  if (!l) {
    return 0;
  }
  int d = type == CTUI_KEY_RIGHT ? 1 : type == CTUI_KEY_LEFT ? -1 : 0;
  if (type == CTUI_KEY_UP || type == CTUI_KEY_DOWN) {
    int n = type == CTUI_KEY_DOWN ? 1 : -1;
    v->row = ((v->row + n) % WIZVIEW_ROWS + WIZVIEW_ROWS) % WIZVIEW_ROWS;
    return 0;
  }
  if (type == CTUI_KEY_TAB || type == CTUI_KEY_BACKTAB) {
    step_light(v, type == CTUI_KEY_TAB ? 1 : -1);
    return 0;
  }
  int act = type == CTUI_KEY_ENTER || (type == CTUI_KEY_CHAR && ch == ' ');
  if (act) {
    return v->row == WIZVIEW_ROW_SCENE    ? scene_cmd(v, l, out, cap)
           : v->row == WIZVIEW_ROW_COLOUR ? swatch_cmd(l, v->swatch, out, cap)
                                          : toggle_cmd(l, out, cap);
  }
  if (!d) {
    return 0;
  }
  switch (v->row) {
  case WIZVIEW_ROW_DIM:
    return bar_cmd(l, CTUI_WM_WIZVIEW_DIM, l->dimming + d * 5, out, cap);
  case WIZVIEW_ROW_TEMP: {
    int span = l->temp_max - l->temp_min;
    int now = l->temp && span > 0 ? (l->temp - l->temp_min) * 100 / span : 50;
    return bar_cmd(l, CTUI_WM_WIZVIEW_TEMP, now + d * 5, out, cap);
  }
  case WIZVIEW_ROW_COLOUR:
    v->swatch = ((v->swatch + d) % NSWATCHES + NSWATCHES) % NSWATCHES;
    return swatch_cmd(l, v->swatch, out, cap);
  default:
    step_scene(v, d);
    return 0;
  }
}

/* --- the widget --- */

/* the pointer's shape: a bar grabbed (held while dragged), a hand on
 * what a click works */
static void pointer(const CTUI_WM_WIZVIEW *v, const CTUI_WIDGET *self,
                    const CTUI_MOUSE_EVENT_DATA *m) {
  if (v->dragging) {
    ctui_pointer_shape("grabbing");
    return;
  }
  int row = m->row - self->y, col = m->col - self->x;
  for (int h = 0;
       ctui_widget_contains(self, m->row, m->col) && h < v->hit_count; h++) {
    const CTUI_WM_WIZVIEW_HIT *hit = &v->hits[h];
    if (row == hit->row && col >= hit->col0 && col < hit->col1) {
      ctui_pointer_shape(hit->what == CTUI_WM_WIZVIEW_DIM ||
                                 hit->what == CTUI_WM_WIZVIEW_TEMP
                             ? "grab"
                             : "pointer");
    }
  }
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_WIZVIEW *v = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  pointer(v, self, m);
  if (m->action == CTUI_MOUSE_MOTION && m->button < 0) {
    return 0; /* hover: the shape alone */
  }
  int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? 1
              : m->action == CTUI_MOUSE_SCROLL_DOWN ? -1
                                                    : 0;
  /* a drag follows the pointer outside the widget too */
  if (!v->dragging && !ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  if (m->action == CTUI_MOUSE_PRESS && m->button != 0) {
    return 0;
  }
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_wizview_mouse(v, m->action, m->row - self->y, m->col - self->x,
                            wheel, cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&v->conn, cmd);
  }
  return 1;
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_WIZVIEW *v = self->widget_data;
  CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (kp->type == CTUI_KEY_ESC) {
    return 0; /* the popup's */
  }
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_wizview_key(v, kp->type, kp->ch, cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&v->conn, cmd);
  }
  return 1;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_WIZVIEW *v = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_wizview_clear(v);
    return 1;
  }
  return ctui_wm_wizview_load(v, msg);
}

static void setup(CTUI_WIDGET *self) {
  CTUI_WM_WIZVIEW *v = self->widget_data;
  v->conn = (CTUI_WM_HUBCONN){
      .role = "battery", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* drags, the pointer's shape */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
  ctui_wm_hubconn_start(&v->conn);
}

CTUI_WIDGET *ctui_wm_wizview_build(const CTUI_JSON *s, char *err, size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_WIZVIEW *v = malloc(sizeof *v);
  *v = ctui_wm_wizview_make();
  const char *arg = ctui_json_str(ctui_json_get(s, "arg"), "");
  v->want = *arg ? strdup(arg) : NULL;
  v->fg = ctui_wm_color(ctui_json_get(s, "fg"), v->fg);
  v->bg = ctui_wm_color(ctui_json_get(s, "bg"), v->bg);
  v->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), v->dim_fg);
  v->sel_fg = ctui_wm_color(ctui_json_get(s, "sel_fg"), v->sel_fg);
  CTUI_WIDGET *w = malloc(sizeof *w);
  *w = ctui_widget_make(0, 0, 0, 0, v, ctui_wm_wizview_render, NULL);
  ctui_wm_after_init(w, setup);
  return w;
}
