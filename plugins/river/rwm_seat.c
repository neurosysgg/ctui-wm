/* The river window manager: seats, their bindings, pointer operations */

/* setsid() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "base/spawn.h"
#include "rwm_internal.h"
#include "json/json.h"

#include <linux/input-event-codes.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* --- seats --- */

/* `win` moved or resized from here on (a tiled one floats where it is) */
static void op_take(SEAT *seat, WIN *win, OP op, uint32_t edges) {
  RWM *rwm = seat->rwm;
  if (win->mode == MODE_TILE) {
    /* leaves the tiling where it is, at its current size */
    win->box = (CTUI_WM_RWM_BOX){win->placed_x, win->placed_y, win->w, win->h};
    win->center = 0;
    ctui_wm_rwm_win_float(rwm, win);
  }

  seat->op = op;
  seat->op_win = win;
  seat->op_start = win->box;
  seat->op_dx = seat->op_dy = seat->op_release = 0;
  seat->op_edges = edges;

  if (op == OP_RESIZE) {
    river_window_v1_inform_resize_start(win->obj);
    win->resize_edges = edges;
    win->resize_from = win->box;
  }
}

void ctui_wm_rwm_op_start(SEAT *seat, WIN *win, OP op, uint32_t edges) {
  if (!win || seat->op != OP_NONE || win->mode == MODE_FULLSCREEN) {
    return;
  }

  if (op == OP_MOVE && win->mode == MODE_TILE) {
    /* stays tiled until the pointer moves (op_manage) */
    seat->op = OP_GRAB;
    seat->op_win = win;
    seat->op_dx = seat->op_dy = seat->op_release = 0;
  }

  else {
    op_take(seat, win, op, edges);
  }

  river_seat_v1_op_start_pointer(seat->obj);
}

/* a Super+right press on `win`: nothing changes until the pointer moves */
static void click_start(SEAT *seat, WIN *win) {
  if (!win || seat->op != OP_NONE) {
    return;
  }

  seat->op = OP_CLICK;
  seat->op_win = win;
  seat->sweep_x = seat->px;
  seat->sweep_y = seat->py;
  seat->op_dx = seat->op_dy = seat->op_release = 0;
  river_seat_v1_op_start_pointer(seat->obj);
}

/* a Super+middle press: sweeps a box from the pointer */
static void sweep_start(SEAT *seat) {
  if (seat->op != OP_NONE || !seat->rwm->rules.sweep) {
    return;
  }

  seat->op = OP_SWEEP;
  seat->op_win = NULL;
  seat->sweep_x = seat->px;
  seat->sweep_y = seat->py;
  seat->op_dx = seat->op_dy = seat->op_release = 0;
  river_seat_v1_op_start_pointer(seat->obj);
}

/* the button's up: a box big enough opens the sweep command in it */
static void sweep_end(SEAT *seat) {
  RWM *rwm = seat->rwm;
  CTUI_WM_RWM_BOX box = ctui_wm_rwm_sweep_box(seat->sweep_x, seat->sweep_y,
                                              seat->op_dx, seat->op_dy);

  ctui_wm_rwm_sweep_free(seat->sweep);
  seat->sweep = NULL;

  if (box.w < SWEEP_MIN || box.h < SWEEP_MIN || !rwm->rules.sweep) {
    return; /* a click, or a slip: nothing */
  }

  rwm->sweep_box = box;
  rwm->sweep_until = ctui_wm_rwm_now_ms() + SWEEP_WAIT_MS;
  ctui_wm_rwm_spawn(rwm, rwm->rules.sweep);
}

static void op_manage(SEAT *seat) {
  if (seat->op == OP_NONE) {
    return;
  }

  if (seat->op == OP_GRAB) {
    if (seat->op_release) {
      river_seat_v1_op_end(seat->obj);
      seat->op = OP_NONE;
      seat->op_win = NULL;
      seat->op_release = 0;

      return;
    }

    if (abs(seat->op_dx) < CLICK_SLOP && abs(seat->op_dy) < CLICK_SLOP) {
      return;
    }

    /* a drag after all: floats where it is, the move from the press */
    int dx = seat->op_dx;
    int dy = seat->op_dy;

    op_take(seat, seat->op_win, OP_MOVE, 0);
    seat->op_dx = dx;
    seat->op_dy = dy;
  }

  if (seat->op == OP_CLICK) {
    WIN *win = seat->op_win;
    if (seat->op_release) {
      river_seat_v1_op_end(seat->obj);
      seat->op = OP_NONE;
      seat->op_win = NULL;
      seat->op_release = 0;
      ctui_wm_rwm_win_menu(seat->rwm, win, seat->sweep_x, seat->sweep_y);

      return;
    }

    if (abs(seat->op_dx) < CLICK_SLOP && abs(seat->op_dy) < CLICK_SLOP) {
      return;
    }

    if (win->mode == MODE_FULLSCREEN) {
      return; /* no resizing it; letting go still opens the menu */
    }

    /* a drag after all: the resize, from where the press was */
    int dx = seat->op_dx;
    int dy = seat->op_dy;

    op_take(seat, win, OP_RESIZE,
            RIVER_WINDOW_V1_EDGES_BOTTOM | RIVER_WINDOW_V1_EDGES_RIGHT);
    seat->op_dx = dx;
    seat->op_dy = dy;
  }

  if (seat->op == OP_SWEEP) {
    if (seat->op_release) {
      sweep_end(seat);
      river_seat_v1_op_end(seat->obj);
      seat->op = OP_NONE;
      seat->op_release = 0;
    }

    return;
  }

  WIN *win = seat->op_win;
  if (seat->op_release) {
    if (seat->op == OP_RESIZE) {
      river_window_v1_inform_resize_end(win->obj);
      win->resize_edges = 0;
    }

    river_seat_v1_op_end(seat->obj);
    seat->op = OP_NONE;
    seat->op_win = NULL;
    seat->op_release = 0;

    return;
  }

  if (seat->op == OP_MOVE) {
    win->box.x = seat->op_start.x + seat->op_dx;
    win->box.y = seat->op_start.y + seat->op_dy;
    return;
  }

  int want_w = seat->op_start.w;
  int want_h = seat->op_start.h;

  want_w += seat->op_edges & RIVER_WINDOW_V1_EDGES_LEFT ? -seat->op_dx : 0;
  want_w += seat->op_edges & RIVER_WINDOW_V1_EDGES_RIGHT ? seat->op_dx : 0;
  want_h += seat->op_edges & RIVER_WINDOW_V1_EDGES_TOP ? -seat->op_dy : 0;
  want_h += seat->op_edges & RIVER_WINDOW_V1_EDGES_BOTTOM ? seat->op_dy : 0;
  win->box.w = want_w > 1 ? want_w : 1;
  win->box.h = want_h > 1 ? want_h : 1;
}

static void seat_removed(void *ctx, struct river_seat_v1 *river_seat) {
  (void)river_seat;
  ((SEAT *)ctx)->removed = 1;
}
static void seat_wl_seat(void *ctx, struct river_seat_v1 *river_seat,
                         uint32_t count) {
  (void)ctx, (void)river_seat, (void)count;
}
static void seat_enter(void *ctx, struct river_seat_v1 *river_seat,
                       struct river_window_v1 *w) {
  (void)river_seat;
  ((SEAT *)ctx)->hovered = w ? river_window_v1_get_user_data(w) : NULL;
}
static void seat_leave(void *ctx, struct river_seat_v1 *river_seat) {
  (void)river_seat;
  ((SEAT *)ctx)->hovered = NULL;
}
static void seat_used(SEAT *seat) { seat->rwm->last = seat; }
static void seat_interaction(void *ctx, struct river_seat_v1 *river_seat,
                             struct river_window_v1 *w) {
  (void)river_seat;
  ((SEAT *)ctx)->interacted = w ? river_window_v1_get_user_data(w) : NULL;
  seat_used(ctx);
}
static void seat_shell_interaction(void *ctx, struct river_seat_v1 *river_seat,
                                   struct river_shell_surface_v1 *surface) {
  (void)river_seat, (void)surface;
  seat_used(ctx);
}
static void seat_op_delta(void *ctx, struct river_seat_v1 *river_seat,
                          int32_t dx, int32_t dy) {
  (void)river_seat;
  SEAT *seat = ctx;

  seat->op_dx = dx;
  seat->op_dy = dy;
}
static void seat_op_release(void *ctx, struct river_seat_v1 *river_seat) {
  (void)river_seat;
  ((SEAT *)ctx)->op_release = 1;
}
static void seat_pointer_position(void *ctx, struct river_seat_v1 *river_seat,
                                  int32_t x, int32_t y) {
  (void)river_seat;
  SEAT *seat = ctx;

  seat->px = x;
  seat->py = y;
}

static const struct river_seat_v1_listener SEAT_LISTENER = {
    .removed = seat_removed,
    .wl_seat = seat_wl_seat,
    .pointer_enter = seat_enter,
    .pointer_leave = seat_leave,
    .window_interaction = seat_interaction,
    .shell_surface_interaction = seat_shell_interaction,
    .op_delta = seat_op_delta,
    .op_release = seat_op_release,
    .pointer_position = seat_pointer_position,
};

static void ls_seat_exclusive(void *ctx,
                              struct river_layer_shell_seat_v1 *seat) {
  (void)seat;
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - layer focus: exclusive\n");
  ((SEAT *)ctx)->layer_focus = LAYER_EXCLUSIVE;
}
static void ls_seat_non_exclusive(void *ctx,
                                  struct river_layer_shell_seat_v1 *seat) {
  (void)seat;
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - layer focus: on demand\n");
  ((SEAT *)ctx)->layer_focus = LAYER_ON_DEMAND;
  /* river gives on-demand focus only for a click (Cursor.zig interact) */
  ((SEAT *)ctx)->layer_clicked = 1;
}
static void ls_seat_none(void *ctx,
                         struct river_layer_shell_seat_v1 *layer_shell_seat) {
  (void)layer_shell_seat;
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - layer focus: none\n");
  SEAT *seat = ctx;

  /* an on-demand surface (a popup, the launcher) went away with the
   * keyboard: river leaves it with nobody. After an exclusive one it's
   * the supervisor's flip back to on-demand, and the zone keeps it */
  seat->layer_lost = seat->layer_focus == LAYER_ON_DEMAND;
  seat->layer_focus = 0;
}

static const struct river_layer_shell_seat_v1_listener LS_SEAT = {
    .focus_exclusive = ls_seat_exclusive,
    .focus_non_exclusive = ls_seat_non_exclusive,
    .focus_none = ls_seat_none,
};

static void seat_queue(SEAT *seat, const CTUI_WM_RWM_KEY *key) {
  seat_used(seat);
  if (seat->pending_count < RWM_PENDING) {
    seat->pending[seat->pending_count++] = *key;
  }
}

static void bind_pressed(void *ctx, struct river_xkb_binding_v1 *binding) {
  (void)binding;
  BIND *bind = ctx;

  if (bind->key.tap) {
    bind->armed = 1;
  }

  else {
    seat_queue(bind->seat, &bind->key);
  }
}
static void bind_released(void *ctx, struct river_xkb_binding_v1 *binding) {
  (void)binding;
  BIND *bind = ctx;

  if (bind->key.tap && bind->armed) {
    seat_queue(bind->seat, &bind->key);
  }

  bind->armed = 0;
}
static void bind_stop_repeat(void *ctx, struct river_xkb_binding_v1 *binding) {
  (void)binding;
  /* another key went down while this one was held: no tap */
  ((BIND *)ctx)->armed = 0;
}

static const struct river_xkb_binding_v1_listener BINDING = {
    .pressed = bind_pressed,
    .released = bind_released,
    .stop_repeat = bind_stop_repeat,
};

static void xseat_ate(void *ctx, struct river_xkb_bindings_seat_v1 *seat) {
  (void)ctx, (void)seat;
}
static void
xseat_modifiers(void *ctx, struct river_xkb_bindings_seat_v1 *xkb_bindings_seat,
                uint32_t old, uint32_t now) {
  (void)xkb_bindings_seat;
  SEAT *seat = ctx;

  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - modifiers %#x -> %#x\n", old, now);
  if (seat->sw_count && !(now & seat->sw_mods) && !seat->sw_end) {
    seat->sw_end = 1;
  }
}
static const struct river_xkb_bindings_seat_v1_listener XSEAT = {
    .ate_unbound_key = xseat_ate,
    .modifiers_update = xseat_modifiers,
};
static void pbind_pressed(void *ctx, struct river_pointer_binding_v1 *binding) {
  SEAT *seat = ctx;
  seat_used(seat);

  /* a Super+drag is not a Super tap */
  for (int i = 0; i < seat->bind_count; i++) {
    seat->binds[i].armed = 0;
  }

  if (binding == seat->move_btn) {
    seat->move_pressed = 1;
  }

  else if (binding == seat->sweep_btn) {
    seat->sweep_pressed = 1;
  }

  else {
    seat->resize_pressed = 1;
  }
}
static void pbind_released(void *ctx,
                           struct river_pointer_binding_v1 *binding) {
  (void)ctx, (void)binding;
}

static const struct river_pointer_binding_v1_listener POINTER_BINDING = {
    .pressed = pbind_pressed,
    .released = pbind_released,
};

static void seat_unbind(SEAT *seat) {
  for (int i = 0; i < seat->bind_count; i++) {
    river_xkb_binding_v1_destroy(seat->binds[i].obj);
  }

  free(seat->binds);
  seat->binds = NULL;
  seat->bind_count = 0;
}

/* (re)creates `seat`'s key bindings from the rules (manage sequence) */
static void seat_bind(RWM *rwm, SEAT *seat) {
  seat_unbind(seat);
  if (!rwm->xkb || !rwm->rules.key_count) {
    return;
  }

  seat->binds = calloc((size_t)rwm->rules.key_count, sizeof *seat->binds);
  if (!seat->binds) {
    return;
  }

  for (int i = 0; i < rwm->rules.key_count; i++) {
    BIND *bind = &seat->binds[seat->bind_count++];
    bind->seat = seat;
    bind->key = rwm->rules.keys[i];
    bind->obj = river_xkb_bindings_v1_get_xkb_binding(
        rwm->xkb, seat->obj, bind->key.keysym, bind->key.mods);
    river_xkb_binding_v1_add_listener(bind->obj, &BINDING, bind);
    river_xkb_binding_v1_enable(bind->obj);
  }
}

void ctui_wm_rwm_wm_seat(void *ctx, struct river_window_manager_v1 *manager,
                         struct river_seat_v1 *obj) {
  (void)manager;
  RWM *rwm = ctx;
  SEAT *seat = calloc(1, sizeof *seat);
  SEAT **grown =
      realloc(rwm->seats, (size_t)(rwm->seat_count + 1) * sizeof *grown);

  if (grown) {
    /* moved or not, the old block is gone */
    rwm->seats = grown;
  }

  if (!seat || !grown) {
    free(seat);
    return;
  }

  rwm->seats[rwm->seat_count++] = seat;
  seat->rwm = rwm;
  seat->obj = obj;
  seat->is_new = 1;
  river_seat_v1_add_listener(obj, &SEAT_LISTENER, seat);

  if (rwm->ls) {
    seat->ls = river_layer_shell_v1_get_seat(rwm->ls, obj);
    river_layer_shell_seat_v1_add_listener(seat->ls, &LS_SEAT, seat);
  }
}

void ctui_wm_rwm_seat_destroy(RWM *rwm, SEAT *seat) {
  seat_unbind(seat);
  if (seat->sw_esc) {
    river_xkb_binding_v1_destroy(seat->sw_esc);
  }

  free(seat->sw);
  if (seat->xkb_seat) {
    river_xkb_bindings_seat_v1_destroy(seat->xkb_seat);
  }

  if (seat->move_btn) {
    river_pointer_binding_v1_destroy(seat->move_btn);
    river_pointer_binding_v1_destroy(seat->resize_btn);
    river_pointer_binding_v1_destroy(seat->sweep_btn);
  }

  ctui_wm_rwm_sweep_free(seat->sweep);
  if (seat->ls) {
    river_layer_shell_seat_v1_destroy(seat->ls);
  }

  river_seat_v1_destroy(seat->obj);
  int i = 0;

  while (rwm->seats[i] != seat) {
    i++;
  }

  rwm->seats[i] = rwm->seats[--rwm->seat_count];
  if (rwm->last == seat) {
    rwm->last = NULL;
  }

  free(seat);
}

/* the seat the hub's focus is: the last one used, else the first */
SEAT *ctui_wm_rwm_seat_current(RWM *rwm) {
  return rwm->last ? rwm->last : rwm->seat_count ? rwm->seats[0] : NULL;
}

void ctui_wm_rwm_seat_focus(SEAT *seat, WIN *win) {
  RWM *rwm = seat->rwm;
  if (seat->layer_focus == LAYER_EXCLUSIVE) {
    return;
  }

  if (win) {
    win->minimized = 0;
    ctui_wm_rwm_win_raise(rwm, win);
  }

  /* the keyboard in a zone: river says so for a click, but after the
   * supervisor's exclusive flip (ctui_wm_super_focus_zone) it says
   * focus_none while the zone keeps the keyboard -- the supervisor's word
   * for the terminal covers that */
  int away = seat->layer_focus || rwm->term_focused;
  if (seat->focused == win && !away) {
    return;
  }

  if (win) {
    win->focus_seq = ++rwm->focus_seq;
    rwm->term_focused = 0;
  }

  if (away) {
    /* back from a zone, maybe to the window the hub was last told of:
     * tell it again, that's how it knows the zone lost the keyboard */
    rwm->active[0] = '\0';
  }

  seat->layer_focus = 0; /* focus_none follows */
  if (win) {
    river_seat_v1_focus_window(seat->obj, win->obj);
  }

  else {
    river_seat_v1_clear_focus(seat->obj);
  }

  seat->focused = win;
  rwm->restack = 1; /* the border colors */
}

/* the top visible window, preferring out's */
static WIN *top_window(RWM *rwm, OUT *out) {
  for (int pass = 0; pass < 2; pass++) {
    for (int i = rwm->win_count - 1; i >= 0; i--) {
      WIN *win = rwm->wins[i];
      if (ctui_wm_rwm_win_visible(win) && !win->is_new &&
          (pass || !out || win->out == out)) {
        return win;
      }
    }
  }

  return NULL;
}

void ctui_wm_rwm_spawn(RWM *rwm, const char *cmd) {
  /* the WM runs in its state dir (for ctui.log); what it starts gets
   * $HOME, like everything the supervisor starts. Our SIGCHLD's SIG_IGN
   * (it reaps them) is undone before the exec. */
  CTUI_WM_SPAWN spawn = {.argv = (const char *[]){rwm->self_exe, "run", "--",
                                                  "/bin/sh", "-c", cmd, NULL},
                         .cwd = "~",
                         .in = CTUI_WM_SPAWN_INHERIT,
                         .out = CTUI_WM_SPAWN_INHERIT,
                         .err = CTUI_WM_SPAWN_INHERIT,
                         .flags = CTUI_WM_SPAWN_SESSION};
  CTUI_WM_PROC proc;

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
    spawn.argv = (const char *[]){"/bin/sh", "-c", cmd, NULL};
    ctui_wm_spawn(&spawn, &proc);
  }
}

void ctui_wm_rwm_seat_manage(RWM *rwm, SEAT *seat) {
  if (seat->is_new || seat->rebind) {
    seat->is_new = seat->rebind = 0;
    if (seat->sw_count) {
      ctui_wm_rwm_switch_end(seat, 0); /* its binding is going away */
    }

    seat_bind(rwm, seat);
    if (!seat->xkb_seat && rwm->xkb &&
        river_xkb_bindings_v1_get_version(rwm->xkb) >= 3) {
      seat->xkb_seat = river_xkb_bindings_v1_get_seat(rwm->xkb, seat->obj);
      river_xkb_bindings_seat_v1_add_listener(seat->xkb_seat, &XSEAT, seat);
    }

    if (!seat->move_btn) {
      seat->move_btn = river_seat_v1_get_pointer_binding(seat->obj, BTN_LEFT,
                                                         CTUI_WM_RWM_SUPER);
      seat->resize_btn = river_seat_v1_get_pointer_binding(seat->obj, BTN_RIGHT,
                                                           CTUI_WM_RWM_SUPER);
      river_pointer_binding_v1_add_listener(seat->move_btn, &POINTER_BINDING,
                                            seat);
      river_pointer_binding_v1_add_listener(seat->resize_btn, &POINTER_BINDING,
                                            seat);
      seat->sweep_btn = river_seat_v1_get_pointer_binding(seat->obj, BTN_MIDDLE,
                                                          CTUI_WM_RWM_SUPER);
      river_pointer_binding_v1_add_listener(seat->sweep_btn, &POINTER_BINDING,
                                            seat);
      river_pointer_binding_v1_enable(seat->move_btn);
      river_pointer_binding_v1_enable(seat->resize_btn);
      river_pointer_binding_v1_enable(seat->sweep_btn);
    }

    /* the config's, else the environment's; what the WM starts gets it
     * in its environment too */
    const char *theme =
        rwm->rules.cursor ? rwm->rules.cursor : getenv("XCURSOR_THEME");
    const char *env_size = getenv("XCURSOR_SIZE");
    int size = rwm->rules.cursor_size           ? rwm->rules.cursor_size
               : env_size && atoi(env_size) > 0 ? atoi(env_size)
                                                : 24;

    if (theme && *theme) {
      river_seat_v1_set_xcursor_theme(seat->obj, theme, (uint32_t)size);
      if (rwm->rules.cursor || rwm->rules.cursor_size) {
        char num[16];
        snprintf(num, sizeof num, "%d", size);
        setenv("XCURSOR_THEME", theme, 1);
        setenv("XCURSOR_SIZE", num, 1);
      }
    }
  }

  if (seat->interacted) {
    ctui_wm_rwm_seat_focus(seat, seat->interacted);
    seat->interacted = NULL;
  }

  if (seat->layer_lost && !seat->layer_focus) {
    /* the keyboard back where it was: the terminal zone (the supervisor
     * gives it), else our window */
    if (rwm->term_focused) {
      ctui_wm_rwm_hub_send(rwm, "{\"cmd\":\"window\",\"action\":"
                                "\"activate\",\"id\":\"terminal\"}");
    }

    else if (seat->focused && ctui_wm_rwm_win_visible(seat->focused)) {
      river_seat_v1_focus_window(seat->obj, seat->focused->obj);
    }
  }

  seat->layer_lost = 0;
  for (int i = 0; i < seat->pending_count; i++) {
    ctui_wm_rwm_seat_action(seat, &seat->pending[i]);
  }

  seat->pending_count = 0;
  if (seat->sw_count && seat->sw_dirty) {
    seat->sw_dirty = 0;
    seat->sw_sel =
        seat->sw_sel < seat->sw_count ? seat->sw_sel : seat->sw_count - 1;

    if (seat->sw_count < 2) {
      seat->sw_end = seat->sw_end ? seat->sw_end : 2;
    }

    else {
      ctui_wm_rwm_switch_send(rwm, seat, "select");
    }
  }

  if (seat->sw_end || (seat->sw && !seat->sw_count)) {
    ctui_wm_rwm_switch_end(seat, seat->sw_end == 1);
  }

  if (seat->move_pressed) {
    ctui_wm_rwm_op_start(seat, seat->hovered, OP_MOVE, 0);
  }

  if (seat->resize_pressed) {
    click_start(seat, seat->hovered);
  }

  if (seat->sweep_pressed) {
    sweep_start(seat);
  }

  seat->move_pressed = seat->resize_pressed = seat->sweep_pressed = 0;
  op_manage(seat);

  if (!seat->layer_focus &&
      (!seat->focused || !ctui_wm_rwm_win_visible(seat->focused))) {
    ctui_wm_rwm_seat_focus(
        seat, top_window(rwm, ctui_wm_rwm_out_at(rwm, seat->px, seat->py)));
  }

  if (seat->layer_clicked) {
    /* river sent that click before the keyboard, so a kitty zone saw it
     * unfocused and kept its split's old pane: the supervisor puts the
     * keyboard on the pane under the pointer */
    seat->layer_clicked = 0;
    OUT *out = ctui_wm_rwm_out_at(rwm, seat->px, seat->py);

    if (out && seat->layer_focus == LAYER_ON_DEMAND) {
      CTUI_BUF buf = {0};
      ctui_buf_printf(&buf, "{\"cmd\":\"zone-click\",\"output\":");
      ctui_json_quote(&buf, out->name);
      ctui_buf_printf(&buf, ",\"x\":%d,\"y\":%d}", seat->px - out->box.x,
                      seat->py - out->box.y);
      ctui_wm_rwm_hub_send(rwm, buf.s);
      free(buf.s);
    }
  }
}
