#ifndef CTUI_WM_RWM_INTERNAL_H
#define CTUI_WM_RWM_INTERNAL_H

/* The river window manager's state, shared between its translation units
 * (rwm.c and rwm_*.c, one per concern). Private: nothing else includes
 * this; the public side is rwm.h. */

#include "rwm.h"

#include "frame.h"
#include "input.h"
#include "memory.h"
#include "river-layer-shell-v1-client-protocol.h"
#include "river-window-management-v1-client-protocol.h"
#include "river-xkb-bindings-v1-client-protocol.h"
#include "rules.h"

#include "ctui.h"

#include <stdint.h>
#include <wayland-client.h>

#define RWM_PENDING 8 /* key actions queued per seat between manages */
#define RWM_HUB_QUEUE 16
#define LAYER_EXCLUSIVE 1
#define LAYER_ON_DEMAND 2
#define SWEEP_MIN 32        /* px: a smaller sweep is a slip, not a box */
#define SWEEP_WAIT_MS 10000 /* how long a swept box waits for its window */
#define CLICK_SLOP 4        /* px a click (OP_CLICK, OP_GRAB) may move */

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
  char *icon; /* its app icon (the supervisor's filtered PNG); NULL = none */
  int pid;
  WIN *parent;
  int min_w, min_h, max_w, max_h;
  uint32_t deco;
  int w, h; /* what river says it is (0 until the first dimensions) */
  OUT *out;
  MODE mode;
  MODE before_fs;      /* the mode a fullscreen one goes back to */
  char zone[64];       /* a tiled one fills this zone instead of the area */
  CTUI_WM_RWM_BOX box; /* a floating one's place; a tiled one's target */
  int center;          /* float: center it once its size is known */
  int proposed_w, proposed_h, placed_x, placed_y, fs_sent;
  /* the border colors last sent: 1 active, 0 not, -1 none, -2 resend */
  int border;
  int is_new, closed, minimized, shown, ssd;
  int redecorate;     /* CSD or ours again, next manage: a new hint, a reload */
  int reported;       /* the hub has it */
  int dirty;          /* the hub's copy is stale */
  unsigned focus_seq; /* RWM's focus_seq when it last got the focus */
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
 * menu if it's let go first. OP_GRAB: a move's press on a tiled window:
 * the move (floating it) once the pointer moves, nothing if let go first
 * -- a click on the title only focuses, two are a double click */
typedef enum { OP_NONE, OP_MOVE, OP_RESIZE, OP_SWEEP, OP_CLICK, OP_GRAB } OP;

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
  /* an on-demand layer surface lost the keyboard to nobody (it unmapped):
   * the next manage gives it back (ctui_wm_rwm_seat_manage) */
  int layer_lost;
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
  /* Alt+Tab: the windows being switched through (most recent first; NULL
   * is the terminal zone, RWM's term), the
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
  int managed;      /* a manage sequence ran: later windows are really new */
  char active[48];  /* the id the hub was last told is active */
  int layer_told;   /* ... and whether a layer surface has the keyboard */
  /* the terminal zone, from the supervisor ({"wm":"terminal"}): its name
   * ("" = none running), whether it has the keyboard, and focus_seq when
   * it last got it -- an Alt+Tab entry between the windows focused before
   * and after it. focus_seq counts focus changes */
  char term[48];
  int term_focused;
  unsigned term_seq, focus_seq;
  /* a ctui-term zone has the keyboard ({"wm":"panes"}): its panes take
   * super+shift+arrow, as the terminal zone's do */
  int panes_focused;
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
  char *mem_saved;            /* the file's text as last written */
  CTUI_WM_RWM_FRAMES *frames; /* NULL: no font */
  CTUI_WM_RWM_INPUTS *inputs; /* NULL: out of memory */
};

/* in the WM's cwd, its state dir */
#define RWM_MEMORY_FILE "windows.json"

/* rwm.c */
long ctui_wm_rwm_now_ms(void); /* monotonic */
void ctui_wm_rwm_set_str(char **field, const char *text);

/* rwm_hub.c: the hub connection */
void ctui_wm_rwm_hub_close(RWM *rwm);
void ctui_wm_rwm_hub_send(RWM *rwm, const char *line);
void ctui_wm_rwm_hub_connect(RWM *rwm);
WIN *ctui_wm_rwm_win_by_id(RWM *rwm, const char *id);
void ctui_wm_rwm_hub_read(RWM *rwm);
void ctui_wm_rwm_hub_report(RWM *rwm, SEAT *seat);
void ctui_wm_rwm_hub_removed(RWM *rwm, WIN *win);
void ctui_wm_rwm_hub_commands(RWM *rwm, SEAT *seat);

/* rwm_output.c */
void ctui_wm_rwm_wm_output(void *ctx, struct river_window_manager_v1 *manager,
                           struct river_output_v1 *obj);
OUT *ctui_wm_rwm_out_at(RWM *rwm, int x, int y);
CTUI_WM_RWM_BOX ctui_wm_rwm_out_area(RWM *rwm, OUT *out);

/* rwm_window.c */
void ctui_wm_rwm_wm_window(void *ctx, struct river_window_manager_v1 *manager,
                           struct river_window_v1 *obj);
void ctui_wm_rwm_win_raise(RWM *rwm, WIN *win);
void ctui_wm_rwm_win_lower(RWM *rwm, WIN *win);
int ctui_wm_rwm_win_minimized(const WIN *win);
int ctui_wm_rwm_win_visible(const WIN *win);
void ctui_wm_rwm_win_destroy(RWM *rwm, WIN *win);
int ctui_wm_rwm_win_framed(RWM *rwm, WIN *win);
void ctui_wm_rwm_win_extents(RWM *rwm, WIN *win, int *top, int *side);
int ctui_wm_rwm_frame_border(RWM *rwm);
CTUI_WM_RWM_BOX ctui_wm_rwm_tile_box(RWM *rwm, WIN *win);
void ctui_wm_rwm_win_float(RWM *rwm, WIN *win);
void ctui_wm_rwm_win_tile(WIN *win, const char *zone);
void ctui_wm_rwm_win_fullscreen(WIN *win, OUT *out);
void ctui_wm_rwm_win_exit_fullscreen(RWM *rwm, WIN *win);
void ctui_wm_rwm_win_propose(RWM *rwm, WIN *win);
OUT *ctui_wm_rwm_next_output(RWM *rwm, OUT *out);
/* the output lying from `out` towards (dx, dy) (ctui_wm_rwm_box_toward()),
 * NULL if none */
OUT *ctui_wm_rwm_output_toward(RWM *rwm, OUT *out, int dx, int dy);
void ctui_wm_rwm_win_to_output(RWM *rwm, WIN *win, OUT *out);
void ctui_wm_rwm_win_decorate(RWM *rwm, WIN *win, int first);
void ctui_wm_rwm_win_first_manage(RWM *rwm, WIN *win, SEAT *seat);
void ctui_wm_rwm_win_restore(RWM *rwm, WIN *win);
void ctui_wm_rwm_win_requests(RWM *rwm, WIN *win);

/* rwm_seat.c */
void ctui_wm_rwm_op_start(SEAT *seat, WIN *win, OP op, uint32_t edges);
void ctui_wm_rwm_wm_seat(void *ctx, struct river_window_manager_v1 *manager,
                         struct river_seat_v1 *obj);
void ctui_wm_rwm_seat_destroy(RWM *rwm, SEAT *seat);
SEAT *ctui_wm_rwm_seat_current(RWM *rwm);
void ctui_wm_rwm_seat_focus(SEAT *seat, WIN *win);
void ctui_wm_rwm_spawn(RWM *rwm, const char *cmd);
void ctui_wm_rwm_seat_manage(RWM *rwm, SEAT *seat);

/* rwm_action.c */
void ctui_wm_rwm_switch_send(RWM *rwm, SEAT *seat, const char *action);
void ctui_wm_rwm_switch_end(SEAT *seat, int focus);
void ctui_wm_rwm_seat_action(SEAT *seat, const CTUI_WM_RWM_KEY *key);

/* rwm_manage.c */
void ctui_wm_rwm_win_menu(RWM *rwm, WIN *win, int x, int y);
void ctui_wm_rwm_frame_pressed(void *ctx, void *win, CTUI_WM_RWM_PART part,
                               uint32_t edges, int double_click);
void ctui_wm_rwm_frame_menu(void *ctx, void *win, double x, double y);
void ctui_wm_rwm_frame_clicked(void *ctx, void *win, CTUI_WM_RWM_PART part);
void ctui_wm_rwm_wm_manage_start(void *ctx,
                                 struct river_window_manager_v1 *manager);
void ctui_wm_rwm_wm_render_start(void *ctx,
                                 struct river_window_manager_v1 *manager);

#endif
