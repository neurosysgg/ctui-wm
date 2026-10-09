/* The river window manager: windows, their events and their policy */

#include "rwm_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- windows --- */

static void win_closed(void *d, struct river_window_v1 *o) {
  (void)o;
  WIN *w = d;
  w->closed = 1;
}
static void win_dimensions_hint(void *d, struct river_window_v1 *o,
                                int32_t min_w, int32_t min_h, int32_t max_w,
                                int32_t max_h) {
  (void)o;
  WIN *w = d;
  w->min_w = min_w, w->min_h = min_h, w->max_w = max_w, w->max_h = max_h;
}
static void win_dimensions(void *d, struct river_window_v1 *o, int32_t width,
                           int32_t height) {
  (void)o;
  WIN *w = d;
  w->w = width;
  w->h = height;
}
static void win_app_id(void *d, struct river_window_v1 *o, const char *s) {
  (void)o;
  WIN *w = d;
  ctui_wm_rwm_set_str(&w->app_id, s);
  w->dirty = 1;
}
static void win_title(void *d, struct river_window_v1 *o, const char *s) {
  (void)o;
  WIN *w = d;
  ctui_wm_rwm_set_str(&w->title, s);
  w->dirty = 1;
  if (w->frame) {
    river_window_manager_v1_manage_dirty(w->rwm->wm);
  }
}
static void win_parent(void *d, struct river_window_v1 *o,
                       struct river_window_v1 *parent) {
  (void)o;
  WIN *w = d;
  w->parent = parent ? river_window_v1_get_user_data(parent) : NULL;
}
static void win_decoration_hint(void *d, struct river_window_v1 *o,
                                uint32_t hint) {
  (void)o;
  WIN *w = d;
  /* X11 apps may change their Motif hints at any time */
  w->redecorate |= w->deco != hint && !w->is_new;
  w->deco = hint;
}
static void win_move_requested(void *d, struct river_window_v1 *o,
                               struct river_seat_v1 *seat) {
  (void)o;
  WIN *w = d;
  w->req_move = seat;
}
static void win_resize_requested(void *d, struct river_window_v1 *o,
                                 struct river_seat_v1 *seat, uint32_t edges) {
  (void)o;
  WIN *w = d;
  w->req_resize = seat;
  w->req_edges = edges;
}
static void win_menu_requested(void *d, struct river_window_v1 *o, int32_t x,
                               int32_t y) {
  (void)d, (void)o, (void)x, (void)y;
}
static void win_max(void *d, struct river_window_v1 *o) {
  (void)o;
  ((WIN *)d)->req_max = 1;
}
static void win_unmax(void *d, struct river_window_v1 *o) {
  (void)o;
  ((WIN *)d)->req_unmax = 1;
}
static void win_fs(void *d, struct river_window_v1 *o,
                   struct river_output_v1 *out) {
  (void)o;
  WIN *w = d;
  w->req_fs = 1;
  w->req_exit_fs = 0;
  w->req_fs_out = out ? river_output_v1_get_user_data(out) : NULL;
}
static void win_exit_fs(void *d, struct river_window_v1 *o) {
  (void)o;
  WIN *w = d;
  w->req_exit_fs = 1;
  w->req_fs = 0;
}
static void win_min(void *d, struct river_window_v1 *o) {
  (void)o;
  ((WIN *)d)->req_min = 1;
}
static void win_pid(void *d, struct river_window_v1 *o, int32_t pid) {
  (void)o;
  WIN *w = d;
  w->pid = pid;
  w->dirty = 1;
}
static void win_presentation_hint(void *d, struct river_window_v1 *o,
                                  uint32_t hint) {
  (void)d, (void)o, (void)hint;
}
static void win_identifier(void *d, struct river_window_v1 *o, const char *s) {
  (void)o;
  WIN *w = d;
  ctui_wm_rwm_set_str(&w->ident, s);
  w->dirty = 1;
}
static void win_capture(void *d, struct river_window_v1 *o, uint32_t n) {
  (void)d, (void)o, (void)n;
}

static const struct river_window_v1_listener WINDOW = {
    .closed = win_closed,
    .dimensions_hint = win_dimensions_hint,
    .dimensions = win_dimensions,
    .app_id = win_app_id,
    .title = win_title,
    .parent = win_parent,
    .decoration_hint = win_decoration_hint,
    .pointer_move_requested = win_move_requested,
    .pointer_resize_requested = win_resize_requested,
    .show_window_menu_requested = win_menu_requested,
    .maximize_requested = win_max,
    .unmaximize_requested = win_unmax,
    .fullscreen_requested = win_fs,
    .exit_fullscreen_requested = win_exit_fs,
    .minimize_requested = win_min,
    .unreliable_pid = win_pid,
    .presentation_hint = win_presentation_hint,
    .identifier = win_identifier,
    .capture_sessions = win_capture,
};

void ctui_wm_rwm_wm_window(void *d, struct river_window_manager_v1 *m,
                           struct river_window_v1 *obj) {
  (void)m;
  RWM *r = d;
  WIN *w = calloc(1, sizeof *w);
  WIN **grown = realloc(r->wins, (size_t)(r->win_count + 1) * sizeof *grown);
  if (grown) { /* moved or not, the old block is gone */
    r->wins = grown;
  }
  if (!w || !grown) {
    free(w);
    return;
  }
  r->wins[r->win_count++] = w;
  w->rwm = r;
  w->obj = obj;
  w->node = river_window_v1_get_node(obj);
  w->is_new = w->shown = 1;
  w->border = -1;
  river_window_v1_add_listener(obj, &WINDOW, w);
  r->restack = 1;
}

static int win_index(RWM *r, WIN *w) {
  for (int i = 0; i < r->win_count; i++) {
    if (r->wins[i] == w) {
      return i;
    }
  }
  return -1;
}

void ctui_wm_rwm_win_raise(RWM *r, WIN *w) {
  int i = win_index(r, w);
  if (i < 0 || i == r->win_count - 1) {
    return;
  }
  memmove(&r->wins[i], &r->wins[i + 1],
          (size_t)(r->win_count - 1 - i) * sizeof *r->wins);
  r->wins[r->win_count - 1] = w;
  r->restack = 1;
}

void ctui_wm_rwm_win_lower(RWM *r, WIN *w) {
  int i = win_index(r, w);
  if (i <= 0) {
    return;
  }
  memmove(&r->wins[1], &r->wins[0], (size_t)i * sizeof *r->wins);
  r->wins[0] = w;
  r->restack = 1;
}

/* minimized, or a dialog of a minimized window (they go with it) */
int ctui_wm_rwm_win_minimized(const WIN *w) {
  for (int depth = 0; w && depth < 32; w = w->parent, depth++) {
    if (w->minimized) {
      return 1;
    }
  }
  return 0;
}

int ctui_wm_rwm_win_visible(const WIN *w) {
  return !w->closed && !ctui_wm_rwm_win_minimized(w);
}

void ctui_wm_rwm_win_destroy(RWM *r, WIN *w) {
  for (int i = 0; i < r->win_count; i++) {
    if (r->wins[i]->parent == w) {
      r->wins[i]->parent = w->parent;
    }
  }
  for (int i = 0; i < r->seat_count; i++) {
    SEAT *s = r->seats[i];
    if (s->focused == w) {
      s->focused = NULL;
    }
    if (s->hovered == w) {
      s->hovered = NULL;
    }
    if (s->interacted == w) {
      s->interacted = NULL;
    }
    if (s->op_win == w) {
      river_seat_v1_op_end(s->obj);
      s->op = OP_NONE;
      s->op_win = NULL;
    }
    for (int k = 0; k < s->sw_count; k++) {
      if (s->sw[k] == w) {
        memmove(&s->sw[k], &s->sw[k + 1],
                (size_t)(s->sw_count - 1 - k) * sizeof *s->sw);
        s->sw_count--;
        s->sw_sel -= s->sw_sel > k;
        s->sw_dirty = 1;
        break;
      }
    }
  }
  ctui_wm_rwm_hub_removed(r, w);
  ctui_wm_rwm_frame_free(w->frame); /* before its window */
  int i = win_index(r, w);
  memmove(&r->wins[i], &r->wins[i + 1],
          (size_t)(r->win_count - 1 - i) * sizeof *r->wins);
  r->win_count--;
  river_node_v1_destroy(w->node);
  river_window_v1_destroy(w->obj);
  free(w->app_id);
  free(w->title);
  free(w->icon);
  free(w->ident);
  free(w);
}

/* w has a frame drawn around it: a title bar over its border */
int ctui_wm_rwm_win_framed(RWM *r, WIN *w) {
  return r->frames && r->rules.frames && w->ssd && w->mode != MODE_FULLSCREEN;
}

/* how far a window's frame reaches past its content: above, and on the
 * other three sides */
void ctui_wm_rwm_win_extents(RWM *r, WIN *w, int *top, int *side) {
  *top = *side = 0;
  if (ctui_wm_rwm_win_framed(r, w)) {
    *side = ctui_wm_rwm_frame_border(r);
    *top = *side + ctui_wm_rwm_frames_title_h(r->frames);
  }
}

/* a frame's width round its window: the border, and in a look the
 * bevel outside it (95's 2 + the user's 2 = NT's 4) */
int ctui_wm_rwm_frame_border(RWM *r) {
  return r->rules.border +
         (r->rules.frames == CTUI_WM_RWM_FRAMES_LOOK ? r->rules.look.bevel : 0);
}

/* the box a tiled window's content fills (its frame around it) */
CTUI_WM_RWM_BOX ctui_wm_rwm_tile_box(RWM *r, WIN *w) {
  CTUI_WM_RWM_BOX area = ctui_wm_rwm_out_area(r, w->out);
  if (w->zone[0]) {
    ctui_wm_rwm_zone_box(r->cfg, w->out->name, w->zone, w->out->box, &area);
  }
  CTUI_WM_RWM_BOX b = ctui_wm_rwm_inset(area, r->rules.padding);
  int top, side;
  ctui_wm_rwm_win_extents(r, w, &top, &side);
  b.x += side, b.y += top;
  b.w = b.w - 2 * side > 1 ? b.w - 2 * side : 1;
  b.h = b.h - top - side > 1 ? b.h - top - side : 1;
  return b;
}

void ctui_wm_rwm_win_float(RWM *r, WIN *w) {
  if (w->mode == MODE_TILE) {
    river_window_v1_set_tiled(w->obj, RIVER_WINDOW_V1_EDGES_NONE);
    river_window_v1_inform_unmaximized(w->obj);
  }
  w->mode = MODE_FLOAT;
  if (w->box.w <= 0) {
    CTUI_WM_RWM_BOX area = ctui_wm_rwm_out_area(r, w->out);
    ctui_wm_rwm_float_size(area, w->min_w, w->min_h, w->max_w, w->max_h,
                           &w->box.w, &w->box.h);
    w->center = 1;
  }
}

void ctui_wm_rwm_win_tile(WIN *w, const char *zone) {
  w->mode = MODE_TILE;
  snprintf(w->zone, sizeof w->zone, "%s", zone ? zone : "");
  river_window_v1_set_tiled(
      w->obj, RIVER_WINDOW_V1_EDGES_TOP | RIVER_WINDOW_V1_EDGES_BOTTOM |
                  RIVER_WINDOW_V1_EDGES_LEFT | RIVER_WINDOW_V1_EDGES_RIGHT);
  river_window_v1_inform_maximized(w->obj);
}

void ctui_wm_rwm_win_fullscreen(WIN *w, OUT *out) {
  if (w->mode != MODE_FULLSCREEN) {
    w->before_fs = w->mode;
  }
  w->mode = MODE_FULLSCREEN;
  if (out) {
    w->out = out;
  }
  river_window_v1_fullscreen(w->obj, w->out->obj);
  river_window_v1_inform_fullscreen(w->obj);
  w->fs_sent = 1;
}

void ctui_wm_rwm_win_exit_fullscreen(RWM *r, WIN *w) {
  if (w->mode != MODE_FULLSCREEN) {
    return;
  }
  river_window_v1_exit_fullscreen(w->obj);
  river_window_v1_inform_not_fullscreen(w->obj);
  w->fs_sent = 0;
  w->mode = w->before_fs;
  /* the manage that follows proposes its size again, and the render its
   * position: exit_fullscreen leaves both undefined */
  w->proposed_w = w->proposed_h = -1;
  w->placed_x = w->placed_y = -1000000;
  (void)r;
}

/* sizes w for its mode (manage sequence) */
void ctui_wm_rwm_win_propose(RWM *r, WIN *w) {
  int pw, ph;
  if (w->mode == MODE_FULLSCREEN) {
    return;
  }
  if (w->mode == MODE_TILE) {
    CTUI_WM_RWM_BOX b = ctui_wm_rwm_tile_box(r, w);
    pw = b.w, ph = b.h;
  } else {
    pw = w->box.w, ph = w->box.h;
  }
  if (pw != w->proposed_w || ph != w->proposed_h) {
    river_window_v1_propose_dimensions(w->obj, pw, ph);
    w->proposed_w = pw, w->proposed_h = ph;
  }
}

OUT *ctui_wm_rwm_next_output(RWM *r, OUT *o) {
  int i = 0;
  while (i < r->out_count && r->outs[i] != o) {
    i++;
  }
  for (int k = 1; k <= r->out_count; k++) {
    OUT *n = r->outs[(i + k) % r->out_count];
    if (!n->removed) {
      return n;
    }
  }
  return o;
}

OUT *ctui_wm_rwm_output_toward(RWM *r, OUT *o, int dx, int dy) {
  CTUI_WM_RWM_BOX boxes[r->out_count ? r->out_count : 1];
  OUT *outs[r->out_count ? r->out_count : 1];
  int n = 0, from = -1;
  for (int i = 0; i < r->out_count; i++) {
    if (!r->outs[i]->removed) {
      from = r->outs[i] == o ? n : from;
      outs[n] = r->outs[i];
      boxes[n++] = r->outs[i]->box;
    }
  }
  int to = from < 0 ? -1 : ctui_wm_rwm_box_toward(boxes, n, from, dx, dy);
  return to < 0 ? NULL : outs[to];
}

void ctui_wm_rwm_win_to_output(RWM *r, WIN *w, OUT *out) {
  if (!out || out == w->out) {
    return;
  }
  CTUI_WM_RWM_BOX from = ctui_wm_rwm_out_area(r, w->out),
                  to = ctui_wm_rwm_out_area(r, out);
  w->out = out;
  w->dirty = 1;
  if (w->mode == MODE_FLOAT) {
    w->box.x = to.x + (w->box.x - from.x);
    w->box.y = to.y + (w->box.y - from.y);
    if (w->box.x + w->box.w > to.x + to.w ||
        w->box.y + w->box.h > to.y + to.h) {
      w->center = 1;
    }
  } else if (w->mode == MODE_FULLSCREEN) {
    river_window_v1_fullscreen(w->obj, out->obj);
  }
}

/* CSD or our frame: the window's hint (an X11 window without Motif hints
 * prefers SSD), unless a rule's "frame" says. On a window drawing its own
 * decorations, ours go around them (river lets the WM decorate any
 * window). */
void ctui_wm_rwm_win_decorate(RWM *r, WIN *w, int first) {
  int ssd = w->deco == RIVER_WINDOW_V1_DECORATION_HINT_PREFERS_SSD ||
            w->deco == RIVER_WINDOW_V1_DECORATION_HINT_NO_PREFERENCE;
  CTUI_WM_RWM_RULE rule;
  ctui_wm_rwm_rule_match(&r->rules, w->app_id, &rule);
  if (rule.frame >= 0) {
    ssd = rule.frame;
  }
  if (!first && ssd == w->ssd) {
    return;
  }
  w->ssd = ssd;
  if (ssd) {
    river_window_v1_use_ssd(w->obj);
  } else {
    river_window_v1_use_csd(w->obj);
  }
}

/* the first time a window takes part in a manage: where it goes */
void ctui_wm_rwm_win_first_manage(RWM *r, WIN *w, SEAT *seat) {
  w->is_new = 0;
  w->out = ctui_wm_rwm_out_at(r, seat ? seat->px : 0, seat ? seat->py : 0);
  if (w->parent && w->parent->out) {
    w->out = w->parent->out;
  }
  river_window_v1_set_capabilities(w->obj,
                                   RIVER_WINDOW_V1_CAPABILITIES_MAXIMIZE |
                                       RIVER_WINDOW_V1_CAPABILITIES_FULLSCREEN |
                                       RIVER_WINDOW_V1_CAPABILITIES_MINIMIZE);
  CTUI_WM_RWM_RULE rule;
  ctui_wm_rwm_rule_match(&r->rules, w->app_id, &rule);
  ctui_wm_rwm_win_decorate(r, w, 1);
  for (int i = 0; rule.output && !w->parent && i < r->out_count; i++) {
    if (!r->outs[i]->removed && strcmp(r->outs[i]->name, rule.output) == 0) {
      w->out = r->outs[i];
    }
  }
  int fixed = w->max_w > 0 && w->max_h > 0 && w->min_w == w->max_w &&
              w->min_h == w->max_h;
  w->proposed_w = w->proposed_h = -1;
  w->placed_x = w->placed_y = -1000000;
  if (!w->parent && r->sweep_until && ctui_wm_rwm_now_ms() < r->sweep_until) {
    /* the swept box's window: the frame fills the box */
    r->sweep_until = 0;
    int top, side;
    w->mode = MODE_FLOAT;
    ctui_wm_rwm_win_extents(r, w, &top, &side);
    CTUI_WM_RWM_BOX b = r->sweep_box;
    w->box = (CTUI_WM_RWM_BOX){b.x + side, b.y + top,
                               b.w - 2 * side > 1 ? b.w - 2 * side : 1,
                               b.h - top - side > 1 ? b.h - top - side : 1};
    w->center = 0;
    w->out = ctui_wm_rwm_out_at(r, b.x + b.w / 2, b.y + b.h / 2);
  } else if (w->parent || fixed) {
    /* its own size, centered once river says what that is */
    w->mode = MODE_FLOAT;
    w->center = 1;
    w->box.w = w->box.h = 0;
    river_window_v1_propose_dimensions(w->obj, 0, 0);
    w->proposed_w = w->proposed_h = 0;
  } else if (rule.floating == 1) {
    w->mode = MODE_FLOAT;
    w->box.w = w->box.h = 0;
    ctui_wm_rwm_win_float(r, w); /* two thirds of its area, centered */
  } else {
    ctui_wm_rwm_win_tile(w, rule.zone);
  }
  w->dirty = 1;
  const CTUI_WM_RWM_MEM *was = ctui_wm_rwm_mem_find(&r->memory, w->ident);
  if (was) {
    w->restore = *was;
    w->restoring = 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:RIVER] - window %s (%s) on %s: %s\n",
            w->ident ? w->ident : "?", w->app_id ? w->app_id : "",
            w->out ? w->out->name : "-",
            w->mode == MODE_TILE ? "tiled" : "floating");
}

/* puts an inherited window back where the WM before this one had it, once
 * its output is known by name; one that's gone leaves it where it is */
void ctui_wm_rwm_win_restore(RWM *r, WIN *w) {
  const CTUI_WM_RWM_MEM *e = &w->restore;
  OUT *out = NULL;
  int unnamed = 0;
  for (int i = 0; i < r->out_count; i++) {
    OUT *o = r->outs[i];
    if (o->removed) {
      continue;
    }
    unnamed |= !o->name[0];
    if (strcmp(o->name, e->output) == 0) {
      out = o;
    }
  }
  if (!out && unnamed) {
    return; /* a wl_output name still on its way */
  }
  w->restoring = 0;
  if (!w->parent && e->parent[0]) {
    w->parent = ctui_wm_rwm_win_by_id(r, e->parent);
    r->restack = 1;
  }
  if (!out) {
    return;
  }
  w->out = out;
  w->dirty = 1;
  MODE mode = e->mode == MODE_FULLSCREEN ? e->before_fs : e->mode;
  if (mode == MODE_FLOAT) {
    w->box = (CTUI_WM_RWM_BOX){out->box.x + e->box.x, out->box.y + e->box.y,
                               e->box.w, e->box.h};
    w->center = 0;
    ctui_wm_rwm_win_float(r, w);
  } else {
    ctui_wm_rwm_win_tile(w, e->zone);
  }
  if (e->mode == MODE_FULLSCREEN) {
    ctui_wm_rwm_win_fullscreen(w, out);
  }
  ctui_logf(E_INF, "[CTUI_WM:RIVER] - window %s back on %s\n", w->ident,
            out->name);
}

/* what the window asked for since the last manage */
void ctui_wm_rwm_win_requests(RWM *r, WIN *w) {
  if (w->req_fs) {
    ctui_wm_rwm_win_fullscreen(w, w->req_fs_out);
  }
  if (w->req_exit_fs) {
    ctui_wm_rwm_win_exit_fullscreen(r, w);
  }
  if (w->req_max && w->mode == MODE_FLOAT) {
    ctui_wm_rwm_win_tile(w, NULL);
  }
  if (w->req_unmax && w->mode == MODE_TILE) {
    ctui_wm_rwm_win_float(r, w);
  }
  if (w->req_min && !w->minimized) {
    w->minimized = 1;
    w->dirty = 1;
  }
  w->req_fs = w->req_exit_fs = w->req_max = w->req_unmax = w->req_min = 0;
}
