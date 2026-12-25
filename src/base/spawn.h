#ifndef CTUI_WM_SPAWN_H
#define CTUI_WM_SPAWN_H

#include <sys/types.h>

/* Starting a program (or a function of ours in a fork), the one way
 * everything here does it: stdin/stdout/stderr each /dev/null, a pipe to
 * us or ours; its own session or process group, a grandchild nobody reaps,
 * or tied to our life; a cwd, a few environment changes, one extra fd.
 *
 * Always, in the child: an empty signal mask (the supervisor blocks
 * several for its signalfd), nothing of ours open past fd 2 (or 3, the
 * passed one) -- and, before an exec, every signal back to its default
 * (a SIG_IGN of ours, SIGPIPE or SIGCHLD, would outlive the exec).
 *
 * A program that can't be started (not installed, the cwd gone) fails
 * ctui_wm_spawn() itself, with the child's errno: nothing to reap, no 127
 * to decode later. */

typedef enum {
  CTUI_WM_SPAWN_NULL = 0, /* /dev/null (the default) */
  CTUI_WM_SPAWN_PIPE,     /* a pipe to us: CTUI_WM_PROC's in/out/err */
  CTUI_WM_SPAWN_INHERIT,  /* ours */
  CTUI_WM_SPAWN_OUT,      /* err only: onto its stdout, whatever that is */
} CTUI_WM_SPAWN_IO;

enum {
  CTUI_WM_SPAWN_SESSION = 1 << 0, /* setsid(): its own session, no terminal */
  CTUI_WM_SPAWN_GROUP = 1 << 1,   /* its own process group: a kill from
                                     ctui_wm_spawn_wait() reaches what it
                                     started too */
  CTUI_WM_SPAWN_DETACH = 1 << 2,  /* a grandchild in its own session: not
                                     ours to reap, pid 0 */
  CTUI_WM_SPAWN_TIED = 1 << 3,    /* SIGTERM once we're gone (not with
                                     DETACH) */
  CTUI_WM_SPAWN_PIDFD = 1 << 4,   /* a pidfd in pidfd: readable once it
                                     exited, whoever holds its pipes */
  CTUI_WM_SPAWN_NONBLOCK = 1 << 5 /* our reading ends (out, err) O_NONBLOCK */
};

typedef struct {
  const char *const *argv; /* execvp()'d; NULL: fn runs instead */
  int (*fn)(void *arg);    /* in the fork; _exit()s with what it returns */
  void *arg;
  const char *cwd;        /* NULL: ours; "~": $HOME (else /) */
  const char *const *env; /* NULL-terminated: "K=V" sets, "K" unsets */
  CTUI_WM_SPAWN_IO in, out, err;
  int pass_fd;    /* > 2: becomes its fd 3; 0: none */
  unsigned flags; /* CTUI_WM_SPAWN_* */
  /* NULL-terminated "K=V": its whole environment instead of ours (env's
   * changes still go on top) -- a CGI's, set from a threaded server
   * without touching the environment between fork and exec */
  const char *const *envp;
} CTUI_WM_SPAWN;

typedef struct {
  pid_t pid;        /* 0 with DETACH */
  int pidfd;        /* with PIDFD, else -1 */
  int in, out, err; /* our ends of the PIPE ones, else -1; close-on-exec */
  int group;        /* its own process group (GROUP, SESSION) */
} CTUI_WM_PROC;

/* starts `spawn`; 0, or -1 with errno (the child's when it couldn't exec or
 * enter cwd) and *proc all -1. The child is the caller's to reap (by pid, its
 * pidfd or ctui_wm_spawn_wait()), except with DETACH. */
int ctui_wm_spawn(const CTUI_WM_SPAWN *spawn, CTUI_WM_PROC *proc);

/* closes p's pipes, then waits for it, at most timeout_ms (< 0: however
 * long) before a SIGKILL (to its group, if it has one) -- then waits for
 * that. Closes the pidfd too. Its exit status, 128 + the signal that
 * ended it, or -1 if there's nothing to wait for. */
int ctui_wm_spawn_wait(CTUI_WM_PROC *proc, int timeout_ms);

/* argv with stdio on /dev/null, waited for (as ctui_wm_spawn_wait()):
 * its exit status, or -1 with errno if it couldn't be started */
int ctui_wm_spawn_run(const char *const *argv, int timeout_ms);

/* for an fn that ends by exec'ing (after work too slow for the parent):
 * every signal to its default, execvp(); returns only on failure */
void ctui_wm_spawn_exec(const char *const *argv);

#endif
