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

void ctui_wm_devview_clear(CTUI_WM_DEVVIEW *view) {
  for (int i = 0; i < view->count; i++) {
    CTUI_WM_DEVVIEW_VOL *volume = &view->volumes[i];
    free(volume->id);
    free(volume->name);
    free(volume->size);
    free(volume->mount);
    free(volume->error);
  }

  free(view->volumes);
  view->volumes = NULL;
  view->count = 0;
  view->loaded = 0;
}

static char *field(const CTUI_JSON *json, const char *key) {
  return strdup(ctui_json_str(ctui_json_get(json, key), ""));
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

int ctui_wm_devview_load(CTUI_WM_DEVVIEW *view, const CTUI_JSON *msg) {
  const CTUI_JSON *doc = ctui_json_get(msg, "devices");
  if (!doc || doc->type != CTUI_JSON_OBJECT) {
    return 0;
  }

  ctui_wm_devview_clear(view);
  view->loaded = ctui_json_bool(ctui_json_get(doc, "loaded"), 0);
  const CTUI_JSON *vols = ctui_json_get(doc, "volumes");

  if (vols && vols->type == CTUI_JSON_ARRAY && vols->count) {
    view->volumes = calloc((size_t)vols->count, sizeof *view->volumes);
    for (int i = 0; i < vols->count; i++) {
      const CTUI_JSON *json = &vols->items[i];
      CTUI_WM_DEVVIEW_VOL *volume = &view->volumes[view->count++];
      const char *state = ctui_json_str(ctui_json_get(json, "state"), "");

      volume->id = field(json, "id");
      volume->name = field(json, "name");
      volume->size = field(json, "size");
      volume->mount = field(json, "mount");
      volume->error = field(json, "error");
      volume->removable = ctui_json_bool(ctui_json_get(json, "removable"), 0);
      volume->optical = ctui_json_bool(ctui_json_get(json, "optical"), 0);
      volume->mounted = volume->mount[0] != '\0';
      volume->busy = busy_of(state);
    }
  }

  if (view->first >= view->count) {
    view->first = view->count > 0 ? view->count - 1 : 0;
  }

  return 1;
}

static void add_hit(CTUI_WM_DEVVIEW *view, int row, int col0, int col1,
                    CTUI_WM_DEVVIEW_WHAT what, int item) {
  if (view->hit_count < CTUI_WM_DEVVIEW_MAX_HITS && col1 > col0) {
    view->hits[view->hit_count++] = (CTUI_WM_DEVVIEW_HIT){
        .row = row, .col0 = col0, .col1 = col1, .what = what, .item = item};
  }
}

/* one row: ⏏ STICK, Photos */
static void render_bar(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_DEVVIEW *view) {
  CTUI_LOOK_CONTROL eject = {.kind = CTUI_LOOK_CTL_CHIP,
                             .glyph = CTUI_LOOK_GLYPH_EJECT};
  int col = ctui_drawn_or_text(self, comp, 0, 0, &eject, CTUI_DRAWN_PICTO_COLS,
                               GLYPH_EJECT, self->w, view->fg, view->bg);

  col += 1;
  for (int i = 0; i < view->count && col < self->w; i++) {
    const CTUI_WM_DEVVIEW_VOL *volume = &view->volumes[i];
    if (i) {
      col += ctui_widget_puts_cut(self, comp, 0, col, ", ", self->w - col,
                                  view->dim_fg, view->bg);
    }

    col += ctui_widget_puts_cut(self, comp, 0, col, volume->name, self->w - col,
                                volume->busy      ? view->warn_fg
                                : volume->mounted ? view->fg
                                                  : view->dim_fg,
                                view->bg);
  }
}

/* 💾 STICK                   29 GB ⏏ */
static void render_volume(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_DEVVIEW *view, int row, int i) {
  const CTUI_WM_DEVVIEW_VOL *volume = &view->volumes[i];
  unsigned char tone = volume->busy      ? view->warn_fg
                       : volume->mounted ? view->good_fg
                                         : view->fg;
  ctui_drawn_picto(
      self, comp, row, 0,
      volume->optical ? CTUI_LOOK_PICTO_DISC : CTUI_LOOK_PICTO_DISK, 0, 0, 0,
      volume->optical ? GLYPH_DISC : GLYPH_DRIVE, 2, tone, view->bg);
  int end = self->w;

  if (volume->busy || volume->removable || volume->mounted) {
    ctui_wm_look_end_chip(&view->hover, self, comp, row,
                          volume->busy ? CTUI_LOOK_GLYPH_BUSY
                                       : CTUI_LOOK_GLYPH_EJECT,
                          volume->busy ? GLYPH_BUSY : GLYPH_EJECT,
                          volume->busy ? view->warn_fg : view->fg, view->bg);
    if (!volume->busy) {
      add_hit(view, row, self->w - 2, self->w, CTUI_WM_DEVVIEW_REMOVE, i);
    }

    end -= 2;
  }

  /* why the last action failed, else the size */
  const char *note = volume->error[0] ? volume->error : volume->size;
  int width = (int)ctui_utf8_width(note);

  if (width && end - width - 1 > 8) {
    end -= width + 1;
    ctui_widget_puts_cut(self, comp, row, end + 1, note, width,
                         volume->error[0] ? view->bad_fg : view->dim_fg,
                         view->bg);
  }

  ctui_widget_puts_cut(self, comp, row, 3, volume->name, end - 3, tone,
                       view->bg);
  if (!volume->busy) {
    add_hit(view, row, 0, end, CTUI_WM_DEVVIEW_ROW, i);
  }
}

void ctui_wm_devview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_DEVVIEW *view = self->widget_data;
  view->hit_count = 0;
  view->bar_rows = 0;

  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  if (!view->loaded || view->count == 0) {
    ctui_widget_puts_cut(self, comp, 0, 0, view->empty, self->w, view->dim_fg,
                         view->bg);
    return;
  }

  if (self->h < 2) {
    render_bar(self, comp, view);
    return;
  }

  int row = 0;
  /* more than fit: a scrollbar in the last column, the rows beside it */
  int rows = self->h - row;

  view->bar_row = row;
  view->bar_rows = view->count > rows && self->w > 12 ? rows : 0;
  self->w -= view->bar_rows > 0;

  for (int i = view->first; i < view->count && row < self->h; i++) {
    render_volume(self, comp, view, row++, i);
  }

  self->w += view->bar_rows > 0;
  if (view->bar_rows) {
    ctui_wm_look_scrollbar(self, comp, view->bar_row, self->w - 1,
                           view->bar_rows, view->count, view->first, view->fg,
                           view->dim_fg, view->bg);
  }
}

int ctui_wm_devview_click(const CTUI_WM_DEVVIEW *view, int row, int col,
                          int button, char *out, size_t cap) {
  for (int h = 0; h < view->hit_count; h++) {
    const CTUI_WM_DEVVIEW_HIT *hit = &view->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }

    const CTUI_WM_DEVVIEW_VOL *volume = &view->volumes[hit->item];
    const char *action;

    if (button == 2) {
      if (!volume->mounted) {
        return 0;
      }

      action = "unmount";
    }

    else if (hit->what == CTUI_WM_DEVVIEW_REMOVE) {
      action = volume->removable ? "remove" : "unmount";
    }

    else {
      action = volume->mounted ? "open" : "mount";
    }

    CTUI_BUF buf = {0};
    ctui_buf_printf(&buf,
                    "{\"cmd\":\"devices\",\"action\":\"%s\",\"id\":", action);
    ctui_json_quote(&buf, volume->id);
    ctui_buf_add(&buf, "}", 1);

    return ctui_buf_move(&buf, out, cap);
  }

  return 0;
}

/* the click test as hover.h asks it */
static int click_of(const void *data, int row, int col, char *out, size_t cap) {
  return ctui_wm_devview_click(data, row, col, 0, out, cap);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_DEVVIEW *view = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (view->bar_rows > 0 &&
      (ctui_scrollbar_held(mouse) ||
       ctui_widget_contains(self, mouse->row, mouse->col))) {
    int to = ctui_scrollbar_mouse(&view->bar, self, view->bar_row, self->w - 1,
                                  view->bar_rows, view->count, view->bar_rows,
                                  view->first, mouse);
    if (to >= 0) {
      view->first = to;
      return 1;
    }
  }

  if (ctui_wm_hover_motion(mouse)) {
    /* the popup's form: the hand, a chip lit */
    return self->h >= 2 &&
           ctui_wm_hover_click(&view->hover, self, mouse, view, click_of);
  }

  if (!ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  if (mouse->action == CTUI_MOUSE_SCROLL_UP ||
      mouse->action == CTUI_MOUSE_SCROLL_DOWN) {
    int first =
        view->first + (mouse->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1);
    if (self->h < 2 || first < 0 || first >= view->count) {
      return 0;
    }

    view->first = first;
    return 1;
  }

  if (mouse->action != CTUI_MOUSE_PRESS ||
      (mouse->button != 0 && mouse->button != 2)) {
    return 0;
  }

  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_devview_click(view, mouse->row - self->y, mouse->col - self->x,
                            mouse->button, cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_DEVVIEW *view = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_devview_clear(view);
    return 1;
  }

  return ctui_wm_devview_load(view, msg);
}

void ctui_wm_devview_setup(CTUI_WIDGET *self) {
  CTUI_WM_DEVVIEW *view = self->widget_data;
  view->conn = (CTUI_WM_HUBCONN){
      .role = "devices", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&view->conn);
}
