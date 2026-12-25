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

void ctui_wm_wizview_clear(CTUI_WM_WIZVIEW *view) {
  for (int i = 0; i < view->count; i++) {
    free(view->lights[i].id);
    free(view->lights[i].label);
  }

  view->count = 0;
}

static CTUI_WM_WIZVIEW_LIGHT *shown(CTUI_WM_WIZVIEW *view) {
  return view->at < view->count ? &view->lights[view->at] : NULL;
}

int ctui_wm_wizview_load(CTUI_WM_WIZVIEW *view, const CTUI_JSON *msg) {
  const CTUI_JSON *body = ctui_json_get(msg, "battery");
  if (!body || body->type != CTUI_JSON_OBJECT) {
    return 0;
  }

  /* stay on the light shown, wherever it is now */
  char was[64] = "";
  if (shown(view)) {
    snprintf(was, sizeof was, "%s", shown(view)->id);
  }

  ctui_wm_wizview_clear(view);
  const CTUI_JSON *displays = ctui_json_get(body, "displays");

  for (int i = 0; displays && displays->type == CTUI_JSON_ARRAY &&
                  i < displays->count && view->count < CTUI_WM_WIZVIEW_MAX;
       i++) {
    const CTUI_JSON *json = &displays->items[i];
    if (strcmp(ctui_json_str(ctui_json_get(json, "kind"), ""), "light")) {
      continue;
    }

    CTUI_WM_WIZVIEW_LIGHT *light = &view->lights[view->count++];
    light->id = strdup(ctui_json_str(ctui_json_get(json, "name"), ""));
    light->label = strdup(ctui_json_str(ctui_json_get(json, "label"), ""));
    light->on = ctui_json_bool(ctui_json_get(json, "on"), 0);
    light->online = ctui_json_bool(ctui_json_get(json, "online"), 0);
    light->dimming = ctui_json_int(ctui_json_get(json, "percent"), 0);
    light->temp = ctui_json_int(ctui_json_get(json, "temp"), 0);
    light->temp_min = ctui_json_int(ctui_json_get(json, "temp_min"), 2200);
    light->temp_max = ctui_json_int(ctui_json_get(json, "temp_max"), 6500);
    snprintf(light->scene, sizeof light->scene, "%s",
             ctui_json_str(ctui_json_get(json, "scene"), ""));
    unsigned rgb = 0xffffff;

    sscanf(ctui_json_str(ctui_json_get(json, "rgb"), "#ffffff"), "#%6x", &rgb);
    light->rgb[0] = (unsigned char)(rgb >> 16);
    light->rgb[1] = (unsigned char)(rgb >> 8);
    light->rgb[2] = (unsigned char)rgb;
  }

  const char *want = view->want ? view->want : was;
  view->at = view->at < view->count ? view->at : 0;

  for (int i = 0; *want && i < view->count; i++) {
    if (strcmp(view->lights[i].id, want) == 0) {
      view->at = i;
      free(view->want); /* found: from now on, whatever is shown */
      view->want = NULL;
      break;
    }
  }

  return 1;
}

static void add_hit(CTUI_WM_WIZVIEW *view, int row, int col0, int col1,
                    CTUI_WM_WIZVIEW_WHAT what, int index) {
  if (view->hit_count < CTUI_WM_WIZVIEW_MAX_HITS && col1 > col0) {
    view->hits[view->hit_count++] = (CTUI_WM_WIZVIEW_HIT){
        .row = row, .col0 = col0, .col1 = col1, .what = what, .index = index};
  }
}

#define LABEL_W 11 /* "brightness " */

/* label, then a bar from LABEL_W to the value's field; each cell's colour
 * from paint (NULL: the plain one) */
static void bar_row(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    CTUI_WM_WIZVIEW *view, int row, const char *label,
                    int percent, const char *value, CTUI_WM_WIZVIEW_WHAT what,
                    const CTUI_WM_WIZVIEW_LIGHT *light, int lit) {
  int sel = view->row ==
            (what == CTUI_WM_WIZVIEW_DIM ? WIZVIEW_ROW_DIM : WIZVIEW_ROW_TEMP);
  ctui_widget_puts_cut(self, comp, row, 0, label, LABEL_W - 1,
                       sel ? view->sel_fg : view->dim_fg, view->bg);
  int view_w = 6;
  ctui_widget_puts_cut(self, comp, row, self->w - (int)strlen(value), value,
                       view_w, view->dim_fg, view->bg);
  int bar = self->w - view_w - LABEL_W;

  if (bar < 3) {
    return;
  }

  int filled = (int)((double)bar * percent / 100 + 0.5);
  for (int k = 0; k < bar; k++) {
    int col = LABEL_W + k;
    if (what == CTUI_WM_WIZVIEW_TEMP) {
      /* the whites themselves, warm to cool; the level as ━ vs ─ */
      unsigned char rgb[3];
      int kelvin = light->temp_min + (light->temp_max - light->temp_min) * k /
                                         (bar > 1 ? bar - 1 : 1);

      ctui_wm_wiz_kelvin_rgb(kelvin, rgb);
      if (!lit) {
        rgb[0] /= 3;
        rgb[1] /= 3;
        rgb[2] /= 3;
      }

      ctui_widget_putc_rgb_fg(self, comp, row, col,
                              k < filled ? 0x2501 : 0x2500, rgb[0], rgb[1],
                              rgb[2], view->bg);
    }

    else {
      ctui_widget_puts(self, comp, row, col, k < filled ? "━" : "─",
                       k < filled && lit ? view->fg : view->dim_fg, view->bg);
    }
  }

  add_hit(view, row, LABEL_W, LABEL_W + bar, what, 0);
}

void ctui_wm_wizview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_WIZVIEW *view = self->widget_data;
  view->hit_count = 0;

  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  const CTUI_WM_WIZVIEW_LIGHT *light = shown(view);
  if (!light) {
    ctui_widget_puts_cut(self, comp, 0, 0, "no lights found", self->w,
                         view->dim_fg, view->bg);
    return;
  }

  int lit = light->on && light->online;
  /* ‹ Desk lamp 2/3 ›                    ● on */
  int col = 0;

  if (view->count > 1) {
    ctui_widget_puts(self, comp, 0, 0, "‹", view->sel_fg, view->bg);
    add_hit(view, 0, 0, 2, CTUI_WM_WIZVIEW_PREV, 0);
    col = 2;
  }

  const char *state = !light->online ? "offline" : light->on ? "on" : "off";
  int right = 2 + (int)strlen(state);

  col += ctui_widget_puts_cut(self, comp, 0, col, light->label,
                              self->w - right - col - 8, view->fg, view->bg);
  if (view->count > 1) {
    char count_text[16];
    snprintf(count_text, sizeof count_text, " %d/%d", view->at + 1,
             view->count);
    col += ctui_widget_puts_cut(self, comp, 0, col, count_text, 8, view->dim_fg,
                                view->bg);
    ctui_widget_puts(self, comp, 0, col + 1, "›", view->sel_fg, view->bg);
    add_hit(view, 0, col, col + 2, CTUI_WM_WIZVIEW_NEXT, 0);
  }

  int shown_w = self->w - right;
  if (lit) {
    ctui_widget_putc_rgb_fg(self, comp, 0, shown_w, 0x25cf, light->rgb[0],
                            light->rgb[1], light->rgb[2], view->bg);
  }

  else {
    ctui_widget_puts(self, comp, 0, shown_w, "○", view->dim_fg, view->bg);
  }

  ctui_widget_puts(self, comp, 0, shown_w + 2, state,
                   lit ? view->fg : view->dim_fg, view->bg);
  if (light->online) {
    add_hit(view, 0, shown_w, self->w, CTUI_WM_WIZVIEW_SWITCH, 0);
  }

  int row = 1 + (self->h > 6);
  if (row >= self->h) {
    return;
  }

  char pct[8];
  snprintf(pct, sizeof pct, "%d%%", light->dimming);
  bar_row(self, comp, view, row++, "brightness", light->dimming, pct,
          CTUI_WM_WIZVIEW_DIM, light, lit);

  if (row >= self->h) {
    return;
  }

  char key[16] = "colour";
  int span = light->temp_max - light->temp_min;
  int temp_at = light->temp && span > 0
                    ? (light->temp - light->temp_min) * 100 / span
                    : 0;

  if (light->temp) {
    snprintf(key, sizeof key, "%dK", light->temp);
  }

  bar_row(self, comp, view, row++, "white",
          temp_at < 0     ? 0
          : temp_at > 100 ? 100
                          : temp_at,
          light->temp ? key : "", CTUI_WM_WIZVIEW_TEMP, light,
          lit && light->temp);
  if (row >= self->h) {
    return;
  }

  /* colour   ██ ██ ██ ...: on the keys' row, their swatch as ▣▣ */
  int sel = view->row == WIZVIEW_ROW_COLOUR;
  ctui_widget_puts_cut(self, comp, row, 0, "colour", LABEL_W - 1,
                       sel ? view->sel_fg : view->dim_fg, view->bg);

  for (int i = 0; i < NSWATCHES; i++) {
    int col_at = LABEL_W + i * 3;
    if (col_at + 2 > self->w) {
      break;
    }

    const unsigned char *bytes = SWATCHES[i];
    uint32_t glyph = sel && view->swatch == i ? 0x25a3 : 0x2588; /* ▣ / █ */

    ctui_widget_putc_rgb_fg(self, comp, row, col_at, glyph, bytes[0], bytes[1],
                            bytes[2], view->bg);
    ctui_widget_putc_rgb_fg(self, comp, row, col_at + 1, glyph, bytes[0],
                            bytes[1], bytes[2], view->bg);
    add_hit(view, row, col_at, col_at + 2, CTUI_WM_WIZVIEW_SWATCH, i);
  }

  row++;
  if (row >= self->h) {
    return;
  }

  /* scene    ‹ Fireplace ›   (the light's own, if it runs one: "now") */
  sel = view->row == WIZVIEW_ROW_SCENE;
  ctui_widget_puts_cut(self, comp, row, 0, "scene", LABEL_W - 1,
                       sel ? view->sel_fg : view->dim_fg, view->bg);
  const char *name = ctui_wm_wiz_scene_name(view->scene);

  col = LABEL_W;
  ctui_widget_puts(self, comp, row, col, "‹", view->sel_fg, view->bg);
  add_hit(view, row, col, col + 2, CTUI_WM_WIZVIEW_SCENE_PREV, 0);
  col += 2;
  int w = ctui_widget_puts_cut(
      self, comp, row, col, name ? name : "?", self->w - col - 2,
      strcmp(light->scene, name ? name : "") == 0 && lit ? view->sel_fg
                                                         : view->fg,
      view->bg);

  add_hit(view, row, col, col + w, CTUI_WM_WIZVIEW_SCENE, 0);
  col += w + 1;
  ctui_widget_puts(self, comp, row, col, "›", view->sel_fg, view->bg);
  add_hit(view, row, col, col + 2, CTUI_WM_WIZVIEW_SCENE_NEXT, 0);
  row++;

  if (row < self->h && light->scene[0] && lit) {
    char now[64];
    snprintf(now, sizeof now, "playing %s", light->scene);
    ctui_widget_puts_cut(self, comp, row, LABEL_W, now, self->w - LABEL_W,
                         view->dim_fg, view->bg);
  }
}

/* {"cmd":"lights","id","action":"set",<what>} */
static int set_cmd(const CTUI_WM_WIZVIEW_LIGHT *light, const char *what,
                   char *out, size_t cap) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"cmd\":\"lights\",\"id\":");
  ctui_json_quote(&buf, light->id);
  ctui_buf_printf(&buf, ",\"action\":\"set\",%s}", what);

  return ctui_buf_move(&buf, out, cap);
}

static int bar_value(const CTUI_WM_WIZVIEW_HIT *hit, int col) {
  int count = hit->col1 - hit->col0;
  col = col < hit->col0 ? hit->col0 : col >= hit->col1 ? hit->col1 - 1 : col;
  return count > 1 ? (int)((double)(col - hit->col0) * 100 / (count - 1) + 0.5)
                   : 100;
}

static int bar_cmd(const CTUI_WM_WIZVIEW_LIGHT *light,
                   CTUI_WM_WIZVIEW_WHAT what, int percent, char *out,
                   size_t cap) {
  char path[48];
  percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;

  if (what == CTUI_WM_WIZVIEW_DIM) {
    snprintf(path, sizeof path, "\"dimming\":%d", percent < 10 ? 10 : percent);
  }

  else {
    snprintf(path, sizeof path, "\"temp\":%d",
             light->temp_min +
                 (light->temp_max - light->temp_min) * percent / 100);
  }

  return set_cmd(light, path, out, cap);
}

static int toggle_cmd(const CTUI_WM_WIZVIEW_LIGHT *light, char *out,
                      size_t cap) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"cmd\":\"lights\",\"action\":\"toggle\",\"id\":");
  ctui_json_quote(&buf, light->id);
  ctui_buf_add(&buf, "}", 1);

  return ctui_buf_move(&buf, out, cap);
}

static int swatch_cmd(const CTUI_WM_WIZVIEW_LIGHT *light, int i, char *out,
                      size_t cap) {
  char path[48];
  snprintf(path, sizeof path, "\"rgb\":\"#%02x%02x%02x\"", SWATCHES[i][0],
           SWATCHES[i][1], SWATCHES[i][2]);
  return set_cmd(light, path, out, cap);
}

static int scene_cmd(CTUI_WM_WIZVIEW *view, const CTUI_WM_WIZVIEW_LIGHT *light,
                     char *out, size_t cap) {
  char path[32];
  snprintf(path, sizeof path, "\"scene\":%d", view->scene);
  return set_cmd(light, path, out, cap);
}

static void step_light(CTUI_WM_WIZVIEW *view, int step) {
  if (view->count) {
    view->at = ((view->at + step) % view->count + view->count) % view->count;
  }
}

static void step_scene(CTUI_WM_WIZVIEW *view, int step) {
  view->scene = ((view->scene - 1 + step) % SCENES + SCENES) % SCENES + 1;
}

int ctui_wm_wizview_mouse(CTUI_WM_WIZVIEW *view, int action, int row, int col,
                          int wheel, char *out, size_t cap) {
  CTUI_WM_WIZVIEW_LIGHT *light = shown(view);
  if (!light) {
    return 0;
  }

  if (view->dragging) {
    if (action == CTUI_MOUSE_RELEASE) {
      view->dragging = 0;
      return 0;
    }

    if (action == CTUI_MOUSE_MOTION) {
      int value = bar_value(&view->drag, col);
      if (value == view->drag_value) {
        return 0;
      }

      view->drag_value = value;
      return bar_cmd(light, view->drag.what, value, out, cap);
    }
  }

  if (action != CTUI_MOUSE_PRESS && !wheel) {
    return 0;
  }

  for (int h = 0; h < view->hit_count; h++) {
    const CTUI_WM_WIZVIEW_HIT *hit = &view->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }

    switch (hit->what) {
    case CTUI_WM_WIZVIEW_PREV:
    case CTUI_WM_WIZVIEW_NEXT:
      step_light(view, wheel                               ? -wheel
                       : hit->what == CTUI_WM_WIZVIEW_NEXT ? 1
                                                           : -1);
      return 0;
    case CTUI_WM_WIZVIEW_SWITCH:
      return wheel ? 0 : toggle_cmd(light, out, cap);
    case CTUI_WM_WIZVIEW_DIM:
    case CTUI_WM_WIZVIEW_TEMP:
      view->row =
          hit->what == CTUI_WM_WIZVIEW_DIM ? WIZVIEW_ROW_DIM : WIZVIEW_ROW_TEMP;
      if (wheel) {
        int now = bar_value(hit, col);
        if (hit->what == CTUI_WM_WIZVIEW_DIM) {
          now = light->dimming;
        }

        else if (light->temp && light->temp_max > light->temp_min) {
          now = (light->temp - light->temp_min) * 100 /
                (light->temp_max - light->temp_min);
        }

        return bar_cmd(light, hit->what, now + wheel * 5, out, cap);
      }

      view->drag = *hit;
      view->dragging = 1;
      view->drag_value = bar_value(hit, col);
      return bar_cmd(light, hit->what, view->drag_value, out, cap);
    case CTUI_WM_WIZVIEW_SWATCH:
      view->row = WIZVIEW_ROW_COLOUR;
      if (wheel) {
        view->swatch =
            ((view->swatch - wheel) % NSWATCHES + NSWATCHES) % NSWATCHES;
        return 0;
      }

      view->swatch = hit->index;
      return swatch_cmd(light, hit->index, out, cap);
    case CTUI_WM_WIZVIEW_SCENE_PREV:
    case CTUI_WM_WIZVIEW_SCENE_NEXT:
    case CTUI_WM_WIZVIEW_SCENE:
      view->row = WIZVIEW_ROW_SCENE;
      if (wheel) {
        step_scene(view, -wheel);
        return 0;
      }

      if (hit->what == CTUI_WM_WIZVIEW_SCENE) {
        return scene_cmd(view, light, out, cap);
      }

      step_scene(view, hit->what == CTUI_WM_WIZVIEW_SCENE_NEXT ? 1 : -1);
      return 0;
    }
  }

  /* the wheel anywhere on the first row: the other lights */
  if (wheel && row == 0) {
    step_light(view, -wheel);
  }

  return 0;
}

int ctui_wm_wizview_key(CTUI_WM_WIZVIEW *view, int type, uint32_t ch, char *out,
                        size_t cap) {
  CTUI_WM_WIZVIEW_LIGHT *light = shown(view);
  if (!light) {
    return 0;
  }

  int step = type == CTUI_KEY_RIGHT ? 1 : type == CTUI_KEY_LEFT ? -1 : 0;
  if (type == CTUI_KEY_UP || type == CTUI_KEY_DOWN) {
    int count = type == CTUI_KEY_DOWN ? 1 : -1;
    view->row =
        ((view->row + count) % WIZVIEW_ROWS + WIZVIEW_ROWS) % WIZVIEW_ROWS;
    return 0;
  }

  if (type == CTUI_KEY_TAB || type == CTUI_KEY_BACKTAB) {
    step_light(view, type == CTUI_KEY_TAB ? 1 : -1);
    return 0;
  }

  int act = type == CTUI_KEY_ENTER || (type == CTUI_KEY_CHAR && ch == ' ');
  if (act) {
    return view->row == WIZVIEW_ROW_SCENE ? scene_cmd(view, light, out, cap)
           : view->row == WIZVIEW_ROW_COLOUR
               ? swatch_cmd(light, view->swatch, out, cap)
               : toggle_cmd(light, out, cap);
  }

  if (!step) {
    return 0;
  }

  switch (view->row) {
  case WIZVIEW_ROW_DIM:
    return bar_cmd(light, CTUI_WM_WIZVIEW_DIM, light->dimming + step * 5, out,
                   cap);
  case WIZVIEW_ROW_TEMP: {
    int span = light->temp_max - light->temp_min;
    int now = light->temp && span > 0
                  ? (light->temp - light->temp_min) * 100 / span
                  : 50;
    return bar_cmd(light, CTUI_WM_WIZVIEW_TEMP, now + step * 5, out, cap);
  }

  case WIZVIEW_ROW_COLOUR:
    view->swatch = ((view->swatch + step) % NSWATCHES + NSWATCHES) % NSWATCHES;
    return swatch_cmd(light, view->swatch, out, cap);
  default:
    step_scene(view, step);
    return 0;
  }
}

/* --- the widget --- */

/* the pointer's shape: a bar grabbed (held while dragged), a hand on
 * what a click works */
static void pointer(const CTUI_WM_WIZVIEW *view, const CTUI_WIDGET *self,
                    const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (view->dragging) {
    ctui_pointer_shape("grabbing");
    return;
  }

  int row = mouse->row - self->y;
  int col = mouse->col - self->x;

  for (int h = 0; ctui_widget_contains(self, mouse->row, mouse->col) &&
                  h < view->hit_count;
       h++) {
    const CTUI_WM_WIZVIEW_HIT *hit = &view->hits[h];
    if (row == hit->row && col >= hit->col0 && col < hit->col1) {
      ctui_pointer_shape(hit->what == CTUI_WM_WIZVIEW_DIM ||
                                 hit->what == CTUI_WM_WIZVIEW_TEMP
                             ? "grab"
                             : "pointer");
    }
  }
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_WIZVIEW *view = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  pointer(view, self, mouse);
  if (mouse->action == CTUI_MOUSE_MOTION && mouse->button < 0) {
    return 0; /* hover: the shape alone */
  }

  int wheel = mouse->action == CTUI_MOUSE_SCROLL_UP     ? 1
              : mouse->action == CTUI_MOUSE_SCROLL_DOWN ? -1
                                                        : 0;
  /* a drag follows the pointer outside the widget too */
  if (!view->dragging && !ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  if (mouse->action == CTUI_MOUSE_PRESS && mouse->button != 0) {
    return 0;
  }

  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_wizview_mouse(view, mouse->action, mouse->row - self->y,
                            mouse->col - self->x, wheel, cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  return 1;
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_WIZVIEW *view = self->widget_data;
  CTUI_KEYPRESS_EVENT_DATA *keypress = event->event_data;

  if (keypress->type == CTUI_KEY_ESC) {
    return 0; /* the popup's */
  }

  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_wizview_key(view, keypress->type, keypress->ch, cmd,
                          sizeof cmd)) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  return 1;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_WIZVIEW *view = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_wizview_clear(view);
    return 1;
  }

  return ctui_wm_wizview_load(view, msg);
}

static void setup(CTUI_WIDGET *self) {
  CTUI_WM_WIZVIEW *view = self->widget_data;
  view->conn = (CTUI_WM_HUBCONN){
      .role = "battery", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* drags, the pointer's shape */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
  ctui_wm_hubconn_start(&view->conn);
}

CTUI_WIDGET *ctui_wm_wizview_build(const CTUI_JSON *section, char *err,
                                   size_t cap) {
  (void)err;
  (void)cap;
  CTUI_WM_WIZVIEW *view = malloc(sizeof *view);
  *view = ctui_wm_wizview_make();
  const char *arg = ctui_json_str(ctui_json_get(section, "arg"), "");

  view->want = *arg ? strdup(arg) : NULL;
  view->fg = ctui_wm_color(ctui_json_get(section, "fg"), view->fg);
  view->bg = ctui_wm_color(ctui_json_get(section, "bg"), view->bg);
  view->dim_fg = ctui_wm_color(ctui_json_get(section, "dim_fg"), view->dim_fg);
  view->sel_fg = ctui_wm_color(ctui_json_get(section, "sel_fg"), view->sel_fg);
  CTUI_WIDGET *widget = malloc(sizeof *widget);

  *widget = ctui_widget_make(0, 0, 0, 0, view, ctui_wm_wizview_render, NULL);
  ctui_wm_after_init(widget, setup);
  return widget;
}
