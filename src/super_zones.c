/* the zones: resolving, spawning, restarting and reloading the kitten panels
 * (fork/exec/kill/readlink are POSIX + Linux, not C11) */
#define _GNU_SOURCE

#include "super_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>

#define CTUI_WM_MAX_OUTPUTS 16
/* a zone that dies within this long of starting counts as a crash */
#define CTUI_WM_CRASH_WINDOW_MS 5000
/* this many crashes in a row and the zone is left down */
#define CTUI_WM_MAX_CRASHES 5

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
 * catches up when its tab becomes active (a tab bar change). */
static const char WATCHER_PY[] =
    "# written by ctui-wm at startup -- edits are overwritten\n"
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

void ctui_wm_super_write_watcher(const SUPER *sv) {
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

void ctui_wm_super_build_argv(const SUPER *sv, const CHILD *c, ARGV *a) {
  const CTUI_WM_ZONE *z = c->cfg;
  a->argc = 0;
  a->used = 0;
  arg(a, "kitten");
  arg(a, "panel");
  arg(a, "--output-name=%s", c->screen);
  arg(a, "--app-id=%s", ctui_wm_zone_namespace(c->screen, z));
  arg(a, "--focus-policy=on-demand");
  arg(a, "--layer=%s", z->layer);

  static const char *edge_names[] = {"none", "top", "bottom", "left", "right"};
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

void ctui_wm_super_spawn(SUPER *sv, CHILD *c) {
  ARGV a;
  ctui_wm_super_build_argv(sv, c, &a);

  char logdir[4096 + 160];
  snprintf(logdir, sizeof logdir, "%s/%s.%s", sv->state_dir, c->screen,
           c->zone);
  unlink(ctui_wm_zone_socket(c->screen, c->zone));
  ctui_wm_super_mkdir_p(logdir);

  pid_t pid = fork();
  if (pid < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - fork failed for %s/%s: %s\n", c->screen,
              c->zone, strerror(errno));
    c->respawn_at_ms = ctui_wm_super_now_ms() + 1000;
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
  c->started_ms = ctui_wm_super_now_ms();
  c->respawn_at_ms = 0;
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - spawned %s/%s as pid %d (%dx%d @ %d,%d, layer "
            "%s)\n",
            c->screen, c->zone, (int)pid, c->rect.w, c->rect.h, c->rect.x,
            c->rect.y, c->cfg->layer);
}

void ctui_wm_super_reap(SUPER *sv) {
  int status;
  pid_t pid;
  while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
    for (int i = 0; i < sv->child_count; i++) {
      CHILD *c = &sv->children[i];
      if (c->pid != pid) {
        continue;
      }
      c->pid = 0;
      long lived = ctui_wm_super_now_ms() - c->started_ms;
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
      c->respawn_at_ms = ctui_wm_super_now_ms() + delay;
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
  long deadline = ctui_wm_super_now_ms() + 3000;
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
    if (ctui_wm_super_now_ms() > deadline) {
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

void ctui_wm_super_stop_all(SUPER *sv) {
  stop_children(sv->children, sv->child_count);
  free(sv->children);
  sv->children = NULL;
  sv->child_count = 0;
}

int ctui_wm_super_start_all(SUPER *sv) {
  sv->child_count = ctui_wm_super_plan_children(sv, sv->cfg, &sv->children);
  for (int i = 0; i < sv->child_count; i++) {
    ctui_wm_super_spawn(sv, &sv->children[i]);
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
  ctui_wm_super_build_argv(sv, a, &aa);
  ctui_wm_super_build_argv(sv, b, &ab);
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

void ctui_wm_super_reload(SUPER *sv) {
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
  int n = ctui_wm_super_plan_children(sv, cfg, &next);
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
  ctui_wm_super_stop_all(sv);
  ctui_wm_config_free(sv->cfg);
  sv->cfg = cfg;
  sv->children = next;
  sv->child_count = n;
  for (int i = 0; i < n; i++) {
    if (!next[i].pid) {
      ctui_wm_super_spawn(sv, &next[i]);
    }
  }
}

const CHILD *ctui_wm_super_find_child(const SUPER *sv, const char *screen,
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
