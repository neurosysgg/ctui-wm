/* the zones' processes: spawning a zone or its host kitty, noticing it
 * exit and respawning it with backoff, stopping and starting them all.
 * fork/exec/kill are POSIX, pidfds Linux; not C11 */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "base/hostmsg.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>

/* a zone that dies within this long of starting counts as a crash */
#define CTUI_WM_CRASH_WINDOW_MS 5000
/* this many crashes in a row and the zone is left down */
#define CTUI_WM_MAX_CRASHES 5

/* Go settings for a kitty's `kitten __atexit__` helper (every kitty has
 * one, ~20 MB): a smaller heap and one P save ~4 MB and 9 threads each.
 * Its shells get them removed again (kitty's `env NAME`), and a user's
 * own setting is left alone. Added at spawn, not by build_argv, so a
 * zone's signature (child_sig) stays what an older binary handed over.
 * Name, value, and both as the child's environment takes them. */
static const char *const GO_ENV[][3] = {{"GOGC", "20", "GOGC=20"},
                                        {"GOMAXPROCS", "1", "GOMAXPROCS=1"}};
#define GO_ENV_N (int)(sizeof GO_ENV / sizeof *GO_ENV)

/* a kitten panel's argv with the -o pairs removing GO_ENV from its
 * children right after `kitten panel` */
static void go_env_argv(const ARGV *args, const char **out, char opts[][32]) {
  int count = 0;
  int slot = 0;

  out[count++] = args->argv[0];
  out[count++] = args->argv[1];

  for (int i = 0; i < GO_ENV_N; i++) {
    if (!getenv(GO_ENV[i][0])) {
      snprintf(opts[slot], 32, "env=%s", GO_ENV[i][0]);
      out[count++] = "-o";
      out[count++] = opts[slot++];
    }
  }

  for (int i = 2; i < args->argc; i++) {
    out[count++] = args->argv[i];
  }

  out[count] = NULL;
}

/* a in dir: its own session, stdio ours, GO_ENV for kitty. -1 on
 * failure */
static pid_t spawn_in(const char *dir, ARGV *args) {
  const char *argv[CTUI_WM_MAX_ARGS + 2 * GO_ENV_N + 1];
  char opts[GO_ENV_N][32];
  const char *env[GO_ENV_N + 1];
  int kitty = args->argc >= 2 && strcmp(args->argv[0], "kitten") == 0 &&
              strcmp(args->argv[1], "panel") == 0;
  int count = 0;

  if (kitty) {
    go_env_argv(args, argv, opts);
    for (int i = 0; i < GO_ENV_N; i++) {
      if (!getenv(GO_ENV[i][0])) {
        env[count++] = GO_ENV[i][2];
      }
    }
  }

  env[count] = NULL;
  CTUI_WM_SPAWN spawn = {.argv = kitty ? argv : (const char *const *)args->argv,
                         .cwd = dir,
                         .env = env,
                         .in = CTUI_WM_SPAWN_INHERIT,
                         .out = CTUI_WM_SPAWN_INHERIT,
                         .err = CTUI_WM_SPAWN_INHERIT,
                         .flags = CTUI_WM_SPAWN_SESSION};
  CTUI_WM_PROC proc;

  return ctui_wm_spawn(&spawn, &proc) == 0 ? proc.pid : -1;
}

/* after something of ours exited (what: its name for the log): respawn it
 * with backoff -- 0.2s after a long run; 0.5s, 1s, 2s ... after dying
 * young -- or leave it down after CTUI_WM_MAX_CRASHES quick deaths */
void ctui_wm_super_backoff(const char *what, long started_ms, int *crashes,
                           long *respawn_at_ms) {
  long now = ctui_wm_super_now_ms();
  long lived = now - started_ms;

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

void ctui_wm_super_host_spawn(SUPER *super, HOST *host) {
  ARGV args;
  ctui_wm_super_build_host_argv(super, host, &args);

  if (args.overflow) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - the kitty at %s: too many or too long "
              "\"kitty\" options; leaving it (and its zones) down\n",
              host->sock);
    host->respawn_at_ms = 0;
    return;
  }

  unlink(host->sock);
  /* ctui-host logs to a ctui.log of its own, not the supervisor's */
  char dir[sizeof super->state_dir + 16];

  snprintf(dir, sizeof dir, "%s%s", super->state_dir,
           host->ctui ? "/ctui-host" : "");
  ctui_wm_super_mkdir_p(dir);
  pid_t pid = spawn_in(dir, &args);

  if (pid < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - fork failed for the kitty at %s: %s\n",
              host->sock, strerror(errno));
    host->respawn_at_ms = ctui_wm_super_now_ms() + 1000;
    return;
  }

  host->pid = pid;
  host->ready = 0;
  host->started_ms = ctui_wm_super_now_ms();
  host->respawn_at_ms = 0;
  ctui_logf(E_INF, "[CTUI_WM:SUPER] - spawned %s at %s as pid %d\n",
            host->ctui ? "ctui-host" : "the shared kitty", host->sock,
            (int)pid);
}

/* a connection to `host`'s socket that never waits: a host that doesn't
 * accept (stuck, its backlog full) fails it at once with EAGAIN, where a
 * blocking connect() would hang the main loop until the watchdog kills
 * the service (session 334: a ctui-host blocked on a hidden surface). The
 * fd (non-blocking, so a send can't wait either), or -1 */
static int host_connect(const HOST *host) {
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  if (strlen(host->sock) >= sizeof addr.sun_path) {
    return -1;
  }

  memcpy(addr.sun_path, host->sock, strlen(host->sock) + 1);
  int fd = socket(AF_UNIX,
                  (host->ctui ? SOCK_SEQPACKET : SOCK_STREAM) | SOCK_CLOEXEC |
                      SOCK_NONBLOCK,
                  0);

  if (fd >= 0 && connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
    close(fd);
    fd = -1;
  }

  return fd;
}

/* whether `host`'s socket takes connections yet (it does a moment after
 * start) */
static int host_ready(HOST *host) {
  if (host->ready) {
    return 1;
  }

  int fd = host_connect(host);
  host->ready = fd >= 0;

  if (fd >= 0) {
    close(fd);
  }

  return host->ready;
}

/* the pid of the process in window id of `kitty`'s kitty, -1 if not found */
static pid_t window_pid(const CTUI_WM_KITTY *kitty, int id) {
  CTUI_JSON *listing = ctui_wm_kitty_ls(kitty);
  pid_t pid = -1;

  for (int out_at = 0; listing && out_at < listing->count; out_at++) {
    const CTUI_JSON *tabs = ctui_json_get(&listing->items[out_at], "tabs");
    for (int tab_at = 0; tabs && tab_at < tabs->count; tab_at++) {
      const CTUI_JSON *wins = ctui_json_get(&tabs->items[tab_at], "windows");
      for (int w = 0; wins && w < wins->count; w++) {
        const CTUI_JSON *win = &wins->items[w];
        if (ctui_json_int(ctui_json_get(win, "id"), 0) == id) {
          pid = (pid_t)ctui_json_int(ctui_json_get(win, "pid"), -1);
        }
      }
    }
  }

  ctui_json_free(listing);
  return pid;
}

int ctui_wm_super_host_send(const HOST *host, const char *msg, size_t len,
                            int fd) {
  int host_sock = host_connect(host);
  int rc = host_sock >= 0 ? ctui_wm_hostmsg_send(host_sock, msg, len, fd) : -1;

  if (rc != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - %s didn't take a message: %s\n",
              host->sock, strerror(errno));
  }

  if (host_sock >= 0) {
    close(host_sock);
  }

  return rc;
}

/* what a ctui zone's process mustn't take for its own: the kitty the
 * supervisor may have been started from */
static const char *const KITTY_UNSET[] = {
    "KITTY_LISTEN_ON",  "KITTY_WINDOW_ID",        "KITTY_PID",
    "KITTY_PUBLIC_KEY", "KITTY_INSTALLATION_DIR", NULL};

/* a "renderer": "ctui" zone: its surface asked of ctui-host with one end
 * of a socketpair, the zone process ours with the other as its fd 3,
 * watched by pidfd like a shared kitty's (so a re-exec hands it over the
 * same way) */
int ctui_wm_super_ctui_zone_msg(const SUPER *super, const CHILD *child,
                                const char *op, char *msg, size_t cap) {
  (void)super;
  ARGV set;
  ctui_wm_super_panel_settings(child, &set);

  char ns[CTUI_WM_ZONE_NAMESPACE_CAP];
  ctui_wm_super_arg(&set, "namespace=%s",
                    ctui_wm_zone_namespace(child->screen, child->cfg, ns));

  if (child->cfg->padding) {
    /* the host pads as kitty would: pt at 96 dpi a logical px (the zone
     * pads its own kitty window otherwise) */
    int px[4];
    for (int i = 0; i < 4; i++) {
      px[i] = (int)lround(child->cfg->pad[i] * 96.0 / 72.0);
    }

    ctui_wm_super_arg(&set, "padding=%d,%d,%d,%d", px[0], px[1], px[2], px[3]);
  }

  char name[CTUI_WM_HOSTMSG_NAME];
  snprintf(name, sizeof name, "%s/%s", child->screen, child->zone);
  int len = ctui_wm_hostmsg_build(msg, cap, op, name,
                                  (const char *const *)set.argv, set.argc);

  return set.overflow ? -1 : len;
}

static void ctui_zone_spawn(SUPER *super, CHILD *child, const char *logdir) {
  HOST *host = &super->hosts[child->host];
  ARGV args;
  ctui_wm_super_build_argv(super, child, &args);

  char name[CTUI_WM_HOSTMSG_NAME];
  char msg[CTUI_WM_HOSTMSG_MAX];
  snprintf(name, sizeof name, "%s/%s", child->screen, child->zone);
  int len =
      ctui_wm_super_ctui_zone_msg(super, child, "surface", msg, sizeof msg);

  if (args.overflow || len < 0) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - %s: its settings don't fit; leaving it "
              "down\n",
              name);
    child->respawn_at_ms = 0;
    return;
  }

  long now = ctui_wm_super_now_ms();
  child->started_ms = now;
  int pair[2];

  if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0) {
    ctui_wm_super_backoff(name, now, &child->crashes, &child->respawn_at_ms);
    return;
  }

  int sent = ctui_wm_super_host_send(host, msg, (size_t)len, pair[0]);
  close(pair[0]);
  CTUI_WM_PROC proc = {.pid = -1, .pidfd = -1};
  int ok = sent == 0;

  if (ok) {
    CTUI_WM_SPAWN spawn = {.argv = (const char *const *)args.argv,
                           .cwd = logdir,
                           .env = KITTY_UNSET,
                           .in = CTUI_WM_SPAWN_NULL,
                           .out = CTUI_WM_SPAWN_NULL,
                           .err = CTUI_WM_SPAWN_INHERIT,
                           .pass_fd = pair[1],
                           .flags =
                               CTUI_WM_SPAWN_SESSION | CTUI_WM_SPAWN_PIDFD};
    ok = ctui_wm_spawn(&spawn, &proc) == 0 && proc.pidfd >= 0;
  }

  close(pair[1]);
  if (!ok) {
    /* the host's end closes with ours: its surface goes too */
    char what[320];
    snprintf(what, sizeof what, "%s (%s)", name,
             sent ? "ctui-host didn't take it" : "the zone didn't start");

    if (proc.pid > 0) {
      kill(proc.pid, SIGKILL);
    }

    ctui_wm_super_backoff(what, now, &child->crashes, &child->respawn_at_ms);
    return;
  }

  child->pid = proc.pid;
  child->pidfd = proc.pidfd;
  child->respawn_at_ms = 0;
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - started %s on ctui-host as pid %d (%dx%d @ "
            "%d,%d, layer %s)\n",
            name, (int)proc.pid, child->rect.w, child->rect.h, child->rect.x,
            child->rect.y, child->cfg->layer);
}

int ctui_wm_super_host_popup(const SUPER *super, const CHILD *at,
                             const char *const *args, const char *cwd,
                             const char *window_class,
                             const char *const *panel) {
  if (at->host < 0 || !super->hosts[at->host].ctui) {
    return 0;
  }

  const HOST *host = &super->hosts[at->host];
  /* a name of its own: a popup coming while the last one goes mustn't
   * close it ("surface" replaces a surface of the same name) */
  static unsigned seq;
  char name[CTUI_WM_HOSTMSG_NAME];
  char msg[CTUI_WM_HOSTMSG_MAX];
  const char *what = args[1] ? args[1] : "popup";
  snprintf(name, sizeof name, "%s/~%s.%u", at->screen, what + strspn(what, "-"),
           ++seq);
  const char *set[24];
  int count = 0;
  char ns[80];

  snprintf(ns, sizeof ns, "namespace=%s",
           window_class ? window_class : "popup");
  set[count++] = ns;

  for (int i = 0; panel && panel[i] && count < 23; i++) {
    set[count++] = panel[i];
  }

  /* a chooser's: its flags, a --filter each, where it starts */
  const char *argv[48];
  int arg_at = 0;

  for (int i = 0; args[i]; i++) {
    if (arg_at + 2 >= (int)(sizeof argv / sizeof *argv)) {
      ctui_logf(E_ERR, "[CTUI_WM:SUPER] - %s: too many arguments\n", what);
      return 0;
    }

    argv[arg_at++] = args[i];
    /* after the subcommand, before what a "--" would end */
    if (i == 1) {
      argv[arg_at++] = "--link=3";
    }
  }

  if (arg_at < 2) {
    return 0; /* no subcommand to put it after */
  }

  argv[arg_at] = NULL;
  int len = ctui_wm_hostmsg_build(msg, sizeof msg, "surface", name, set, count);
  int pair[2];

  if (len < 0 ||
      socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0) {
    return 0;
  }

  int ok = ctui_wm_super_host_send(host, msg, (size_t)len, pair[0]) == 0;
  close(pair[0]);
  CTUI_WM_PROC proc = {.pid = -1, .pidfd = -1};

  if (ok) {
    /* our child, reaped with the rest (ctui_wm_super_reap()); its
     * surface goes with its link */
    CTUI_WM_SPAWN spawn = {.argv = argv,
                           .cwd = cwd,
                           .env = KITTY_UNSET,
                           .in = CTUI_WM_SPAWN_NULL,
                           .out = CTUI_WM_SPAWN_NULL,
                           .err = CTUI_WM_SPAWN_INHERIT,
                           .pass_fd = pair[1],
                           .flags = CTUI_WM_SPAWN_SESSION};
    ok = ctui_wm_spawn(&spawn, &proc) == 0;
  }

  close(pair[1]);
  ctui_logf(ok ? E_INF : E_WRN,
            "[CTUI_WM:SUPER] - %s on ctui-host as %s: %s (pid %d) @ tick %d\n",
            argv[1] ? argv[1] : "popup", name, ok ? "ok" : "failed",
            (int)proc.pid, ctui_tick_advance());
  return ok;
}

/* a shared zone: an os-panel in its host, once the host is up. The zone
 * process is kitty's child, not ours, so its exit comes from a pidfd */
static void shared_spawn(SUPER *super, CHILD *child, const char *logdir) {
  HOST *host = &super->hosts[child->host];
  long now = ctui_wm_super_now_ms();

  if (host->pid <= 0) {
    /* follows its host back up (or stays down with it) */
    child->respawn_at_ms = host->respawn_at_ms ? host->respawn_at_ms + 50 : 0;
    return;
  }

  if (!host_ready(host)) {
    child->respawn_at_ms = now + (now - host->started_ms < 5000 ? 50 : 1000);
    return;
  }

  if (host->ctui) {
    ctui_zone_spawn(super, child, logdir);
    return;
  }

  ARGV set;
  ARGV cmd;

  ctui_wm_super_panel_settings(child, &set);
  ctui_wm_super_argv_reset(&cmd);
  ctui_wm_super_zone_cmd(super, child, &cmd);

  if (set.overflow || cmd.overflow) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - %s/%s: its kitty arguments don't fit; "
              "leaving it down\n",
              child->screen, child->zone);
    child->respawn_at_ms = 0;
    return;
  }

  char var[160];
  snprintf(var, sizeof var, CTUI_WM_ZONE_VAR "=%s/%s", child->screen,
           child->zone);
  CTUI_WM_KITTY kitty = {0};
  /* fits: host_ready() checked its length */
  snprintf(kitty.path, sizeof kitty.path, "%s",
           ctui_wm_super_child_socket(super, child));
  char ns[CTUI_WM_ZONE_NAMESPACE_CAP];
  CTUI_WM_LAUNCH spec = {
      .type = "os-panel",
      .cwd = logdir,
      .var = var,
      .args = (const char *const *)cmd.argv,
      .os_panel = (const char *const *)set.argv,
      .os_window_class = ctui_wm_zone_namespace(child->screen, child->cfg, ns)};
  int id = ctui_wm_kitty_launch(&kitty, &spec);
  pid_t pid = id > 0 ? window_pid(&kitty, id) : -1;
  int fd = pid > 0 ? (int)syscall(SYS_pidfd_open, pid, 0) : -1;

  child->started_ms = now;
  if (fd < 0) {
    if (id > 0) {
      ctui_wm_kitty_match(&kitty, "close-window", "id", id, 0);
    }

    char what[320];
    snprintf(what, sizeof what, "%s/%s (launch in %s failed)", child->screen,
             child->zone, kitty.path);
    ctui_wm_super_backoff(what, child->started_ms, &child->crashes,
                          &child->respawn_at_ms);

    return;
  }

  child->pid = pid;
  child->pidfd = fd;
  child->respawn_at_ms = 0;
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - started %s/%s in the shared kitty at %s: window "
            "%d, pid %d (%dx%d @ %d,%d, layer %s)\n",
            child->screen, child->zone, host->sock, id, (int)pid, child->rect.w,
            child->rect.h, child->rect.x, child->rect.y, child->cfg->layer);
}

void ctui_wm_super_spawn(SUPER *super, CHILD *child) {
  char logdir[4096 + 160];
  snprintf(logdir, sizeof logdir, "%s/%s.%s", super->state_dir, child->screen,
           child->zone);
  /* each zone logs to its own ctui.log (ctui writes it to the cwd) */
  ctui_wm_super_mkdir_p(logdir);
  /* a box an earlier run was moved to mustn't outlive it */
  ctui_wm_super_box_write(child);

  if (child->host >= 0) {
    shared_spawn(super, child, logdir);
    return;
  }

  ARGV args;
  ctui_wm_super_build_argv(super, child, &args);

  if (args.overflow) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - %s/%s: too many or too long \"keys\"/"
              "\"kitty\" options for one kitty command line; leaving it "
              "down\n",
              child->screen, child->zone);
    child->respawn_at_ms = 0;
    return;
  }

  unlink(ctui_wm_zone_socket(child->screen, child->zone));
  pid_t pid = spawn_in(logdir, &args);

  if (pid < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - fork failed for %s/%s: %s\n",
              child->screen, child->zone, strerror(errno));
    child->respawn_at_ms = ctui_wm_super_now_ms() + 1000;
    return;
  }

  child->pid = pid;
  child->started_ms = ctui_wm_super_now_ms();
  child->respawn_at_ms = 0;
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - spawned %s/%s as pid %d (%dx%d @ %d,%d, layer "
            "%s)\n",
            child->screen, child->zone, (int)pid, child->rect.w, child->rect.h,
            child->rect.x, child->rect.y, child->cfg->layer);
}

/* status: its wait status, -1 for a shared zone (not our child) */
static void child_exited(CHILD *child, int status) {
  char what[200];
  if (status >= 0) {
    snprintf(what, sizeof what, "%s/%s (pid %d, status 0x%x)", child->screen,
             child->zone, (int)child->pid, status);
  }

  else {
    snprintf(what, sizeof what, "%s/%s (pid %d, shared)", child->screen,
             child->zone, (int)child->pid);
  }

  if (child->pidfd >= 0) {
    close(child->pidfd);
    child->pidfd = -1;
  }

  child->pid = 0;
  if (child->parked) {
    ctui_logf(E_INF, "[CTUI_WM:SUPER] - %s exited while parked\n", what);
    child->respawn_at_ms = 0;
    return;
  }

  ctui_wm_super_backoff(what, child->started_ms, &child->crashes,
                        &child->respawn_at_ms);
}

/* a host kitty exited, and so did every zone in it: they come back
 * with it, without counting that as their crash */
static void host_exited(SUPER *super, int host, int status) {
  HOST *ended = &super->hosts[host];
  char what[4096 + 96];

  snprintf(what, sizeof what, "the shared kitty at %s (pid %d, status 0x%x)",
           ended->sock, (int)ended->pid, status);
  ended->pid = 0;
  ended->ready = 0;
  ctui_wm_super_backoff(what, ended->started_ms, &ended->crashes,
                        &ended->respawn_at_ms);

  for (int i = 0; i < super->child_count; i++) {
    CHILD *child = &super->children[i];
    if (child->host != host) {
      continue;
    }

    if (child->pidfd >= 0) {
      close(child->pidfd);
      child->pidfd = -1;
    }

    child->pid = 0;
    child->crashes = 0;
    child->respawn_at_ms = ended->respawn_at_ms ? ended->respawn_at_ms + 50 : 0;
  }
}

void ctui_wm_super_reap(SUPER *super) {
  int status;
  pid_t pid;

  while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
    if (super->idle_on && ctui_wm_idle_reaped(&super->idle, pid, status)) {
      continue;
    }

    if (ctui_wm_super_wm_reaped(super, pid, status)) {
      continue;
    }

    if (ctui_wm_super_remote_reaped(super, pid, status) ||
        ctui_wm_super_nodes_reaped(super, pid, status)) {
      continue;
    }

    for (int i = 0; i < super->child_count; i++) {
      CHILD *child = &super->children[i];
      if (child->host < 0 && child->pid == pid) {
        ctui_wm_super_kitty_leftovers(pid);
        child_exited(child, status);
      }
    }

    for (int i = 0; i < super->host_count; i++) {
      if (super->hosts[i].pid == pid) {
        ctui_wm_super_kitty_leftovers(pid);
        host_exited(super, i, status);
      }
    }
  }
}

int ctui_wm_super_exited(int pidfd) {
  struct pollfd poll_fd = {.fd = pidfd, .events = POLLIN};
  return poll(&poll_fd, 1, 0) > 0;
}

int ctui_wm_super_zones_prepare(const SUPER *super, struct pollfd *pfds,
                                int max) {
  int count = 0;
  for (int i = 0; i < super->child_count && count < max; i++) {
    if (super->children[i].pidfd >= 0) {
      pfds[count++] =
          (struct pollfd){.fd = super->children[i].pidfd, .events = POLLIN};
    }
  }

  return count;
}

void ctui_wm_super_zones_dispatch(SUPER *super, const struct pollfd *pfds,
                                  int count) {
  for (int poll_at = 0; poll_at < count; poll_at++) {
    if (!pfds[poll_at].revents) {
      continue;
    }

    for (int i = 0; i < super->child_count; i++) {
      CHILD *child = &super->children[i];
      /* re-checked: a reload or host exit since the poll may have closed
       * that fd, and a new pidfd may have its number now */
      if (child->pidfd == pfds[poll_at].fd &&
          ctui_wm_super_exited(child->pidfd)) {
        child_exited(child, -1);
        /* a ctui-term that had the keyboard: the WM's keys move windows
         * again */
        ctui_wm_super_panes_wm(super, 0);
      }
    }
  }
}

long ctui_wm_super_zones_next_ms(const SUPER *super, long now) {
  long next = -1;
  for (int i = 0; i < super->child_count + super->host_count; i++) {
    long at = i < super->child_count
                  ? super->children[i].respawn_at_ms
                  : super->hosts[i - super->child_count].respawn_at_ms;
    if (at) {
      long in = at > now ? at - now : 0;
      next = next < 0 || in < next ? in : next;
    }

    for (int k = 0; k < 2 && i < super->child_count; k++) {
      at = k ? super->children[i].unflip_at_ms : super->children[i].focus_at_ms;
      if (at) {
        long in = at > now ? at - now : 0;
        next = next < 0 || in < next ? in : next;
      }
    }
  }

  return next;
}

void ctui_wm_super_zones_tick(SUPER *super, long now) {
  for (int i = 0; i < super->host_count; i++) {
    HOST *host = &super->hosts[i];
    if (!host->pid && host->respawn_at_ms && now >= host->respawn_at_ms) {
      ctui_wm_super_host_spawn(super, host);
    }
  }

  for (int i = 0; i < super->child_count; i++) {
    CHILD *child = &super->children[i];
    if (!child->pid && child->respawn_at_ms && now >= child->respawn_at_ms) {
      ctui_wm_super_spawn(super, child);
    }

    if (child->unflip_at_ms && now >= child->unflip_at_ms) {
      child->unflip_at_ms = 0;
      if (child->pid) {
        ctui_wm_super_zone_unflip(super, child);
      }
    }

    if (child->focus_at_ms && now >= child->focus_at_ms) {
      /* a zone just started answers once its kitty is up: 10 s of tries */
      int ok = child->pid && ctui_wm_super_focus_zone(super, child) == 0;
      child->focus_at_ms = !ok && ++child->focus_tries < 40 ? now + 250 : 0;

      if (ok || !child->focus_at_ms) {
        ctui_logf(ok ? E_INF : E_WRN, "[CTUI_WM:SUPER] - %s/%s focused: %s\n",
                  child->screen, child->zone, ok ? "ok" : "gave up");
      }
    }
  }
}

static void signal_proc(pid_t pid, const int *pidfd, int sig) {
  if (pidfd && *pidfd >= 0) {
    syscall(SYS_pidfd_send_signal, *pidfd, sig, NULL, 0);
  }

  else {
    kill(pid, sig);
  }
}

/* SIGTERM every running zone and host, then SIGKILL whatever's still up
 * after 3s */
void ctui_wm_super_stop_running(CHILD *children, int total, HOST *hosts,
                                int new_h) {
  typedef struct {
    pid_t *pid;
    int *pidfd; /* NULL: our child, waited for */
  } PROC;
  PROC *procs = calloc((size_t)total + new_h + 1, sizeof(*procs));
  int count = 0;

  for (int i = 0; i < total; i++) {
    if (children[i].pid > 0) {
      procs[count++] = (PROC){
          &children[i].pid, children[i].pidfd >= 0 ? &children[i].pidfd : NULL};
    }
  }

  for (int i = 0; i < new_h; i++) {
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
      PROC *proc = &procs[i];
      if (*proc->pid > 0 &&
          (proc->pidfd ? ctui_wm_super_exited(*proc->pidfd)
                       : waitpid(*proc->pid, NULL, WNOHANG) == *proc->pid)) {
        *proc->pid = 0;
      }

      alive += *proc->pid > 0;
    }

    if (!alive || ctui_wm_super_now_ms() > deadline) {
      break;
    }

    nanosleep(&(struct timespec){.tv_nsec = 50 * 1000 * 1000}, NULL);
  }

  for (int i = 0; i < count; i++) {
    PROC *proc = &procs[i];
    if (*proc->pid > 0) {
      signal_proc(*proc->pid, proc->pidfd, SIGKILL);
      if (!proc->pidfd) {
        waitpid(*proc->pid, NULL, 0);
      }

      *proc->pid = 0;
    }

    if (proc->pidfd) {
      close(*proc->pidfd);
      *proc->pidfd = -1;
    }
  }

  free(procs);
}

void ctui_wm_super_stop_all(SUPER *super) {
  ctui_wm_super_stop_running(super->children, super->child_count, super->hosts,
                             super->host_count);
  free(super->children);
  free(super->hosts);
  super->children = NULL;
  super->child_count = 0;
  super->hosts = NULL;
  super->host_count = 0;
  ctui_wm_super_nodes_changed(super, CTUI_WM_SUPER_NODES_ZONES);
}

int ctui_wm_super_start_all(SUPER *super) {
  super->child_count =
      ctui_wm_super_plan_children(super, super->cfg, &super->children);
  super->host_count = ctui_wm_super_plan_hosts(
      super, super->children, super->child_count, &super->hosts);

  for (int i = 0; i < super->host_count; i++) {
    ctui_wm_super_host_spawn(super, &super->hosts[i]);
  }

  for (int i = 0; i < super->child_count; i++) {
    if (!super->children[i].parked) {
      ctui_wm_super_spawn(super, &super->children[i]);
    }
  }

  int ctui = 0;
  for (int i = 0; i < super->host_count; i++) {
    ctui += super->hosts[i].ctui;
  }

  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - %d zone(s), %d shared kitty(s)%s @ tick %d\n",
            super->child_count, super->host_count - ctui,
            ctui ? ", ctui-host" : "", ctui_tick_advance());
  ctui_wm_super_nodes_changed(super, CTUI_WM_SUPER_NODES_ZONES);
  return super->child_count;
}

void ctui_wm_super_teardown(SUPER *super, const char *why) {
  ctui_logf(E_WRN, "[CTUI_WM:SUPER] - %s: stopping every zone\n", why);
  ctui_wm_super_stop_all(super);
  super->torn_down = 1;
}

void ctui_wm_super_restore(SUPER *super) {
  ctui_logf(E_WRN, "[CTUI_WM:SUPER] - restoring every zone from the "
                   "config\n");
  /* whatever a reload in between planned (parked zones) goes too */
  ctui_wm_super_stop_all(super);
  super->torn_down = 0;
  ctui_wm_super_start_all(super);
  ctui_wm_super_layout_broadcast(super);
}
