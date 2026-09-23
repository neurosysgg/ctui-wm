/* signalfd/fork/exec/kill are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "super.h"

#include "battery.h"
#include "bluetooth.h"
#include "devices.h"
#include "bus.h"
#include "clipboard.h"
#include "ctui.h"
#include "hub.h"
#include "icons.h"
#include "kittyctl.h"
#include "kwin.h"
#include "launcher.h"
#include "media.h"
#include "menu.h"
#include "mux.h"
#include "network.h"
#include "notify.h"
#include "osd.h"
#include "outputs.h"
#include "tray.h"
#include "volume.h"
#include "wlclip.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define CTUI_WM_MAX_OUTPUTS 16
#define CTUI_WM_MAX_ARGS 128
/* a zone that dies within this long of starting counts as a crash */
#define CTUI_WM_CRASH_WINDOW_MS 5000
/* window list snapshots go out at most this often: a window retitling
 * itself several times a second (a spinner) would otherwise redraw every
 * window list as often */
#define CTUI_WM_WINDOWS_MIN_MS 150
/* ... and network ones: a scan changes every access point at once */
#define CTUI_WM_NETWORK_MIN_MS 200
/* this many crashes in a row and the zone is left down */
#define CTUI_WM_MAX_CRASHES 5

typedef struct {
  char screen[64];
  char zone[64];
  CTUI_WM_RECT rect;
  int out_w, out_h; /* the output's logical size */
  double out_scale;   /* and its scale (1 for a configured "size") */
  const CTUI_WM_ZONE *cfg;
  pid_t pid;          /* 0 = not running */
  long started_ms;
  long respawn_at_ms; /* 0 = no respawn scheduled */
  int crashes;
} CHILD;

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
/* how long a launch has to show its window */
#define CTUI_WM_PLACE_MS 20000

typedef struct {
  const char *config_path;
  int verbosity;
  CTUI_WM_CONFIG *cfg;
  CHILD *children;
  int child_count;
  char self_exe[4096];
  char runtime_dir[4096];
  char state_dir[4096];
  char watcher[4096 + 16];
  CTUI_WM_HUB *hub;
  sd_bus *bus;          /* NULL until a service needs it */
  CTUI_WM_NOTIFY notify;
  int notify_on;
  CTUI_WM_TRAY tray;
  int tray_on;
  /* the tray menu (menu.h) and where the click that asks for it came from:
   * the tray widget's zone, the column it hit and its cell grid */
  CTUI_WM_MENU menu;
  struct {
    char screen[64], zone[64];
    int col, cols, rows, xpixel, ypixel;
  } click;
  long menu_not_before;  /* like popup_not_before, for the menu popup */
  unsigned menu_gen[CTUI_WM_HUB_MAX_CLIENTS]; /* the menu each popup shows */
  char menu_closed_key[512]; /* the menu the popup just closed, and when */
  long menu_closed_at;
  CTUI_WM_OSD osd;
  int osd_on;
  long osd_not_before; /* like popup_not_before, for the OSD */
  /* popups: while notes are popped up and no popup process has said hello,
   * (re)launch one -- but not before this (monotonic ms), so a launch in
   * flight gets time to connect */
  long popup_not_before;
  /* the KWin bridge (kwin.h); snapshots are throttled: windows_dirty says
   * one is owed, windows_sent_ms when the last went out */
  CTUI_WM_KWIN kwin;
  int kwin_on;
  int windows_dirty;
  long windows_sent_ms;
  CTUI_WM_MEDIA media; /* MPRIS players (media.h) */
  int media_on;
  CTUI_WM_VOLUME volume; /* audio devices and streams (volume.h) */
  int volume_on;
  /* NetworkManager (network.h), on the system bus; snapshots throttled
   * like the window list's */
  sd_bus *sysbus;
  CTUI_WM_NETWORK network;
  int network_on;
  int network_dirty;
  long network_sent_ms;
  CTUI_WM_BATTERY battery; /* UPower + power profiles (battery.h), sysbus */
  int battery_on;
  CTUI_WM_BLUETOOTH bluetooth; /* bluez (bluetooth.h), sysbus */
  int bluetooth_on;
  CTUI_WM_DEVICES devices; /* UDisks2 (devices.h), sysbus */
  int devices_on;
  /* the plug-in notes we posted (newest last), and a volume to open once
   * it's mounted (a note's "Open" on an unmounted one) */
  struct {
    unsigned id;
    char *drive;
  } dev_notes[8];
  int dev_note_count;
  char *dev_open;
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
} SUPER;

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void mkdir_p(const char *path) {
  char tmp[4096];
  snprintf(tmp, sizeof tmp, "%s", path);
  for (char *p = tmp + 1; *p; p++) {
    if (*p == '/') {
      *p = '\0';
      mkdir(tmp, 0700);
      *p = '/';
    }
  }
  mkdir(tmp, 0700);
}

/* runs argv detached: its own session, $HOME as cwd, stdin on /dev/null,
 * none of the signals we block for the signalfd. The pid, -1 on failure;
 * reap() collects it like any other child. */
static pid_t spawn_detached(const char *const *argv) {
  pid_t pid = fork();
  if (pid == 0) {
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    setsid();
    const char *home = getenv("HOME");
    if (!home || chdir(home) != 0) {
      (void)!chdir("/");
    }
    int fd = open("/dev/null", O_RDONLY);
    if (fd > 0) {
      dup2(fd, 0);
      close(fd);
    }
    execvp(argv[0], (char *const *)argv);
    _exit(127);
  }
  ctui_logf(pid > 0 ? E_INF : E_ERR,
            "[CTUI_WM:SUPER] - started %s (pid %d) @ tick %d\n", argv[0],
            (int)pid, ctui_tick_advance());
  return pid;
}

static void init_dirs(SUPER *sv) {
  const char *rt = getenv("XDG_RUNTIME_DIR");
  snprintf(sv->runtime_dir, sizeof sv->runtime_dir, "%s/ctui-wm",
           rt && *rt ? rt : "/tmp");
  const char *st = getenv("XDG_STATE_HOME");
  const char *home = getenv("HOME");
  if (st && *st) {
    snprintf(sv->state_dir, sizeof sv->state_dir, "%s/ctui-wm", st);
  } else {
    snprintf(sv->state_dir, sizeof sv->state_dir, "%s/.local/state/ctui-wm",
             home ? home : "/tmp");
  }
  mkdir_p(sv->runtime_dir);
  mkdir_p(sv->state_dir);
  snprintf(sv->watcher, sizeof sv->watcher, "%s/watcher.py", sv->runtime_dir);
  ssize_t n = readlink("/proc/self/exe", sv->self_exe,
                       sizeof sv->self_exe - 1);
  sv->self_exe[n > 0 ? n : 0] = '\0';
}

/* loaded into every terminal zone's kitty (-o watcher=...): tells tab
 * strips (SIGUSR1) to re-read `ls` (widgets/tabstrip.c). Only strips that
 * need it: every refresh is an `ls` whose cost grows with the tab count,
 * so nudging every strip on every title change is quadratic and saturated
 * kitty at ~40 tabs. The visible strip follows titles/tabs; a hidden one
 * only hears about its own tab emptying or its window taking focus, and
 * catches up when its tab becomes active (a tab bar change). */
static const char WATCHER_PY[] =
    "# written by ctui-wm at startup -- edits are overwritten\n"
    "import os, signal\n"
    "\n"
    "def _is_strip(w):\n"
    "    return w.user_vars.get('" CTUI_WM_STRIP_VAR "') == '"
    CTUI_WM_STRIP_VALUE "'\n"
    "\n"
    "def _nudge_tab(tab):\n"
    "    for w in (tab or ()):\n"
    "        if _is_strip(w) and w.child.pid:\n"
    "            try:\n"
    "                os.kill(w.child.pid, signal.SIGUSR1)\n"
    "            except OSError:\n"
    "                pass\n"
    "\n"
    "def _active_tab(window):\n"
    "    tab = window.tabref()\n"
    "    tm = tab.tab_manager_ref() if tab else None\n"
    "    return tm.active_tab if tm else None\n"
    "\n"
    "def on_tab_bar_dirty(boss, window, data):\n"
    "    _nudge_tab(data['tab_manager'].active_tab)\n"
    "\n"
    "def on_focus_change(boss, window, data):\n"
    "    if data.get('focused') and _is_strip(window):\n"
    "        _nudge_tab(window.tabref())\n"
    "\n"
    "def on_close(boss, window, data):\n"
    "    tab = window.tabref()\n"
    "    _nudge_tab(tab)\n"
    "    active = _active_tab(window)\n"
    "    if active is not tab:\n"
    "        _nudge_tab(active)\n";

static void write_watcher(const SUPER *sv) {
  FILE *f = fopen(sv->watcher, "w");
  if (!f || fputs(WATCHER_PY, f) < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - can't write %s: %s\n", sv->watcher,
              strerror(errno));
  }
  if (f) {
    fclose(f);
  }
}

/* resolves every zone of every configured screen that's actually
 * connected; screens with an explicit "size" skip the compositor query */
static int plan_children(SUPER *sv, CTUI_WM_CONFIG *cfg, CHILD **out) {
  CTUI_WM_OUTPUT outputs[CTUI_WM_MAX_OUTPUTS];
  int output_count = -2; /* not queried yet */
  int total = 0;
  for (int s = 0; s < cfg->screen_count; s++) {
    total += cfg->screens[s].zone_count;
  }
  CHILD *children = calloc((size_t)(total ? total : 1), sizeof(*children));
  int n = 0;

  for (int s = 0; s < cfg->screen_count; s++) {
    const CTUI_WM_SCREEN *scr = &cfg->screens[s];
    int w = scr->width, h = scr->height;
    double scale = 1.0;
    if (!w || !h) {
      if (output_count == -2) {
        output_count = ctui_wm_outputs_query(outputs, CTUI_WM_MAX_OUTPUTS);
      }
      for (int o = 0; o < output_count; o++) {
        if (strcmp(outputs[o].name, scr->name) == 0) {
          w = outputs[o].width;
          h = outputs[o].height;
          scale = outputs[o].scale;
        }
      }
    }
    if (!w || !h) {
      ctui_logf(E_WRN,
                "[CTUI_WM:SUPER] - screen %s not connected (or size "
                "unknown), skipping its %d zone(s)\n",
                scr->name, scr->zone_count);
      continue;
    }
    for (int z = 0; z < scr->zone_count; z++) {
      CHILD *c = &children[n++];
      snprintf(c->screen, sizeof c->screen, "%s", scr->name);
      snprintf(c->zone, sizeof c->zone, "%s", scr->zones[z].name);
      c->cfg = &scr->zones[z];
      c->rect = ctui_wm_zone_rect(c->cfg, w, h);
      c->out_w = w;
      c->out_h = h;
      c->out_scale = scale;
    }
  }
  (void)sv;
  *out = children;
  return n;
}

/* argv storage for one child: pointers into a flat string arena */
typedef struct {
  char *argv[CTUI_WM_MAX_ARGS];
  int argc;
  char arena[8192];
  size_t used;
} ARGV;

static void arg(ARGV *a, const char *fmt, ...) {
  if (a->argc >= CTUI_WM_MAX_ARGS - 1) {
    return;
  }
  va_list ap;
  va_start(ap, fmt);
  char *dst = a->arena + a->used;
  int n = vsnprintf(dst, sizeof a->arena - a->used, fmt, ap);
  va_end(ap);
  if (n < 0 || a->used + (size_t)n + 1 > sizeof a->arena) {
    return;
  }
  a->used += (size_t)n + 1;
  a->argv[a->argc++] = dst;
  a->argv[a->argc] = NULL;
}

/* default keybindings of a terminal zone, as ctl commands; a zone's
 * "keys" adds to/overrides these ("" unbinds) */
static const char *const DEFAULT_KEYS[][2] = {
    {"ctrl+shift+t", "new-tab"},
    {"ctrl+shift+alt+1", "layout halves"},
    {"ctrl+shift+alt+2", "layout stack"},
    {"ctrl+shift+alt+3", "layout 55/27.5"},
    {"ctrl+shift+alt+4", "layout quad"},
};

static void map_key(const SUPER *sv, const CHILD *c, ARGV *a, const char *key,
                    const char *ctl) {
  if (!*ctl) {
    return;
  }
  arg(a, "-o");
  arg(a, "map=%s launch --type=background %s ctl --to=unix:%s %s", key,
      sv->self_exe, ctui_wm_zone_socket(c->screen, c->zone), ctl);
}

/* the kitty side of mux.h: splits only, no native tab bar (the strips are
 * the tab bar), the watcher, and the keybindings */
static void terminal_args(const SUPER *sv, const CHILD *c, ARGV *a) {
  arg(a, "-o");
  arg(a, "enabled_layouts=splits");
  arg(a, "-o");
  arg(a, "tab_bar_style=hidden");
  arg(a, "-o");
  arg(a, "watcher=%s", sv->watcher);
  const CTUI_WM_JSON *keys = ctui_wm_json_get(c->cfg->content, "keys");
  for (size_t i = 0; i < sizeof DEFAULT_KEYS / sizeof *DEFAULT_KEYS; i++) {
    if (!ctui_wm_json_get(keys, DEFAULT_KEYS[i][0])) {
      map_key(sv, c, a, DEFAULT_KEYS[i][0], DEFAULT_KEYS[i][1]);
    }
  }
  for (int i = 0; keys && keys->type == CTUI_WM_JSON_OBJECT && i < keys->count;
       i++) {
    map_key(sv, c, a, keys->keys[i], ctui_wm_json_str(&keys->items[i], ""));
  }
}

static void build_argv(const SUPER *sv, const CHILD *c, ARGV *a) {
  const CTUI_WM_ZONE *z = c->cfg;
  a->argc = 0;
  a->used = 0;
  arg(a, "kitten");
  arg(a, "panel");
  arg(a, "--output-name=%s", c->screen);
  arg(a, "--app-id=%s", ctui_wm_zone_namespace(c->screen, z));
  arg(a, "--focus-policy=on-demand");
  arg(a, "--layer=%s", z->layer);

  static const char *edge_names[] = {"none", "top", "bottom", "left",
                                     "right"};
  arg(a, "--edge=%s", edge_names[z->edge]);
  switch (z->edge) {
  case CTUI_WM_EDGE_TOP:
  case CTUI_WM_EDGE_BOTTOM:
    arg(a, "--lines=%dpx", c->rect.h);
    break;
  case CTUI_WM_EDGE_LEFT:
  case CTUI_WM_EDGE_RIGHT:
    arg(a, "--columns=%dpx", c->rect.w);
    break;
  case CTUI_WM_EDGE_NONE:
    /* kitty anchors a background-layer panel to every edge whatever
     * --edge says, so --columns/--lines alone don't hold its size: pin
     * all four margins too */
    arg(a, "--margin-left=%d", c->rect.x);
    arg(a, "--margin-top=%d", c->rect.y);
    arg(a, "--margin-right=%d", c->out_w - c->rect.x - c->rect.w);
    arg(a, "--margin-bottom=%d", c->out_h - c->rect.y - c->rect.h);
    arg(a, "--columns=%dpx", c->rect.w);
    arg(a, "--lines=%dpx", c->rect.h);
    break;
  }
  /* edge panels reserve their size by default; a non-reserving one has
   * to say so explicitly */
  if (z->edge != CTUI_WM_EDGE_NONE && !z->reserve) {
    arg(a, "--override-exclusive-zone");
    arg(a, "--exclusive-zone=0");
  }

  arg(a, "--listen-on=unix:%s", ctui_wm_zone_socket(c->screen, c->zone));
  arg(a, "-o");
  arg(a, "allow_remote_control=socket-only");
  /* kitty's config hot-reload is a ~16 MB helper process per panel; zones
   * get restarted by the supervisor instead */
  arg(a, "-o");
  arg(a, "auto_reload_config=-1");
  if (strcmp(ctui_wm_json_str(ctui_wm_json_get(z->content, "widget"), ""),
             "terminal") == 0) {
    terminal_args(sv, c, a);
  }
  for (int i = 0; z->kitty && i < z->kitty->count; i++) {
    const CTUI_WM_JSON *v = &z->kitty->items[i];
    arg(a, "-o");
    if (v->type == CTUI_WM_JSON_NUMBER) {
      arg(a, "%s=%g", z->kitty->keys[i], v->number);
    } else if (v->type == CTUI_WM_JSON_BOOL) {
      arg(a, "%s=%s", z->kitty->keys[i], v->boolean ? "yes" : "no");
    } else {
      arg(a, "%s=%s", z->kitty->keys[i], ctui_wm_json_str(v, ""));
    }
  }

  arg(a, "%s", sv->self_exe);
  arg(a, "zone");
  arg(a, "--config=%s", sv->config_path);
  if (sv->verbosity & E_INF) {
    arg(a, "-v");
  }
  arg(a, "%s/%s", c->screen, c->zone);
}

static void spawn(SUPER *sv, CHILD *c) {
  ARGV a;
  build_argv(sv, c, &a);

  char logdir[4096 + 160];
  snprintf(logdir, sizeof logdir, "%s/%s.%s", sv->state_dir, c->screen,
           c->zone);
  unlink(ctui_wm_zone_socket(c->screen, c->zone));
  mkdir_p(logdir);

  pid_t pid = fork();
  if (pid < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - fork failed for %s/%s: %s\n",
              c->screen, c->zone, strerror(errno));
    c->respawn_at_ms = now_ms() + 1000;
    return;
  }
  if (pid == 0) {
    /* the supervisor blocks these for signalfd; a child must start with
     * the default mask or kitty never sees SIGTERM */
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    setsid();
    /* each zone logs to its own ctui.log (ctui writes it to the cwd) */
    if (chdir(logdir) != 0) {
      _exit(127);
    }
    execvp(a.argv[0], a.argv);
    _exit(127);
  }
  c->pid = pid;
  c->started_ms = now_ms();
  c->respawn_at_ms = 0;
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - spawned %s/%s as pid %d (%dx%d @ %d,%d, layer "
            "%s)\n",
            c->screen, c->zone, (int)pid, c->rect.w, c->rect.h, c->rect.x,
            c->rect.y, c->cfg->layer);
}

static void reap(SUPER *sv) {
  int status;
  pid_t pid;
  while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
    for (int i = 0; i < sv->child_count; i++) {
      CHILD *c = &sv->children[i];
      if (c->pid != pid) {
        continue;
      }
      c->pid = 0;
      long lived = now_ms() - c->started_ms;
      c->crashes = lived < CTUI_WM_CRASH_WINDOW_MS ? c->crashes + 1 : 0;
      if (c->crashes >= CTUI_WM_MAX_CRASHES) {
        ctui_logf(E_ERR,
                  "[CTUI_WM:SUPER] - %s/%s died %d times within %dms of "
                  "starting; leaving it down (fix the config, then SIGHUP)\n",
                  c->screen, c->zone, c->crashes, CTUI_WM_CRASH_WINDOW_MS);
        continue;
      }
      /* 0.5s, 1s, 2s, 4s ... */
      long delay = c->crashes ? 500L << (c->crashes - 1) : 200;
      c->respawn_at_ms = now_ms() + delay;
      ctui_logf(E_WRN,
                "[CTUI_WM:SUPER] - %s/%s (pid %d) exited with status 0x%x "
                "after %ldms; respawning in %ldms\n",
                c->screen, c->zone, (int)pid, status, lived, delay);
    }
  }
}

/* SIGTERM, then SIGKILL whatever's still up after 3s */
static void stop_children(CHILD *children, int n) {
  for (int i = 0; i < n; i++) {
    if (children[i].pid > 0) {
      kill(children[i].pid, SIGTERM);
    }
  }
  long deadline = now_ms() + 3000;
  for (;;) {
    int alive = 0;
    for (int i = 0; i < n; i++) {
      CHILD *c = &children[i];
      if (c->pid > 0 && waitpid(c->pid, NULL, WNOHANG) == c->pid) {
        c->pid = 0;
      }
      alive += c->pid > 0;
    }
    if (!alive) {
      break;
    }
    if (now_ms() > deadline) {
      for (int i = 0; i < n; i++) {
        if (children[i].pid > 0) {
          kill(children[i].pid, SIGKILL);
          waitpid(children[i].pid, NULL, 0);
          children[i].pid = 0;
        }
      }
      break;
    }
    nanosleep(&(struct timespec){.tv_nsec = 50 * 1000 * 1000}, NULL);
  }
}

static void stop_all(SUPER *sv) {
  stop_children(sv->children, sv->child_count);
  free(sv->children);
  sv->children = NULL;
  sv->child_count = 0;
}

static int start_all(SUPER *sv) {
  sv->child_count = plan_children(sv, sv->cfg, &sv->children);
  for (int i = 0; i < sv->child_count; i++) {
    spawn(sv, &sv->children[i]);
  }
  ctui_logf(E_INF, "[CTUI_WM:SUPER] - %d zone(s) running @ tick %d\n",
            sv->child_count, ctui_tick_advance());
  return sv->child_count;
}

/* a running zone survives a reload untouched iff it would be started
 * exactly the same way and shows exactly the same content -- so editing
 * one zone doesn't kill the shells living in another */
static int same_zone(const SUPER *sv, const CHILD *a, const CHILD *b) {
  if (strcmp(a->screen, b->screen) != 0 || strcmp(a->zone, b->zone) != 0 ||
      !ctui_wm_json_equal(a->cfg->content, b->cfg->content)) {
    return 0;
  }
  ARGV aa, ab;
  build_argv(sv, a, &aa);
  build_argv(sv, b, &ab);
  if (aa.argc != ab.argc) {
    return 0;
  }
  for (int i = 0; i < aa.argc; i++) {
    if (strcmp(aa.argv[i], ab.argv[i]) != 0) {
      return 0;
    }
  }
  return 1;
}

static void reload(SUPER *sv) {
  char err[512];
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(sv->config_path, err, sizeof err);
  if (!cfg) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - reload failed, keeping the running "
              "config: %s\n",
              err);
    return;
  }
  CHILD *next;
  int n = plan_children(sv, cfg, &next);
  int kept = 0;
  for (int i = 0; i < n; i++) {
    for (int j = 0; j < sv->child_count; j++) {
      CHILD *old = &sv->children[j];
      if (old->pid > 0 && same_zone(sv, old, &next[i])) {
        next[i].pid = old->pid;
        next[i].started_ms = old->started_ms;
        next[i].crashes = old->crashes;
        old->pid = 0;
        kept++;
        break;
      }
    }
  }
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - reloading config: %d zone(s) unchanged, %d "
            "old one(s) stopped\n",
            kept, sv->child_count - kept);
  /* stop first: a changed zone's replacement reuses its socket path */
  stop_all(sv);
  ctui_wm_config_free(sv->cfg);
  sv->cfg = cfg;
  sv->children = next;
  sv->child_count = n;
  for (int i = 0; i < n; i++) {
    if (!next[i].pid) {
      spawn(sv, &next[i]);
    }
  }
}

/* --- notifications: the service, its popup, and the hub --- */

static void notify_broadcast(SUPER *sv) {
  CTUI_WM_BUF b = {0};
  ctui_wm_notify_json(&sv->notify, &b);
  ctui_wm_hub_broadcast(sv->hub, "notifications", b.s);
  ctui_wm_hub_broadcast(sv->hub, "popup", b.s);
  free(b.s);
}

/* a running zone on screen (NULL = any), whose kitty will host an overlay
 * (the notification popup, the OSD) */
static const CHILD *overlay_host(const SUPER *sv, const char *screen) {
  for (int i = 0; i < sv->child_count; i++) {
    const CHILD *c = &sv->children[i];
    if (c->pid > 0 && (!screen || strcmp(c->screen, screen) == 0)) {
      return c;
    }
  }
  return NULL;
}

static int px(CTUI_WM_LEN len, int of) {
  return (int)(len.percent ? len.value * of / 100.0 : len.value);
}

/* runs `ctui-wm <subcmd>` as an overlay os-panel (panel: `kitten panel`
 * settings, NULL-terminated) in host's kitty: one more window in a running
 * kitty costs ~7 MB, a panel of its own ~110. Its cwd (and so its
 * ctui.log) is <state dir>/<subcmd>. keep_focus leaves kitty's own idea of
 * the focused window alone -- but then kitty never reports the new
 * window's focus-out to it. Returns 1 on success. */
static int overlay_launch(const SUPER *sv, const CHILD *host,
                          const char *subcmd, const char *window_class,
                          const char *const *panel, int keep_focus) {
  const char *args[] = {sv->self_exe, subcmd, "-c", sv->config_path,
                        sv->verbosity == E_ALL ? "-v" : NULL, NULL};
  char cwd[4096 + 72];
  snprintf(cwd, sizeof cwd, "%s/%s", sv->state_dir, subcmd);
  mkdir_p(cwd);

  CTUI_WM_KITTY k = {0};
  snprintf(k.path, sizeof k.path, "%s",
           ctui_wm_zone_socket(host->screen, host->zone));
  CTUI_WM_LAUNCH spec = {.type = "os-panel",
                         .keep_focus = keep_focus,
                         .cwd = cwd,
                         .args = args,
                         .os_panel = panel,
                         .os_window_class = window_class};
  int id = ctui_wm_kitty_launch(&k, &spec);
  ctui_logf(id > 0 ? E_INF : E_WRN,
            "[CTUI_WM:SUPER] - %s launch in %s/%s: %s @ tick %d\n", subcmd,
            host->screen, host->zone, id > 0 ? "ok" : "failed",
            ctui_tick_advance());
  return id > 0;
}

/* the notification popup, top-right */
static void popup_launch(SUPER *sv) {
  const CHILD *host = overlay_host(sv, sv->cfg->notifications.screen);
  if (!host) {
    ctui_log(E_WRN, "[CTUI_WM:SUPER] - no running zone to show popups in\n");
    sv->popup_not_before = now_ms() + 2000;
    return;
  }
  const CTUI_WM_NOTIFY_CFG *nc = &sv->cfg->notifications;
  int width = px(nc->width, host->out_w), margin = px(nc->margin, host->out_w);
  char output[80], left[32], top[32], columns[32];
  snprintf(output, sizeof output, "output-name=%s", host->screen);
  snprintf(left, sizeof left, "margin-left=%d", host->out_w - width - margin);
  snprintf(top, sizeof top, "margin-top=%d", margin);
  snprintf(columns, sizeof columns, "columns=%dpx", width);
  /* "notification" is KWin's layer-shell namespace for that window type:
   * above everything, survives Show Desktop, not in Alt+Tab */
  const char *panel[] = {"edge=none", "layer=overlay", "focus-policy=not-allowed",
                         output, left, top, columns, "lines=4", NULL};
  /* a failure is usually a zone that's still starting up */
  sv->popup_not_before =
      now_ms() + (overlay_launch(sv, host, "popup", "notification", panel, 1) ? 5000 : 1000);
}

static void popup_check(SUPER *sv) {
  if (sv->notify_on && ctui_wm_notify_popups(&sv->notify) > 0 &&
      ctui_wm_hub_count(sv->hub, "popup") == 0 &&
      now_ms() >= sv->popup_not_before) {
    popup_launch(sv);
  }
}

/* the popup itself is (re)launched from the main loop, not from here:
 * that's a blocking kitty call, and this runs inside Notify() */
static void notify_changed(CTUI_WM_NOTIFY *n, void *userdata) {
  (void)n;
  notify_broadcast(userdata);
}

/* --- the on-screen display --- */

static void osd_send(SUPER *sv, int client) {
  CTUI_WM_BUF b = {0};
  ctui_wm_osd_json(&sv->osd, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "osd", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void osd_changed(void *userdata) { osd_send(userdata, -1); }

/* bottom center, like Plasma's: a bottom-edge os-panel narrowed by its
 * side margins, reserving nothing, as KWin's OnScreenDisplay type (the
 * "on-screen-display" namespace) */
static void osd_launch(SUPER *sv) {
  const CHILD *host = overlay_host(sv, sv->cfg->osd.screen);
  if (!host) {
    ctui_log(E_WRN, "[CTUI_WM:SUPER] - no running zone to show the OSD in\n");
    sv->osd_not_before = now_ms() + 2000;
    return;
  }
  const CTUI_WM_OSD_CFG *oc = &sv->cfg->osd;
  int width = px(oc->width, host->out_w);
  int side = (host->out_w - width) / 2;
  char output[80], left[32], right[32], bottom[32];
  snprintf(output, sizeof output, "output-name=%s", host->screen);
  snprintf(left, sizeof left, "margin-left=%d", side > 0 ? side : 0);
  snprintf(right, sizeof right, "margin-right=%d", side > 0 ? side : 0);
  snprintf(bottom, sizeof bottom, "margin-bottom=%d",
           px(oc->margin, host->out_h));
  const char *panel[] = {"edge=bottom",
                         "layer=overlay",
                         "focus-policy=not-allowed",
                         "override-exclusive-zone=yes",
                         "exclusive-zone=0",
                         output,
                         left,
                         right,
                         bottom,
                         "lines=3",
                         NULL};
  sv->osd_not_before =
      now_ms() + (overlay_launch(sv, host, "osd", "on-screen-display", panel, 1) ? 3000 : 1000);
}

static void osd_check(SUPER *sv) {
  if (sv->osd_on && sv->osd.visible && ctui_wm_hub_count(sv->hub, "osd") == 0 &&
      now_ms() >= sv->osd_not_before) {
    osd_launch(sv);
  }
}

/* starts/stops/retunes the OSD service to match the config */
static void osd_apply(SUPER *sv) {
  if (sv->cfg->osd.enabled && !sv->osd_on) {
    if (!sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    ctui_wm_osd_init(&sv->osd);
    sv->osd.changed = osd_changed;
    sv->osd.userdata = sv;
    sv->osd_on = sv->bus && ctui_wm_osd_bus(&sv->osd, sv->bus) == 0;
  } else if (!sv->cfg->osd.enabled && sv->osd_on) {
    ctui_wm_osd_free(&sv->osd);
    sv->osd_on = 0;
    osd_send(sv, -1);
  }
  sv->osd.timeout_ms = sv->cfg->osd.timeout_ms;
}

/* --- the system tray host --- */

/* the icon cache, started on first use */
static CTUI_WM_ICONS *icons(SUPER *sv);

static void set_path(char **field, const char *path) {
  if (path ? *field && strcmp(*field, path) == 0 : !*field) {
    return;
  }
  free(*field);
  *field = path ? strdup(path) : NULL;
}

/* each item's PNG: its pixmap, else its icon name */
static void tray_icons(SUPER *sv) {
  for (int i = 0; i < sv->tray.count; i++) {
    CTUI_WM_TRAY_ITEM *item = &sv->tray.items[i];
    const char *path =
        item->pixmap ? ctui_wm_icons_pixmap(icons(sv), item->pixmap,
                                            item->pixmap_w, item->pixmap_h)
                     : NULL;
    if (!path && item->icon && item->icon[0]) {
      path = ctui_wm_icons_name(icons(sv), item->icon, item->icon_theme_path);
    }
    set_path(&item->icon_path, path);
  }
}

static void tray_send(SUPER *sv, int client) {
  tray_icons(sv);
  CTUI_WM_BUF b = {0};
  ctui_wm_tray_json(&sv->tray, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "tray", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void tray_changed(CTUI_WM_TRAY *t, void *userdata) {
  SUPER *sv = userdata;
  /* an item that's gone takes its open menu with it */
  if (sv->menu.open && !ctui_wm_tray_find(t, sv->menu.key)) {
    ctui_wm_menu_close(&sv->menu);
  }
  tray_send(sv, -1);
}

/* --- the tray menu --- */

static void menu_send(SUPER *sv, int client) {
  CTUI_WM_BUF b = {0};
  ctui_wm_menu_json(&sv->menu, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "menu", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void menu_changed(CTUI_WM_MENU *m, void *userdata) {
  (void)m;
  menu_send(userdata, -1);
}

static const CHILD *find_child(const SUPER *sv, const char *screen,
                               const char *zone) {
  for (int i = 0; i < sv->child_count; i++) {
    const CHILD *c = &sv->children[i];
    if (c->pid > 0 && strcmp(c->screen, screen) == 0 &&
        strcmp(c->zone, zone) == 0) {
      return c;
    }
  }
  return NULL;
}

/* the tray host wants item's menu shown (a click on the tray widget) */
static void tray_menu(CTUI_WM_TRAY *t, CTUI_WM_TRAY_ITEM *item,
                      void *userdata) {
  (void)t;
  SUPER *sv = userdata;
  /* clicking the item whose menu is open closes it -- whichever of the
   * click and the popup's focus-out reaches us first */
  if (sv->menu.open && strcmp(sv->menu.key, item->key) == 0) {
    ctui_wm_menu_close(&sv->menu);
    return;
  }
  if (strcmp(sv->menu_closed_key, item->key) == 0 &&
      now_ms() - sv->menu_closed_at < 500) {
    return;
  }
  const CHILD *host = find_child(sv, sv->click.screen, sv->click.zone);
  if (!host) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - menu of %s: no zone %s/%s to show "
              "it at\n", item->key, sv->click.screen, sv->click.zone);
    return;
  }
  /* the zone's cell height in logical px (kitty reports device px),
   * rounded up: rounded down, a menu over a bottom bar covers its top */
  int rows = sv->click.rows > 0 ? sv->click.rows : 1;
  int cell_h = sv->click.ypixel > 0
                   ? (int)ceil(sv->click.ypixel / host->out_scale / rows)
                   : host->rect.h / rows;
  /* a zone in the upper half gets the menu below it, else above */
  sv->menu.up = host->rect.y + host->rect.h / 2 > host->out_h / 2;
  sv->menu.anchor_y =
      sv->menu.up ? host->rect.y : host->rect.y + host->rect.h;
  sv->menu.cell_h = cell_h > 0 ? cell_h : 16;
  sv->menu_not_before = 0;
  ctui_wm_menu_open(&sv->menu, sv->bus, item->key,
                    item->title && item->title[0] ? item->title : item->id,
                    item->service, item->menu);
}

/* the menu popup: under/over the click, as wide as the widest label */
static void menu_launch(SUPER *sv) {
  const CHILD *host = find_child(sv, sv->click.screen, sv->click.zone);
  if (!host) {
    ctui_wm_menu_close(&sv->menu);
    return;
  }
  int cols, lines;
  ctui_wm_menu_size(&sv->menu, &cols, &lines);
  int max_lines = host->out_h / sv->menu.cell_h - 2;
  if (lines > max_lines) {
    lines = max_lines > 1 ? max_lines : 1;
  }
  int zcols = sv->click.cols > 0 ? sv->click.cols : 1;
  int cell_w = sv->click.xpixel > 0
                   ? (int)ceil(sv->click.xpixel / host->out_scale / zcols)
                   : host->rect.w / zcols;
  int x = host->rect.x + sv->click.col * cell_w;
  if (x + cols * cell_w > host->out_w) {
    x = host->out_w - cols * cell_w;
  }
  int y = sv->menu.up ? sv->menu.anchor_y - lines * sv->menu.cell_h
                      : sv->menu.anchor_y;
  char output[80], left[32], top[32], columns[32], nlines[32];
  snprintf(output, sizeof output, "output-name=%s", host->screen);
  snprintf(left, sizeof left, "margin-left=%d", x > 0 ? x : 0);
  snprintf(top, sizeof top, "margin-top=%d", y > 0 ? y : 0);
  snprintf(columns, sizeof columns, "columns=%d", cols);
  snprintf(nlines, sizeof nlines, "lines=%d", lines);
  /* on-demand: the popup focuses itself, so the keyboard works and a
   * click anywhere else takes the focus away (which closes it) */
  const char *panel[] = {"edge=none", "layer=overlay",
                         "focus-policy=on-demand", output, left, top,
                         columns, nlines, NULL};
  /* "tooltip" is the closest KWin namespace to a menu (it has none for
   * popup menus); without one the menu would be a Normal window */
  int ok = overlay_launch(sv, host, "menu", "tooltip", panel, 1);
  sv->menu_not_before = now_ms() + (ok ? 3000 : 1000);
}

static void menu_check(SUPER *sv) {
  if (sv->menu.open && sv->menu.loaded &&
      ctui_wm_hub_count(sv->hub, "menu") == 0 &&
      now_ms() >= sv->menu_not_before) {
    menu_launch(sv);
  }
}

/* {"cmd": "menu", "action": "click"|"show"|"close", "gen", "id"} from the
 * popup; one about an older menu is dropped */
static void menu_command(SUPER *sv, const CTUI_WM_JSON *msg) {
  const char *action = ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "");
  unsigned gen = (unsigned)ctui_wm_json_num(ctui_wm_json_get(msg, "gen"), 0);
  int id = (int)ctui_wm_json_num(ctui_wm_json_get(msg, "id"), 0);
  if (!sv->menu.open || gen != sv->menu.gen) {
    return;
  }
  if (strcmp(action, "close") == 0) {
    snprintf(sv->menu_closed_key, sizeof sv->menu_closed_key, "%s",
             sv->menu.key);
    sv->menu_closed_at = now_ms();
    ctui_wm_menu_close(&sv->menu);
  } else if (strcmp(action, "click") == 0) {
    ctui_wm_menu_click(&sv->menu, id);
  } else if (strcmp(action, "show") == 0) {
    ctui_wm_menu_show(&sv->menu, id);
  }
}

/* starts/stops the tray host to match the config */
static void tray_apply(SUPER *sv) {
  if (sv->cfg->tray && !sv->tray_on) {
    if (!sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    ctui_wm_tray_init(&sv->tray);
    sv->tray.changed = tray_changed;
    sv->tray.menu = tray_menu;
    sv->tray.userdata = sv;
    sv->menu.changed = menu_changed;
    sv->menu.userdata = sv;
    sv->tray_on = sv->bus && ctui_wm_tray_bus(&sv->tray, sv->bus) == 0;
  } else if (!sv->cfg->tray && sv->tray_on) {
    ctui_wm_menu_close(&sv->menu);
    ctui_wm_tray_free(&sv->tray);
    sv->tray_on = 0;
    tray_send(sv, -1);
  }
}

/* --- the window list (KWin bridge) --- */

static void pinned_json(SUPER *sv, CTUI_WM_BUF *b);

static void windows_send(SUPER *sv, int client) {
  for (int i = 0; i < sv->kwin.count; i++) {
    CTUI_WM_WINDOW *w = &sv->kwin.windows[i];
    set_path(&w->icon_path, ctui_wm_icons_app(icons(sv), w->app, w->cls));
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_kwin_json(&sv->kwin, &b);
  pinned_json(sv, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "windows", b.s);
    sv->windows_dirty = 0;
    sv->windows_sent_ms = now_ms();
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void place_check(SUPER *sv);

static void kwin_changed(CTUI_WM_KWIN *k, void *userdata) {
  (void)k;
  SUPER *sv = userdata;
  sv->windows_dirty = 1;
  place_check(sv);
}

/* ms until an owed snapshot may go out (-1: none owed) */
static long windows_due(const SUPER *sv, long now) {
  if (!sv->windows_dirty) {
    return -1;
  }
  long at = sv->windows_sent_ms + CTUI_WM_WINDOWS_MIN_MS;
  return at > now ? at - now : 0;
}

/* starts/stops the KWin bridge to match the config */
static void kwin_apply(SUPER *sv) {
  if (sv->cfg->windows && !sv->kwin_on) {
    if (!sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    ctui_wm_kwin_init(&sv->kwin);
    sv->kwin.changed = kwin_changed;
    sv->kwin.userdata = sv;
    sv->kwin_on =
        sv->bus && ctui_wm_kwin_bus(&sv->kwin, sv->bus, sv->runtime_dir) == 0;
  } else if (!sv->cfg->windows && sv->kwin_on) {
    ctui_wm_kwin_free(&sv->kwin);
    sv->kwin_on = 0;
    windows_send(sv, -1);
  }
}

/* --- media players (MPRIS) --- */

static void media_send(SUPER *sv, int client) {
  CTUI_WM_BUF b = {0};
  ctui_wm_media_json(&sv->media, now_ms(), &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "media", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void media_changed(CTUI_WM_MEDIA *m, void *userdata) {
  (void)m;
  media_send(userdata, -1);
}

/* starts/stops following the players to match the config */
static void media_apply(SUPER *sv) {
  if (sv->cfg->media && !sv->media_on) {
    if (!sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    ctui_wm_media_init(&sv->media);
    sv->media.changed = media_changed;
    sv->media.userdata = sv;
    sv->media_on = sv->bus && ctui_wm_media_bus(&sv->media, sv->bus) == 0;
  } else if (!sv->cfg->media && sv->media_on) {
    ctui_wm_media_free(&sv->media);
    sv->media_on = 0;
    media_send(sv, -1);
  }
}

/* --- volume (pactl) --- */

static void volume_send(SUPER *sv, int client) {
  CTUI_WM_BUF b = {0};
  ctui_wm_volume_json(&sv->volume, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "volume", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void volume_changed(CTUI_WM_VOLUME *v, void *userdata) {
  (void)v;
  volume_send(userdata, -1);
}

/* starts/stops following the audio state to match the config */
static void volume_apply(SUPER *sv) {
  if (sv->cfg->volume && !sv->volume_on) {
    ctui_wm_volume_init(&sv->volume);
    sv->volume.changed = volume_changed;
    sv->volume.userdata = sv;
    if (ctui_wm_volume_start(&sv->volume) != 0) {
      ctui_log(E_WRN, "[CTUI_WM:SUPER] - can't run pactl; retrying\n");
    }
    sv->volume_on = 1;
  } else if (!sv->cfg->volume && sv->volume_on) {
    ctui_wm_volume_free(&sv->volume);
    sv->volume_on = 0;
    volume_send(sv, -1);
  }
}

/* --- icons --- */

static void launcher_icons_send(SUPER *sv);

/* a lookup finished: whoever shows icons gets them */
static void icons_changed(CTUI_WM_ICONS *ic, void *userdata) {
  (void)ic;
  SUPER *sv = userdata;
  if (sv->launch_icon_count) {
    launcher_icons_send(sv);
  }
  if (sv->tray_on) {
    tray_send(sv, -1);
  }
  if (sv->kwin_on) {
    sv->windows_dirty = 1;
  }
}

static CTUI_WM_ICONS *icons(SUPER *sv) {
  if (!sv->icons_on) {
    const char *cache = getenv("XDG_CACHE_HOME");
    const char *home = getenv("HOME");
    char dir[4096];
    if (cache && cache[0]) {
      snprintf(dir, sizeof dir, "%s/ctui-wm/icons", cache);
    } else {
      snprintf(dir, sizeof dir, "%s/.cache/ctui-wm/icons", home ? home : "/tmp");
    }
    ctui_wm_icons_init(&sv->icons, dir);
    sv->icons.changed = icons_changed;
    sv->icons.userdata = sv;
    sv->icons_on = 1;
  }
  return &sv->icons;
}

/* --- network (NetworkManager) --- */

static void network_send(SUPER *sv, int client) {
  CTUI_WM_BUF b = {0};
  ctui_wm_network_json(&sv->network, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "network", b.s);
    sv->network_dirty = 0;
    sv->network_sent_ms = now_ms();
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void network_changed(CTUI_WM_NETWORK *n, void *userdata) {
  (void)n;
  SUPER *sv = userdata;
  sv->network_dirty = 1;
}

/* ms until an owed snapshot may go out (-1: none owed) */
static long network_due(const SUPER *sv, long now) {
  if (!sv->network_dirty) {
    return -1;
  }
  long at = sv->network_sent_ms + CTUI_WM_NETWORK_MIN_MS;
  return at > now ? at - now : 0;
}

/* starts/stops following NetworkManager to match the config */
static void network_apply(SUPER *sv) {
  if (sv->cfg->network && !sv->network_on) {
    if (!sv->sysbus) {
      sv->sysbus = ctui_wm_bus_open_system();
    }
    ctui_wm_network_init(&sv->network);
    sv->network.changed = network_changed;
    sv->network.userdata = sv;
    sv->network_on =
        sv->sysbus && ctui_wm_network_bus(&sv->network, sv->sysbus) == 0;
  } else if (!sv->cfg->network && sv->network_on) {
    ctui_wm_network_free(&sv->network);
    sv->network_on = 0;
    network_send(sv, -1);
  }
}

/* --- batteries and the power profile (UPower) --- */

static void battery_send(SUPER *sv, int client) {
  CTUI_WM_BUF b = {0};
  ctui_wm_battery_json(&sv->battery, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "battery", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void battery_changed(CTUI_WM_BATTERY *b, void *userdata) {
  (void)b;
  battery_send(userdata, -1);
}

/* starts/stops following UPower to match the config */
static void battery_apply(SUPER *sv) {
  if (sv->cfg->battery && !sv->battery_on) {
    if (!sv->sysbus) {
      sv->sysbus = ctui_wm_bus_open_system();
    }
    ctui_wm_battery_init(&sv->battery);
    sv->battery.changed = battery_changed;
    sv->battery.userdata = sv;
    sv->battery_on =
        sv->sysbus && ctui_wm_battery_bus(&sv->battery, sv->sysbus) == 0;
    /* the sleep/lock block is powerdevil's, on the session bus */
    if (sv->battery_on && !sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    if (sv->battery_on && sv->bus) {
      ctui_wm_battery_session(&sv->battery, sv->bus);
    }
  } else if (!sv->cfg->battery && sv->battery_on) {
    ctui_wm_battery_free(&sv->battery);
    sv->battery_on = 0;
    battery_send(sv, -1);
  }
}

/* --- bluetooth (bluez) --- */

static void bluetooth_send(SUPER *sv, int client) {
  CTUI_WM_BUF b = {0};
  ctui_wm_bluetooth_json(&sv->bluetooth, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "bluetooth", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void bluetooth_changed(CTUI_WM_BLUETOOTH *bt, void *userdata) {
  (void)bt;
  bluetooth_send(userdata, -1);
}

/* starts/stops following bluez to match the config */
static void bluetooth_apply(SUPER *sv) {
  if (sv->cfg->bluetooth && !sv->bluetooth_on) {
    if (!sv->sysbus) {
      sv->sysbus = ctui_wm_bus_open_system();
    }
    ctui_wm_bluetooth_init(&sv->bluetooth);
    sv->bluetooth.changed = bluetooth_changed;
    sv->bluetooth.userdata = sv;
    sv->bluetooth_on =
        sv->sysbus && ctui_wm_bluetooth_bus(&sv->bluetooth, sv->sysbus) == 0;
  } else if (!sv->cfg->bluetooth && sv->bluetooth_on) {
    ctui_wm_bluetooth_free(&sv->bluetooth);
    sv->bluetooth_on = 0;
    bluetooth_send(sv, -1);
  }
}

/* --- disks and devices (UDisks2) --- */

static void devices_open(SUPER *sv, const char *id);

static void devices_send(SUPER *sv, int client) {
  CTUI_WM_BUF b = {0};
  ctui_wm_devices_json(&sv->devices, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "devices", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void dev_note_forget(SUPER *sv, int i) {
  free(sv->dev_notes[i].drive);
  memmove(&sv->dev_notes[i], &sv->dev_notes[i + 1],
          (size_t)(sv->dev_note_count - i - 1) * sizeof sv->dev_notes[0]);
  sv->dev_note_count--;
}

static void dev_notes_clear(SUPER *sv) {
  while (sv->dev_note_count) {
    dev_note_forget(sv, 0);
  }
  free(sv->dev_open);
  sv->dev_open = NULL;
}

/* posts (or, while it's still around, updates) a drive's plug-in note into
 * our own notification store: no bus round trip, and its actions come
 * back through the hub's "invoke" (dev_note_action) */
static void dev_note_post(SUPER *sv, const char *drive) {
  CTUI_WM_DEV_NOTE dn;
  if (ctui_wm_devices_note(&sv->devices, drive, &dn) < 0) {
    return;
  }
  const char *actions[2 * (CTUI_WM_DEV_NOTE_OPENS + 1) + 1];
  for (int a = 0; a < dn.action_count; a++) {
    actions[a * 2] = dn.keys[a];
    actions[a * 2 + 1] = dn.labels[a];
  }
  actions[dn.action_count * 2] = NULL;
  int k = 0;
  while (k < sv->dev_note_count && strcmp(sv->dev_notes[k].drive, drive)) {
    k++;
  }
  CTUI_WM_NOTE_SPEC spec = {.app = "Devices",
                            .icon = "drive-removable-media",
                            .summary = dn.summary,
                            .body = dn.body,
                            .actions = actions,
                            .replaces_id =
                                k < sv->dev_note_count ? sv->dev_notes[k].id : 0,
                            .urgency = 1,
                            .timeout_ms = -1};
  unsigned id = ctui_wm_notify_add(&sv->notify, &spec, now_ms());
  if (k == sv->dev_note_count) {
    if (k == (int)(sizeof sv->dev_notes / sizeof sv->dev_notes[0])) {
      dev_note_forget(sv, 0);
      k--;
    }
    sv->dev_notes[k].drive = strdup(drive);
    sv->dev_note_count++;
  }
  sv->dev_notes[k].id = id;
}

/* after a udisks change: notes for what was plugged in, notes of drives
 * that are gone closed, and a pending "Open" carried out */
static void dev_notes_update(SUPER *sv) {
  const char *plugged[8];
  int n = ctui_wm_devices_take_plugged(&sv->devices, plugged, 8);
  for (int i = 0; sv->notify_on && i < n; i++) {
    dev_note_post(sv, plugged[i]);
  }
  for (int i = 0; i < sv->dev_note_count;) {
    CTUI_WM_DEV_NOTE dn;
    unsigned id = sv->dev_notes[i].id;
    if (!sv->notify_on || !ctui_wm_notify_get(&sv->notify, id)) {
      dev_note_forget(sv, i);
    } else if (ctui_wm_devices_note(&sv->devices, sv->dev_notes[i].drive,
                                    &dn) < 0) {
      dev_note_forget(sv, i);
      ctui_wm_notify_close(&sv->notify, id, CTUI_WM_CLOSED_BY_CALL);
    } else {
      i++;
    }
  }
  const CTUI_WM_DEV_VOLUME *v = NULL;
  for (int i = 0; sv->dev_open && i < sv->devices.volume_count; i++) {
    if (strcmp(sv->devices.volumes[i].path, sv->dev_open) == 0) {
      v = &sv->devices.volumes[i];
    }
  }
  if (sv->dev_open && (!v || v->error || v->mount)) {
    char *id = sv->dev_open;
    sv->dev_open = NULL;
    if (v && v->mount && !v->error) {
      devices_open(sv, id);
    }
    free(id);
  }
}

static void devices_changed(CTUI_WM_DEVICES *dv, void *userdata) {
  (void)dv;
  devices_send(userdata, -1);
  dev_notes_update(userdata);
}

/* starts/stops following udisks to match the config */
static void devices_apply(SUPER *sv) {
  if (sv->cfg->devices && !sv->devices_on) {
    if (!sv->sysbus) {
      sv->sysbus = ctui_wm_bus_open_system();
    }
    ctui_wm_devices_init(&sv->devices);
    sv->devices.changed = devices_changed;
    sv->devices.userdata = sv;
    sv->devices_on =
        sv->sysbus && ctui_wm_devices_bus(&sv->devices, sv->sysbus) == 0;
  } else if (!sv->cfg->devices && sv->devices_on) {
    ctui_wm_devices_free(&sv->devices);
    dev_notes_clear(sv);
    sv->devices_on = 0;
    devices_send(sv, -1);
  }
  if (sv->devices_on && sv->devices.show_all != sv->cfg->devices_all) {
    sv->devices.show_all = sv->cfg->devices_all;
    devices_send(sv, -1);
  }
}

/* opens a mounted volume in the file manager: xdg-open, detached */
static void devices_open(SUPER *sv, const char *id) {
  const char *mount = ctui_wm_devices_mount_of(&sv->devices, id);
  if (!mount) {
    return;
  }
  ctui_logf(E_INF, "[CTUI_WM:DEVICES] - xdg-open %s @ tick %d\n", mount,
            ctui_tick_advance());
  const char *argv[] = {"xdg-open", mount, NULL};
  spawn_detached(argv);
}

/* a plug-in note's action: "open:<id>" (mounting it first if needed) or
 * "remove:<id>"; anything else isn't ours */
static void dev_note_action(SUPER *sv, unsigned note, const char *key) {
  int ours = 0;
  for (int i = 0; i < sv->dev_note_count; i++) {
    ours |= sv->dev_notes[i].id == note;
  }
  if (!ours || !sv->devices_on) {
    return;
  }
  if (strncmp(key, "remove:", 7) == 0) {
    ctui_wm_devices_command(&sv->devices, "remove", key + 7);
  } else if (strncmp(key, "open:", 5) == 0) {
    const char *id = key + 5;
    free(sv->dev_open);
    sv->dev_open = NULL;
    if (ctui_wm_devices_mount_of(&sv->devices, id)) {
      devices_open(sv, id);
    } else if (ctui_wm_devices_command(&sv->devices, "mount", id) == 0) {
      sv->dev_open = strdup(id);
    }
  }
}

/* --- the clipboard history --- */

/* after a change, the history file is written this much later */
#define CTUI_WM_CLIP_SAVE_MS 1000

static void clip_send(SUPER *sv, int client) {
  CTUI_WM_BUF b = {0};
  ctui_wm_clipboard_json(&sv->clip, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "clipboard", b.s);
    ctui_wm_hub_broadcast(sv->hub, "clippopup", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void clip_changed(CTUI_WM_CLIPBOARD *c, void *userdata) {
  SUPER *sv = userdata;
  if (c->dirty && !sv->clip_save_at) {
    sv->clip_save_at = now_ms() + CTUI_WM_CLIP_SAVE_MS;
  }
  clip_send(sv, -1);
}

/* an entry was picked (or the DBus set/cleared the contents) */
static void clip_own(CTUI_WM_CLIPBOARD *c, const char *text, size_t len,
                     void *userdata) {
  (void)c;
  SUPER *sv = userdata;
  ctui_wm_wlclip_set(&sv->wlclip, text, len);
}

static void clip_got(CTUI_WM_WLCLIP *w, const char *text, size_t len,
                     void *userdata) {
  (void)w;
  SUPER *sv = userdata;
  if (text) {
    ctui_wm_clipboard_add(&sv->clip, text, len);
  } else {
    ctui_wm_clipboard_foreign(&sv->clip);
  }
}

/* klipper's "prevent empty clipboard": when the owner of the clipboard
 * exits, its content would be gone -- put the newest entry back */
static void clip_emptied(CTUI_WM_WLCLIP *w, void *userdata) {
  (void)w;
  SUPER *sv = userdata;
  if (sv->clip.count > 0) {
    ctui_log(E_INF, "[CTUI_WM:CLIP] - clipboard emptied; restoring the "
                    "newest entry\n");
    ctui_wm_clipboard_select(&sv->clip, sv->clip.items[0].id);
  } else {
    ctui_wm_clipboard_foreign(&sv->clip);
  }
}

/* --- keyboard popups (the clipboard's, the launcher) --- */

/* show the popup, or (toggle) hide it if it's up or on its way */
static void kbd_popup_toggle(SUPER *sv, POPUP *p, int toggle) {
  int up = ctui_wm_hub_count(sv->hub, p->role) > 0;
  int launching =
      !up && p->launched_at && now_ms() - p->launched_at < 3000;
  if (toggle && (up || launching)) {
    if (up) {
      ctui_wm_hub_broadcast(sv->hub, p->role, p->close_msg);
    } else {
      p->cancel = 1;
    }
    p->wanted = 0;
    return;
  }
  if (!up && !launching) {
    p->wanted = 1;
    p->cancel = 0;
  }
}

/* its hello: close it right away if it was toggled off while launching */
static void kbd_popup_hello(SUPER *sv, POPUP *p, int client) {
  if (p->cancel) {
    p->cancel = 0;
    ctui_wm_hub_send(sv->hub, client, p->close_msg);
  }
}

/* centered, a quarter down the screen, keyboard-focused: `ctui-wm subcmd`
 * in a zone on screen (NULL: any) */
static void kbd_popup_launch(SUPER *sv, POPUP *p, const char *subcmd,
                         const char *screen, CTUI_WM_LEN len, int rows) {
  p->wanted = 0;
  const CHILD *host = overlay_host(sv, screen);
  if (!host) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - no running zone to show %s in\n",
              subcmd);
    return;
  }
  int width = px(len, host->out_w);
  width = width < host->out_w ? width : host->out_w;
  char output[80], left[32], top[32], columns[32], lines[32];
  snprintf(output, sizeof output, "output-name=%s", host->screen);
  snprintf(left, sizeof left, "margin-left=%d", (host->out_w - width) / 2);
  snprintf(top, sizeof top, "margin-top=%d", host->out_h / 4);
  snprintf(columns, sizeof columns, "columns=%dpx", width);
  snprintf(lines, sizeof lines, "lines=%d", rows);
  const char *panel[] = {"edge=none", "layer=overlay",
                         "focus-policy=on-demand", output, left, top,
                         columns, lines, NULL};
  /* "dialog", not the tray menu's "tooltip": KWin activates a new dialog
   * layer surface (so the keyboard works without a click), but never a
   * tooltip. Without keep_focus, so a click elsewhere is a focus-out. */
  if (overlay_launch(sv, host, subcmd, "dialog", panel, 0)) {
    p->launched_at = now_ms();
  }
}

static void clip_dbus_popup(CTUI_WM_CLIPBOARD *c, void *userdata) {
  (void)c;
  SUPER *sv = userdata;
  kbd_popup_toggle(sv, &sv->clip_pop, 0);
}

static void clip_save_now(SUPER *sv) {
  sv->clip_save_at = 0;
  if (sv->clip.dirty) {
    ctui_wm_clipboard_save(&sv->clip);
  }
}

/* starts/stops/retunes the clipboard history to match the config */
static void clip_apply(SUPER *sv) {
  const CTUI_WM_CLIPBOARD_CFG *cc = &sv->cfg->clipboard;
  if (cc->enabled && !sv->clip_on) {
    ctui_wm_clipboard_init(&sv->clip);
    sv->clip.changed = clip_changed;
    sv->clip.own = clip_own;
    sv->clip.popup = clip_dbus_popup;
    sv->clip.userdata = sv;
    sv->clip.history = cc->history;
    if (cc->save) {
      char path[4096 + 32];
      snprintf(path, sizeof path, "%s/clipboard.json", sv->state_dir);
      sv->clip.path = strdup(path);
      ctui_wm_clipboard_load(&sv->clip);
    }
    if (!sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    if (sv->bus) {
      ctui_wm_clipboard_bus(&sv->clip, sv->bus);
    }
    sv->wlclip = (CTUI_WM_WLCLIP){
        .got = clip_got, .emptied = clip_emptied, .userdata = sv};
    ctui_wm_wlclip_open(&sv->wlclip);
    sv->clip_on = 1;
  } else if (!cc->enabled && sv->clip_on) {
    clip_save_now(sv);
    ctui_wm_wlclip_close(&sv->wlclip);
    ctui_wm_clipboard_free(&sv->clip);
    sv->clip_on = 0;
    clip_send(sv, -1);
    return;
  }
  if (!sv->clip_on) {
    return;
  }
  ctui_wm_clipboard_set_history(&sv->clip, cc->history);
  if (!cc->save && sv->clip.path) {
    free(sv->clip.path);
    sv->clip.path = NULL;
  } else if (cc->save && !sv->clip.path) {
    char path[4096 + 32];
    snprintf(path, sizeof path, "%s/clipboard.json", sv->state_dir);
    sv->clip.path = strdup(path);
    sv->clip.dirty = 1;
    clip_save_now(sv);
  }
}

static void clip_command(SUPER *sv, const CTUI_WM_JSON *msg) {
  const char *action = ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "");
  unsigned id = (unsigned)ctui_wm_json_num(ctui_wm_json_get(msg, "id"), 0);
  if (strcmp(action, "select") == 0) {
    ctui_wm_clipboard_select(&sv->clip, id);
  } else if (strcmp(action, "remove") == 0) {
    ctui_wm_clipboard_remove(&sv->clip, id);
  } else if (strcmp(action, "clear") == 0) {
    ctui_wm_clipboard_clear(&sv->clip);
  } else if (strcmp(action, "popup") == 0) {
    kbd_popup_toggle(sv, &sv->clip_pop, 1);
  }
  /* "close": the popup is going; its hangup says the same */
}

/* --- the launcher --- */

static void launcher_send(SUPER *sv, int client) {
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_add(&b, "{\"launcher\":", 12);
  ctui_wm_launcher_hist_json(&sv->launcher, &b);
  ctui_wm_buf_add(&b, "}", 1);
  ctui_wm_hub_send(sv->hub, client, b.s);
  free(b.s);
}

/* starts/stops the launcher to match the config */
static void launcher_apply(SUPER *sv) {
  const CTUI_WM_LAUNCHER_CFG *lc = &sv->cfg->launcher;
  if (lc->enabled && !sv->launcher_on) {
    ctui_wm_launcher_init(&sv->launcher);
    snprintf(sv->launcher_path, sizeof sv->launcher_path,
             "%s/launcher.json", sv->state_dir);
    sv->launcher.hist_max = lc->history;
    ctui_wm_launcher_hist_read(&sv->launcher, sv->launcher_path);
    sv->launcher_on = 1;
  } else if (!lc->enabled && sv->launcher_on) {
    ctui_wm_launcher_free(&sv->launcher);
    sv->launcher_on = 0;
  }
  if (sv->launcher_on) {
    sv->launcher.hist_max = lc->history;
    /* for the pinned apps: a reload is also how a new pin gets its app */
    ctui_wm_apps_scan(&sv->launcher.apps, NULL);
    sv->windows_dirty = sv->kwin_on;
  }
}

/* the terminal zone shift/ctrl+Enter aim at: the configured one, else the
 * first "terminal" zone; NULL if there's none */
static const CHILD *launcher_zone(const SUPER *sv) {
  const char *want = sv->cfg->launcher.zone;
  for (int i = 0; i < sv->child_count; i++) {
    const CHILD *c = &sv->children[i];
    char name[130];
    snprintf(name, sizeof name, "%s/%s", c->screen, c->zone);
    const char *widget =
        ctui_wm_json_str(ctui_wm_json_get(c->cfg->content, "widget"), "");
    if (want ? strcmp(want, name) == 0 : strcmp(widget, "terminal") == 0) {
      return c;
    }
  }
  return NULL;
}

/* opens a tab in the terminal zone running line */
static void launcher_tab(SUPER *sv, const char *line) {
  const CHILD *z = launcher_zone(sv);
  if (!z || z->pid <= 0) {
    ctui_log(E_WRN, "[CTUI_WM:LAUNCHER] - no running terminal zone for a "
                    "tab\n");
    return;
  }
  CTUI_WM_KITTY k = {0};
  snprintf(k.path, sizeof k.path, "%s", ctui_wm_zone_socket(z->screen, z->zone));
  CTUI_WM_MUX mux;
  if (ctui_wm_mux_load(&mux, &k) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:LAUNCHER] - can't read %s/%s's tabs\n",
              z->screen, z->zone);
    return;
  }
  int rc = ctui_wm_mux_new_tab(&k, &mux, sv->launcher.home, line);
  ctui_logf(rc == 0 ? E_INF : E_WRN,
            "[CTUI_WM:LAUNCHER] - tab in %s/%s for \"%s\": %s @ tick %d\n",
            z->screen, z->zone, line, rc == 0 ? "ok" : "failed",
            ctui_tick_advance());
  ctui_wm_mux_free(&mux);
}

/* argv as one shell line, every word single-quoted */
static void quote_argv(char *const *argv, CTUI_WM_BUF *b) {
  for (int i = 0; argv[i]; i++) {
    ctui_wm_buf_add(b, i ? " '" : "'", i ? 2 : 1);
    for (const char *p = argv[i]; *p; p++) {
      if (*p == '\'') {
        ctui_wm_buf_add(b, "'\\''", 4);
      } else {
        ctui_wm_buf_add(b, p, 1);
      }
    }
    ctui_wm_buf_add(b, "'", 1);
  }
}

static void place_add(SUPER *sv, pid_t pid, const char *app) {
  if (!sv->kwin_on) {
    ctui_log(E_WRN, "[CTUI_WM:LAUNCHER] - ctrl+Enter needs the KWin bridge "
                    "(a top-level \"windows\" object)\n");
    return;
  }
  if (sv->place_count == CTUI_WM_MAX_PLACES) {
    free(sv->places[0].app);
    memmove(sv->places, sv->places + 1,
            (CTUI_WM_MAX_PLACES - 1) * sizeof *sv->places);
    sv->place_count--;
  }
  sv->places[sv->place_count++] =
      (PLACE){.pid = pid,
              .app = app ? strdup(app) : NULL,
              .seq = sv->kwin.next_seq,
              .until = now_ms() + CTUI_WM_PLACE_MS};
}

/* pid is ancestor or one of its descendants (a few levels up /proc) */
static int descends_from(pid_t pid, pid_t ancestor) {
  for (int depth = 0; pid > 1 && depth < 8; depth++) {
    if (pid == ancestor) {
      return 1;
    }
    char path[64], buf[512];
    snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
    FILE *f = fopen(path, "r");
    if (!f) {
      return 0;
    }
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    /* "pid (comm) state ppid ...", comm may hold anything but ')' last */
    char *rp = strrchr(buf, ')');
    int ppid;
    if (!rp || sscanf(rp + 1, " %*c %d", &ppid) != 1) {
      return 0;
    }
    pid = ppid;
  }
  return 0;
}

/* moves windows that arrived for a pending ctrl+Enter into the zone */
static void place_check(SUPER *sv) {
  long now = now_ms();
  const CHILD *z = sv->place_count ? launcher_zone(sv) : NULL;
  for (int i = 0; i < sv->place_count; i++) {
    PLACE *p = &sv->places[i];
    const CTUI_WM_WINDOW *hit = NULL;
    const CTUI_WM_APP *app =
        p->app && sv->launcher_on ? ctui_wm_apps_find(&sv->launcher.apps, p->app)
                                  : NULL;
    for (int k = 0; z && !hit && k < sv->kwin.count; k++) {
      const CTUI_WM_WINDOW *w = &sv->kwin.windows[k];
      if (w->seq >= p->seq &&
          ((w->pid > 0 && p->pid > 0 && descends_from(w->pid, p->pid)) ||
           (app && ctui_wm_apps_owns(app, w->app, w->cls)))) {
        hit = w;
      }
    }
    if (hit) {
      ctui_wm_kwin_place(&sv->kwin, hit->id, z->screen, z->rect.x, z->rect.y,
                         z->rect.w, z->rect.h);
    } else if (z && now < p->until) {
      continue;
    } else {
      ctui_logf(E_WRN, "[CTUI_WM:LAUNCHER] - no window to place for pid %d "
                "(%s)\n", (int)p->pid, z ? "timed out" : "no terminal zone");
    }
    free(p->app);
    memmove(p, p + 1, (size_t)(sv->place_count - i - 1) * sizeof *p);
    sv->place_count--;
    i--;
  }
}

/* spawn_detached() under `ctui-wm run` (run.h), so a launch that fails
 * right away says so in a notification */
static pid_t spawn_run(SUPER *sv, const char *name, const char *const *argv) {
  int n = 0;
  while (argv[n]) {
    n++;
  }
  const char **a = malloc((size_t)(n + 5) * sizeof *a);
  char name_arg[512];
  snprintf(name_arg, sizeof name_arg, "--name=%s", name);
  a[0] = sv->self_exe;
  a[1] = "run";
  a[2] = name_arg;
  a[3] = "--";
  memcpy(a + 4, argv, (size_t)(n + 1) * sizeof *a);
  pid_t pid = spawn_detached(a);
  free(a);
  return pid;
}

/* {"cmd":"launcher","action":"run","kind":"app"|"line"|"open","arg",
 * "mode":""|"tab"|"place"} from the popup (or a pinned app's click) */
static void launcher_run(SUPER *sv, const char *kind, const char *arg,
                         const char *mode) {
  int tab = strcmp(mode, "tab") == 0, place = strcmp(mode, "place") == 0;
  long now = (long)time(NULL);
  if (strcmp(kind, "app") == 0) {
    /* rescanned each time: it's ~20 ms, and catches new installs */
    ctui_wm_apps_scan(&sv->launcher.apps, NULL);
    const CTUI_WM_APP *app = ctui_wm_apps_find(&sv->launcher.apps, arg);
    char **argv = app ? ctui_wm_apps_argv(app) : NULL;
    if (!argv) {
      ctui_logf(E_WRN, "[CTUI_WM:LAUNCHER] - can't start app \"%s\"\n", arg);
      return;
    }
    ctui_wm_launcher_hist_add(&sv->launcher, 1, app->id, now);
    if (app->terminal || tab) {
      CTUI_WM_BUF line = {0};
      quote_argv(argv, &line);
      launcher_tab(sv, line.s);
      free(line.s);
    } else {
      pid_t pid = spawn_run(sv, app->name, (const char *const *)argv);
      if (pid > 0 && place) {
        place_add(sv, pid, app->id);
      }
    }
    ctui_wm_apps_argv_free(argv);
  } else if (strcmp(kind, "line") == 0 && *arg) {
    ctui_wm_launcher_hist_add(&sv->launcher, 0, arg, now);
    if (tab) {
      launcher_tab(sv, arg);
    } else {
      const char *sh = getenv("SHELL");
      const char *argv[] = {sh && *sh ? sh : "/bin/sh", "-c", arg, NULL};
      pid_t pid = spawn_run(sv, arg, argv);
      if (pid > 0 && place) {
        place_add(sv, pid, NULL);
      }
    }
  } else if (strcmp(kind, "open") == 0 && *arg) {
    const char *argv[] = {"xdg-open", arg, NULL};
    spawn_run(sv, arg, argv);
    return;
  } else {
    return;
  }
  if (ctui_wm_launcher_hist_write(&sv->launcher, sv->launcher_path) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:LAUNCHER] - can't write %s\n",
              sv->launcher_path);
  }
}

/* the popup's icons found since the last time:
 * {"launcher_icons":{"<Icon= name>":"<png>",...}} */
static void launcher_icons_send(SUPER *sv) {
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_add(&b, "{\"launcher_icons\":{", 19);
  int n = 0;
  for (int i = 0; i < sv->launch_icon_count; i++) {
    if (sv->launch_icons[i].sent) {
      continue;
    }
    const char *path =
        ctui_wm_icons_name(icons(sv), sv->launch_icons[i].name, NULL);
    if (!path) {
      continue; /* still looked up (or none: then it's never sent) */
    }
    sv->launch_icons[i].sent = 1;
    if (n++) {
      ctui_wm_buf_add(&b, ",", 1);
    }
    ctui_wm_json_quote(&b, sv->launch_icons[i].name);
    ctui_wm_buf_add(&b, ":", 1);
    ctui_wm_json_quote(&b, path);
  }
  ctui_wm_buf_add(&b, "}}", 2);
  if (n) {
    ctui_wm_hub_send(sv->hub, sv->launch_icon_client, b.s);
  }
  free(b.s);
}

static void launcher_icons_clear(SUPER *sv) {
  for (int i = 0; i < sv->launch_icon_count; i++) {
    free(sv->launch_icons[i].name);
  }
  free(sv->launch_icons);
  sv->launch_icons = NULL;
  sv->launch_icon_count = 0;
}

/* {"cmd":"launcher","action":"icons","names":[...]} from the popup */
static void launcher_icons_want(SUPER *sv, int client,
                                const CTUI_WM_JSON *names) {
  if (client != sv->launch_icon_client) {
    launcher_icons_clear(sv);
    sv->launch_icon_client = client;
  }
  int count = names && names->type == CTUI_WM_JSON_ARRAY ? names->count : 0;
  for (int i = 0; i < count; i++) {
    const char *name = ctui_wm_json_str(&names->items[i], "");
    int have = !*name;
    for (int k = 0; k < sv->launch_icon_count && !have; k++) {
      have = strcmp(sv->launch_icons[k].name, name) == 0;
    }
    if (!have) {
      sv->launch_icons =
          realloc(sv->launch_icons, (size_t)(sv->launch_icon_count + 1) *
                                        sizeof *sv->launch_icons);
      sv->launch_icons[sv->launch_icon_count].name = strdup(name);
      sv->launch_icons[sv->launch_icon_count++].sent = 0;
    }
  }
  launcher_icons_send(sv);
}

static void launcher_command(SUPER *sv, int client, const CTUI_WM_JSON *msg) {
  if (!sv->launcher_on) {
    return;
  }
  const char *action = ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "");
  if (strcmp(action, "icons") == 0) {
    launcher_icons_want(sv, client, ctui_wm_json_get(msg, "names"));
  } else if (strcmp(action, "popup") == 0) {
    kbd_popup_toggle(sv, &sv->launch_pop, 1);
  } else if (strcmp(action, "run") == 0) {
    launcher_run(sv, ctui_wm_json_str(ctui_wm_json_get(msg, "kind"), ""),
                 ctui_wm_json_str(ctui_wm_json_get(msg, "arg"), ""),
                 ctui_wm_json_str(ctui_wm_json_get(msg, "mode"), ""));
  }
  /* "close": the popup is going; its hangup says the same */
}

/* the pinned apps for the tasks row, appended to a windows snapshot:
 * ,"pinned":[{"id","name","icon_path","windows":[ids]}] */
static void pinned_json(SUPER *sv, CTUI_WM_BUF *b) {
  const char *const *pinned = sv->cfg->launcher.pinned;
  if (!sv->launcher_on || !pinned || !pinned[0] || !b->len) {
    return;
  }
  b->len--; /* the snapshot's closing brace */
  ctui_wm_buf_add(b, ",\"pinned\":[", 11);
  int n = 0;
  for (int i = 0; pinned[i]; i++) {
    const CTUI_WM_APP *app = ctui_wm_apps_find(&sv->launcher.apps, pinned[i]);
    if (!app) {
      continue;
    }
    const char *icon =
        *app->icon ? ctui_wm_icons_name(icons(sv), app->icon, NULL) : NULL;
    ctui_wm_buf_add(b, n ? ",{\"id\":" : "{\"id\":", n ? 7 : 6);
    n++;
    ctui_wm_json_quote(b, app->id);
    ctui_wm_buf_add(b, ",\"name\":", 8);
    ctui_wm_json_quote(b, app->name);
    ctui_wm_buf_add(b, ",\"icon_path\":", 13);
    ctui_wm_json_quote(b, icon ? icon : "");
    ctui_wm_buf_add(b, ",\"windows\":[", 12);
    int m = 0;
    for (int k = 0; k < sv->kwin.count; k++) {
      const CTUI_WM_WINDOW *w = &sv->kwin.windows[k];
      if (ctui_wm_apps_owns(app, w->app, w->cls)) {
        if (m++) {
          ctui_wm_buf_add(b, ",", 1);
        }
        ctui_wm_json_quote(b, w->id);
      }
    }
    ctui_wm_buf_add(b, "]}", 2);
  }
  ctui_wm_buf_add(b, "]}", 2);
}

static void on_hub(CTUI_WM_HUB *hub, int client, const CTUI_WM_JSON *msg,
                   void *userdata) {
  SUPER *sv = userdata;
  const char *role = ctui_wm_hub_role(hub, client);
  if (!msg) {
    if (strcmp(role, "popup") == 0) {
      /* it exits once nothing's popped up; if something popped up in the
       * meantime, it needs a successor right away */
      sv->popup_not_before = 0;
    } else if (strcmp(role, "osd") == 0) {
      sv->osd_not_before = 0;
    } else if (strcmp(role, "clippopup") == 0) {
      sv->clip_pop.launched_at = 0;
    } else if (strcmp(role, "launcher") == 0) {
      sv->launch_pop.launched_at = 0;
      launcher_icons_clear(sv);
    } else if (strcmp(role, "menu") == 0 && sv->menu.open &&
               sv->menu_gen[client] == sv->menu.gen) {
      /* the popup showing this menu went away without closing it */
      ctui_wm_menu_close(&sv->menu);
    }
    return;
  }
  if (ctui_wm_json_get(msg, "hello")) {
    if (strcmp(role, "popup") == 0) {
      sv->popup_not_before = 0;
    }
    if (strcmp(role, "osd") == 0) {
      sv->osd_not_before = 0;
      osd_send(sv, client);
    }
    if (strcmp(role, "popup") == 0 || strcmp(role, "notifications") == 0) {
      CTUI_WM_BUF b = {0};
      ctui_wm_notify_json(&sv->notify, &b);
      ctui_wm_hub_send(hub, client, b.s);
      free(b.s);
    } else if (strcmp(role, "tray") == 0) {
      tray_send(sv, client);
    } else if (strcmp(role, "windows") == 0) {
      windows_send(sv, client);
    } else if (strcmp(role, "media") == 0) {
      media_send(sv, client);
    } else if (strcmp(role, "volume") == 0) {
      volume_send(sv, client);
    } else if (strcmp(role, "network") == 0) {
      network_send(sv, client);
    } else if (strcmp(role, "battery") == 0) {
      battery_send(sv, client);
    } else if (strcmp(role, "bluetooth") == 0) {
      bluetooth_send(sv, client);
    } else if (strcmp(role, "devices") == 0) {
      devices_send(sv, client);
    } else if (strcmp(role, "clipboard") == 0 ||
               strcmp(role, "clippopup") == 0) {
      clip_send(sv, client);
      if (strcmp(role, "clippopup") == 0) {
        kbd_popup_hello(sv, &sv->clip_pop, client);
      }
    } else if (strcmp(role, "launcher") == 0) {
      launcher_send(sv, client);
      kbd_popup_hello(sv, &sv->launch_pop, client);
    } else if (strcmp(role, "menu") == 0) {
      sv->menu_gen[client] = sv->menu.gen;
      sv->menu_not_before = 0;
      menu_send(sv, client);
    }
    return;
  }
  const char *cmd = ctui_wm_json_str(ctui_wm_json_get(msg, "cmd"), "");
  if (strcmp(cmd, "menu") == 0) {
    menu_command(sv, msg);
    return;
  }
  if (strcmp(cmd, "clipboard") == 0) {
    if (sv->clip_on) {
      clip_command(sv, msg);
    }
    return;
  }
  if (strcmp(cmd, "launcher") == 0) {
    launcher_command(sv, client, msg);
    return;
  }
  if (strcmp(cmd, "media") == 0) {
    if (sv->media_on) {
      ctui_wm_media_action(
          &sv->media, ctui_wm_json_str(ctui_wm_json_get(msg, "name"), ""),
          ctui_wm_json_str(ctui_wm_json_get(msg, "action"), ""));
    }
    return;
  }
  if (strcmp(cmd, "volume") == 0) {
    if (sv->volume_on) {
      ctui_wm_volume_command(
          &sv->volume, ctui_wm_json_str(ctui_wm_json_get(msg, "action"), ""),
          ctui_wm_json_str(ctui_wm_json_get(msg, "kind"), ""),
          ctui_wm_json_str(ctui_wm_json_get(msg, "key"), ""),
          (int)ctui_wm_json_num(ctui_wm_json_get(msg, "value"), 0),
          (int)ctui_wm_json_num(ctui_wm_json_get(msg, "max"), 0));
    }
    return;
  }
  if (strcmp(cmd, "network") == 0) {
    if (sv->network_on) {
      ctui_wm_network_command(
          &sv->network, ctui_wm_json_str(ctui_wm_json_get(msg, "action"), ""),
          ctui_wm_json_str(ctui_wm_json_get(msg, "ssid"), ""),
          ctui_wm_json_str(ctui_wm_json_get(msg, "device"), ""),
          (int)ctui_wm_json_num(ctui_wm_json_get(msg, "value"), 0));
    }
    return;
  }
  if (strcmp(cmd, "bluetooth") == 0) {
    if (sv->bluetooth_on) {
      ctui_wm_bluetooth_command(
          &sv->bluetooth, ctui_wm_json_str(ctui_wm_json_get(msg, "action"), ""),
          ctui_wm_json_str(ctui_wm_json_get(msg, "address"), ""),
          (int)ctui_wm_json_num(ctui_wm_json_get(msg, "value"), 0), now_ms());
    }
    return;
  }
  if (strcmp(cmd, "devices") == 0) {
    const char *action = ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "");
    const char *id = ctui_wm_json_str(ctui_wm_json_get(msg, "id"), "");
    if (sv->devices_on && strcmp(action, "open") == 0) {
      devices_open(sv, id);
    } else if (sv->devices_on) {
      ctui_wm_devices_command(&sv->devices, action, id);
    }
    return;
  }
  if (strcmp(cmd, "battery") == 0) {
    const char *action = ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "");
    if (sv->battery_on && strcmp(action, "profile") == 0) {
      ctui_wm_battery_set_profile(
          &sv->battery, ctui_wm_json_str(ctui_wm_json_get(msg, "value"), ""));
    } else if (sv->battery_on && strcmp(action, "brightness") == 0) {
      /* "delta": a wheel step, from wherever the last one left it */
      const char *display =
          ctui_wm_json_str(ctui_wm_json_get(msg, "display"), "");
      const CTUI_WM_JSON *delta = ctui_wm_json_get(msg, "delta");
      if (delta) {
        ctui_wm_brightness_step(&sv->battery.brightness, display,
                                (int)ctui_wm_json_num(delta, 0));
      } else {
        ctui_wm_brightness_set(
            &sv->battery.brightness, display,
            (int)ctui_wm_json_num(ctui_wm_json_get(msg, "value"), 0));
      }
    } else if (sv->battery_on && strcmp(action, "block") == 0) {
      ctui_wm_battery_set_block(
          &sv->battery,
          (int)ctui_wm_json_num(ctui_wm_json_get(msg, "value"), 0));
    }
    return;
  }
  if (strcmp(cmd, "window") == 0) {
    if (sv->kwin_on) {
      ctui_wm_kwin_command(
          &sv->kwin, ctui_wm_json_str(ctui_wm_json_get(msg, "action"), ""),
          ctui_wm_json_str(ctui_wm_json_get(msg, "id"), ""));
    }
    return;
  }
  if (strcmp(cmd, "tray") == 0) {
    /* where the click was, in case it opens a menu */
    const char *zone = ctui_wm_json_str(ctui_wm_json_get(msg, "zone"), "");
    if (sscanf(zone, "%63[^/]/%63s", sv->click.screen, sv->click.zone) !=
        2) {
      sv->click.screen[0] = sv->click.zone[0] = '\0';
    }
    sv->click.col = (int)ctui_wm_json_num(ctui_wm_json_get(msg, "col"), 0);
    sv->click.cols = (int)ctui_wm_json_num(ctui_wm_json_get(msg, "cols"), 0);
    sv->click.rows = (int)ctui_wm_json_num(ctui_wm_json_get(msg, "rows"), 0);
    sv->click.xpixel =
        (int)ctui_wm_json_num(ctui_wm_json_get(msg, "xpixel"), 0);
    sv->click.ypixel =
        (int)ctui_wm_json_num(ctui_wm_json_get(msg, "ypixel"), 0);
    if (sv->tray_on) {
      ctui_wm_tray_action(
          &sv->tray, ctui_wm_json_str(ctui_wm_json_get(msg, "key"), ""),
          ctui_wm_json_str(ctui_wm_json_get(msg, "action"), ""),
          (int)ctui_wm_json_num(ctui_wm_json_get(msg, "delta"), 0));
    }
    return;
  }
  unsigned id = (unsigned)ctui_wm_json_num(ctui_wm_json_get(msg, "id"), 0);
  if (strcmp(cmd, "dismiss") == 0) {
    ctui_wm_notify_close(&sv->notify, id, CTUI_WM_CLOSED_DISMISSED);
  } else if (strcmp(cmd, "hide") == 0) {
    ctui_wm_notify_hide(&sv->notify, id);
  } else if (strcmp(cmd, "invoke") == 0) {
    const char *key =
        ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "default");
    dev_note_action(sv, id, key);
    ctui_wm_notify_invoke(&sv->notify, id, key);
  } else if (strcmp(cmd, "clear") == 0) {
    ctui_wm_notify_clear(&sv->notify);
  } else {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - unknown hub command \"%s\"\n", cmd);
  }
}

/* starts/stops/retunes the notification server to match the config */
static void notify_apply(SUPER *sv) {
  const CTUI_WM_NOTIFY_CFG *nc = &sv->cfg->notifications;
  if (nc->enabled && !sv->notify_on) {
    if (!sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    ctui_wm_notify_init(&sv->notify);
    sv->notify.changed = notify_changed;
    sv->notify.userdata = sv;
    if (sv->bus) {
      ctui_wm_notify_bus(&sv->notify, sv->bus);
    }
    sv->notify_on = 1;
  } else if (!nc->enabled && sv->notify_on) {
    ctui_wm_notify_free(&sv->notify);
    sv->notify_on = 0;
    notify_broadcast(sv);
  }
  sv->notify.timeout_ms = nc->timeout_ms;
  sv->notify.history = nc->history;
}

int ctui_wm_super_run(const char *config_path, int verbosity) {
  SUPER sv = {.config_path = config_path,
              .verbosity = verbosity,
              .clip_pop = {.role = "clippopup",
                           .close_msg = "{\"clipboard_close\":1}"},
              .launch_pop = {.role = "launcher",
                             .close_msg = "{\"launcher_close\":1}"},
              .launch_icon_client = -1};
  init_dirs(&sv);
  write_watcher(&sv);
  if (chdir(sv.state_dir) != 0) {
    fprintf(stderr, "ctui-wm: can't enter %s\n", sv.state_dir);
    return 1;
  }
  ctui_log_init(verbosity);

  char err[512];
  sv.cfg = ctui_wm_config_load(config_path, err, sizeof err);
  if (!sv.cfg) {
    fprintf(stderr, "ctui-wm: %s\n", err);
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - %s\n", err);
    ctui_log_shutdown();
    return 1;
  }

  sv.hub = ctui_wm_hub_open(ctui_wm_hub_socket(), on_hub, &sv);
  notify_apply(&sv);
  tray_apply(&sv);
  osd_apply(&sv);
  kwin_apply(&sv);
  media_apply(&sv);
  volume_apply(&sv);
  network_apply(&sv);
  battery_apply(&sv);
  bluetooth_apply(&sv);
  devices_apply(&sv);
  clip_apply(&sv);
  launcher_apply(&sv);

  sigset_t mask;
  sigemptyset(&mask);
  sigaddset(&mask, SIGCHLD);
  sigaddset(&mask, SIGHUP);
  sigaddset(&mask, SIGTERM);
  sigaddset(&mask, SIGINT);
  sigprocmask(SIG_BLOCK, &mask, NULL);
  int sfd = signalfd(-1, &mask, SFD_CLOEXEC);

  if (start_all(&sv) == 0) {
    fprintf(stderr, "ctui-wm: no zones to run on the connected outputs\n");
  }

  int running = 1;
  while (running) {
    long timeout = -1, now = now_ms();
    for (int i = 0; i < sv.child_count; i++) {
      long at = sv.children[i].respawn_at_ms;
      if (at && (timeout < 0 || at - now < timeout)) {
        timeout = at > now ? at - now : 0;
      }
    }
    if (sv.notify_on) {
      long next = ctui_wm_notify_next_ms(&sv.notify, now);
      if (next >= 0 && (timeout < 0 || next < timeout)) {
        timeout = next;
      }
      /* a popup that's due but held back (launch in flight/failed) */
      if (ctui_wm_notify_popups(&sv.notify) > 0 && sv.hub &&
          ctui_wm_hub_count(sv.hub, "popup") == 0) {
        long in = sv.popup_not_before > now ? sv.popup_not_before - now : 0;
        if (timeout < 0 || in < timeout) {
          timeout = in;
        }
      }
    }

    if (sv.osd_on && sv.osd.visible) {
      long next = ctui_wm_osd_next_ms(&sv.osd, now);
      if (ctui_wm_hub_count(sv.hub, "osd") == 0) {
        long in = sv.osd_not_before > now ? sv.osd_not_before - now : 0;
        next = next < in ? next : in;
      }
      if (timeout < 0 || next < timeout) {
        timeout = next;
      }
    }

    /* a loaded menu whose popup is held back */
    if (sv.menu.open && sv.menu.loaded &&
        ctui_wm_hub_count(sv.hub, "menu") == 0) {
      long in = sv.menu_not_before > now ? sv.menu_not_before - now : 0;
      if (timeout < 0 || in < timeout) {
        timeout = in;
      }
    }

    if (sv.kwin_on) {
      long next = ctui_wm_kwin_next_ms(&sv.kwin, now);
      long due = windows_due(&sv, now);
      if (due >= 0 && (next < 0 || due < next)) {
        next = due;
      }
      if (next >= 0 && (timeout < 0 || next < timeout)) {
        timeout = next;
      }
    }

    if (sv.volume_on) {
      long next = ctui_wm_volume_next_ms(&sv.volume, now);
      if (next >= 0 && (timeout < 0 || next < timeout)) {
        timeout = next;
      }
    }

    if (sv.bluetooth_on) {
      long next = ctui_wm_bluetooth_next_ms(&sv.bluetooth, now);
      if (next >= 0 && (timeout < 0 || next < timeout)) {
        timeout = next;
      }
    }

    if (sv.clip_on) {
      long next = ctui_wm_wlclip_next_ms(&sv.wlclip, now);
      if (sv.clip_save_at) {
        long in = sv.clip_save_at > now ? sv.clip_save_at - now : 0;
        next = next < 0 || in < next ? in : next;
      }
      if (sv.clip_pop.wanted) {
        next = 0;
      }
      if (next >= 0 && (timeout < 0 || next < timeout)) {
        timeout = next;
      }
    }

    if (sv.launch_pop.wanted) {
      timeout = 0;
    }
    /* a pending ctrl+Enter placement expiring */
    for (int i = 0; i < sv.place_count; i++) {
      long in = sv.places[i].until > now ? sv.places[i].until - now : 0;
      if (timeout < 0 || in < timeout) {
        timeout = in;
      }
    }

    long network_next = network_due(&sv, now);
    if (network_next >= 0 && (timeout < 0 || network_next < timeout)) {
      timeout = network_next;
    }

    struct pollfd pfds[3 + CTUI_WM_HUB_MAX_CLIENTS + 1 + 3 + 1 + 2 +
                       CTUI_WM_WLCLIP_MAX_WRITES];
    int npfd = 0;
    pfds[npfd++] = (struct pollfd){.fd = sfd, .events = POLLIN};
    int bus_at = -1, sysbus_at = -1, hub_at = -1, hub_n = 0, volume_at = -1;
    int icons_at = -1, icons_n = 0, wlclip_at = -1, wlclip_n = 0;
    if (sv.bus) {
      bus_at = npfd;
      ctui_wm_bus_prepare(sv.bus, &pfds[npfd++], &timeout);
    }
    if (sv.sysbus) {
      sysbus_at = npfd;
      ctui_wm_bus_prepare(sv.sysbus, &pfds[npfd++], &timeout);
    }
    if (sv.hub) {
      hub_at = npfd;
      hub_n = ctui_wm_hub_prepare(sv.hub, &pfds[npfd],
                                  (int)(sizeof pfds / sizeof *pfds) - npfd);
      npfd += hub_n;
    }
    if (sv.icons_on) {
      icons_at = npfd;
      icons_n = ctui_wm_icons_prepare(&sv.icons, &pfds[npfd],
                                      (int)(sizeof pfds / sizeof *pfds) - npfd);
      npfd += icons_n;
    }
    if (sv.clip_on) {
      wlclip_at = npfd;
      wlclip_n = ctui_wm_wlclip_prepare(
          &sv.wlclip, &pfds[npfd], (int)(sizeof pfds / sizeof *pfds) - npfd);
      npfd += wlclip_n;
    }
    if (sv.volume_on) {
      volume_at = npfd;
      npfd += ctui_wm_volume_prepare(&sv.volume, &pfds[npfd],
                                     (int)(sizeof pfds / sizeof *pfds) - npfd);
    }

    if (poll(pfds, (nfds_t)npfd, (int)timeout) > 0 && pfds[0].revents) {
      struct signalfd_siginfo si;
      while (read(sfd, &si, sizeof si) == sizeof si) {
        if (si.ssi_signo == SIGCHLD) {
          reap(&sv);
        } else if (si.ssi_signo == SIGHUP) {
          reload(&sv);
          notify_apply(&sv);
          tray_apply(&sv);
          osd_apply(&sv);
          kwin_apply(&sv);
          media_apply(&sv);
          volume_apply(&sv);
          network_apply(&sv);
          battery_apply(&sv);
          bluetooth_apply(&sv);
          devices_apply(&sv);
          clip_apply(&sv);
          launcher_apply(&sv);
        } else {
          ctui_logf(E_INF, "[CTUI_WM:SUPER] - signal %u, shutting down\n",
                    si.ssi_signo);
          running = 0;
        }
        /* one signal per wakeup keeps the respawn check below honest;
         * the fd stays readable if more are queued */
        break;
      }
    }
    if (bus_at >= 0) {
      ctui_wm_bus_dispatch(sv.bus);
    }
    if (sysbus_at >= 0) {
      ctui_wm_bus_dispatch(sv.sysbus);
    }
    if (hub_at >= 0) {
      ctui_wm_hub_dispatch(sv.hub, &pfds[hub_at], hub_n);
    }
    if (icons_at >= 0) {
      ctui_wm_icons_dispatch(&sv.icons, &pfds[icons_at], icons_n);
    }
    now = now_ms();
    if (wlclip_at >= 0 && sv.clip_on) {
      ctui_wm_wlclip_dispatch(&sv.wlclip, &pfds[wlclip_at], wlclip_n, now);
    }
    if (sv.clip_on) {
      ctui_wm_wlclip_tick(&sv.wlclip, now);
      if (sv.clip_save_at && now >= sv.clip_save_at) {
        clip_save_now(&sv);
      }
      if (sv.clip_pop.wanted) {
        const CTUI_WM_CLIPBOARD_CFG *cc = &sv.cfg->clipboard;
        kbd_popup_launch(&sv, &sv.clip_pop, "clip-popup", cc->screen, cc->width,
                     cc->lines);
      }
    }
    if (volume_at >= 0 && sv.volume_on) {
      ctui_wm_volume_dispatch(&sv.volume, &pfds[volume_at], npfd - volume_at,
                              now);
    }
    if (sv.volume_on) {
      ctui_wm_volume_tick(&sv.volume, now);
    }
    if (sv.notify_on) {
      ctui_wm_notify_tick(&sv.notify, now);
      popup_check(&sv);
    }
    if (sv.osd_on) {
      ctui_wm_osd_tick(&sv.osd, now);
      osd_check(&sv);
    }
    menu_check(&sv);
    if (sv.launch_pop.wanted) {
      const CTUI_WM_LAUNCHER_CFG *lc = &sv.cfg->launcher;
      kbd_popup_launch(&sv, &sv.launch_pop, "launcher-popup", lc->screen,
                       lc->width, lc->lines);
    }
    if (sv.place_count) {
      place_check(&sv);
    }
    if (network_due(&sv, now) == 0) {
      network_send(&sv, -1);
    }
    if (sv.bluetooth_on) {
      ctui_wm_bluetooth_tick(&sv.bluetooth, now);
    }
    if (sv.kwin_on) {
      ctui_wm_kwin_tick(&sv.kwin, now);
      if (windows_due(&sv, now) == 0) {
        windows_send(&sv, -1);
      }
    }
    for (int i = 0; running && i < sv.child_count; i++) {
      CHILD *c = &sv.children[i];
      if (!c->pid && c->respawn_at_ms && now >= c->respawn_at_ms) {
        spawn(&sv, c);
      }
    }
  }

  if (sv.notify_on) {
    ctui_wm_notify_free(&sv.notify);
  }
  ctui_wm_menu_free(&sv.menu);
  if (sv.tray_on) {
    ctui_wm_tray_free(&sv.tray);
  }
  if (sv.osd_on) {
    ctui_wm_osd_free(&sv.osd);
  }
  if (sv.kwin_on) {
    ctui_wm_kwin_free(&sv.kwin);
  }
  if (sv.media_on) {
    ctui_wm_media_free(&sv.media);
  }
  if (sv.volume_on) {
    ctui_wm_volume_free(&sv.volume);
  }
  if (sv.network_on) {
    ctui_wm_network_free(&sv.network);
  }
  if (sv.battery_on) {
    ctui_wm_battery_free(&sv.battery);
  }
  if (sv.bluetooth_on) {
    ctui_wm_bluetooth_free(&sv.bluetooth);
  }
  if (sv.devices_on) {
    ctui_wm_devices_free(&sv.devices);
  }
  dev_notes_clear(&sv);
  launcher_icons_clear(&sv);
  if (sv.icons_on) {
    ctui_wm_icons_free(&sv.icons);
  }
  if (sv.clip_on) {
    clip_save_now(&sv);
    ctui_wm_wlclip_close(&sv.wlclip);
    ctui_wm_clipboard_free(&sv.clip);
  }
  if (sv.launcher_on) {
    ctui_wm_launcher_free(&sv.launcher);
  }
  for (int i = 0; i < sv.place_count; i++) {
    free(sv.places[i].app);
  }
  if (sv.bus) {
    ctui_wm_bus_close(sv.bus);
  }
  if (sv.sysbus) {
    ctui_wm_bus_close(sv.sysbus);
  }
  ctui_wm_hub_close(sv.hub);
  stop_all(&sv);
  ctui_wm_config_free(sv.cfg);
  close(sfd);
  ctui_log_shutdown();
  return 0;
}

int ctui_wm_super_check(const char *config_path) {
  char err[512];
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(config_path, err, sizeof err);
  if (!cfg) {
    fprintf(stderr, "ctui-wm: %s\n", err);
    return 1;
  }
  SUPER sv = {.config_path = config_path};
  init_dirs(&sv);
  CHILD *children;
  int n = plan_children(&sv, cfg, &children);
  printf("config OK: %s\n", config_path);
  for (int i = 0; i < n; i++) {
    CHILD *c = &children[i];
    printf("\n%s/%s: %dx%d @ %d,%d, layer %s, type %s%s\n", c->screen,
           c->zone, c->rect.w, c->rect.h, c->rect.x, c->rect.y,
           c->cfg->layer, c->cfg->type, c->cfg->reserve ? ", reserves space" : "");
    ARGV a;
    build_argv(&sv, c, &a);
    printf(" ");
    for (int k = 0; k < a.argc; k++) {
      printf(" %s", a.argv[k]);
    }
    printf("\n");
  }
  free(children);
  ctui_wm_config_free(cfg);
  return 0;
}
