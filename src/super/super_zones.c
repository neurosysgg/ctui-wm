/* the zones: resolving them and their command lines -- each a `kitten
 * panel` of its own, or (shared zones) an os-panel in a hidden host kitty
 * we start per set of zone "kitty" options: one more window in a running
 * kitty is ~4 MB, a panel of its own ~80 -- and spawning in general.
 * Starting and stopping them is super_spawn.c's, reloading and re-exec
 * super_reload.c's. fork/exec are POSIX; not C11 */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "base/kittyconf.h"

#include "mux.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <time.h>

#define CTUI_WM_MAX_OUTPUTS 16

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
  CTUI_WM_SPAWN s = {.argv = argv,
                     .cwd = "~",
                     .out = CTUI_WM_SPAWN_INHERIT,
                     .err = CTUI_WM_SPAWN_INHERIT,
                     .flags = CTUI_WM_SPAWN_SESSION};
  CTUI_WM_PROC p;
  pid_t pid = ctui_wm_spawn(&s, &p) == 0 ? p.pid : -1;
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
 * the effective config when a kitty dies
 * (ctui_wm_super_kitty_leftovers()). So the helper is stopped unheard
 * (killed, not closed: its EOF would delete the live socket now), and
 * kitty does the same cleanup itself on a normal exit (SIGTERM included).
 * What the helper already had is known: the socket and the effective
 * config are all kitty registers at startup. */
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

const char *ctui_wm_super_atexit_watcher(char *out, size_t cap) {
  snprintf(out, cap, "%s/atexit.py", ctui_wm_runtime_dir());
  return out;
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
  char ax[CTUI_WM_SUPER_PATH_CAP];
  write_file(ctui_wm_super_atexit_watcher(ax, sizeof ax), "", ATEXIT_PY);
}

/* what kitty's `__atexit__` helper would have deleted after pid died
 * (ATEXIT_PY): its effective config, in kitty's cache_dir() */
void ctui_wm_super_kitty_leftovers(pid_t pid) {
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
void ctui_wm_super_remember_outputs(SUPER *sv, const CTUI_WM_OUTPUT *outs,
                                    int n) {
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

/* a terminal zone: kitty's, or ctui-term's (ctui-host keeps its link
 * without a surface while it's parked, notes/terminal.md "Parking") */
static int is_terminal(const CTUI_WM_ZONE *z) { return z->terminal; }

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
        ctui_wm_super_remember_outputs(sv, outputs, output_count);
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
      c->dial = cfg->dial.enabled;
      c->dial_on_exit = cfg->dial.on_exit_dial;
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

void ctui_wm_super_argv_reset(ARGV *a) {
  a->argc = 0;
  a->used = 0;
  a->overflow = 0;
  a->argv[0] = NULL;
}

/* an argument that doesn't fit marks the whole argv overflowed rather than
 * going missing: a dropped value after `-o` would shift every later pair */
void ctui_wm_super_arg(ARGV *a, const char *fmt, ...) {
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

int ctui_wm_super_argv_same(const ARGV *a, const ARGV *b) {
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
static void kitty_word(CTUI_BUF *b, const char *s) {
  if (!s[strcspn(s, " \t\n'\"\\")]) {
    ctui_buf_add(b, s, strlen(s));
    return;
  }
  ctui_buf_add(b, "'", 1);
  for (; *s; s++) {
    if (*s == '\'') {
      ctui_buf_add(b, "'\\''", 4);
    } else {
      ctui_buf_add(b, s, 1);
    }
  }
  ctui_buf_add(b, "'", 1);
}

/* the ctl words stay unquoted: they're meant to split ("layout halves") */
static void map_key(const SUPER *sv, const CHILD *c, ARGV *a, const char *key,
                    const char *ctl) {
  if (!*ctl) {
    return;
  }
  CTUI_BUF exe = {0}, to = {0};
  kitty_word(&exe, sv->self_exe);
  ctui_buf_add(&to, "--to=unix:", 10);
  kitty_word(&to, ctui_wm_zone_socket(c->screen, c->zone));
  ctui_wm_super_arg(a, "-o");
  ctui_wm_super_arg(a, "map=%s launch --type=background %s ctl %s %s", key,
                    exe.s, to.s, ctl);
  free(exe.s);
  free(to.s);
}

/* the kitty side of mux.h: splits only, no native tab bar (the strips are
 * the tab bar), the watcher, and the keybindings */
static void terminal_args(const SUPER *sv, const CHILD *c, ARGV *a) {
  ctui_wm_super_arg(a, "-o");
  ctui_wm_super_arg(a, "enabled_layouts=splits");
  ctui_wm_super_arg(a, "-o");
  ctui_wm_super_arg(a, "tab_bar_style=hidden");
  ctui_wm_super_arg(a, "-o");
  ctui_wm_super_arg(a, "watcher=%s", sv->watcher);
  const CTUI_JSON *keys = ctui_json_get(c->cfg->content, "keys");
  for (size_t i = 0; i < sizeof DEFAULT_KEYS / sizeof *DEFAULT_KEYS; i++) {
    if (!ctui_json_get(keys, DEFAULT_KEYS[i][0])) {
      map_key(sv, c, a, DEFAULT_KEYS[i][0], DEFAULT_KEYS[i][1]);
    }
  }
  for (int i = 0; keys && keys->type == CTUI_JSON_OBJECT && i < keys->count;
       i++) {
    map_key(sv, c, a, keys->keys[i], ctui_json_str(&keys->items[i], ""));
  }
}

/* a "renderer": "ctui" terminal: ctui-term beside our own binary, its
 * control socket where a kitty terminal's remote control would be (the
 * supervisor's move-pane goes there), its name for the focus it reports */
static void term_cmd(const SUPER *sv, const CHILD *c, ARGV *a) {
  char exe[sizeof sv->self_exe];
  snprintf(exe, sizeof exe, "%s", sv->self_exe);
  char *slash = strrchr(exe, '/');
  if (slash) {
    slash[1] = '\0';
  } else {
    exe[0] = '\0';
  }
  ctui_wm_super_arg(a, "%sctui-term", exe);
  if (sv->verbosity & E_INF) {
    ctui_wm_super_arg(a, "-v");
  }
  ctui_wm_super_arg(a, "--listen=%s", ctui_wm_zone_socket(c->screen, c->zone));
  ctui_wm_super_arg(a, "--zone=%s/%s", c->screen, c->zone);
  /* a "dial" object: blank tabs (and the first pane) open on ctui-dial,
   * beside our binary (notes/dial.md) */
  if (c->dial) {
    ctui_wm_super_arg(a, "--blank=%sctui-dial", exe);
    if (c->dial_on_exit) {
      ctui_wm_super_arg(a, "--on-exit=blank");
    }
  }
  /* the keys as kitty's maps (terminal_args()): the defaults the zone's
   * "keys" leaves alone, then those ("" unbinds: not passed); with a
   * dial, super+d brings it into an idle pane */
  const CTUI_JSON *keys = ctui_json_get(c->cfg->content, "keys");
  for (size_t i = 0; i < sizeof DEFAULT_KEYS / sizeof *DEFAULT_KEYS; i++) {
    if (!ctui_json_get(keys, DEFAULT_KEYS[i][0])) {
      ctui_wm_super_arg(a, "--key=%s %s", DEFAULT_KEYS[i][0],
                        DEFAULT_KEYS[i][1]);
    }
  }
  if (c->dial && !ctui_json_get(keys, "super+d")) {
    ctui_wm_super_arg(a, "--key=super+d dial");
  }
  for (int i = 0; keys && keys->type == CTUI_JSON_OBJECT && i < keys->count;
       i++) {
    const char *ctl = ctui_json_str(&keys->items[i], "");
    if (*ctl) {
      ctui_wm_super_arg(a, "--key=%s %s", keys->keys[i], ctl);
    }
  }
}

/* the zone's "kitty" option overrides, as `-o name=value` pairs */
void ctui_wm_super_kitty_opt(const char *key, const CTUI_JSON *v, char sep,
                             char *out, size_t cap) {
  if (v->type == CTUI_JSON_NUMBER) {
    snprintf(out, cap, "%s%c%g", key, sep, v->number);
  } else if (v->type == CTUI_JSON_BOOL) {
    snprintf(out, cap, "%s%c%s", key, sep, v->boolean ? "yes" : "no");
  } else {
    snprintf(out, cap, "%s%c%s", key, sep, ctui_json_str(v, ""));
  }
}

static void kitty_opts(const CTUI_WM_ZONE *z, ARGV *a) {
  for (int i = 0; z->kitty && i < z->kitty->count; i++) {
    char opt[1024];
    ctui_wm_super_kitty_opt(z->kitty->keys[i], &z->kitty->items[i], '=', opt,
                            sizeof opt);
    ctui_wm_super_arg(a, "-o");
    ctui_wm_super_arg(a, "%s", opt);
  }
}

int ctui_wm_super_kitty_check(const CTUI_WM_CONFIG *cfg, CTUI_BUF *report) {
  int n = 0, cap = 0;
  char **lines = NULL;
  const char **names = NULL; /* "screen/zone" per line */
  for (int s = 0; s < cfg->screen_count; s++) {
    const CTUI_WM_SCREEN *scr = &cfg->screens[s];
    for (int z = 0; z < scr->zone_count; z++) {
      const CTUI_JSON *k = scr->zones[z].kitty;
      for (int i = 0; k && i < k->count; i++) {
        if (n == cap) {
          cap = cap ? cap * 2 : 16;
          lines = realloc(lines, (size_t)cap * sizeof *lines);
          names = realloc(names, (size_t)cap * 2 * sizeof *names);
        }
        char line[1024];
        ctui_wm_super_kitty_opt(k->keys[i], &k->items[i], ' ', line,
                                sizeof line);
        lines[n] = strdup(line);
        names[2 * n] = scr->name;
        names[2 * n + 1] = scr->zones[z].name;
        n++;
      }
    }
  }
  int bad = 0;
  if (n > 0) {
    char **why = calloc((size_t)n, sizeof *why);
    if (ctui_wm_kitty_conf_check((const char *const *)lines, n, why) != 0) {
      bad = -1;
    }
    for (int i = 0; i < n; i++) {
      if (why[i]) {
        ctui_buf_printf(report, "%s/%s: kitty option \"%s\": %s\n",
                        names[2 * i], names[2 * i + 1], lines[i], why[i]);
        bad++;
      }
      free(why[i]);
      free(lines[i]);
    }
    free(why);
  }
  free(lines);
  free(names);
  return bad;
}

void ctui_wm_super_kitty_warn(SUPER *sv, const CTUI_WM_CONFIG *cfg) {
  CTUI_BUF report = {0};
  if (ctui_wm_super_kitty_check(cfg, &report) > 0) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - kitty refuses zone options (those zones "
              "show kitty's error window):\n%s",
              report.s);
    if (sv->notify_on) {
      CTUI_WM_NOTE_SPEC spec = {.app = "ctui-wm",
                                .icon = "dialog-warning",
                                .summary = "kitty refuses a zone option",
                                .body = report.s,
                                .replaces_id = sv->kitty_note,
                                .urgency = 1,
                                .timeout_ms = -1};
      sv->kitty_note =
          ctui_wm_notify_add(&sv->notify, &spec, ctui_wm_super_now_ms());
    }
  }
  free(report.s);
}

/* where c's surface goes, as `kitten panel` settings without the dashes
 * ("edge=none", ...) -- the same for a panel of its own and an os-panel */
void ctui_wm_super_panel_settings(const CHILD *c, ARGV *a) {
  const CTUI_WM_ZONE *z = c->cfg;
  ctui_wm_super_argv_reset(a);
  ctui_wm_super_arg(a, "output-name=%s", c->screen);
  ctui_wm_super_arg(a, "focus-policy=on-demand");
  ctui_wm_super_arg(a, "layer=%s", z->layer);

  static const char *edge_names[] = {"none", "top", "bottom", "left", "right"};
  ctui_wm_super_arg(a, "edge=%s", edge_names[z->edge]);
  switch (z->edge) {
  case CTUI_WM_EDGE_TOP:
  case CTUI_WM_EDGE_BOTTOM:
    ctui_wm_super_arg(a, "lines=%dpx", c->rect.h);
    break;
  case CTUI_WM_EDGE_LEFT:
  case CTUI_WM_EDGE_RIGHT:
    ctui_wm_super_arg(a, "columns=%dpx", c->rect.w);
    break;
  case CTUI_WM_EDGE_NONE:
    /* kitty anchors a background-layer panel to every edge whatever
     * edge says, so columns/lines alone don't hold its size: pin all four
     * margins too */
    ctui_wm_super_arg(a, "margin-left=%d", c->rect.x);
    ctui_wm_super_arg(a, "margin-top=%d", c->rect.y);
    ctui_wm_super_arg(a, "margin-right=%d", c->out_w - c->rect.x - c->rect.w);
    ctui_wm_super_arg(a, "margin-bottom=%d", c->out_h - c->rect.y - c->rect.h);
    ctui_wm_super_arg(a, "columns=%dpx", c->rect.w);
    ctui_wm_super_arg(a, "lines=%dpx", c->rect.h);
    break;
  }
  /* edge panels reserve their size by default; a non-reserving one has
   * to say so explicitly */
  if (z->edge != CTUI_WM_EDGE_NONE && !z->reserve) {
    ctui_wm_super_arg(a, "override-exclusive-zone=yes");
    ctui_wm_super_arg(a, "exclusive-zone=0");
  }
}

/* what runs in c's window: `ctui-wm zone ... <screen>/<zone>` */
void ctui_wm_super_zone_cmd(const SUPER *sv, const CHILD *c, ARGV *a) {
  ctui_wm_super_arg(a, "%s", sv->self_exe);
  ctui_wm_super_arg(a, "zone");
  ctui_wm_super_arg(a, "--config=%s", sv->config_path);
  if (sv->verbosity & E_INF) {
    ctui_wm_super_arg(a, "-v");
  }
  /* its surface to the pixel: what a bar in the look covers (zone.h) */
  ctui_wm_super_arg(a, "--box=%dx%d@%g", c->rect.w, c->rect.h, c->out_scale);
  ctui_wm_super_arg(a, "%s/%s", c->screen, c->zone);
}

void ctui_wm_super_box_write(const CHILD *c) {
  char tmp[4096 + 272];
  const char *path = ctui_wm_zone_box_path(c->screen, c->zone);
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  FILE *f = fopen(tmp, "w");
  int ok =
      f && fprintf(f, "%dx%d@%g\n", c->rect.w, c->rect.h, c->out_scale) > 0;
  ok = f && fclose(f) == 0 && ok;
  if (!ok || rename(tmp, path) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - %s/%s: can't write %s\n", c->screen,
              c->zone, path);
    unlink(tmp);
  }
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
  ctui_wm_super_panel_settings(c, &set);
  ctui_wm_super_argv_reset(a);
  char ns[CTUI_WM_ZONE_NAMESPACE_CAP];
  if (c->host >= 0 && c->host < sv->host_count && sv->hosts[c->host].ctui) {
    /* the zone itself, its link on fd 3 (super_spawn.c) */
    if (z->terminal) {
      term_cmd(sv, c, a);
    } else {
      ctui_wm_super_zone_cmd(sv, c, a);
    }
    ctui_wm_super_arg(a, "--link=3");
    a->overflow |= set.overflow;
    return;
  }
  if (z->shared) {
    ctui_wm_super_arg(a, "launch");
    ctui_wm_super_arg(a, "--type=os-panel");
    ctui_wm_super_arg(a, "--os-window-class=%s",
                      ctui_wm_zone_namespace(c->screen, z, ns));
    ctui_wm_super_arg(a, "--var=" CTUI_WM_ZONE_VAR "=%s/%s", c->screen,
                      c->zone);
    for (int i = 0; i < set.argc; i++) {
      ctui_wm_super_arg(a, "--os-panel");
      ctui_wm_super_arg(a, "%s", set.argv[i]);
    }
    ctui_wm_super_zone_cmd(sv, c, a);
    a->overflow |= set.overflow;
    return;
  }

  ctui_wm_super_arg(a, "kitten");
  ctui_wm_super_arg(a, "panel");
  ctui_wm_super_arg(a, "--app-id=%s", ctui_wm_zone_namespace(c->screen, z, ns));
  for (int i = 0; i < set.argc; i++) {
    if (strcmp(set.argv[i], "override-exclusive-zone=yes") == 0) {
      ctui_wm_super_arg(a, "--override-exclusive-zone");
    } else {
      ctui_wm_super_arg(a, "--%s", set.argv[i]);
    }
  }
  ctui_wm_super_arg(a, "--listen-on=unix:%s",
                    ctui_wm_zone_socket(c->screen, c->zone));
  ctui_wm_super_arg(a, "-o");
  ctui_wm_super_arg(a, "allow_remote_control=socket-only");
  /* kitty's config hot-reload is a ~16 MB helper process per panel; zones
   * get restarted by the supervisor instead */
  ctui_wm_super_arg(a, "-o");
  ctui_wm_super_arg(a, "auto_reload_config=-1");
  ctui_wm_super_arg(a, "-o");
  char ax[CTUI_WM_SUPER_PATH_CAP];
  ctui_wm_super_arg(a, "watcher=%s",
                    ctui_wm_super_atexit_watcher(ax, sizeof ax));
  if (strcmp(ctui_json_str(ctui_json_get(z->content, "widget"), ""),
             "terminal") == 0) {
    terminal_args(sv, c, a);
  }
  kitty_opts(z, a);
  ctui_wm_super_zone_cmd(sv, c, a);
  a->overflow |= set.overflow;
}

/* a hidden panel (it only exists to host the zones' os-panels) whose own
 * window just sleeps */
/* ctui-host beside our own binary */
static void ctui_host_argv(const SUPER *sv, const HOST *h, ARGV *a) {
  char exe[sizeof sv->self_exe];
  snprintf(exe, sizeof exe, "%s", sv->self_exe);
  char *slash = strrchr(exe, '/');
  if (slash) {
    slash[1] = '\0';
  } else {
    exe[0] = '\0';
  }
  ctui_wm_super_arg(a, "%sctui-host", exe);
  ctui_wm_super_arg(a, "--socket=%s", h->sock);
  if (sv->verbosity & E_INF) {
    ctui_wm_super_arg(a, "-v");
  }
}

void ctui_wm_super_build_host_argv(const SUPER *sv, const HOST *h, ARGV *a) {
  ctui_wm_super_argv_reset(a);
  if (h->ctui) {
    ctui_host_argv(sv, h, a);
    return;
  }
  ctui_wm_super_arg(a, "kitten");
  ctui_wm_super_arg(a, "panel");
  ctui_wm_super_arg(a, "--start-as-hidden");
  ctui_wm_super_arg(a, "--app-id=ctui-wm-host");
  ctui_wm_super_arg(a, "--layer=background");
  ctui_wm_super_arg(a, "--edge=none");
  ctui_wm_super_arg(a, "--columns=1");
  ctui_wm_super_arg(a, "--lines=1");
  ctui_wm_super_arg(a, "--listen-on=unix:%s", h->sock);
  ctui_wm_super_arg(a, "-o");
  ctui_wm_super_arg(a, "allow_remote_control=socket-only");
  ctui_wm_super_arg(a, "-o");
  ctui_wm_super_arg(a, "auto_reload_config=-1");
  ctui_wm_super_arg(a, "-o");
  char ax[CTUI_WM_SUPER_PATH_CAP];
  ctui_wm_super_arg(a, "watcher=%s",
                    ctui_wm_super_atexit_watcher(ax, sizeof ax));
  /* the cell grid from the window's top-left pixel, not centered in it:
   * the screenshot popup lays its capture over the screen pixel for pixel
   * from there (a zone's "kitty" options, after this, still win) */
  ctui_wm_super_arg(a, "-o");
  ctui_wm_super_arg(a, "placement_strategy=top-left");
  /* and it turns its window's background see-through, so what the grid
   * leaves at the right and bottom edges shows the screen, not a bar */
  ctui_wm_super_arg(a, "-o");
  ctui_wm_super_arg(a, "dynamic_background_opacity=yes");
  for (int i = 0; i < h->opts.argc; i++) {
    ctui_wm_super_arg(a, "%s", h->opts.argv[i]);
  }
  ctui_wm_super_arg(a, "sleep");
  ctui_wm_super_arg(a, "infinity");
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
  /* the "renderer": "ctui" zones: one ctui-host for them all */
  int ctui = -1;
  for (int i = 0; i < n; i++) {
    CHILD *c = &children[i];
    if (!c->cfg->ctui) {
      continue;
    }
    if (ctui < 0) {
      ctui = count++;
      ctui_wm_super_argv_reset(&hosts[ctui].opts);
      ctui_wm_super_arg(&hosts[ctui].opts, "ctui");
      hosts[ctui].ctui = 1;
    }
    c->host = ctui;
  }
  for (int i = 0; i < n; i++) {
    CHILD *c = &children[i];
    if (!c->cfg->shared || c->cfg->ctui) {
      continue;
    }
    /* a zone's options apply to its whole kitty: it joins the first one
     * none of whose options it sets to something else, adding its own */
    ARGV opts;
    ctui_wm_super_argv_reset(&opts);
    kitty_opts(c->cfg, &opts);
    for (c->host = 0; c->host < count; c->host++) {
      const ARGV *h = &hosts[c->host].opts;
      int fits = !hosts[c->host].ctui;
      for (int k = 1; fits && k < opts.argc; k += 2) {
        int at = opt_find(h, opts.argv[k]);
        fits = at < 0 || strcmp(h->argv[at], opts.argv[k]) == 0;
      }
      if (fits) {
        break;
      }
    }
    if (c->host == count) {
      ctui_wm_super_argv_reset(&hosts[count++].opts);
    }
    ARGV *h = &hosts[c->host].opts;
    h->overflow |= opts.overflow;
    for (int k = 1; k < opts.argc; k += 2) {
      if (opt_find(h, opts.argv[k]) < 0) {
        ctui_wm_super_arg(h, "-o");
        ctui_wm_super_arg(h, "%s", opts.argv[k]);
      }
    }
  }
  for (int i = 0; i < count; i++) {
    if (hosts[i].ctui) {
      snprintf(hosts[i].sock, sizeof hosts[i].sock, "%s/ctui-host.sock",
               sv->runtime_dir);
    } else {
      host_socket(sv, &hosts[i].opts, hosts[i].sock, sizeof hosts[i].sock);
    }
  }
  *out = hosts;
  return count;
}

#define STRIP_REPAIR_GAP_MS 3000

void ctui_wm_super_strip_repair(SUPER *sv, const CTUI_JSON *msg) {
  const char *on = ctui_json_str(ctui_json_get(msg, "listen_on"), "");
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
  if (!c ||
      (c->strip_repair_ms && now - c->strip_repair_ms < STRIP_REPAIR_GAP_MS)) {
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
    ctui_wm_super_argv_reset(&a);
    ctui_wm_super_zone_cmd(sv, c, &a);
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
