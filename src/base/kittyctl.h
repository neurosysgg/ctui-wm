#ifndef CTUI_WM_KITTYCTL_H
#define CTUI_WM_KITTYCTL_H

#include "json/json.h"

/* A kitty remote-control client, speaking the wire protocol directly (no
 * `kitten @` subprocess): each call opens the unix socket, writes one
 * ESC P @kitty-cmd {"cmd", "version", "payload", ...} ESC \ request and,
 * unless it's fire-and-forget, blocks (bounded) for the reply in the same
 * framing. Payload keys are the kitty option names with dashes turned
 * into underscores; anything left out takes kitty's own default. One
 * connection per call, like `kitten @` -- calls are rare (a keypress, a
 * click), so there's no connection state to keep. */

typedef struct {
  char path[108]; /* sun_path; a leading '@' means the abstract namespace */
  int self_id;    /* our own kitty window id (KITTY_WINDOW_ID), 0 = none */
} CTUI_WM_KITTY;

/* fills `kitty` from $KITTY_LISTEN_ON ("unix:/path" or "unix:@name") and
 * $KITTY_WINDOW_ID; -1 if there's no usable socket */
int ctui_wm_kitty_from_env(CTUI_WM_KITTY *kitty);

/* sends cmd with payload (a JSON object literal, or NULL). With data !=
 * NULL, waits for the reply and hands back its "data" member (NULL if the
 * reply had none; free with ctui_json_free()); with data == NULL the
 * request is sent as no_response. 0 on success, -1 on a transport error or
 * an {"ok": false} reply (both logged). */
int ctui_wm_kitty_call(const CTUI_WM_KITTY *kitty, const char *cmd,
                       const char *payload, CTUI_JSON **data);

/* one payload field, typed as kitty's protocol_spec types it: 's' str
 * (and choices), 'b' bool, 'i' int, 'f' float, 'l' list.str (a
 * NULL-terminated array), 'd' dict.spacing (four paddings, pt: top,
 * right, bottom, left) */
typedef struct {
  const char *name;
  char type;
  const char *s;
  long i; /* also a bool */
  double f;
  const char *const *l;
  const double *d;
} CTUI_WM_KITTY_FIELD;

#define CTUI_WM_KF_STR(key, value) {.name = (key), .type = 's', .s = (value)}
#define CTUI_WM_KF_BOOL(key, value) {.name = (key), .type = 'b', .i = (value)}
#define CTUI_WM_KF_INT(key, value) {.name = (key), .type = 'i', .i = (value)}
#define CTUI_WM_KF_FLOAT(key, value) {.name = (key), .type = 'f', .f = (value)}
#define CTUI_WM_KF_LIST(key, value) {.name = (key), .type = 'l', .l = (value)}
#define CTUI_WM_KF_SPACING(key, value)                                         \
  {.name = (key), .type = 'd', .d = (value)}

/* cmd's payload from its fields, as a JSON object appended to out, in the
 * given order: 0, or -1 (logged) when kitty's spec for cmd has no such
 * field, gives it another type, or doesn't list the value among its
 * choices. The spec is kittyctl.c's RC_SPECS: kitty's own protocol_spec
 * lines for the fields ctui-wm sends (tools/check_kitty_rc.py compares
 * them with the kitty installed, and sends every command to a real one). */
int ctui_wm_kitty_payload(const char *cmd, const CTUI_WM_KITTY_FIELD *field,
                          int count, CTUI_BUF *out);

/* ctui_wm_kitty_call() with the payload built from fields (`count` of them;
 * count = 0: no payload). -1 without sending when the payload is refused. */
int ctui_wm_kitty_send(const CTUI_WM_KITTY *kitty, const char *cmd,
                       const CTUI_WM_KITTY_FIELD *field, int count,
                       CTUI_JSON **data);

/* the spec of each command ctui-wm sends, NULL after the last: pairs of
 * (command, space-separated protocol_spec field definitions) -- for the
 * tests and the drift check */
extern const char *const ctui_wm_kitty_rc_specs[];

/* `ls` for our own kitty instance, parsed: an array of OS windows. NULL on
 * failure. */
CTUI_JSON *ctui_wm_kitty_ls(const CTUI_WM_KITTY *kitty);

typedef struct {
  const char *type;     /* "window" (default), "tab" or "os-panel" */
  const char *location; /* "hsplit", "vsplit", ... NULL = kitty default */
  double bias;          /* 0 = kitty default */
  int next_to;          /* window id to place relative to, 0 = active */
  int tab;              /* tab id to open the window in, 0 = the active one */
  int keep_focus;
  const char *cwd;
  const char *var;         /* one "name=value" user var, or NULL */
  const char *const *env;  /* NULL-terminated "NAME=value" list, or NULL */
  const char *const *args; /* NULL-terminated argv, NULL = the shell */
  /* type "os-panel": NULL-terminated `kitten panel` settings without the
   * dashes ("edge=none", "lines=4", ...) -- a new layer-shell surface
   * hosted by this kitty process, for a fraction of a new panel's memory */
  const char *const *os_panel;
  /* type "os-panel"/"os-window": the window class -- for an os-panel
   * that's its layer-shell namespace, which KWin types the surface by
   * ("notification", "on-screen-display", ...). The os_panel "app-id"
   * setting is ignored there. */
  const char *os_window_class;
} CTUI_WM_LAUNCH;

/* launches a window/tab; returns the new window's id, or -1. Every value
 * in spec is literal: kitty expands $VAR in --env values ($$ escapes it)
 * and in --cwd (no escape), so env values are escaped, and a cwd holding
 * a '$' is entered by an sh wrapper around args instead. */
int ctui_wm_kitty_launch(const CTUI_WM_KITTY *kitty,
                         const CTUI_WM_LAUNCH *spec);

/* the launch command's payload for spec, appended to `buf` (for the tests):
 * 0, or -1 when a field is refused (ctui_wm_kitty_payload()) */
int ctui_wm_kitty_launch_payload(const CTUI_WM_LAUNCH *spec, CTUI_BUF *buf);

/* cmd with a {"match": "<what>:<id>"} payload -- focus-window, focus-tab,
 * close-window, close-tab. wait = 0 fires and forgets. */
int ctui_wm_kitty_match(const CTUI_WM_KITTY *kitty, const char *cmd,
                        const char *what, int id, int wait);

/* grows (increment > 0) or shrinks window_id by increment cells along
 * "vertical"/"horizontal" */
int ctui_wm_kitty_resize(const CTUI_WM_KITTY *kitty, int window_id,
                         const char *axis, int increment);

/* changes only the given `kitten panel` settings (NULL-terminated, e.g.
 * "lines=12") of the os-panel holding window_id; kitty applies it async */
int ctui_wm_kitty_panel_set(const CTUI_WM_KITTY *kitty, int window_id,
                            const char *const *settings);

/* an os-panel's own settings ("lines=12", ...) for the panel this process
 * runs in: kitty's window from the env (k, ctui_wm_kitty_from_env()'s), or
 * where the hook sends them instead -- a popup on ctui-host, over its link
 * (zone/overlay.c). ctui_wm_panel_mine(): 1 when there's such a panel */
typedef int (*CTUI_WM_PANEL_FN)(const char *const *settings);
void ctui_wm_panel_hook(CTUI_WM_PANEL_FN fn);
int ctui_wm_panel_mine(const CTUI_WM_KITTY *kitty);
/* 0, or -1 */
int ctui_wm_panel_set(const CTUI_WM_KITTY *kitty, const char *const *settings);

/* runs a mappable action ("layout_action move_to_screen_edge top") on
 * window_id */
int ctui_wm_kitty_action(const CTUI_WM_KITTY *kitty, int window_id,
                         const char *action);

/* window_id's padding, in pt: top, right, bottom, left (kitty's
 * set-spacing; the grid shrinks to fit, the program gets a SIGWINCH) */
int ctui_wm_kitty_set_padding(const CTUI_WM_KITTY *kitty, int window_id,
                              const double pad[4]);

/* sets one "name=value" user var on window_id (0: the active window) */
int ctui_wm_kitty_set_var(const CTUI_WM_KITTY *kitty, int window_id,
                          const char *var);

/* png (len bytes) as the background image of window_id's OS window,
 * padding and all, laid out as layout says ("tiled": at its own size
 * from the top-left, repeated across); 0, or -1 */
int ctui_wm_kitty_set_background(const CTUI_WM_KITTY *kitty, int window_id,
                                 const unsigned char *png, size_t len,
                                 const char *layout);

/* the kitty we run in (KITTY_LISTEN_ON): its color8, the colour popups'
 * frames default to. 0, or -1 */
int ctui_wm_kitty_color8(unsigned char rgb[3]);

#endif
