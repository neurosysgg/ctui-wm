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
    K_SIGACTION old = {{0}};
    K_SIGACTION dfl = {{0}};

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
  int saved_errno = errno;
  (void)!write(report, &saved_errno, sizeof saved_errno);
  _exit(127);
}

/* fd moved to HIGH_FD or above (close-on-exec), so the dup2()s onto 0-3
 * can't overwrite it; -1 stays -1 */
static int lift(int fd) {
  return fd < 0 || fd >= HIGH_FD ? fd : fcntl(fd, F_DUPFD_CLOEXEC, HIGH_FD);
}

/* the child's side: src[i] becomes fd i (-1: left as it is) */
static _Noreturn void child(const CTUI_WM_SPAWN *spawn, int src[3], int report,
                            pid_t parent) {
  sigset_t none;
  sigemptyset(&none);
  sigprocmask(SIG_SETMASK, &none, NULL);

  if (spawn->flags & CTUI_WM_SPAWN_DETACH) {
    setsid();
    pid_t pid = fork();

    if (pid < 0) {
      fail(report);
    }

    if (pid > 0) {
      _exit(0);
    }
  }

  else if (spawn->flags & CTUI_WM_SPAWN_SESSION) {
    setsid();
  }

  else if (spawn->flags & CTUI_WM_SPAWN_GROUP) {
    setpgid(0, 0);
  }

  if ((spawn->flags & (CTUI_WM_SPAWN_TIED | CTUI_WM_SPAWN_DETACH)) ==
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
  int pass = spawn->pass_fd > 2 ? lift(spawn->pass_fd) : -1;

  if (spawn->pass_fd > 2 && pass < 0) {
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

  if (spawn->err == CTUI_WM_SPAWN_OUT) {
    dup2(1, 2);
  }

  if (pass >= 0 && dup2(pass, 3) < 0) {
    fail(report);
  }

  if (spawn->cwd) {
    const char *home = getenv("HOME");
    if (strcmp(spawn->cwd, "~") != 0) {
      if (chdir(spawn->cwd) != 0) {
        fail(report);
      }
    }

    else if (!home || chdir(home) != 0) {
      (void)!chdir("/");
    }
  }

  if (spawn->envp) {
    environ = (char **)spawn->envp; /* a plain store: fine after a fork */
  }

  for (int i = 0; spawn->env && spawn->env[i]; i++) {
    if (strchr(spawn->env[i], '=')) {
      putenv((char *)spawn->env[i]);
    }

    else {
      unsetenv(spawn->env[i]);
    }
  }

  unsigned first = pass >= 0 ? 4 : 3;
  if (!spawn->argv) {
    /* the report pipe goes too: the parent's wait is over */
    ctui_wm_close_range(first, ~0U, 0);
    _exit(spawn->fn(spawn->arg));
  }

  /* close-on-exec rather than closed: the report pipe stays until the
   * exec, which closes it (success) or fail() writes to it */
  ctui_wm_close_range(first, ~0U, CLOSE_RANGE_CLOEXEC);
  ctui_wm_spawn_exec(spawn->argv);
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

int ctui_wm_spawn(const CTUI_WM_SPAWN *spawn, CTUI_WM_PROC *proc) {
  *proc = (CTUI_WM_PROC){.pidfd = -1, .in = -1, .out = -1, .err = -1};
  if (!spawn->argv && !spawn->fn) {
    errno = EINVAL;
    return -1;
  }

  /* pipes[i]: [0] read, [1] write; stdin's is read by the child */
  int pipes[3][2] = {{-1, -1}, {-1, -1}, {-1, -1}};
  int report[2] = {-1, -1};
  CTUI_WM_SPAWN_IO io[3] = {spawn->in, spawn->out, spawn->err};
  int null = -1;
  int child_err = 0;

  for (int i = 0; i < 3 && !child_err; i++) {
    if (io[i] == CTUI_WM_SPAWN_PIPE && pipe2(pipes[i], O_CLOEXEC) != 0) {
      child_err = errno;
    }

    else if (io[i] == CTUI_WM_SPAWN_NULL && null < 0 &&
             (null = open("/dev/null", O_RDWR | O_CLOEXEC)) < 0) {
      child_err = errno;
    }
  }

  if (!child_err && pipe2(report, O_CLOEXEC) != 0) {
    child_err = errno;
  }

  pid_t parent = getpid();
  pid_t pid = child_err ? -1 : fork();

  if (pid == 0) {
    int src[3];
    for (int i = 0; i < 3; i++) {
      src[i] = io[i] == CTUI_WM_SPAWN_PIPE   ? pipes[i][i == 0 ? 0 : 1]
               : io[i] == CTUI_WM_SPAWN_NULL ? null
                                             : -1;
    }

    child(spawn, src, report[1], parent);
  }

  if (pid < 0 && !child_err) {
    child_err = errno;
  }

  /* the child's ends, which only it keeps */
  for (int i = 0; i < 3; i++) {
    close_fd(&pipes[i][i == 0 ? 0 : 1]);
  }

  close_fd(&null);
  close_fd(&report[1]);

  if (!child_err) {
    /* EOF once it exec'd (or its fn runs); an errno if it couldn't */
    int why = 0;
    ssize_t got;

    while ((got = read(report[0], &why, sizeof why)) < 0 && errno == EINTR) {
    }

    int status;
    if (spawn->flags & CTUI_WM_SPAWN_DETACH) {
      reap(pid, &status); /* the middle one: the grandchild is on its own */
    }

    else if (got == (ssize_t)sizeof why) {
      reap(pid, &status);
    }

    child_err = got == (ssize_t)sizeof why ? (why ? why : EIO) : 0;
  }

  close_fd(&report[0]);
  if (!child_err && !(spawn->flags & CTUI_WM_SPAWN_DETACH) &&
      (spawn->flags & CTUI_WM_SPAWN_PIDFD)) {
    /* not reaped yet: nothing between the fork and here waits */
    proc->pidfd = (int)syscall(SYS_pidfd_open, pid, 0);
    if (proc->pidfd < 0) {
      child_err = errno;
      kill(pid, SIGKILL);
      int status;
      reap(pid, &status);
    }
  }

  if (child_err) {
    for (int i = 0; i < 3; i++) {
      close_fd(&pipes[i][i == 0 ? 1 : 0]);
    }

    *proc = (CTUI_WM_PROC){.pidfd = -1, .in = -1, .out = -1, .err = -1};
    errno = child_err;
    return -1;
  }

  proc->pid = spawn->flags & CTUI_WM_SPAWN_DETACH ? 0 : pid;
  proc->group =
      (spawn->flags & (CTUI_WM_SPAWN_SESSION | CTUI_WM_SPAWN_GROUP)) != 0;
  proc->in = pipes[0][1];
  proc->out = pipes[1][0];
  proc->err = pipes[2][0];

  for (int i = 1; i < 3 && (spawn->flags & CTUI_WM_SPAWN_NONBLOCK); i++) {
    if (pipes[i][0] >= 0) {
      fcntl(pipes[i][0], F_SETFL, fcntl(pipes[i][0], F_GETFL) | O_NONBLOCK);
    }
  }

  return 0;
}

static long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

/* 1 once `proc` has exited (still to be reaped), 0 at the deadline */
static int exited_by(CTUI_WM_PROC *proc, long deadline) {
  if (proc->pidfd < 0) {
    proc->pidfd = (int)syscall(SYS_pidfd_open, proc->pid, 0);
  }

  for (;;) {
    long left = deadline - now_ms();
    if (proc->pidfd >= 0) {
      struct pollfd poll_fd = {.fd = proc->pidfd, .events = POLLIN};
      int ready = poll(&poll_fd, 1, left > 0 ? (int)left : 0);

      if (ready > 0) {
        return 1;
      }

      if (ready < 0 && errno == EINTR) {
        continue;
      }

      if (ready < 0) {
        return 1; /* no telling: the blocking wait decides */
      }
    }

    else {
      /* no pidfd (a seccomp'd sandbox): peek every 10 ms */
      siginfo_t info = {0};
      if (waitid(P_PID, (id_t)proc->pid, &info, WEXITED | WNOHANG | WNOWAIT) !=
              0 ||
          info.si_pid != 0) {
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

int ctui_wm_spawn_wait(CTUI_WM_PROC *proc, int timeout_ms) {
  close_fd(&proc->in);
  close_fd(&proc->out);
  close_fd(&proc->err);

  if (proc->pid <= 0) {
    close_fd(&proc->pidfd);
    return -1;
  }

  if (timeout_ms >= 0 && !exited_by(proc, now_ms() + timeout_ms)) {
    kill(proc->group ? -proc->pid : proc->pid, SIGKILL);
  }

  close_fd(&proc->pidfd);
  int status = 0;
  pid_t waited;

  while ((waited = waitpid(proc->pid, &status, 0)) < 0 && errno == EINTR) {
  }

  proc->pid = 0;
  if (waited < 0) {
    return -1;
  }

  return WIFEXITED(status)     ? WEXITSTATUS(status)
         : WIFSIGNALED(status) ? 128 + WTERMSIG(status)
                               : -1;
}

int ctui_wm_spawn_run(const char *const *argv, int timeout_ms) {
  CTUI_WM_SPAWN spawn = {.argv = argv};
  CTUI_WM_PROC proc;

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
    return -1;
  }

  return ctui_wm_spawn_wait(&proc, timeout_ms);
}
