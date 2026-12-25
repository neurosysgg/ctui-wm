/* The river window manager: windows, their events and their policy */

#include "rwm_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- windows --- */

static void win_closed(void *ctx, struct river_window_v1 *river_window) {
  (void)river_window;
  WIN *win = ctx;

  win->closed = 1;
}
static void win_dimensions_hint(void *ctx, struct river_window_v1 *river_window,
                                int32_t min_w, int32_t min_h, int32_t max_w,
                                int32_t max_h) {
  (void)river_window;
  WIN *win = ctx;

  win->min_w = min_w;
  win->min_h = min_h;
  win->max_w = max_w;
  win->max_h = max_h;
}
static void win_dimensions(void *ctx, struct river_window_v1 *river_window,
                           int32_t width, int32_t height) {
  (void)river_window;
  WIN *win = ctx;

  win->w = width;
  win->h = height;
}
static void win_app_id(void *ctx, struct river_window_v1 *river_window,
                       const char *text) {
  (void)river_window;
  WIN *win = ctx;

  ctui_wm_rwm_set_str(&win->app_id, text);
  win->dirty = 1;
}
static void win_title(void *ctx, struct river_window_v1 *river_window,
                      const char *text) {
  (void)river_window;
  WIN *win = ctx;

  ctui_wm_rwm_set_str(&win->title, text);
  win->dirty = 1;

  if (win->frame) {
    river_window_manager_v1_manage_dirty(win->rwm->wm);
  }
}
static void win_parent(void *ctx, struct river_window_v1 *river_window,
                       struct river_window_v1 *parent) {
  (void)river_window;
  WIN *win = ctx;

  win->parent = parent ? river_window_v1_get_user_data(parent) : NULL;
}
static void win_decoration_hint(void *ctx, struct river_window_v1 *river_window,
                                uint32_t hint) {
  (void)river_window;
  WIN *win = ctx;

  /* X11 apps may change their Motif hints at any time */
  win->redecorate |= win->deco != hint && !win->is_new;
  win->deco = hint;
}
static void win_move_requested(void *ctx, struct river_window_v1 *river_window,
                               struct river_seat_v1 *seat) {
  (void)river_window;
  WIN *win = ctx;

  win->req_move = seat;
}
static void win_resize_requested(void *ctx,
                                 struct river_window_v1 *river_window,
                                 struct river_seat_v1 *seat, uint32_t edges) {
  (void)river_window;
  WIN *win = ctx;

  win->req_resize = seat;
  win->req_edges = edges;
}
static void win_menu_requested(void *ctx, struct river_window_v1 *river_window,
                               int32_t x, int32_t y) {
  (void)ctx, (void)river_window, (void)x, (void)y;
}
static void win_max(void *ctx, struct river_window_v1 *river_window) {
  (void)river_window;
  ((WIN *)ctx)->req_max = 1;
}
static void win_unmax(void *ctx, struct river_window_v1 *river_window) {
  (void)river_window;
  ((WIN *)ctx)->req_unmax = 1;
}
static void win_fs(void *ctx, struct river_window_v1 *river_window,
                   struct river_output_v1 *out) {
  (void)river_window;
  WIN *win = ctx;

  win->req_fs = 1;
  win->req_exit_fs = 0;
  win->req_fs_out = out ? river_output_v1_get_user_data(out) : NULL;
}
static void win_exit_fs(void *ctx, struct river_window_v1 *river_window) {
  (void)river_window;
  WIN *win = ctx;

  win->req_exit_fs = 1;
  win->req_fs = 0;
}
static void win_min(void *ctx, struct river_window_v1 *river_window) {
  (void)river_window;
  ((WIN *)ctx)->req_min = 1;
}
static void win_pid(void *ctx, struct river_window_v1 *river_window,
                    int32_t pid) {
  (void)river_window;
  WIN *win = ctx;

  win->pid = pid;
  win->dirty = 1;
}
static void win_presentation_hint(void *ctx,
                                  struct river_window_v1 *river_window,
                                  uint32_t hint) {
  (void)ctx, (void)river_window, (void)hint;
}
static void win_identifier(void *ctx, struct river_window_v1 *river_window,
                           const char *text) {
  (void)river_window;
  WIN *win = ctx;

  ctui_wm_rwm_set_str(&win->ident, text);
  win->dirty = 1;
}
static void win_capture(void *ctx, struct river_window_v1 *river_window,
                        uint32_t count) {
  (void)ctx, (void)river_window, (void)count;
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

void ctui_wm_rwm_wm_window(void *ctx, struct river_window_manager_v1 *manager,
                           struct river_window_v1 *obj) {
  (void)manager;
  RWM *rwm = ctx;
  WIN *win = calloc(1, sizeof *win);
  WIN **grown =
      realloc(rwm->wins, (size_t)(rwm->win_count + 1) * sizeof *grown);

  if (grown) {
    /* moved or not, the old block is gone */
    rwm->wins = grown;
  }

  if (!win || !grown) {
    free(win);
    return;
  }

  rwm->wins[rwm->win_count++] = win;
  win->rwm = rwm;
  win->obj = obj;
  win->node = river_window_v1_get_node(obj);
  win->is_new = win->shown = 1;
  win->border = -1;
  river_window_v1_add_listener(obj, &WINDOW, win);
  rwm->restack = 1;
}

static int win_index(RWM *rwm, WIN *win) {
  for (int i = 0; i < rwm->win_count; i++) {
    if (rwm->wins[i] == win) {
      return i;
    }
  }

  return -1;
}

void ctui_wm_rwm_win_raise(RWM *rwm, WIN *win) {
  int i = win_index(rwm, win);
  if (i < 0 || i == rwm->win_count - 1) {
    return;
  }

  memmove(&rwm->wins[i], &rwm->wins[i + 1],
          (size_t)(rwm->win_count - 1 - i) * sizeof *rwm->wins);
  rwm->wins[rwm->win_count - 1] = win;
  rwm->restack = 1;
}

void ctui_wm_rwm_win_lower(RWM *rwm, WIN *win) {
  int i = win_index(rwm, win);
  if (i <= 0) {
    return;
  }

  memmove(&rwm->wins[1], &rwm->wins[0], (size_t)i * sizeof *rwm->wins);
  rwm->wins[0] = win;
  rwm->restack = 1;
}

/* minimized, or a dialog of a minimized window (they go with it) */
int ctui_wm_rwm_win_minimized(const WIN *win) {
  for (int depth = 0; win && depth < 32; win = win->parent, depth++) {
    if (win->minimized) {
      return 1;
    }
  }

  return 0;
}

int ctui_wm_rwm_win_visible(const WIN *win) {
  return !win->closed && !ctui_wm_rwm_win_minimized(win);
}

void ctui_wm_rwm_win_destroy(RWM *rwm, WIN *win) {
  for (int i = 0; i < rwm->win_count; i++) {
    if (rwm->wins[i]->parent == win) {
      rwm->wins[i]->parent = win->parent;
    }
  }

  for (int i = 0; i < rwm->seat_count; i++) {
    SEAT *seat = rwm->seats[i];
    if (seat->focused == win) {
      seat->focused = NULL;
    }

    if (seat->hovered == win) {
      seat->hovered = NULL;
    }

    if (seat->interacted == win) {
      seat->interacted = NULL;
    }

    if (seat->op_win == win) {
      river_seat_v1_op_end(seat->obj);
      seat->op = OP_NONE;
      seat->op_win = NULL;
    }

    for (int k = 0; k < seat->sw_count; k++) {
      if (seat->sw[k] == win) {
        memmove(&seat->sw[k], &seat->sw[k + 1],
                (size_t)(seat->sw_count - 1 - k) * sizeof *seat->sw);
        seat->sw_count--;
        seat->sw_sel -= seat->sw_sel > k;
        seat->sw_dirty = 1;
        break;
      }
    }
  }

  ctui_wm_rwm_hub_removed(rwm, win);
  ctui_wm_rwm_frame_free(win->frame); /* before its window */
  int i = win_index(rwm, win);

  memmove(&rwm->wins[i], &rwm->wins[i + 1],
          (size_t)(rwm->win_count - 1 - i) * sizeof *rwm->wins);
  rwm->win_count--;
  river_node_v1_destroy(win->node);
  river_window_v1_destroy(win->obj);
  free(win->app_id);
  free(win->title);
  free(win->icon);
  free(win->ident);
  free(win);
}

/* `win` has a frame drawn around it: a title bar over its border */
int ctui_wm_rwm_win_framed(RWM *rwm, WIN *win) {
  return rwm->frames && rwm->rules.frames && win->ssd &&
         win->mode != MODE_FULLSCREEN;
}

/* how far a window's frame reaches past its content: above, and on the
 * other three sides */
void ctui_wm_rwm_win_extents(RWM *rwm, WIN *win, int *top, int *side) {
  *top = *side = 0;
  if (ctui_wm_rwm_win_framed(rwm, win)) {
    *side = ctui_wm_rwm_frame_border(rwm);
    *top = *side + ctui_wm_rwm_frames_title_h(rwm->frames);
  }
}

/* a frame's width round its window: the border, and in a look the
 * bevel outside it (95's 2 + the user's 2 = NT's 4) */
int ctui_wm_rwm_frame_border(RWM *rwm) {
  return rwm->rules.border + (rwm->rules.frames == CTUI_WM_RWM_FRAMES_LOOK
                                  ? rwm->rules.look.bevel
                                  : 0);
}

/* the box a tiled window's content fills (its frame around it) */
CTUI_WM_RWM_BOX ctui_wm_rwm_tile_box(RWM *rwm, WIN *win) {
  CTUI_WM_RWM_BOX area = ctui_wm_rwm_out_area(rwm, win->out);
  if (win->zone[0]) {
    ctui_wm_rwm_zone_box(rwm->cfg, win->out->name, win->zone, win->out->box,
                         &area);
  }

  CTUI_WM_RWM_BOX rwm_box = ctui_wm_rwm_inset(area, rwm->rules.padding);
  int top;
  int side;
  ctui_wm_rwm_win_extents(rwm, win, &top, &side);
  rwm_box.x += side;
  rwm_box.y += top;
  rwm_box.w = rwm_box.w - 2 * side > 1 ? rwm_box.w - 2 * side : 1;
  rwm_box.h = rwm_box.h - top - side > 1 ? rwm_box.h - top - side : 1;

  return rwm_box;
}

void ctui_wm_rwm_win_float(RWM *rwm, WIN *win) {
  if (win->mode == MODE_TILE) {
    river_window_v1_set_tiled(win->obj, RIVER_WINDOW_V1_EDGES_NONE);
    river_window_v1_inform_unmaximized(win->obj);
  }

  win->mode = MODE_FLOAT;
  if (win->box.w <= 0) {
    CTUI_WM_RWM_BOX area = ctui_wm_rwm_out_area(rwm, win->out);
    ctui_wm_rwm_float_size(area, win->min_w, win->min_h, win->max_w, win->max_h,
                           &win->box.w, &win->box.h);
    win->center = 1;
  }
}

void ctui_wm_rwm_win_tile(WIN *win, const char *zone) {
  win->mode = MODE_TILE;
  snprintf(win->zone, sizeof win->zone, "%s", zone ? zone : "");
  river_window_v1_set_tiled(
      win->obj, RIVER_WINDOW_V1_EDGES_TOP | RIVER_WINDOW_V1_EDGES_BOTTOM |
                    RIVER_WINDOW_V1_EDGES_LEFT | RIVER_WINDOW_V1_EDGES_RIGHT);
  river_window_v1_inform_maximized(win->obj);
}

void ctui_wm_rwm_win_fullscreen(WIN *win, OUT *out) {
  if (win->mode != MODE_FULLSCREEN) {
    win->before_fs = win->mode;
  }

  win->mode = MODE_FULLSCREEN;
  if (out) {
    win->out = out;
  }

  river_window_v1_fullscreen(win->obj, win->out->obj);
  river_window_v1_inform_fullscreen(win->obj);
  win->fs_sent = 1;
}

void ctui_wm_rwm_win_exit_fullscreen(RWM *rwm, WIN *win) {
  if (win->mode != MODE_FULLSCREEN) {
    return;
  }

  river_window_v1_exit_fullscreen(win->obj);
  river_window_v1_inform_not_fullscreen(win->obj);
  win->fs_sent = 0;
  win->mode = win->before_fs;
  /* the manage that follows proposes its size again, and the render its
   * position: exit_fullscreen leaves both undefined */
  win->proposed_w = win->proposed_h = -1;
  win->placed_x = win->placed_y = -1000000;
  (void)rwm;
}

/* sizes `win` for its mode (manage sequence) */
void ctui_wm_rwm_win_propose(RWM *rwm, WIN *win) {
  int propose_w;
  int propose_h;

  if (win->mode == MODE_FULLSCREEN) {
    return;
  }

  if (win->mode == MODE_TILE) {
    CTUI_WM_RWM_BOX rwm_box = ctui_wm_rwm_tile_box(rwm, win);
    propose_w = rwm_box.w;
    propose_h = rwm_box.h;
  }

  else {
    propose_w = win->box.w;
    propose_h = win->box.h;
  }

  if (propose_w != win->proposed_w || propose_h != win->proposed_h) {
    river_window_v1_propose_dimensions(win->obj, propose_w, propose_h);
    win->proposed_w = propose_w;
    win->proposed_h = propose_h;
  }
}

OUT *ctui_wm_rwm_next_output(RWM *rwm, OUT *out) {
  int i = 0;
  while (i < rwm->out_count && rwm->outs[i] != out) {
    i++;
  }

  for (int k = 1; k <= rwm->out_count; k++) {
    OUT *next_out = rwm->outs[(i + k) % rwm->out_count];
    if (!next_out->removed) {
      return next_out;
    }
  }

  return out;
}

OUT *ctui_wm_rwm_output_toward(RWM *rwm, OUT *out, int dx, int dy) {
  CTUI_WM_RWM_BOX boxes[rwm->out_count ? rwm->out_count : 1];
  OUT *outs[rwm->out_count ? rwm->out_count : 1];
  int count = 0;
  int from = -1;

  for (int i = 0; i < rwm->out_count; i++) {
    if (!rwm->outs[i]->removed) {
      from = rwm->outs[i] == out ? count : from;
      outs[count] = rwm->outs[i];
      boxes[count++] = rwm->outs[i]->box;
    }
  }

  int to = from < 0 ? -1 : ctui_wm_rwm_box_toward(boxes, count, from, dx, dy);
  return to < 0 ? NULL : outs[to];
}

void ctui_wm_rwm_win_to_output(RWM *rwm, WIN *win, OUT *out) {
  if (!out || out == win->out) {
    return;
  }

  CTUI_WM_RWM_BOX from = ctui_wm_rwm_out_area(rwm, win->out);
  CTUI_WM_RWM_BOX to = ctui_wm_rwm_out_area(rwm, out);

  win->out = out;
  win->dirty = 1;

  if (win->mode == MODE_FLOAT) {
    win->box.x = to.x + (win->box.x - from.x);
    win->box.y = to.y + (win->box.y - from.y);

    if (win->box.x + win->box.w > to.x + to.w ||
        win->box.y + win->box.h > to.y + to.h) {
      win->center = 1;
    }
  }

  else if (win->mode == MODE_FULLSCREEN) {
    river_window_v1_fullscreen(win->obj, out->obj);
  }
}

/* CSD or our frame: the window's hint (an X11 window without Motif hints
 * prefers SSD), unless a rule's "frame" says. On a window drawing its own
 * decorations, ours go around them (river lets the WM decorate any
 * window). */
void ctui_wm_rwm_win_decorate(RWM *rwm, WIN *win, int first) {
  int ssd = win->deco == RIVER_WINDOW_V1_DECORATION_HINT_PREFERS_SSD ||
            win->deco == RIVER_WINDOW_V1_DECORATION_HINT_NO_PREFERENCE;
  CTUI_WM_RWM_RULE rule;
  ctui_wm_rwm_rule_match(&rwm->rules, win->app_id, &rule);

  if (rule.frame >= 0) {
    ssd = rule.frame;
  }

  if (!first && ssd == win->ssd) {
    return;
  }

  win->ssd = ssd;
  if (ssd) {
    river_window_v1_use_ssd(win->obj);
  }

  else {
    river_window_v1_use_csd(win->obj);
  }
}

/* the first time a window takes part in a manage: where it goes */
void ctui_wm_rwm_win_first_manage(RWM *rwm, WIN *win, SEAT *seat) {
  win->is_new = 0;
  win->out = ctui_wm_rwm_out_at(rwm, seat ? seat->px : 0, seat ? seat->py : 0);

  if (win->parent && win->parent->out) {
    win->out = win->parent->out;
  }

  river_window_v1_set_capabilities(win->obj,
                                   RIVER_WINDOW_V1_CAPABILITIES_MAXIMIZE |
                                       RIVER_WINDOW_V1_CAPABILITIES_FULLSCREEN |
                                       RIVER_WINDOW_V1_CAPABILITIES_MINIMIZE);
  CTUI_WM_RWM_RULE rule;
  ctui_wm_rwm_rule_match(&rwm->rules, win->app_id, &rule);
  ctui_wm_rwm_win_decorate(rwm, win, 1);

  for (int i = 0; rule.output && !win->parent && i < rwm->out_count; i++) {
    if (!rwm->outs[i]->removed &&
        strcmp(rwm->outs[i]->name, rule.output) == 0) {
      win->out = rwm->outs[i];
    }
  }

  int fixed = win->max_w > 0 && win->max_h > 0 && win->min_w == win->max_w &&
              win->min_h == win->max_h;
  win->proposed_w = win->proposed_h = -1;
  win->placed_x = win->placed_y = -1000000;

  if (!win->parent && rwm->sweep_until &&
      ctui_wm_rwm_now_ms() < rwm->sweep_until) {
    /* the swept box's window: the frame fills the box */
    rwm->sweep_until = 0;
    int top;
    int side;

    win->mode = MODE_FLOAT;
    ctui_wm_rwm_win_extents(rwm, win, &top, &side);
    CTUI_WM_RWM_BOX rwm_box = rwm->sweep_box;

    win->box = (CTUI_WM_RWM_BOX){
        rwm_box.x + side, rwm_box.y + top,
        rwm_box.w - 2 * side > 1 ? rwm_box.w - 2 * side : 1,
        rwm_box.h - top - side > 1 ? rwm_box.h - top - side : 1};
    win->center = 0;
    win->out = ctui_wm_rwm_out_at(rwm, rwm_box.x + rwm_box.w / 2,
                                  rwm_box.y + rwm_box.h / 2);
  }

  else if (win->parent || fixed) {
    /* its own size, centered once river says what that is */
    win->mode = MODE_FLOAT;
    win->center = 1;
    win->box.w = win->box.h = 0;
    river_window_v1_propose_dimensions(win->obj, 0, 0);
    win->proposed_w = win->proposed_h = 0;
  }

  else if (rule.floating == 1) {
    win->mode = MODE_FLOAT;
    win->box.w = win->box.h = 0;
    ctui_wm_rwm_win_float(rwm, win); /* two thirds of its area, centered */
  }

  else {
    ctui_wm_rwm_win_tile(win, rule.zone);
  }

  win->dirty = 1;
  const CTUI_WM_RWM_MEM *was = ctui_wm_rwm_mem_find(&rwm->memory, win->ident);

  if (was) {
    win->restore = *was;
    win->restoring = 1;
  }

  ctui_logf(E_INF, "[CTUI_WM:RIVER] - window %s (%s) on %s: %s\n",
            win->ident ? win->ident : "?", win->app_id ? win->app_id : "",
            win->out ? win->out->name : "-",
            win->mode == MODE_TILE ? "tiled" : "floating");
}

/* puts an inherited window back where the WM before this one had it, once
 * its output is known by name; one that's gone leaves it where it is */
void ctui_wm_rwm_win_restore(RWM *rwm, WIN *win) {
  const CTUI_WM_RWM_MEM *mem = &win->restore;
  OUT *out = NULL;
  int unnamed = 0;

  for (int i = 0; i < rwm->out_count; i++) {
    OUT *output = rwm->outs[i];
    if (output->removed) {
      continue;
    }

    unnamed |= !output->name[0];
    if (strcmp(output->name, mem->output) == 0) {
      out = output;
    }
  }

  if (!out && unnamed) {
    return; /* a wl_output name still on its way */
  }

  win->restoring = 0;
  if (!win->parent && mem->parent[0]) {
    win->parent = ctui_wm_rwm_win_by_id(rwm, mem->parent);
    rwm->restack = 1;
  }

  if (!out) {
    return;
  }

  win->out = out;
  win->dirty = 1;
  MODE mode = mem->mode == MODE_FULLSCREEN ? mem->before_fs : mem->mode;

  if (mode == MODE_FLOAT) {
    win->box =
        (CTUI_WM_RWM_BOX){out->box.x + mem->box.x, out->box.y + mem->box.y,
                          mem->box.w, mem->box.h};
    win->center = 0;
    ctui_wm_rwm_win_float(rwm, win);
  }

  else {
    ctui_wm_rwm_win_tile(win, mem->zone);
  }

  if (mem->mode == MODE_FULLSCREEN) {
    ctui_wm_rwm_win_fullscreen(win, out);
  }

  ctui_logf(E_INF, "[CTUI_WM:RIVER] - window %s back on %s\n", win->ident,
            out->name);
}

/* what the window asked for since the last manage */
void ctui_wm_rwm_win_requests(RWM *rwm, WIN *win) {
  if (win->req_fs) {
    ctui_wm_rwm_win_fullscreen(win, win->req_fs_out);
  }

  if (win->req_exit_fs) {
    ctui_wm_rwm_win_exit_fullscreen(rwm, win);
  }

  if (win->req_max && win->mode == MODE_FLOAT) {
    ctui_wm_rwm_win_tile(win, NULL);
  }

  if (win->req_unmax && win->mode == MODE_TILE) {
    ctui_wm_rwm_win_float(rwm, win);
  }

  if (win->req_min && !win->minimized) {
    win->minimized = 1;
    win->dirty = 1;
  }

  win->req_fs = win->req_exit_fs = win->req_max = win->req_unmax =
      win->req_min = 0;
}
