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
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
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
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof addr.sun_path) {
    fprintf(stderr, "uinodes: %s: too long for a socket\n", path);
    return -1;
  }

  strcpy(addr.sun_path, path);
  unlink(path);
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

  if (fd < 0 || bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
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
static void reply(CLIENT *client, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
static void reply(CLIENT *client, const char *fmt, ...) {
  char buf[LINE_MAX_];
  va_list ap;
  va_start(ap, fmt);
  int written = vsnprintf(buf, sizeof buf, fmt, ap);

  va_end(ap);
  if (written > 0) {
    size_t len =
        (size_t)written < sizeof buf ? (size_t)written : sizeof buf - 1;
    if (write(client->fd, buf, len) < 0) {
      /* the client went: nothing to tell */
    }
  }

  close(client->fd);
  client->fd = -1;
}

/* a whole line in: its command started (some answer at once) */
static int start(CTUI_HNODES *h, CLIENT *client) {
  client->nw = 0;
  char *cur = client->in;

  while (client->nw < WORDS) {
    client->w[client->nw++] = cur;
    char *tab = strchr(cur, '\t');

    if (!tab) {
      break;
    }

    *tab = '\0';
    cur = tab + 1;
  }

  const char *cmd = client->w[0];
  int ms = DEFAULT_MS;

  if ((strcmp(cmd, "write") == 0 || strcmp(cmd, "wait") == 0) &&
      client->nw == 4) {
    ms = atoi(client->w[3]);
  }

  client->deadline = now_ms() + ms;
  if (strcmp(cmd, "quit") == 0) {
    reply(client, "0\n");
    return 1;
  }

  if (strcmp(cmd, "get") == 0 && client->nw >= 2) {
    const char *value = ctui_hnodes_get(h, client->w[1]);
    if (value) {
      reply(client, "0 %s\n", value);
    }

    else {
      reply(client, "1 no such node\n");
    }
  }

  else if (strcmp(cmd, "list") == 0) {
    char *out = NULL;
    size_t olen = 0;
    FILE *file = open_memstream(&out, &olen);

    if (file) {
      ctui_hnodes_list(h, client->nw >= 2 ? client->w[1] : "", file);
      fclose(file);
      reply(client, "0 %s", out ? out : "");
      free(out);
    }

    else {
      reply(client, "1 out of memory\n");
    }
  }

  else if (strcmp(cmd, "write") == 0 && client->nw >= 3) {
    client->req = ctui_hnodes_write(h, client->w[1], client->w[2]);
    if (client->req < 0) {
      client->req = 0;
      reply(client, "1 no such node\n");
    }
  }

  else if (strcmp(cmd, "wait") == 0 && client->nw >= 3) {
    /* checked by the loop */
  }

  else {
    reply(client, "1 a bad command\n");
  }

  return 0;
}

/* a pending client's command looked at again: done or not */
static void step(CTUI_HNODES *h, CLIENT *client) {
  const char *cmd = client->w[0];
  if (client->req) {
    int err;
    const char *rest = NULL;
    int answer = ctui_hnodes_answer(h, client->req, &err, &rest);

    if (answer == 1) {
      client->req = 0;
      if (err) {
        reply(client, "1 %s\n", strerror(err));
      }

      else {
        reply(client, "0 %s\n", rest ? rest : "");
      }

      return;
    }

    if (answer < 0) {
      client->req = 0;
      reply(client, "1 the app went\n");
      return;
    }

    if (now_ms() >= client->deadline) {
      client->req = 0;
      reply(client, "1 no answer in time\n");
    }
  }

  else if (strcmp(cmd, "wait") == 0) {
    const char *value = ctui_hnodes_get(h, client->w[1]);
    if (value && strcmp(value, client->w[2]) == 0) {
      reply(client, "0 ");
    }

    else if (now_ms() >= client->deadline) {
      reply(client, "1 reads \"%s\", not \"%s\"\n", value ? value : "(no node)",
            client->w[2]);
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

  char ctl[512];
  char sockf[512];
  char tmp[520];

  snprintf(ctl, sizeof ctl, "%s/ctl.sock", dir);
  snprintf(sockf, sizeof sockf, "%s/sock", dir);
  int listen_fd = unix_listen(ctl);

  if (listen_fd < 0) {
    ctui_hnodes_free(h);
    return 1;
  }

  /* the path whole or not at all: a script polls for the file */
  snprintf(tmp, sizeof tmp, "%s.tmp", sockf);
  FILE *file = fopen(tmp, "w");

  if (!file || fprintf(file, "%s\n", ctui_hnodes_path(h)) < 0 ||
      fclose(file) != 0 || rename(tmp, sockf) != 0) {
    fprintf(stderr, "uinodes: %s: %s\n", sockf, strerror(errno));
    close(listen_fd);
    unlink(ctl);
    ctui_hnodes_free(h);

    return 1;
  }

  struct sigaction action = {.sa_handler = on_signal};
  sigaction(SIGTERM, &action, NULL);
  sigaction(SIGINT, &action, NULL);
  signal(SIGPIPE, SIG_IGN);

  CLIENT clients[CLIENTS];
  for (int i = 0; i < CLIENTS; i++) {
    clients[i].fd = -1;
  }

  int quit = 0;
  while (!g_stop && !quit) {
    struct pollfd fds[64 + CLIENTS + 1];
    int count = ctui_hnodes_fds(h, fds, 64);
    int lidx = count;
    fds[count++] = (struct pollfd){.fd = listen_fd, .events = POLLIN};
    int cidx[CLIENTS];
    int pending = 0;

    for (int i = 0; i < CLIENTS; i++) {
      cidx[i] = -1;
      if (clients[i].fd >= 0 && !clients[i].got) {
        cidx[i] = count;
        fds[count++] = (struct pollfd){.fd = clients[i].fd, .events = POLLIN};
      }

      pending += clients[i].fd >= 0 && clients[i].got;
    }

    /* a wait looks again every 20 ms; else only what arrives */
    if (poll(fds, (nfds_t)count, pending ? 20 : 1000) < 0 && errno != EINTR) {
      break;
    }

    ctui_hnodes_pump(h);
    if (fds[lidx].revents & POLLIN) {
      int cfd = accept4(listen_fd, NULL, NULL, SOCK_CLOEXEC);
      int i = 0;

      while (i < CLIENTS && clients[i].fd >= 0) {
        i++;
      }

      if (cfd >= 0 && i < CLIENTS) {
        clients[i] = (CLIENT){.fd = cfd};
      }

      else if (cfd >= 0) {
        close(cfd);
      }
    }

    for (int i = 0; i < CLIENTS; i++) {
      CLIENT *client = &clients[i];
      if (cidx[i] >= 0 && (fds[cidx[i]].revents & (POLLIN | POLLHUP))) {
        ssize_t got_len = read(client->fd, client->in + client->len,
                               sizeof client->in - 1 - client->len);
        if (got_len <= 0) {
          close(client->fd);
          client->fd = -1;
          continue;
        }

        client->len += (size_t)got_len;
        client->in[client->len] = '\0';
        char *newline = strchr(client->in, '\n');

        if (newline) {
          *newline = '\0';
          client->got = 1;
          quit |= start(h, client);
        }

        else if (client->len == sizeof client->in - 1) {
          reply(client, "1 a line too long\n");
        }
      }

      if (client->fd >= 0 && client->got) {
        step(h, client);
      }
    }
  }

  for (int i = 0; i < CLIENTS; i++) {
    if (clients[i].fd >= 0) {
      close(clients[i].fd);
    }
  }

  close(listen_fd);
  unlink(ctl);
  unlink(sockf);
  ctui_hnodes_free(h);

  return 0;
}

/* a command sent, its answer printed: the exit status */
static int client(const char *dir, int argc, char **argv) {
  char line[LINE_MAX_];
  size_t off = 0;

  for (int i = 0; i < argc; i++) {
    if (strchr(argv[i], '\t') || strchr(argv[i], '\n')) {
      fprintf(stderr, "uinodes: no tabs or newlines in a word\n");
      return 1;
    }

    int written =
        snprintf(line + off, sizeof line - off, "%s%s", i ? "\t" : "", argv[i]);
    if (written < 0 || (size_t)written >= sizeof line - off) {
      fprintf(stderr, "uinodes: the command is too long\n");
      return 1;
    }

    off += (size_t)written;
  }

  if (off + 1 >= sizeof line) {
    return 1;
  }

  line[off++] = '\n';
  struct sockaddr_un addr = {.sun_family = AF_UNIX};

  if ((size_t)snprintf(addr.sun_path, sizeof addr.sun_path, "%s/ctl.sock",
                       dir) >= sizeof addr.sun_path) {
    fprintf(stderr, "uinodes: %s: too long for a socket\n", dir);
    return 1;
  }

  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
    fprintf(stderr, "uinodes: %s: %s\n", addr.sun_path, strerror(errno));
    return 1;
  }

  if (write(fd, line, off) != (ssize_t)off) {
    fprintf(stderr, "uinodes: %s\n", strerror(errno));
    close(fd);
    return 1;
  }

  char *got = NULL;
  size_t len = 0;
  size_t cap = 0;

  for (;;) {
    if (len + 4096 > cap) {
      cap = cap ? cap * 2 : 8192;
      char *buf = realloc(got, cap);

      if (!buf) {
        free(got);
        close(fd);
        return 1;
      }

      got = buf;
    }

    ssize_t got_len = read(fd, got + len, cap - len - 1);
    if (got_len <= 0) {
      break;
    }

    len += (size_t)got_len;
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
    }

    else {
      fprintf(stderr, "uinodes: %s %s: %s", argv[0], argc > 1 ? argv[1] : "",
              text);
    }
  }

  else {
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
