/* ctui-git's git and gh children: see gitrun.h */
#define _GNU_SOURCE

#include "gitrun.h"

#include "base/spawn.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define ARGS 64

/* the child's argv: git, the fixed options, -C repo, args */
static int argv_make(const char *repo, const char *const *args,
                     const char **argv) {
  int n = 0;
  argv[n++] = "git";
  argv[n++] = "-c";
  argv[n++] = "color.ui=never";
  argv[n++] = "-c";
  argv[n++] = "core.quotepath=false";
  argv[n++] = "--no-pager";
  if (repo) {
    argv[n++] = "-C";
    argv[n++] = repo;
  }
  for (int i = 0; args[i]; i++) {
    if (n == ARGS - 1) {
      return -1;
    }
    argv[n++] = args[i];
  }
  argv[n] = NULL;
  return 0;
}

static const char *const g_git_env[] = {"GIT_OPTIONAL_LOCKS=0",
                                        "GIT_TERMINAL_PROMPT=0", "GIT_DIR",
                                        "GIT_WORK_TREE", NULL};
/* gh: no prompts, colours, spinner or "a new release" note; a pager
 * never */
static const char *const g_gh_env[] = {"GH_PROMPT_DISABLED=1",
                                       "GH_NO_UPDATE_NOTIFIER=1",
                                       "GH_SPINNER_DISABLED=1",
                                       "NO_COLOR=1",
                                       "CLICOLOR=0",
                                       "GH_PAGER=cat",
                                       "GIT_TERMINAL_PROMPT=0",
                                       NULL};

/* err NULL: its stderr goes to /dev/null */
static pid_t spawn(const char *const *argv, const char *const *env, int *out,
                   int *err) {
  CTUI_WM_SPAWN s = {.argv = argv,
                     .env = env,
                     .out = CTUI_WM_SPAWN_PIPE,
                     .err = err ? CTUI_WM_SPAWN_PIPE : CTUI_WM_SPAWN_NULL};
  CTUI_WM_PROC p;
  if (ctui_wm_spawn(&s, &p) != 0) {
    return -1;
  }
  *out = p.out;
  if (err) {
    *err = p.err;
  }
  return p.pid;
}

static int reap(pid_t pid) {
  int st;
  while (waitpid(pid, &st, 0) < 0) {
    if (errno != EINTR) {
      return -1;
    }
  }
  return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static void unwatch(CTUI_WM_GIT_JOB *j) {
  if (j->w) {
    ctui_io_unwatch(j->w);
    j->w = NULL;
  }
  if (j->ew) {
    ctui_io_unwatch(j->ew);
    j->ew = NULL;
  }
  if (j->fd >= 0) {
    close(j->fd);
    j->fd = -1;
  }
  if (j->err_fd >= 0) {
    close(j->err_fd);
    j->err_fd = -1;
  }
}

static void finish(CTUI_WM_GIT_JOB *j) {
  unwatch(j);
  j->status = reap(j->pid);
  j->pid = 0;
  while (j->err_len &&
         (j->err[j->err_len - 1] == '\n' || j->err[j->err_len - 1] == ' ')) {
    j->err[--j->err_len] = '\0';
  }
  ctui_logf(E_DBG, "[CTUI_WM:GIT] job done: status %d, %zu bytes left%s",
            j->status, j->out.len, j->cut ? " (cut)" : "");
  if (j->on_done) {
    j->on_done(j);
  }
}

static void no_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)self;
  (void)comp;
}

static int on_out(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  CTUI_WM_GIT_JOB *j = self->widget_data;
  char buf[65536];
  ssize_t r = read(j->fd, buf, sizeof buf);
  if (r < 0 && (errno == EINTR || errno == EAGAIN)) {
    return 0;
  }
  if (r <= 0) {
    ctui_io_unwatch(j->w);
    j->w = NULL;
    close(j->fd);
    j->fd = -1;
    if (j->err_fd < 0) {
      finish(j);
    }
    return 1;
  }
  if (j->out_max && j->out.len + (size_t)r > j->out_max) {
    ctui_wm_buf_add(&j->out, buf, j->out_max - j->out.len);
    j->cut = 1;
    kill(j->pid, SIGTERM); /* its stderr ends too: then it's done */
    ctui_io_unwatch(j->w);
    j->w = NULL;
    close(j->fd);
    j->fd = -1;
    if (j->err_fd < 0) {
      finish(j);
    }
    return 1;
  }
  ctui_wm_buf_add(&j->out, buf, r);
  if (j->on_data) {
    j->on_data(j);
  }
  return 1;
}

/* the last bytes of stderr kept in j->tail */
static void tail_add(CTUI_WM_GIT_JOB *j, const char *buf, size_t n) {
  size_t cap = sizeof j->tail - 1;
  if (n >= cap) {
    memcpy(j->tail, buf + n - cap, cap);
    j->tail_len = cap;
  } else {
    size_t keep = j->tail_len + n > cap ? cap - n : j->tail_len;
    memmove(j->tail, j->tail + j->tail_len - keep, keep);
    memcpy(j->tail + keep, buf, n);
    j->tail_len = keep + n;
  }
  j->tail[j->tail_len] = '\0';
}

static int on_err(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  CTUI_WM_GIT_JOB *j = self->widget_data;
  char buf[4096];
  ssize_t r = read(j->err_fd, buf, sizeof buf);
  if (r < 0 && (errno == EINTR || errno == EAGAIN)) {
    return 0;
  }
  if (r <= 0) {
    ctui_io_unwatch(j->ew);
    j->ew = NULL;
    close(j->err_fd);
    j->err_fd = -1;
    if (j->fd < 0) {
      finish(j);
      return 1;
    }
    return 0;
  }
  size_t room = sizeof j->err - 1 - j->err_len;
  size_t n = (size_t)r < room ? (size_t)r : room;
  memcpy(j->err + j->err_len, buf, n);
  j->err_len += n;
  j->err[j->err_len] = '\0';
  tail_add(j, buf, (size_t)r);
  if (j->on_err) {
    j->on_err(j);
    return 1;
  }
  return 0;
}

static void job_reset(CTUI_WM_GIT_JOB *j) {
  ctui_wm_git_kill(j);
  ctui_wm_git_clear(j);
  j->err_len = j->tail_len = 0;
  j->err[0] = j->tail[0] = '\0';
  j->cut = 0;
  j->status = -1;
  j->fd = j->err_fd = -1;
}

/* argv started as j, its output watched */
static int job_spawn(CTUI_WM_GIT_JOB *j, const char *const *argv,
                     const char *const *env) {
  pid_t pid = spawn(argv, env, &j->fd, &j->err_fd);
  if (pid < 0) {
    if (errno == ENOENT) {
      snprintf(j->err, sizeof j->err, "%s isn't installed", argv[0]);
    } else {
      snprintf(j->err, sizeof j->err, "can't run %s: %s", argv[0],
               strerror(errno));
    }
    ctui_logf(E_ERR, "[CTUI_WM:GIT] %s", j->err);
    j->fd = j->err_fd = -1;
    return -1;
  }
  j->pid = pid;
  /* read only when select() says so, but never block the loop if not */
  fcntl(j->fd, F_SETFL, fcntl(j->fd, F_GETFL) | O_NONBLOCK);
  fcntl(j->err_fd, F_SETFL, fcntl(j->err_fd, F_GETFL) | O_NONBLOCK);
  j->self = ctui_widget_make(0, 0, 0, 0, j, no_render, NULL);
  j->w = ctui_io_watch(j->fd, CTUI_IO_READ, &j->self, on_out);
  j->ew = ctui_io_watch(j->err_fd, CTUI_IO_READ, &j->self, on_err);
  return 0;
}

int ctui_wm_git_start(CTUI_WM_GIT_JOB *j, const char *repo,
                      const char *const *args) {
  job_reset(j);
  const char *argv[ARGS];
  if (argv_make(repo, args, argv) != 0) {
    snprintf(j->err, sizeof j->err, "too many arguments");
    return -1;
  }
  if (job_spawn(j, argv, g_git_env) != 0) {
    return -1;
  }
  ctui_logf(E_DBG, "[CTUI_WM:GIT] %s: git %s%s (pid %d)", repo ? repo : ".",
            args[0], args[1] ? " ..." : "", (int)j->pid);
  return 0;
}

int ctui_wm_gh_start(CTUI_WM_GIT_JOB *j, const char *const *args) {
  job_reset(j);
  const char *argv[ARGS];
  int n = 0;
  argv[n++] = "gh";
  for (int i = 0; args[i]; i++) {
    if (n == ARGS - 1) {
      snprintf(j->err, sizeof j->err, "too many arguments");
      return -1;
    }
    argv[n++] = args[i];
  }
  argv[n] = NULL;
  if (job_spawn(j, argv, g_gh_env) != 0) {
    return -1;
  }
  ctui_logf(E_DBG, "[CTUI_WM:GIT] gh %s%s (pid %d)", args[0] ? args[0] : "",
            args[0] && args[1] ? " ..." : "", (int)j->pid);
  return 0;
}

void ctui_wm_git_pause(CTUI_WM_GIT_JOB *j, int paused) {
  if (j->w) {
    ctui_io_set_events(j->w, paused ? 0 : CTUI_IO_READ);
  }
}

void ctui_wm_git_kill(CTUI_WM_GIT_JOB *j) {
  if (j->pid <= 0) {
    return;
  }
  kill(j->pid, SIGTERM);
  unwatch(j);
  reap(j->pid);
  j->pid = 0;
}

void ctui_wm_git_take(CTUI_WM_GIT_JOB *j, size_t n) {
  if (n >= j->out.len) {
    j->out.len = 0;
  } else {
    memmove(j->out.s, j->out.s + n, j->out.len - n);
    j->out.len -= n;
  }
  if (j->out.s) {
    j->out.s[j->out.len] = '\0';
  }
}

void ctui_wm_git_clear(CTUI_WM_GIT_JOB *j) {
  free(j->out.s);
  j->out = (CTUI_WM_BUF){0};
}

int ctui_wm_git_run(const char *repo, const char *const *args,
                    CTUI_WM_BUF *out) {
  const char *argv[ARGS];
  if (argv_make(repo, args, argv) != 0) {
    return -1;
  }
  int fd;
  pid_t pid = spawn(argv, g_git_env, &fd, NULL);
  if (pid < 0) {
    return -1;
  }
  char buf[65536];
  ssize_t r;
  while ((r = read(fd, buf, sizeof buf)) != 0) {
    if (r < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }
    ctui_wm_buf_add(out, buf, r);
  }
  close(fd);
  if (!out->s) {
    ctui_wm_buf_add(out, "", 0);
  }
  return reap(pid);
}
