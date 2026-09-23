/* fork/pipe2/pidfd_open are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "run.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int ctui_wm_run_failed(int status, long lived_ms, const char *name,
                       const char *last, char *summary, size_t summary_cap,
                       char *body, size_t body_cap) {
  if (lived_ms >= CTUI_WM_RUN_QUICK_MS) {
    return 0;
  }
  int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  int sig = WIFSIGNALED(status) ? WTERMSIG(status) : 0;
  /* a crash, not someone stopping it */
  int crashed = sig == SIGSEGV || sig == SIGBUS || sig == SIGABRT ||
                sig == SIGFPE || sig == SIGILL;
  if (code <= 0 && !crashed) {
    return 0;
  }
  snprintf(summary, summary_cap, "Failed: %.80s%s", name,
           strlen(name) > 80 ? "\xe2\x80\xa6" : ""); /* … */
  char why[64];
  if (crashed) {
    snprintf(why, sizeof why, "crashed (%s)", sigabbrev_np(sig));
  } else if (code == 127 && !*last) {
    snprintf(why, sizeof why, "command not found");
  } else {
    snprintf(why, sizeof why, "exit status %d", code);
  }
  if (*last) {
    snprintf(body, body_cap, "%s\n(%s)", last, why);
  } else {
    snprintf(body, body_cap, "%c%s.", why[0] - 'a' + 'A', why + 1);
  }
  return 1;
}

static void notify(const char *summary, const char *body) {
  pid_t pid = fork();
  if (pid == 0) {
    execlp("notify-send", "notify-send", "-a", "ctui-wm", "-i", "dialog-error",
           summary, body, (char *)NULL);
    _exit(127);
  }
  if (pid > 0) {
    waitpid(pid, NULL, 0);
  }
}

/* the stderr lines going by: the last non-empty one */
typedef struct {
  char last[512];
  char part[512];
  size_t len;
} TAIL;

static void tail_add(TAIL *t, const char *buf, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (buf[i] == '\n' || buf[i] == '\r') {
      if (t->len) {
        memcpy(t->last, t->part, t->len);
        t->last[t->len] = '\0';
        t->len = 0;
      }
    } else if (t->len + 1 < sizeof t->part) {
      t->part[t->len++] = buf[i];
    }
  }
}

static const char *tail_get(TAIL *t) {
  if (t->len) { /* a last line without its newline */
    memcpy(t->last, t->part, t->len);
    t->last[t->len] = '\0';
  }
  return t->last;
}

/* passes on what's in the pipe; 0 at EOF */
static int forward(int fd, TAIL *t) {
  char buf[4096];
  for (;;) {
    ssize_t got = read(fd, buf, sizeof buf);
    if (got > 0) {
      tail_add(t, buf, (size_t)got);
      for (ssize_t off = 0; off < got;) {
        ssize_t w = write(2, buf + off, (size_t)(got - off));
        if (w <= 0 && errno != EINTR) {
          break; /* our stderr's gone: keep reading anyway */
        }
        off += w > 0 ? w : 0;
      }
    } else if (got == 0) {
      return 0;
    } else if (errno != EINTR) {
      return errno == EAGAIN ? 1 : 0;
    }
  }
}

/* the command exited: reaps it, and a note if it failed quickly */
static void exit_seen(pid_t pid, int *status, long started, const char *name,
                      TAIL *tail) {
  while (waitpid(pid, status, 0) < 0 && errno == EINTR) {
  }
  char summary[256], body[1024];
  if (ctui_wm_run_failed(*status, now_ms() - started, name, tail_get(tail),
                         summary, sizeof summary, body, sizeof body)) {
    notify(summary, body);
  }
}

int ctui_wm_run_main(int argc, char **argv) {
  const char *name = NULL;
  int i = 0;
  for (; i < argc && strcmp(argv[i], "--") != 0; i++) {
    if (strncmp(argv[i], "--name=", 7) == 0) {
      name = argv[i] + 7;
    } else {
      fprintf(stderr, "usage: ctui-wm run [--name=NAME] -- COMMAND...\n");
      return 2;
    }
  }
  if (i + 1 >= argc) {
    fprintf(stderr, "usage: ctui-wm run [--name=NAME] -- COMMAND...\n");
    return 2;
  }
  char **cmd = argv + i + 1;
  name = name && *name ? name : cmd[0];

  int p[2];
  if (pipe2(p, O_CLOEXEC) != 0) {
    execvp(cmd[0], cmd);
    return 127;
  }
  long started = now_ms();
  pid_t pid = fork();
  if (pid == 0) {
    dup2(p[1], 2);
    execvp(cmd[0], cmd);
    fprintf(stderr, "%s: %s\n", cmd[0], strerror(errno));
    _exit(127);
  }
  close(p[1]);
  if (pid < 0) {
    close(p[0]);
    return 127;
  }
  fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) | O_NONBLOCK);
  /* readable once the command exits, even while something it started
   * keeps the pipe open */
  int pidfd = (int)syscall(SYS_pidfd_open, pid, 0);

  TAIL tail = {0};
  int piped = 1, exited = 0, status = 0;
  while (piped) {
    struct pollfd pf[2] = {{.fd = p[0], .events = POLLIN},
                           {.fd = pidfd, .events = POLLIN}};
    int n = !exited && pidfd >= 0 ? 2 : 1;
    if (poll(pf, (nfds_t)n, -1) < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }
    if (pf[0].revents) {
      piped = forward(p[0], &tail);
    }
    if (n == 2 && pf[1].revents) {
      if (piped) {
        piped = forward(p[0], &tail); /* what it wrote just before */
      }
      exit_seen(pid, &status, started, name, &tail);
      exited = 1;
    }
  }
  if (!exited) { /* no pidfd: the exit only shows after EOF */
    exit_seen(pid, &status, started, name, &tail);
  }
  close(p[0]);
  if (pidfd >= 0) {
    close(pidfd);
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
