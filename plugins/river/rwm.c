/* strdup(), sigaction(), setsid() are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "rwm.h"

#include "frame.h"
#include "input.h"
#include "json.h"
#include "memory.h"
#include "rules.h"
#include "river-layer-shell-v1-client-protocol.h"
#include "river-window-management-v1-client-protocol.h"
#include "river-xkb-bindings-v1-client-protocol.h"

#include "ctui.h"

#include <errno.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#define RWM_PENDING 8 /* key actions queued per seat between manages */
#define RWM_HUB_QUEUE 16
#define LAYER_EXCLUSIVE 1
#define LAYER_ON_DEMAND 2
#define SWEEP_MIN 32         /* px: a smaller sweep is a slip, not a box */
#define SWEEP_WAIT_MS 10000 /* how long a swept box waits for its window */
#define CLICK_SLOP 4         /* px a Super+right click may move, not a drag */

typedef struct RWM RWM;

typedef struct {
  uint32_t name, version;
  char iface[64];
} GLOBAL;

typedef struct {
  RWM *rwm;
  struct river_output_v1 *obj;
  struct river_layer_shell_output_v1 *ls;
  struct wl_output *wl;
  char name[64];
  CTUI_WM_RWM_BOX box, free;
  int has_free, removed;
} OUT;

typedef CTUI_WM_RWM_MODE MODE;
#define MODE_TILE CTUI_WM_RWM_MODE_TILE
#define MODE_FLOAT CTUI_WM_RWM_MODE_FLOAT
#define MODE_FULLSCREEN CTUI_WM_RWM_MODE_FULLSCREEN

typedef struct WIN WIN;
struct WIN {
  RWM *rwm;
  struct river_window_v1 *obj;
  struct river_node_v1 *node;
  char *app_id, *title, *ident;
  int pid;
  WIN *parent;
  int min_w, min_h, max_w, max_h;
  uint32_t deco;
  int w, h; /* what river says it is (0 until the first dimensions) */
  OUT *out;
  MODE mode;
  MODE before_fs; /* the mode a fullscreen one goes back to */
  char zone[64];  /* a tiled one fills this zone instead of the area */
  CTUI_WM_RWM_BOX box; /* a floating one's place; a tiled one's target */
  int center;          /* float: center it once its size is known */
  int proposed_w, proposed_h, placed_x, placed_y, fs_sent;
  /* the border colors last sent: 1 active, 0 not, -1 none, -2 resend */
  int border;
  int is_new, closed, minimized, shown, ssd;
  int redecorate; /* CSD or ours again, next manage: a new hint, a reload */
  int reported; /* the hub has it */
  int dirty;    /* the hub's copy is stale */
  /* what the window asked for since the last manage */
  int req_fs, req_exit_fs, req_max, req_unmax, req_min;
  OUT *req_fs_out;
  struct river_seat_v1 *req_move, *req_resize;
  uint32_t req_edges;
  /* where a window inherited from an earlier WM was: applied once its
   * output has a name */
  CTUI_WM_RWM_MEM restore;
  int restoring;
  /* its frame (frames.c), and what was done to it since the last manage */
  CTUI_WM_RWM_FRAME *frame;
  CTUI_WM_RWM_PART frame_press, frame_click;
  uint32_t frame_resize; /* a press on the ring: the edges it drags */
  int frame_double;
  /* a right press on the title bar, at this point of the bar: the window
   * menu, next manage */
  int frame_menu;
  double menu_x, menu_y;
  /* a resize from the left or top: the box it started from, so the
   * opposite edges stay put whatever size the window takes */
  uint32_t resize_edges;
  CTUI_WM_RWM_BOX resize_from;
};

typedef struct SEAT SEAT;

typedef struct {
  SEAT *seat;
  struct river_xkb_binding_v1 *obj;
  CTUI_WM_RWM_KEY key;
  int armed; /* a tap key is down and nothing else was pressed */
} BIND;

/* OP_SWEEP: Super+middle drag, a box for a new window. OP_CLICK: a
 * Super+right press, the pointer held: a resize once it moves, the window
 * menu if it's let go first */
typedef enum { OP_NONE, OP_MOVE, OP_RESIZE, OP_SWEEP, OP_CLICK } OP;

struct SEAT {
  RWM *rwm;
  struct river_seat_v1 *obj;
  struct river_layer_shell_seat_v1 *ls;
  struct river_pointer_binding_v1 *move_btn, *resize_btn, *sweep_btn;
  int move_pressed, resize_pressed, sweep_pressed;
  BIND *binds;
  int bind_count;
  int is_new, removed, rebind;
  WIN *focused, *hovered, *interacted;
  int px, py;
  /* a layer surface holds the keyboard: LAYER_EXCLUSIVE (focus requests
   * are ignored) or LAYER_ON_DEMAND (a click on a zone; the next focus
   * request takes it back, even to the window `focused` still names) */
  int layer_focus;
  /* a click just gave a layer surface on-demand focus: the supervisor
   * hears where (the next manage), see ctui_wm_super_zone_click() */
  int layer_clicked;
  CTUI_WM_RWM_KEY pending[RWM_PENDING];
  int pending_count;
  OP op;
  WIN *op_win;
  CTUI_WM_RWM_BOX op_start;
  int op_dx, op_dy, op_release;
  uint32_t op_edges;
  int sweep_x, sweep_y; /* where OP_SWEEP or OP_CLICK started */
  CTUI_WM_RWM_SWEEP *sweep;
  /* Alt+Tab: the windows being switched through (most recent first), the
   * selected one, the modifiers whose release ends it and an Esc binding
   * that cancels it. end: 1 = focus the selection, 2 = cancel; dirty: a
   * window in the list closed. xkb_seat is NULL before river 0.4's xkb
   * bindings v3 (no modifier events: Alt+Tab just focuses the next) */
  struct river_xkb_bindings_seat_v1 *xkb_seat;
  WIN **sw;
  int sw_count, sw_sel, sw_end, sw_dirty;
  uint32_t sw_mods;
  struct river_xkb_binding_v1 *sw_esc;
};

/* a hub command waiting for the next manage */
typedef struct {
  char action[16];
  char id[48];
  char arg[128]; /* "do": a key action ("zone main", "fullscreen", ...) */
  char output[64];
  int x, y, w, h;
} HUBCMD;

struct RWM {
  const CTUI_WM_CONFIG *cfg;
  CTUI_WM_CONFIG *own_cfg; /* after a SIGHUP reload */
  const char *config_path;
  CTUI_WM_RWM_RULES rules;
  struct wl_display *display;
  struct wl_registry *registry;
  struct river_window_manager_v1 *wm;
  struct river_xkb_bindings_v1 *xkb;
  struct river_layer_shell_v1 *ls;
  GLOBAL *globals;
  int global_count;
  OUT **outs;
  int out_count;
  WIN **wins; /* render order: bottom first */
  int win_count;
  SEAT **seats;
  int seat_count;
  /* the seat that last pressed a key or clicked: the one hub commands
   * focus with and whose focus the hub hears about (river 0.4 has one
   * seat, "default", unless a client creates more) */
  SEAT *last;
  int restack, outputs_changed;
  /* a swept box waiting for the window its command opens */
  CTUI_WM_RWM_BOX sweep_box;
  long sweep_until; /* ms; 0 = none waiting */
  int managed; /* a manage sequence ran: later windows are really new */
  char active[48]; /* the id the hub was last told is active */
  int finished;
  /* the hub */
  int hub_fd;
  char *in;
  size_t in_len, in_cap;
  long hub_retry_at;
  HUBCMD cmds[RWM_HUB_QUEUE];
  int cmd_count;
  char self_exe[4096];
  /* where the windows are, for a WM restarted after this one */
  CTUI_WM_RWM_MEMORY memory;
  char *mem_saved; /* the file's text as last written */
  CTUI_WM_RWM_FRAMES *frames; /* NULL: no font */
  CTUI_WM_RWM_INPUTS *inputs;  /* NULL: out of memory */
};

/* in the WM's cwd, its state dir */
#define RWM_MEMORY_FILE "windows.json"

static volatile sig_atomic_t quit_flag, reload_flag;

static void on_signal(int sig) {
  if (sig == SIGHUP) {
    reload_flag = 1;
  } else {
    quit_flag = 1;
  }
}

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void set_str(char **field, const char *s) {
  free(*field);
  *field = s ? strdup(s) : NULL;
}

/* --- the hub --- */

static void hub_close(RWM *r) {
  if (r->hub_fd >= 0) {
    close(r->hub_fd);
    r->hub_fd = -1;
    ctui_logf(E_INF, "[CTUI_WM:RIVER] - hub gone\n");
  }
  r->in_len = 0;
  r->hub_retry_at = now_ms() + 1000;
  for (int i = 0; i < r->win_count; i++) {
    r->wins[i]->reported = 0;
    r->wins[i]->dirty = 1;
  }
  r->active[0] = '\0';
}

static void hub_send(RWM *r, const char *line) {
  if (r->hub_fd < 0) {
    return;
  }
  size_t n = strlen(line);
  /* short lines on a non-blocking local socket: a full buffer (EAGAIN,
   * or a partial write) means the supervisor stopped reading -- drop the
   * link rather than wait, river can't manage windows while we block.
   * The reconnect sends a reset and everything again */
  if (write(r->hub_fd, line, n) != (ssize_t)n || write(r->hub_fd, "\n", 1) != 1) {
    hub_close(r);
  }
}

static void hub_connect(RWM *r) {
  const char *path = ctui_wm_hub_socket();
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof a.sun_path) {
    return;
  }
  strcpy(a.sun_path, path);
  /* non-blocking: a stuck supervisor (a full backlog) must not stall
   * the WM, not even in connect */
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (fd < 0 || connect(fd, (struct sockaddr *)&a, sizeof a) != 0) {
    if (fd >= 0) {
      close(fd);
    }
    r->hub_retry_at = now_ms() + 1000;
    return;
  }
  r->hub_fd = fd;
  ctui_logf(E_INF, "[CTUI_WM:RIVER] - hub connected\n");
  hub_send(r, "{\"hello\":\"wm\"}");
  hub_send(r, "{\"ev\":\"reset\"}");
}

static WIN *win_by_id(RWM *r, const char *id) {
  for (int i = 0; i < r->win_count; i++) {
    if (r->wins[i]->ident && strcmp(r->wins[i]->ident, id) == 0) {
      return r->wins[i];
    }
  }
  return NULL;
}

static void hub_message(RWM *r, const char *line) {
  char err[128];
  CTUI_WM_JSON *msg = ctui_wm_json_parse(line, err, sizeof err);
  const char *action = ctui_wm_json_str(ctui_wm_json_get(msg, "wm"), NULL);
  if (action && r->cmd_count < RWM_HUB_QUEUE) {
    HUBCMD *c = &r->cmds[r->cmd_count++];
    memset(c, 0, sizeof *c);
    snprintf(c->action, sizeof c->action, "%s", action);
    snprintf(c->id, sizeof c->id, "%s",
             ctui_wm_json_str(ctui_wm_json_get(msg, "id"), ""));
    snprintf(c->output, sizeof c->output, "%s",
             ctui_wm_json_str(ctui_wm_json_get(msg, "output"), ""));
    snprintf(c->arg, sizeof c->arg, "%s",
             ctui_wm_json_str(ctui_wm_json_get(msg, "do"), ""));
    c->x = ctui_wm_json_int(ctui_wm_json_get(msg, "x"), 0);
    c->y = ctui_wm_json_int(ctui_wm_json_get(msg, "y"), 0);
    c->w = ctui_wm_json_int(ctui_wm_json_get(msg, "w"), 0);
    c->h = ctui_wm_json_int(ctui_wm_json_get(msg, "h"), 0);
    river_window_manager_v1_manage_dirty(r->wm);
  }
  ctui_wm_json_free(msg);
}

static void hub_read(RWM *r) {
  if (r->in_cap - r->in_len < 4096) {
    size_t cap = r->in_cap ? r->in_cap * 2 : 8192;
    char *grown = realloc(r->in, cap);
    if (!grown) {
      hub_close(r);
      return;
    }
    r->in = grown;
    r->in_cap = cap;
  }
  ssize_t n = read(r->hub_fd, r->in + r->in_len, r->in_cap - r->in_len - 1);
  if (n <= 0) {
    if (n < 0 && (errno == EINTR || errno == EAGAIN)) {
      return;
    }
    hub_close(r);
    return;
  }
  r->in_len += (size_t)n;
  char *start = r->in, *nl;
  while ((nl = memchr(start, '\n', r->in_len - (size_t)(start - r->in)))) {
    *nl = '\0';
    hub_message(r, start);
    start = nl + 1;
  }
  r->in_len -= (size_t)(start - r->in);
  memmove(r->in, start, r->in_len);
}

/* tells the hub what changed since the last time */
static void hub_report(RWM *r, SEAT *seat) {
  if (r->hub_fd < 0) {
    return;
  }
  for (int i = 0; i < r->win_count; i++) {
    WIN *w = r->wins[i];
    if (!w->dirty || !w->ident || w->parent) {
      continue;
    }
    CTUI_WM_BUF b = {0};
    ctui_wm_buf_printf(&b, "{\"ev\":\"window\",\"id\":");
    ctui_wm_json_quote(&b, w->ident);
    ctui_wm_buf_printf(&b, ",\"caption\":");
    ctui_wm_json_quote(&b, w->title ? w->title : "");
    ctui_wm_buf_printf(&b, ",\"class\":");
    ctui_wm_json_quote(&b, w->app_id ? w->app_id : "");
    ctui_wm_buf_printf(&b, ",\"app\":");
    ctui_wm_json_quote(&b, w->app_id ? w->app_id : "");
    ctui_wm_buf_printf(&b, ",\"output\":");
    ctui_wm_json_quote(&b, w->out ? w->out->name : "");
    ctui_wm_buf_printf(&b, ",\"minimized\":%s,\"pid\":%d}",
                       w->minimized ? "true" : "false", w->pid);
    hub_send(r, b.s);
    free(b.s);
    w->dirty = 0;
    w->reported = 1;
  }
  const char *active = seat && seat->focused && seat->focused->ident
                           ? seat->focused->ident
                           : NULL;
  if (active && strcmp(active, r->active) != 0) {
    CTUI_WM_BUF b = {0};
    ctui_wm_buf_printf(&b, "{\"ev\":\"active\",\"id\":");
    ctui_wm_json_quote(&b, active);
    ctui_wm_buf_printf(&b, "}");
    hub_send(r, b.s);
    free(b.s);
    snprintf(r->active, sizeof r->active, "%s", active);
  }
}

static void hub_removed(RWM *r, WIN *w) {
  if (!w->reported || r->hub_fd < 0) {
    return;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "{\"ev\":\"remove\",\"id\":");
  ctui_wm_json_quote(&b, w->ident);
  ctui_wm_buf_printf(&b, "}");
  hub_send(r, b.s);
  free(b.s);
  if (strcmp(r->active, w->ident) == 0) {
    r->active[0] = '\0';
  }
}

/* --- outputs --- */

static void wl_output_geometry(void *d, struct wl_output *o, int32_t x,
                               int32_t y, int32_t pw, int32_t ph, int32_t sp,
                               const char *make, const char *model,
                               int32_t tr) {
  (void)d, (void)o, (void)x, (void)y, (void)pw, (void)ph, (void)sp;
  (void)make, (void)model, (void)tr;
}
static void wl_output_mode(void *d, struct wl_output *o, uint32_t f, int32_t w,
                           int32_t h, int32_t refresh) {
  (void)d, (void)o, (void)f, (void)w, (void)h, (void)refresh;
}
static void wl_output_done(void *d, struct wl_output *o) {
  (void)d, (void)o;
}
static void wl_output_scale(void *d, struct wl_output *o, int32_t s) {
  (void)d, (void)o, (void)s;
}
static void wl_output_name(void *d, struct wl_output *o, const char *name) {
  (void)o;
  OUT *out = d;
  snprintf(out->name, sizeof out->name, "%s", name);
  out->rwm->outputs_changed = 1;
  /* it comes a roundtrip after river's output: the areas depend on it */
  river_window_manager_v1_manage_dirty(out->rwm->wm);
}
static void wl_output_description(void *d, struct wl_output *o,
                                  const char *s) {
  (void)d, (void)o, (void)s;
}

static const struct wl_output_listener WL_OUTPUT = {
    .geometry = wl_output_geometry,
    .mode = wl_output_mode,
    .done = wl_output_done,
    .scale = wl_output_scale,
    .name = wl_output_name,
    .description = wl_output_description,
};

static void out_removed(void *d, struct river_output_v1 *o) {
  (void)o;
  OUT *out = d;
  out->removed = 1;
}
static void out_wl_output(void *d, struct river_output_v1 *o, uint32_t name) {
  (void)o;
  OUT *out = d;
  RWM *r = out->rwm;
  for (int i = 0; i < r->global_count; i++) {
    if (r->globals[i].name == name) {
      uint32_t v = r->globals[i].version < 4 ? r->globals[i].version : 4;
      out->wl = wl_registry_bind(r->registry, name, &wl_output_interface, v);
      wl_output_add_listener(out->wl, &WL_OUTPUT, out);
      return;
    }
  }
}
static void out_position(void *d, struct river_output_v1 *o, int32_t x,
                         int32_t y) {
  (void)o;
  OUT *out = d;
  out->box.x = x;
  out->box.y = y;
  out->rwm->outputs_changed = 1;
}
static void out_dimensions(void *d, struct river_output_v1 *o, int32_t w,
                           int32_t h) {
  (void)o;
  OUT *out = d;
  out->box.w = w;
  out->box.h = h;
  out->rwm->outputs_changed = 1;
}
static void out_capture(void *d, struct river_output_v1 *o, uint32_t n) {
  (void)d, (void)o, (void)n;
}

static const struct river_output_v1_listener OUTPUT = {
    .removed = out_removed,
    .wl_output = out_wl_output,
    .position = out_position,
    .dimensions = out_dimensions,
    .capture_sessions = out_capture,
};

static void ls_out_free_area(void *d, struct river_layer_shell_output_v1 *o,
                             int32_t x, int32_t y, int32_t w, int32_t h) {
  (void)o;
  OUT *out = d;
  out->free = (CTUI_WM_RWM_BOX){x, y, w, h};
  out->has_free = 1;
  out->rwm->outputs_changed = 1;
}

static const struct river_layer_shell_output_v1_listener LS_OUTPUT = {
    .non_exclusive_area = ls_out_free_area,
};

static void wm_output(void *d, struct river_window_manager_v1 *m,
                      struct river_output_v1 *obj) {
  (void)m;
  RWM *r = d;
  OUT *out = calloc(1, sizeof *out);
  OUT **grown = realloc(r->outs, (size_t)(r->out_count + 1) * sizeof *grown);
  if (grown) { /* moved or not, the old block is gone */
    r->outs = grown;
  }
  if (!out || !grown) {
    free(out);
    return;
  }
  r->outs[r->out_count++] = out;
  out->rwm = r;
  out->obj = obj;
  river_output_v1_add_listener(obj, &OUTPUT, out);
  if (r->ls) {
    out->ls = river_layer_shell_v1_get_output(r->ls, obj);
    river_layer_shell_output_v1_add_listener(out->ls, &LS_OUTPUT, out);
  }
  r->outputs_changed = 1;
}

static OUT *out_at(RWM *r, int x, int y) {
  for (int i = 0; i < r->out_count; i++) {
    OUT *o = r->outs[i];
    if (!o->removed && x >= o->box.x && y >= o->box.y &&
        x < o->box.x + o->box.w && y < o->box.y + o->box.h) {
      return o;
    }
  }
  for (int i = 0; i < r->out_count; i++) {
    if (!r->outs[i]->removed) {
      return r->outs[i];
    }
  }
  return NULL;
}

/* where windows go on out */
static CTUI_WM_RWM_BOX out_area(RWM *r, OUT *out) {
  return ctui_wm_rwm_area(r->cfg, out->name, out->box, out->free,
                          out->has_free);
}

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
  set_str(&w->app_id, s);
  w->dirty = 1;
}
static void win_title(void *d, struct river_window_v1 *o, const char *s) {
  (void)o;
  WIN *w = d;
  set_str(&w->title, s);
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
static void win_identifier(void *d, struct river_window_v1 *o,
                           const char *s) {
  (void)o;
  WIN *w = d;
  set_str(&w->ident, s);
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

static void wm_window(void *d, struct river_window_manager_v1 *m,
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

static void win_raise(RWM *r, WIN *w) {
  int i = win_index(r, w);
  if (i < 0 || i == r->win_count - 1) {
    return;
  }
  memmove(&r->wins[i], &r->wins[i + 1],
          (size_t)(r->win_count - 1 - i) * sizeof *r->wins);
  r->wins[r->win_count - 1] = w;
  r->restack = 1;
}

static void win_lower(RWM *r, WIN *w) {
  int i = win_index(r, w);
  if (i <= 0) {
    return;
  }
  memmove(&r->wins[1], &r->wins[0], (size_t)i * sizeof *r->wins);
  r->wins[0] = w;
  r->restack = 1;
}

/* minimized, or a dialog of a minimized window (they go with it) */
static int win_minimized(const WIN *w) {
  for (int depth = 0; w && depth < 32; w = w->parent, depth++) {
    if (w->minimized) {
      return 1;
    }
  }
  return 0;
}

static int win_visible(const WIN *w) {
  return !w->closed && !win_minimized(w);
}

static void win_destroy(RWM *r, WIN *w) {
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
  hub_removed(r, w);
  ctui_wm_rwm_frame_free(w->frame); /* before its window */
  int i = win_index(r, w);
  memmove(&r->wins[i], &r->wins[i + 1],
          (size_t)(r->win_count - 1 - i) * sizeof *r->wins);
  r->win_count--;
  river_node_v1_destroy(w->node);
  river_window_v1_destroy(w->obj);
  free(w->app_id);
  free(w->title);
  free(w->ident);
  free(w);
}

/* w has a frame drawn around it: a title bar over its border */
static int win_framed(RWM *r, WIN *w) {
  return r->frames && r->rules.frames && w->ssd && w->mode != MODE_FULLSCREEN;
}

/* how far a window's frame reaches past its content: above, and on the
 * other three sides */
static void win_extents(RWM *r, WIN *w, int *top, int *side) {
  *top = *side = 0;
  if (win_framed(r, w)) {
    *side = r->rules.border;
    *top = r->rules.border + ctui_wm_rwm_frames_title_h(r->frames);
  }
}

/* the box a tiled window's content fills (its frame around it) */
static CTUI_WM_RWM_BOX tile_box(RWM *r, WIN *w) {
  CTUI_WM_RWM_BOX area = out_area(r, w->out);
  if (w->zone[0]) {
    ctui_wm_rwm_zone_box(r->cfg, w->out->name, w->zone, w->out->box, &area);
  }
  CTUI_WM_RWM_BOX b = ctui_wm_rwm_inset(area, r->rules.padding);
  int top, side;
  win_extents(r, w, &top, &side);
  b.x += side, b.y += top;
  b.w = b.w - 2 * side > 1 ? b.w - 2 * side : 1;
  b.h = b.h - top - side > 1 ? b.h - top - side : 1;
  return b;
}

static void win_float(RWM *r, WIN *w) {
  if (w->mode == MODE_TILE) {
    river_window_v1_set_tiled(w->obj, RIVER_WINDOW_V1_EDGES_NONE);
    river_window_v1_inform_unmaximized(w->obj);
  }
  w->mode = MODE_FLOAT;
  if (w->box.w <= 0) {
    CTUI_WM_RWM_BOX area = out_area(r, w->out);
    ctui_wm_rwm_float_size(area, w->min_w, w->min_h, w->max_w, w->max_h,
                           &w->box.w, &w->box.h);
    w->center = 1;
  }
}

static void win_tile(WIN *w, const char *zone) {
  w->mode = MODE_TILE;
  snprintf(w->zone, sizeof w->zone, "%s", zone ? zone : "");
  river_window_v1_set_tiled(w->obj, RIVER_WINDOW_V1_EDGES_TOP |
                                        RIVER_WINDOW_V1_EDGES_BOTTOM |
                                        RIVER_WINDOW_V1_EDGES_LEFT |
                                        RIVER_WINDOW_V1_EDGES_RIGHT);
  river_window_v1_inform_maximized(w->obj);
}

static void win_fullscreen(WIN *w, OUT *out) {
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

static void win_exit_fullscreen(RWM *r, WIN *w) {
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
static void win_propose(RWM *r, WIN *w) {
  int pw, ph;
  if (w->mode == MODE_FULLSCREEN) {
    return;
  }
  if (w->mode == MODE_TILE) {
    CTUI_WM_RWM_BOX b = tile_box(r, w);
    pw = b.w, ph = b.h;
  } else {
    pw = w->box.w, ph = w->box.h;
  }
  if (pw != w->proposed_w || ph != w->proposed_h) {
    river_window_v1_propose_dimensions(w->obj, pw, ph);
    w->proposed_w = pw, w->proposed_h = ph;
  }
}

static OUT *next_output(RWM *r, OUT *o) {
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

static void win_to_output(RWM *r, WIN *w, OUT *out) {
  if (!out || out == w->out) {
    return;
  }
  CTUI_WM_RWM_BOX from = out_area(r, w->out), to = out_area(r, out);
  w->out = out;
  w->dirty = 1;
  if (w->mode == MODE_FLOAT) {
    w->box.x = to.x + (w->box.x - from.x);
    w->box.y = to.y + (w->box.y - from.y);
    if (w->box.x + w->box.w > to.x + to.w || w->box.y + w->box.h > to.y + to.h) {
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
static void win_decorate(RWM *r, WIN *w, int first) {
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
static void win_first_manage(RWM *r, WIN *w, SEAT *seat) {
  w->is_new = 0;
  w->out = out_at(r, seat ? seat->px : 0, seat ? seat->py : 0);
  if (w->parent && w->parent->out) {
    w->out = w->parent->out;
  }
  river_window_v1_set_capabilities(
      w->obj, RIVER_WINDOW_V1_CAPABILITIES_MAXIMIZE |
                  RIVER_WINDOW_V1_CAPABILITIES_FULLSCREEN |
                  RIVER_WINDOW_V1_CAPABILITIES_MINIMIZE);
  CTUI_WM_RWM_RULE rule;
  ctui_wm_rwm_rule_match(&r->rules, w->app_id, &rule);
  win_decorate(r, w, 1);
  for (int i = 0; rule.output && !w->parent && i < r->out_count; i++) {
    if (!r->outs[i]->removed && strcmp(r->outs[i]->name, rule.output) == 0) {
      w->out = r->outs[i];
    }
  }
  int fixed = w->max_w > 0 && w->max_h > 0 && w->min_w == w->max_w &&
              w->min_h == w->max_h;
  w->proposed_w = w->proposed_h = -1;
  w->placed_x = w->placed_y = -1000000;
  if (!w->parent && r->sweep_until && now_ms() < r->sweep_until) {
    /* the swept box's window: the frame fills the box */
    r->sweep_until = 0;
    int top, side;
    w->mode = MODE_FLOAT;
    win_extents(r, w, &top, &side);
    CTUI_WM_RWM_BOX b = r->sweep_box;
    w->box = (CTUI_WM_RWM_BOX){b.x + side, b.y + top,
                               b.w - 2 * side > 1 ? b.w - 2 * side : 1,
                               b.h - top - side > 1 ? b.h - top - side : 1};
    w->center = 0;
    w->out = out_at(r, b.x + b.w / 2, b.y + b.h / 2);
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
    win_float(r, w); /* two thirds of its area, centered */
  } else {
    win_tile(w, rule.zone);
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
static void win_restore(RWM *r, WIN *w) {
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
    w->parent = win_by_id(r, e->parent);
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
    win_float(r, w);
  } else {
    win_tile(w, e->zone);
  }
  if (e->mode == MODE_FULLSCREEN) {
    win_fullscreen(w, out);
  }
  ctui_logf(E_INF, "[CTUI_WM:RIVER] - window %s back on %s\n", w->ident,
            out->name);
}

/* what the window asked for since the last manage */
static void win_requests(RWM *r, WIN *w) {
  if (w->req_fs) {
    win_fullscreen(w, w->req_fs_out);
  }
  if (w->req_exit_fs) {
    win_exit_fullscreen(r, w);
  }
  if (w->req_max && w->mode == MODE_FLOAT) {
    win_tile(w, NULL);
  }
  if (w->req_unmax && w->mode == MODE_TILE) {
    win_float(r, w);
  }
  if (w->req_min && !w->minimized) {
    w->minimized = 1;
    w->dirty = 1;
  }
  w->req_fs = w->req_exit_fs = w->req_max = w->req_unmax = w->req_min = 0;
}

/* --- seats --- */

/* w moved or resized from here on (a tiled one floats where it is) */
static void op_take(SEAT *s, WIN *w, OP op, uint32_t edges) {
  RWM *r = s->rwm;
  if (w->mode == MODE_TILE) {
    /* leaves the tiling where it is, at its current size */
    w->box = (CTUI_WM_RWM_BOX){w->placed_x, w->placed_y, w->w, w->h};
    w->center = 0;
    win_float(r, w);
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

static void op_start(SEAT *s, WIN *w, OP op, uint32_t edges) {
  if (!w || s->op != OP_NONE || w->mode == MODE_FULLSCREEN) {
    return;
  }
  op_take(s, w, op, edges);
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

static void spawn(RWM *r, const char *cmd);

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
  r->sweep_until = now_ms() + SWEEP_WAIT_MS;
  spawn(r, r->rules.sweep);
}

static void win_menu(RWM *r, WIN *w, int x, int y);

static void op_manage(SEAT *s) {
  if (s->op == OP_NONE) {
    return;
  }
  if (s->op == OP_CLICK) {
    WIN *w = s->op_win;
    if (s->op_release) {
      river_seat_v1_op_end(s->obj);
      s->op = OP_NONE;
      s->op_win = NULL;
      s->op_release = 0;
      win_menu(s->rwm, w, s->sweep_x, s->sweep_y);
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
static void seat_used(SEAT *s) {
  s->rwm->last = s;
}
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
  ((SEAT *)d)->layer_focus = LAYER_EXCLUSIVE;
}
static void ls_seat_non_exclusive(void *d,
                                  struct river_layer_shell_seat_v1 *o) {
  (void)o;
  ((SEAT *)d)->layer_focus = LAYER_ON_DEMAND;
  /* river gives on-demand focus only for a click (Cursor.zig interact) */
  ((SEAT *)d)->layer_clicked = 1;
}
static void ls_seat_none(void *d, struct river_layer_shell_seat_v1 *o) {
  (void)o;
  ((SEAT *)d)->layer_focus = 0;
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

static void esc_pressed(void *d, struct river_xkb_binding_v1 *o) {
  (void)o;
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - switch: esc\n");
  ((SEAT *)d)->sw_end = 2;
}
static void esc_other(void *d, struct river_xkb_binding_v1 *o) {
  (void)d, (void)o;
}
static const struct river_xkb_binding_v1_listener SWITCH_ESC = {
    .pressed = esc_pressed,
    .released = esc_other,
    .stop_repeat = esc_other,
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

static void wm_seat(void *d, struct river_window_manager_v1 *m,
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

static void seat_destroy(RWM *r, SEAT *s) {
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
static SEAT *seat_current(RWM *r) {
  return r->last ? r->last : r->seat_count ? r->seats[0] : NULL;
}

static void seat_focus(SEAT *s, WIN *w) {
  RWM *r = s->rwm;
  if (s->layer_focus == LAYER_EXCLUSIVE) {
    return;
  }
  if (w) {
    w->minimized = 0;
    win_raise(r, w);
  }
  if (s->focused == w && !s->layer_focus) {
    return;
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
      if (win_visible(w) && !w->is_new && (pass || !out || w->out == out)) {
        return w;
      }
    }
  }
  return NULL;
}

static void spawn(RWM *r, const char *cmd) {
  pid_t pid = fork();
  if (pid == 0) {
    setsid();
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    signal(SIGCHLD, SIG_DFL);
    /* the WM runs in its state dir (for ctui.log); what it starts gets
     * $HOME, like everything the supervisor starts */
    const char *home = getenv("HOME");
    if (!home || chdir(home) != 0) {
      (void)!chdir("/");
    }
    execl(r->self_exe, r->self_exe, "run", "--", "/bin/sh", "-c", cmd,
          (char *)NULL);
    execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
    _exit(127);
  }
}

/* --- Alt+Tab --- */

/* {"cmd":"switcher","action",...} to the supervisor, which shows the list */
static void switch_send(RWM *r, SEAT *s, const char *action) {
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "{\"cmd\":\"switcher\",\"action\":\"%s\"", action);
  if (s->sw_count) {
    ctui_wm_buf_printf(&b, ",\"sel\":%d,\"ids\":[", s->sw_sel);
    for (int i = 0; i < s->sw_count; i++) {
      ctui_wm_buf_add(&b, ",", i ? 1 : 0);
      ctui_wm_json_quote(&b, s->sw[i]->ident);
    }
    OUT *out = s->focused && s->focused->out ? s->focused->out
                                             : out_at(r, s->px, s->py);
    ctui_wm_buf_printf(&b, "],\"output\":");
    ctui_wm_json_quote(&b, out ? out->name : "");
  }
  ctui_wm_buf_add(&b, "}", 1);
  hub_send(r, b.s);
  free(b.s);
}

/* focus = the selection gets the focus (unminimized); else it's cancelled */
static void switch_end(SEAT *s, int focus) {
  WIN *target = focus && s->sw_sel >= 0 && s->sw_sel < s->sw_count
                    ? s->sw[s->sw_sel]
                    : NULL;
  river_xkb_bindings_seat_v1_modifiers_watch(s->xkb_seat, 0);
  if (s->sw_esc) {
    river_xkb_binding_v1_destroy(s->sw_esc);
    s->sw_esc = NULL;
  }
  free(s->sw);
  s->sw = NULL;
  s->sw_count = s->sw_sel = s->sw_end = s->sw_dirty = 0;
  switch_send(s->rwm, s, "hide");
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - switch ends on %s\n",
            target ? target->ident : "-");
  if (target) {
    target->minimized = 0;
    target->dirty = 1;
    seat_focus(s, target);
  }
}

/* a press of the switch key (dir 1, -1 for switch-prev): the first starts
 * a switch through the windows, most recent first (the stack: focusing
 * raises), selecting the one after the focused; later ones move on. It
 * ends when the key's modifiers are all released */
static void switch_key(SEAT *s, const CTUI_WM_RWM_KEY *k, int dir) {
  RWM *r = s->rwm;
  if (s->sw_count) {
    s->sw_sel = ((s->sw_sel + dir) % s->sw_count + s->sw_count) % s->sw_count;
    switch_send(r, s, "select");
    return;
  }
  uint32_t mods = k->mods & ~CTUI_WM_RWM_SHIFT;
  WIN **list = calloc((size_t)(r->win_count ? r->win_count : 1), sizeof *list);
  int n = 0;
  for (int i = r->win_count - 1; list && i >= 0; i--) {
    WIN *w = r->wins[i];
    if (!w->closed && !w->is_new && !w->parent && w->ident) {
      list[n++] = w;
    }
  }
  if (!s->xkb_seat || !mods || n < 2) {
    /* nothing to hold on to: straight to the next one */
    if (n >= 2) {
      seat_focus(s, list[dir > 0 ? 1 : n - 1]);
    }
    free(list);
    return;
  }
  s->sw = list;
  s->sw_count = n;
  s->sw_sel = dir > 0 ? 1 : n - 1;
  s->sw_mods = mods;
  river_xkb_bindings_seat_v1_modifiers_watch(s->xkb_seat, mods);
  s->sw_esc = river_xkb_bindings_v1_get_xkb_binding(r->xkb, s->obj,
                                                    XKB_KEY_Escape, mods);
  river_xkb_binding_v1_add_listener(s->sw_esc, &SWITCH_ESC, s);
  river_xkb_binding_v1_enable(s->sw_esc);
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - switch starts, %d windows\n", n);
  switch_send(r, s, "show");
}

static void seat_action(SEAT *s, const CTUI_WM_RWM_KEY *k) {
  RWM *r = s->rwm;
  WIN *f = s->focused;
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - key: action %d%s%s on %s\n",
            (int)k->action, k->arg ? " " : "", k->arg ? k->arg : "",
            f && f->ident ? f->ident : "-");
  switch (k->action) {
  case CTUI_WM_RWM_NONE:
    break;
  case CTUI_WM_RWM_LAUNCHER:
    hub_send(r, "{\"cmd\":\"launcher\",\"action\":\"popup\"}");
    break;
  case CTUI_WM_RWM_CLIPBOARD:
    hub_send(r, "{\"cmd\":\"clipboard\",\"action\":\"popup\"}");
    break;
  case CTUI_WM_RWM_SPAWN:
    spawn(r, k->arg);
    break;
  case CTUI_WM_RWM_CLOSE:
    if (f) {
      river_window_v1_close(f->obj);
    }
    break;
  case CTUI_WM_RWM_FOCUS_NEXT:
    for (int i = 0; i < r->win_count; i++) {
      if (win_visible(r->wins[i]) && r->wins[i] != f) {
        seat_focus(s, r->wins[i]);
        break;
      }
    }
    break;
  case CTUI_WM_RWM_FOCUS_PREV:
    if (f) {
      win_lower(r, f);
      s->focused = NULL; /* focus the new top below */
    }
    break;
  case CTUI_WM_RWM_FULLSCREEN:
    if (f && f->mode == MODE_FULLSCREEN) {
      win_exit_fullscreen(r, f);
    } else if (f) {
      win_fullscreen(f, NULL);
    }
    break;
  case CTUI_WM_RWM_MAXIMIZE:
    if (f && f->mode == MODE_TILE) {
      win_float(r, f);
    } else if (f && f->mode == MODE_FLOAT) {
      win_tile(f, NULL);
    }
    break;
  case CTUI_WM_RWM_MINIMIZE:
    if (f) {
      f->minimized = 1;
      f->dirty = 1;
      s->focused = NULL;
    }
    break;
  case CTUI_WM_RWM_ZONE:
    if (f && f->out) {
      CTUI_WM_RWM_BOX b;
      if (ctui_wm_rwm_zone_box(r->cfg, f->out->name, k->arg, f->out->box,
                               &b) == 0) {
        win_exit_fullscreen(r, f);
        win_tile(f, k->arg);
      }
    }
    break;
  case CTUI_WM_RWM_OUTPUT:
    if (f && f->out) {
      win_to_output(r, f, next_output(r, f->out));
    }
    break;
  case CTUI_WM_RWM_EXIT:
    river_window_manager_v1_exit_session(r->wm);
    break;
  case CTUI_WM_RWM_LAYOUT:
    hub_send(r, "{\"cmd\":\"layout\",\"action\":\"toggle\"}");
    break;
  case CTUI_WM_RWM_SCREENSHOT:
    hub_send(r, "{\"cmd\":\"screenshot\",\"action\":\"take\"}");
    break;
  case CTUI_WM_RWM_SESSION: {
    /* on the monitor the focus (else the pointer) is on */
    OUT *out = f && f->out ? f->out : out_at(r, s->px, s->py);
    CTUI_WM_BUF b = {0};
    ctui_wm_buf_printf(&b, "{\"cmd\":\"session\",\"action\":\"menu\","
                           "\"output\":");
    ctui_wm_json_quote(&b, out ? out->name : "");
    ctui_wm_buf_add(&b, "}", 1);
    hub_send(r, b.s);
    free(b.s);
    break;
  }
  case CTUI_WM_RWM_LOCK:
    hub_send(r, "{\"cmd\":\"session\",\"action\":\"lock\"}");
    break;
  case CTUI_WM_RWM_MEDIA: {
    CTUI_WM_BUF b = {0};
    ctui_wm_buf_printf(&b, "{\"cmd\":\"media\",\"action\":");
    ctui_wm_json_quote(&b, k->arg);
    ctui_wm_buf_add(&b, "}", 1);
    hub_send(r, b.s);
    free(b.s);
    break;
  }
  case CTUI_WM_RWM_SWITCH:
  case CTUI_WM_RWM_SWITCH_PREV:
    switch_key(s, k, k->action == CTUI_WM_RWM_SWITCH ? 1 : -1);
    break;
  case CTUI_WM_RWM_WINDOW_MENU:
    if (f && f->out) {
      /* at the pointer while it's on the window (its frame too), else
       * over the window's middle */
      int top, side;
      win_extents(r, f, &top, &side);
      CTUI_WM_RWM_BOX b = {f->placed_x - side, f->placed_y - top,
                           f->w + 2 * side, f->h + top + side};
      int in = s->px >= b.x && s->px < b.x + b.w && s->py >= b.y &&
               s->py < b.y + b.h;
      win_menu(r, f, in ? s->px : b.x + b.w / 2, in ? s->py : b.y + b.h / 2);
    }
    break;
  }
}

static void seat_manage(RWM *r, SEAT *s) {
  if (s->is_new || s->rebind) {
    s->is_new = s->rebind = 0;
    if (s->sw_count) {
      switch_end(s, 0); /* its binding is going away */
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
      river_pointer_binding_v1_add_listener(s->resize_btn, &POINTER_BINDING,
                                            s);
      s->sweep_btn = river_seat_v1_get_pointer_binding(s->obj, BTN_MIDDLE,
                                                       CTUI_WM_RWM_SUPER);
      river_pointer_binding_v1_add_listener(s->sweep_btn, &POINTER_BINDING, s);
      river_pointer_binding_v1_enable(s->move_btn);
      river_pointer_binding_v1_enable(s->resize_btn);
      river_pointer_binding_v1_enable(s->sweep_btn);
    }
    /* the config's, else the environment's; what the WM starts gets it
     * in its environment too */
    const char *theme = r->rules.cursor ? r->rules.cursor
                                        : getenv("XCURSOR_THEME");
    const char *env_size = getenv("XCURSOR_SIZE");
    int size = r->rules.cursor_size ? r->rules.cursor_size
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
    seat_focus(s, s->interacted);
    s->interacted = NULL;
  }
  for (int i = 0; i < s->pending_count; i++) {
    seat_action(s, &s->pending[i]);
  }
  s->pending_count = 0;
  if (s->sw_count && s->sw_dirty) {
    s->sw_dirty = 0;
    s->sw_sel = s->sw_sel < s->sw_count ? s->sw_sel : s->sw_count - 1;
    if (s->sw_count < 2) {
      s->sw_end = s->sw_end ? s->sw_end : 2;
    } else {
      switch_send(r, s, "select");
    }
  }
  if (s->sw_end || (s->sw && !s->sw_count)) {
    switch_end(s, s->sw_end == 1);
  }
  if (s->move_pressed) {
    op_start(s, s->hovered, OP_MOVE, 0);
  }
  if (s->resize_pressed) {
    click_start(s, s->hovered);
  }
  if (s->sweep_pressed) {
    sweep_start(s);
  }
  s->move_pressed = s->resize_pressed = s->sweep_pressed = 0;
  op_manage(s);
  if (!s->layer_focus && (!s->focused || !win_visible(s->focused))) {
    seat_focus(s, top_window(r, out_at(r, s->px, s->py)));
  }
  if (s->layer_clicked) {
    /* river sent that click before the keyboard, so a kitty zone saw it
     * unfocused and kept its split's old pane: the supervisor puts the
     * keyboard on the pane under the pointer */
    s->layer_clicked = 0;
    OUT *out = out_at(r, s->px, s->py);
    if (out && s->layer_focus == LAYER_ON_DEMAND) {
      CTUI_WM_BUF b = {0};
      ctui_wm_buf_printf(&b, "{\"cmd\":\"zone-click\",\"output\":");
      ctui_wm_json_quote(&b, out->name);
      ctui_wm_buf_printf(&b, ",\"x\":%d,\"y\":%d}", s->px - out->box.x,
                         s->py - out->box.y);
      hub_send(r, b.s);
      free(b.s);
    }
  }
}

/* --- the manage and render sequences --- */

static void hub_commands(RWM *r, SEAT *seat) {
  for (int i = 0; i < r->cmd_count; i++) {
    HUBCMD *c = &r->cmds[i];
    if (strcmp(c->action, "exit") == 0) {
      /* the session menu's Log out */
      river_window_manager_v1_exit_session(r->wm);
      continue;
    }
    if (strcmp(c->action, "do") == 0) {
      /* a key action from elsewhere (the window menu, `ctui-wm window`):
       * on window id, focused first, else on the focused window */
      CTUI_WM_RWM_KEY k = {0};
      WIN *on = c->id[0] ? win_by_id(r, c->id) : NULL;
      if (!seat || ctui_wm_rwm_action_parse(c->arg, &k) != 0 ||
          (c->id[0] && (!on || on->closed))) {
        ctui_logf(E_WRN, "[CTUI_WM:RIVER] - can't do \"%s\" on %s\n", c->arg,
                  c->id[0] ? c->id : "the focused window");
        continue;
      }
      if (on) {
        on->minimized = 0;
        seat_focus(seat, on);
      }
      seat_action(seat, &k);
      continue;
    }
    WIN *w = win_by_id(r, c->id);
    if (!w || w->closed) {
      continue;
    }
    int is_focused = seat && seat->focused == w && !w->minimized;
    if (strcmp(c->action, "activate") == 0 ||
        (strcmp(c->action, "toggle") == 0 && !is_focused)) {
      w->minimized = 0;
      w->dirty = 1;
      if (seat) {
        seat_focus(seat, w);
      }
    } else if (strcmp(c->action, "minimize") == 0 ||
               strcmp(c->action, "toggle") == 0) {
      w->minimized = 1;
      w->dirty = 1;
      if (seat && seat->focused == w) {
        seat->focused = NULL;
      }
    } else if (strcmp(c->action, "close") == 0) {
      river_window_v1_close(w->obj);
    } else if (strcmp(c->action, "place") == 0 && c->w > 0 && c->h > 0) {
      OUT *out = NULL;
      for (int k = 0; k < r->out_count; k++) {
        if (!r->outs[k]->removed && strcmp(r->outs[k]->name, c->output) == 0) {
          out = r->outs[k];
        }
      }
      if (!out) {
        continue;
      }
      win_exit_fullscreen(r, w);
      w->out = out;
      w->box = (CTUI_WM_RWM_BOX){out->box.x + c->x, out->box.y + c->y, c->w,
                                 c->h};
      w->center = 0;
      win_float(r, w);
      w->minimized = 0;
      w->dirty = 1;
      if (seat) {
        seat_focus(seat, w);
      }
    }
  }
  r->cmd_count = 0;
}

/* fills its area, or floats again */
static void win_toggle_max(RWM *r, WIN *w) {
  if (w->mode == MODE_TILE) {
    win_float(r, w);
  } else if (w->mode == MODE_FLOAT) {
    win_tile(w, NULL);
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
    win_extents(r, w, &top, &side);
    win_menu(r, w, w->placed_x - side + (int)w->menu_x,
             w->placed_y - top + (int)w->menu_y);
  }
  w->frame_menu = 0;
  if (press == CTUI_WM_RWM_PART_TITLE && w->frame_double) {
    win_toggle_max(r, w);
  } else if (press == CTUI_WM_RWM_PART_TITLE) {
    op_start(seat, w, OP_MOVE, 0);
  } else if (resize) {
    op_start(seat, w, OP_RESIZE, resize);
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
static void win_menu(RWM *r, WIN *w, int x, int y) {
  if (!w || !w->ident || !w->out || w->closed) {
    return;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "{\"cmd\":\"window-menu\",\"id\":");
  ctui_wm_json_quote(&b, w->ident);
  ctui_wm_buf_printf(&b, ",\"output\":");
  ctui_wm_json_quote(&b, w->out->name);
  ctui_wm_buf_printf(&b, ",\"x\":%d,\"y\":%d,\"fullscreen\":%s,"
                         "\"floating\":%s}",
                     x - w->out->box.x, y - w->out->box.y,
                     w->mode == MODE_FULLSCREEN ? "true" : "false",
                     w->mode == MODE_FLOAT ? "true" : "false");
  hub_send(r, b.s);
  free(b.s);
}

/* the frames' callbacks: remembered for the next manage */
static void frame_pressed(void *ctx, void *win, CTUI_WM_RWM_PART part,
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

static void frame_menu(void *ctx, void *win, double x, double y) {
  RWM *r = ctx;
  WIN *w = win;
  w->frame_menu = 1;
  w->menu_x = x, w->menu_y = y;
  river_window_manager_v1_manage_dirty(r->wm);
}

static void frame_clicked(void *ctx, void *win, CTUI_WM_RWM_PART part) {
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
      const CTUI_WM_RWM_MEM *was = w->restoring
                                       ? &w->restore
                                       : ctui_wm_rwm_mem_find(&r->memory,
                                                              w->ident);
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

static void wm_manage_start(void *d, struct river_window_manager_v1 *m) {
  (void)m;
  RWM *r = d;
  for (int i = 0; i < r->out_count;) {
    OUT *o = r->outs[i];
    if (!o->removed) {
      i++;
      continue;
    }
    r->outs[i] = r->outs[--r->out_count];
    OUT *other = out_at(r, 0, 0);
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
      win_destroy(r, r->wins[i]);
    }
  }
  for (int i = r->seat_count - 1; i >= 0; i--) {
    if (r->seats[i]->removed) {
      seat_destroy(r, r->seats[i]);
    }
  }
  SEAT *seat = seat_current(r);
  if (r->outputs_changed && r->ls && r->out_count) {
    river_layer_shell_output_v1_set_default(r->outs[0]->ls);
  }
  for (int i = 0; i < r->win_count; i++) {
    WIN *w = r->wins[i];
    if (w->is_new) {
      win_first_manage(r, w, seat);
      /* a new window gets the focus; the ones a restarted WM inherits
       * don't, the top one keeps it */
      if (seat && r->managed) {
        seat->interacted = w;
      }
    }
    if (w->redecorate) {
      w->redecorate = 0;
      win_decorate(r, w, 0);
    }
    if (!w->out) {
      w->out = out_at(r, 0, 0);
    }
    if (w->restoring) {
      win_restore(r, w);
    }
    win_requests(r, w);
    if (w->req_move || w->req_resize) {
      SEAT *s = river_seat_v1_get_user_data(w->req_move ? w->req_move
                                                         : w->req_resize);
      op_start(s, w, w->req_move ? OP_MOVE : OP_RESIZE, w->req_edges);
      w->req_move = w->req_resize = NULL;
    }
    win_frame_input(r, w, seat);
  }
  hub_commands(r, seat);
  for (int i = 0; i < r->seat_count; i++) {
    seat_manage(r, r->seats[i]);
  }
  for (int i = 0; i < r->win_count; i++) {
    if (r->wins[i]->out) {
      win_propose(r, r->wins[i]);
    }
  }
  r->outputs_changed = 0;
  r->managed = 1;
  river_window_manager_v1_manage_finish(r->wm);
  hub_report(r, seat);
  memory_save(r);
}

static void win_render(RWM *r, WIN *w, int focused) {
  int show = !win_minimized(w);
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
  win_extents(r, w, &top, &side);
  int x, y;
  if (w->mode == MODE_TILE) {
    CTUI_WM_RWM_BOX b = tile_box(r, w);
    x = b.x, y = b.y;
  } else {
    if (w->center) {
      CTUI_WM_RWM_BOX within = w->parent && w->parent->out
                                   ? (CTUI_WM_RWM_BOX){w->parent->placed_x,
                                                       w->parent->placed_y,
                                                       w->parent->w,
                                                       w->parent->h}
                                   : out_area(r, w->out);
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
  int border = w->ssd && r->rules.border > 0 ? focused : -1;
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
  if (win_framed(r, w) && !w->frame) {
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
    };
    memcpy(bar.bg, focused ? r->rules.active : r->rules.inactive, 3);
    ctui_wm_rwm_frame_render(w->frame, win_framed(r, w), w->w, w->h,
                             r->rules.border, &bar);
  }
}

static void wm_render_start(void *d, struct river_window_manager_v1 *m) {
  (void)m;
  RWM *r = d;
  SEAT *seat = seat_current(r);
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

static void wm_unavailable(void *d, struct river_window_manager_v1 *m) {
  (void)m;
  RWM *r = d;
  ctui_logf(E_ERR, "[CTUI_WM:RIVER] - river has a window manager already\n");
  r->finished = 1;
}

static void wm_finished(void *d, struct river_window_manager_v1 *m) {
  (void)m;
  ((RWM *)d)->finished = 1;
}

static void wm_locked(void *d, struct river_window_manager_v1 *m) {
  (void)d, (void)m;
}

static const struct river_window_manager_v1_listener WM = {
    .unavailable = wm_unavailable,
    .finished = wm_finished,
    .manage_start = wm_manage_start,
    .render_start = wm_render_start,
    .session_locked = wm_locked,
    .session_unlocked = wm_locked,
    .window = wm_window,
    .output = wm_output,
    .seat = wm_seat,
};

/* --- setup and the loop --- */

static void reg_global(void *d, struct wl_registry *reg, uint32_t name,
                       const char *iface, uint32_t version) {
  RWM *r = d;
  GLOBAL *grown =
      realloc(r->globals, (size_t)(r->global_count + 1) * sizeof *grown);
  if (grown) {
    r->globals = grown;
    GLOBAL *g = &r->globals[r->global_count++];
    g->name = name;
    g->version = version;
    snprintf(g->iface, sizeof g->iface, "%s", iface);
  }
  if (r->frames) {
    ctui_wm_rwm_frames_global(r->frames, reg, name, iface, version);
  }
  if (r->inputs) {
    ctui_wm_rwm_inputs_global(r->inputs, reg, name, iface, version);
  }
  if (strcmp(iface, river_window_manager_v1_interface.name) == 0 &&
      version >= 4) {
    r->wm = wl_registry_bind(reg, name, &river_window_manager_v1_interface,
                             version < 5 ? version : 5);
  } else if (strcmp(iface, river_xkb_bindings_v1_interface.name) == 0 &&
             version >= 2) {
    r->xkb = wl_registry_bind(reg, name, &river_xkb_bindings_v1_interface,
                              version < 3 ? version : 3);
  } else if (strcmp(iface, river_layer_shell_v1_interface.name) == 0) {
    r->ls = wl_registry_bind(reg, name, &river_layer_shell_v1_interface, 1);
  }
}

static void reg_global_remove(void *d, struct wl_registry *reg,
                              uint32_t name) {
  (void)d, (void)reg, (void)name;
}

static const struct wl_registry_listener REGISTRY = {
    .global = reg_global,
    .global_remove = reg_global_remove,
};

static void reload(RWM *r) {
  char err[512];
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(r->config_path, err, sizeof err);
  if (!cfg) {
    ctui_logf(E_ERR, "[CTUI_WM:RIVER] - reload: %s\n", err);
    return;
  }
  CTUI_WM_RWM_RULES rules;
  if (ctui_wm_rwm_rules_load(cfg, &rules, err, sizeof err) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:RIVER] - reload: %s\n", err);
    ctui_wm_rwm_rules_free(&rules);
    ctui_wm_config_free(cfg);
    return;
  }
  /* the keys point into the old config: rebind before it goes */
  if (r->inputs) {
    ctui_wm_rwm_inputs_set(r->inputs, &rules.input);
  }
  ctui_wm_rwm_rules_free(&r->rules);
  r->rules = rules;
  if (r->own_cfg) {
    ctui_wm_config_free(r->own_cfg);
  }
  r->own_cfg = cfg;
  r->cfg = cfg;
  for (int i = 0; i < r->seat_count; i++) {
    r->seats[i]->rebind = 1;
  }
  for (int i = 0; i < r->win_count; i++) {
    r->wins[i]->border = -2;
    r->wins[i]->redecorate = 1; /* the rules' "frame" may have changed */
  }
  r->outputs_changed = r->restack = 1;
  river_window_manager_v1_manage_dirty(r->wm);
  ctui_logf(E_INF, "[CTUI_WM:RIVER] - config reloaded\n");
}

int ctui_wm_rwm_main(const CTUI_WM_CONFIG *cfg, const char *config_path) {
  static RWM rwm;
  RWM *r = &rwm;
  r->cfg = cfg;
  r->config_path = config_path;
  r->hub_fd = -1;
  char err[512];
  if (ctui_wm_rwm_rules_load(cfg, &r->rules, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-wm wm: %s\n", err);
    ctui_logf(E_ERR, "[CTUI_WM:RIVER] - %s (defaults used)\n", err);
    ctui_wm_rwm_rules_free(&r->rules);
    ctui_wm_rwm_rules_load(NULL, &r->rules, err, sizeof err);
  }
  ssize_t n = readlink("/proc/self/exe", r->self_exe, sizeof r->self_exe - 1);
  r->self_exe[n > 0 ? n : 0] = '\0';

  r->display = wl_display_connect(NULL);
  if (!r->display) {
    fprintf(stderr, "ctui-wm wm: no Wayland compositor\n");
    return 1;
  }
  static const CTUI_WM_RWM_FRAME_CB FRAME_CB = {.press = frame_pressed,
                                                .click = frame_clicked,
                                                .menu = frame_menu};
  r->frames = ctui_wm_rwm_frames_new(r->display, &FRAME_CB, r);
  if (!r->frames) {
    ctui_logf(E_WRN, "[CTUI_WM:RIVER] - no font: windows get no frames\n");
  }
  r->inputs = ctui_wm_rwm_inputs_new(&r->rules.input);
  r->registry = wl_display_get_registry(r->display);
  wl_registry_add_listener(r->registry, &REGISTRY, r);
  wl_display_roundtrip(r->display);
  if (!r->wm || !r->ls) {
    fprintf(stderr, "ctui-wm wm: the compositor isn't river 0.4 (no "
                    "river_window_manager_v1 v4 + river_layer_shell_v1)\n");
    wl_display_disconnect(r->display);
    return 1;
  }
  river_window_manager_v1_add_listener(r->wm, &WM, r);
  char instance[64];
  ctui_wm_rwm_instance(wl_display_get_fd(r->display), instance,
                       sizeof instance);
  ctui_wm_rwm_mem_load(RWM_MEMORY_FILE, instance, &r->memory);

  struct sigaction sa = {.sa_handler = on_signal};
  sigemptyset(&sa.sa_mask);
  sigaction(SIGTERM, &sa, NULL);
  sigaction(SIGINT, &sa, NULL);
  sigaction(SIGHUP, &sa, NULL);
  signal(SIGCHLD, SIG_IGN); /* spawn()'s children reap themselves */
  signal(SIGPIPE, SIG_IGN);

  hub_connect(r);
  ctui_logf(E_INF, "[CTUI_WM:RIVER] - window manager up\n");
  int rc = 0;
  while (!r->finished && !quit_flag) {
    if (reload_flag) {
      reload_flag = 0;
      reload(r);
    }
    while (wl_display_prepare_read(r->display) != 0) {
      if (wl_display_dispatch_pending(r->display) < 0) {
        rc = 1;
        goto done;
      }
    }
    wl_display_flush(r->display);
    struct pollfd pfd[2] = {
        {.fd = wl_display_get_fd(r->display), .events = POLLIN},
        {.fd = r->hub_fd, .events = POLLIN},
    };
    long wait = -1;
    if (r->hub_fd < 0) {
      wait = r->hub_retry_at - now_ms();
      wait = wait < 0 ? 0 : wait;
    }
    int got = poll(pfd, r->hub_fd >= 0 ? 2 : 1, (int)wait);
    if (got < 0) {
      wl_display_cancel_read(r->display);
      if (errno == EINTR) {
        continue;
      }
      rc = 1;
      break;
    }
    if (pfd[0].revents & (POLLIN | POLLERR | POLLHUP)) {
      if (wl_display_read_events(r->display) < 0) {
        ctui_logf(E_ERR, "[CTUI_WM:RIVER] - lost the compositor\n");
        rc = 1;
        break;
      }
    } else {
      wl_display_cancel_read(r->display);
    }
    if (wl_display_dispatch_pending(r->display) < 0) {
      ctui_logf(E_ERR, "[CTUI_WM:RIVER] - protocol error %d\n",
                wl_display_get_error(r->display));
      rc = 1;
      break;
    }
    if (r->hub_fd >= 0 && (pfd[1].revents & (POLLIN | POLLERR | POLLHUP))) {
      hub_read(r);
    }
    if (r->hub_fd < 0 && now_ms() >= r->hub_retry_at) {
      hub_connect(r);
      if (r->hub_fd >= 0) {
        /* the fresh hub gets every window */
        river_window_manager_v1_manage_dirty(r->wm);
      }
    }
  }
done:
  ctui_logf(E_INF, "[CTUI_WM:RIVER] - window manager down\n");
  hub_close(r);
  for (int i = 0; i < r->win_count; i++) {
    ctui_wm_rwm_frame_free(r->wins[i]->frame);
    r->wins[i]->frame = NULL;
  }
  ctui_wm_rwm_frames_free(r->frames);
  ctui_wm_rwm_inputs_free(r->inputs);
  wl_display_disconnect(r->display);
  ctui_wm_rwm_rules_free(&r->rules);
  ctui_wm_rwm_mem_clear(&r->memory);
  free(r->mem_saved);
  if (r->own_cfg) {
    ctui_wm_config_free(r->own_cfg);
  }
  return rc;
}
