/* the zones: resolving, spawning, restarting and reloading them -- each a
 * `kitten panel` of its own, or (shared zones) an os-panel in a hidden
 * host kitty we start per set of zone "kitty" options: one more window in
 * a running kitty is ~4 MB, a panel of its own ~80. fork/exec/kill/
 * readlink are POSIX, pidfds Linux; not C11 */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "mux.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>

#define CTUI_WM_MAX_OUTPUTS 16
/* a zone that dies within this long of starting counts as a crash */
#define CTUI_WM_CRASH_WINDOW_MS 5000
/* this many crashes in a row and the zone is left down */
#define CTUI_WM_MAX_CRASHES 5
/* the user var naming a shared zone's window ("DP-1/clock"), so it can be
 * found in its host (`kitten @ ... get-text --match var:ctui_wm_zone=...`) */
#define CTUI_WM_ZONE_VAR "ctui_wm_zone"

long ctui_wm_super_now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void ctui_wm_super_mkdir_p(const char *path) {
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
 * ctui_wm_super_reap() collects it like any other child. */
pid_t ctui_wm_super_spawn_detached(const char *const *argv) {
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

void ctui_wm_super_init_dirs(SUPER *sv) {
  snprintf(sv->runtime_dir, sizeof sv->runtime_dir, "%s",
           ctui_wm_runtime_dir());
  const char *st = getenv("XDG_STATE_HOME");
  const char *home = getenv("HOME");
  if (st && *st) {
    snprintf(sv->state_dir, sizeof sv->state_dir, "%s/ctui-wm", st);
  } else {
    snprintf(sv->state_dir, sizeof sv->state_dir, "%s/.local/state/ctui-wm",
             home ? home : "/tmp");
  }
  ctui_wm_super_mkdir_p(sv->runtime_dir);
  ctui_wm_super_mkdir_p(sv->state_dir);
  snprintf(sv->watcher, sizeof sv->watcher, "%s/watcher.py", sv->runtime_dir);
  ssize_t n = readlink("/proc/self/exe", sv->self_exe, sizeof sv->self_exe - 1);
  sv->self_exe[n > 0 ? n : 0] = '\0';
}

/* loaded into every terminal zone's kitty (-o watcher=...): tells tab
 * strips (SIGUSR1) to re-read `ls` (widgets/tabstrip.c). Only strips that
 * need it: every refresh is an `ls` whose cost grows with the tab count,
 * so nudging every strip on every title change is quadratic and saturated
 * kitty at ~40 tabs. The visible strip follows titles/tabs; a hidden one
 * only hears about its own tab emptying or its window taking focus, and
 * catches up when its tab becomes active (a tab bar change). When no strip
 * is left at all, the supervisor hears it and adds one
 * (ctui_wm_super_strip_repair()). */
static const char WATCHER_PY[] =
    "# written by ctui-wm at startup -- edits are overwritten\n"
    "# (_HUB, the supervisor's socket, is set above)\n"
    "import os, signal\n"
    "\n"
    "def _is_strip(w):\n"
    "    return w.user_vars.get('" CTUI_WM_STRIP_VAR
    "') == '" CTUI_WM_STRIP_VALUE "'\n"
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
    "def _has_strip(tab, gone=None):\n"
    "    return any(_is_strip(w) and w is not gone for w in (tab or ()))\n"
    "\n"
    "def _tell_super(boss):\n"
    "    # no strip left to repair anything: the supervisor does it\n"
    "    import json, socket\n"
    "    try:\n"
    "        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)\n"
    "        s.settimeout(0.5)\n"
    "        s.connect(_HUB)\n"
    "        s.sendall((json.dumps({'cmd': 'tab', 'action': 'repair',\n"
    "                               'listen_on': boss.listening_on}) +\n"
    "                   '\\n').encode())\n"
    "        s.close()\n"
    "    except OSError:\n"
    "        pass\n"
    "\n"
    "def _nudge_repairer(boss, tm, gone=None):\n"
    "    # the strip with the lowest id gives stripless tabs a strip\n"
    "    # (widgets/tabstrip.c): a crashed one, or kitty's own new_tab\n"
    "    best = None\n"
    "    for tab in (tm.tabs if tm else ()):\n"
    "        for w in tab:\n"
    "            if _is_strip(w) and w is not gone and w.child.pid and \\\n"
    "                    (best is None or w.id < best.id):\n"
    "                best = w\n"
    "    if best is None:\n"
    "        _tell_super(boss)\n"
    "        return\n"
    "    try:\n"
    "        os.kill(best.child.pid, signal.SIGUSR1)\n"
    "    except OSError:\n"
    "        pass\n"
    "\n"
    "def on_tab_bar_dirty(boss, window, data):\n"
    "    tm = data['tab_manager']\n"
    "    _nudge_tab(tm.active_tab)\n"
    "    if tm.active_tab is not None and not _has_strip(tm.active_tab):\n"
    "        _nudge_repairer(boss, tm)\n"
    "\n"
    "def on_set_user_var(boss, window, data):\n"
    "    # a tab group or a tab's panes header changed: the visible\n"
    "    # strip draws every tab's\n"
    "    key = data.get('key')\n"
    "    if key in ('" CTUI_WM_GROUP_VAR "', '" CTUI_WM_PANES_VAR "'):\n"
    "        _nudge_tab(_active_tab(window))\n"
    "    elif key == '" CTUI_WM_CLICK_VAR "' and data.get('value'):\n"
    "        _click_focus(window, data['value'])\n"
    "\n"
    "def _click_focus(window, value):\n"
    "    # a click gave the panel the keyboard: river sent the click first,\n"
    "    # and kitty switches panes only on a click while focused, so the\n"
    "    # pane under it (x,y in logical px) gets the keyboard now\n"
    "    from kitty.fast_data_types import get_os_window_size\n"
    "    window.user_vars.pop('" CTUI_WM_CLICK_VAR "', None)\n"
    "    tab = _active_tab(window)\n"
    "    try:\n"
    "        x, y = (float(v) for v in value.split(','))\n"
    "        size = get_os_window_size(tab.os_window_id)\n"
    "        x *= size['framebuffer_width'] / size['width']\n"
    "        y *= size['framebuffer_height'] / size['height']\n"
    "    except (AttributeError, TypeError, ValueError, ZeroDivisionError):\n"
    "        return\n"
    "    for w in tab:\n"
    "        g = w.geometry\n"
    "        if g.left <= x < g.right and g.top <= y < g.bottom:\n"
    "            if w is not tab.active_window and not _is_strip(w):\n"
    "                tab.set_active_window(w)\n"
    "            return\n"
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
    "        _nudge_tab(active)\n"
    "    if _is_strip(window) and tab is not None and \\\n"
    "            not _has_strip(tab, window):\n"
    "        _nudge_repairer(boss, tab.tab_manager_ref(), window)\n";

/* loaded into every kitty the supervisor starts (-o watcher=...): each
 * kitty starts a `kitten __atexit__` helper (~20 MB PSS) that deletes its
 * socket, effective config and temp dirs even if kitty gets killed. Ours
 * don't need it: the supervisor unlinks a socket before each start and
 * the effective config when a kitty dies (kitty_leftovers()). So the
 * helper is stopped unheard (killed, not closed: its EOF would delete the
 * live socket now), and kitty does the same cleanup itself on a normal
 * exit (SIGTERM included). What the helper already had is known: the
 * socket and the effective config are all kitty registers at startup. */
static const char ATEXIT_PY[] =
    "# written by ctui-wm at startup -- edits are overwritten\n"
    "import atexit, os\n"
    "\n"
    "def _cleanup(lines):\n"
    "    import shutil\n"
    "    for line in lines:\n"
    "        cmd, _, path = line.partition(' ')\n"
    "        try:\n"
    "            if cmd == 'unlink':\n"
    "                os.unlink(path)\n"
    "            elif cmd == 'rmtree':\n"
    "                shutil.rmtree(path, ignore_errors=True)\n"
    "            elif cmd == 'shm_unlink':\n"
    "                from kitty.fast_data_types import shm_unlink\n"
    "                shm_unlink(path)\n"
    "        except OSError:\n"
    "            pass\n"
    "\n"
    "def on_load(boss, data):\n"
    "    a = getattr(boss, 'atexit', None)\n"
    "    w = getattr(a, 'worker', None)\n"
    "    if w is None or not callable(getattr(a, '_write_line', None)):\n"
    "        return  # nothing started, or a kitty that works differently\n"
    "    from kitty.constants import cache_dir\n"
    "    lines = ['unlink ' + os.path.join(cache_dir(), 'effective-config',\n"
    "                                      str(os.getpid()))]\n"
    "    spec = getattr(boss, 'listening_on', '') or ''\n"
    "    if spec.startswith('unix:') and not spec.startswith('unix:@'):\n"
    "        lines.append('unlink ' + spec[5:])\n"
    "    a._write_line = lines.append\n"
    "    a.worker = None\n"
    "    w.kill()\n"
    "    w.wait()\n"
    "    w.stdin.close()\n"
    "    atexit.register(_cleanup, lines)\n";

static const char *atexit_watcher(void) {
  static char path[4096 + 16];
  snprintf(path, sizeof path, "%s/atexit.py", ctui_wm_runtime_dir());
  return path;
}

static void write_file(const char *path, const char *head, const char *body) {
  FILE *f = fopen(path, "w");
  if (!f || fputs(head, f) < 0 || fputs(body, f) < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - can't write %s: %s\n", path,
              strerror(errno));
  }
  if (f) {
    fclose(f);
  }
}

void ctui_wm_super_write_watcher(const SUPER *sv) {
  char hub[4096 + 16];
  snprintf(hub, sizeof hub, "_HUB = '%s'\n", ctui_wm_hub_socket());
  write_file(sv->watcher, hub, WATCHER_PY);
  write_file(atexit_watcher(), "", ATEXIT_PY);
}

/* what kitty's `__atexit__` helper would have deleted after pid died
 * (ATEXIT_PY): its effective config, in kitty's cache_dir() */
static void kitty_leftovers(pid_t pid) {
  char path[4096 + 64];
  const char *dir = getenv("KITTY_CACHE_DIRECTORY");
  const char *xdg = getenv("XDG_CACHE_HOME");
  const char *home = getenv("HOME");
  if (dir && *dir) {
    snprintf(path, sizeof path, "%s/effective-config/%d", dir, (int)pid);
  } else if (xdg && *xdg) {
    snprintf(path, sizeof path, "%s/kitty/effective-config/%d", xdg, (int)pid);
  } else {
    snprintf(path, sizeof path, "%s/.cache/kitty/effective-config/%d",
             home ? home : "/", (int)pid);
  }
  unlink(path);
}

/* remembers what outputs looked like (for parking, see CHILD) */
static void remember_outputs(SUPER *sv, const CTUI_WM_OUTPUT *outs, int n) {
  for (int o = 0; o < n; o++) {
    int k = 0;
    while (k < sv->known_count && strcmp(sv->known[k].name, outs[o].name)) {
      k++;
    }
    if (k < (int)(sizeof sv->known / sizeof *sv->known)) {
      sv->known[k] = outs[o];
      sv->known_count += k == sv->known_count;
    }
  }
}

static int is_terminal(const CTUI_WM_ZONE *z) {
  return strcmp(ctui_wm_json_str(ctui_wm_json_get(z->content, "widget"), ""),
                "terminal") == 0;
}

/* resolves every zone of every configured screen that's actually
 * connected; screens with an explicit "size" skip the compositor query. A
 * screen that was connected earlier but isn't now keeps its terminal
 * zones, parked */
int ctui_wm_super_plan_children(SUPER *sv, CTUI_WM_CONFIG *cfg, CHILD **out) {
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
        remember_outputs(sv, outputs, output_count);
      }
      for (int o = 0; o < output_count; o++) {
        if (strcmp(outputs[o].name, scr->name) == 0) {
          w = outputs[o].width;
          h = outputs[o].height;
          scale = outputs[o].scale;
        }
      }
    }
    int parked = 0;
    for (int k = 0; (!w || !h) && output_count >= 0 && k < sv->known_count;
         k++) {
      if (strcmp(sv->known[k].name, scr->name) == 0) {
        w = sv->known[k].width;
        h = sv->known[k].height;
        scale = sv->known[k].scale;
        parked = 1;
      }
    }
    if (!w || !h) {
      ctui_logf(E_WRN,
                "[CTUI_WM:SUPER] - screen %s not connected (or size "
                "unknown), skipping its %d zone(s)\n",
                scr->name, scr->zone_count);
      continue;
    }
    if (parked) {
      ctui_logf(E_WRN,
                "[CTUI_WM:SUPER] - screen %s disconnected: parking its "
                "terminal zone(s), stopping the rest\n",
                scr->name);
    }
    for (int z = 0; z < scr->zone_count; z++) {
      if (parked && !is_terminal(&scr->zones[z])) {
        continue;
      }
      CHILD *c = &children[n++];
      c->parked = parked;
      snprintf(c->screen, sizeof c->screen, "%s", scr->name);
      snprintf(c->zone, sizeof c->zone, "%s", scr->zones[z].name);
      c->cfg = &scr->zones[z];
      c->rect = ctui_wm_zone_rect(c->cfg, w, h);
      c->out_w = w;
      c->out_h = h;
      c->out_scale = scale;
      c->pidfd = -1;
      c->host = -1;
    }
  }
  *out = children;
  return n;
}

static void argv_reset(ARGV *a) {
  a->argc = 0;
  a->used = 0;
  a->overflow = 0;
  a->argv[0] = NULL;
}

/* an argument that doesn't fit marks the whole argv overflowed rather than
 * going missing: a dropped value after `-o` would shift every later pair */
static void arg(ARGV *a, const char *fmt, ...) {
  if (a->overflow || a->argc >= CTUI_WM_MAX_ARGS - 1) {
    a->overflow = 1;
    return;
  }
  va_list ap;
  va_start(ap, fmt);
  char *dst = a->arena + a->used;
  int n = vsnprintf(dst, sizeof a->arena - a->used, fmt, ap);
  va_end(ap);
  if (n < 0 || a->used + (size_t)n + 1 > sizeof a->arena) {
    a->overflow = 1;
    return;
  }
  a->used += (size_t)n + 1;
  a->argv[a->argc++] = dst;
  a->argv[a->argc] = NULL;
}

static int same_argv(const ARGV *a, const ARGV *b) {
  if (a->argc != b->argc) {
    return 0;
  }
  for (int i = 0; i < a->argc; i++) {
    if (strcmp(a->argv[i], b->argv[i]) != 0) {
      return 0;
    }
  }
  return 1;
}

/* default keybindings of a terminal zone, as ctl commands; a zone's
 * "keys" adds to/overrides these ("" unbinds) */
static const char *const DEFAULT_KEYS[][2] = {
    {"ctrl+shift+t", "new-tab"},
    {"ctrl+shift+alt+1", "layout halves"},
    {"ctrl+shift+alt+2", "layout stack"},
    {"ctrl+shift+alt+3", "layout 55/27.5"},
    {"ctrl+shift+alt+4", "layout quad"},
    {"super+g", "group"},
    {"super+shift+g", "ungroup"},
    {"super+a", "arrange-menu"},
    {"super+r", "rename-group"},
    {"super+ctrl+r", "rename"},
    {"super+1", "pane 1"},
    {"super+2", "pane 2"},
    {"super+3", "pane 3"},
    {"super+4", "pane 4"},
    {"super+5", "pane 5"},
    {"super+6", "pane 6"},
    {"super+7", "pane 7"},
    {"super+8", "pane 8"},
    {"super+9", "pane 9"},
    {"super+ctrl+1", "tab 1"},
    {"super+ctrl+2", "tab 2"},
    {"super+ctrl+3", "tab 3"},
    {"super+ctrl+4", "tab 4"},
    {"super+ctrl+5", "tab 5"},
    {"super+ctrl+6", "tab 6"},
    {"super+ctrl+7", "tab 7"},
    {"super+ctrl+8", "tab 8"},
    {"super+ctrl+9", "tab 9"},
};

/* s as one word for kitty's shlex split of a `launch` line: as is if it
 * has nothing to split on, else single-quoted ('\'' for a quote) */
static void kitty_word(CTUI_WM_BUF *b, const char *s) {
  if (!s[strcspn(s, " \t\n'\"\\")]) {
    ctui_wm_buf_add(b, s, strlen(s));
    return;
  }
  ctui_wm_buf_add(b, "'", 1);
  for (; *s; s++) {
    if (*s == '\'') {
      ctui_wm_buf_add(b, "'\\''", 4);
    } else {
      ctui_wm_buf_add(b, s, 1);
    }
  }
  ctui_wm_buf_add(b, "'", 1);
}

/* the ctl words stay unquoted: they're meant to split ("layout halves") */
static void map_key(const SUPER *sv, const CHILD *c, ARGV *a, const char *key,
                    const char *ctl) {
  if (!*ctl) {
    return;
  }
  CTUI_WM_BUF exe = {0}, to = {0};
  kitty_word(&exe, sv->self_exe);
  ctui_wm_buf_add(&to, "--to=unix:", 10);
  kitty_word(&to, ctui_wm_zone_socket(c->screen, c->zone));
  arg(a, "-o");
  arg(a, "map=%s launch --type=background %s ctl %s %s", key, exe.s, to.s,
      ctl);
  free(exe.s);
  free(to.s);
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

/* the zone's "kitty" option overrides, as `-o name=value` pairs */
static void kitty_opts(const CTUI_WM_ZONE *z, ARGV *a) {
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
}

/* where c's surface goes, as `kitten panel` settings without the dashes
 * ("edge=none", ...) -- the same for a panel of its own and an os-panel */
static void panel_settings(const CHILD *c, ARGV *a) {
  const CTUI_WM_ZONE *z = c->cfg;
  argv_reset(a);
  arg(a, "output-name=%s", c->screen);
  arg(a, "focus-policy=on-demand");
  arg(a, "layer=%s", z->layer);

  static const char *edge_names[] = {"none", "top", "bottom", "left", "right"};
  arg(a, "edge=%s", edge_names[z->edge]);
  switch (z->edge) {
  case CTUI_WM_EDGE_TOP:
  case CTUI_WM_EDGE_BOTTOM:
    arg(a, "lines=%dpx", c->rect.h);
    break;
  case CTUI_WM_EDGE_LEFT:
  case CTUI_WM_EDGE_RIGHT:
    arg(a, "columns=%dpx", c->rect.w);
    break;
  case CTUI_WM_EDGE_NONE:
    /* kitty anchors a background-layer panel to every edge whatever
     * edge says, so columns/lines alone don't hold its size: pin all four
     * margins too */
    arg(a, "margin-left=%d", c->rect.x);
    arg(a, "margin-top=%d", c->rect.y);
    arg(a, "margin-right=%d", c->out_w - c->rect.x - c->rect.w);
    arg(a, "margin-bottom=%d", c->out_h - c->rect.y - c->rect.h);
    arg(a, "columns=%dpx", c->rect.w);
    arg(a, "lines=%dpx", c->rect.h);
    break;
  }
  /* edge panels reserve their size by default; a non-reserving one has
   * to say so explicitly */
  if (z->edge != CTUI_WM_EDGE_NONE && !z->reserve) {
    arg(a, "override-exclusive-zone=yes");
    arg(a, "exclusive-zone=0");
  }
}

/* what runs in c's window: `ctui-wm zone ... <screen>/<zone>` */
static void zone_cmd(const SUPER *sv, const CHILD *c, ARGV *a) {
  arg(a, "%s", sv->self_exe);
  arg(a, "zone");
  arg(a, "--config=%s", sv->config_path);
  if (sv->verbosity & E_INF) {
    arg(a, "-v");
  }
  arg(a, "%s/%s", c->screen, c->zone);
}

/* the socket of the host kitty for these options: named by their hash, so
 * it stays the same across reloads */
static void host_socket(const SUPER *sv, const ARGV *opts, char *out,
                        size_t cap) {
  unsigned h = 2166136261u; /* FNV-1a, each string with its NUL */
  for (int i = 0; i < opts->argc; i++) {
    const char *p = opts->argv[i];
    do {
      h = (h ^ (unsigned char)*p) * 16777619u;
    } while (*p++);
  }
  snprintf(out, cap, "%s/host-%08x.sock", sv->runtime_dir, h);
}

const char *ctui_wm_super_child_socket(const SUPER *sv, const CHILD *c) {
  if (c->host >= 0 && c->host < sv->host_count) {
    return sv->hosts[c->host].sock;
  }
  return ctui_wm_zone_socket(c->screen, c->zone);
}

void ctui_wm_super_build_argv(const SUPER *sv, const CHILD *c, ARGV *a) {
  const CTUI_WM_ZONE *z = c->cfg;
  ARGV set;
  panel_settings(c, &set);
  argv_reset(a);
  if (z->shared) {
    arg(a, "launch");
    arg(a, "--type=os-panel");
    arg(a, "--os-window-class=%s", ctui_wm_zone_namespace(c->screen, z));
    arg(a, "--var=" CTUI_WM_ZONE_VAR "=%s/%s", c->screen, c->zone);
    for (int i = 0; i < set.argc; i++) {
      arg(a, "--os-panel");
      arg(a, "%s", set.argv[i]);
    }
    zone_cmd(sv, c, a);
    a->overflow |= set.overflow;
    return;
  }

  arg(a, "kitten");
  arg(a, "panel");
  arg(a, "--app-id=%s", ctui_wm_zone_namespace(c->screen, z));
  for (int i = 0; i < set.argc; i++) {
    if (strcmp(set.argv[i], "override-exclusive-zone=yes") == 0) {
      arg(a, "--override-exclusive-zone");
    } else {
      arg(a, "--%s", set.argv[i]);
    }
  }
  arg(a, "--listen-on=unix:%s", ctui_wm_zone_socket(c->screen, c->zone));
  arg(a, "-o");
  arg(a, "allow_remote_control=socket-only");
  /* kitty's config hot-reload is a ~16 MB helper process per panel; zones
   * get restarted by the supervisor instead */
  arg(a, "-o");
  arg(a, "auto_reload_config=-1");
  arg(a, "-o");
  arg(a, "watcher=%s", atexit_watcher());
  if (strcmp(ctui_wm_json_str(ctui_wm_json_get(z->content, "widget"), ""),
             "terminal") == 0) {
    terminal_args(sv, c, a);
  }
  kitty_opts(z, a);
  zone_cmd(sv, c, a);
  a->overflow |= set.overflow;
}

/* a hidden panel (it only exists to host the zones' os-panels) whose own
 * window just sleeps */
void ctui_wm_super_build_host_argv(const HOST *h, ARGV *a) {
  argv_reset(a);
  arg(a, "kitten");
  arg(a, "panel");
  arg(a, "--start-as-hidden");
  arg(a, "--app-id=ctui-wm-host");
  arg(a, "--layer=background");
  arg(a, "--edge=none");
  arg(a, "--columns=1");
  arg(a, "--lines=1");
  arg(a, "--listen-on=unix:%s", h->sock);
  arg(a, "-o");
  arg(a, "allow_remote_control=socket-only");
  arg(a, "-o");
  arg(a, "auto_reload_config=-1");
  arg(a, "-o");
  arg(a, "watcher=%s", atexit_watcher());
  /* the cell grid from the window's top-left pixel, not centered in it:
   * the screenshot popup lays its capture over the screen pixel for pixel
   * from there (a zone's "kitty" options, after this, still win) */
  arg(a, "-o");
  arg(a, "placement_strategy=top-left");
  /* and it turns its window's background see-through, so what the grid
   * leaves at the right and bottom edges shows the screen, not a bar */
  arg(a, "-o");
  arg(a, "dynamic_background_opacity=yes");
  for (int i = 0; i < h->opts.argc; i++) {
    arg(a, "%s", h->opts.argv[i]);
  }
  arg(a, "sleep");
  arg(a, "infinity");
  a->overflow |= h->opts.overflow;
}

/* the -o pair of opts (`-o`, `name=value`, ...) that sets name=value's
 * name, or -1 */
static int opt_find(const ARGV *opts, const char *name_value) {
  size_t len = strcspn(name_value, "=");
  for (int i = 1; i < opts->argc; i += 2) {
    if (strncmp(opts->argv[i], name_value, len) == 0 &&
        opts->argv[i][len] == '=') {
      return i;
    }
  }
  return -1;
}

int ctui_wm_super_plan_hosts(const SUPER *sv, CHILD *children, int n,
                             HOST **out) {
  HOST *hosts = calloc((size_t)(n ? n : 1), sizeof(*hosts));
  int count = 0;
  for (int i = 0; i < n; i++) {
    CHILD *c = &children[i];
    if (!c->cfg->shared) {
      continue;
    }
    /* a zone's options apply to its whole kitty: it joins the first one
     * none of whose options it sets to something else, adding its own */
    ARGV opts;
    argv_reset(&opts);
    kitty_opts(c->cfg, &opts);
    for (c->host = 0; c->host < count; c->host++) {
      const ARGV *h = &hosts[c->host].opts;
      int fits = 1;
      for (int k = 1; fits && k < opts.argc; k += 2) {
        int at = opt_find(h, opts.argv[k]);
        fits = at < 0 || strcmp(h->argv[at], opts.argv[k]) == 0;
      }
      if (fits) {
        break;
      }
    }
    if (c->host == count) {
      argv_reset(&hosts[count++].opts);
    }
    ARGV *h = &hosts[c->host].opts;
    h->overflow |= opts.overflow;
    for (int k = 1; k < opts.argc; k += 2) {
      if (opt_find(h, opts.argv[k]) < 0) {
        arg(h, "-o");
        arg(h, "%s", opts.argv[k]);
      }
    }
  }
  for (int i = 0; i < count; i++) {
    host_socket(sv, &hosts[i].opts, hosts[i].sock, sizeof hosts[i].sock);
  }
  *out = hosts;
  return count;
}

/* Go settings for a kitty's `kitten __atexit__` helper (every kitty has
 * one, ~20 MB): a smaller heap and one P save ~4 MB and 9 threads each.
 * Its shells get them removed again (kitty's `env NAME`), and a user's
 * own setting is left alone. Added at spawn, not by build_argv, so a
 * zone's signature (child_sig) stays what an older binary handed over. */
static const char *const GO_ENV[][2] = {{"GOGC", "20"}, {"GOMAXPROCS", "1"}};
#define GO_ENV_N (int)(sizeof GO_ENV / sizeof *GO_ENV)

/* a kitten panel's argv with the -o pairs removing GO_ENV from its
 * children right after `kitten panel` */
static void go_env_argv(const ARGV *a, const char **out, char opts[][32]) {
  int n = 0, k = 0;
  out[n++] = a->argv[0];
  out[n++] = a->argv[1];
  for (int i = 0; i < GO_ENV_N; i++) {
    if (!getenv(GO_ENV[i][0])) {
      snprintf(opts[k], 32, "env=%s", GO_ENV[i][0]);
      out[n++] = "-o";
      out[n++] = opts[k++];
    }
  }
  for (int i = 2; i < a->argc; i++) {
    out[n++] = a->argv[i];
  }
  out[n] = NULL;
}

/* fork + exec a in dir: its own session, the default signal mask (we
 * block some for the signalfd; kitty must see SIGTERM). -1 on failure */
static pid_t spawn_in(const char *dir, ARGV *a) {
  const char *argv[CTUI_WM_MAX_ARGS + 2 * GO_ENV_N + 1];
  char opts[GO_ENV_N][32];
  int kitty = a->argc >= 2 && strcmp(a->argv[0], "kitten") == 0 &&
              strcmp(a->argv[1], "panel") == 0;
  if (kitty) {
    go_env_argv(a, argv, opts);
  }
  pid_t pid = fork();
  if (pid == 0) {
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    setsid();
    if (chdir(dir) != 0) {
      _exit(127);
    }
    for (int i = 0; kitty && i < GO_ENV_N; i++) {
      setenv(GO_ENV[i][0], GO_ENV[i][1], 0);
    }
    execvp(kitty ? argv[0] : a->argv[0], kitty ? (char **)argv : a->argv);
    _exit(127);
  }
  return pid;
}

/* after something of ours exited (what: its name for the log): respawn it
 * with backoff -- 0.2s after a long run; 0.5s, 1s, 2s ... after dying
 * young -- or leave it down after CTUI_WM_MAX_CRASHES quick deaths */
static void backoff(const char *what, long started_ms, int *crashes,
                    long *respawn_at_ms) {
  long now = ctui_wm_super_now_ms(), lived = now - started_ms;
  *crashes = lived < CTUI_WM_CRASH_WINDOW_MS ? *crashes + 1 : 0;
  if (*crashes >= CTUI_WM_MAX_CRASHES) {
    *respawn_at_ms = 0;
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - %s died %d times within %dms of starting; "
              "leaving it down (fix the config, then SIGHUP)\n",
              what, *crashes, CTUI_WM_CRASH_WINDOW_MS);
    return;
  }
  long delay = *crashes ? 500L << (*crashes - 1) : 200;
  *respawn_at_ms = now + delay;
  ctui_logf(E_WRN,
            "[CTUI_WM:SUPER] - %s exited after %ldms; respawning in %ldms\n",
            what, lived, delay);
}

static void host_spawn(SUPER *sv, HOST *h) {
  ARGV a;
  ctui_wm_super_build_host_argv(h, &a);
  if (a.overflow) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - the kitty at %s: too many or too long "
              "\"kitty\" options; leaving it (and its zones) down\n",
              h->sock);
    h->respawn_at_ms = 0;
    return;
  }
  unlink(h->sock);
  pid_t pid = spawn_in(sv->state_dir, &a);
  if (pid < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - fork failed for the kitty at %s: %s\n",
              h->sock, strerror(errno));
    h->respawn_at_ms = ctui_wm_super_now_ms() + 1000;
    return;
  }
  h->pid = pid;
  h->ready = 0;
  h->started_ms = ctui_wm_super_now_ms();
  h->respawn_at_ms = 0;
  ctui_logf(E_INF, "[CTUI_WM:SUPER] - spawned the shared kitty at %s as pid %d\n",
            h->sock, (int)pid);
}

/* whether h's socket takes connections yet (it does a moment after start) */
static int host_ready(HOST *h) {
  if (h->ready) {
    return 1;
  }
  struct sockaddr_un sa = {.sun_family = AF_UNIX};
  if (strlen(h->sock) >= sizeof sa.sun_path) {
    return 0;
  }
  memcpy(sa.sun_path, h->sock, strlen(h->sock) + 1);
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  h->ready = fd >= 0 && connect(fd, (struct sockaddr *)&sa, sizeof sa) == 0;
  if (fd >= 0) {
    close(fd);
  }
  return h->ready;
}

/* the pid of the process in window id of k's kitty, -1 if not found */
static pid_t window_pid(const CTUI_WM_KITTY *k, int id) {
  CTUI_WM_JSON *ls = ctui_wm_kitty_ls(k);
  pid_t pid = -1;
  for (int o = 0; ls && o < ls->count; o++) {
    const CTUI_WM_JSON *tabs = ctui_wm_json_get(&ls->items[o], "tabs");
    for (int t = 0; tabs && t < tabs->count; t++) {
      const CTUI_WM_JSON *wins = ctui_wm_json_get(&tabs->items[t], "windows");
      for (int w = 0; wins && w < wins->count; w++) {
        const CTUI_WM_JSON *win = &wins->items[w];
        if (ctui_wm_json_int(ctui_wm_json_get(win, "id"), 0) == id) {
          pid = (pid_t)ctui_wm_json_int(ctui_wm_json_get(win, "pid"), -1);
        }
      }
    }
  }
  ctui_wm_json_free(ls);
  return pid;
}

/* a shared zone: an os-panel in its host, once the host is up. The zone
 * process is kitty's child, not ours, so its exit comes from a pidfd */
static void shared_spawn(SUPER *sv, CHILD *c, const char *logdir) {
  HOST *h = &sv->hosts[c->host];
  long now = ctui_wm_super_now_ms();
  if (h->pid <= 0) {
    /* follows its host back up (or stays down with it) */
    c->respawn_at_ms = h->respawn_at_ms ? h->respawn_at_ms + 50 : 0;
    return;
  }
  if (!host_ready(h)) {
    c->respawn_at_ms = now + (now - h->started_ms < 5000 ? 50 : 1000);
    return;
  }
  ARGV set, cmd;
  panel_settings(c, &set);
  argv_reset(&cmd);
  zone_cmd(sv, c, &cmd);
  if (set.overflow || cmd.overflow) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - %s/%s: its kitty arguments don't fit; "
              "leaving it down\n",
              c->screen, c->zone);
    c->respawn_at_ms = 0;
    return;
  }
  char var[160];
  snprintf(var, sizeof var, CTUI_WM_ZONE_VAR "=%s/%s", c->screen, c->zone);
  CTUI_WM_KITTY k = {0};
  /* fits: host_ready() checked its length */
  snprintf(k.path, sizeof k.path, "%s", ctui_wm_super_child_socket(sv, c));
  CTUI_WM_LAUNCH spec = {
      .type = "os-panel",
      .cwd = logdir,
      .var = var,
      .args = (const char *const *)cmd.argv,
      .os_panel = (const char *const *)set.argv,
      .os_window_class = ctui_wm_zone_namespace(c->screen, c->cfg)};
  int id = ctui_wm_kitty_launch(&k, &spec);
  pid_t pid = id > 0 ? window_pid(&k, id) : -1;
  int fd = pid > 0 ? (int)syscall(SYS_pidfd_open, pid, 0) : -1;
  c->started_ms = now;
  if (fd < 0) {
    if (id > 0) {
      ctui_wm_kitty_match(&k, "close-window", "id", id, 0);
    }
    char what[320];
    snprintf(what, sizeof what, "%s/%s (launch in %s failed)", c->screen,
             c->zone, k.path);
    backoff(what, c->started_ms, &c->crashes, &c->respawn_at_ms);
    return;
  }
  c->pid = pid;
  c->pidfd = fd;
  c->respawn_at_ms = 0;
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - started %s/%s in the shared kitty at %s: window "
            "%d, pid %d (%dx%d @ %d,%d, layer %s)\n",
            c->screen, c->zone, h->sock, id, (int)pid, c->rect.w, c->rect.h,
            c->rect.x, c->rect.y, c->cfg->layer);
}

void ctui_wm_super_spawn(SUPER *sv, CHILD *c) {
  char logdir[4096 + 160];
  snprintf(logdir, sizeof logdir, "%s/%s.%s", sv->state_dir, c->screen,
           c->zone);
  /* each zone logs to its own ctui.log (ctui writes it to the cwd) */
  ctui_wm_super_mkdir_p(logdir);
  if (c->host >= 0) {
    shared_spawn(sv, c, logdir);
    return;
  }

  ARGV a;
  ctui_wm_super_build_argv(sv, c, &a);
  if (a.overflow) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - %s/%s: too many or too long \"keys\"/"
              "\"kitty\" options for one kitty command line; leaving it "
              "down\n",
              c->screen, c->zone);
    c->respawn_at_ms = 0;
    return;
  }
  unlink(ctui_wm_zone_socket(c->screen, c->zone));
  pid_t pid = spawn_in(logdir, &a);
  if (pid < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - fork failed for %s/%s: %s\n", c->screen,
              c->zone, strerror(errno));
    c->respawn_at_ms = ctui_wm_super_now_ms() + 1000;
    return;
  }
  c->pid = pid;
  c->started_ms = ctui_wm_super_now_ms();
  c->respawn_at_ms = 0;
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - spawned %s/%s as pid %d (%dx%d @ %d,%d, layer "
            "%s)\n",
            c->screen, c->zone, (int)pid, c->rect.w, c->rect.h, c->rect.x,
            c->rect.y, c->cfg->layer);
}

/* status: its wait status, -1 for a shared zone (not our child) */
static void child_exited(CHILD *c, int status) {
  char what[200];
  if (status >= 0) {
    snprintf(what, sizeof what, "%s/%s (pid %d, status 0x%x)", c->screen,
             c->zone, (int)c->pid, status);
  } else {
    snprintf(what, sizeof what, "%s/%s (pid %d, shared)", c->screen, c->zone,
             (int)c->pid);
  }
  if (c->pidfd >= 0) {
    close(c->pidfd);
    c->pidfd = -1;
  }
  c->pid = 0;
  if (c->parked) {
    ctui_logf(E_INF, "[CTUI_WM:SUPER] - %s exited while parked\n", what);
    c->respawn_at_ms = 0;
    return;
  }
  backoff(what, c->started_ms, &c->crashes, &c->respawn_at_ms);
}

/* a host kitty exited, and so did every zone in it: they come back
 * with it, without counting that as their crash */
static void host_exited(SUPER *sv, int host, int status) {
  HOST *h = &sv->hosts[host];
  char what[4096 + 96];
  snprintf(what, sizeof what, "the shared kitty at %s (pid %d, status 0x%x)",
           h->sock, (int)h->pid, status);
  h->pid = 0;
  h->ready = 0;
  backoff(what, h->started_ms, &h->crashes, &h->respawn_at_ms);
  for (int i = 0; i < sv->child_count; i++) {
    CHILD *c = &sv->children[i];
    if (c->host != host) {
      continue;
    }
    if (c->pidfd >= 0) {
      close(c->pidfd);
      c->pidfd = -1;
    }
    c->pid = 0;
    c->crashes = 0;
    c->respawn_at_ms = h->respawn_at_ms ? h->respawn_at_ms + 50 : 0;
  }
}

void ctui_wm_super_reap(SUPER *sv) {
  int status;
  pid_t pid;
  while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
    if (sv->idle_on && ctui_wm_idle_reaped(&sv->idle, pid, status)) {
      continue;
    }
    if (ctui_wm_super_wm_reaped(sv, pid, status)) {
      continue;
    }
    for (int i = 0; i < sv->child_count; i++) {
      CHILD *c = &sv->children[i];
      if (c->host < 0 && c->pid == pid) {
        kitty_leftovers(pid);
        child_exited(c, status);
      }
    }
    for (int i = 0; i < sv->host_count; i++) {
      if (sv->hosts[i].pid == pid) {
        kitty_leftovers(pid);
        host_exited(sv, i, status);
      }
    }
  }
}

static int exited(int pidfd) {
  struct pollfd p = {.fd = pidfd, .events = POLLIN};
  return poll(&p, 1, 0) > 0;
}

int ctui_wm_super_zones_prepare(const SUPER *sv, struct pollfd *pfds,
                                int max) {
  int n = 0;
  for (int i = 0; i < sv->child_count && n < max; i++) {
    if (sv->children[i].pidfd >= 0) {
      pfds[n++] = (struct pollfd){.fd = sv->children[i].pidfd, .events = POLLIN};
    }
  }
  return n;
}

void ctui_wm_super_zones_dispatch(SUPER *sv, const struct pollfd *pfds,
                                  int n) {
  for (int p = 0; p < n; p++) {
    if (!pfds[p].revents) {
      continue;
    }
    for (int i = 0; i < sv->child_count; i++) {
      CHILD *c = &sv->children[i];
      /* re-checked: a reload or host exit since the poll may have closed
       * that fd, and a new pidfd may have its number now */
      if (c->pidfd == pfds[p].fd && exited(c->pidfd)) {
        child_exited(c, -1);
      }
    }
  }
}

long ctui_wm_super_zones_next_ms(const SUPER *sv, long now) {
  long next = -1;
  for (int i = 0; i < sv->child_count + sv->host_count; i++) {
    long at = i < sv->child_count ? sv->children[i].respawn_at_ms
                                  : sv->hosts[i - sv->child_count].respawn_at_ms;
    if (at) {
      long in = at > now ? at - now : 0;
      next = next < 0 || in < next ? in : next;
    }
    at = i < sv->child_count ? sv->children[i].focus_at_ms : 0;
    if (at) {
      long in = at > now ? at - now : 0;
      next = next < 0 || in < next ? in : next;
    }
  }
  return next;
}

static int focus_zone(const SUPER *sv, const CHILD *c);

void ctui_wm_super_zones_tick(SUPER *sv, long now) {
  for (int i = 0; i < sv->host_count; i++) {
    HOST *h = &sv->hosts[i];
    if (!h->pid && h->respawn_at_ms && now >= h->respawn_at_ms) {
      host_spawn(sv, h);
    }
  }
  for (int i = 0; i < sv->child_count; i++) {
    CHILD *c = &sv->children[i];
    if (!c->pid && c->respawn_at_ms && now >= c->respawn_at_ms) {
      ctui_wm_super_spawn(sv, c);
    }
    if (c->focus_at_ms && now >= c->focus_at_ms) {
      /* a zone just started answers once its kitty is up: 10 s of tries */
      int ok = c->pid && focus_zone(sv, c) == 0;
      c->focus_at_ms = !ok && ++c->focus_tries < 40 ? now + 250 : 0;
      if (ok || !c->focus_at_ms) {
        ctui_logf(ok ? E_INF : E_WRN, "[CTUI_WM:SUPER] - %s/%s focused: %s\n",
                  c->screen, c->zone, ok ? "ok" : "gave up");
      }
    }
  }
}

static void signal_proc(pid_t pid, const int *pidfd, int sig) {
  if (pidfd && *pidfd >= 0) {
    syscall(SYS_pidfd_send_signal, *pidfd, sig, NULL, 0);
  } else {
    kill(pid, sig);
  }
}

/* SIGTERM every running zone and host, then SIGKILL whatever's still up
 * after 3s */
static void stop_running(CHILD *children, int n, HOST *hosts, int nh) {
  typedef struct {
    pid_t *pid;
    int *pidfd; /* NULL: our child, waited for */
  } PROC;
  PROC *procs = calloc((size_t)(n + nh + 1), sizeof(*procs));
  int count = 0;
  for (int i = 0; i < n; i++) {
    if (children[i].pid > 0) {
      procs[count++] = (PROC){&children[i].pid,
                              children[i].pidfd >= 0 ? &children[i].pidfd
                                                     : NULL};
    }
  }
  for (int i = 0; i < nh; i++) {
    if (hosts[i].pid > 0) {
      procs[count++] = (PROC){&hosts[i].pid, NULL};
    }
  }
  /* a shared zone isn't our child, so its pid may be reused once it
   * exits: signal it through its pidfd. Ours stay zombies until reaped. */
  for (int i = 0; i < count; i++) {
    signal_proc(*procs[i].pid, procs[i].pidfd, SIGTERM);
  }
  long deadline = ctui_wm_super_now_ms() + 3000;
  for (;;) {
    int alive = 0;
    for (int i = 0; i < count; i++) {
      PROC *p = &procs[i];
      if (*p->pid > 0 && (p->pidfd ? exited(*p->pidfd)
                                   : waitpid(*p->pid, NULL, WNOHANG) == *p->pid)) {
        *p->pid = 0;
      }
      alive += *p->pid > 0;
    }
    if (!alive || ctui_wm_super_now_ms() > deadline) {
      break;
    }
    nanosleep(&(struct timespec){.tv_nsec = 50 * 1000 * 1000}, NULL);
  }
  for (int i = 0; i < count; i++) {
    PROC *p = &procs[i];
    if (*p->pid > 0) {
      signal_proc(*p->pid, p->pidfd, SIGKILL);
      if (!p->pidfd) {
        waitpid(*p->pid, NULL, 0);
      }
      *p->pid = 0;
    }
    if (p->pidfd) {
      close(*p->pidfd);
      *p->pidfd = -1;
    }
  }
  free(procs);
}

void ctui_wm_super_stop_all(SUPER *sv) {
  stop_running(sv->children, sv->child_count, sv->hosts, sv->host_count);
  free(sv->children);
  free(sv->hosts);
  sv->children = NULL;
  sv->child_count = 0;
  sv->hosts = NULL;
  sv->host_count = 0;
}

int ctui_wm_super_start_all(SUPER *sv) {
  sv->child_count = ctui_wm_super_plan_children(sv, sv->cfg, &sv->children);
  sv->host_count =
      ctui_wm_super_plan_hosts(sv, sv->children, sv->child_count, &sv->hosts);
  for (int i = 0; i < sv->host_count; i++) {
    host_spawn(sv, &sv->hosts[i]);
  }
  for (int i = 0; i < sv->child_count; i++) {
    if (!sv->children[i].parked) {
      ctui_wm_super_spawn(sv, &sv->children[i]);
    }
  }
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - %d zone(s), %d shared kitty(s) @ tick %d\n",
            sv->child_count, sv->host_count, ctui_tick_advance());
  return sv->child_count;
}

void ctui_wm_super_teardown(SUPER *sv, const char *why) {
  ctui_logf(E_WRN, "[CTUI_WM:SUPER] - %s: stopping every zone\n", why);
  ctui_wm_super_stop_all(sv);
  sv->torn_down = 1;
}

void ctui_wm_super_restore(SUPER *sv) {
  ctui_logf(E_WRN, "[CTUI_WM:SUPER] - restoring every zone from the "
                   "config\n");
  /* whatever a reload in between planned (parked zones) goes too */
  ctui_wm_super_stop_all(sv);
  sv->torn_down = 0;
  ctui_wm_super_start_all(sv);
  ctui_wm_super_layout_broadcast(sv);
}

/* what decides whether a running zone can stay: how it's started (its
 * whole command line; a shared one's host options too) and what it shows.
 * A backdrop's lines follow the other zones by the hub (the layout
 * broadcast), not by a restart. Equal signatures, equal zone -- across a
 * reload, and across a re-exec, where the new binary compares its own
 * signatures against the ones the old one handed over. A terminal zone's
 * key maps are left out: the zone's own "keys" are in its content
 * anyway, and a new binary's new default keys mustn't end every shell in
 * it (they come with the zone's next start). The same for the __atexit__
 * watcher (ATEXIT_PY): zones older than it keep their helper until their
 * next start. */
int ctui_wm_super_sig_skips(const char *opt) {
  const char *w = atexit_watcher();
  return strncmp(opt, "map=", 4) == 0 ||
         (strncmp(opt, "watcher=", 8) == 0 && strcmp(opt + 8, w) == 0);
}

static void child_sig(const SUPER *sv, const CHILD *c, const HOST *hosts,
                      CTUI_WM_BUF *b) {
  ARGV a;
  ctui_wm_super_build_argv(sv, c, &a);
  ctui_wm_buf_printf(b, "%s/%s\x1e", c->screen, c->zone);
  for (int i = 0; i < a.argc; i++) {
    if (strcmp(a.argv[i], "-o") == 0 && i + 1 < a.argc &&
        ctui_wm_super_sig_skips(a.argv[i + 1])) {
      i++;
      continue;
    }
    ctui_wm_buf_printf(b, "%s\x1f", a.argv[i]);
  }
  ctui_wm_buf_add(b, "\x1e", 1);
  ctui_wm_json_write(b, c->cfg->content);
  if (c->cfg->padding) {
    /* only when there is one: the zones without keep the signature an
     * older binary handed over */
    ctui_wm_buf_add(b, "\x1e" "padding", 8);
    ctui_wm_json_write(b, c->cfg->padding);
  }
  if (c->host >= 0) {
    ctui_wm_buf_add(b, "\x1e" "host", 5);
    const ARGV *o = &hosts[c->host].opts;
    for (int i = 0; i < o->argc; i++) {
      ctui_wm_buf_printf(b, "\x1f%s", o->argv[i]);
    }
  }
}

/* the signatures of n planned children, malloc'd (free with sigs_free) */
static char **plan_sigs(const SUPER *sv, const CHILD *children, int n,
                        const HOST *hosts) {
  char **sigs = calloc((size_t)(n ? n : 1), sizeof(*sigs));
  for (int i = 0; i < n; i++) {
    CTUI_WM_BUF b = {0};
    child_sig(sv, &children[i], hosts, &b);
    sigs[i] = b.s;
  }
  return sigs;
}

/* works on a signature an older binary handed over, too (one whose
 * backdrop signatures still carried the other zones' rects: those restart
 * once) */
char *ctui_wm_super_sig_without_maps(const char *sig) {
  char *out = malloc(strlen(sig) + 1), *o = out;
  const char *p = sig;
  while (*p) {
    int token = p == sig || p[-1] == '\x1e' || p[-1] == '\x1f';
    if (token && strncmp(p,
                         "-o\x1f"
                         "map=",
                         7) == 0) {
      const char *end = strchr(p + 3, '\x1f');
      if (end) {
        p = end + 1;
        continue;
      }
    }
    *o++ = *p++;
  }
  *o = '\0';
  return out;
}

char *ctui_wm_super_geo_free(const char *sig) {
  static const char *keys[] = {"margin-left=", "margin-top=",
                               "margin-right=", "margin-bottom=",
                               "columns=", "lines="};
  size_t len = strlen(sig);
  char *out = malloc(len + 1);
  size_t o = 0;
  const char *p = strchr(sig, '\x1e'); /* the argv: up to the next one */
  const char *end = p ? strchr(p + 1, '\x1e') : NULL;
  if (!p || !end) {
    memcpy(out, sig, len + 1);
    return out;
  }
  p++;
  memcpy(out, sig, (size_t)(p - sig));
  o = (size_t)(p - sig);
  while (p < end) {
    const char *tok_end = memchr(p, '\x1f', (size_t)(end - p));
    tok_end = tok_end ? tok_end : end;
    const char *k = p + (strncmp(p, "--", 2) == 0 ? 2 : 0);
    size_t keep = (size_t)(tok_end - p);
    for (size_t i = 0; i < sizeof keys / sizeof *keys; i++) {
      size_t kl = strlen(keys[i]);
      if ((size_t)(tok_end - k) >= kl && strncmp(k, keys[i], kl) == 0) {
        keep = (size_t)(k - p) + kl;
      }
    }
    memcpy(out + o, p, keep);
    o += keep;
    p = tok_end;
    if (p < end) {
      out[o++] = *p++; /* the \x1f */
    }
  }
  memcpy(out + o, end, len - (size_t)(end - sig) + 1);
  return out;
}

/* kitty's resize-os-window --action=os-panel on c's surface with the
 * panel settings set (all of them, or with incremental only those). 0, or
 * -1 if kitty refused */
static int panel_call(const SUPER *sv, const CHILD *c, const ARGV *set,
                      int incremental) {
  CTUI_WM_BUF p = {0};
  ctui_wm_buf_printf(&p, "{\"action\":\"os-panel\",%s\"os_panel\":[",
                     incremental ? "\"incremental\":true," : "");
  for (int i = 0; i < set->argc; i++) {
    if (i) {
      ctui_wm_buf_add(&p, ",", 1);
    }
    ctui_wm_json_quote(&p, set->argv[i]);
  }
  ctui_wm_buf_add(&p, "]", 1);
  if (c->host >= 0) {
    char match[160];
    snprintf(match, sizeof match, "var:" CTUI_WM_ZONE_VAR "=%s/%s",
             c->screen, c->zone);
    ctui_wm_buf_printf(&p, ",\"match\":");
    ctui_wm_json_quote(&p, match);
  } else {
    /* a kitty of its own: its one OS window (kitty dedups by it) */
    ctui_wm_buf_printf(&p, ",\"all\":true");
  }
  ctui_wm_buf_add(&p, "}", 1);

  CTUI_WM_KITTY k = {0};
  snprintf(k.path, sizeof k.path, "%s", ctui_wm_super_child_socket(sv, c));
  CTUI_WM_JSON *data = NULL;
  int rc = ctui_wm_kitty_call(&k, "resize-os-window", p.s, &data);
  ctui_wm_json_free(data);
  free(p.s);
  return rc;
}

/* moves a running zone's surface to c's rect in place (the full panel
 * settings), so its shells and tabs live on. 0, or -1 if kitty refused
 * (logged). */
static int move_zone(const SUPER *sv, const CHILD *c) {
  ARGV set;
  panel_settings(c, &set);
  int rc = panel_call(sv, c, &set, 0);
  ctui_logf(rc == 0 ? E_INF : E_WRN,
            "[CTUI_WM:SUPER] - %s/%s moved to %dx%d @ %d,%d: %s\n", c->screen,
            c->zone, c->rect.w, c->rect.h, c->rect.x, c->rect.y,
            rc == 0 ? "ok" : "failed");
  return rc;
}

/* gives c's surface the keyboard: an on-demand layer surface gets it only
 * from a click (river has no request for it), and "exclusive" only takes
 * it above the windows -- so for a moment the zone is an exclusive top
 * (or overlay) surface, then back to its own layer, on demand, keeping
 * the focus. 0, or -1 if kitty didn't answer */
static int focus_zone(const SUPER *sv, const CHILD *c) {
  ARGV set;
  argv_reset(&set);
  arg(&set, "layer=%s",
      strcmp(c->cfg->layer, "overlay") == 0 ? "overlay" : "top");
  arg(&set, "focus-policy=exclusive");
  if (panel_call(sv, c, &set, 1) != 0) {
    return -1;
  }
  argv_reset(&set);
  arg(&set, "layer=%s", c->cfg->layer);
  arg(&set, "focus-policy=on-demand");
  return panel_call(sv, c, &set, 1);
}

void ctui_wm_super_zone_focus_later(SUPER *sv, const char *name, long in_ms) {
  for (int i = 0; i < sv->child_count; i++) {
    CHILD *c = &sv->children[i];
    size_t n = strlen(c->screen);
    if (!c->parked && strncmp(name, c->screen, n) == 0 && name[n] == '/' &&
        strcmp(name + n + 1, c->zone) == 0) {
      c->focus_at_ms = ctui_wm_super_now_ms() + in_ms;
      c->focus_tries = 0;
    }
  }
}

static void sigs_free(char **sigs, int n) {
  for (int i = 0; i < n; i++) {
    free(sigs[i]);
  }
  free(sigs);
}

void ctui_wm_super_reload(SUPER *sv) {
  char err[512];
  CTUI_WM_CONFIG *cfg = ctui_wm_super_layout_config(sv, err, sizeof err);
  if (!cfg) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - reload failed, keeping the running "
              "config: %s\n",
              err);
    return;
  }
  CHILD *next;
  HOST *hosts;
  int n = ctui_wm_super_plan_children(sv, cfg, &next);
  int nh = ctui_wm_super_plan_hosts(sv, next, n, &hosts);
  /* a running host with the same options keeps running (and so can the
   * unchanged zones in it) */
  for (int i = 0; i < nh; i++) {
    for (int j = 0; j < sv->host_count; j++) {
      HOST *old = &sv->hosts[j];
      if (old->pid > 0 && same_argv(&old->opts, &hosts[i].opts)) {
        hosts[i].pid = old->pid;
        hosts[i].ready = old->ready;
        hosts[i].started_ms = old->started_ms;
        hosts[i].crashes = old->crashes;
        old->pid = 0;
        break;
      }
    }
  }
  /* a running zone survives untouched iff its signature is unchanged, so
   * editing one zone doesn't kill the shells living in another */
  char **old_sigs = plan_sigs(sv, sv->children, sv->child_count, sv->hosts);
  char **new_sigs = plan_sigs(sv, next, n, hosts);
  int kept = 0;
  for (int i = 0; i < n; i++) {
    for (int j = 0; j < sv->child_count; j++) {
      CHILD *old = &sv->children[j];
      /* a parked zone lost its surface: it restarts once its screen is
       * back */
      if (old->pid > 0 && strcmp(old_sigs[j], new_sigs[i]) == 0 &&
          !(old->parked && !next[i].parked)) {
        next[i].pid = old->pid;
        next[i].pidfd = old->pidfd;
        next[i].started_ms = old->started_ms;
        next[i].crashes = old->crashes;
        old->pid = 0;
        old->pidfd = -1;
        kept++;
        break;
      }
    }
  }
  /* one that only moved keeps running, moved in place below */
  int *moved = calloc((size_t)(n > 0 ? n : 1), sizeof(*moved));
  int move_count = 0;
  for (int i = 0; i < n; i++) {
    char *geo = ctui_wm_super_geo_free(new_sigs[i]);
    for (int j = 0; j < sv->child_count && !next[i].pid; j++) {
      CHILD *old = &sv->children[j];
      char *old_geo = old->pid > 0 ? ctui_wm_super_geo_free(old_sigs[j]) : NULL;
      int same = old_geo && strcmp(old_geo, geo) == 0;
      free(old_geo);
      if (same && !old->parked && !next[i].parked) {
        next[i].pid = old->pid;
        next[i].pidfd = old->pidfd;
        next[i].started_ms = old->started_ms;
        next[i].crashes = old->crashes;
        old->pid = 0;
        old->pidfd = -1;
        moved[i] = 1;
        move_count++;
      }
    }
    free(geo);
  }
  sigs_free(old_sigs, sv->child_count);
  sigs_free(new_sigs, n);
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - reloading config: %d zone(s) unchanged, %d "
            "moved, %d old one(s) stopped\n",
            kept, move_count, sv->child_count - kept - move_count);
  /* stop first: a changed zone's replacement reuses its socket path */
  ctui_wm_super_stop_all(sv);
  ctui_wm_config_free(sv->cfg);
  sv->cfg = cfg;
  sv->children = next;
  sv->child_count = n;
  sv->hosts = hosts;
  sv->host_count = nh;
  for (int i = 0; i < nh; i++) {
    if (!hosts[i].pid) {
      host_spawn(sv, &hosts[i]);
    }
  }
  for (int i = 0; i < n; i++) {
    if (moved[i]) {
      move_zone(sv, &next[i]);
    } else if (!next[i].pid && !next[i].parked) {
      ctui_wm_super_spawn(sv, &next[i]);
    }
  }
  free(moved);
  ctui_wm_super_layout_broadcast(sv);
}

const CHILD *ctui_wm_super_find_child(const SUPER *sv, const char *screen,
                                      const char *zone) {
  for (int i = 0; i < sv->child_count; i++) {
    const CHILD *c = &sv->children[i];
    if (c->pid > 0 && !c->parked && strcmp(c->screen, screen) == 0 &&
        strcmp(c->zone, zone) == 0) {
      return c;
    }
  }
  return NULL;
}

/* --- re-exec: handing the running zones to the new binary --- */

void ctui_wm_super_handoff_write(const SUPER *sv, CTUI_WM_BUF *b) {
  char **sigs = plan_sigs(sv, sv->children, sv->child_count, sv->hosts);
  ctui_wm_buf_add(b, "{\"hosts\":[", 10);
  for (int i = 0, first = 1; i < sv->host_count; i++) {
    const HOST *h = &sv->hosts[i];
    if (h->pid <= 0) {
      continue;
    }
    ctui_wm_buf_printf(b, "%s{\"pid\":%d,\"ready\":%d,\"started\":%ld,"
                          "\"crashes\":%d,\"opts\":",
                       first ? "" : ",", (int)h->pid, h->ready, h->started_ms,
                       h->crashes);
    ctui_wm_json_quote_list(b, (const char *const *)h->opts.argv);
    ctui_wm_buf_add(b, "}", 1);
    first = 0;
  }
  /* a pidfd past what ctui_wm_super_handoff_fds() keeps open goes over as
   * CTUI_WM_PIDFD_REOPEN, not as a number some other fd may have by then */
  ctui_wm_buf_add(b, "],\"zones\":[", 11);
  for (int i = 0, first = 1, fds = 0; i < sv->child_count; i++) {
    const CHILD *c = &sv->children[i];
    if (c->pid <= 0) {
      continue;
    }
    int pidfd = c->pidfd;
    if (pidfd >= 0 && fds++ >= CTUI_WM_MAX_SHARED) {
      pidfd = CTUI_WM_PIDFD_REOPEN;
    }
    ctui_wm_buf_printf(b, "%s{\"pid\":%d,\"pidfd\":%d,\"started\":%ld,"
                          "\"crashes\":%d,\"parked\":%d,\"sig\":",
                       first ? "" : ",", (int)c->pid, pidfd, c->started_ms,
                       c->crashes, c->parked);
    ctui_wm_json_quote(b, sigs[i]);
    ctui_wm_buf_add(b, "}", 1);
    first = 0;
  }
  ctui_wm_buf_add(b, "],\"known\":[", 11);
  for (int i = 0; i < sv->known_count; i++) {
    const CTUI_WM_OUTPUT *o = &sv->known[i];
    ctui_wm_buf_printf(b, "%s{\"w\":%d,\"h\":%d,\"scale\":%.17g,\"name\":",
                       i ? "," : "", o->width, o->height, o->scale);
    ctui_wm_json_quote(b, o->name);
    ctui_wm_buf_add(b, "}", 1);
  }
  ctui_wm_buf_printf(b, "],\"wm\":%d}", (int)sv->wm_pid);
  sigs_free(sigs, sv->child_count);
}

void ctui_wm_super_handoff_fds(const SUPER *sv, int *fds, int max, int *n) {
  for (int i = 0; i < sv->child_count && *n < max; i++) {
    if (sv->children[i].pid > 0 && sv->children[i].pidfd >= 0) {
      fds[(*n)++] = sv->children[i].pidfd;
    }
  }
}

/* a pidfd handed over for pid, or a fresh one if it didn't make it */
static int adopt_pidfd(int fd, pid_t pid) {
  if (fd >= 0 && fcntl(fd, F_SETFD, FD_CLOEXEC) == 0) {
    return fd;
  }
  return (int)syscall(SYS_pidfd_open, pid, 0);
}

int ctui_wm_super_adopt_all(SUPER *sv, const CTUI_WM_JSON *handoff) {
  const CTUI_WM_JSON *known = ctui_wm_json_get(handoff, "known");
  for (int i = 0; known && known->type == CTUI_WM_JSON_ARRAY && i < known->count;
       i++) {
    const CTUI_WM_JSON *o = &known->items[i];
    CTUI_WM_OUTPUT out = {
        .width = ctui_wm_json_int(ctui_wm_json_get(o, "w"), 0),
        .height = ctui_wm_json_int(ctui_wm_json_get(o, "h"), 0),
        .scale = ctui_wm_json_num(ctui_wm_json_get(o, "scale"), 1)};
    snprintf(out.name, sizeof out.name, "%s",
             ctui_wm_json_str(ctui_wm_json_get(o, "name"), ""));
    remember_outputs(sv, &out, 1);
  }
  sv->child_count = ctui_wm_super_plan_children(sv, sv->cfg, &sv->children);
  sv->host_count =
      ctui_wm_super_plan_hosts(sv, sv->children, sv->child_count, &sv->hosts);
  const CTUI_WM_JSON *old_hosts = ctui_wm_json_get(handoff, "hosts");
  const CTUI_WM_JSON *old_zones = ctui_wm_json_get(handoff, "zones");
  int nh = old_hosts && old_hosts->type == CTUI_WM_JSON_ARRAY ? old_hosts->count
                                                              : 0;
  int nz = old_zones && old_zones->type == CTUI_WM_JSON_ARRAY ? old_zones->count
                                                              : 0;
  /* what isn't taken over gets stopped, as in a reload */
  HOST *gone_hosts = calloc((size_t)nh + 1, sizeof(*gone_hosts));
  CHILD *gone = calloc((size_t)nz + 1, sizeof(*gone));
  int ngh = 0, ng = 0;

  for (int j = 0; j < nh; j++) {
    const CTUI_WM_JSON *o = &old_hosts->items[j];
    pid_t pid = (pid_t)ctui_wm_json_int(ctui_wm_json_get(o, "pid"), 0);
    const CTUI_WM_JSON *opts = ctui_wm_json_get(o, "opts");
    ARGV a;
    argv_reset(&a);
    for (int k = 0; opts && opts->type == CTUI_WM_JSON_ARRAY && k < opts->count;
         k++) {
      arg(&a, "%s", ctui_wm_json_str(&opts->items[k], ""));
    }
    HOST *h = NULL;
    for (int i = 0; !h && i < sv->host_count; i++) {
      if (!sv->hosts[i].pid && same_argv(&sv->hosts[i].opts, &a)) {
        h = &sv->hosts[i];
      }
    }
    if (!h) {
      h = &gone_hosts[ngh++];
    }
    h->pid = pid;
    h->ready = ctui_wm_json_int(ctui_wm_json_get(o, "ready"), 0);
    h->started_ms = (long)ctui_wm_json_llong(ctui_wm_json_get(o, "started"), 0);
    h->crashes = ctui_wm_json_int(ctui_wm_json_get(o, "crashes"), 0);
  }

  char **sigs = plan_sigs(sv, sv->children, sv->child_count, sv->hosts);
  int kept = 0, move_count = 0;
  int *moved = calloc((size_t)sv->child_count + 1, sizeof(*moved));
  CHILD **took = calloc((size_t)nz + 1, sizeof(*took));
  /* first the zones the config still describes the same way, then (as
   * in a reload) the ones that only moved */
  for (int pass = 0; pass < 2; pass++) {
    for (int j = 0; j < nz; j++) {
      const CTUI_WM_JSON *o = &old_zones->items[j];
      char *sig = ctui_wm_super_sig_without_maps(
          ctui_wm_json_str(ctui_wm_json_get(o, "sig"), ""));
      int parked = ctui_wm_json_int(ctui_wm_json_get(o, "parked"), 0);
      char *geo = pass ? ctui_wm_super_geo_free(sig) : NULL;
      for (int i = 0; !took[j] && i < sv->child_count; i++) {
        CHILD *n = &sv->children[i];
        int taken = 0;
        for (int k = 0; k < nz; k++) {
          taken = taken || took[k] == n;
        }
        if (taken) {
          continue;
        }
        char *ngeo = pass ? ctui_wm_super_geo_free(sigs[i]) : NULL;
        int same = pass ? strcmp(ngeo, geo) == 0 && !parked && !n->parked
                        : strcmp(sigs[i], sig) == 0;
        free(ngeo);
        /* a shared zone also needs its host taken over; a parked one is
         * kept only while it stays parked (as in a reload) */
        if (same && (n->host < 0 || sv->hosts[n->host].pid > 0) &&
            !(parked && !n->parked)) {
          took[j] = n;
          moved[i] = pass;
          pass ? move_count++ : kept++;
        }
      }
      free(geo);
      free(sig);
    }
  }
  for (int j = 0; j < nz; j++) {
    const CTUI_WM_JSON *o = &old_zones->items[j];
    pid_t pid = (pid_t)ctui_wm_json_int(ctui_wm_json_get(o, "pid"), 0);
    int fd = ctui_wm_json_int(ctui_wm_json_get(o, "pidfd"), -1);
    CHILD *c = took[j];
    if (!c) {
      c = &gone[ng++];
      /* only whether it's ours to wait for */
      c->host = fd >= 0 || fd == CTUI_WM_PIDFD_REOPEN ? 0 : -1;
    }
    c->pid = pid;
    c->pidfd = fd >= 0 || fd == CTUI_WM_PIDFD_REOPEN ? adopt_pidfd(fd, pid)
                                                     : -1;
    c->started_ms = (long)ctui_wm_json_llong(ctui_wm_json_get(o, "started"), 0);
    c->crashes = ctui_wm_json_int(ctui_wm_json_get(o, "crashes"), 0);
    if (c->host >= 0 && c->pidfd < 0) {
      c->pid = 0; /* gone during the exec: respawned below */
    }
  }
  free(took);
  sigs_free(sigs, sv->child_count);
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - re-exec: took over %d of %d zone(s) (%d "
            "moved), stopping %d zone(s) and %d shared kitty(s) the config "
            "dropped\n",
            kept + move_count, sv->child_count, move_count, ng, ngh);
  stop_running(gone, ng, gone_hosts, ngh);
  free(gone);
  free(gone_hosts);

  for (int i = 0; i < sv->host_count; i++) {
    if (!sv->hosts[i].pid) {
      host_spawn(sv, &sv->hosts[i]);
    }
  }
  for (int i = 0; i < sv->child_count; i++) {
    if (moved[i] && sv->children[i].pid > 0) {
      move_zone(sv, &sv->children[i]);
    } else if (!sv->children[i].pid && !sv->children[i].parked) {
      ctui_wm_super_spawn(sv, &sv->children[i]);
    }
  }
  free(moved);
  /* whatever exited while the old binary was handing over */
  ctui_wm_super_reap(sv);
  return sv->child_count;
}

/* whether pid is a `ctui-wm zone` running another binary than ours (self:
 * our own, stat()ed through /proc/self/exe, which follows even a deleted
 * one) */
static int stale_zone(pid_t pid, const struct stat *self) {
  char path[64], cmd[256];
  snprintf(path, sizeof path, "/proc/%d/cmdline", (int)pid);
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  ssize_t n = fd >= 0 ? read(fd, cmd, sizeof cmd - 1) : -1;
  if (fd >= 0) {
    close(fd);
  }
  if (n <= 0) {
    return 0;
  }
  cmd[n] = '\0';
  const char *sub = cmd + strlen(cmd) + 1; /* argv[1] */
  struct stat st;
  snprintf(path, sizeof path, "/proc/%d/exe", (int)pid);
  return sub < cmd + n && strcmp(sub, "zone") == 0 && stat(path, &st) == 0 &&
         (st.st_ino != self->st_ino || st.st_dev != self->st_dev);
}

/* SIGUSR2s every zone process in k's kitty that runs an old binary */
static int upgrade_kitty(const CTUI_WM_KITTY *k, const struct stat *self) {
  CTUI_WM_JSON *ls = ctui_wm_kitty_ls(k);
  int n = 0;
  for (int o = 0; ls && o < ls->count; o++) {
    const CTUI_WM_JSON *tabs = ctui_wm_json_get(&ls->items[o], "tabs");
    for (int t = 0; tabs && t < tabs->count; t++) {
      const CTUI_WM_JSON *wins = ctui_wm_json_get(&tabs->items[t], "windows");
      for (int w = 0; wins && w < wins->count; w++) {
        pid_t pid = (pid_t)ctui_wm_json_int(
            ctui_wm_json_get(&wins->items[w], "pid"), -1);
        if (pid > 0 && stale_zone(pid, self) && kill(pid, SIGUSR2) == 0) {
          n++;
        }
      }
    }
  }
  ctui_wm_json_free(ls);
  return n;
}

void ctui_wm_super_upgrade_zones(SUPER *sv) {
  struct stat self;
  if (stat("/proc/self/exe", &self) != 0) {
    return;
  }
  int n = 0;
  for (int i = 0; i < sv->child_count; i++) {
    const CHILD *c = &sv->children[i];
    if (c->pid <= 0) {
      continue;
    }
    if (c->host >= 0) {
      n += stale_zone(c->pid, &self) && kill(c->pid, SIGUSR2) == 0;
      continue;
    }
    /* a kitty of its own: the zone and, in a terminal zone, every tab's
     * strip are its windows */
    CTUI_WM_KITTY k = {0};
    const char *sock = ctui_wm_zone_socket(c->screen, c->zone);
    if (strlen(sock) < sizeof k.path) {
      snprintf(k.path, sizeof k.path, "%s", sock);
      n += upgrade_kitty(&k, &self);
    }
  }
  ctui_logf(E_INF, "[CTUI_WM:SUPER] - told %d zone process(es) to re-exec\n",
            n);
}

int ctui_wm_super_binary_changed(const SUPER *sv) {
  struct stat running, installed;
  return stat("/proc/self/exe", &running) == 0 &&
         stat(sv->self_exe, &installed) == 0 &&
         (running.st_ino != installed.st_ino ||
          running.st_dev != installed.st_dev);
}

#define STRIP_REPAIR_GAP_MS 3000

void ctui_wm_super_strip_repair(SUPER *sv, const CTUI_WM_JSON *msg) {
  const char *on = ctui_wm_json_str(ctui_wm_json_get(msg, "listen_on"), "");
  if (strncmp(on, "unix:", 5) == 0) {
    on += 5;
  }
  CHILD *c = NULL;
  for (int i = 0; i < sv->child_count; i++) {
    CHILD *ci = &sv->children[i];
    if (ci->pid > 0 && ci->cfg && is_terminal(ci->cfg) &&
        strcmp(ctui_wm_zone_socket(ci->screen, ci->zone), on) == 0) {
      c = ci;
    }
  }
  long now = ctui_wm_super_now_ms();
  /* a strip that dies at start mustn't make this a loop */
  if (!c || (c->strip_repair_ms && now - c->strip_repair_ms <
                                       STRIP_REPAIR_GAP_MS)) {
    return;
  }
  c->strip_repair_ms = now;
  CTUI_WM_KITTY k = {0};
  snprintf(k.path, sizeof k.path, "%s", on);
  CTUI_WM_MUX mux;
  if (ctui_wm_mux_load(&mux, &k) != 0) {
    return;
  }
  /* the tab on screen only: the new strip moves itself to the top with a
   * layout action, which needs its tab shown; it then repairs the others
   * as they're switched to */
  CTUI_WM_MUX_TAB *t = ctui_wm_mux_active_tab(&mux);
  if (t && !t->strip && t->last && !mux.strip_argv) {
    ARGV a;
    argv_reset(&a);
    zone_cmd(sv, c, &a);
    mux.strip_argv = calloc((size_t)a.argc + 1, sizeof *mux.strip_argv);
    for (int i = 0; mux.strip_argv && i < a.argc; i++) {
      mux.strip_argv[i] = strdup(a.argv[i]);
    }
    int id = ctui_wm_mux_add_strip(&k, &mux, t->id, t->last);
    ctui_logf(id > 0 ? E_INF : E_WRN,
              "[CTUI_WM:SUPER] - %s/%s had no strip left: %s @ tick %d\n",
              c->screen, c->zone, id > 0 ? "added one" : "can't add one",
              ctui_tick_advance());
  }
  ctui_wm_mux_free(&mux);
}
