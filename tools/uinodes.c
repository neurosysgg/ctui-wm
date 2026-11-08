/* uinodes: the control nodes' daemon end for scripts (notes/ui-nodes.md),
 * ctui's harness table (tools/harness/hnodes.h) behind a command line, so
 * the -kitty screens scripts drive an app through its ui/ tree as the C
 * cases do -- no FUSE, no mount.
 *
 *   uinodes serve DIR            the daemon: DIR/sock holds the socket the
 *                                apps get as $CTUI_NODES_SOCK, DIR/ctl.sock
 *                                takes the commands below; until `quit`,
 *                                SIGTERM or SIGINT
 *   uinodes DIR write PATH TEXT [MS]   answered once the app has (its
 *                                frame drawn, for ui/input/ and widgets);
 *                                prints a trigger's reply
 *   uinodes DIR wait PATH VALUE [MS]   until PATH reads VALUE
 *   uinodes DIR get PATH         its value
 *   uinodes DIR list [PREFIX]    "  PATH = VALUE" lines, sorted
 *   uinodes DIR quit             the daemon ends
 *
 * Exit 0, or 1 with the reason on stderr: refused (the errno's text), no
 * such node, no answer / not that value within MS (10000 by default). */
#define _GNU_SOURCE

#include "harness/hnodes.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define CLIENTS 16
#define LINE_MAX_ 8192
#define DEFAULT_MS 10000

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

/* a command's words, tab-separated (values hold spaces) */
#define WORDS 4

typedef struct {
  int fd;
  char in[LINE_MAX_];
  size_t len;
  int got;        /* the line is in */
  char *w[WORDS]; /* its words */
  int nw;
  int req;       /* a write's request, 0 none */
  long deadline; /* a write's or a wait's */
} CLIENT;

static volatile sig_atomic_t g_stop;

static void on_signal(int sig) {
  (void)sig;
  g_stop = 1;
}

static int unix_listen(const char *path) {
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof a.sun_path) {
    fprintf(stderr, "uinodes: %s: too long for a socket\n", path);
    return -1;
  }
  strcpy(a.sun_path, path);
  unlink(path);
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a) != 0 ||
      listen(fd, CLIENTS) != 0) {
    fprintf(stderr, "uinodes: %s: %s\n", path, strerror(errno));
    if (fd >= 0) {
      close(fd);
    }
    return -1;
  }
  return fd;
}

/* the reply sent, the client closed */
static void reply(CLIENT *c, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
static void reply(CLIENT *c, const char *fmt, ...) {
  char buf[LINE_MAX_];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  if (n > 0) {
    size_t len = (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1;
    if (write(c->fd, buf, len) < 0) {
      /* the client went: nothing to tell */
    }
  }
  close(c->fd);
  c->fd = -1;
}

/* a whole line in: its command started (some answer at once) */
static int start(CTUI_HNODES *h, CLIENT *c) {
  c->nw = 0;
  char *p = c->in;
  while (c->nw < WORDS) {
    c->w[c->nw++] = p;
    char *tab = strchr(p, '\t');
    if (!tab) {
      break;
    }
    *tab = '\0';
    p = tab + 1;
  }
  const char *cmd = c->w[0];
  int ms = DEFAULT_MS;
  if ((strcmp(cmd, "write") == 0 || strcmp(cmd, "wait") == 0) && c->nw == 4) {
    ms = atoi(c->w[3]);
  }
  c->deadline = now_ms() + ms;
  if (strcmp(cmd, "quit") == 0) {
    reply(c, "0\n");
    return 1;
  }
  if (strcmp(cmd, "get") == 0 && c->nw >= 2) {
    const char *v = ctui_hnodes_get(h, c->w[1]);
    if (v) {
      reply(c, "0 %s\n", v);
    } else {
      reply(c, "1 no such node\n");
    }
  } else if (strcmp(cmd, "list") == 0) {
    char *out = NULL;
    size_t olen = 0;
    FILE *f = open_memstream(&out, &olen);
    if (f) {
      ctui_hnodes_list(h, c->nw >= 2 ? c->w[1] : "", f);
      fclose(f);
      reply(c, "0 %s", out ? out : "");
      free(out);
    } else {
      reply(c, "1 out of memory\n");
    }
  } else if (strcmp(cmd, "write") == 0 && c->nw >= 3) {
    c->req = ctui_hnodes_write(h, c->w[1], c->w[2]);
    if (c->req < 0) {
      c->req = 0;
      reply(c, "1 no such node\n");
    }
  } else if (strcmp(cmd, "wait") == 0 && c->nw >= 3) {
    /* checked by the loop */
  } else {
    reply(c, "1 a bad command\n");
  }
  return 0;
}

/* a pending client's command looked at again: done or not */
static void step(CTUI_HNODES *h, CLIENT *c) {
  const char *cmd = c->w[0];
  if (c->req) {
    int err;
    const char *r = NULL;
    int a = ctui_hnodes_answer(h, c->req, &err, &r);
    if (a == 1) {
      c->req = 0;
      if (err) {
        reply(c, "1 %s\n", strerror(err));
      } else {
        reply(c, "0 %s\n", r ? r : "");
      }
      return;
    }
    if (a < 0) {
      c->req = 0;
      reply(c, "1 the app went\n");
      return;
    }
    if (now_ms() >= c->deadline) {
      c->req = 0;
      reply(c, "1 no answer in time\n");
    }
  } else if (strcmp(cmd, "wait") == 0) {
    const char *v = ctui_hnodes_get(h, c->w[1]);
    if (v && strcmp(v, c->w[2]) == 0) {
      reply(c, "0 ");
    } else if (now_ms() >= c->deadline) {
      reply(c, "1 reads \"%s\", not \"%s\"\n", v ? v : "(no node)", c->w[2]);
    }
  }
}

static int serve(const char *dir) {
  if (mkdir(dir, 0700) != 0 && errno != EEXIST) {
    fprintf(stderr, "uinodes: %s: %s\n", dir, strerror(errno));
    return 1;
  }
  CTUI_HNODES *h = ctui_hnodes_listen();
  if (!h) {
    return 1;
  }
  char ctl[512], sockf[512], tmp[520];
  snprintf(ctl, sizeof ctl, "%s/ctl.sock", dir);
  snprintf(sockf, sizeof sockf, "%s/sock", dir);
  int lfd = unix_listen(ctl);
  if (lfd < 0) {
    ctui_hnodes_free(h);
    return 1;
  }
  /* the path whole or not at all: a script polls for the file */
  snprintf(tmp, sizeof tmp, "%s.tmp", sockf);
  FILE *f = fopen(tmp, "w");
  if (!f || fprintf(f, "%s\n", ctui_hnodes_path(h)) < 0 || fclose(f) != 0 ||
      rename(tmp, sockf) != 0) {
    fprintf(stderr, "uinodes: %s: %s\n", sockf, strerror(errno));
    close(lfd);
    unlink(ctl);
    ctui_hnodes_free(h);
    return 1;
  }
  struct sigaction sa = {.sa_handler = on_signal};
  sigaction(SIGTERM, &sa, NULL);
  sigaction(SIGINT, &sa, NULL);
  signal(SIGPIPE, SIG_IGN);

  CLIENT cs[CLIENTS];
  for (int i = 0; i < CLIENTS; i++) {
    cs[i].fd = -1;
  }
  int quit = 0;
  while (!g_stop && !quit) {
    struct pollfd fds[64 + CLIENTS + 1];
    int n = ctui_hnodes_fds(h, fds, 64);
    int lidx = n;
    fds[n++] = (struct pollfd){.fd = lfd, .events = POLLIN};
    int cidx[CLIENTS];
    int pending = 0;
    for (int i = 0; i < CLIENTS; i++) {
      cidx[i] = -1;
      if (cs[i].fd >= 0 && !cs[i].got) {
        cidx[i] = n;
        fds[n++] = (struct pollfd){.fd = cs[i].fd, .events = POLLIN};
      }
      pending += cs[i].fd >= 0 && cs[i].got;
    }
    /* a wait looks again every 20 ms; else only what arrives */
    if (poll(fds, (nfds_t)n, pending ? 20 : 1000) < 0 && errno != EINTR) {
      break;
    }
    ctui_hnodes_pump(h);
    if (fds[lidx].revents & POLLIN) {
      int cfd = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);
      int i = 0;
      while (i < CLIENTS && cs[i].fd >= 0) {
        i++;
      }
      if (cfd >= 0 && i < CLIENTS) {
        cs[i] = (CLIENT){.fd = cfd};
      } else if (cfd >= 0) {
        close(cfd);
      }
    }
    for (int i = 0; i < CLIENTS; i++) {
      CLIENT *c = &cs[i];
      if (cidx[i] >= 0 && (fds[cidx[i]].revents & (POLLIN | POLLHUP))) {
        ssize_t r = read(c->fd, c->in + c->len, sizeof c->in - 1 - c->len);
        if (r <= 0) {
          close(c->fd);
          c->fd = -1;
          continue;
        }
        c->len += (size_t)r;
        c->in[c->len] = '\0';
        char *nl = strchr(c->in, '\n');
        if (nl) {
          *nl = '\0';
          c->got = 1;
          quit |= start(h, c);
        } else if (c->len == sizeof c->in - 1) {
          reply(c, "1 a line too long\n");
        }
      }
      if (c->fd >= 0 && c->got) {
        step(h, c);
      }
    }
  }
  for (int i = 0; i < CLIENTS; i++) {
    if (cs[i].fd >= 0) {
      close(cs[i].fd);
    }
  }
  close(lfd);
  unlink(ctl);
  unlink(sockf);
  ctui_hnodes_free(h);
  return 0;
}

/* a command sent, its answer printed: the exit status */
static int client(const char *dir, int argc, char **argv) {
  char line[LINE_MAX_];
  size_t o = 0;
  for (int i = 0; i < argc; i++) {
    if (strchr(argv[i], '\t') || strchr(argv[i], '\n')) {
      fprintf(stderr, "uinodes: no tabs or newlines in a word\n");
      return 1;
    }
    int k = snprintf(line + o, sizeof line - o, "%s%s", i ? "\t" : "", argv[i]);
    if (k < 0 || (size_t)k >= sizeof line - o) {
      fprintf(stderr, "uinodes: the command is too long\n");
      return 1;
    }
    o += (size_t)k;
  }
  if (o + 1 >= sizeof line) {
    return 1;
  }
  line[o++] = '\n';
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  if ((size_t)snprintf(a.sun_path, sizeof a.sun_path, "%s/ctl.sock", dir) >=
      sizeof a.sun_path) {
    fprintf(stderr, "uinodes: %s: too long for a socket\n", dir);
    return 1;
  }
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0 || connect(fd, (struct sockaddr *)&a, sizeof a) != 0) {
    fprintf(stderr, "uinodes: %s: %s\n", a.sun_path, strerror(errno));
    return 1;
  }
  if (write(fd, line, o) != (ssize_t)o) {
    fprintf(stderr, "uinodes: %s\n", strerror(errno));
    close(fd);
    return 1;
  }
  char *got = NULL;
  size_t len = 0, cap = 0;
  for (;;) {
    if (len + 4096 > cap) {
      cap = cap ? cap * 2 : 8192;
      char *g = realloc(got, cap);
      if (!g) {
        free(got);
        close(fd);
        return 1;
      }
      got = g;
    }
    ssize_t r = read(fd, got + len, cap - len - 1);
    if (r <= 0) {
      break;
    }
    len += (size_t)r;
  }
  close(fd);
  int status = 1;
  if (got && len >= 2) {
    got[len] = '\0';
    status = got[0] == '0' ? 0 : 1;
    /* "S TEXT": TEXT to stdout on success, stderr otherwise */
    const char *text = got + 2;
    if (status == 0) {
      fputs(text, stdout);
    } else {
      fprintf(stderr, "uinodes: %s %s: %s", argv[0], argc > 1 ? argv[1] : "",
              text);
    }
  } else {
    fprintf(stderr, "uinodes: no answer from the daemon\n");
  }
  free(got);
  return status;
}

static int usage(void) {
  fprintf(stderr, "usage: uinodes serve DIR\n"
                  "       uinodes DIR write PATH TEXT [MS]\n"
                  "       uinodes DIR wait PATH VALUE [MS]\n"
                  "       uinodes DIR get PATH | list [PREFIX] | quit\n");
  return 2;
}

int main(int argc, char **argv) {
  if (argc == 3 && strcmp(argv[1], "serve") == 0) {
    return serve(argv[2]);
  }
  if (argc < 3) {
    return usage();
  }
  const char *cmd = argv[2];
  int words = argc - 2;
  int ok = (strcmp(cmd, "write") == 0 && (words == 3 || words == 4)) ||
           (strcmp(cmd, "wait") == 0 && (words == 3 || words == 4)) ||
           (strcmp(cmd, "get") == 0 && words == 2) ||
           (strcmp(cmd, "list") == 0 && words <= 2) ||
           (strcmp(cmd, "quit") == 0 && words == 1);
  return ok ? client(argv[1], words, argv + 2) : usage();
}
