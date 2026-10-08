/* ctui-remote as a supervisor service (the config's "remote";
 * server_remote_control.md): a process of its own -- a parser facing the
 * LAN stays out of the supervisor, and a crash takes down only the remote
 * -- started with our config, restarted when its object changes, respawned
 * with a zone's backoff, stopped with us. It logs into its own state
 * directory (ctui.log there). */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "base/spawn.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* ctui-remote next to our own binary (a build tree, an install), else
 * whatever PATH finds */
static void remote_exe(const SUPER *sv, char *out, size_t cap) {
  const char *slash = strrchr(sv->self_exe, '/');
  if (slash) {
    snprintf(out, cap, "%.*s/ctui-remote", (int)(slash - sv->self_exe),
             sv->self_exe);
    if (access(out, X_OK) == 0) {
      return;
    }
  }
  snprintf(out, cap, "ctui-remote");
}

static void start(SUPER *sv) {
  char exe[4096 + 16], cwd[4096 + 16];
  remote_exe(sv, exe, sizeof exe);
  snprintf(cwd, sizeof cwd, "%s/remote", sv->state_dir);
  if (mkdir(cwd, 0700) != 0 && errno != EEXIST) {
    snprintf(cwd, sizeof cwd, "%s", sv->state_dir);
  }
  CTUI_WM_SPAWN s = {
      .argv = (const char *[]){exe, "-c", sv->config_path, NULL},
      .cwd = cwd,
      .err = CTUI_WM_SPAWN_INHERIT,
      /* its own group: a SIGTERM reaches a CGI it's running too */
      .flags = CTUI_WM_SPAWN_GROUP | CTUI_WM_SPAWN_TIED};
  CTUI_WM_PROC p;
  if (ctui_wm_spawn(&s, &p) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:REMOTE] - %s: %s\n", exe, strerror(errno));
    sv->remote.respawn_at_ms = 0;
    return;
  }
  sv->remote.pid = p.pid;
  sv->remote.started_ms = ctui_wm_super_now_ms();
  sv->remote.respawn_at_ms = 0;
  ctui_logf(E_INF, "[CTUI_WM:REMOTE] - started %s (pid %d)\n", exe, (int)p.pid);
}

void ctui_wm_super_remote_stop(SUPER *sv) {
  pid_t pid = sv->remote.pid;
  sv->remote.pid = 0;
  sv->remote.respawn_at_ms = 0;
  free(sv->remote.sig);
  sv->remote.sig = NULL;
  if (pid <= 0) {
    return;
  }
  kill(-pid, SIGTERM);
  /* it lets its connections finish for a second at most */
  for (int i = 0; i < 30; i++) {
    if (waitpid(pid, NULL, WNOHANG) == pid) {
      return;
    }
    usleep(50000);
  }
  kill(-pid, SIGKILL);
  waitpid(pid, NULL, 0);
}

void ctui_wm_super_remote_apply(SUPER *sv) {
  char *sig = NULL;
  if (sv->cfg->remote) {
    CTUI_BUF b = {0};
    ctui_json_write(&b, sv->cfg->remote);
    sig = b.s;
  }
  int same = sig && sv->remote.sig && strcmp(sig, sv->remote.sig) == 0;
  if (same) {
    free(sig);
    return;
  }
  ctui_wm_super_remote_stop(sv);
  sv->remote.crashes = 0;
  if (sig) {
    sv->remote.sig = sig;
    start(sv);
  }
}

int ctui_wm_super_remote_reaped(SUPER *sv, pid_t pid, int status) {
  if (pid <= 0 || pid != sv->remote.pid) {
    return 0;
  }
  sv->remote.pid = 0;
  char what[64];
  snprintf(what, sizeof what, "ctui-remote (status %d)",
           WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status));
  ctui_wm_super_backoff(what, sv->remote.started_ms, &sv->remote.crashes,
                        &sv->remote.respawn_at_ms);
  return 1;
}

long ctui_wm_super_remote_next_ms(const SUPER *sv, long now) {
  if (!sv->remote.respawn_at_ms || !sv->remote.sig) {
    return -1;
  }
  return sv->remote.respawn_at_ms > now ? sv->remote.respawn_at_ms - now : 0;
}

void ctui_wm_super_remote_tick(SUPER *sv, long now) {
  if (sv->remote.sig && !sv->remote.pid && sv->remote.respawn_at_ms &&
      now >= sv->remote.respawn_at_ms) {
    start(sv);
  }
}
