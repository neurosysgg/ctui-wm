#define _GNU_SOURCE
#include "pty.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

static void winsize(struct winsize *ws, int rows, int cols, int cw, int ch) {
  memset(ws, 0, sizeof *ws);
  ws->ws_row = (unsigned short)rows;
  ws->ws_col = (unsigned short)cols;
  ws->ws_xpixel = (unsigned short)(cw > 0 ? cw * cols : 0);
  ws->ws_ypixel = (unsigned short)(ch > 0 ? ch * rows : 0);
}

int ctui_wm_term_pty_spawn(char *const argv[], const char *cwd,
                           char *const env[], int rows, int cols, int cw,
                           int ch, pid_t *pid) {
  int m = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
  if (m < 0 || grantpt(m) != 0 || unlockpt(m) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - no pty: %s\n", strerror(errno));
    if (m >= 0) {
      close(m);
    }
    return -1;
  }
  char name[64];
  if (ptsname_r(m, name, sizeof name) != 0) {
    close(m);
    return -1;
  }
  struct winsize ws;
  winsize(&ws, rows, cols, cw, ch);
  ioctl(m, TIOCSWINSZ, &ws);

  pid_t p = fork();
  if (p < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - fork: %s\n", strerror(errno));
    close(m);
    return -1;
  }
  if (p == 0) {
    setsid();
    int s = open(name, O_RDWR);
    if (s < 0) {
      _exit(127);
    }
    ioctl(s, TIOCSCTTY, 0);
    dup2(s, 0);
    dup2(s, 1);
    dup2(s, 2);
    if (s > 2) {
      close(s);
    }
    signal(SIGPIPE, SIG_DFL);
    signal(SIGCHLD, SIG_DFL);
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    setenv("TERM", "xterm-256color", 1);
    setenv("COLORTERM", "truecolor", 1);
    setenv("TERM_PROGRAM", "ctui-term", 1);
    unsetenv("KITTY_WINDOW_ID");
    unsetenv("KITTY_LISTEN_ON");
    unsetenv("KITTY_PID");
    unsetenv("KITTY_PUBLIC_KEY");
    /* an outer ctui-term's (we run in one of its panes): ours, if we have
     * them, come with env -- never its, or `ctui-wm ctl` and the apps here
     * would drive that terminal */
    unsetenv("CTUI_WM_TERM_SOCKET");
    unsetenv("CTUI_WM_TERM_PANE");
    unsetenv("CTUI_TERM_LINK");
    for (int i = 0; env && env[i]; i++) {
      putenv(env[i]);
    }
    if (cwd && chdir(cwd) != 0) {
      (void)!chdir("/");
    }
    execvp(argv[0], argv);
    dprintf(2, "ctui-term: %s: %s\n", argv[0], strerror(errno));
    _exit(127);
  }
  fcntl(m, F_SETFL, fcntl(m, F_GETFL) | O_NONBLOCK);
  *pid = p;
  ctui_logf(E_INF, "[CTUI_WM:TERM] - %s started (pid %d, %dx%d)\n", argv[0],
            (int)p, cols, rows);
  return m;
}

int ctui_wm_term_pty_resize(int fd, int rows, int cols, int cw, int ch) {
  struct winsize ws;
  winsize(&ws, rows, cols, cw, ch);
  return ioctl(fd, TIOCSWINSZ, &ws) == 0 ? 0 : -1;
}

long ctui_wm_term_pty_write(int fd, const void *data, size_t n) {
  size_t done = 0;
  while (done < n) {
    ssize_t w = write(fd, (const char *)data + done, n - done);
    if (w > 0) {
      done += (size_t)w;
    } else if (w < 0 && errno == EINTR) {
      continue;
    } else if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      break;
    } else {
      return -1;
    }
  }
  return (long)done;
}
