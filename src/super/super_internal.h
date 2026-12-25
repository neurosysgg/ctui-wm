#ifndef CTUI_WM_SUPER_INTERNAL_H
#define CTUI_WM_SUPER_INTERNAL_H

/* the supervisor's state, shared between its translation units (super.c
 * and super_*.c, one per service). Private: nothing else includes this;
 * the public side is super.h. */

#include "super/super.h"

#include "agents/btagent.h"
#include "agents/nmagent.h"
#include "agents/pkagent.h"
#include "agents/prompt.h"
#include "base/bus.h"
#include "base/hub.h"
#include "base/kittyctl.h"
#include "base/plugin.h"
#include "base/spawn.h"
#include "compositor/kwin.h"
#include "compositor/outputs.h"
#include "compositor/windows.h"
#include "compositor/wlclip.h"
#include "compositor/wltop.h"
#include "ctui.h"
#include "launcher/launcher.h"
#include "layout.h"
#include "mux.h"
#include "node/node.h"
#include "services/battery.h"
#include "services/bluetooth.h"
#include "services/chooser.h"
#include "services/clipboard.h"
#include "services/devices.h"
#include "services/filemanager.h"
#include "services/idle.h"
#include "services/media.h"
#include "services/menu.h"
#include "services/network.h"
#include "services/notify.h"
#include "services/osd.h"
#include "services/plasma.h"
#include "services/tray.h"
#include "services/volume.h"
#include "services/vpn.h"
#include "xdg/icons.h"
#include "xdg/mime.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#define CTUI_WM_MAX_ARGS 128
/* shared zones whose exit the main loop watches (pidfds), and whose
 * pidfds a re-exec hands over as they are */
#define CTUI_WM_MAX_SHARED 64
/* plugins' services the supervisor can run (super_services.c: PSERVICES) */
#define CTUI_WM_SUPER_PSVC 3
/* a handoff's "pidfd" for a shared zone past those: the new image opens
 * one of its own */
#define CTUI_WM_PIDFD_REOPEN (-2)

/* argv storage for one child: pointers into a flat string arena */
typedef struct {
  char *argv[CTUI_WM_MAX_ARGS];
  int argc;
  char arena[8192];
  size_t used;
  int overflow; /* an argument didn't fit: the argv is unusable */
} ARGV;

typedef struct {
  char screen[64];
  char zone[64];
  CTUI_WM_RECT rect;
  int out_w, out_h; /* the output's logical size */
  double out_scale; /* and its scale (1 for a configured "size") */
  const CTUI_WM_ZONE *cfg;
  /* the config's "dial" is on (a ctui-term zone's --blank): stamped by
   * the plan, since a reload's signatures are built before sv->cfg is the
   * new config, and `check` has no sv->cfg at all */
  int dial;
  int dial_on_exit; /* ... and its "on_exit" is "dial" */
  /* its own `kitten panel` (our child), or for a shared zone the zone
   * process in its host's kitty (kitty's child: watched by pidfd).
   * 0 = not running */
  pid_t pid;
  int pidfd; /* a running shared zone's, else -1 */
  int host;  /* its HOST in sv->hosts, -1 = a kitty of its own */
  long started_ms;
  long respawn_at_ms; /* 0 = no respawn scheduled */
  int crashes;
  /* its screen's monitor is gone. Only terminal zones are kept for that
   * (their shells go on running); never respawned, restarted once the
   * monitor is back (kitty loses the surface by then) */
  int parked;
  long strip_repair_ms; /* a terminal zone's last strip repair, 0 = none */
  /* when to give it the keyboard (ctui_wm_super_zone_focus_later), 0 =
   * not; retried while its kitty doesn't answer yet */
  long focus_at_ms;
  int focus_tries;
  /* the second half of ctui_wm_super_focus_zone(): back to on-demand, 0 =
   * nothing pending */
  long unflip_at_ms;
} CHILD;

/* control nodes (super_nodes.c): a collection's item ids at its last sync */
typedef struct {
  char **v;
  int n, cap;
} CTUI_WM_SUPER_NODE_IDS;

/* zone geometry written through the files, applied after the dispatch as
 * one layout edit per screen */
#define CTUI_WM_SUPER_NODE_EDITS 32
typedef struct {
  const CHILD *child;
  CTUI_WM_RECT rect;
} CTUI_WM_SUPER_NODE_EDIT;

typedef enum {
  CTUI_WM_SUPER_NODES_NOTIFY,
  CTUI_WM_SUPER_NODES_VOLUME,
  CTUI_WM_SUPER_NODES_MEDIA,
  CTUI_WM_SUPER_NODES_WINDOWS,
  CTUI_WM_SUPER_NODES_ZONES,
  CTUI_WM_SUPER_NODES_VPN, /* the last */
} CTUI_WM_SUPER_NODES_WHAT;

/* a kitty the shared zones live in, as os-panels: a hidden `kitten panel`
 * started by us, one per distinct set of zone "kitty" options */
typedef struct {
  ARGV opts;            /* those options, as `-o name=value` pairs */
  char sock[4096 + 32]; /* its remote-control socket */
  pid_t pid;            /* 0 = not running */
  int ready;            /* its socket answered since it started */
  /* ctui-host (apps/host/), the "renderer": "ctui" zones' surfaces, not a
   * kitty: its opts are the one word "ctui", its zones the supervisor's
   * own children (each linked to it, watched by pidfd all the same) */
  int ctui;
  long started_ms;
  long respawn_at_ms; /* 0 = no respawn scheduled */
  int crashes;
} HOST;

/* a keyboard popup shown/hidden by a one-shot command (the clipboard's,
 * the launcher): wanted = launch one, cancel = one is launching but was
 * toggled off already */
typedef struct {
  const char *role;      /* its hub role */
  const char *close_msg; /* what tells it to close */
  int wanted, cancel;
  long launched_at;
} POPUP;

/* a window to move into the terminal zone once it shows up (the
 * launcher's ctrl+Enter): one from pid (or a child of it), or of app */
typedef struct {
  pid_t pid;
  char *app;    /* an app id, NULL for a command line */
  unsigned seq; /* only windows arriving after the launch */
  long until;
} PLACE;
#define CTUI_WM_MAX_PLACES 8

/* what a start menu item does (super_start.c) */
typedef enum {
  CTUI_WM_START_APP,     /* start the app with desktop id arg */
  CTUI_WM_START_LINE,    /* run the command line arg (the launcher's) */
  CTUI_WM_START_EXEC,    /* run arg by $SHELL -c: the config's own entry */
  CTUI_WM_START_RUN,     /* the launcher popup */
  CTUI_WM_START_SESSION, /* the session item called arg */
} CTUI_WM_START_KIND;

typedef struct {
  CTUI_WM_START_KIND kind;
  char *arg, *name;
} CTUI_WM_START_ENTRY;

/* the open start menu's actions: menu id i + 1 is entries[i] */
typedef struct {
  CTUI_WM_START_ENTRY *entries;
  int count;
} CTUI_WM_START;

typedef struct {
  const char *config_path;
  int verbosity;
  CTUI_WM_CONFIG *cfg;
  CHILD *children;
  int child_count;
  HOST *hosts; /* the shared zones' kittys */
  int host_count;
  char self_exe[4096];
  char runtime_dir[4096];
  char state_dir[4096];
  char watcher[4096 + 16];
  CTUI_WM_HUB *hub;
  sd_bus *bus; /* NULL until a service needs it */
  CTUI_WM_NOTIFY notify;
  int notify_on;
  CTUI_WM_TRAY tray;
  int tray_on;
  /* the tray menu (menu.h) and where the click that asks for it came from:
   * the tray widget's zone, the column it hit and its cell grid */
  CTUI_WM_MENU menu;
  struct {
    char screen[64], zone[64];
    int col, row, cols, rows, xpixel, ypixel; /* row -1: the whole zone */
  } click;
  /* the tasks row's app menu (a local menu): whose it is */
  struct {
    char app[256];    /* desktop id, "" = none known */
    char window[256]; /* the window's id, "" for a pinned app's entry */
    int minimized;    /* it was: the menu offers Restore */
  } task_menu;
  /* the volume widget's device list (a local menu): sinks or sources */
  int volume_menu_kind;
  /* the start menu's actions (super_start.c), and whether it's open as
   * the start widgets last heard */
  CTUI_WM_START start;
  int start_open;
  /* a tab group being renamed: its zone ("<screen>/<zone>"), id and the
   * prompt asking for the name (0: none) */
  struct {
    char zone[160];
    int group;
    int tab; /* or: this tab's panes header (group 0) */
    unsigned prompt;
  } group_rename;
  long menu_not_before; /* like popup_not_before, for the menu popup */
  unsigned menu_gen[CTUI_WM_HUB_MAX_CLIENTS]; /* the menu each popup shows */
  char menu_closed_key[512]; /* the menu the popup just closed, and when */
  long menu_closed_at;
  /* the menu isn't at a click in a zone: 1 = a key opened it (the session
   * menu), centered on menu_screen ("" = any), a quarter down; 2 = at
   * menu_x/menu_y (logical px) on menu_screen (the window menu) */
  int menu_center;
  char menu_screen[64];
  int menu_x, menu_y;
  char winmenu_id[64]; /* the window the window menu is for */
  /* the terminal zone tab menu's zone ("SCREEN/ZONE") and tab */
  char tabmenu_zone[128];
  int tabmenu_tab;
  int tabmenu_group; /* the group menu's group id */
  CTUI_WM_OSD osd;
  int osd_on;
  long osd_not_before; /* like popup_not_before, for the OSD */
  /* the OSD's own volume triggers: the default output's and input's level
   * as last seen (valid = seen once), and when a widget last changed the
   * volume (its own changes don't pop up the OSD) */
  struct {
    char name[256];
    int value, valid;
  } osd_seen[2];
  long volume_cmd_at;
  /* plasmashell's name and shortcuts while it's gone (plasma.h): for the
   * OSD, the launcher and the clipboard popup */
  CTUI_WM_PLASMA plasma;
  int plasma_on;
  /* popups: while notes are popped up and no popup process has said hello,
   * (re)launch one -- but not before this (monotonic ms), so a launch in
   * flight gets time to connect */
  long popup_not_before;
  /* the window list (windows.h) and the KWin backend's storage (kwin.h:
   * it has to outlive a close); snapshots are throttled: windows_dirty says
   * one is owed, windows_sent_ms when the last went out */
  CTUI_WM_WINDOWS windows;
  int windows_on;
  CTUI_WM_KWIN kwin;
  /* river's window manager (super_wm.c), our child while the window list's
   * backend is "river": wanted = keep it running; restart = the exit we're
   * waiting for is one we asked for (an upgrade), respawn at once */
  pid_t wm_pid;
  long wm_started_ms, wm_respawn_at_ms;
  int wm_crashes, wm_wanted, wm_restart;
  int windows_dirty;
  long windows_sent_ms;
  /* what the WM was last told about the terminal zone ("ZONE|focused"):
   * its Alt+Tab entry (ctui_wm_super_terminal_wm()) */
  char wm_term_sent[160];
  /* the ctui-term zone ("SCREEN/ZONE") that said it has the keyboard,
   * "" none; what the WM was last told of it (-1 nothing yet) */
  char term_keys[130];
  int wm_panes_sent;
  CTUI_WM_MEDIA media; /* MPRIS players (media.h) */
  int media_on;
  CTUI_WM_VOLUME volume; /* audio devices and streams (volume.h) */
  int volume_on;
  /* NetworkManager (network.h), on the system bus; snapshots throttled
   * like the window list's */
  sd_bus *sysbus;
  CTUI_WM_NETWORK network;
  int network_on;
  /* Mullvad's daemon (systemd, system bus) and tunnel (its CLI): vpn.h;
   * the vpn snapshot carries NM's WireGuard tunnels too (network.h): NM is
   * followed while either is configured, and wg_sent is the tunnels' JSON
   * the last vpn snapshot had (a network change resends it when it moved) */
  CTUI_WM_VPN vpn;
  int vpn_on;
  char *wg_sent;
  int network_dirty;
  long network_sent_ms;
  CTUI_WM_BATTERY battery; /* UPower + power profiles (battery.h), sysbus */
  int battery_on;
  /* plugins' services (plugin.h), one per top-level config object
   * (super_services.c's PSERVICES: "lights" -> wiz, shown as brightness
   * rows; "mouse" -> hidpp, as battery extras; "keyboard" -> apex, shown
   * on the keyboard itself); psvc_settings: the object
   * each was started with */
  CTUI_WM_SERVICE *psvc[CTUI_WM_SUPER_PSVC];
  char *psvc_settings[CTUI_WM_SUPER_PSVC];
  /* a screenshot being taken (shot.h): the capture helper runs until
   * then (0: none) */
  long shot_busy_until;
  /* the sleep/lock block as block.json last had it (on for this boot) */
  int block_saved;
  /* idle handling (idle.h); idle_settings is its config as JSON, to spot a
   * change on reload */
  CTUI_WM_IDLE idle;
  int idle_on;
  char *idle_settings;
  CTUI_WM_BLUETOOTH bluetooth; /* bluez (bluetooth.h), sysbus */
  int bluetooth_on;
  CTUI_WM_DEVICES devices; /* UDisks2 (devices.h), sysbus */
  CTUI_WM_FILEMANAGER fm;  /* "show in folder" (filemanager.h) */
  int fm_on;
  CTUI_WM_CHOOSER chooser; /* the file chooser portal (chooser.h) */
  int chooser_on;
  int devices_on;
  /* the plug-in notes we posted (newest last), and a volume to open once
   * it's mounted (a note's "Open" on an unmounted one) */
  struct {
    unsigned id;
    char *drive;
  } dev_notes[8];
  int dev_note_count;
  char *dev_open;
  unsigned kitty_note; /* the note naming kitty options kitty refuses */
  CTUI_WM_ICONS icons; /* tray/window icons as PNGs (icons.h) */
  int icons_on;
  /* the clipboard history (clipboard.h) and the Wayland side (wlclip.h);
   * saves are debounced to clip_save_at. The popup: wanted = launch one,
   * cancel = one is launching but was toggled off already */
  CTUI_WM_CLIPBOARD clip;
  CTUI_WM_WLCLIP wlclip;
  int clip_on;
  long clip_save_at;
  POPUP clip_pop;
  /* the launcher (launcher.h): the history (saved at every launch; the
   * popup gets a copy) and the app index; its popup; windows to place */
  CTUI_WM_LAUNCHER launcher;
  int launcher_on;
  char launcher_path[4096 + 32];
  POPUP launch_pop;
  /* the icons its popup asked for (Icon= names; sent: answered already) */
  struct {
    char *name;
    int sent;
  } *launch_icons;
  int launch_icon_count, launch_icon_client;
  PLACE places[CTUI_WM_MAX_PLACES];
  int place_count;
  /* the widget popup (a clicked one-row widget in full): the one shown
   * (SCREEN/ZONE/N) and since when, and the one that last closed itself
   * and when (the click that took its focus away mustn't reopen it) */
  struct {
    char key[200], closed_key[200];
    long launched_at, closed_at;
  } wpop;
  /* the Alt+Tab switcher (super_switcher.c): the windows river's WM cycles
   * through, most recent first, and the selected one; since = when the
   * switch began (0: none), launched_at = its popup's launch (0: none) */
  struct {
    char **ids;
    int count, sel;
    char output[64];
    long since, launched_at;
  } sw;
  /* the agents' questions (prompt.h), sent coalesced (prompt_dirty); a
   * prompt popup is launched while some are queued and none is up, not
   * before prompt_not_before. NM's secret agent (nmagent.h), sysbus */
  CTUI_WM_PROMPTS prompts;
  int prompt_dirty;
  long prompt_not_before;
  POPUP prompt_pop;
  CTUI_WM_NMAGENT nmagent;
  int nmagent_on;
  CTUI_WM_BTAGENT btagent; /* bluez's pairing agent (btagent.h), sysbus */
  int btagent_on;
  CTUI_WM_PKAGENT pkagent; /* polkit's authentication agent (pkagent.h) */
  int pkagent_on;
  /* monitors coming and going (outputs.h): a change reloads the zones once
   * the compositor has settled, at outputs_reload_at */
  CTUI_WM_OUTPUTS_WATCH *outputs;
  long outputs_reload_at;
  /* every kitty stopped (ctui_wm_super_teardown) until the outputs are
   * back or `ctui-wm restore` */
  int torn_down;
  /* every output seen since start, as last seen: what a parked zone's rect
   * stays resolved against */
  CTUI_WM_OUTPUT known[16];
  int known_count;
  /* the layout editor (super_layout.c): the config text with its edits
   * while they aren't saved (NULL: the file is what runs), a reload owed
   * to a new edit, and when its overlays were launched */
  char *layout_text;
  int layout_pending;
  long layout_launched_at;
  CTUI_WM_LAYOUT_STATE layout_st; /* one being sent (big: not stacked) */
  /* "outputs" (super_outputs.c): the heads there at the last look, to
   * tell a plugged-in one; no wlr-output-management said once */
  char outputs_seen[16][64];
  int outputs_seen_count, outputs_told;
  /* systemd's watchdog (super.c): its variables, taken out of the
   * environment */
  struct {
    char socket[108], usec[24], pid[24];
  } watchdog;
  /* ctui-remote (super_remote.c, the config's "remote"): its process, the
   * "remote" object it was started with (JSON text: a reload that changes
   * it restarts it), respawned with backoff like a zone */
  struct {
    pid_t pid;
    char *sig;
    long started_ms, respawn_at_ms;
    int crashes;
  } remote;
  /* control nodes (super_nodes.c, the config's "nodes"): the table (NULL:
   * off), ctui-nodefs as our child like ctui-remote, the "nodes" object
   * it was started with, the collections' ids, zone edits owed */
  struct {
    CTUI_NODES *ns;
    pid_t pid;
    char *sig;
    long started_ms, respawn_at_ms, retry_at_ms;
    int crashes;
    CTUI_WM_SUPER_NODE_IDS notes, players, windows, zones;
    CTUI_WM_SUPER_NODE_EDIT edits[CTUI_WM_SUPER_NODE_EDITS];
    int edit_count;
  } nodes;
} SUPER;

/* each service's side of the supervisor: _apply starts/stops/retunes it to
 * match the config, _send hands its snapshot to one hub client (client <
 * 0: broadcasts it), _command runs a {"cmd": ...} from a zone or popup */

/* an older binary's zone signature (handed over in a re-exec) without
 * the terminal zones' key maps, which signatures leave out since session
 * 57; malloc'd */
char *ctui_wm_super_sig_without_maps(const char *sig);
/* 1 if a kitty `-o` value stays out of a zone's signature: a key map, or
 * the __atexit__ watcher (both come with the zone's next start) */
int ctui_wm_super_sig_skips(const char *opt);

/* the zones and their kittys, and spawning in general: super_zones.c
 * (planning, command lines), super_spawn.c (their processes),
 * super_reload.c (signatures, reload, re-exec) */
long ctui_wm_super_now_ms(void); /* monotonic */
void ctui_wm_super_mkdir_p(const char *path);
/* runs argv detached: own session, $HOME as cwd; the pid, -1 on failure */
pid_t ctui_wm_super_spawn_detached(const char *const *argv);
/* ctui_wm_super_spawn_detached() under `ctui-wm run` (run.h): a launch
 * that fails says so in a notification (name), in a scope named after
 * app (a desktop id or a command line) */
pid_t ctui_wm_super_spawn_run(SUPER *super, const char *name, const char *app,
                              const char *const *argv);
void ctui_wm_super_init_dirs(SUPER *super);
/* the kitty watchers: tab strip nudges (terminal zones), and the stop
 * of kitty's __atexit__ helper (every kitty we start) */
void ctui_wm_super_write_watcher(const SUPER *super);
/* every zone of every connected configured screen, into *out (malloc'd) */
int ctui_wm_super_plan_children(SUPER *super, CTUI_WM_CONFIG *config,
                                CHILD **out);
/* the kittys the shared ones among children need, into *out (malloc'd),
 * setting each child's host */
int ctui_wm_super_plan_hosts(const SUPER *super, CHILD *children, int total,
                             HOST **out);
/* how `child` is started: its full `kitten panel` command line, or for a shared
 * zone the equivalent `kitten @` command for its host: `launch
 * --type=os-panel ...` */
void ctui_wm_super_build_argv(const SUPER *super, const CHILD *child,
                              ARGV *args);
/* host h's hidden `kitten panel` command line */
void ctui_wm_super_build_host_argv(const SUPER *super, const HOST *host,
                                   ARGV *args);
/* the remote-control socket of the kitty `child` lives in */
const char *ctui_wm_super_child_socket(const SUPER *super, const CHILD *child);
void ctui_wm_super_spawn(SUPER *super, CHILD *child);
/* {"cmd":"tab","action":"repair","listen_on"} from a terminal zone's
 * watcher: its last strip is gone, give the tab on screen a new one */
void ctui_wm_super_strip_repair(SUPER *super, const CTUI_JSON *msg);
/* collects exited children, scheduling respawns with backoff */
void ctui_wm_super_reap(SUPER *super);
/* the main loop's side: the running shared zones' pidfds into pfds (at
 * most max; the count), then noticing the ones that exited; the ms until
 * a zone or host is due to (re)start (-1: none), and starting them */
int ctui_wm_super_zones_prepare(const SUPER *super, struct pollfd *pfds,
                                int max);
void ctui_wm_super_zones_dispatch(SUPER *super, const struct pollfd *pfds,
                                  int count);
long ctui_wm_super_zones_next_ms(const SUPER *super, long now);
/* gives the zone "SCREEN/ZONE" the keyboard in_ms from now (a menu's
 * popup gone by then), or once its kitty answers */
void ctui_wm_super_zone_focus_later(SUPER *super, const char *name, long in_ms);
/* how long a closing popup gets to go before its zone takes the focus */
#define CTUI_WM_SUPER_REFOCUS_MS 150
/* the terminal zone: the launcher's "zone", else the first "terminal"
 * zone (shift/ctrl+Enter aim at it, it has the keyboard at login); NULL if
 * there's none (or its monitor is gone) */
const CHILD *ctui_wm_super_terminal_zone(const SUPER *super);
/* that, else a ctui-term zone ("renderer": "ctui"; the launcher's "zone"
 * if it names one): the terminal the window list shows and the
 * launcher's tabs and windows go to */
const CHILD *ctui_wm_super_terminal_any(const SUPER *super);
void ctui_wm_super_zones_tick(SUPER *super, long now);
int ctui_wm_super_start_all(SUPER *super);
void ctui_wm_super_stop_all(SUPER *super);
/* re-reads the config, restarting only the zones that changed */
void ctui_wm_super_reload(SUPER *super);
/* a running ctui-host of an older build told to re-exec (super_reload.c) */
void ctui_wm_super_host_update(SUPER *super, const HOST *host);
/* super.c: the hub's callback (userdata the SUPER): a client's hello, its
 * command to the service it names, or its going away */
void ctui_wm_super_on_hub(CTUI_WM_HUB *hub, int client, const CTUI_JSON *msg,
                          void *userdata);
/* the way out when surfaces are gone for good: every zone kitty (hosts,
 * terminal zones, and the overlays living in them) stopped hard, so a
 * pending "close this window?" can't hold one. Every output gone at once
 * (river takes them back when the VT switches away) tears down; their
 * return, or `ctui-wm restore`, starts everything again from the config,
 * like at login -- a compositor-closed layer surface never comes back to
 * kitty, and a reload would keep such zones as they are */
void ctui_wm_super_teardown(SUPER *super, const char *why);
void ctui_wm_super_restore(SUPER *super);
/* a zone signature (screen/zone, argv, content, ...) with the values of
 * its geometry settings blanked, malloc'd: equal ones differ in geometry at
 * most, so the zone is moved in place (reload and re-exec) */
char *ctui_wm_super_geo_free(const char *sig);
/* re-exec (super.c): the running zones and hosts as JSON for the new
 * binary (pids, pidfds, signatures), and the pidfds it has to keep open
 * across the exec (appended to fds[*n..max)) */
void ctui_wm_super_handoff_write(const SUPER *super, CTUI_BUF *buf);
void ctui_wm_super_handoff_fds(const SUPER *super, int *fds, int max,
                               int *count);
/* start_all, but taking over the zones and hosts in handoff that the
 * config still wants unchanged, and stopping the rest */
int ctui_wm_super_adopt_all(SUPER *super, const CTUI_JSON *handoff);
/* SIGUSR2s every zone process (and tab strip) running another binary than
 * ours: they re-exec themselves in place (zone.h) */
void ctui_wm_super_upgrade_zones(SUPER *super);
/* whether the file we were started from is another binary by now */
int ctui_wm_super_binary_changed(const SUPER *super);
/* the running zone screen/zone, or NULL */
const CHILD *ctui_wm_super_find_child(const SUPER *super, const char *screen,
                                      const char *zone);

/* shared between super_zones.c, super_spawn.c and super_reload.c */
/* the user var naming a shared zone's window ("DP-1/clock"), so it can be
 * found in its host (`kitten @ ... get-text --match var:ctui_wm_zone=...`) */
#define CTUI_WM_ZONE_VAR "ctui_wm_zone"
/* super_zones.c: building an ARGV (ctui_wm_super_arg: printf-style, one
 * argument), comparing two */
void ctui_wm_super_argv_reset(ARGV *args);
void ctui_wm_super_arg(ARGV *args, const char *fmt, ...);
int ctui_wm_super_argv_same(const ARGV *a, const ARGV *b);
/* where c's surface goes, as `kitten panel` settings without the dashes */
void ctui_wm_super_panel_settings(const CHILD *child, ARGV *args);
/* a zone's "kitty" option as kitty takes it: "key=value" (sep '=', the
 * -o form) or "key value" (sep ' ', kitty.conf's) */
void ctui_wm_super_kitty_opt(const char *key, const CTUI_JSON *value, char sep,
                             char *out, size_t cap);
/* every zone's "kitty" options checked by the kitty installed
 * (base/kittyconf.h): a "screen/zone: kitty option "..": why" line in
 * report for each it refuses. How many, or -1 when kitty couldn't be
 * asked. */
int ctui_wm_super_kitty_check(const CTUI_WM_CONFIG *config, CTUI_BUF *report);
/* at a start or a reload: what ctui_wm_super_kitty_check() finds, logged
 * and as a note (replacing the last one), since such a zone shows kitty's
 * error window instead of its content */
void ctui_wm_super_kitty_warn(SUPER *super, const CTUI_WM_CONFIG *config);
/* what runs in c's window: `ctui-wm zone ... <screen>/<zone>` */
void ctui_wm_super_zone_cmd(const SUPER *super, const CHILD *child, ARGV *args);
/* c's box (zone_cmd's --box) into ctui_wm_zone_box_path(): at each start,
 * and before a move in place, which the argv doesn't follow */
void ctui_wm_super_box_write(const CHILD *child);
/* the path of the __atexit__ watcher (ATEXIT_PY), into out: out */
#define CTUI_WM_SUPER_PATH_CAP (4096 + 16)
const char *ctui_wm_super_atexit_watcher(char *out, size_t cap);
/* removes what kitty's `__atexit__` helper would have after pid died */
void ctui_wm_super_kitty_leftovers(pid_t pid);
/* remembers what outputs looked like (for parking, see CHILD) */
void ctui_wm_super_remember_outputs(SUPER *super, const CTUI_WM_OUTPUT *outs,
                                    int count);
/* super_spawn.c: starting host h; whether pidfd says its process exited;
 * stopping the children and hosts given (not sv's: a reload's old ones);
 * after a process of ours (what) died: when to start it again (0: left
 * down), counting quick deaths in crashes */
void ctui_wm_super_backoff(const char *what, long started_ms, int *crashes,
                           long *respawn_at_ms);
void ctui_wm_super_host_spawn(SUPER *super, HOST *host);
/* a "renderer": "ctui" zone's message for ctui-host: op ("surface",
 * "attach") with its name and every setting, into msg (cap bytes): its
 * length, or -1 when they don't fit */
int ctui_wm_super_ctui_zone_msg(const SUPER *super, const CHILD *child,
                                const char *op, char *msg, size_t cap);
/* one control message to ctui-`host` (base/hostmsg.h), fd with it (-1:
 * none), over a connection of its own: 0, or -1 */
int ctui_wm_super_host_send(const HOST *host, const char *msg, size_t len,
                            int fd);

/* super_stall.c: a thread reporting a main loop stuck past limit_ms (15
 * s live: the phase, the syscall and its fd, the wait channel) before
 * systemd's watchdog kills it without a word. Started with the
 * watchdog; the loop beats each round and marks its phases (string
 * literals) */
void ctui_wm_super_stall_start(long limit_ms);
void ctui_wm_super_stall_beat(void);
/* no reports until the next beat: the loop's end, a re-exec */
void ctui_wm_super_stall_stop(void);
void ctui_wm_super_stall_phase(const char *what);
int ctui_wm_super_exited(int pidfd);
void ctui_wm_super_stop_running(CHILD *children, int total, HOST *hosts,
                                int new_h);
/* super_reload.c: gives c's surface the keyboard (0, or -1): exclusive
 * now, on demand again CTUI_WM_SUPER_UNFLIP_MS later (zone_unflip, from
 * ctui_wm_super_zones_tick) */
#define CTUI_WM_SUPER_UNFLIP_MS 100
int ctui_wm_super_focus_zone(SUPER *super, const CHILD *child);
int ctui_wm_super_zone_unflip(const SUPER *super, const CHILD *child);

/* super_overlay.c: windows opened in a running zone's kitty or on its
 * ctui-host. The zone on screen (NULL: any; any screen's while screen has
 * none running) an overlay goes to: a ctui-host one first, then a shared
 * kitty's, then any */
const CHILD *ctui_wm_super_overlay_host(const SUPER *super, const char *screen);
/* the same for an overlay only a kitty can hold: no ctui-host zone */
const CHILD *ctui_wm_super_overlay_kitty(const SUPER *super,
                                         const char *screen);
/* where a popup placed by the zone at opens: at's kitty, or at's
 * ctui-host for a ctui zone (ctui_wm_super_host_popup()); for a terminal
 * zone (its strips would see the popup in their `ls`) another zone's on
 * its screen (any screen's while it has none; at itself with no other) */
const CHILD *ctui_wm_super_popup_in(const SUPER *super, const CHILD *at);
/* args (NULL-terminated, `ctui-wm SUBCMD ...`) as a popup on at's
 * ctui-host (notes/kittyless.md z6): its surface asked with panel
 * (`kitten panel` settings) and window_class as its namespace, the
 * process ours with the link on fd 3 (--link=3 appended), run in cwd. 1
 * when it started; 0 when at isn't a ctui-host zone, or it failed */
int ctui_wm_super_host_popup(const SUPER *super, const CHILD *at,
                             const char *const *args, const char *cwd,
                             const char *window_class,
                             const char *const *panel);
/* len in px of a length of `whole` px */
int ctui_wm_super_px(CTUI_WM_LEN len, int whole);
/* the window kitty makes for panel on host's screen as `--window=WxH@SCALE`
 * (logical px, 0 for an axis sized in cells: the popup works it out) */
void ctui_wm_super_overlay_window(const CHILD *host, const char *const *panel,
                                  char *out, size_t cap);
/* ... with a target argument after the options (a file, a key) */
int ctui_wm_super_overlay_launch_target(const SUPER *super, const CHILD *host,
                                        const char *subcmd, const char *target,
                                        const char *window_class,
                                        const char *const *panel);
int ctui_wm_super_overlay_launch(const SUPER *super, const CHILD *host,
                                 const char *subcmd, const char *window_class,
                                 const char *const *panel, int keep_focus);
/* {"cmd":"widget_popup"} from a one-row widget's click (zone, index and
 * where: col, cols, rows, xpixel, ypixel), or "action":"closing" from the
 * popup */
void ctui_wm_super_wpopup_command(SUPER *super, int client,
                                  const CTUI_JSON *msg);
void ctui_wm_super_kbd_popup_toggle(SUPER *super, POPUP *popup, int toggle);
void ctui_wm_super_kbd_popup_hello(SUPER *super, POPUP *popup, int client);
void ctui_wm_super_kbd_popup_launch(SUPER *super, POPUP *popup,
                                    const char *subcmd, const char *screen,
                                    CTUI_WM_LEN len, int rows);

/* super_notify.c: notifications and their popup; the OSD; plasmashell */
void ctui_wm_super_notify_apply(SUPER *super);
void ctui_wm_super_notify_send(SUPER *super, int client);
/* a note still waits for its icon (sends again once one arrives) */
int ctui_wm_super_notify_icons_owed(const SUPER *super);
void ctui_wm_super_notify_command(SUPER *super, int client,
                                  const CTUI_JSON *msg);
/* (re)launches the popup if notes are up and none is showing them */
void ctui_wm_super_popup_check(SUPER *super);
void ctui_wm_super_osd_apply(SUPER *super);
void ctui_wm_super_osd_send(SUPER *super, int client);
void ctui_wm_super_osd_check(SUPER *super);
/* after a volume change: shows it on the OSD unless someone else does
 * (KDE) or a widget made it */
void ctui_wm_super_osd_volume(SUPER *super);
/* standing in for plasmashell (plasma.h), after the services it serves */
void ctui_wm_super_plasma_apply(SUPER *super);

/* super_tray.c: the tray host, its menus, the icon cache */
void ctui_wm_super_tray_apply(SUPER *super);
void ctui_wm_super_tray_send(SUPER *super, int client);
void ctui_wm_super_tray_command(SUPER *super, int client, const CTUI_JSON *msg);
void ctui_wm_super_menu_send(SUPER *super, int client);
/* sv->menu.changed: pushes the menu to the popups */
void ctui_wm_super_menu_changed(CTUI_WM_MENU *menu, void *userdata);
/* where a click that may open a menu was (the widget's message) */
void ctui_wm_super_menu_click_from(SUPER *super, const CTUI_JSON *msg);
/* gets key's menu ready to open at that click: 0, or -1 when it
 * shouldn't open (it was open and this click closes it, or no zone) */
int ctui_wm_super_menu_anchor(SUPER *super, const char *key);
void ctui_wm_super_menu_command(SUPER *super, int client, const CTUI_JSON *msg);
/* launches the menu popup for a loaded menu nothing's showing */
void ctui_wm_super_menu_check(SUPER *super);
/* the icon cache, started on first use */
CTUI_WM_ICONS *ctui_wm_super_icons(SUPER *super);
/* the config's look's app icon filter onto the icon cache */
void ctui_wm_super_icons_apply(SUPER *super);
/* *field = strdup(path), unless it's that already */
void ctui_wm_super_set_path(char **field, const char *path);

/* super_services.c: KWin, MPRIS, volume, NetworkManager, UPower, bluez.
 * The window list and network snapshots are throttled: _due is the ms
 * until an owed one may go out (-1: none owed) */
void ctui_wm_super_windows_apply(SUPER *super);
/* river's window manager (super_wm.c) */
int ctui_wm_super_wm_river(void); /* the compositor is river 0.4 */
int ctui_wm_super_wm_open(
    SUPER *super); /* backend + process, zones may start */
void ctui_wm_super_wm_stop(SUPER *super);
int ctui_wm_super_wm_reaped(SUPER *super, pid_t pid, int status);
long ctui_wm_super_wm_next_ms(const SUPER *super, long now);
void ctui_wm_super_wm_tick(SUPER *super, long now);
void ctui_wm_super_wm_reload(SUPER *super);  /* the config changed */
void ctui_wm_super_wm_upgrade(SUPER *super); /* a new binary: restart it */
/* each window's app icon to the WM (its frames' captions), when it changed */
void ctui_wm_super_wm_icons(SUPER *super);
void ctui_wm_super_wm_hub(SUPER *super, int client, const CTUI_JSON *msg);
void ctui_wm_super_windows_send(SUPER *super, int client);
void ctui_wm_super_windows_icons(SUPER *super); /* resolve every icon_path */

/* super_switcher.c: the Alt+Tab switcher's popup */
void ctui_wm_super_switcher_command(SUPER *super, int client,
                                    const CTUI_JSON *msg);
void ctui_wm_super_switcher_send(SUPER *super, int client);
void ctui_wm_super_switcher_hello(SUPER *super, int client);
void ctui_wm_super_switcher_gone(SUPER *super);
long ctui_wm_super_switcher_next_ms(const SUPER *super, long now);
void ctui_wm_super_switcher_tick(SUPER *super, long now);
void ctui_wm_super_switcher_free(SUPER *super);
long ctui_wm_super_windows_due(const SUPER *super, long now);
void ctui_wm_super_window_command(SUPER *super, int client,
                                  const CTUI_JSON *msg);
/* the terminal zone in the window list: its strip's {"cmd":"tab",
 * "action":"state","zone","focused","tabs"} into the store; giving it the
 * keyboard (on pane window_id, tab tab_id or group group_id's tab used
 * last first; all 0 = where it is);
 * telling the WM
 * about it, if that changed (force: anyway, a new WM) */
void ctui_wm_super_terminal_state(SUPER *super, const CTUI_JSON *msg);
/* the terminal zone got the keyboard (we gave it, or a click did): the
 * store hears it at once, whether or not its strip notices a change */
void ctui_wm_super_terminal_focused(SUPER *super);
void ctui_wm_super_terminal_focus(SUPER *super, int tab_id, int window_id,
                                  int group_id);
void ctui_wm_super_terminal_wm(SUPER *super, int force);
/* a ctui-term zone (notes/terminal.md t2e): its {"cmd":"tab","action":
 * "focus","zone","focused"} kept; the running one with the keyboard, or
 * NULL; the WM told whether one has it ({"wm":"panes","x"}: its
 * super+shift+arrow then comes as move-pane), if that changed (force:
 * anyway); a line of ctl words to its control socket, not waiting for
 * the reply: 0/-1 */
void ctui_wm_super_term_focus(SUPER *super, const CTUI_JSON *msg);
const CHILD *ctui_wm_super_term_keys(const SUPER *super);
void ctui_wm_super_panes_wm(SUPER *super, int force);
int ctui_wm_super_term_send(const CHILD *child, const char *line);
void ctui_wm_super_media_apply(SUPER *super);
void ctui_wm_super_media_send(SUPER *super, int client);
void ctui_wm_super_media_command(SUPER *super, int client,
                                 const CTUI_JSON *msg);
void ctui_wm_super_volume_apply(SUPER *super);
void ctui_wm_super_volume_send(SUPER *super, int client);
void ctui_wm_super_volume_command(SUPER *super, int client,
                                  const CTUI_JSON *msg);
void ctui_wm_super_network_apply(SUPER *super);
void ctui_wm_super_network_send(SUPER *super, int client);
long ctui_wm_super_network_due(const SUPER *super, long now);
void ctui_wm_super_network_command(SUPER *super, int client,
                                   const CTUI_JSON *msg);
void ctui_wm_super_vpn_apply(SUPER *super);
void ctui_wm_super_vpn_send(SUPER *super, int client);
void ctui_wm_super_vpn_command(SUPER *super, int client, const CTUI_JSON *msg);
void ctui_wm_super_battery_apply(SUPER *super);
void ctui_wm_super_idle_apply(SUPER *super);
/* the config's "outputs" onto the monitors, what differs; plugged: only
 * onto monitors that weren't there at the last call (super_outputs.c) */
void ctui_wm_super_outputs_apply(SUPER *super, int plugged);
void ctui_wm_super_battery_send(SUPER *super, int client);
void ctui_wm_super_battery_command(SUPER *super, int client,
                                   const CTUI_JSON *msg);
void ctui_wm_super_bluetooth_apply(SUPER *super);
void ctui_wm_super_bluetooth_send(SUPER *super, int client);
void ctui_wm_super_bluetooth_command(SUPER *super, int client,
                                     const CTUI_JSON *msg);

/* super_devices.c: UDisks2 and the plug-in notes */
void ctui_wm_super_devices_apply(SUPER *super);

/* any argv (not `ctui-wm subcmd`) as an overlay os-panel in host's kitty,
 * in cwd: 1 on success */
int ctui_wm_super_overlay_launch_argv(const SUPER *super, const CHILD *host,
                                      const char *const *args, const char *cwd,
                                      const char *window_class,
                                      const char *const *panel);

/* super_files.c: ctui-files as the desktop's file manager ("files"):
 * "show in folder", and the file chooser portal (its popups say hello as
 * "chooser:ID" and answer with {"cmd":"chooser"}) */
void ctui_wm_super_files_apply(SUPER *super);
void ctui_wm_super_files_stop(SUPER *super);

/* super_remote.c: ctui-remote, the phone's HTTPS server ("remote";
 * server_remote_control.md): started, restarted when its config changes,
 * respawned when it dies (its exit seen by reaped()), stopped */
void ctui_wm_super_remote_apply(SUPER *super);
void ctui_wm_super_remote_stop(SUPER *super);
int ctui_wm_super_remote_reaped(SUPER *super, pid_t pid, int status);
long ctui_wm_super_remote_next_ms(const SUPER *super, long now);
void ctui_wm_super_remote_tick(SUPER *super, long now);
/* the binary name next to ours (a build tree, an install), else name for
 * PATH to find */
void ctui_wm_super_sibling_exe(const SUPER *super, const char *name, char *out,
                               size_t cap);

/* super_nodes.c: control nodes ("nodes"; notes/nodes.md): the table and
 * ctui-nodefs started / stopped with the config, a service's nodes
 * brought up to date where it broadcasts its state, the main loop's side
 * (one pollfd: 1 if it took it) */
void ctui_wm_super_nodes_apply(SUPER *super);
void ctui_wm_super_nodes_stop(SUPER *super);
void ctui_wm_super_nodes_changed(SUPER *super, CTUI_WM_SUPER_NODES_WHAT what);
int ctui_wm_super_nodes_reaped(SUPER *super, pid_t pid, int status);
int ctui_wm_super_nodes_prepare(SUPER *super, struct pollfd *poll_fds);
void ctui_wm_super_nodes_dispatch(SUPER *super, const struct pollfd *poll_fds);
long ctui_wm_super_nodes_next_ms(const SUPER *super, long now);
void ctui_wm_super_nodes_tick(SUPER *super, long now);
void ctui_wm_super_files_tick(SUPER *super, long now);
void ctui_wm_super_chooser_hello(SUPER *super, const char *role);
void ctui_wm_super_chooser_gone(SUPER *super, const char *role);
void ctui_wm_super_chooser_command(SUPER *super, int client,
                                   const CTUI_JSON *msg);
/* argv (shell-quoted) in a new tab of the terminal zone, in cwd (NULL:
 * the launcher's home) -- super_launcher.c */
void ctui_wm_super_tab_argv(SUPER *super, const char *cwd, char *const *argv);
void ctui_wm_super_devices_send(SUPER *super, int client);
void ctui_wm_super_devices_command(SUPER *super, int client,
                                   const CTUI_JSON *msg);
/* a notification action: acts on it if it's one of our plug-in notes */
void ctui_wm_super_dev_note_action(SUPER *super, unsigned note,
                                   const char *key);
void ctui_wm_super_dev_notes_clear(SUPER *super);

/* super_clip.c: the clipboard history */
void ctui_wm_super_clip_apply(SUPER *super);
void ctui_wm_super_clip_send(SUPER *super, int client);
void ctui_wm_super_clip_command(SUPER *super, int client, const CTUI_JSON *msg);
/* writes the history file now if it has changes */
void ctui_wm_super_clip_save_now(SUPER *super);

/* super_agents.c: the agents and their prompt popup */
void ctui_wm_super_agents_apply(SUPER *super);
/* stops them, answering what they had pending */
void ctui_wm_super_agents_stop(SUPER *super);
void ctui_wm_super_prompt_send(SUPER *super, int client);
void ctui_wm_super_prompt_command(SUPER *super, int client,
                                  const CTUI_JSON *msg);
void ctui_wm_super_prompt_hello(SUPER *super, int client);
void ctui_wm_super_prompt_gone(SUPER *super);
/* the ms until something's due (-1: nothing), and doing it: sending the
 * prompts, launching their popup, NM agent registration retries */
long ctui_wm_super_agents_next_ms(const SUPER *super, long now);
void ctui_wm_super_agents_tick(SUPER *super, long now);

/* super_layout.c: the zone layout editor, and the running layout for it
 * and the backdrops (hub roles "layout:SCREEN", "backdrop:SCREEN") */
void ctui_wm_super_layout_command(SUPER *super, int client,
                                  const CTUI_JSON *msg);
void ctui_wm_super_layout_hello(SUPER *super, int client, const char *screen);
/* after the zones changed: every screen's layout to its editor/backdrop */
void ctui_wm_super_layout_broadcast(SUPER *super);
/* the config to run: the edited layout's text if there is one, else the
 * file (NULL + err if neither loads) */
CTUI_WM_CONFIG *ctui_wm_super_layout_config(SUPER *super, char *err,
                                            size_t err_cap);
/* drops an unsaved edited layout (a SIGHUP: the file wins) */
void ctui_wm_super_layout_forget(SUPER *super);

/* super_launcher.c: the launcher, window placement, pinned apps */
void ctui_wm_super_launcher_apply(SUPER *super);
void ctui_wm_super_launcher_send(SUPER *super, int client);
void ctui_wm_super_launcher_command(SUPER *super, int client,
                                    const CTUI_JSON *msg);
/* {"cmd":"app"} from a built-in app: open a file, a command in a tab */
void ctui_wm_super_app_command(SUPER *super, int client, const CTUI_JSON *msg);
void ctui_wm_super_launcher_icons_send(SUPER *super);
void ctui_wm_super_launcher_icons_clear(SUPER *super);
/* moves windows that arrived for a pending ctrl+Enter into the zone */
void ctui_wm_super_place_check(SUPER *super);
/* appends the pinned apps to a windows snapshot */
void ctui_wm_super_pinned_json(SUPER *super, CTUI_BUF *buf);
/* super_shot.c: {"cmd":"screenshot","action":"take"|"captured"|
 * "failed"|"copy"} */
void ctui_wm_super_shot_command(SUPER *super, int client, const CTUI_JSON *msg);
/* the plugins' services ("lights" -> wiz, "mouse" -> hidpp, "keyboard" ->
 * apex) to match the
 * config */
void ctui_wm_super_psvc_apply(SUPER *super);
void ctui_wm_super_psvc_stop(SUPER *super);
/* {"cmd":"lights"|"mouse"|"keyboard",...} from a widget, to its service */
void ctui_wm_super_psvc_command(SUPER *super, int client, const CTUI_JSON *msg);
/* {"cmd":"window","action":"menu","id","launcher"} + where: the tasks
 * row's app menu (New window, the desktop actions, Minimize, Close) */
void ctui_wm_super_task_menu(SUPER *super, const CTUI_JSON *msg);
/* config text with app id pinned (added last to "launcher": {"pinned"})
 * or unpinned (every entry naming it, with or without ".desktop", taken
 * out), the rest byte for byte as it was: a new string, or NULL with err */
char *ctui_wm_super_pin_text(const char *text, const char *id, int pin,
                             char *err, size_t err_cap);

/* super_winmenu.c: {"cmd":"window-menu",...} from the WM: a right click
 * on a title bar; {"cmd":"window","action":"do","do","id"?}: a key action
 * on a window */
void ctui_wm_super_window_menu(SUPER *super, int client, const CTUI_JSON *msg);
/* {"cmd":"zone-click","output","x","y"} from the WM: the pane of a
 * terminal zone under a click that gave the zone the keyboard gets it */
void ctui_wm_super_zone_click(SUPER *super, int client, const CTUI_JSON *msg);
void ctui_wm_super_window_do(SUPER *super, const CTUI_JSON *msg);
/* {"cmd":"tab","action":"menu"|"group-menu","zone","tab","group"} +
 * where: a right click on a terminal zone's tab strip, on a tab (Arrange
 * as, New tab, grouping, Close tab) or a group's header (Fold, Ungroup,
 * Close its tabs); "repair" (super_zones.c) */
void ctui_wm_super_tab_command(SUPER *super, int client, const CTUI_JSON *msg);

/* super_start.c: {"cmd":"start", + the click (menu_click_from) or
 * "output"}: the start menu, at the start widget or centered on output */
void ctui_wm_super_start_command(SUPER *super, int client,
                                 const CTUI_JSON *msg);
/* the menu itself, from the config's "start" (NULL: the default), the
 * apps, the launcher's history (NULL, 0: none) and whether there's a
 * launcher (Run…): nodes under root, the actions in out (freed with
 * ctui_wm_super_start_free()); -1 and why in err for a bad "start" */
int ctui_wm_super_start_build(const CTUI_JSON *start, const CTUI_WM_APPS *apps,
                              const CTUI_WM_HIST *hist, int hist_count,
                              int launcher, CTUI_WM_MENU_NODE *root,
                              CTUI_WM_START *out, char *err, size_t err_cap);
void ctui_wm_super_start_free(CTUI_WM_START *start);
/* tells the start widgets whether the start menu is open (on a change) */
void ctui_wm_super_start_state(SUPER *super, int client);

/* super_launcher.c: the launcher's run (its history counts it, with a
 * launcher): kind "app" | "line" | "open" | "search" (arg its URL, line
 * what the history keeps; NULL for the others), mode "" | "tab" | "place" */
void ctui_wm_super_launcher_run(SUPER *super, const char *kind, const char *arg,
                                const char *mode, const char *line);

/* super_session.c: the session items (lock, suspend, then log out,
 * reboot, power off, each a submenu confirming it) under root; id_of
 * gives the menu id an action's item runs as, next_id the ids for the
 * separator and submenus (bumped) */
void ctui_wm_super_session_nodes(CTUI_WM_MENU_NODE *root,
                                 int (*id_of)(void *arg, const char *action),
                                 void *arg, int *next_id);
/* runs the session item called action ("lock", ...); -1 for none */
int ctui_wm_super_session_run(SUPER *super, const char *action);

/* super_session.c: {"cmd":"session","action":"menu"|"lock"|"suspend"|
 * "logout"|"reboot"|"poweroff","output"?}: the session menu (a local menu,
 * centered on output) or one of its items right away */
void ctui_wm_super_session_command(SUPER *super, int client,
                                   const CTUI_JSON *msg);

#endif
