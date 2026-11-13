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

/* a in dir: its own session, stdio ours, GO_ENV for kitty. -1 on
 * failure */
static pid_t spawn_in(const char *dir, ARGV *a) {
  const char *argv[CTUI_WM_MAX_ARGS + 2 * GO_ENV_N + 1];
  char opts[GO_ENV_N][32];
  const char *env[GO_ENV_N + 1];
  int kitty = a->argc >= 2 && strcmp(a->argv[0], "kitten") == 0 &&
              strcmp(a->argv[1], "panel") == 0;
  int n = 0;
  if (kitty) {
    go_env_argv(a, argv, opts);
    for (int i = 0; i < GO_ENV_N; i++) {
      if (!getenv(GO_ENV[i][0])) {
        env[n++] = GO_ENV[i][2];
      }
    }
  }
  env[n] = NULL;
  CTUI_WM_SPAWN s = {.argv = kitty ? argv : (const char *const *)a->argv,
                     .cwd = dir,
                     .env = env,
                     .in = CTUI_WM_SPAWN_INHERIT,
                     .out = CTUI_WM_SPAWN_INHERIT,
                     .err = CTUI_WM_SPAWN_INHERIT,
                     .flags = CTUI_WM_SPAWN_SESSION};
  CTUI_WM_PROC p;
  return ctui_wm_spawn(&s, &p) == 0 ? p.pid : -1;
}

/* after something of ours exited (what: its name for the log): respawn it
 * with backoff -- 0.2s after a long run; 0.5s, 1s, 2s ... after dying
 * young -- or leave it down after CTUI_WM_MAX_CRASHES quick deaths */
void ctui_wm_super_backoff(const char *what, long started_ms, int *crashes,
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

void ctui_wm_super_host_spawn(SUPER *sv, HOST *h) {
  ARGV a;
  ctui_wm_super_build_host_argv(sv, h, &a);
  if (a.overflow) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - the kitty at %s: too many or too long "
              "\"kitty\" options; leaving it (and its zones) down\n",
              h->sock);
    h->respawn_at_ms = 0;
    return;
  }
  unlink(h->sock);
  /* ctui-host logs to a ctui.log of its own, not the supervisor's */
  char dir[sizeof sv->state_dir + 16];
  snprintf(dir, sizeof dir, "%s%s", sv->state_dir, h->ctui ? "/ctui-host" : "");
  ctui_wm_super_mkdir_p(dir);
  pid_t pid = spawn_in(dir, &a);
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
  ctui_logf(E_INF, "[CTUI_WM:SUPER] - spawned %s at %s as pid %d\n",
            h->ctui ? "ctui-host" : "the shared kitty", h->sock, (int)pid);
}

/* a connection to h's socket that never waits: a host that doesn't
 * accept (stuck, its backlog full) fails it at once with EAGAIN, where a
 * blocking connect() would hang the main loop until the watchdog kills
 * the service (session 334: a ctui-host blocked on a hidden surface). The
 * fd (non-blocking, so a send can't wait either), or -1 */
static int host_connect(const HOST *h) {
  struct sockaddr_un sa = {.sun_family = AF_UNIX};
  if (strlen(h->sock) >= sizeof sa.sun_path) {
    return -1;
  }
  memcpy(sa.sun_path, h->sock, strlen(h->sock) + 1);
  int fd = socket(AF_UNIX,
                  (h->ctui ? SOCK_SEQPACKET : SOCK_STREAM) | SOCK_CLOEXEC |
                      SOCK_NONBLOCK,
                  0);
  if (fd >= 0 && connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
    close(fd);
    fd = -1;
  }
  return fd;
}

/* whether h's socket takes connections yet (it does a moment after start) */
static int host_ready(HOST *h) {
  if (h->ready) {
    return 1;
  }
  int fd = host_connect(h);
  h->ready = fd >= 0;
  if (fd >= 0) {
    close(fd);
  }
  return h->ready;
}

/* the pid of the process in window id of k's kitty, -1 if not found */
static pid_t window_pid(const CTUI_WM_KITTY *k, int id) {
  CTUI_JSON *ls = ctui_wm_kitty_ls(k);
  pid_t pid = -1;
  for (int o = 0; ls && o < ls->count; o++) {
    const CTUI_JSON *tabs = ctui_json_get(&ls->items[o], "tabs");
    for (int t = 0; tabs && t < tabs->count; t++) {
      const CTUI_JSON *wins = ctui_json_get(&tabs->items[t], "windows");
      for (int w = 0; wins && w < wins->count; w++) {
        const CTUI_JSON *win = &wins->items[w];
        if (ctui_json_int(ctui_json_get(win, "id"), 0) == id) {
          pid = (pid_t)ctui_json_int(ctui_json_get(win, "pid"), -1);
        }
      }
    }
  }
  ctui_json_free(ls);
  return pid;
}

int ctui_wm_super_host_send(const HOST *h, const char *msg, size_t n, int fd) {
  int s = host_connect(h);
  int rc = s >= 0 ? ctui_wm_hostmsg_send(s, msg, n, fd) : -1;
  if (rc != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - %s didn't take a message: %s\n",
              h->sock, strerror(errno));
  }
  if (s >= 0) {
    close(s);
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
int ctui_wm_super_ctui_zone_msg(const SUPER *sv, const CHILD *c, const char *op,
                                char *msg, size_t cap) {
  (void)sv;
  ARGV set;
  ctui_wm_super_panel_settings(c, &set);
  char ns[CTUI_WM_ZONE_NAMESPACE_CAP];
  ctui_wm_super_arg(&set, "namespace=%s",
                    ctui_wm_zone_namespace(c->screen, c->cfg, ns));
  if (c->cfg->padding) {
    /* the host pads as kitty would: pt at 96 dpi a logical px (the zone
     * pads its own kitty window otherwise) */
    int px[4];
    for (int i = 0; i < 4; i++) {
      px[i] = (int)lround(c->cfg->pad[i] * 96.0 / 72.0);
    }
    ctui_wm_super_arg(&set, "padding=%d,%d,%d,%d", px[0], px[1], px[2], px[3]);
  }
  char name[CTUI_WM_HOSTMSG_NAME];
  snprintf(name, sizeof name, "%s/%s", c->screen, c->zone);
  int len = ctui_wm_hostmsg_build(msg, cap, op, name,
                                  (const char *const *)set.argv, set.argc);
  return set.overflow ? -1 : len;
}

static void ctui_zone_spawn(SUPER *sv, CHILD *c, const char *logdir) {
  HOST *h = &sv->hosts[c->host];
  ARGV a;
  ctui_wm_super_build_argv(sv, c, &a);
  char name[CTUI_WM_HOSTMSG_NAME], msg[CTUI_WM_HOSTMSG_MAX];
  snprintf(name, sizeof name, "%s/%s", c->screen, c->zone);
  int len = ctui_wm_super_ctui_zone_msg(sv, c, "surface", msg, sizeof msg);
  if (a.overflow || len < 0) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - %s: its settings don't fit; leaving it "
              "down\n",
              name);
    c->respawn_at_ms = 0;
    return;
  }
  long now = ctui_wm_super_now_ms();
  c->started_ms = now;
  int sp[2];
  if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sp) != 0) {
    ctui_wm_super_backoff(name, now, &c->crashes, &c->respawn_at_ms);
    return;
  }
  int sent = ctui_wm_super_host_send(h, msg, (size_t)len, sp[0]);
  close(sp[0]);
  CTUI_WM_PROC p = {.pid = -1, .pidfd = -1};
  int ok = sent == 0;
  if (ok) {
    CTUI_WM_SPAWN s = {.argv = (const char *const *)a.argv,
                       .cwd = logdir,
                       .env = KITTY_UNSET,
                       .in = CTUI_WM_SPAWN_NULL,
                       .out = CTUI_WM_SPAWN_NULL,
                       .err = CTUI_WM_SPAWN_INHERIT,
                       .pass_fd = sp[1],
                       .flags = CTUI_WM_SPAWN_SESSION | CTUI_WM_SPAWN_PIDFD};
    ok = ctui_wm_spawn(&s, &p) == 0 && p.pidfd >= 0;
  }
  close(sp[1]);
  if (!ok) {
    /* the host's end closes with ours: its surface goes too */
    char what[320];
    snprintf(what, sizeof what, "%s (%s)", name,
             sent ? "ctui-host didn't take it" : "the zone didn't start");
    if (p.pid > 0) {
      kill(p.pid, SIGKILL);
    }
    ctui_wm_super_backoff(what, now, &c->crashes, &c->respawn_at_ms);
    return;
  }
  c->pid = p.pid;
  c->pidfd = p.pidfd;
  c->respawn_at_ms = 0;
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - started %s on ctui-host as pid %d (%dx%d @ "
            "%d,%d, layer %s)\n",
            name, (int)p.pid, c->rect.w, c->rect.h, c->rect.x, c->rect.y,
            c->cfg->layer);
}

int ctui_wm_super_host_popup(const SUPER *sv, const CHILD *at,
                             const char *const *args, const char *cwd,
                             const char *window_class,
                             const char *const *panel) {
  if (at->host < 0 || !sv->hosts[at->host].ctui) {
    return 0;
  }
  const HOST *h = &sv->hosts[at->host];
  /* a name of its own: a popup coming while the last one goes mustn't
   * close it ("surface" replaces a surface of the same name) */
  static unsigned seq;
  char name[CTUI_WM_HOSTMSG_NAME], msg[CTUI_WM_HOSTMSG_MAX];
  snprintf(name, sizeof name, "%s/~%s.%u", at->screen,
           args[1] ? args[1] : "popup", ++seq);
  const char *set[24];
  int n = 0;
  char ns[80];
  snprintf(ns, sizeof ns, "namespace=%s",
           window_class ? window_class : "popup");
  set[n++] = ns;
  for (int i = 0; panel && panel[i] && n < 23; i++) {
    set[n++] = panel[i];
  }
  const char *argv[16];
  int a = 0;
  for (int i = 0; args[i] && a < 14; i++) {
    argv[a++] = args[i];
  }
  argv[a++] = "--link=3";
  argv[a] = NULL;
  int len = ctui_wm_hostmsg_build(msg, sizeof msg, "surface", name, set, n);
  int sp[2];
  if (len < 0 ||
      socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sp) != 0) {
    return 0;
  }
  int ok = ctui_wm_super_host_send(h, msg, (size_t)len, sp[0]) == 0;
  close(sp[0]);
  CTUI_WM_PROC p = {.pid = -1, .pidfd = -1};
  if (ok) {
    /* our child, reaped with the rest (ctui_wm_super_reap()); its
     * surface goes with its link */
    CTUI_WM_SPAWN s = {.argv = argv,
                       .cwd = cwd,
                       .env = KITTY_UNSET,
                       .in = CTUI_WM_SPAWN_NULL,
                       .out = CTUI_WM_SPAWN_NULL,
                       .err = CTUI_WM_SPAWN_INHERIT,
                       .pass_fd = sp[1],
                       .flags = CTUI_WM_SPAWN_SESSION};
    ok = ctui_wm_spawn(&s, &p) == 0;
  }
  close(sp[1]);
  ctui_logf(ok ? E_INF : E_WRN,
            "[CTUI_WM:SUPER] - %s on ctui-host as %s: %s (pid %d) @ tick %d\n",
            argv[1] ? argv[1] : "popup", name, ok ? "ok" : "failed", (int)p.pid,
            ctui_tick_advance());
  return ok;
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
  if (h->ctui) {
    ctui_zone_spawn(sv, c, logdir);
    return;
  }
  ARGV set, cmd;
  ctui_wm_super_panel_settings(c, &set);
  ctui_wm_super_argv_reset(&cmd);
  ctui_wm_super_zone_cmd(sv, c, &cmd);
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
  char ns[CTUI_WM_ZONE_NAMESPACE_CAP];
  CTUI_WM_LAUNCH spec = {.type = "os-panel",
                         .cwd = logdir,
                         .var = var,
                         .args = (const char *const *)cmd.argv,
                         .os_panel = (const char *const *)set.argv,
                         .os_window_class =
                             ctui_wm_zone_namespace(c->screen, c->cfg, ns)};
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
    ctui_wm_super_backoff(what, c->started_ms, &c->crashes, &c->respawn_at_ms);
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
  /* a box an earlier run was moved to mustn't outlive it */
  ctui_wm_super_box_write(c);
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
  ctui_wm_super_backoff(what, c->started_ms, &c->crashes, &c->respawn_at_ms);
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
  ctui_wm_super_backoff(what, h->started_ms, &h->crashes, &h->respawn_at_ms);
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
    if (ctui_wm_super_remote_reaped(sv, pid, status) ||
        ctui_wm_super_nodes_reaped(sv, pid, status)) {
      continue;
    }
    for (int i = 0; i < sv->child_count; i++) {
      CHILD *c = &sv->children[i];
      if (c->host < 0 && c->pid == pid) {
        ctui_wm_super_kitty_leftovers(pid);
        child_exited(c, status);
      }
    }
    for (int i = 0; i < sv->host_count; i++) {
      if (sv->hosts[i].pid == pid) {
        ctui_wm_super_kitty_leftovers(pid);
        host_exited(sv, i, status);
      }
    }
  }
}

int ctui_wm_super_exited(int pidfd) {
  struct pollfd p = {.fd = pidfd, .events = POLLIN};
  return poll(&p, 1, 0) > 0;
}

int ctui_wm_super_zones_prepare(const SUPER *sv, struct pollfd *pfds, int max) {
  int n = 0;
  for (int i = 0; i < sv->child_count && n < max; i++) {
    if (sv->children[i].pidfd >= 0) {
      pfds[n++] =
          (struct pollfd){.fd = sv->children[i].pidfd, .events = POLLIN};
    }
  }
  return n;
}

void ctui_wm_super_zones_dispatch(SUPER *sv, const struct pollfd *pfds, int n) {
  for (int p = 0; p < n; p++) {
    if (!pfds[p].revents) {
      continue;
    }
    for (int i = 0; i < sv->child_count; i++) {
      CHILD *c = &sv->children[i];
      /* re-checked: a reload or host exit since the poll may have closed
       * that fd, and a new pidfd may have its number now */
      if (c->pidfd == pfds[p].fd && ctui_wm_super_exited(c->pidfd)) {
        child_exited(c, -1);
        /* a ctui-term that had the keyboard: the WM's keys move windows
         * again */
        ctui_wm_super_panes_wm(sv, 0);
      }
    }
  }
}

long ctui_wm_super_zones_next_ms(const SUPER *sv, long now) {
  long next = -1;
  for (int i = 0; i < sv->child_count + sv->host_count; i++) {
    long at = i < sv->child_count
                  ? sv->children[i].respawn_at_ms
                  : sv->hosts[i - sv->child_count].respawn_at_ms;
    if (at) {
      long in = at > now ? at - now : 0;
      next = next < 0 || in < next ? in : next;
    }
    for (int k = 0; k < 2 && i < sv->child_count; k++) {
      at = k ? sv->children[i].unflip_at_ms : sv->children[i].focus_at_ms;
      if (at) {
        long in = at > now ? at - now : 0;
        next = next < 0 || in < next ? in : next;
      }
    }
  }
  return next;
}

void ctui_wm_super_zones_tick(SUPER *sv, long now) {
  for (int i = 0; i < sv->host_count; i++) {
    HOST *h = &sv->hosts[i];
    if (!h->pid && h->respawn_at_ms && now >= h->respawn_at_ms) {
      ctui_wm_super_host_spawn(sv, h);
    }
  }
  for (int i = 0; i < sv->child_count; i++) {
    CHILD *c = &sv->children[i];
    if (!c->pid && c->respawn_at_ms && now >= c->respawn_at_ms) {
      ctui_wm_super_spawn(sv, c);
    }
    if (c->unflip_at_ms && now >= c->unflip_at_ms) {
      c->unflip_at_ms = 0;
      if (c->pid) {
        ctui_wm_super_zone_unflip(sv, c);
      }
    }
    if (c->focus_at_ms && now >= c->focus_at_ms) {
      /* a zone just started answers once its kitty is up: 10 s of tries */
      int ok = c->pid && ctui_wm_super_focus_zone(sv, c) == 0;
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
void ctui_wm_super_stop_running(CHILD *children, int n, HOST *hosts, int nh) {
  typedef struct {
    pid_t *pid;
    int *pidfd; /* NULL: our child, waited for */
  } PROC;
  PROC *procs = calloc((size_t)n + nh + 1, sizeof(*procs));
  int count = 0;
  for (int i = 0; i < n; i++) {
    if (children[i].pid > 0) {
      procs[count++] = (PROC){
          &children[i].pid, children[i].pidfd >= 0 ? &children[i].pidfd : NULL};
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
      if (*p->pid > 0 &&
          (p->pidfd ? ctui_wm_super_exited(*p->pidfd)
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
  ctui_wm_super_stop_running(sv->children, sv->child_count, sv->hosts,
                             sv->host_count);
  free(sv->children);
  free(sv->hosts);
  sv->children = NULL;
  sv->child_count = 0;
  sv->hosts = NULL;
  sv->host_count = 0;
  ctui_wm_super_nodes_changed(sv, CTUI_WM_SUPER_NODES_ZONES);
}

int ctui_wm_super_start_all(SUPER *sv) {
  sv->child_count = ctui_wm_super_plan_children(sv, sv->cfg, &sv->children);
  sv->host_count =
      ctui_wm_super_plan_hosts(sv, sv->children, sv->child_count, &sv->hosts);
  for (int i = 0; i < sv->host_count; i++) {
    ctui_wm_super_host_spawn(sv, &sv->hosts[i]);
  }
  for (int i = 0; i < sv->child_count; i++) {
    if (!sv->children[i].parked) {
      ctui_wm_super_spawn(sv, &sv->children[i]);
    }
  }
  int ctui = 0;
  for (int i = 0; i < sv->host_count; i++) {
    ctui += sv->hosts[i].ctui;
  }
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - %d zone(s), %d shared kitty(s)%s @ tick %d\n",
            sv->child_count, sv->host_count - ctui, ctui ? ", ctui-host" : "",
            ctui_tick_advance());
  ctui_wm_super_nodes_changed(sv, CTUI_WM_SUPER_NODES_ZONES);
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