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

void ctui_wm_super_sibling_exe(const SUPER *super, const char *name, char *out,
                               size_t cap) {
  const char *slash = strrchr(super->self_exe, '/');
  if (slash) {
    snprintf(out, cap, "%.*s/%s", (int)(slash - super->self_exe),
             super->self_exe, name);
    if (access(out, X_OK) == 0) {
      return;
    }
  }

  snprintf(out, cap, "%s", name);
}

static void start(SUPER *super) {
  char exe_path[4096 + 16];
  char cwd[4096 + 16];

  ctui_wm_super_sibling_exe(super, "ctui-remote", exe_path, sizeof exe_path);
  snprintf(cwd, sizeof cwd, "%s/remote", super->state_dir);

  if (mkdir(cwd, 0700) != 0 && errno != EEXIST) {
    snprintf(cwd, sizeof cwd, "%s", super->state_dir);
  }

  CTUI_WM_SPAWN spawn = {
      .argv = (const char *[]){exe_path, "-c", super->config_path, NULL},
      .cwd = cwd,
      .err = CTUI_WM_SPAWN_INHERIT,
      /* its own group: a SIGTERM reaches a CGI it's running too */
      .flags = CTUI_WM_SPAWN_GROUP | CTUI_WM_SPAWN_TIED};
  CTUI_WM_PROC proc;

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:REMOTE] - %s: %s\n", exe_path, strerror(errno));
    super->remote.respawn_at_ms = 0;
    return;
  }

  super->remote.pid = proc.pid;
  super->remote.started_ms = ctui_wm_super_now_ms();
  super->remote.respawn_at_ms = 0;
  ctui_logf(E_INF, "[CTUI_WM:REMOTE] - started %s (pid %d)\n", exe_path,
            (int)proc.pid);
}

void ctui_wm_super_remote_stop(SUPER *super) {
  pid_t pid = super->remote.pid;
  super->remote.pid = 0;
  super->remote.respawn_at_ms = 0;
  free(super->remote.sig);
  super->remote.sig = NULL;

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

void ctui_wm_super_remote_apply(SUPER *super) {
  char *sig = NULL;
  if (super->cfg->remote) {
    CTUI_BUF buf = {0};
    ctui_json_write(&buf, super->cfg->remote);
    sig = buf.s;
  }

  int same = sig && super->remote.sig && strcmp(sig, super->remote.sig) == 0;
  if (same) {
    free(sig);
    return;
  }

  ctui_wm_super_remote_stop(super);
  super->remote.crashes = 0;

  if (sig) {
    super->remote.sig = sig;
    start(super);
  }
}

int ctui_wm_super_remote_reaped(SUPER *super, pid_t pid, int status) {
  if (pid <= 0 || pid != super->remote.pid) {
    return 0;
  }

  super->remote.pid = 0;
  char what[64];

  snprintf(what, sizeof what, "ctui-remote (status %d)",
           WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status));
  ctui_wm_super_backoff(what, super->remote.started_ms, &super->remote.crashes,
                        &super->remote.respawn_at_ms);
  return 1;
}

long ctui_wm_super_remote_next_ms(const SUPER *super, long now) {
  if (!super->remote.respawn_at_ms || !super->remote.sig) {
    return -1;
  }

  return super->remote.respawn_at_ms > now ? super->remote.respawn_at_ms - now
                                           : 0;
}

void ctui_wm_super_remote_tick(SUPER *super, long now) {
  if (super->remote.sig && !super->remote.pid && super->remote.respawn_at_ms &&
      now >= super->remote.respawn_at_ms) {
    start(super);
  }
}
