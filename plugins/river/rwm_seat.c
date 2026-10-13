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

/* w moved or resized from here on (a tiled one floats where it is) */
static void op_take(SEAT *s, WIN *w, OP op, uint32_t edges) {
  RWM *r = s->rwm;
  if (w->mode == MODE_TILE) {
    /* leaves the tiling where it is, at its current size */
    w->box = (CTUI_WM_RWM_BOX){w->placed_x, w->placed_y, w->w, w->h};
    w->center = 0;
    ctui_wm_rwm_win_float(r, w);
  }
  s->op = op;
  s->op_win = w;
  s->op_start = w->box;
  s->op_dx = s->op_dy = s->op_release = 0;
  s->op_edges = edges;
  if (op == OP_RESIZE) {
    river_window_v1_inform_resize_start(w->obj);
    w->resize_edges = edges;
    w->resize_from = w->box;
  }
}

void ctui_wm_rwm_op_start(SEAT *s, WIN *w, OP op, uint32_t edges) {
  if (!w || s->op != OP_NONE || w->mode == MODE_FULLSCREEN) {
    return;
  }
  if (op == OP_MOVE && w->mode == MODE_TILE) {
    /* stays tiled until the pointer moves (op_manage) */
    s->op = OP_GRAB;
    s->op_win = w;
    s->op_dx = s->op_dy = s->op_release = 0;
  } else {
    op_take(s, w, op, edges);
  }
  river_seat_v1_op_start_pointer(s->obj);
}

/* a Super+right press on w: nothing changes until the pointer moves */
static void click_start(SEAT *s, WIN *w) {
  if (!w || s->op != OP_NONE) {
    return;
  }
  s->op = OP_CLICK;
  s->op_win = w;
  s->sweep_x = s->px, s->sweep_y = s->py;
  s->op_dx = s->op_dy = s->op_release = 0;
  river_seat_v1_op_start_pointer(s->obj);
}

/* a Super+middle press: sweeps a box from the pointer */
static void sweep_start(SEAT *s) {
  if (s->op != OP_NONE || !s->rwm->rules.sweep) {
    return;
  }
  s->op = OP_SWEEP;
  s->op_win = NULL;
  s->sweep_x = s->px, s->sweep_y = s->py;
  s->op_dx = s->op_dy = s->op_release = 0;
  river_seat_v1_op_start_pointer(s->obj);
}

/* the button's up: a box big enough opens the sweep command in it */
static void sweep_end(SEAT *s) {
  RWM *r = s->rwm;
  CTUI_WM_RWM_BOX b =
      ctui_wm_rwm_sweep_box(s->sweep_x, s->sweep_y, s->op_dx, s->op_dy);
  ctui_wm_rwm_sweep_free(s->sweep);
  s->sweep = NULL;
  if (b.w < SWEEP_MIN || b.h < SWEEP_MIN || !r->rules.sweep) {
    return; /* a click, or a slip: nothing */
  }
  r->sweep_box = b;
  r->sweep_until = ctui_wm_rwm_now_ms() + SWEEP_WAIT_MS;
  ctui_wm_rwm_spawn(r, r->rules.sweep);
}

static void op_manage(SEAT *s) {
  if (s->op == OP_NONE) {
    return;
  }
  if (s->op == OP_GRAB) {
    if (s->op_release) {
      river_seat_v1_op_end(s->obj);
      s->op = OP_NONE;
      s->op_win = NULL;
      s->op_release = 0;
      return;
    }
    if (abs(s->op_dx) < CLICK_SLOP && abs(s->op_dy) < CLICK_SLOP) {
      return;
    }
    /* a drag after all: floats where it is, the move from the press */
    int dx = s->op_dx, dy = s->op_dy;
    op_take(s, s->op_win, OP_MOVE, 0);
    s->op_dx = dx, s->op_dy = dy;
  }
  if (s->op == OP_CLICK) {
    WIN *w = s->op_win;
    if (s->op_release) {
      river_seat_v1_op_end(s->obj);
      s->op = OP_NONE;
      s->op_win = NULL;
      s->op_release = 0;
      ctui_wm_rwm_win_menu(s->rwm, w, s->sweep_x, s->sweep_y);
      return;
    }
    if (abs(s->op_dx) < CLICK_SLOP && abs(s->op_dy) < CLICK_SLOP) {
      return;
    }
    if (w->mode == MODE_FULLSCREEN) {
      return; /* no resizing it; letting go still opens the menu */
    }
    /* a drag after all: the resize, from where the press was */
    int dx = s->op_dx, dy = s->op_dy;
    op_take(s, w, OP_RESIZE,
            RIVER_WINDOW_V1_EDGES_BOTTOM | RIVER_WINDOW_V1_EDGES_RIGHT);
    s->op_dx = dx, s->op_dy = dy;
  }
  if (s->op == OP_SWEEP) {
    if (s->op_release) {
      sweep_end(s);
      river_seat_v1_op_end(s->obj);
      s->op = OP_NONE;
      s->op_release = 0;
    }
    return;
  }
  WIN *w = s->op_win;
  if (s->op_release) {
    if (s->op == OP_RESIZE) {
      river_window_v1_inform_resize_end(w->obj);
      w->resize_edges = 0;
    }
    river_seat_v1_op_end(s->obj);
    s->op = OP_NONE;
    s->op_win = NULL;
    s->op_release = 0;
    return;
  }
  if (s->op == OP_MOVE) {
    w->box.x = s->op_start.x + s->op_dx;
    w->box.y = s->op_start.y + s->op_dy;
    return;
  }
  int wd = s->op_start.w, ht = s->op_start.h;
  wd += s->op_edges & RIVER_WINDOW_V1_EDGES_LEFT ? -s->op_dx : 0;
  wd += s->op_edges & RIVER_WINDOW_V1_EDGES_RIGHT ? s->op_dx : 0;
  ht += s->op_edges & RIVER_WINDOW_V1_EDGES_TOP ? -s->op_dy : 0;
  ht += s->op_edges & RIVER_WINDOW_V1_EDGES_BOTTOM ? s->op_dy : 0;
  w->box.w = wd > 1 ? wd : 1;
  w->box.h = ht > 1 ? ht : 1;
}

static void seat_removed(void *d, struct river_seat_v1 *o) {
  (void)o;
  ((SEAT *)d)->removed = 1;
}
static void seat_wl_seat(void *d, struct river_seat_v1 *o, uint32_t n) {
  (void)d, (void)o, (void)n;
}
static void seat_enter(void *d, struct river_seat_v1 *o,
                       struct river_window_v1 *w) {
  (void)o;
  ((SEAT *)d)->hovered = w ? river_window_v1_get_user_data(w) : NULL;
}
static void seat_leave(void *d, struct river_seat_v1 *o) {
  (void)o;
  ((SEAT *)d)->hovered = NULL;
}
static void seat_used(SEAT *s) { s->rwm->last = s; }
static void seat_interaction(void *d, struct river_seat_v1 *o,
                             struct river_window_v1 *w) {
  (void)o;
  ((SEAT *)d)->interacted = w ? river_window_v1_get_user_data(w) : NULL;
  seat_used(d);
}
static void seat_shell_interaction(void *d, struct river_seat_v1 *o,
                                   struct river_shell_surface_v1 *s) {
  (void)o, (void)s;
  seat_used(d);
}
static void seat_op_delta(void *d, struct river_seat_v1 *o, int32_t dx,
                          int32_t dy) {
  (void)o;
  SEAT *s = d;
  s->op_dx = dx;
  s->op_dy = dy;
}
static void seat_op_release(void *d, struct river_seat_v1 *o) {
  (void)o;
  ((SEAT *)d)->op_release = 1;
}
static void seat_pointer_position(void *d, struct river_seat_v1 *o, int32_t x,
                                  int32_t y) {
  (void)o;
  SEAT *s = d;
  s->px = x;
  s->py = y;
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

static void ls_seat_exclusive(void *d, struct river_layer_shell_seat_v1 *o) {
  (void)o;
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - layer focus: exclusive\n");
  ((SEAT *)d)->layer_focus = LAYER_EXCLUSIVE;
}
static void ls_seat_non_exclusive(void *d,
                                  struct river_layer_shell_seat_v1 *o) {
  (void)o;
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - layer focus: on demand\n");
  ((SEAT *)d)->layer_focus = LAYER_ON_DEMAND;
  /* river gives on-demand focus only for a click (Cursor.zig interact) */
  ((SEAT *)d)->layer_clicked = 1;
}
static void ls_seat_none(void *d, struct river_layer_shell_seat_v1 *o) {
  (void)o;
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - layer focus: none\n");
  SEAT *s = d;
  /* an on-demand surface (a popup, the launcher) went away with the
   * keyboard: river leaves it with nobody. After an exclusive one it's
   * the supervisor's flip back to on-demand, and the zone keeps it */
  s->layer_lost = s->layer_focus == LAYER_ON_DEMAND;
  s->layer_focus = 0;
}

static const struct river_layer_shell_seat_v1_listener LS_SEAT = {
    .focus_exclusive = ls_seat_exclusive,
    .focus_non_exclusive = ls_seat_non_exclusive,
    .focus_none = ls_seat_none,
};

static void seat_queue(SEAT *s, const CTUI_WM_RWM_KEY *k) {
  seat_used(s);
  if (s->pending_count < RWM_PENDING) {
    s->pending[s->pending_count++] = *k;
  }
}

static void bind_pressed(void *d, struct river_xkb_binding_v1 *o) {
  (void)o;
  BIND *b = d;
  if (b->key.tap) {
    b->armed = 1;
  } else {
    seat_queue(b->seat, &b->key);
  }
}
static void bind_released(void *d, struct river_xkb_binding_v1 *o) {
  (void)o;
  BIND *b = d;
  if (b->key.tap && b->armed) {
    seat_queue(b->seat, &b->key);
  }
  b->armed = 0;
}
static void bind_stop_repeat(void *d, struct river_xkb_binding_v1 *o) {
  (void)o;
  /* another key went down while this one was held: no tap */
  ((BIND *)d)->armed = 0;
}

static const struct river_xkb_binding_v1_listener BINDING = {
    .pressed = bind_pressed,
    .released = bind_released,
    .stop_repeat = bind_stop_repeat,
};

static void xseat_ate(void *d, struct river_xkb_bindings_seat_v1 *o) {
  (void)d, (void)o;
}
static void xseat_modifiers(void *d, struct river_xkb_bindings_seat_v1 *o,
                            uint32_t old, uint32_t now) {
  (void)o;
  SEAT *s = d;
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - modifiers %#x -> %#x\n", old, now);
  if (s->sw_count && !(now & s->sw_mods) && !s->sw_end) {
    s->sw_end = 1;
  }
}
static const struct river_xkb_bindings_seat_v1_listener XSEAT = {
    .ate_unbound_key = xseat_ate,
    .modifiers_update = xseat_modifiers,
};
static void pbind_pressed(void *d, struct river_pointer_binding_v1 *o) {
  SEAT *s = d;
  seat_used(s);
  /* a Super+drag is not a Super tap */
  for (int i = 0; i < s->bind_count; i++) {
    s->binds[i].armed = 0;
  }
  if (o == s->move_btn) {
    s->move_pressed = 1;
  } else if (o == s->sweep_btn) {
    s->sweep_pressed = 1;
  } else {
    s->resize_pressed = 1;
  }
}
static void pbind_released(void *d, struct river_pointer_binding_v1 *o) {
  (void)d, (void)o;
}

static const struct river_pointer_binding_v1_listener POINTER_BINDING = {
    .pressed = pbind_pressed,
    .released = pbind_released,
};

static void seat_unbind(SEAT *s) {
  for (int i = 0; i < s->bind_count; i++) {
    river_xkb_binding_v1_destroy(s->binds[i].obj);
  }
  free(s->binds);
  s->binds = NULL;
  s->bind_count = 0;
}

/* (re)creates s's key bindings from the rules (manage sequence) */
static void seat_bind(RWM *r, SEAT *s) {
  seat_unbind(s);
  if (!r->xkb || !r->rules.key_count) {
    return;
  }
  s->binds = calloc((size_t)r->rules.key_count, sizeof *s->binds);
  if (!s->binds) {
    return;
  }
  for (int i = 0; i < r->rules.key_count; i++) {
    BIND *b = &s->binds[s->bind_count++];
    b->seat = s;
    b->key = r->rules.keys[i];
    b->obj = river_xkb_bindings_v1_get_xkb_binding(r->xkb, s->obj,
                                                   b->key.keysym, b->key.mods);
    river_xkb_binding_v1_add_listener(b->obj, &BINDING, b);
    river_xkb_binding_v1_enable(b->obj);
  }
}

void ctui_wm_rwm_wm_seat(void *d, struct river_window_manager_v1 *m,
                         struct river_seat_v1 *obj) {
  (void)m;
  RWM *r = d;
  SEAT *s = calloc(1, sizeof *s);
  SEAT **grown = realloc(r->seats, (size_t)(r->seat_count + 1) * sizeof *grown);
  if (grown) { /* moved or not, the old block is gone */
    r->seats = grown;
  }
  if (!s || !grown) {
    free(s);
    return;
  }
  r->seats[r->seat_count++] = s;
  s->rwm = r;
  s->obj = obj;
  s->is_new = 1;
  river_seat_v1_add_listener(obj, &SEAT_LISTENER, s);
  if (r->ls) {
    s->ls = river_layer_shell_v1_get_seat(r->ls, obj);
    river_layer_shell_seat_v1_add_listener(s->ls, &LS_SEAT, s);
  }
}

void ctui_wm_rwm_seat_destroy(RWM *r, SEAT *s) {
  seat_unbind(s);
  if (s->sw_esc) {
    river_xkb_binding_v1_destroy(s->sw_esc);
  }
  free(s->sw);
  if (s->xkb_seat) {
    river_xkb_bindings_seat_v1_destroy(s->xkb_seat);
  }
  if (s->move_btn) {
    river_pointer_binding_v1_destroy(s->move_btn);
    river_pointer_binding_v1_destroy(s->resize_btn);
    river_pointer_binding_v1_destroy(s->sweep_btn);
  }
  ctui_wm_rwm_sweep_free(s->sweep);
  if (s->ls) {
    river_layer_shell_seat_v1_destroy(s->ls);
  }
  river_seat_v1_destroy(s->obj);
  int i = 0;
  while (r->seats[i] != s) {
    i++;
  }
  r->seats[i] = r->seats[--r->seat_count];
  if (r->last == s) {
    r->last = NULL;
  }
  free(s);
}

/* the seat the hub's focus is: the last one used, else the first */
SEAT *ctui_wm_rwm_seat_current(RWM *r) {
  return r->last ? r->last : r->seat_count ? r->seats[0] : NULL;
}

void ctui_wm_rwm_seat_focus(SEAT *s, WIN *w) {
  RWM *r = s->rwm;
  if (s->layer_focus == LAYER_EXCLUSIVE) {
    return;
  }
  if (w) {
    w->minimized = 0;
    ctui_wm_rwm_win_raise(r, w);
  }
  /* the keyboard in a zone: river says so for a click, but after the
   * supervisor's exclusive flip (ctui_wm_super_focus_zone) it says
   * focus_none while the zone keeps the keyboard -- the supervisor's word
   * for the terminal covers that */
  int away = s->layer_focus || r->term_focused;
  if (s->focused == w && !away) {
    return;
  }
  if (w) {
    w->focus_seq = ++r->focus_seq;
    r->term_focused = 0;
  }
  if (away) {
    /* back from a zone, maybe to the window the hub was last told of:
     * tell it again, that's how it knows the zone lost the keyboard */
    r->active[0] = '\0';
  }
  s->layer_focus = 0; /* focus_none follows */
  if (w) {
    river_seat_v1_focus_window(s->obj, w->obj);
  } else {
    river_seat_v1_clear_focus(s->obj);
  }
  s->focused = w;
  r->restack = 1; /* the border colors */
}

/* the top visible window, preferring out's */
static WIN *top_window(RWM *r, OUT *out) {
  for (int pass = 0; pass < 2; pass++) {
    for (int i = r->win_count - 1; i >= 0; i--) {
      WIN *w = r->wins[i];
      if (ctui_wm_rwm_win_visible(w) && !w->is_new &&
          (pass || !out || w->out == out)) {
        return w;
      }
    }
  }
  return NULL;
}

void ctui_wm_rwm_spawn(RWM *r, const char *cmd) {
  /* the WM runs in its state dir (for ctui.log); what it starts gets
   * $HOME, like everything the supervisor starts. Our SIGCHLD's SIG_IGN
   * (it reaps them) is undone before the exec. */
  CTUI_WM_SPAWN s = {.argv = (const char *[]){r->self_exe, "run", "--",
                                              "/bin/sh", "-c", cmd, NULL},
                     .cwd = "~",
                     .in = CTUI_WM_SPAWN_INHERIT,
                     .out = CTUI_WM_SPAWN_INHERIT,
                     .err = CTUI_WM_SPAWN_INHERIT,
                     .flags = CTUI_WM_SPAWN_SESSION};
  CTUI_WM_PROC p;
  if (ctui_wm_spawn(&s, &p) != 0) {
    s.argv = (const char *[]){"/bin/sh", "-c", cmd, NULL};
    ctui_wm_spawn(&s, &p);
  }
}

void ctui_wm_rwm_seat_manage(RWM *r, SEAT *s) {
  if (s->is_new || s->rebind) {
    s->is_new = s->rebind = 0;
    if (s->sw_count) {
      ctui_wm_rwm_switch_end(s, 0); /* its binding is going away */
    }
    seat_bind(r, s);
    if (!s->xkb_seat && r->xkb &&
        river_xkb_bindings_v1_get_version(r->xkb) >= 3) {
      s->xkb_seat = river_xkb_bindings_v1_get_seat(r->xkb, s->obj);
      river_xkb_bindings_seat_v1_add_listener(s->xkb_seat, &XSEAT, s);
    }
    if (!s->move_btn) {
      s->move_btn = river_seat_v1_get_pointer_binding(s->obj, BTN_LEFT,
                                                      CTUI_WM_RWM_SUPER);
      s->resize_btn = river_seat_v1_get_pointer_binding(s->obj, BTN_RIGHT,
                                                        CTUI_WM_RWM_SUPER);
      river_pointer_binding_v1_add_listener(s->move_btn, &POINTER_BINDING, s);
      river_pointer_binding_v1_add_listener(s->resize_btn, &POINTER_BINDING, s);
      s->sweep_btn = river_seat_v1_get_pointer_binding(s->obj, BTN_MIDDLE,
                                                       CTUI_WM_RWM_SUPER);
      river_pointer_binding_v1_add_listener(s->sweep_btn, &POINTER_BINDING, s);
      river_pointer_binding_v1_enable(s->move_btn);
      river_pointer_binding_v1_enable(s->resize_btn);
      river_pointer_binding_v1_enable(s->sweep_btn);
    }
    /* the config's, else the environment's; what the WM starts gets it
     * in its environment too */
    const char *theme =
        r->rules.cursor ? r->rules.cursor : getenv("XCURSOR_THEME");
    const char *env_size = getenv("XCURSOR_SIZE");
    int size = r->rules.cursor_size             ? r->rules.cursor_size
               : env_size && atoi(env_size) > 0 ? atoi(env_size)
                                                : 24;
    if (theme && *theme) {
      river_seat_v1_set_xcursor_theme(s->obj, theme, (uint32_t)size);
      if (r->rules.cursor || r->rules.cursor_size) {
        char num[16];
        snprintf(num, sizeof num, "%d", size);
        setenv("XCURSOR_THEME", theme, 1);
        setenv("XCURSOR_SIZE", num, 1);
      }
    }
  }
  if (s->interacted) {
    ctui_wm_rwm_seat_focus(s, s->interacted);
    s->interacted = NULL;
  }
  if (s->layer_lost && !s->layer_focus) {
    /* the keyboard back where it was: the terminal zone (the supervisor
     * gives it), else our window */
    if (r->term_focused) {
      ctui_wm_rwm_hub_send(r, "{\"cmd\":\"window\",\"action\":"
                              "\"activate\",\"id\":\"terminal\"}");
    } else if (s->focused && ctui_wm_rwm_win_visible(s->focused)) {
      river_seat_v1_focus_window(s->obj, s->focused->obj);
    }
  }
  s->layer_lost = 0;
  for (int i = 0; i < s->pending_count; i++) {
    ctui_wm_rwm_seat_action(s, &s->pending[i]);
  }
  s->pending_count = 0;
  if (s->sw_count && s->sw_dirty) {
    s->sw_dirty = 0;
    s->sw_sel = s->sw_sel < s->sw_count ? s->sw_sel : s->sw_count - 1;
    if (s->sw_count < 2) {
      s->sw_end = s->sw_end ? s->sw_end : 2;
    } else {
      ctui_wm_rwm_switch_send(r, s, "select");
    }
  }
  if (s->sw_end || (s->sw && !s->sw_count)) {
    ctui_wm_rwm_switch_end(s, s->sw_end == 1);
  }
  if (s->move_pressed) {
    ctui_wm_rwm_op_start(s, s->hovered, OP_MOVE, 0);
  }
  if (s->resize_pressed) {
    click_start(s, s->hovered);
  }
  if (s->sweep_pressed) {
    sweep_start(s);
  }
  s->move_pressed = s->resize_pressed = s->sweep_pressed = 0;
  op_manage(s);
  if (!s->layer_focus &&
      (!s->focused || !ctui_wm_rwm_win_visible(s->focused))) {
    ctui_wm_rwm_seat_focus(s,
                           top_window(r, ctui_wm_rwm_out_at(r, s->px, s->py)));
  }
  if (s->layer_clicked) {
    /* river sent that click before the keyboard, so a kitty zone saw it
     * unfocused and kept its split's old pane: the supervisor puts the
     * keyboard on the pane under the pointer */
    s->layer_clicked = 0;
    OUT *out = ctui_wm_rwm_out_at(r, s->px, s->py);
    if (out && s->layer_focus == LAYER_ON_DEMAND) {
      CTUI_BUF b = {0};
      ctui_buf_printf(&b, "{\"cmd\":\"zone-click\",\"output\":");
      ctui_json_quote(&b, out->name);
      ctui_buf_printf(&b, ",\"x\":%d,\"y\":%d}", s->px - out->box.x,
                      s->py - out->box.y);
      ctui_wm_rwm_hub_send(r, b.s);
      free(b.s);
    }
  }
}
