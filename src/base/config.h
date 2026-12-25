#ifndef CTUI_WM_CONFIG_H
#define CTUI_WM_CONFIG_H

#include "json/json.h"

#include "widgets/style.h" /* ctui's */

#include <stddef.h>

/* ctui-wm's configuration model: screens -> zones -> content. A zone is a
 * rectangle on one output, drawn as its own layer-shell surface (an
 * os-panel of a shared kitty, or a `kitten panel` of its own); its
 * content is a widget tree built by zone/build.c. See HISTORY.md's
 * Architecture section and config.example.json. */

/* "28px" / "28" (px) or "17%" (of the output's logical size) */
typedef struct {
  double value;
  int percent;
} CTUI_WM_LEN;

typedef enum {
  CTUI_WM_EDGE_NONE, /* free rect: x/y/w/h */
  CTUI_WM_EDGE_TOP,  /* full width, height h */
  CTUI_WM_EDGE_BOTTOM,
  CTUI_WM_EDGE_LEFT, /* full height, width w */
  CTUI_WM_EDGE_RIGHT,
} CTUI_WM_EDGE;

/* one monitor's settings, from the top-level "outputs" object: what the
 * supervisor applies through wlr-output-management (compositor/outman.h)
 * at start, on a reload and when monitors come and go */
typedef struct {
  const char *name;  /* the connector, "DP-1"; points into the config */
  int enabled;       /* 0: turned off */
  int width, height; /* "mode": 0 = the one it has */
  int refresh;       /* mHz; 0 = the best of that size */
  int has_pos, x, y; /* the position in the layout, logical px */
  double scale;      /* 0 = the one it has */
  int transform;     /* wl_output's transform, -1 = the one it has */
  int adaptive_sync; /* -1 = as it is, 0 off, 1 on */
} CTUI_WM_OUTPUT_CFG;

/* "outputs" "NAME" `object` into out (name pointing at name): 0, or -1 with why
 * in err */
int ctui_wm_output_cfg_parse(const CTUI_JSON *object, const char *name,
                             CTUI_WM_OUTPUT_CFG *out, char *err,
                             size_t err_cap);
/* wl_output's transform by the config's name ("normal", "90", ...,
 * "flipped-270"): the enum, or -1 */
int ctui_wm_transform_parse(const char *name);
/* and back: the config's name for `transform`, "normal" for anything else */
const char *ctui_wm_transform_name(int transform);

typedef struct {
  const char *name;
  CTUI_WM_EDGE edge;
  CTUI_WM_LEN x, y, w, h;
  const char *layer;        /* background | bottom | top | overlay */
  int reserve;              /* exclusive zone; edge-anchored zones only */
  const char *type;         /* desktop | dock | normal: what KWin treats the
                             * surface as (layer-shell namespace). Show Desktop
                             * hides "normal" ones. Default: desktop below
                             * windows, dock above them */
  const CTUI_JSON *content; /* {"widget": ..., settings...} */
  const CTUI_JSON *kitty;   /* optional {"option": value} -> -o */
  /* "padding": room between the zone's edges and its cells, in pt like
   * kitty's window_padding_width: a number (every side) or {"top",
   * "right", "bottom", "left"}. The zone sets it on its own kitty window
   * (the shared kitty's options are every shared zone's). NULL = none */
  const CTUI_JSON *padding;
  double pad[4]; /* top, right, bottom, left */
  int backdrop;  /* the screen's "backdrop" (content = its settings, no
                  * "widget"): the whole output on the background layer,
                  * zone borders drawn in the gaps (widgets/backdrop.h) */
  int shared;    /* an os-panel in a kitty shared with the other shared zones
                  * that have the same "kitty" options (~4 MB), instead of a
                  * `kitten panel` of its own (~80 MB). Default: on, except
                  * for terminal zones, which can't */
  int ctui;      /* "renderer": "ctui": a layer surface of ctui-host's
                  * (apps/host/, notes/kittyless.md), painted by ctui's
                  * Vulkan backend and linked to the zone by ctui's
                  * src/link/, instead of an os-panel in a shared kitty.
                  * A shared zone's default (session 337; "renderer":
                  * "kitty" keeps it in the shared kitty), and a
                  * terminal's on request (ctui-term) */
  int terminal;  /* its content is the "terminal" widget: kitty's terminal
                  * zone, or with ctui set ctui-term on a surface of
                  * ctui-host's (notes/terminal.md t2e) */
  int windows;   /* "windows": under river (the river plugin's WM), GUI
                  * windows on this screen fill this zone's rect instead of
                  * the whole output */
  int face;      /* "face": in a look, the zone is a bar of its face
                  * (zone/zone.c): raised along the edges facing the
                  * screen, its kitty's colours the face and the look's
                  * text. Default: on for an edge zone; never a terminal */
} CTUI_WM_ZONE;

typedef struct {
  const char *name;  /* output name, e.g. "DP-1" */
  int width, height; /* logical px from "size": "WxH", 0 = ask the
                      * compositor (outputs.c) */
  CTUI_WM_ZONE *zones;
  int zone_count;
} CTUI_WM_SCREEN;

/* the top-level "notifications" object: present = ctui-wm runs the
 * notification server (notify.h) */
typedef struct {
  int enabled;
  const char *screen; /* where popups go; NULL = the first configured
                       * screen that has a running zone */
  CTUI_WM_LEN width;  /* popup width, default 420px */
  CTUI_WM_LEN margin; /* popup distance from the top-right corner, 12px */
  int timeout_ms;     /* default popup time, 5000 */
  int history;        /* notes kept, 50 */
  const CTUI_JSON *settings; /* the whole object, for the popup widget */
} CTUI_WM_NOTIFY_CFG;

/* the top-level "osd" object: present = ctui-wm shows the on-screen
 * display (osd.h) */
typedef struct {
  int enabled;
  const char *screen;        /* NULL = the first screen with a running zone */
  CTUI_WM_LEN width;         /* 400px */
  CTUI_WM_LEN margin;        /* distance from the bottom, 12% */
  int timeout_ms;            /* 1500 */
  const CTUI_JSON *settings; /* the whole object, for the osd widget */
  /* "volume": show volume and microphone changes without being asked
   * (nothing calls the OSD outside KDE): 1, 0, or -1 = unless the desktop
   * is KDE ($XDG_CURRENT_DESKTOP), whose plasma-pa asks */
  int volume;
} CTUI_WM_OSD_CFG;

/* a top-level "clipboard" object: keep a clipboard history (clipboard.h)
 * and show its popup (Meta+V) on request */
typedef struct {
  int enabled;
  int history;        /* entries kept, 50 */
  int save;           /* keep the history across restarts, on */
  const char *screen; /* where the popup goes; NULL = the first screen with
                         a running zone */
  CTUI_WM_LEN width;  /* popup width, 600px */
  int lines;          /* popup height in rows, 16 */
  const CTUI_JSON *settings; /* the whole object, for the popup widget */
} CTUI_WM_CLIPBOARD_CFG;

/* a top-level "launcher" object: the launcher popup (launcher.h) on
 * request, and pinned apps in the tasks row */
typedef struct {
  int enabled;
  const char *screen; /* where the popup goes; NULL = the first screen with
                         a running zone */
  CTUI_WM_LEN width;  /* popup width, 720px */
  int lines;          /* popup height in rows, 14 */
  /* "SCREEN/ZONE": the terminal zone shift+Enter opens tabs in and
   * ctrl+Enter moves windows into; NULL = the "terminal" zone */
  const char *zone;
  const char **pinned; /* app ids, NULL-terminated (never NULL itself) */
  /* "actions": {"<app id>": [{"name", "exec"}]}: the user's own entries in
   * an app's menu in the tasks row, after its desktop file's; NULL = none */
  const CTUI_JSON *actions;
  int history;               /* entries kept, 200 */
  const CTUI_JSON *settings; /* the whole object, for the popup widget */
} CTUI_WM_LAUNCHER_CFG;

/* a top-level "dial" object (notes/dial.md, docs/dial.md): ctui-dial, the
 * screen a blank tab of the ctui-term zone opens onto. A tile is one of
 * {"dir"}, {"app"} or {"run"} (a command line, "dir" its folder), with an
 * optional "label". */
typedef enum {
  CTUI_WM_DIAL_DIR,       /* a shell in dir */
  CTUI_WM_DIAL_APP,       /* the desktop entry app */
  CTUI_WM_DIAL_RUN,       /* the line run in a shell in dir (NULL: home) */
  CTUI_WM_DIAL_WORKSPACE, /* workspaces[ws]: its tab laid out (below) */
} CTUI_WM_DIAL_KIND;

typedef struct {
  CTUI_WM_DIAL_KIND kind;
  const char *label; /* NULL: made from the rest */
  const char *dir, *app, *run;
  int ws;
} CTUI_WM_DIAL_TILE;

#define CTUI_WM_DIAL_TILES 20

/* "workspaces": [{"name", "layout", "panes": [{"run"?, "dir"?}, ...]}]:
 * the tab split into a ctui-term preset (halves, stack, 55/27.5, quad),
 * its panes in the preset's order -- the dial's own first -- each running
 * "run" (none: a shell) in "dir": a path, "ask" (picked when it starts,
 * from the first asking pane's program's folders and the recent ones),
 * none: the asked folder if one is, else where the dial is. Each is a
 * tile after the pinned ones. */
#define CTUI_WM_DIAL_WORKSPACES 8
#define CTUI_WM_DIAL_WS_PANES 4

typedef struct {
  const char *name, *layout;
  struct {
    const char *run, *dir;
  } panes[CTUI_WM_DIAL_WS_PANES];
  int pane_count;
  int asks; /* a pane's "dir" is "ask" */
} CTUI_WM_DIAL_WS;

typedef struct {
  int enabled;
  CTUI_WM_DIAL_TILE tiles[CTUI_WM_DIAL_TILES];
  int tile_count;
  CTUI_WM_DIAL_WS workspaces[CTUI_WM_DIAL_WORKSPACES];
  int ws_count;
  int recent; /* directories listed, 8 */
  /* "on_exit": "dial": a pane whose shell ends shows the dial again
   * (ctui-term's --on-exit=blank), "close" (the default) closes it */
  int on_exit_dial;
} CTUI_WM_DIAL_CFG;

/* the top-level "agents" object: which of the agents run -- the questions
 * NetworkManager, bluez and polkit ask the user (prompt.h) -- and the
 * prompt popup they ask through. Each is off unless set: under KDE,
 * plasma-nm, bluedevil and polkit-kde-agent do the same job. */
typedef struct {
  int network;        /* "network": NM's secret agent (nmagent.h) */
  int bluetooth;      /* "bluetooth": bluez's pairing agent (btagent.h) */
  int polkit;         /* "polkit": polkit's authentication agent (pkagent.h) */
  const char *screen; /* where the popup goes; NULL = the first screen with
                         a running zone */
  CTUI_WM_LEN width;  /* popup width, 520px */
  int lines;          /* the popup's first height in rows (it then fits
                         itself to the question), 8 */
  int max_lines;      /* the most it grows to, 20 */
  const CTUI_JSON *settings; /* the whole object, for its colors */
} CTUI_WM_AGENTS_CFG;

/* the frame's content inset (widgets/frame.h): the border ring plus a
 * column of padding on each side, so the line has about the same room
 * across as down. Here because the popups' sizes below follow from it */
#define CTUI_WM_FRAME_MARGIN ((CTUI_MARGIN){1, 2, 1, 2})

/* the top-level "popups" object: the frame around every overlay
 * (widgets/frame.h) */
typedef struct {
  int border;           /* "border": draw it, true */
  int rounded;          /* "rounded": round its corners, false */
  int has_rgb;          /* "color" given; else the kitty's color8 */
  unsigned char rgb[3]; /* "color": "#rrggbb" */
  /* what the frame adds around a popup's content (0 without a border):
   * the supervisor makes each overlay this much larger */
  int rows, cols;
} CTUI_WM_POPUPS_CFG;

/* "idle": what an idle session does off KDE (idle.h); powerdevil does it
 * on KDE */
typedef struct {
  int enabled;
  /* seconds without input until the screen locks, the monitors go off, the
   * machine suspends; 0 = never */
  int lock_s, screen_off_s, suspend_s;
  /* the screen locker, NULL-terminated argv ("swaylock -f": it forks once
   * the screen is locked); NULL = our own, `ctui-wm lock` */
  const char **lock_command;
  int lock_before_sleep;     /* lock (and hold sleep until it is) first */
  const CTUI_JSON *settings; /* the whole object, to spot a change */
} CTUI_WM_IDLE_CFG;

/* "lock": the lock screen (`ctui-wm lock`, lock.h) */
typedef struct {
  const char *font;         /* fontconfig family; NULL = kitty's font_family */
  double size;              /* points; 0 = kitty's font_size, else 11 */
  const char *clock, *date; /* strftime(); NULL = the widget's own */
  const char *pam_service;  /* NULL = "ctui-wm-lock" */
  const char *screen;       /* the output with the field; NULL = every one */
} CTUI_WM_LOCK_CFG;

typedef struct {
  CTUI_JSON *doc; /* owns every string/pointer above */
  CTUI_WM_NOTIFY_CFG notifications;
  int tray; /* a top-level "tray" object: be a system tray host (tray.h) */
  const CTUI_JSON *tray_menu; /* its "menu" object (the popup's colors) */
  CTUI_WM_OSD_CFG osd;
  /* a top-level "windows" object: follow the windows (windows.h), through
   * its "backend": "auto" (wlr where the compositor offers it, else
   * kwin), "kwin", "wlr" or "river" (river's window manager: ctui-wm's
   * own, the river plugin, `ctui-wm wm`) */
  int windows;
  const char *windows_backend;
  int media;   /* a top-level "media" object: follow MPRIS players (media.h) */
  int volume;  /* a top-level "volume" object: follow audio (volume.h) */
  int network; /* a top-level "network" object: follow NM (network.h) */
  int vpn;     /* a top-level "vpn" object: follow Mullvad (vpn.h) */
  int battery; /* a top-level "battery" object: follow UPower (battery.h) */
  int bluetooth; /* a top-level "bluetooth" object: follow bluez */
  /* a top-level "devices" object: follow UDisks2 (devices.h); its "all"
   * lists fixed disks' filesystems too */
  int devices, devices_all;
  /* "automount": mount what's plugged in (off: KDE's kded does it, if
   * wanted) */
  int devices_automount;
  /* a top-level "files" object: ctui-files as the desktop's file manager.
   * "manager": own org.freedesktop.FileManager1 ("show in folder");
   * "chooser": the file chooser portal backend (both off unless set) */
  int files_manager, files_chooser;
  CTUI_WM_CLIPBOARD_CFG clipboard;
  CTUI_WM_IDLE_CFG idle;
  CTUI_WM_LOCK_CFG lock;
  CTUI_WM_LAUNCHER_CFG launcher;
  CTUI_WM_DIAL_CFG dial;
  CTUI_WM_AGENTS_CFG agents;
  /* a top-level "docs" object's "viewer": the command `ctui-wm docs`
   * opens a page with (docs.h); NULL = the first one installed */
  const char *docs_viewer;
  CTUI_WM_POPUPS_CFG popups;
  /* the top-level "wm" object, read by the river plugin (its keys,
   * borders, padding: plugins/river/rules.h); NULL = its defaults */
  const CTUI_JSON *wm;
  /* the top-level "lights" object: smart lights, run by the wiz plugin's
   * service (plugins/wiz/wiz.h) as brightness rows; NULL = none */
  const CTUI_JSON *lights;
  /* the top-level "remote" object: the phone's HTTPS server, ctui-remote
   * (a process of its own, which reads it: apps/remote/remote.h); NULL =
   * none */
  const CTUI_JSON *remote;
  /* the top-level "nodes" object: control nodes, the shell's state and
   * actions as files (ctui-nodefs; docs/nodes.md): "mount" (a directory,
   * default $XDG_RUNTIME_DIR/nodes), "daemon" (false: one runs already);
   * NULL = none */
  const CTUI_JSON *nodes;
  /* the top-level "mouse" object: Logitech mice (sensitivity, report
   * rate), run by the hidpp plugin's service (plugins/hidpp/hidpp.h) as
   * the battery widget's extras; NULL = none */
  const CTUI_JSON *mouse;
  /* the top-level "keyboard" object: the SteelSeries Apex Pro's OLED and
   * colours, run by the apex plugin's service (plugins/apex/apex.h);
   * NULL = none */
  const CTUI_JSON *keyboard;
  /* the top-level "look": how drawn controls look (look/lookconf.h, which
   * checks it: base can't); NULL = none, the widgets draw text */
  const CTUI_JSON *look;
  /* the top-level "start": the start menu's items (checked by `ctui-wm
   * check`, the supervisor's super_start.c); NULL = the default menu */
  const CTUI_JSON *start;
  /* the top-level "screenshot" object: where shots go, autosave, the
   * programs that select and capture (read by the shot plugin and the
   * supervisor); NULL = the defaults */
  const CTUI_JSON *screenshot;
  /* the top-level "vms" object: ctui-vms' connection and viewers
   * (apps/vms/viewer.h); NULL = its defaults */
  const CTUI_JSON *vms;
  /* the top-level "top" object: ctui-top's tick ("every_ms"), its
   * boxes ("boxes": "cpu", "mem", "net", "procs", "gpu") and the process
   * table's order ("sort"); NULL = its defaults */
  const CTUI_JSON *top;
  /* the top-level "git" object: ctui-git's repos ("scan", "depth",
   * "repos"); NULL = its defaults */
  const CTUI_JSON *git;
  /* the top-level "outputs": each monitor's mode, position, scale, ...,
   * applied by the supervisor (compositor/outman.h); none = the
   * compositor's own */
  CTUI_WM_OUTPUT_CFG *outputs;
  int output_count;
  /* the top-level "apps" object: the built-in apps' colours (their
   * CTUI_STYLE, over ctui_style_default; src/app/appshell.h) */
  CTUI_STYLE apps_style;
  /* "apps": {"ui_nodes": true}: they publish ctui's ui/ control nodes
   * (node/ui.h), as $CTUI_UI_NODES=1 does */
  int apps_ui_nodes;
  CTUI_WM_SCREEN *screens;
  int screen_count;
} CTUI_WM_CONFIG;

/* resolved zone geometry in logical px */
typedef struct {
  int x, y, w, h;
} CTUI_WM_RECT;

/* the layer-shell namespace for a zone's surface: KWin maps "desktop" and
 * "dock" to those window types, anything else is a normal window (which
 * Show Desktop hides), so "normal" zones get "ctui-wm.<screen>.<zone>"
 * (into buf: CTUI_WM_ZONE_NAMESPACE_CAP). Returns it, or z's type */
#define CTUI_WM_ZONE_NAMESPACE_CAP 256
const char *ctui_wm_zone_namespace(const char *screen, const CTUI_WM_ZONE *z,
                                   char *buf);

/* "#rrggbb" -> rgb; 0, or -1 if it isn't one */
int ctui_wm_parse_rgb(const char *text, unsigned char rgb[3]);

/* "red", "cyan", "default", ... -> CTUI_COLOR_* in *out; 0, or -1 for a
 * name that isn't one */
int ctui_wm_color_name(const char *name, unsigned char *out);

/* $CTUI_WM_CONFIG, else $XDG_CONFIG_HOME/ctui-wm/config.json, else
 * ~/.config/ctui-wm/config.json. Returns a static buffer. */
const char *ctui_wm_config_default_path(void);

/* where the sockets and scratch files go: $XDG_RUNTIME_DIR/ctui-wm, else
 * /tmp/ctui-wm-<uid>. Returns a static buffer. */
const char *ctui_wm_runtime_dir(void);

/* creates the runtime dir if missing; 0 if it is a directory of ours
 * that nobody else can enter, else -1 with err set. The /tmp fallback
 * could have been made by another user: their watcher.py would run in
 * every terminal kitty, their hub.sock answer the polkit prompt */
int ctui_wm_runtime_dir_trusted(char *err, size_t err_cap);

/* the terminal zone kitty runs, the one the window list, Alt+Tab, the
 * launcher and the strips' kitty half mean; a "renderer": "ctui" one is
 * ctui-term's, which does all that itself (t2e) */
static inline int ctui_wm_zone_kitty_terminal(const CTUI_WM_ZONE *z) {
  return z->terminal && !z->ctui;
}

/* where screen/zone's kitty listens for remote control:
 * $XDG_RUNTIME_DIR/ctui-wm/<screen>.<zone>.sock (a ctui-term zone's control
 * socket too). Returns a static buffer. */
const char *ctui_wm_zone_socket(const char *screen, const char *zone);
/* where the supervisor writes screen/zone's box ("WxH@SCALE", as its
 * `--box`) when it moves the zone in place, a resize too: the zone reads
 * it at start and on every resize. $XDG_RUNTIME_DIR/ctui-wm/
 * <screen>.<zone>.box, a static buffer. */
const char *ctui_wm_zone_box_path(const char *screen, const char *zone);

/* the supervisor's hub (hub.h): $XDG_RUNTIME_DIR/ctui-wm/hub.sock.
 * Returns a static buffer. */
const char *ctui_wm_hub_socket(void);

/* reads, parses and validates path. On any problem returns NULL with a
 * human-readable reason in err (JSON syntax errors carry line/col;
 * semantic ones name the screen/zone). */
CTUI_WM_CONFIG *ctui_wm_config_load(const char *path, char *err,
                                    size_t err_cap);
/* the same from the file's text (path only names it in messages) */
CTUI_WM_CONFIG *ctui_wm_config_parse(const char *text, const char *path,
                                     char *err, size_t err_cap);
/* a config file's contents (ctui_wm_file_read() without the length) */
char *ctui_wm_config_read(const char *path);
void ctui_wm_config_free(CTUI_WM_CONFIG *config);

/* "DP-1/widgets" style lookup; NULL if absent */
const CTUI_WM_ZONE *ctui_wm_config_find(const CTUI_WM_CONFIG *config,
                                        const char *screen, const char *zone);

/* content object `nth` (0 = content itself) of a widget tree, counted
 * depth-first in the order ctui_wm_build() builds them (a split, then its
 * "children"); NULL past the end. How a widget in a zone is named from
 * outside (the widget popups: "SCREEN/ZONE/N") */
const CTUI_JSON *ctui_wm_content_nth(const CTUI_JSON *content, int nth);

/* resolves zone's lengths against an output of out_w x out_h logical px */
CTUI_WM_RECT ctui_wm_zone_rect(const CTUI_WM_ZONE *zone, int out_w, int out_h);

/* parses a length string/number; 0 on success, -1 if malformed */
int ctui_wm_len_parse(const CTUI_JSON *val, CTUI_WM_LEN *out);

#endif
