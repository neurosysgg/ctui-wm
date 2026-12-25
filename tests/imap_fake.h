#ifndef CTUI_WM_TEST_IMAP_FAKE_H
#define CTUI_WM_TEST_IMAP_FAKE_H

/* A scripted IMAP server for the mail tests (mail_test.c, mailread_test.c):
 * forked on 127.0.0.1, it greets, then per step reads a line, checks it
 * and writes the step's reply. Static: each test includes its own copy. */

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static int listener(int *port) {
  *port = 0;
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in a = {.sin_family = AF_INET,
                          .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  socklen_t len = sizeof a;

  if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a) != 0 ||
      listen(fd, 1) != 0 || getsockname(fd, (struct sockaddr *)&a, &len)) {
    if (fd >= 0) {
      close(fd);
    }

    return -1;
  }

  *port = ntohs(a.sin_port);
  return fd;
}

static int read_line(int fd, char *buf, size_t cap) {
  size_t n = 0;
  char c;

  while (n + 1 < cap && read(fd, &c, 1) == 1) {
    if (c == '\n') {
      if (n && buf[n - 1] == '\r') {
        n--;
      }

      buf[n] = '\0';
      return 0;
    }

    buf[n++] = c;
  }

  return -1;
}

typedef struct {
  const char *expect; /* what the line starts with after its tag (or,
                       * untagged, itself) */
  const char *reply;  /* "$" = the line's tag, "~" = a 200 ms pause */
} STEP;

/* an IMAP server: greet, then per step a line read and checked, a reply
 * written. Its exit status: 0 if every line was as expected, else the
 * step that wasn't + 1 */
static pid_t imap_server(const char *greet, const STEP *steps, int n,
                         int *port) {
  int lfd = listener(port);
  if (lfd < 0) {
    return -1;
  }

  pid_t pid = fork();
  if (pid != 0) {
    close(lfd);
    return pid;
  }

  alarm(10);
  int fd = accept(lfd, NULL, NULL);
  char tag[64] = "";

  dprintf(fd, "%s\r\n", greet);
  for (int i = 0; i < n; i++) {
    char line[4096];
    if (read_line(fd, line, sizeof line) != 0) {
      _exit(i + 1);
    }

    size_t tl = strcspn(line, " ");
    const char *rest = line[tl] ? line + tl + 1 : line + tl;
    size_t el = strlen(steps[i].expect);
    /* a SASL continuation line has no tag: the command's goes on */
    int untagged = !line[tl] && (!el || !strncmp(line, steps[i].expect, el));

    if (!untagged) {
      snprintf(tag, sizeof tag, "%.*s", (int)tl, line);
    }

    if (!untagged && strncmp(rest, steps[i].expect, el) != 0) {
      fprintf(stderr, "server: step %d got \"%s\"\n", i, line);
      _exit(i + 1);
    }

    for (const char *r = steps[i].reply; *r; r++) {
      if (*r == '$') {
        dprintf(fd, "%s", tag);
      }

      else if (*r == '~') {
        usleep(200000);
      }

      else {
        (void)!write(fd, r, 1);
      }
    }
  }

  close(fd);
  _exit(0);
}

static int server_status(pid_t pid) {
  if (pid < 0) {
    return 98;
  }

  int st = 0;
  waitpid(pid, &st, 0);
  return WIFEXITED(st) ? WEXITSTATUS(st) : 99;
}

#endif
