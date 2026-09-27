/* ctui-git's git children: see gitrun.h */
#define _GNU_SOURCE

#include "gitrun.h"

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

/* err NULL: its stderr goes to /dev/null */
static pid_t spawn(const char *const *argv, int *out, int *err) {
  int po[2], pe[2] = {-1, -1};
  if (pipe2(po, O_CLOEXEC) != 0) {
    return -1;
  }
  if (err && pipe2(pe, O_CLOEXEC) != 0) {
    close(po[0]);
    close(po[1]);
    return -1;
  }
  pid_t pid = fork();
  if (pid == 0) {
    int null = open("/dev/null", O_RDWR);
    dup2(null, 0);
    dup2(po[1], 1);
    dup2(err ? pe[1] : null, 2);
    signal(SIGPIPE, SIG_DFL);
    setenv("GIT_OPTIONAL_LOCKS", "0", 1);
    setenv("GIT_TERMINAL_PROMPT", "0", 1);
    unsetenv("GIT_DIR");
    unsetenv("GIT_WORK_TREE");
    execvp("git", (char *const *)argv);
    _exit(127);
  }
  close(po[1]);
  if (err) {
    close(pe[1]);
  }
  if (pid < 0) {
    close(po[0]);
    if (err) {
      close(pe[0]);
    }
    return -1;
  }
  *out = po[0];
  if (err) {
    *err = pe[0];
  }
  return pid;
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
  while (j->err_len && (j->err[j->err_len - 1] == '\n' ||
                        j->err[j->err_len - 1] == ' ')) {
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
  return 0;
}

int ctui_wm_git_start(CTUI_WM_GIT_JOB *j, const char *repo,
                      const char *const *args) {
  ctui_wm_git_kill(j);
  ctui_wm_git_clear(j);
  j->err_len = 0;
  j->err[0] = '\0';
  j->cut = 0;
  j->status = -1;
  j->fd = j->err_fd = -1;
  const char *argv[ARGS];
  if (argv_make(repo, args, argv) != 0) {
    snprintf(j->err, sizeof j->err, "too many arguments");
    return -1;
  }
  pid_t pid = spawn(argv, &j->fd, &j->err_fd);
  if (pid < 0) {
    snprintf(j->err, sizeof j->err, "can't run git: %s", strerror(errno));
    ctui_logf(E_ERR, "[CTUI_WM:GIT] %s", j->err);
    j->fd = j->err_fd = -1;
    return -1;
  }
  j->pid = pid;
  j->self = ctui_widget_make(0, 0, 0, 0, j, no_render, NULL);
  j->w = ctui_io_watch(j->fd, CTUI_IO_READ, &j->self, on_out);
  j->ew = ctui_io_watch(j->err_fd, CTUI_IO_READ, &j->self, on_err);
  ctui_logf(E_DBG, "[CTUI_WM:GIT] %s: git %s%s (pid %d)", repo ? repo : ".",
            args[0], args[1] ? " ..." : "", (int)pid);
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
  pid_t pid = spawn(argv, &fd, NULL);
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
