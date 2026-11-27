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
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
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
  size_t n = 0;
  for (;;) {
    ssize_t r = read(fd, buf + n, cap - 1 - n);
    if (r < 0 && errno == EINTR) {
      continue;
    }
    if (r <= 0 || (n += (size_t)r) == cap - 1) {
      break;
    }
  }
  buf[n] = '\0';
}

/* s's stdout (s->out is set to a pipe) and its exit status in *rc */
static int output(CTUI_WM_SPAWN *s, char *buf, size_t cap, int *rc) {
  CTUI_WM_PROC p;
  s->out = CTUI_WM_SPAWN_PIPE;
  if (ctui_wm_spawn(s, &p) != 0) {
    buf[0] = '\0';
    return -1;
  }
  slurp(p.out, buf, cap);
  *rc = ctui_wm_spawn_wait(&p, -1);
  return 0;
}

static void test_stdio(void) {
  char buf[256];
  int rc = -1;
  CTUI_WM_SPAWN s = {.argv = (const char *[]){"echo", "hi", NULL}};
  CTUI_TEST_ASSERT(output(&s, buf, sizeof buf, &rc) == 0 &&
                       strcmp(buf, "hi\n") == 0 && rc == 0,
                   "stdout on a pipe (%s, %d)", buf, rc);

  s = (CTUI_WM_SPAWN){
      .argv = (const char *[]){"sh", "-c", "echo a; echo b >&2", NULL},
      .err = CTUI_WM_SPAWN_OUT};
  CTUI_TEST_ASSERT(output(&s, buf, sizeof buf, &rc) == 0 &&
                       strcmp(buf, "a\nb\n") == 0,
                   "err OUT: stderr joins stdout (%s)", buf);

  CTUI_WM_PROC p;
  s = (CTUI_WM_SPAWN){
      .argv = (const char *[]){"sh", "-c", "echo a; echo b >&2", NULL},
      .out = CTUI_WM_SPAWN_PIPE,
      .err = CTUI_WM_SPAWN_PIPE};
  char err[64];
  CTUI_TEST_ASSERT(ctui_wm_spawn(&s, &p) == 0 && p.in < 0 && p.out >= 0 &&
                       p.err >= 0,
                   "out and err on pipes of their own");
  slurp(p.out, buf, sizeof buf);
  slurp(p.err, err, sizeof err);
  CTUI_TEST_ASSERT(strcmp(buf, "a\n") == 0 && strcmp(err, "b\n") == 0,
                   "each on its own pipe (%s / %s)", buf, err);
  CTUI_TEST_ASSERT(ctui_wm_spawn_wait(&p, -1) == 0 && p.out < 0 && p.err < 0,
                   "the wait closes them");

  s = (CTUI_WM_SPAWN){.argv = (const char *[]){"cat", NULL},
                      .in = CTUI_WM_SPAWN_PIPE,
                      .out = CTUI_WM_SPAWN_PIPE};
  ctui_wm_spawn(&s, &p);
  (void)!write(p.in, "fed", 3);
  close(p.in);
  p.in = -1;
  slurp(p.out, buf, sizeof buf);
  CTUI_TEST_ASSERT(strcmp(buf, "fed") == 0 && ctui_wm_spawn_wait(&p, -1) == 0,
                   "stdin on a pipe (%s)", buf);

  s = (CTUI_WM_SPAWN){.argv = (const char *[]){"cat", NULL}};
  CTUI_TEST_ASSERT(output(&s, buf, sizeof buf, &rc) == 0 && !buf[0] && rc == 0,
                   "stdin defaults to /dev/null: cat ends at once");

  s = (CTUI_WM_SPAWN){.argv = (const char *[]){"sleep", "1", NULL},
                      .out = CTUI_WM_SPAWN_PIPE,
                      .flags = CTUI_WM_SPAWN_NONBLOCK};
  ctui_wm_spawn(&s, &p);
  CTUI_TEST_ASSERT(read(p.out, buf, 1) < 0 && errno == EAGAIN,
                   "NONBLOCK: our reading end doesn't block");
  if (p.pid > 0) {
    kill(p.pid, SIGTERM);
  }
  CTUI_TEST_ASSERT(ctui_wm_spawn_wait(&p, -1) == 128 + SIGTERM,
                   "a signal's end is 128 + it");
}

static void test_failures(void) {
  CTUI_WM_PROC p = {.out = 5};
  CTUI_WM_SPAWN s = {.argv = (const char *[]){"ctui-wm-no-such-program", NULL},
                     .out = CTUI_WM_SPAWN_PIPE};
  errno = 0;
  CTUI_TEST_ASSERT(ctui_wm_spawn(&s, &p) == -1 && errno == ENOENT &&
                       p.pid == 0 && p.out == -1 && p.pidfd == -1,
                   "not installed: -1 with the child's ENOENT (%s)",
                   strerror(errno));

  s = (CTUI_WM_SPAWN){.argv = (const char *[]){"true", NULL},
                      .cwd = "/nonexistent/ctui-wm"};
  errno = 0;
  CTUI_TEST_ASSERT(ctui_wm_spawn(&s, &p) == -1 && errno == ENOENT,
                   "a cwd it can't enter: -1 too");

  const char *missing[] = {"ctui-wm-no-such-program", NULL};
  errno = 0;
  CTUI_TEST_ASSERT(ctui_wm_spawn_run(missing, -1) == -1 && errno == ENOENT,
                   "spawn_run: -1 and ENOENT");
  CTUI_TEST_ASSERT(ctui_wm_spawn_run((const char *[]){"true", NULL}, -1) == 0 &&
                       ctui_wm_spawn_run((const char *[]){"false", NULL}, -1) ==
                           1,
                   "spawn_run: the exit status");
  CTUI_TEST_ASSERT(ctui_wm_spawn_wait(&p, -1) == -1, "waiting for nothing: -1");
}

static void test_cwd_env(void) {
  char buf[4200], want[4200];
  int rc;
  CTUI_WM_SPAWN s = {.argv = (const char *[]){"pwd", NULL}, .cwd = g_dir};
  output(&s, buf, sizeof buf, &rc);
  snprintf(want, sizeof want, "%s\n", g_dir);
  CTUI_TEST_ASSERT(strcmp(buf, want) == 0, "cwd (%s)", buf);

  const char *was = getenv("HOME");
  char *home = was ? strdup(was) : NULL;
  setenv("HOME", g_dir, 1);
  s = (CTUI_WM_SPAWN){.argv = (const char *[]){"pwd", NULL}, .cwd = "~"};
  output(&s, buf, sizeof buf, &rc);
  CTUI_TEST_ASSERT(strcmp(buf, want) == 0, "cwd ~: $HOME (%s)", buf);
  setenv("HOME", "/nonexistent/ctui-wm", 1);
  output(&s, buf, sizeof buf, &rc);
  CTUI_TEST_ASSERT(strcmp(buf, "/\n") == 0, "a $HOME that's gone: / (%s)", buf);

  s = (CTUI_WM_SPAWN){
      .argv = (const char *[]){"sh", "-c", "echo \"$CTUI_WM_T-${HOME-none}\"",
                               NULL},
      .env = (const char *[]){"CTUI_WM_T=set", "HOME", NULL}};
  output(&s, buf, sizeof buf, &rc);
  CTUI_TEST_ASSERT(strcmp(buf, "set-none\n") == 0,
                   "env: K=V sets, K unsets (%s)", buf);
  CTUI_TEST_ASSERT(!getenv("CTUI_WM_T") && getenv("HOME"),
                   "... in the child only");
  s = (CTUI_WM_SPAWN){.argv =
                          (const char *[]){"/bin/sh", "-c", "env | sort", NULL},
                      .envp = (const char *[]){"B=2", "A=1", NULL},
                      .env = (const char *[]){"C=3", "B", NULL}};
  output(&s, buf, sizeof buf, &rc);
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
  const char *p = strstr(status, key);
  return p ? p + strlen(key) + 1 : "";
}

static void test_inherited(void) {
  leak_fd();
  int rc = ctui_wm_spawn_run(
      (const char *[]){"sh", "-c", "test -e /proc/self/fd/50", NULL}, -1);
  CTUI_TEST_ASSERT(rc == 1, "our fds past 2 stay ours (%d)", rc);

  int p[2];
  if (pipe2(p, O_CLOEXEC) != 0) {
    CTUI_TEST_ASSERT(0, "pipe");
    return;
  }
  CTUI_WM_SPAWN s = {
      .argv =
          (const char *[]){"sh", "-c",
                           "echo passed >&3; test ! -e /proc/self/fd/50", NULL},
      .pass_fd = p[1]};
  CTUI_WM_PROC proc;
  ctui_wm_spawn(&s, &proc);
  close(p[1]);
  char buf[4096];
  slurp(p[0], buf, sizeof buf);
  close(p[0]);
  CTUI_TEST_ASSERT(strcmp(buf, "passed\n") == 0 &&
                       ctui_wm_spawn_wait(&proc, -1) == 0,
                   "pass_fd is its fd 3, the rest still closed (%s)", buf);

  /* the supervisor's way: signals blocked, SIGPIPE and SIGCHLD ignored */
  sigset_t block, old;
  sigemptyset(&block);
  sigaddset(&block, SIGUSR1);
  sigaddset(&block, SIGTERM);
  sigprocmask(SIG_BLOCK, &block, &old);
  void (*pipe_was)(int) = signal(SIGPIPE, SIG_IGN);
  void (*chld_was)(int) = signal(SIGCHLD, SIG_IGN);
  s = (CTUI_WM_SPAWN){.argv =
                          (const char *[]){"cat", "/proc/self/status", NULL}};
  output(&s, buf, sizeof buf, &rc);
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
  unsigned long ign[8] = {(unsigned long)(uintptr_t)SIG_IGN}, was[8] = {0};
  if (syscall(SYS_rt_sigaction, 32, ign, was, (size_t)_NSIG / 8) == 0) {
    s = (CTUI_WM_SPAWN){.argv =
                            (const char *[]){"cat", "/proc/self/status", NULL}};
    output(&s, buf, sizeof buf, &rc);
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
  sigset_t block, old;
  sigemptyset(&block);
  sigaddset(&block, SIGUSR1);
  sigprocmask(SIG_BLOCK, &block, &old);
  char buf[64];
  int rc = -1;
  CTUI_WM_SPAWN s = {.fn = fn_child, .arg = "from fn"};
  CTUI_TEST_ASSERT(output(&s, buf, sizeof buf, &rc) == 0 &&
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
  CTUI_WM_SPAWN s = {.argv = (const char *[]){"sh", "-c", cmd, NULL},
                     .flags = CTUI_WM_SPAWN_DETACH | CTUI_WM_SPAWN_PIDFD};
  CTUI_WM_PROC p;
  CTUI_TEST_ASSERT(ctui_wm_spawn(&s, &p) == 0 && p.pid == 0 && p.pidfd < 0,
                   "DETACH: nothing of ours to reap");
  struct stat st;
  long until = now_ms() + 3000;
  while (stat(file, &st) != 0 && now_ms() < until) {
    nanosleep(&(struct timespec){.tv_nsec = 20 * 1000 * 1000}, NULL);
  }
  CTUI_TEST_ASSERT(stat(file, &st) == 0, "... and it ran");
  s.argv = (const char *[]){"ctui-wm-no-such-program", NULL};
  errno = 0;
  CTUI_TEST_ASSERT(ctui_wm_spawn(&s, &p) == -1 && errno == ENOENT,
                   "DETACH still reports an exec failure");

  s = (CTUI_WM_SPAWN){.argv = (const char *[]){"true", NULL},
                      .flags = CTUI_WM_SPAWN_PIDFD};
  ctui_wm_spawn(&s, &p);
  struct pollfd pf = {.fd = p.pidfd, .events = POLLIN};
  CTUI_TEST_ASSERT(p.pidfd >= 0 && poll(&pf, 1, 3000) == 1,
                   "PIDFD: readable once it exited");
  CTUI_TEST_ASSERT(ctui_wm_spawn_wait(&p, 0) == 0 && p.pidfd < 0,
                   "a wait with no time left still reaps an exited one");

  long t0 = now_ms();
  int rc = ctui_wm_spawn_run((const char *[]){"sleep", "10", NULL}, 100);
  CTUI_TEST_ASSERT(rc == 128 + SIGKILL && now_ms() - t0 < 2000,
                   "past the deadline: SIGKILL (%d after %ld ms)", rc,
                   now_ms() - t0);

  /* the shell waits for its sleep: only a group kill ends both */
  snprintf(file, sizeof file, "%s/grandchild", g_dir);
  snprintf(cmd, sizeof cmd, "sleep 10 & echo $! > '%s'; wait", file);
  s = (CTUI_WM_SPAWN){.argv = (const char *[]){"sh", "-c", cmd, NULL},
                      .flags = CTUI_WM_SPAWN_GROUP};
  ctui_wm_spawn(&s, &p);
  until = now_ms() + 3000;
  while (stat(file, &st) != 0 && now_ms() < until) {
    nanosleep(&(struct timespec){.tv_nsec = 20 * 1000 * 1000}, NULL);
  }
  nanosleep(&(struct timespec){.tv_nsec = 50 * 1000 * 1000}, NULL);
  rc = ctui_wm_spawn_wait(&p, 100);
  FILE *f = fopen(file, "r");
  int sleeper = 0;
  if (f) {
    if (fscanf(f, "%d", &sleeper) != 1) {
      sleeper = 0;
    }
    fclose(f);
  }
  /* reaped by init by now or soon: gone or a zombie */
  int alive = 0;
  for (int i = 0; i < 100 && sleeper > 0; i++) {
    char path[64], state[512] = "";
    snprintf(path, sizeof path, "/proc/%d/stat", sleeper);
    f = fopen(path, "r");
    alive = f && fgets(state, sizeof state, f) && !strstr(state, ") Z ");
    if (f) {
      fclose(f);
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
