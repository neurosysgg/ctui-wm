/* The river window manager: the manage and render sequences */

#include "rwm_internal.h"
#include "json/json.h"

#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- the manage and render sequences --- */

/* fills its area, or floats again */
static void win_toggle_max(RWM *rwm, WIN *win) {
  if (win->mode == MODE_TILE) {
    ctui_wm_rwm_win_float(rwm, win);
  }

  else if (win->mode == MODE_FLOAT) {
    ctui_wm_rwm_win_tile(win, NULL);
  }
}

/* what the pointer did to `win`'s frame since the last manage */
static void win_frame_input(RWM *rwm, WIN *win, SEAT *seat) {
  CTUI_WM_RWM_PART press = win->frame_press;
  CTUI_WM_RWM_PART click = win->frame_click;
  uint32_t resize = win->frame_resize;

  win->frame_press = win->frame_click = CTUI_WM_RWM_PART_NONE;
  win->frame_resize = 0;

  if (!seat) {
    return;
  }

  /* not the window menu's press: focusing the window would take the
   * keyboard from the menu popup, which closes on losing it (an item
   * focuses the window anyway) */
  if (press != CTUI_WM_RWM_PART_NONE || resize) {
    seat->interacted = win; /* focused and raised in seat_manage */
  }

  if (win->frame_menu) {
    int top;
    int side;
    ctui_wm_rwm_win_extents(rwm, win, &top, &side);
    ctui_wm_rwm_win_menu(rwm, win, win->placed_x - side + (int)win->menu_x,
                         win->placed_y - top + (int)win->menu_y);
  }

  win->frame_menu = 0;
  if (press == CTUI_WM_RWM_PART_TITLE && win->frame_double) {
    win_toggle_max(rwm, win);
  }

  else if (press == CTUI_WM_RWM_PART_TITLE) {
    ctui_wm_rwm_op_start(seat, win, OP_MOVE, 0);
  }

  else if (resize) {
    ctui_wm_rwm_op_start(seat, win, OP_RESIZE, resize);
  }

  switch (click) {
  case CTUI_WM_RWM_PART_MINIMIZE:
    win->minimized = 1;
    win->dirty = 1;

    if (seat->focused == win) {
      seat->focused = NULL;
    }

    if (seat->interacted == win) {
      seat->interacted = NULL;
    }

    break;
  case CTUI_WM_RWM_PART_MAXIMIZE:
    win_toggle_max(rwm, win);
    break;
  case CTUI_WM_RWM_PART_CLOSE:
    river_window_v1_close(win->obj);
    break;
  default:
    break;
  }
}

/* the window menu: the supervisor shows it at x/y (the layout's
 * coordinates) on the window's output */
void ctui_wm_rwm_win_menu(RWM *rwm, WIN *win, int x, int y) {
  if (!win || !win->ident || !win->out || win->closed) {
    return;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"cmd\":\"window-menu\",\"id\":");
  ctui_json_quote(&buf, win->ident);
  ctui_buf_printf(&buf, ",\"output\":");
  ctui_json_quote(&buf, win->out->name);
  ctui_buf_printf(&buf,
                  ",\"x\":%d,\"y\":%d,\"fullscreen\":%s,"
                  "\"floating\":%s}",
                  x - win->out->box.x, y - win->out->box.y,
                  win->mode == MODE_FULLSCREEN ? "true" : "false",
                  win->mode == MODE_FLOAT ? "true" : "false");
  ctui_wm_rwm_hub_send(rwm, buf.s);
  free(buf.s);
}

/* the frames' callbacks: remembered for the next manage */
void ctui_wm_rwm_frame_pressed(void *ctx, void *win, CTUI_WM_RWM_PART part,
                               uint32_t edges, int double_click) {
  RWM *rwm = ctx;
  WIN *window = win;

  if (part == CTUI_WM_RWM_PART_NONE) {
    window->frame_resize = edges;
  }

  else {
    window->frame_press = part;
    window->frame_double = double_click;
  }

  river_window_manager_v1_manage_dirty(rwm->wm);
}

void ctui_wm_rwm_frame_menu(void *ctx, void *win, double x, double y) {
  RWM *rwm = ctx;
  WIN *window = win;

  window->frame_menu = 1;
  window->menu_x = x;
  window->menu_y = y;
  river_window_manager_v1_manage_dirty(rwm->wm);
}

void ctui_wm_rwm_frame_clicked(void *ctx, void *win, CTUI_WM_RWM_PART part) {
  RWM *rwm = ctx;
  WIN *window = win;

  window->frame_click = part;
  river_window_manager_v1_manage_dirty(rwm->wm);
}

/* writes where the windows are when that changed (not mid-drag) */
static void memory_save(RWM *rwm) {
  if (!rwm->memory.instance[0]) {
    return;
  }

  for (int i = 0; i < rwm->seat_count; i++) {
    if (rwm->seats[i]->op != OP_NONE) {
      return;
    }
  }

  CTUI_WM_RWM_MEMORY rwm_memory = {0};
  memcpy(rwm_memory.instance, rwm->memory.instance, sizeof rwm_memory.instance);

  for (int i = 0; i < rwm->win_count; i++) {
    WIN *win = rwm->wins[i];
    if (!win->ident || win->closed || win->is_new) {
      continue;
    }

    if (win->restoring || !win->out || !win->out->name[0]) {
      /* not placed by this WM yet: what the last one knew */
      const CTUI_WM_RWM_MEM *was =
          win->restoring ? &win->restore
                         : ctui_wm_rwm_mem_find(&rwm->memory, win->ident);
      if (was) {
        ctui_wm_rwm_mem_add(&rwm_memory, was);
      }

      continue;
    }

    CTUI_WM_RWM_MEM mem = {0};
    snprintf(mem.id, sizeof mem.id, "%s", win->ident);
    snprintf(mem.output, sizeof mem.output, "%s", win->out->name);
    mem.mode = win->mode;
    mem.before_fs = win->mode == MODE_FULLSCREEN ? win->before_fs : win->mode;
    snprintf(mem.zone, sizeof mem.zone, "%s", win->zone);

    if (win->parent && win->parent->ident) {
      snprintf(mem.parent, sizeof mem.parent, "%s", win->parent->ident);
    }

    if (mem.before_fs == MODE_FLOAT) {
      mem.box = (CTUI_WM_RWM_BOX){win->box.x - win->out->box.x,
                                  win->box.y - win->out->box.y, win->box.w,
                                  win->box.h};
    }

    ctui_wm_rwm_mem_add(&rwm_memory, &mem);
  }

  char *json = ctui_wm_rwm_mem_json(&rwm_memory);
  if (json && (!rwm->mem_saved || strcmp(json, rwm->mem_saved) != 0)) {
    if (ctui_wm_rwm_mem_save(RWM_MEMORY_FILE, json) != 0) {
      ctui_logf(E_WRN, "[CTUI_WM:RIVER] - can't write %s\n", RWM_MEMORY_FILE);
    }

    free(rwm->mem_saved);
    rwm->mem_saved = json;
    json = NULL;
  }

  free(json);
  ctui_wm_rwm_mem_clear(&rwm->memory);
  rwm->memory = rwm_memory;
}

void ctui_wm_rwm_wm_manage_start(void *ctx,
                                 struct river_window_manager_v1 *manager) {
  (void)manager;
  RWM *rwm = ctx;

  for (int i = 0; i < rwm->out_count;) {
    OUT *out = rwm->outs[i];
    if (!out->removed) {
      i++;
      continue;
    }

    rwm->outs[i] = rwm->outs[--rwm->out_count];
    OUT *other = ctui_wm_rwm_out_at(rwm, 0, 0);

    for (int k = 0; k < rwm->win_count; k++) {
      if (rwm->wins[k]->out == out) {
        rwm->wins[k]->out = other;
        rwm->wins[k]->dirty = 1;
        rwm->wins[k]->center = rwm->wins[k]->mode == MODE_FLOAT;

        if (other && rwm->wins[k]->mode == MODE_FULLSCREEN) {
          river_window_v1_fullscreen(rwm->wins[k]->obj, other->obj);
        }
      }
    }

    if (out->ls) {
      river_layer_shell_output_v1_destroy(out->ls);
    }

    if (out->wl) {
      wl_output_destroy(out->wl);
    }

    river_output_v1_destroy(out->obj);
    free(out);
    rwm->outputs_changed = 1;
  }

  for (int i = rwm->win_count - 1; i >= 0; i--) {
    if (i < rwm->win_count && rwm->wins[i]->closed) {
      ctui_wm_rwm_win_destroy(rwm, rwm->wins[i]);
    }
  }

  for (int i = rwm->seat_count - 1; i >= 0; i--) {
    if (rwm->seats[i]->removed) {
      ctui_wm_rwm_seat_destroy(rwm, rwm->seats[i]);
    }
  }

  SEAT *seat = ctui_wm_rwm_seat_current(rwm);
  if (rwm->outputs_changed && rwm->ls && rwm->out_count) {
    river_layer_shell_output_v1_set_default(rwm->outs[0]->ls);
  }

  for (int i = 0; i < rwm->win_count; i++) {
    WIN *win = rwm->wins[i];
    if (win->is_new) {
      ctui_wm_rwm_win_first_manage(rwm, win, seat);
      /* a new window gets the focus; the ones a restarted WM inherits
       * don't, the top one keeps it */
      if (seat && rwm->managed) {
        seat->interacted = win;
      }
    }

    if (win->redecorate) {
      win->redecorate = 0;
      ctui_wm_rwm_win_decorate(rwm, win, 0);
    }

    if (!win->out) {
      win->out = ctui_wm_rwm_out_at(rwm, 0, 0);
    }

    if (win->restoring) {
      ctui_wm_rwm_win_restore(rwm, win);
    }

    ctui_wm_rwm_win_requests(rwm, win);
    if (win->req_move || win->req_resize) {
      SEAT *each_seat = river_seat_v1_get_user_data(
          win->req_move ? win->req_move : win->req_resize);
      ctui_wm_rwm_op_start(each_seat, win, win->req_move ? OP_MOVE : OP_RESIZE,
                           win->req_edges);
      win->req_move = win->req_resize = NULL;
    }

    win_frame_input(rwm, win, seat);
  }

  ctui_wm_rwm_hub_commands(rwm, seat);
  for (int i = 0; i < rwm->seat_count; i++) {
    ctui_wm_rwm_seat_manage(rwm, rwm->seats[i]);
  }

  for (int i = 0; i < rwm->win_count; i++) {
    if (rwm->wins[i]->out) {
      ctui_wm_rwm_win_propose(rwm, rwm->wins[i]);
    }
  }

  rwm->outputs_changed = 0;
  rwm->managed = 1;
  river_window_manager_v1_manage_finish(rwm->wm);
  ctui_wm_rwm_hub_report(rwm, seat);
  memory_save(rwm);
}

static void win_render(RWM *rwm, WIN *win, int focused) {
  int show = !ctui_wm_rwm_win_minimized(win);
  if (show != win->shown) {
    if (show) {
      river_window_v1_show(win->obj);
    }

    else {
      river_window_v1_hide(win->obj);
    }

    win->shown = show;
  }

  if (!show || !win->out || win->mode == MODE_FULLSCREEN || win->w <= 0) {
    if (win->frame) {
      ctui_wm_rwm_frame_render(win->frame, 0, 0, 0, 0, NULL);
    }

    return;
  }

  int top;
  int side;
  ctui_wm_rwm_win_extents(rwm, win, &top, &side);

  int x;
  int y;

  if (win->mode == MODE_TILE) {
    CTUI_WM_RWM_BOX rwm_box = ctui_wm_rwm_tile_box(rwm, win);
    x = rwm_box.x;
    y = rwm_box.y;
  }

  else {
    if (win->center) {
      CTUI_WM_RWM_BOX within =
          win->parent && win->parent->out
              ? (CTUI_WM_RWM_BOX){win->parent->placed_x, win->parent->placed_y,
                                  win->parent->w, win->parent->h}
              : ctui_wm_rwm_out_area(rwm, win->out);
      /* the frame centered, and kept on screen */
      CTUI_WM_RWM_BOX clip_box =
          ctui_wm_rwm_center(within, win->w + 2 * side, win->h + top + side);

      win->box.x = clip_box.x + side;
      win->box.y = clip_box.y + top;
      win->center = 0;
    }

    /* resizing from the left or top: the right or bottom edge stays */
    if (win->resize_edges & RIVER_WINDOW_V1_EDGES_LEFT) {
      win->box.x = win->resize_from.x + win->resize_from.w - win->w;
    }

    if (win->resize_edges & RIVER_WINDOW_V1_EDGES_TOP) {
      win->box.y = win->resize_from.y + win->resize_from.h - win->h;
    }

    win->box.w = win->w;
    win->box.h = win->h;
    x = win->box.x;
    y = win->box.y;
  }

  if (x != win->placed_x || y != win->placed_y) {
    river_node_v1_set_position(win->node, x, y);
    win->placed_x = x;
    win->placed_y = y;
  }

  /* river's own border, unless a look's frame is drawn round it instead */
  int looked = rwm->rules.frames == CTUI_WM_RWM_FRAMES_LOOK &&
               ctui_wm_rwm_win_framed(rwm, win);
  int border = win->ssd && rwm->rules.border > 0 && !looked ? focused : -1;

  if (border != win->border) {
    win->border = border;
    const uint8_t *bytes = focused ? rwm->rules.active : rwm->rules.inactive;

    /* the protocol's colors are 32-bit, premultiplied alpha; none = width
     * 0 (a window gone CSD, borders off in the config) */
    river_window_v1_set_borders(
        win->obj,
        RIVER_WINDOW_V1_EDGES_TOP | RIVER_WINDOW_V1_EDGES_BOTTOM |
            RIVER_WINDOW_V1_EDGES_LEFT | RIVER_WINDOW_V1_EDGES_RIGHT,
        border >= 0 ? rwm->rules.border : 0, bytes[0] * 0x01010101u,
        bytes[1] * 0x01010101u, bytes[2] * 0x01010101u, bytes[3] * 0x01010101u);
  }

  if (ctui_wm_rwm_win_framed(rwm, win) && !win->frame) {
    win->frame = ctui_wm_rwm_frame_new(rwm->frames, win->obj, win);
  }

  if (win->frame) {
    int fixed = win->max_w > 0 && win->max_h > 0 && win->min_w == win->max_w &&
                win->min_h == win->max_h;
    CTUI_WM_RWM_TITLEBAR bar = {
        .title = win->title ? win->title : (win->app_id ? win->app_id : ""),
        .buttons = win->parent ? CTUI_WM_RWM_BTN_CLOSE
                   : fixed ? CTUI_WM_RWM_BTN_MINIMIZE | CTUI_WM_RWM_BTN_CLOSE
                           : CTUI_WM_RWM_BTN_ALL,
        .active = focused,
        .look = rwm->rules.frames == CTUI_WM_RWM_FRAMES_LOOK ? &rwm->rules.look
                                                             : NULL,
        .maximized = win->mode == MODE_TILE,
        .icon = win->icon,
    };

    memcpy(bar.bg, focused ? rwm->rules.active : rwm->rules.inactive, 3);
    ctui_wm_rwm_frame_render(win->frame, ctui_wm_rwm_win_framed(rwm, win),
                             win->w, win->h, ctui_wm_rwm_frame_border(rwm),
                             &bar);
  }
}

void ctui_wm_rwm_wm_render_start(void *ctx,
                                 struct river_window_manager_v1 *manager) {
  (void)manager;
  RWM *rwm = ctx;
  SEAT *seat = ctui_wm_rwm_seat_current(rwm);

  for (int i = 0; i < rwm->seat_count; i++) {
    SEAT *each_seat = rwm->seats[i];
    if (each_seat->op == OP_MOVE && each_seat->op_win) {
      each_seat->op_win->box.x = each_seat->op_start.x + each_seat->op_dx;
      each_seat->op_win->box.y = each_seat->op_start.y + each_seat->op_dy;
    }

    if (each_seat->op == OP_SWEEP) {
      if (!each_seat->sweep) {
        each_seat->sweep = ctui_wm_rwm_sweep_new(
            rwm->frames, rwm->wm, rwm->rules.active, rwm->rules.border);
      }

      CTUI_WM_RWM_BOX rwm_box =
          ctui_wm_rwm_sweep_box(each_seat->sweep_x, each_seat->sweep_y,
                                each_seat->op_dx, each_seat->op_dy);
      ctui_wm_rwm_sweep_render(each_seat->sweep, rwm_box.x, rwm_box.y,
                               rwm_box.w, rwm_box.h);
    }
  }

  for (int i = 0; i < rwm->win_count; i++) {
    win_render(rwm, rwm->wins[i],
               seat && seat->focused == rwm->wins[i] && !seat->layer_focus);
  }

  if (rwm->restack) {
    for (int i = 0; i < rwm->win_count; i++) {
      river_node_v1_place_top(rwm->wins[i]->node);
    }

    /* children stay above their parents */
    for (int i = 0; i < rwm->win_count; i++) {
      if (rwm->wins[i]->parent) {
        river_node_v1_place_above(rwm->wins[i]->node,
                                  rwm->wins[i]->parent->node);
      }
    }

    rwm->restack = 0;
  }

  river_window_manager_v1_render_finish(rwm->wm);
}
