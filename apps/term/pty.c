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

static void winsize(struct winsize *size, int rows, int cols, int cell_w,
                    int cell_h) {
  memset(size, 0, sizeof *size);
  size->ws_row = (unsigned short)rows;
  size->ws_col = (unsigned short)cols;
  size->ws_xpixel = (unsigned short)(cell_w > 0 ? cell_w * cols : 0);
  size->ws_ypixel = (unsigned short)(cell_h > 0 ? cell_h * rows : 0);
}

int ctui_wm_term_pty_spawn(char *const argv[], const char *cwd,
                           char *const env[], int rows, int cols, int cell_w,
                           int cell_h, pid_t *pid) {
  int fd = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
  if (fd < 0 || grantpt(fd) != 0 || unlockpt(fd) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - no pty: %s\n", strerror(errno));
    if (fd >= 0) {
      close(fd);
    }

    return -1;
  }

  char name[64];
  if (ptsname_r(fd, name, sizeof name) != 0) {
    close(fd);
    return -1;
  }

  struct winsize size;
  winsize(&size, rows, cols, cell_w, cell_h);
  ioctl(fd, TIOCSWINSZ, &size);

  pid_t child_pid = fork();
  if (child_pid < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - fork: %s\n", strerror(errno));
    close(fd);
    return -1;
  }

  if (child_pid == 0) {
    setsid();
    int slave_fd = open(name, O_RDWR);

    if (slave_fd < 0) {
      _exit(127);
    }

    ioctl(slave_fd, TIOCSCTTY, 0);
    dup2(slave_fd, 0);
    dup2(slave_fd, 1);
    dup2(slave_fd, 2);

    if (slave_fd > 2) {
      close(slave_fd);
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

  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
  *pid = child_pid;
  ctui_logf(E_INF, "[CTUI_WM:TERM] - %s started (pid %d, %dx%d)\n", argv[0],
            (int)child_pid, cols, rows);

  return fd;
}

int ctui_wm_term_pty_resize(int fd, int rows, int cols, int cell_w,
                            int cell_h) {
  struct winsize size;
  winsize(&size, rows, cols, cell_w, cell_h);
  return ioctl(fd, TIOCSWINSZ, &size) == 0 ? 0 : -1;
}

long ctui_wm_term_pty_write(int fd, const void *data, size_t len) {
  size_t done = 0;
  while (done < len) {
    ssize_t w = write(fd, (const char *)data + done, len - done);
    if (w > 0) {
      done += (size_t)w;
    }

    else if (w < 0 && errno == EINTR) {
      continue;
    }

    else if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      break;
    }

    else {
      return -1;
    }
  }

  return (long)done;
}
