/* base/spawn: stdio wiring, the exec errno coming back, cwd and env, what
 * the child inherits (fds, signal mask and dispositions), fn children,
 * detached ones, pidfds and the timed wait. */
/* mkdtemp/setenv/pipe2 are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "base/spawn.h"

#include "ctui.h"
#include "ctui_test.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static char g_dir[] = "/tmp/ctui-wm-spawn-XXXXXX";

static long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

/* an fd of ours without close-on-exec, at a known number: 50 */
static void leak_fd(void) {
  int fd = open("/dev/null", O_RDONLY);
  if (fd >= 0) {
    dup2(fd, 50);
    close(fd);
  }
}

/* everything fd has until EOF, into buf */
static void slurp(int fd, char *buf, size_t cap) {
  size_t len = 0;
  for (;;) {
    ssize_t got = read(fd, buf + len, cap - 1 - len);
    if (got < 0 && errno == EINTR) {
      continue;
    }

    if (got <= 0 || (len += (size_t)got) == cap - 1) {
      break;
    }
  }

  buf[len] = '\0';
}

/* `spawn`'s stdout (spawn->out is set to a pipe) and its exit status in *rc */
static int output(CTUI_WM_SPAWN *spawn, char *buf, size_t cap, int *rc) {
  CTUI_WM_PROC proc;
  spawn->out = CTUI_WM_SPAWN_PIPE;

  if (ctui_wm_spawn(spawn, &proc) != 0) {
    buf[0] = '\0';
    return -1;
  }

  slurp(proc.out, buf, cap);
  *rc = ctui_wm_spawn_wait(&proc, -1);
  return 0;
}

static void test_stdio(void) {
  char buf[256];
  int rc = -1;
  CTUI_WM_SPAWN spawn = {.argv = (const char *[]){"echo", "hi", NULL}};

  CTUI_TEST_ASSERT(output(&spawn, buf, sizeof buf, &rc) == 0 &&
                       strcmp(buf, "hi\n") == 0 && rc == 0,
                   "stdout on a pipe (%s, %d)", buf, rc);

  spawn = (CTUI_WM_SPAWN){
      .argv = (const char *[]){"sh", "-c", "echo a; echo b >&2", NULL},
      .err = CTUI_WM_SPAWN_OUT};
  CTUI_TEST_ASSERT(output(&spawn, buf, sizeof buf, &rc) == 0 &&
                       strcmp(buf, "a\nb\n") == 0,
                   "err OUT: stderr joins stdout (%s)", buf);

  CTUI_WM_PROC proc;
  spawn = (CTUI_WM_SPAWN){
      .argv = (const char *[]){"sh", "-c", "echo a; echo b >&2", NULL},
      .out = CTUI_WM_SPAWN_PIPE,
      .err = CTUI_WM_SPAWN_PIPE};
  char err[64];

  CTUI_TEST_ASSERT(ctui_wm_spawn(&spawn, &proc) == 0 && proc.in < 0 &&
                       proc.out >= 0 && proc.err >= 0,
                   "out and err on pipes of their own");
  slurp(proc.out, buf, sizeof buf);
  slurp(proc.err, err, sizeof err);
  CTUI_TEST_ASSERT(strcmp(buf, "a\n") == 0 && strcmp(err, "b\n") == 0,
                   "each on its own pipe (%s / %s)", buf, err);
  CTUI_TEST_ASSERT(ctui_wm_spawn_wait(&proc, -1) == 0 && proc.out < 0 &&
                       proc.err < 0,
                   "the wait closes them");

  spawn = (CTUI_WM_SPAWN){.argv = (const char *[]){"cat", NULL},
                          .in = CTUI_WM_SPAWN_PIPE,
                          .out = CTUI_WM_SPAWN_PIPE};
  ctui_wm_spawn(&spawn, &proc);
  (void)!write(proc.in, "fed", 3);
  close(proc.in);
  proc.in = -1;
  slurp(proc.out, buf, sizeof buf);
  CTUI_TEST_ASSERT(strcmp(buf, "fed") == 0 &&
                       ctui_wm_spawn_wait(&proc, -1) == 0,
                   "stdin on a pipe (%s)", buf);

  spawn = (CTUI_WM_SPAWN){.argv = (const char *[]){"cat", NULL}};
  CTUI_TEST_ASSERT(output(&spawn, buf, sizeof buf, &rc) == 0 && !buf[0] &&
                       rc == 0,
                   "stdin defaults to /dev/null: cat ends at once");

  spawn = (CTUI_WM_SPAWN){.argv = (const char *[]){"sleep", "1", NULL},
                          .out = CTUI_WM_SPAWN_PIPE,
                          .flags = CTUI_WM_SPAWN_NONBLOCK};
  ctui_wm_spawn(&spawn, &proc);
  CTUI_TEST_ASSERT(read(proc.out, buf, 1) < 0 && errno == EAGAIN,
                   "NONBLOCK: our reading end doesn't block");

  if (proc.pid > 0) {
    kill(proc.pid, SIGTERM);
  }

  CTUI_TEST_ASSERT(ctui_wm_spawn_wait(&proc, -1) == 128 + SIGTERM,
                   "a signal's end is 128 + it");
}

static void test_failures(void) {
  CTUI_WM_PROC proc = {.out = 5};
  CTUI_WM_SPAWN spawn = {.argv =
                             (const char *[]){"ctui-wm-no-such-program", NULL},
                         .out = CTUI_WM_SPAWN_PIPE};

  errno = 0;
  CTUI_TEST_ASSERT(ctui_wm_spawn(&spawn, &proc) == -1 && errno == ENOENT &&
                       proc.pid == 0 && proc.out == -1 && proc.pidfd == -1,
                   "not installed: -1 with the child's ENOENT (%s)",
                   strerror(errno));

  spawn = (CTUI_WM_SPAWN){.argv = (const char *[]){"true", NULL},
                          .cwd = "/nonexistent/ctui-wm"};
  errno = 0;
  CTUI_TEST_ASSERT(ctui_wm_spawn(&spawn, &proc) == -1 && errno == ENOENT,
                   "a cwd it can't enter: -1 too");

  const char *missing[] = {"ctui-wm-no-such-program", NULL};
  errno = 0;
  CTUI_TEST_ASSERT(ctui_wm_spawn_run(missing, -1) == -1 && errno == ENOENT,
                   "spawn_run: -1 and ENOENT");
  CTUI_TEST_ASSERT(ctui_wm_spawn_run((const char *[]){"true", NULL}, -1) == 0 &&
                       ctui_wm_spawn_run((const char *[]){"false", NULL}, -1) ==
                           1,
                   "spawn_run: the exit status");
  CTUI_TEST_ASSERT(ctui_wm_spawn_wait(&proc, -1) == -1,
                   "waiting for nothing: -1");
}

static void test_cwd_env(void) {
  char buf[4200];
  char want[4200];
  int rc;
  CTUI_WM_SPAWN spawn = {.argv = (const char *[]){"pwd", NULL}, .cwd = g_dir};

  output(&spawn, buf, sizeof buf, &rc);
  snprintf(want, sizeof want, "%s\n", g_dir);
  CTUI_TEST_ASSERT(strcmp(buf, want) == 0, "cwd (%s)", buf);

  const char *was = getenv("HOME");
  char *home = was ? strdup(was) : NULL;

  setenv("HOME", g_dir, 1);
  spawn = (CTUI_WM_SPAWN){.argv = (const char *[]){"pwd", NULL}, .cwd = "~"};
  output(&spawn, buf, sizeof buf, &rc);
  CTUI_TEST_ASSERT(strcmp(buf, want) == 0, "cwd ~: $HOME (%s)", buf);
  setenv("HOME", "/nonexistent/ctui-wm", 1);
  output(&spawn, buf, sizeof buf, &rc);
  CTUI_TEST_ASSERT(strcmp(buf, "/\n") == 0, "a $HOME that's gone: / (%s)", buf);

  spawn = (CTUI_WM_SPAWN){
      .argv = (const char *[]){"sh", "-c", "echo \"$CTUI_WM_T-${HOME-none}\"",
                               NULL},
      .env = (const char *[]){"CTUI_WM_T=set", "HOME", NULL}};
  output(&spawn, buf, sizeof buf, &rc);
  CTUI_TEST_ASSERT(strcmp(buf, "set-none\n") == 0,
                   "env: K=V sets, K unsets (%s)", buf);
  CTUI_TEST_ASSERT(!getenv("CTUI_WM_T") && getenv("HOME"),
                   "... in the child only");
  spawn = (CTUI_WM_SPAWN){
      .argv = (const char *[]){"/bin/sh", "-c", "env | sort", NULL},
      .envp = (const char *[]){"B=2", "A=1", NULL},
      .env = (const char *[]){"C=3", "B", NULL}};
  output(&spawn, buf, sizeof buf, &rc);
  CTUI_TEST_ASSERT(!strncmp(buf, "A=1\n", 4) && strstr(buf, "C=3\n") &&
                       !strstr(buf, "B=") && !strstr(buf, "HOME="),
                   "envp: the whole environment, env's changes on top (%s)",
                   buf);

  if (home) {
    setenv("HOME", home, 1);
    free(home);
  }
}

/* the value of a /proc/PID/status line ("SigBlk:\t0000...") */
static const char *status_field(const char *status, const char *key) {
  const char *cur = strstr(status, key);
  return cur ? cur + strlen(key) + 1 : "";
}

static void test_inherited(void) {
  leak_fd();
  int rc = ctui_wm_spawn_run(
      (const char *[]){"sh", "-c", "test -e /proc/self/fd/50", NULL}, -1);
  CTUI_TEST_ASSERT(rc == 1, "our fds past 2 stay ours (%d)", rc);

  int pipe_fds[2];
  if (pipe2(pipe_fds, O_CLOEXEC) != 0) {
    CTUI_TEST_ASSERT(0, "pipe");
    return;
  }

  CTUI_WM_SPAWN spawn = {
      .argv =
          (const char *[]){"sh", "-c",
                           "echo passed >&3; test ! -e /proc/self/fd/50", NULL},
      .pass_fd = pipe_fds[1]};
  CTUI_WM_PROC proc;
  ctui_wm_spawn(&spawn, &proc);
  close(pipe_fds[1]);
  char buf[4096];

  slurp(pipe_fds[0], buf, sizeof buf);
  close(pipe_fds[0]);
  CTUI_TEST_ASSERT(strcmp(buf, "passed\n") == 0 &&
                       ctui_wm_spawn_wait(&proc, -1) == 0,
                   "pass_fd is its fd 3, the rest still closed (%s)", buf);

  /* the supervisor's way: signals blocked, SIGPIPE and SIGCHLD ignored */
  sigset_t block;
  sigset_t old;

  sigemptyset(&block);
  sigaddset(&block, SIGUSR1);
  sigaddset(&block, SIGTERM);
  sigprocmask(SIG_BLOCK, &block, &old);
  void (*pipe_was)(int) = signal(SIGPIPE, SIG_IGN);
  void (*chld_was)(int) = signal(SIGCHLD, SIG_IGN);
  spawn = (CTUI_WM_SPAWN){
      .argv = (const char *[]){"cat", "/proc/self/status", NULL}};
  output(&spawn, buf, sizeof buf, &rc);
  signal(SIGCHLD, chld_was);
  signal(SIGPIPE, pipe_was);
  sigprocmask(SIG_SETMASK, &old, NULL);
  CTUI_TEST_ASSERT(
      strncmp(status_field(buf, "SigBlk:"), "0000000000000000", 16) == 0,
      "an empty signal mask (%.16s)", status_field(buf, "SigBlk:"));
  CTUI_TEST_ASSERT(
      strncmp(status_field(buf, "SigIgn:"), "0000000000000000", 16) == 0,
      "nothing ignored after the exec (%.16s)", status_field(buf, "SigIgn:"));

  /* the C library's reserved signal 32, inherited ignored (a Docker
   * container's make does that): set through the kernel, as signal() won't */
  unsigned long ign[8] = {(unsigned long)(uintptr_t)SIG_IGN};
  unsigned long was[8] = {0};

  if (syscall(SYS_rt_sigaction, 32, ign, was, (size_t)_NSIG / 8) == 0) {
    spawn = (CTUI_WM_SPAWN){
        .argv = (const char *[]){"cat", "/proc/self/status", NULL}};
    output(&spawn, buf, sizeof buf, &rc);
    syscall(SYS_rt_sigaction, 32, was, NULL, (size_t)_NSIG / 8);
    CTUI_TEST_ASSERT(
        strncmp(status_field(buf, "SigIgn:"), "0000000000000000", 16) == 0,
        "a reserved signal inherited ignored: default again (%.16s)",
        status_field(buf, "SigIgn:"));
  }

  close(50);
}

static int fn_child(void *arg) {
  const char *msg = arg;
  (void)!write(1, msg, strlen(msg));
  sigset_t now;
  sigprocmask(SIG_SETMASK, NULL, &now);

  return fcntl(50, F_GETFD) < 0 && !sigismember(&now, SIGUSR1) ? 7 : 1;
}

static void test_fn(void) {
  leak_fd();
  sigset_t block;
  sigset_t old;

  sigemptyset(&block);
  sigaddset(&block, SIGUSR1);
  sigprocmask(SIG_BLOCK, &block, &old);
  char buf[64];
  int rc = -1;
  CTUI_WM_SPAWN spawn = {.fn = fn_child, .arg = "from fn"};

  CTUI_TEST_ASSERT(output(&spawn, buf, sizeof buf, &rc) == 0 &&
                       strcmp(buf, "from fn") == 0 && rc == 7,
                   "fn: runs in the fork, stdio wired, fds closed, mask "
                   "emptied, exits with its return (%s, %d)",
                   buf, rc);
  sigprocmask(SIG_SETMASK, &old, NULL);
  close(50);
}

static void test_detach_pidfd_wait(void) {
  char file[4200];
  snprintf(file, sizeof file, "%s/detached", g_dir);
  char cmd[4300];
  snprintf(cmd, sizeof cmd, "sleep 0.1; echo $$ > '%s'", file);
  CTUI_WM_SPAWN spawn = {.argv = (const char *[]){"sh", "-c", cmd, NULL},
                         .flags = CTUI_WM_SPAWN_DETACH | CTUI_WM_SPAWN_PIDFD};
  CTUI_WM_PROC proc;
  CTUI_TEST_ASSERT(ctui_wm_spawn(&spawn, &proc) == 0 && proc.pid == 0 &&
                       proc.pidfd < 0,
                   "DETACH: nothing of ours to reap");

  struct stat file_info;
  long until = now_ms() + 3000;

  while (stat(file, &file_info) != 0 && now_ms() < until) {
    nanosleep(&(struct timespec){.tv_nsec = 20 * 1000 * 1000}, NULL);
  }

  CTUI_TEST_ASSERT(stat(file, &file_info) == 0, "... and it ran");
  spawn.argv = (const char *[]){"ctui-wm-no-such-program", NULL};
  errno = 0;
  CTUI_TEST_ASSERT(ctui_wm_spawn(&spawn, &proc) == -1 && errno == ENOENT,
                   "DETACH still reports an exec failure");

  spawn = (CTUI_WM_SPAWN){.argv = (const char *[]){"true", NULL},
                          .flags = CTUI_WM_SPAWN_PIDFD};
  ctui_wm_spawn(&spawn, &proc);
  struct pollfd poll_fd = {.fd = proc.pidfd, .events = POLLIN};

  CTUI_TEST_ASSERT(proc.pidfd >= 0 && poll(&poll_fd, 1, 3000) == 1,
                   "PIDFD: readable once it exited");
  CTUI_TEST_ASSERT(ctui_wm_spawn_wait(&proc, 0) == 0 && proc.pidfd < 0,
                   "a wait with no time left still reaps an exited one");

  long started = now_ms();
  int rc = ctui_wm_spawn_run((const char *[]){"sleep", "10", NULL}, 100);

  CTUI_TEST_ASSERT(rc == 128 + SIGKILL && now_ms() - started < 2000,
                   "past the deadline: SIGKILL (%d after %ld ms)", rc,
                   now_ms() - started);

  /* the shell waits for its sleep: only a group kill ends both */
  snprintf(file, sizeof file, "%s/grandchild", g_dir);
  snprintf(cmd, sizeof cmd, "sleep 10 & echo $! > '%s'; wait", file);
  spawn = (CTUI_WM_SPAWN){.argv = (const char *[]){"sh", "-c", cmd, NULL},
                          .flags = CTUI_WM_SPAWN_GROUP};
  ctui_wm_spawn(&spawn, &proc);
  until = now_ms() + 3000;

  while (stat(file, &file_info) != 0 && now_ms() < until) {
    nanosleep(&(struct timespec){.tv_nsec = 20 * 1000 * 1000}, NULL);
  }

  nanosleep(&(struct timespec){.tv_nsec = 50 * 1000 * 1000}, NULL);
  rc = ctui_wm_spawn_wait(&proc, 100);
  FILE *stream = fopen(file, "r");
  int sleeper = 0;

  if (stream) {
    if (fscanf(stream, "%d", &sleeper) != 1) {
      sleeper = 0;
    }

    fclose(stream);
  }

  /* reaped by init by now or soon: gone or a zombie */
  int alive = 0;
  for (int i = 0; i < 100 && sleeper > 0; i++) {
    char path[64];
    char state[512] = "";

    snprintf(path, sizeof path, "/proc/%d/stat", sleeper);
    stream = fopen(path, "r");
    alive =
        stream && fgets(state, sizeof state, stream) && !strstr(state, ") Z ");

    if (stream) {
      fclose(stream);
    }

    if (!alive) {
      break;
    }

    nanosleep(&(struct timespec){.tv_nsec = 20 * 1000 * 1000}, NULL);
  }

  CTUI_TEST_ASSERT(rc == 128 + SIGKILL && sleeper > 0 && !alive,
                   "GROUP: the kill takes what it started along (%d, %d)", rc,
                   sleeper);
}

int main(void) {
  if (!mkdtemp(g_dir)) {
    perror("mkdtemp");
    return 1;
  }

  test_stdio();
  test_failures();
  test_cwd_env();
  test_inherited();
  test_fn();
  test_detach_pidfd_wait();

  char cmd[4200];
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);

  if (system(cmd) != 0) {
    fprintf(stderr, "couldn't remove %s\n", g_dir);
  }

  return ctui_test_summary();
}
