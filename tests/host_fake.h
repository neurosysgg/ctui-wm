/* A fake ctui-host for the supervisor's suites (apps/host/: the
 * "renderer": "ctui" zones' surfaces): listening on its --socket=PATH
 * (SOCK_SEQPACKET) for the supervisor's control messages (base/hostmsg.h)
 * and appending each to ./requests as a line -- its lines joined by '|',
 * then " fd=1" when it carried a link's socket, " fd=0" when not. The
 * links are kept open (a zone's other end stays connected) and never
 * read: no surfaces, no Vulkan.
 *
 * A suite runs it as itself: its main() hands `SELF fake-host ARGS...` to
 * host_fake_main(), and a `ctui-host` script beside the supervisor's
 * binary execs that. It dies with its parent. */
#ifndef CTUI_WM_HOST_FAKE_H
#define CTUI_WM_HOST_FAKE_H

#include "base/hostmsg.h"

#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static int host_fake_main(int argc, char **argv) {
  const char *path = NULL;
  for (int i = 0; i < argc; i++) {
    if (strncmp(argv[i], "--socket=", 9) == 0) {
      path = argv[i] + 9;
    }
  }

  prctl(PR_SET_PDEATHSIG, SIGTERM);
  struct sockaddr_un sa = {.sun_family = AF_UNIX};

  if (!path || strlen(path) >= sizeof sa.sun_path) {
    return 2;
  }

  memcpy(sa.sun_path, path, strlen(path) + 1);
  int ls = socket(AF_UNIX, SOCK_SEQPACKET, 0);

  unlink(path);
  if (ls < 0 || bind(ls, (struct sockaddr *)&sa, sizeof sa) != 0 ||
      listen(ls, 8) != 0) {
    return 1;
  }

  for (;;) {
    int c = accept(ls, NULL, NULL);
    if (c < 0) {
      continue;
    }

    char buf[CTUI_WM_HOSTMSG_MAX + 1];
    int fd;
    long n;

    while ((n = ctui_wm_hostmsg_recv(c, buf, sizeof buf - 1, &fd)) > 0) {
      for (long i = 0; i < n; i++) {
        buf[i] = buf[i] == '\n' ? '|' : buf[i];
      }

      FILE *f = fopen("requests", "a");
      if (f) {
        fprintf(f, "%.*s fd=%d\n", (int)n, buf, fd >= 0);
        fclose(f);
      }
      /* fd, if any, stays open: the zone's link */
    }

    close(c);
  }
}

#endif
