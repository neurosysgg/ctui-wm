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
  int count = 0;
  argv[count++] = "git";
  argv[count++] = "-c";
  argv[count++] = "color.ui=never";
  argv[count++] = "-c";
  argv[count++] = "core.quotepath=false";
  argv[count++] = "--no-pager";

  if (repo) {
    argv[count++] = "-C";
    argv[count++] = repo;
  }

  for (int i = 0; args[i]; i++) {
    if (count == ARGS - 1) {
      return -1;
    }

    argv[count++] = args[i];
  }

  argv[count] = NULL;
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
  CTUI_WM_SPAWN spawn = {.argv = argv,
                         .env = env,
                         .out = CTUI_WM_SPAWN_PIPE,
                         .err = err ? CTUI_WM_SPAWN_PIPE : CTUI_WM_SPAWN_NULL};
  CTUI_WM_PROC proc;

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
    return -1;
  }

  *out = proc.out;
  if (err) {
    *err = proc.err;
  }

  return proc.pid;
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

static void unwatch(CTUI_WM_GIT_JOB *job) {
  if (job->w) {
    ctui_io_unwatch(job->w);
    job->w = NULL;
  }

  if (job->ew) {
    ctui_io_unwatch(job->ew);
    job->ew = NULL;
  }

  if (job->fd >= 0) {
    close(job->fd);
    job->fd = -1;
  }

  if (job->err_fd >= 0) {
    close(job->err_fd);
    job->err_fd = -1;
  }
}

static void finish(CTUI_WM_GIT_JOB *job) {
  unwatch(job);
  job->status = reap(job->pid);
  job->pid = 0;

  while (job->err_len && (job->err[job->err_len - 1] == '\n' ||
                          job->err[job->err_len - 1] == ' ')) {
    job->err[--job->err_len] = '\0';
  }

  ctui_logf(E_DBG, "[CTUI_WM:GIT] job done: status %d, %zu bytes left%s",
            job->status, job->out.len, job->cut ? " (cut)" : "");
  if (job->on_done) {
    job->on_done(job);
  }
}

static void no_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)self;
  (void)comp;
}

static int on_out(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_GIT_JOB *job = self->widget_data;
  char buf[65536];
  ssize_t got = read(job->fd, buf, sizeof buf);

  if (got < 0 && (errno == EINTR || errno == EAGAIN)) {
    return 0;
  }

  if (got <= 0) {
    ctui_io_unwatch(job->w);
    job->w = NULL;
    close(job->fd);
    job->fd = -1;

    if (job->err_fd < 0) {
      finish(job);
    }

    return 1;
  }

  if (job->out_max && job->out.len + (size_t)got > job->out_max) {
    ctui_buf_add(&job->out, buf, job->out_max - job->out.len);
    job->cut = 1;
    kill(job->pid, SIGTERM); /* its stderr ends too: then it's done */
    ctui_io_unwatch(job->w);
    job->w = NULL;
    close(job->fd);
    job->fd = -1;

    if (job->err_fd < 0) {
      finish(job);
    }

    return 1;
  }

  ctui_buf_add(&job->out, buf, got);
  if (job->on_data) {
    job->on_data(job);
  }

  return 1;
}

/* the last bytes of stderr kept in job->tail */
static void tail_add(CTUI_WM_GIT_JOB *job, const char *buf, size_t len) {
  size_t cap = sizeof job->tail - 1;
  if (len >= cap) {
    memcpy(job->tail, buf + len - cap, cap);
    job->tail_len = cap;
  }

  else {
    size_t keep = job->tail_len + len > cap ? cap - len : job->tail_len;
    memmove(job->tail, job->tail + job->tail_len - keep, keep);
    memcpy(job->tail + keep, buf, len);
    job->tail_len = keep + len;
  }

  job->tail[job->tail_len] = '\0';
}

static int on_err(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_GIT_JOB *job = self->widget_data;
  char buf[4096];
  ssize_t got = read(job->err_fd, buf, sizeof buf);

  if (got < 0 && (errno == EINTR || errno == EAGAIN)) {
    return 0;
  }

  if (got <= 0) {
    ctui_io_unwatch(job->ew);
    job->ew = NULL;
    close(job->err_fd);
    job->err_fd = -1;

    if (job->fd < 0) {
      finish(job);
      return 1;
    }

    return 0;
  }

  size_t room = sizeof job->err - 1 - job->err_len;
  size_t len = (size_t)got < room ? (size_t)got : room;

  memcpy(job->err + job->err_len, buf, len);
  job->err_len += len;
  job->err[job->err_len] = '\0';
  tail_add(job, buf, (size_t)got);

  if (job->on_err) {
    job->on_err(job);
    return 1;
  }

  return 0;
}

static void job_reset(CTUI_WM_GIT_JOB *job) {
  ctui_wm_git_kill(job);
  ctui_wm_git_clear(job);
  job->err_len = job->tail_len = 0;
  job->err[0] = job->tail[0] = '\0';
  job->cut = 0;
  job->status = -1;
  job->fd = job->err_fd = -1;
}

/* argv started as `job`, its output watched */
static int job_spawn(CTUI_WM_GIT_JOB *job, const char *const *argv,
                     const char *const *env) {
  pid_t pid = spawn(argv, env, &job->fd, &job->err_fd);
  if (pid < 0) {
    if (errno == ENOENT) {
      snprintf(job->err, sizeof job->err, "%s isn't installed", argv[0]);
    }

    else {
      snprintf(job->err, sizeof job->err, "can't run %s: %s", argv[0],
               strerror(errno));
    }

    ctui_logf(E_ERR, "[CTUI_WM:GIT] %s", job->err);
    job->fd = job->err_fd = -1;
    return -1;
  }

  job->pid = pid;
  /* read only when select() says so, but never block the loop if not */
  fcntl(job->fd, F_SETFL, fcntl(job->fd, F_GETFL) | O_NONBLOCK);
  fcntl(job->err_fd, F_SETFL, fcntl(job->err_fd, F_GETFL) | O_NONBLOCK);
  job->self = ctui_widget_make(0, 0, 0, 0, job, no_render, NULL);
  job->w = ctui_io_watch(job->fd, CTUI_IO_READ, &job->self, on_out);
  job->ew = ctui_io_watch(job->err_fd, CTUI_IO_READ, &job->self, on_err);

  return 0;
}

int ctui_wm_git_start(CTUI_WM_GIT_JOB *job, const char *repo,
                      const char *const *args) {
  job_reset(job);
  const char *argv[ARGS];

  if (argv_make(repo, args, argv) != 0) {
    snprintf(job->err, sizeof job->err, "too many arguments");
    return -1;
  }

  if (job_spawn(job, argv, g_git_env) != 0) {
    return -1;
  }

  ctui_logf(E_DBG, "[CTUI_WM:GIT] %s: git %s%s (pid %d)", repo ? repo : ".",
            args[0], args[1] ? " ..." : "", (int)job->pid);
  return 0;
}

int ctui_wm_gh_start(CTUI_WM_GIT_JOB *job, const char *const *args) {
  job_reset(job);
  const char *argv[ARGS];
  int count = 0;

  argv[count++] = "gh";
  for (int i = 0; args[i]; i++) {
    if (count == ARGS - 1) {
      snprintf(job->err, sizeof job->err, "too many arguments");
      return -1;
    }

    argv[count++] = args[i];
  }

  argv[count] = NULL;
  if (job_spawn(job, argv, g_gh_env) != 0) {
    return -1;
  }

  ctui_logf(E_DBG, "[CTUI_WM:GIT] gh %s%s (pid %d)", args[0] ? args[0] : "",
            args[0] && args[1] ? " ..." : "", (int)job->pid);
  return 0;
}

void ctui_wm_git_pause(CTUI_WM_GIT_JOB *job, int paused) {
  if (job->w) {
    ctui_io_set_events(job->w, paused ? 0 : CTUI_IO_READ);
  }
}

void ctui_wm_git_kill(CTUI_WM_GIT_JOB *job) {
  if (job->pid <= 0) {
    return;
  }

  kill(job->pid, SIGTERM);
  unwatch(job);
  reap(job->pid);
  job->pid = 0;
}

void ctui_wm_git_take(CTUI_WM_GIT_JOB *job, size_t count) {
  if (count >= job->out.len) {
    job->out.len = 0;
  }

  else {
    memmove(job->out.s, job->out.s + count, job->out.len - count);
    job->out.len -= count;
  }

  if (job->out.s) {
    job->out.s[job->out.len] = '\0';
  }
}

void ctui_wm_git_clear(CTUI_WM_GIT_JOB *job) {
  free(job->out.s);
  job->out = (CTUI_BUF){0};
}

int ctui_wm_git_run(const char *repo, const char *const *args, CTUI_BUF *out) {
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
  ssize_t got;

  while ((got = read(fd, buf, sizeof buf)) != 0) {
    if (got < 0) {
      if (errno == EINTR) {
        continue;
      }

      break;
    }

    ctui_buf_add(out, buf, got);
  }

  close(fd);
  if (!out->s) {
    ctui_buf_add(out, "", 0);
  }

  return reap(pid);
}
