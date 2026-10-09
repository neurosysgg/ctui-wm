/* The river window manager: the manage and render sequences */

#include "rwm_internal.h"
#include "json/json.h"

#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- the manage and render sequences --- */

/* fills its area, or floats again */
static void win_toggle_max(RWM *r, WIN *w) {
  if (w->mode == MODE_TILE) {
    ctui_wm_rwm_win_float(r, w);
  } else if (w->mode == MODE_FLOAT) {
    ctui_wm_rwm_win_tile(w, NULL);
  }
}

/* what the pointer did to w's frame since the last manage */
static void win_frame_input(RWM *r, WIN *w, SEAT *seat) {
  CTUI_WM_RWM_PART press = w->frame_press, click = w->frame_click;
  uint32_t resize = w->frame_resize;
  w->frame_press = w->frame_click = CTUI_WM_RWM_PART_NONE;
  w->frame_resize = 0;
  if (!seat) {
    return;
  }
  /* not the window menu's press: focusing the window would take the
   * keyboard from the menu popup, which closes on losing it (an item
   * focuses the window anyway) */
  if (press != CTUI_WM_RWM_PART_NONE || resize) {
    seat->interacted = w; /* focused and raised in seat_manage */
  }
  if (w->frame_menu) {
    int top, side;
    ctui_wm_rwm_win_extents(r, w, &top, &side);
    ctui_wm_rwm_win_menu(r, w, w->placed_x - side + (int)w->menu_x,
                         w->placed_y - top + (int)w->menu_y);
  }
  w->frame_menu = 0;
  if (press == CTUI_WM_RWM_PART_TITLE && w->frame_double) {
    win_toggle_max(r, w);
  } else if (press == CTUI_WM_RWM_PART_TITLE) {
    ctui_wm_rwm_op_start(seat, w, OP_MOVE, 0);
  } else if (resize) {
    ctui_wm_rwm_op_start(seat, w, OP_RESIZE, resize);
  }
  switch (click) {
  case CTUI_WM_RWM_PART_MINIMIZE:
    w->minimized = 1;
    w->dirty = 1;
    if (seat->focused == w) {
      seat->focused = NULL;
    }
    if (seat->interacted == w) {
      seat->interacted = NULL;
    }
    break;
  case CTUI_WM_RWM_PART_MAXIMIZE:
    win_toggle_max(r, w);
    break;
  case CTUI_WM_RWM_PART_CLOSE:
    river_window_v1_close(w->obj);
    break;
  default:
    break;
  }
}

/* the window menu: the supervisor shows it at x/y (the layout's
 * coordinates) on the window's output */
void ctui_wm_rwm_win_menu(RWM *r, WIN *w, int x, int y) {
  if (!w || !w->ident || !w->out || w->closed) {
    return;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"window-menu\",\"id\":");
  ctui_json_quote(&b, w->ident);
  ctui_buf_printf(&b, ",\"output\":");
  ctui_json_quote(&b, w->out->name);
  ctui_buf_printf(&b,
                  ",\"x\":%d,\"y\":%d,\"fullscreen\":%s,"
                  "\"floating\":%s}",
                  x - w->out->box.x, y - w->out->box.y,
                  w->mode == MODE_FULLSCREEN ? "true" : "false",
                  w->mode == MODE_FLOAT ? "true" : "false");
  ctui_wm_rwm_hub_send(r, b.s);
  free(b.s);
}

/* the frames' callbacks: remembered for the next manage */
void ctui_wm_rwm_frame_pressed(void *ctx, void *win, CTUI_WM_RWM_PART part,
                               uint32_t edges, int double_click) {
  RWM *r = ctx;
  WIN *w = win;
  if (part == CTUI_WM_RWM_PART_NONE) {
    w->frame_resize = edges;
  } else {
    w->frame_press = part;
    w->frame_double = double_click;
  }
  river_window_manager_v1_manage_dirty(r->wm);
}

void ctui_wm_rwm_frame_menu(void *ctx, void *win, double x, double y) {
  RWM *r = ctx;
  WIN *w = win;
  w->frame_menu = 1;
  w->menu_x = x, w->menu_y = y;
  river_window_manager_v1_manage_dirty(r->wm);
}

void ctui_wm_rwm_frame_clicked(void *ctx, void *win, CTUI_WM_RWM_PART part) {
  RWM *r = ctx;
  WIN *w = win;
  w->frame_click = part;
  river_window_manager_v1_manage_dirty(r->wm);
}

/* writes where the windows are when that changed (not mid-drag) */
static void memory_save(RWM *r) {
  if (!r->memory.instance[0]) {
    return;
  }
  for (int i = 0; i < r->seat_count; i++) {
    if (r->seats[i]->op != OP_NONE) {
      return;
    }
  }
  CTUI_WM_RWM_MEMORY m = {0};
  memcpy(m.instance, r->memory.instance, sizeof m.instance);
  for (int i = 0; i < r->win_count; i++) {
    WIN *w = r->wins[i];
    if (!w->ident || w->closed || w->is_new) {
      continue;
    }
    if (w->restoring || !w->out || !w->out->name[0]) {
      /* not placed by this WM yet: what the last one knew */
      const CTUI_WM_RWM_MEM *was =
          w->restoring ? &w->restore
                       : ctui_wm_rwm_mem_find(&r->memory, w->ident);
      if (was) {
        ctui_wm_rwm_mem_add(&m, was);
      }
      continue;
    }
    CTUI_WM_RWM_MEM e = {0};
    snprintf(e.id, sizeof e.id, "%s", w->ident);
    snprintf(e.output, sizeof e.output, "%s", w->out->name);
    e.mode = w->mode;
    e.before_fs = w->mode == MODE_FULLSCREEN ? w->before_fs : w->mode;
    snprintf(e.zone, sizeof e.zone, "%s", w->zone);
    if (w->parent && w->parent->ident) {
      snprintf(e.parent, sizeof e.parent, "%s", w->parent->ident);
    }
    if (e.before_fs == MODE_FLOAT) {
      e.box = (CTUI_WM_RWM_BOX){w->box.x - w->out->box.x,
                                w->box.y - w->out->box.y, w->box.w, w->box.h};
    }
    ctui_wm_rwm_mem_add(&m, &e);
  }
  char *json = ctui_wm_rwm_mem_json(&m);
  if (json && (!r->mem_saved || strcmp(json, r->mem_saved) != 0)) {
    if (ctui_wm_rwm_mem_save(RWM_MEMORY_FILE, json) != 0) {
      ctui_logf(E_WRN, "[CTUI_WM:RIVER] - can't write %s\n", RWM_MEMORY_FILE);
    }
    free(r->mem_saved);
    r->mem_saved = json;
    json = NULL;
  }
  free(json);
  ctui_wm_rwm_mem_clear(&r->memory);
  r->memory = m;
}

void ctui_wm_rwm_wm_manage_start(void *d, struct river_window_manager_v1 *m) {
  (void)m;
  RWM *r = d;
  for (int i = 0; i < r->out_count;) {
    OUT *o = r->outs[i];
    if (!o->removed) {
      i++;
      continue;
    }
    r->outs[i] = r->outs[--r->out_count];
    OUT *other = ctui_wm_rwm_out_at(r, 0, 0);
    for (int k = 0; k < r->win_count; k++) {
      if (r->wins[k]->out == o) {
        r->wins[k]->out = other;
        r->wins[k]->dirty = 1;
        r->wins[k]->center = r->wins[k]->mode == MODE_FLOAT;
        if (other && r->wins[k]->mode == MODE_FULLSCREEN) {
          river_window_v1_fullscreen(r->wins[k]->obj, other->obj);
        }
      }
    }
    if (o->ls) {
      river_layer_shell_output_v1_destroy(o->ls);
    }
    if (o->wl) {
      wl_output_destroy(o->wl);
    }
    river_output_v1_destroy(o->obj);
    free(o);
    r->outputs_changed = 1;
  }
  for (int i = r->win_count - 1; i >= 0; i--) {
    if (i < r->win_count && r->wins[i]->closed) {
      ctui_wm_rwm_win_destroy(r, r->wins[i]);
    }
  }
  for (int i = r->seat_count - 1; i >= 0; i--) {
    if (r->seats[i]->removed) {
      ctui_wm_rwm_seat_destroy(r, r->seats[i]);
    }
  }
  SEAT *seat = ctui_wm_rwm_seat_current(r);
  if (r->outputs_changed && r->ls && r->out_count) {
    river_layer_shell_output_v1_set_default(r->outs[0]->ls);
  }
  for (int i = 0; i < r->win_count; i++) {
    WIN *w = r->wins[i];
    if (w->is_new) {
      ctui_wm_rwm_win_first_manage(r, w, seat);
      /* a new window gets the focus; the ones a restarted WM inherits
       * don't, the top one keeps it */
      if (seat && r->managed) {
        seat->interacted = w;
      }
    }
    if (w->redecorate) {
      w->redecorate = 0;
      ctui_wm_rwm_win_decorate(r, w, 0);
    }
    if (!w->out) {
      w->out = ctui_wm_rwm_out_at(r, 0, 0);
    }
    if (w->restoring) {
      ctui_wm_rwm_win_restore(r, w);
    }
    ctui_wm_rwm_win_requests(r, w);
    if (w->req_move || w->req_resize) {
      SEAT *s = river_seat_v1_get_user_data(w->req_move ? w->req_move
                                                        : w->req_resize);
      ctui_wm_rwm_op_start(s, w, w->req_move ? OP_MOVE : OP_RESIZE,
                           w->req_edges);
      w->req_move = w->req_resize = NULL;
    }
    win_frame_input(r, w, seat);
  }
  ctui_wm_rwm_hub_commands(r, seat);
  for (int i = 0; i < r->seat_count; i++) {
    ctui_wm_rwm_seat_manage(r, r->seats[i]);
  }
  for (int i = 0; i < r->win_count; i++) {
    if (r->wins[i]->out) {
      ctui_wm_rwm_win_propose(r, r->wins[i]);
    }
  }
  r->outputs_changed = 0;
  r->managed = 1;
  river_window_manager_v1_manage_finish(r->wm);
  ctui_wm_rwm_hub_report(r, seat);
  memory_save(r);
}

static void win_render(RWM *r, WIN *w, int focused) {
  int show = !ctui_wm_rwm_win_minimized(w);
  if (show != w->shown) {
    if (show) {
      river_window_v1_show(w->obj);
    } else {
      river_window_v1_hide(w->obj);
    }
    w->shown = show;
  }
  if (!show || !w->out || w->mode == MODE_FULLSCREEN || w->w <= 0) {
    if (w->frame) {
      ctui_wm_rwm_frame_render(w->frame, 0, 0, 0, 0, NULL);
    }
    return;
  }
  int top, side;
  ctui_wm_rwm_win_extents(r, w, &top, &side);
  int x, y;
  if (w->mode == MODE_TILE) {
    CTUI_WM_RWM_BOX b = ctui_wm_rwm_tile_box(r, w);
    x = b.x, y = b.y;
  } else {
    if (w->center) {
      CTUI_WM_RWM_BOX within =
          w->parent && w->parent->out
              ? (CTUI_WM_RWM_BOX){w->parent->placed_x, w->parent->placed_y,
                                  w->parent->w, w->parent->h}
              : ctui_wm_rwm_out_area(r, w->out);
      /* the frame centered, and kept on screen */
      CTUI_WM_RWM_BOX c =
          ctui_wm_rwm_center(within, w->w + 2 * side, w->h + top + side);
      w->box.x = c.x + side, w->box.y = c.y + top;
      w->center = 0;
    }
    /* resizing from the left or top: the right or bottom edge stays */
    if (w->resize_edges & RIVER_WINDOW_V1_EDGES_LEFT) {
      w->box.x = w->resize_from.x + w->resize_from.w - w->w;
    }
    if (w->resize_edges & RIVER_WINDOW_V1_EDGES_TOP) {
      w->box.y = w->resize_from.y + w->resize_from.h - w->h;
    }
    w->box.w = w->w, w->box.h = w->h;
    x = w->box.x, y = w->box.y;
  }
  if (x != w->placed_x || y != w->placed_y) {
    river_node_v1_set_position(w->node, x, y);
    w->placed_x = x, w->placed_y = y;
  }
  /* river's own border, unless a look's frame is drawn round it instead */
  int looked = r->rules.frames == CTUI_WM_RWM_FRAMES_LOOK &&
               ctui_wm_rwm_win_framed(r, w);
  int border = w->ssd && r->rules.border > 0 && !looked ? focused : -1;
  if (border != w->border) {
    w->border = border;
    const uint8_t *c = focused ? r->rules.active : r->rules.inactive;
    /* the protocol's colors are 32-bit, premultiplied alpha; none = width
     * 0 (a window gone CSD, borders off in the config) */
    river_window_v1_set_borders(
        w->obj,
        RIVER_WINDOW_V1_EDGES_TOP | RIVER_WINDOW_V1_EDGES_BOTTOM |
            RIVER_WINDOW_V1_EDGES_LEFT | RIVER_WINDOW_V1_EDGES_RIGHT,
        border >= 0 ? r->rules.border : 0, c[0] * 0x01010101u,
        c[1] * 0x01010101u, c[2] * 0x01010101u, c[3] * 0x01010101u);
  }
  if (ctui_wm_rwm_win_framed(r, w) && !w->frame) {
    w->frame = ctui_wm_rwm_frame_new(r->frames, w->obj, w);
  }
  if (w->frame) {
    int fixed = w->max_w > 0 && w->max_h > 0 && w->min_w == w->max_w &&
                w->min_h == w->max_h;
    CTUI_WM_RWM_TITLEBAR bar = {
        .title = w->title ? w->title : (w->app_id ? w->app_id : ""),
        .buttons = w->parent ? CTUI_WM_RWM_BTN_CLOSE
                   : fixed   ? CTUI_WM_RWM_BTN_MINIMIZE | CTUI_WM_RWM_BTN_CLOSE
                             : CTUI_WM_RWM_BTN_ALL,
        .active = focused,
        .look =
            r->rules.frames == CTUI_WM_RWM_FRAMES_LOOK ? &r->rules.look : NULL,
        .maximized = w->mode == MODE_TILE,
        .icon = w->icon,
    };
    memcpy(bar.bg, focused ? r->rules.active : r->rules.inactive, 3);
    ctui_wm_rwm_frame_render(w->frame, ctui_wm_rwm_win_framed(r, w), w->w, w->h,
                             ctui_wm_rwm_frame_border(r), &bar);
  }
}

void ctui_wm_rwm_wm_render_start(void *d, struct river_window_manager_v1 *m) {
  (void)m;
  RWM *r = d;
  SEAT *seat = ctui_wm_rwm_seat_current(r);
  for (int i = 0; i < r->seat_count; i++) {
    SEAT *s = r->seats[i];
    if (s->op == OP_MOVE && s->op_win) {
      s->op_win->box.x = s->op_start.x + s->op_dx;
      s->op_win->box.y = s->op_start.y + s->op_dy;
    }
    if (s->op == OP_SWEEP) {
      if (!s->sweep) {
        s->sweep = ctui_wm_rwm_sweep_new(r->frames, r->wm, r->rules.active,
                                         r->rules.border);
      }
      CTUI_WM_RWM_BOX b =
          ctui_wm_rwm_sweep_box(s->sweep_x, s->sweep_y, s->op_dx, s->op_dy);
      ctui_wm_rwm_sweep_render(s->sweep, b.x, b.y, b.w, b.h);
    }
  }
  for (int i = 0; i < r->win_count; i++) {
    win_render(r, r->wins[i],
               seat && seat->focused == r->wins[i] && !seat->layer_focus);
  }
  if (r->restack) {
    for (int i = 0; i < r->win_count; i++) {
      river_node_v1_place_top(r->wins[i]->node);
    }
    /* children stay above their parents */
    for (int i = 0; i < r->win_count; i++) {
      if (r->wins[i]->parent) {
        river_node_v1_place_above(r->wins[i]->node, r->wins[i]->parent->node);
      }
    }
    r->restack = 0;
  }
  river_window_manager_v1_render_finish(r->wm);
}
