/* fork, pipe2, prctl, pidfd_open are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "base/spawn.h"

#include "base/libc.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>

extern char **environ;
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* the child's fds while it sets itself up: above what it's given (0-3) */
#define HIGH_FD 4

/* the kernel's sigaction, all zeros = SIG_DFL with nothing else set on every
 * architecture (whatever its fields' order); big enough for any of them */
typedef struct {
  unsigned long words[8];
} K_SIGACTION;

static void defaults(void) {
  for (int sig = 1; sig < NSIG; sig++) {
    if (sig == SIGKILL || sig == SIGSTOP || signal(sig, SIG_DFL) != SIG_ERR) {
      continue;
    }
    /* the C library's reserved ones (glibc's 32-33, musl's 32-34) it won't
     * touch -- yet we can inherit them ignored (a Docker container's make
     * hands them on so), and an ignored signal stays ignored across exec:
     * put back to default through the kernel, only if they're ignored */
    K_SIGACTION old = {{0}}, dfl = {{0}};
    if (syscall(SYS_rt_sigaction, sig, NULL, &old, (size_t)_NSIG / 8) == 0 &&
        old.words[0] == (unsigned long)(uintptr_t)SIG_IGN) {
      syscall(SYS_rt_sigaction, sig, &dfl, NULL, (size_t)_NSIG / 8);
    }
  }
}

void ctui_wm_spawn_exec(const char *const *argv) {
  defaults();
  execvp(argv[0], (char *const *)argv);
}

/* tells the parent why we're giving up (errno), then gives up */
static _Noreturn void fail(int report) {
  int e = errno;
  (void)!write(report, &e, sizeof e);
  _exit(127);
}

/* fd moved to HIGH_FD or above (close-on-exec), so the dup2()s onto 0-3
 * can't overwrite it; -1 stays -1 */
static int lift(int fd) {
  return fd < 0 || fd >= HIGH_FD ? fd : fcntl(fd, F_DUPFD_CLOEXEC, HIGH_FD);
}

/* the child's side: src[i] becomes fd i (-1: left as it is) */
static _Noreturn void child(const CTUI_WM_SPAWN *s, int src[3], int report,
                            pid_t parent) {
  sigset_t none;
  sigemptyset(&none);
  sigprocmask(SIG_SETMASK, &none, NULL);
  if (s->flags & CTUI_WM_SPAWN_DETACH) {
    setsid();
    pid_t pid = fork();
    if (pid < 0) {
      fail(report);
    }
    if (pid > 0) {
      _exit(0);
    }
  } else if (s->flags & CTUI_WM_SPAWN_SESSION) {
    setsid();
  } else if (s->flags & CTUI_WM_SPAWN_GROUP) {
    setpgid(0, 0);
  }
  if ((s->flags & (CTUI_WM_SPAWN_TIED | CTUI_WM_SPAWN_DETACH)) ==
      CTUI_WM_SPAWN_TIED) {
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    if (getppid() != parent) {
      _exit(1); /* gone before the prctl() */
    }
  }
  int lifted = lift(report);
  if (lifted < 0) {
    fail(report); /* still where it was: nothing's been dup2()ed yet */
  }
  report = lifted;
  int pass = s->pass_fd > 2 ? lift(s->pass_fd) : -1;
  if (s->pass_fd > 2 && pass < 0) {
    fail(report);
  }
  for (int i = 0; i < 3; i++) {
    if (src[i] >= 0 && (src[i] = lift(src[i])) < 0) {
      fail(report);
    }
  }
  for (int i = 0; i < 3; i++) {
    if (src[i] >= 0 && dup2(src[i], i) < 0) {
      fail(report);
    }
  }
  if (s->err == CTUI_WM_SPAWN_OUT) {
    dup2(1, 2);
  }
  if (pass >= 0 && dup2(pass, 3) < 0) {
    fail(report);
  }
  if (s->cwd) {
    const char *home = getenv("HOME");
    if (strcmp(s->cwd, "~") != 0) {
      if (chdir(s->cwd) != 0) {
        fail(report);
      }
    } else if (!home || chdir(home) != 0) {
      (void)!chdir("/");
    }
  }
  if (s->envp) {
    environ = (char **)s->envp; /* a plain store: fine after a fork */
  }
  for (int i = 0; s->env && s->env[i]; i++) {
    if (strchr(s->env[i], '=')) {
      putenv((char *)s->env[i]);
    } else {
      unsetenv(s->env[i]);
    }
  }
  unsigned first = pass >= 0 ? 4 : 3;
  if (!s->argv) {
    /* the report pipe goes too: the parent's wait is over */
    ctui_wm_close_range(first, ~0U, 0);
    _exit(s->fn(s->arg));
  }
  /* close-on-exec rather than closed: the report pipe stays until the
   * exec, which closes it (success) or fail() writes to it */
  ctui_wm_close_range(first, ~0U, CLOSE_RANGE_CLOEXEC);
  ctui_wm_spawn_exec(s->argv);
  fail(report);
}

static void close_fd(int *fd) {
  if (*fd >= 0) {
    close(*fd);
    *fd = -1;
  }
}

static void reap(pid_t pid, int *status) {
  while (waitpid(pid, status, 0) < 0 && errno == EINTR) {
  }
}

int ctui_wm_spawn(const CTUI_WM_SPAWN *s, CTUI_WM_PROC *p) {
  *p = (CTUI_WM_PROC){.pidfd = -1, .in = -1, .out = -1, .err = -1};
  if (!s->argv && !s->fn) {
    errno = EINVAL;
    return -1;
  }
  /* pipes[i]: [0] read, [1] write; stdin's is read by the child */
  int pipes[3][2] = {{-1, -1}, {-1, -1}, {-1, -1}}, report[2] = {-1, -1};
  CTUI_WM_SPAWN_IO io[3] = {s->in, s->out, s->err};
  int null = -1, e = 0;
  for (int i = 0; i < 3 && !e; i++) {
    if (io[i] == CTUI_WM_SPAWN_PIPE && pipe2(pipes[i], O_CLOEXEC) != 0) {
      e = errno;
    } else if (io[i] == CTUI_WM_SPAWN_NULL && null < 0 &&
               (null = open("/dev/null", O_RDWR | O_CLOEXEC)) < 0) {
      e = errno;
    }
  }
  if (!e && pipe2(report, O_CLOEXEC) != 0) {
    e = errno;
  }
  pid_t parent = getpid(), pid = e ? -1 : fork();
  if (pid == 0) {
    int src[3];
    for (int i = 0; i < 3; i++) {
      src[i] = io[i] == CTUI_WM_SPAWN_PIPE   ? pipes[i][i == 0 ? 0 : 1]
               : io[i] == CTUI_WM_SPAWN_NULL ? null
                                             : -1;
    }
    child(s, src, report[1], parent);
  }
  if (pid < 0 && !e) {
    e = errno;
  }
  /* the child's ends, which only it keeps */
  for (int i = 0; i < 3; i++) {
    close_fd(&pipes[i][i == 0 ? 0 : 1]);
  }
  close_fd(&null);
  close_fd(&report[1]);
  if (!e) {
    /* EOF once it exec'd (or its fn runs); an errno if it couldn't */
    int why = 0;
    ssize_t got;
    while ((got = read(report[0], &why, sizeof why)) < 0 && errno == EINTR) {
    }
    int status;
    if (s->flags & CTUI_WM_SPAWN_DETACH) {
      reap(pid, &status); /* the middle one: the grandchild is on its own */
    } else if (got == (ssize_t)sizeof why) {
      reap(pid, &status);
    }
    e = got == (ssize_t)sizeof why ? (why ? why : EIO) : 0;
  }
  close_fd(&report[0]);
  if (!e && !(s->flags & CTUI_WM_SPAWN_DETACH) &&
      (s->flags & CTUI_WM_SPAWN_PIDFD)) {
    /* not reaped yet: nothing between the fork and here waits */
    p->pidfd = (int)syscall(SYS_pidfd_open, pid, 0);
    if (p->pidfd < 0) {
      e = errno;
      kill(pid, SIGKILL);
      int status;
      reap(pid, &status);
    }
  }
  if (e) {
    for (int i = 0; i < 3; i++) {
      close_fd(&pipes[i][i == 0 ? 1 : 0]);
    }
    *p = (CTUI_WM_PROC){.pidfd = -1, .in = -1, .out = -1, .err = -1};
    errno = e;
    return -1;
  }
  p->pid = s->flags & CTUI_WM_SPAWN_DETACH ? 0 : pid;
  p->group = (s->flags & (CTUI_WM_SPAWN_SESSION | CTUI_WM_SPAWN_GROUP)) != 0;
  p->in = pipes[0][1];
  p->out = pipes[1][0];
  p->err = pipes[2][0];
  for (int i = 1; i < 3 && (s->flags & CTUI_WM_SPAWN_NONBLOCK); i++) {
    if (pipes[i][0] >= 0) {
      fcntl(pipes[i][0], F_SETFL, fcntl(pipes[i][0], F_GETFL) | O_NONBLOCK);
    }
  }
  return 0;
}

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

/* 1 once p has exited (still to be reaped), 0 at the deadline */
static int exited_by(CTUI_WM_PROC *p, long deadline) {
  if (p->pidfd < 0) {
    p->pidfd = (int)syscall(SYS_pidfd_open, p->pid, 0);
  }
  for (;;) {
    long left = deadline - now_ms();
    if (p->pidfd >= 0) {
      struct pollfd pf = {.fd = p->pidfd, .events = POLLIN};
      int r = poll(&pf, 1, left > 0 ? (int)left : 0);
      if (r > 0) {
        return 1;
      }
      if (r < 0 && errno == EINTR) {
        continue;
      }
      if (r < 0) {
        return 1; /* no telling: the blocking wait decides */
      }
    } else {
      /* no pidfd (a seccomp'd sandbox): peek every 10 ms */
      siginfo_t si = {0};
      if (waitid(P_PID, (id_t)p->pid, &si, WEXITED | WNOHANG | WNOWAIT) != 0 ||
          si.si_pid != 0) {
        return 1;
      }
      if (left > 0) {
        nanosleep(&(struct timespec){.tv_nsec = 10 * 1000 * 1000}, NULL);
      }
    }
    if (left <= 0) {
      return 0;
    }
  }
}

int ctui_wm_spawn_wait(CTUI_WM_PROC *p, int timeout_ms) {
  close_fd(&p->in);
  close_fd(&p->out);
  close_fd(&p->err);
  if (p->pid <= 0) {
    close_fd(&p->pidfd);
    return -1;
  }
  if (timeout_ms >= 0 && !exited_by(p, now_ms() + timeout_ms)) {
    kill(p->group ? -p->pid : p->pid, SIGKILL);
  }
  close_fd(&p->pidfd);
  int status = 0;
  pid_t r;
  while ((r = waitpid(p->pid, &status, 0)) < 0 && errno == EINTR) {
  }
  p->pid = 0;
  if (r < 0) {
    return -1;
  }
  return WIFEXITED(status)     ? WEXITSTATUS(status)
         : WIFSIGNALED(status) ? 128 + WTERMSIG(status)
                               : -1;
}

int ctui_wm_spawn_run(const char *const *argv, int timeout_ms) {
  CTUI_WM_SPAWN s = {.argv = argv};
  CTUI_WM_PROC p;
  if (ctui_wm_spawn(&s, &p) != 0) {
    return -1;
  }
  return ctui_wm_spawn_wait(&p, timeout_ms);
}
