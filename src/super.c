/* signalfd/fork/exec/kill are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "super.h"

#include "ctui.h"
#include "outputs.h"

#include <errno.h>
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
#define CTUI_WM_MAX_ARGS 64
/* a zone that dies within this long of starting counts as a crash */
#define CTUI_WM_CRASH_WINDOW_MS 5000
/* this many crashes in a row and the zone is left down */
#define CTUI_WM_MAX_CRASHES 5

typedef struct {
  char screen[64];
  char zone[64];
  CTUI_WM_RECT rect;
  const CTUI_WM_ZONE *cfg;
  pid_t pid;          /* 0 = not running */
  long started_ms;
  long respawn_at_ms; /* 0 = no respawn scheduled */
  int crashes;
} CHILD;

typedef struct {
  const char *config_path;
  int verbosity;
  CTUI_WM_CONFIG *cfg;
  CHILD *children;
  int child_count;
  char self_exe[4096];
  char runtime_dir[4096];
  char state_dir[4096];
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
  ssize_t n = readlink("/proc/self/exe", sv->self_exe,
                       sizeof sv->self_exe - 1);
  sv->self_exe[n > 0 ? n : 0] = '\0';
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
    if (!w || !h) {
      if (output_count == -2) {
        output_count = ctui_wm_outputs_query(outputs, CTUI_WM_MAX_OUTPUTS);
      }
      for (int o = 0; o < output_count; o++) {
        if (strcmp(outputs[o].name, scr->name) == 0) {
          w = outputs[o].width;
          h = outputs[o].height;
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

static void build_argv(const SUPER *sv, const CHILD *c, ARGV *a) {
  const CTUI_WM_ZONE *z = c->cfg;
  a->argc = 0;
  a->used = 0;
  arg(a, "kitten");
  arg(a, "panel");
  arg(a, "--output-name=%s", c->screen);
  arg(a, "--app-id=ctui-wm.%s.%s", c->screen, c->zone);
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
    arg(a, "--margin-left=%d", c->rect.x);
    arg(a, "--margin-top=%d", c->rect.y);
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

  arg(a, "--listen-on=unix:%s/%s.%s.sock", sv->runtime_dir, c->screen,
      c->zone);
  arg(a, "-o");
  arg(a, "allow_remote_control=socket-only");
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

  char sock[4096 + 160], logdir[4096 + 160];
  snprintf(sock, sizeof sock, "%s/%s.%s.sock", sv->runtime_dir, c->screen,
           c->zone);
  snprintf(logdir, sizeof logdir, "%s/%s.%s", sv->state_dir, c->screen,
           c->zone);
  unlink(sock);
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

static void stop_all(SUPER *sv) {
  for (int i = 0; i < sv->child_count; i++) {
    if (sv->children[i].pid > 0) {
      kill(sv->children[i].pid, SIGTERM);
    }
  }
  long deadline = now_ms() + 3000;
  for (;;) {
    int alive = 0;
    for (int i = 0; i < sv->child_count; i++) {
      CHILD *c = &sv->children[i];
      if (c->pid > 0 && waitpid(c->pid, NULL, WNOHANG) == c->pid) {
        c->pid = 0;
      }
      alive += c->pid > 0;
    }
    if (!alive) {
      break;
    }
    if (now_ms() > deadline) {
      for (int i = 0; i < sv->child_count; i++) {
        if (sv->children[i].pid > 0) {
          kill(sv->children[i].pid, SIGKILL);
          waitpid(sv->children[i].pid, NULL, 0);
          sv->children[i].pid = 0;
        }
      }
      break;
    }
    nanosleep(&(struct timespec){.tv_nsec = 50 * 1000 * 1000}, NULL);
  }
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
  ctui_log(E_INF, "[CTUI_WM:SUPER] - reloading config\n");
  stop_all(sv);
  ctui_wm_config_free(sv->cfg);
  sv->cfg = cfg;
  start_all(sv);
}

int ctui_wm_super_run(const char *config_path, int verbosity) {
  SUPER sv = {.config_path = config_path, .verbosity = verbosity};
  init_dirs(&sv);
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
    struct pollfd pfd = {.fd = sfd, .events = POLLIN};
    if (poll(&pfd, 1, (int)timeout) > 0) {
      struct signalfd_siginfo si;
      while (read(sfd, &si, sizeof si) == sizeof si) {
        if (si.ssi_signo == SIGCHLD) {
          reap(&sv);
        } else if (si.ssi_signo == SIGHUP) {
          reload(&sv);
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
    now = now_ms();
    for (int i = 0; running && i < sv.child_count; i++) {
      CHILD *c = &sv.children[i];
      if (!c->pid && c->respawn_at_ms && now >= c->respawn_at_ms) {
        spawn(&sv, c);
      }
    }
  }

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
    printf("\n%s/%s: %dx%d @ %d,%d, layer %s%s\n", c->screen, c->zone,
           c->rect.w, c->rect.h, c->rect.x, c->rect.y, c->cfg->layer,
           c->cfg->reserve ? ", reserves space" : "");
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
