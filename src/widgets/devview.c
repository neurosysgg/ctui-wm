/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/devview.h"

#include "look/drawn.h"
#include "widgets/lookbits.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GLYPH_EJECT "⏏"
#define GLYPH_DRIVE "💾"
#define GLYPH_DISC "💿"
#define GLYPH_BUSY "…"

CTUI_WM_DEVVIEW ctui_wm_devview_make(void) {
  return (CTUI_WM_DEVVIEW){.fg = CTUI_COLOR_DEFAULT,
                           .bg = CTUI_COLOR_DEFAULT,
                           .dim_fg = CTUI_COLOR_BLUE,
                           .good_fg = CTUI_COLOR_GREEN,
                           .warn_fg = CTUI_COLOR_YELLOW,
                           .bad_fg = CTUI_COLOR_RED,
                           .empty = "no devices",
                           .conn = {.fd = -1}};
}

void ctui_wm_devview_clear(CTUI_WM_DEVVIEW *dv) {
  for (int i = 0; i < dv->count; i++) {
    CTUI_WM_DEVVIEW_VOL *v = &dv->volumes[i];
    free(v->id);
    free(v->name);
    free(v->size);
    free(v->mount);
    free(v->error);
  }
  free(dv->volumes);
  dv->volumes = NULL;
  dv->count = 0;
  dv->loaded = 0;
}

static char *field(const CTUI_JSON *j, const char *key) {
  return strdup(ctui_json_str(ctui_json_get(j, key), ""));
}

/* the snapshot's state -> ours (static), NULL for mounted/unmounted */
static const char *busy_of(const char *state) {
  static const char *busy[] = {"mounting", "unmounting", "removing"};
  for (size_t i = 0; i < sizeof busy / sizeof *busy; i++) {
    if (strcmp(state, busy[i]) == 0) {
      return busy[i];
    }
  }
  return NULL;
}

int ctui_wm_devview_load(CTUI_WM_DEVVIEW *dv, const CTUI_JSON *msg) {
  const CTUI_JSON *d = ctui_json_get(msg, "devices");
  if (!d || d->type != CTUI_JSON_OBJECT) {
    return 0;
  }
  ctui_wm_devview_clear(dv);
  dv->loaded = ctui_json_bool(ctui_json_get(d, "loaded"), 0);
  const CTUI_JSON *vols = ctui_json_get(d, "volumes");
  if (vols && vols->type == CTUI_JSON_ARRAY && vols->count) {
    dv->volumes = calloc((size_t)vols->count, sizeof *dv->volumes);
    for (int i = 0; i < vols->count; i++) {
      const CTUI_JSON *j = &vols->items[i];
      CTUI_WM_DEVVIEW_VOL *v = &dv->volumes[dv->count++];
      const char *state = ctui_json_str(ctui_json_get(j, "state"), "");
      v->id = field(j, "id");
      v->name = field(j, "name");
      v->size = field(j, "size");
      v->mount = field(j, "mount");
      v->error = field(j, "error");
      v->removable = ctui_json_bool(ctui_json_get(j, "removable"), 0);
      v->optical = ctui_json_bool(ctui_json_get(j, "optical"), 0);
      v->mounted = v->mount[0] != '\0';
      v->busy = busy_of(state);
    }
  }
  if (dv->first >= dv->count) {
    dv->first = dv->count > 0 ? dv->count - 1 : 0;
  }
  return 1;
}

static void add_hit(CTUI_WM_DEVVIEW *dv, int row, int col0, int col1,
                    CTUI_WM_DEVVIEW_WHAT what, int item) {
  if (dv->hit_count < CTUI_WM_DEVVIEW_MAX_HITS && col1 > col0) {
    dv->hits[dv->hit_count++] = (CTUI_WM_DEVVIEW_HIT){
        .row = row, .col0 = col0, .col1 = col1, .what = what, .item = item};
  }
}

/* one row: ⏏ STICK, Photos */
static void render_bar(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_DEVVIEW *dv) {
  CTUI_LOOK_CONTROL eject = {.kind = CTUI_LOOK_CTL_CHIP,
                             .glyph = CTUI_LOOK_GLYPH_EJECT};
  int col = ctui_drawn_or_text(self, comp, 0, 0, &eject, CTUI_DRAWN_PICTO_COLS,
                               GLYPH_EJECT, self->w, dv->fg, dv->bg);
  col += 1;
  for (int i = 0; i < dv->count && col < self->w; i++) {
    const CTUI_WM_DEVVIEW_VOL *v = &dv->volumes[i];
    if (i) {
      col += ctui_widget_puts_cut(self, comp, 0, col, ", ", self->w - col,
                                  dv->dim_fg, dv->bg);
    }
    col += ctui_widget_puts_cut(self, comp, 0, col, v->name, self->w - col,
                                v->busy      ? dv->warn_fg
                                : v->mounted ? dv->fg
                                             : dv->dim_fg,
                                dv->bg);
  }
}

/* 💾 STICK                   29 GB ⏏ */
static void render_volume(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_DEVVIEW *dv, int row, int i) {
  const CTUI_WM_DEVVIEW_VOL *v = &dv->volumes[i];
  unsigned char tone = v->busy      ? dv->warn_fg
                       : v->mounted ? dv->good_fg
                                    : dv->fg;
  ctui_drawn_picto(self, comp, row, 0,
                   v->optical ? CTUI_LOOK_PICTO_DISC : CTUI_LOOK_PICTO_DISK, 0,
                   0, 0, v->optical ? GLYPH_DISC : GLYPH_DRIVE, 2, tone,
                   dv->bg);
  int end = self->w;
  if (v->busy || v->removable || v->mounted) {
    ctui_wm_look_end_chip(&dv->hover, self, comp, row,
                          v->busy ? CTUI_LOOK_GLYPH_BUSY
                                  : CTUI_LOOK_GLYPH_EJECT,
                          v->busy ? GLYPH_BUSY : GLYPH_EJECT,
                          v->busy ? dv->warn_fg : dv->fg, dv->bg);
    if (!v->busy) {
      add_hit(dv, row, self->w - 2, self->w, CTUI_WM_DEVVIEW_REMOVE, i);
    }
    end -= 2;
  }
  /* why the last action failed, else the size */
  const char *note = v->error[0] ? v->error : v->size;
  int nw = (int)ctui_utf8_width(note);
  if (nw && end - nw - 1 > 8) {
    end -= nw + 1;
    ctui_widget_puts_cut(self, comp, row, end + 1, note, nw,
                         v->error[0] ? dv->bad_fg : dv->dim_fg, dv->bg);
  }
  ctui_widget_puts_cut(self, comp, row, 3, v->name, end - 3, tone, dv->bg);
  if (!v->busy) {
    add_hit(dv, row, 0, end, CTUI_WM_DEVVIEW_ROW, i);
  }
}

void ctui_wm_devview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_DEVVIEW *dv = self->widget_data;
  dv->hit_count = 0;
  dv->bar_rows = 0;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  if (!dv->loaded || dv->count == 0) {
    ctui_widget_puts_cut(self, comp, 0, 0, dv->empty, self->w, dv->dim_fg,
                         dv->bg);
    return;
  }
  if (self->h < 2) {
    render_bar(self, comp, dv);
    return;
  }
  int row = 0;
  /* more than fit: a scrollbar in the last column, the rows beside it */
  int rows = self->h - row;
  dv->bar_row = row;
  dv->bar_rows = dv->count > rows && self->w > 12 ? rows : 0;
  self->w -= dv->bar_rows > 0;
  for (int i = dv->first; i < dv->count && row < self->h; i++) {
    render_volume(self, comp, dv, row++, i);
  }
  self->w += dv->bar_rows > 0;
  if (dv->bar_rows) {
    ctui_wm_look_scrollbar(self, comp, dv->bar_row, self->w - 1, dv->bar_rows,
                           dv->count, dv->first, dv->fg, dv->dim_fg, dv->bg);
  }
}

int ctui_wm_devview_click(const CTUI_WM_DEVVIEW *dv, int row, int col,
                          int button, char *out, size_t cap) {
  for (int h = 0; h < dv->hit_count; h++) {
    const CTUI_WM_DEVVIEW_HIT *hit = &dv->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }
    const CTUI_WM_DEVVIEW_VOL *v = &dv->volumes[hit->item];
    const char *action;
    if (button == 2) {
      if (!v->mounted) {
        return 0;
      }
      action = "unmount";
    } else if (hit->what == CTUI_WM_DEVVIEW_REMOVE) {
      action = v->removable ? "remove" : "unmount";
    } else {
      action = v->mounted ? "open" : "mount";
    }
    CTUI_BUF b = {0};
    ctui_buf_printf(&b,
                    "{\"cmd\":\"devices\",\"action\":\"%s\",\"id\":", action);
    ctui_json_quote(&b, v->id);
    ctui_buf_add(&b, "}", 1);
    return ctui_buf_move(&b, out, cap);
  }
  return 0;
}

/* the click test as hover.h asks it */
static int click_of(const void *data, int row, int col, char *out, size_t cap) {
  return ctui_wm_devview_click(data, row, col, 0, out, cap);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_DEVVIEW *dv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (dv->bar_rows > 0 &&
      (ctui_scrollbar_held(m) || ctui_widget_contains(self, m->row, m->col))) {
    int to = ctui_scrollbar_mouse(&dv->bar, self, dv->bar_row, self->w - 1,
                                  dv->bar_rows, dv->count, dv->bar_rows,
                                  dv->first, m);
    if (to >= 0) {
      dv->first = to;
      return 1;
    }
  }
  if (ctui_wm_hover_motion(m)) { /* the popup's form: the hand, a chip lit */
    return self->h >= 2 &&
           ctui_wm_hover_click(&dv->hover, self, m, dv, click_of);
  }
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    int first = dv->first + (m->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1);
    if (self->h < 2 || first < 0 || first >= dv->count) {
      return 0;
    }
    dv->first = first;
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS || (m->button != 0 && m->button != 2)) {
    return 0;
  }
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_devview_click(dv, m->row - self->y, m->col - self->x, m->button,
                            cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&dv->conn, cmd);
  }
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_DEVVIEW *dv = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_devview_clear(dv);
    return 1;
  }
  return ctui_wm_devview_load(dv, msg);
}

void ctui_wm_devview_setup(CTUI_WIDGET *self) {
  CTUI_WM_DEVVIEW *dv = self->widget_data;
  dv->conn = (CTUI_WM_HUBCONN){
      .role = "devices", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&dv->conn);
}
