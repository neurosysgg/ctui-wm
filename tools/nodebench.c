/* Control nodes measured (notes/nodes.md n4): ctui-nodefs on a scratch
 * mount, an owner process publishing through ctui's node/node.h, and the
 * measurements taken here with plain syscalls, as any tool would see the
 * files.
 *
 *   nodebench [--nodefs PATH] scale N...    publish, memory, ls -R, find
 *   nodebench [--nodefs PATH] rtt [K]       writes and reads, K each
 *   nodebench [--nodefs PATH] notify HZ MS [SLOW]  an owner setting a value at
 * HZ for MS: what each reader shape sees, and how late (a reader taking SLOW ms
 * a wakeup) nodebench [--nodefs PATH] inotify       what inotify reports, if
 * anything
 *
 * The mount and the socket live in a fresh /tmp directory (a unix socket's
 * path is short), removed at the end. Times are CLOCK_MONOTONIC. */
#define _GNU_SOURCE

#include "ctui.h"
#include "node/node.h"

#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <inttypes.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

static char dir[64], mnt[128], sock[128];
static pid_t daemon_pid, owner_pid;

static double now_us(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec / 1e3;
}

static int cmp_double(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return x < y ? -1 : x > y;
}

/* median and p99 of v[0..n) (sorted on the way) */
static void stats(const char *what, double *v, int n) {
  if (n <= 0) {
    printf("  %-34s (none)\n", what);
    return;
  }
  qsort(v, (size_t)n, sizeof *v, cmp_double);
  printf("  %-34s median %8.1f us   p99 %8.1f us   max %8.1f us  (n=%d)\n",
         what, v[n / 2], v[(n * 99) / 100], v[n - 1], n);
}

static long rss_kb(pid_t pid) {
  char path[64], line[256];
  snprintf(path, sizeof path, "/proc/%d/status", (int)pid);
  FILE *f = fopen(path, "r");
  long kb = -1;
  while (f && fgets(line, sizeof line, f)) {
    if (strncmp(line, "VmRSS:", 6) == 0) {
      kb = atol(line + 6);
    }
  }
  if (f) {
    fclose(f);
  }
  return kb;
}

/* --- the daemon --- */

static void daemon_start(const char *exe) {
  char *argv[] = {(char *)exe, "--mount", mnt, "--socket", sock, NULL};
  if (posix_spawn(&daemon_pid, exe, NULL, NULL, argv, environ) != 0) {
    perror(exe);
    exit(1);
  }
  for (int i = 0; i < 200; i++) {
    struct stat st;
    char ev[160];
    snprintf(ev, sizeof ev, "%s/events", mnt);
    if (stat(ev, &st) == 0 && access(sock, F_OK) == 0) {
      return;
    }
    usleep(10000);
  }
  fprintf(stderr, "nodebench: %s never mounted on %s\n", exe, mnt);
  exit(1);
}

static void cleanup(void) {
  if (owner_pid > 0) {
    kill(owner_pid, SIGTERM);
    waitpid(owner_pid, NULL, 0);
    owner_pid = 0;
  }
  if (daemon_pid > 0) {
    kill(daemon_pid, SIGTERM);
    waitpid(daemon_pid, NULL, 0);
    daemon_pid = 0;
  }
  rmdir(mnt);
  unlink(sock);
  rmdir(dir);
}

/* --- the owner (a child of ours) --- */

/* min > max: no range (a time in us) */
static const CTUI_NODE_TYPE T_INT = {
    .kind = CTUI_NODE_INT, .min = 1, .max = 0, .flags = CTUI_NODE_WRITABLE};
static const CTUI_NODE_TYPE T_FLOAT = {.kind = CTUI_NODE_FLOAT,
                                       .unit = "dB",
                                       .min = -60,
                                       .max = 12,
                                       .flags = CTUI_NODE_WRITABLE |
                                                CTUI_NODE_CLAMP};

static int take(CTUI_NODE *n, const CTUI_NODE_VALUE *v, CTUI_BUF *reply,
                void *user) {
  (void)n;
  (void)v;
  (void)reply;
  (void)user;
  return 0;
}
static const CTUI_NODE_OPS OPS = {.on_write = take};

/* a made-up DAW: tracks of devices of parameters, n nodes in all, plus
 * "tick" (what notify sets) */
static void owner_publish(CTUI_NODES *ns, int n) {
  ctui_node_publish(ns, "tick", &T_INT, &OPS, NULL);
  for (int i = 0; i < n; i++) {
    ctui_node_publishf(ns, &T_FLOAT, &OPS, NULL, "tracks/%d/devices/%d/p%d",
                       i / 256, (i / 16) % 16, i % 16);
  }
}

/* runs the owner: publishes n nodes, then sets "tick" to the time at hz
 * for ms (0: never) and keeps answering writes until killed */
static pid_t owner_start(int n, int hz, int ms) {
  fflush(NULL);
  pid_t pid = fork();
  if (pid != 0) {
    return pid;
  }
  setenv("CTUI_NODES_SOCK", sock, 1);
  CTUI_NODES *ns = ctui_nodes_open("nodebench", 0);
  owner_publish(ns, n);
  while (ctui_nodes_fd(ns) < 0) {
    ctui_nodes_connect(ns);
    usleep(5000);
  }
  CTUI_NODE *tick = ctui_nodes_find(ns, "tick");
  double start = now_us(), next = start;
  double period = hz > 0 ? 1e6 / hz : 0;
  for (;;) {
    struct pollfd p = {
        .fd = ctui_nodes_fd(ns),
        .events = (short)(POLLIN | (ctui_nodes_pending(ns) ? POLLOUT : 0))};
    int wait = -1;
    if (hz > 0 && now_us() - start < ms * 1000.0) {
      double left = next - now_us();
      wait = left > 0 ? (int)(left / 1000) : 0;
    }
    if (poll(&p, 1, wait) > 0) {
      ctui_nodes_dispatch(ns);
    }
    if (hz > 0 && now_us() >= next && now_us() - start < ms * 1000.0) {
      ctui_node_set_int(tick, (int64_t)now_us());
      next += period;
    }
    if (ctui_nodes_fd(ns) < 0) {
      _exit(0);
    }
  }
}

/* the owner's directory under the mount, once its last node is there */
static int owner_ready(const char *last, double *took_us) {
  char path[400];
  snprintf(path, sizeof path, "%s/%d/%s", mnt, (int)owner_pid, last);
  double t0 = now_us();
  for (int i = 0; i < 6000; i++) {
    if (access(path, F_OK) == 0) {
      if (took_us) {
        *took_us = now_us() - t0;
      }
      return 0;
    }
    usleep(500);
  }
  return -1;
}

static void node_path(char *out, size_t cap, const char *rel) {
  snprintf(out, cap, "%s/%d/%s", mnt, (int)owner_pid, rel);
}

/* --- scale --- */

static long walked;
static int walk_one(const char *p, const struct stat *st, int flag,
                    struct FTW *ftw) {
  (void)p;
  (void)st;
  (void)flag;
  (void)ftw;
  walked++;
  return 0;
}

static void last_param(int n, char *out, size_t cap) {
  if (n <= 0) {
    snprintf(out, cap, "tick");
    return;
  }
  int i = n - 1;
  snprintf(out, cap, "tracks/%d/devices/%d/p%d", i / 256, (i / 16) % 16,
           i % 16);
}

static void bench_scale(int n) {
  long before = rss_kb(daemon_pid);
  double t0 = now_us();
  owner_pid = owner_start(n, 0, 0);
  char last[128];
  last_param(n, last, sizeof last);
  double wait;
  if (owner_ready(last, &wait) != 0) {
    printf("  %d nodes: never showed up\n", n);
    return;
  }
  double published = now_us() - t0;
  usleep(100000);
  long after = rss_kb(daemon_pid);
  char root[200];
  node_path(root, sizeof root, "");
  walked = 0;
  double w0 = now_us();
  nftw(root, walk_one, 16, FTW_PHYS);
  double walk = now_us() - w0;
  long entries = walked;
  char cmd[400];
  snprintf(cmd, sizeof cmd, "find %s -name p7 > /dev/null", root);
  double f0 = now_us();
  if (system(cmd) != 0) {
    printf("  find failed\n");
  }
  double find = now_us() - f0;
  char path[400], buf[256];
  double x0 = now_us();
  node_path(path, sizeof path, last);
  for (int i = 0; i < 1000; i++) {
    (void)!getxattr(path, "user.node.range", buf, sizeof buf);
  }
  double xattr = (now_us() - x0) / 1000;
  printf("  %6d nodes: published (owner start to the last one visible) "
         "%8.1f ms\n"
         "                daemon RSS %ld -> %ld kB: %.0f bytes a node\n"
         "                ls -R walk (nftw, %ld entries) %8.1f ms, "
         "find -name %8.1f ms, getxattr %.1f us\n",
         n, published / 1000, before, after,
         n ? (double)(after - before) * 1024 / n : 0.0, entries, walk / 1000,
         find / 1000, xattr);
  kill(owner_pid, SIGTERM);
  waitpid(owner_pid, NULL, 0);
  owner_pid = 0;
  usleep(200000); /* its directory goes */
}

/* --- round trips --- */

static void bench_rtt(int k) {
  owner_pid = owner_start(16, 0, 0);
  if (owner_ready("tracks/0/devices/0/p15", NULL) != 0) {
    printf("  never showed up\n");
    return;
  }
  char path[400];
  node_path(path, sizeof path, "tracks/0/devices/0/p3");
  double *v = calloc((size_t)k, sizeof *v);
  int fd = open(path, O_RDWR);
  int n = 0;
  for (int i = 0; i < k && fd >= 0; i++) {
    char text[32];
    int len = snprintf(text, sizeof text, "%d\n", -(i % 50));
    double t = now_us();
    if (pwrite(fd, text, (size_t)len, 0) == len) {
      v[n++] = now_us() - t;
    }
  }
  stats("write(2), file kept open", v, n);
  n = 0;
  for (int i = 0; i < k && fd >= 0; i++) {
    char text[64];
    double t = now_us();
    if (pread(fd, text, sizeof text, 0) > 0) {
      v[n++] = now_us() - t;
    }
  }
  stats("read(2), file kept open", v, n);
  if (fd >= 0) {
    close(fd);
  }
  n = 0;
  for (int i = 0; i < k; i++) {
    double t = now_us();
    int f = open(path, O_WRONLY | O_TRUNC);
    if (f >= 0 && write(f, "-6\n", 3) == 3) {
      close(f);
      v[n++] = now_us() - t;
    } else if (f >= 0) {
      close(f);
    }
  }
  stats("open+write+close (echo x > f)", v, n);
  n = 0;
  for (int i = 0; i < k; i++) {
    char text[64];
    double t = now_us();
    int f = open(path, O_RDONLY);
    if (f >= 0 && read(f, text, sizeof text) > 0) {
      close(f);
      v[n++] = now_us() - t;
    } else if (f >= 0) {
      close(f);
    }
  }
  stats("open+read+close (cat f)", v, n);
  n = 0;
  char batch[256];
  node_path(batch, sizeof batch, "batch");
  const char *lines = "tracks/0/devices/0/p1 -3\ntracks/0/devices/0/p2 -4\n"
                      "tracks/0/devices/0/p3 -5\ntracks/0/devices/0/p4 -6\n";
  int bfd = open(batch, O_WRONLY);
  for (int i = 0; i < k && bfd >= 0; i++) {
    double t = now_us();
    if (write(bfd, lines, strlen(lines)) == (ssize_t)strlen(lines)) {
      v[n++] = now_us() - t;
    }
  }
  if (bfd >= 0) {
    close(bfd);
  }
  stats("a batch of 4, file kept open", v, n);
  free(v);
}

/* --- notification shapes --- */

/* reads "tick" from fd at 0: the owner's time it was set at */
static int64_t read_tick(int fd) {
  char text[64];
  ssize_t r = pread(fd, text, sizeof text - 1, 0);
  if (r <= 0) {
    return -1;
  }
  text[r] = '\0';
  return strtoll(text, NULL, 10);
}

/* slow_ms: the reader's time per wakeup (a screen redrawing) */
static void bench_notify(int hz, int ms, int slow_ms) {
  /* readers open before the owner so they see every set */
  owner_pid = owner_start(0, 0, 0);
  if (owner_ready("tick", NULL) != 0) {
    printf("  never showed up\n");
    return;
  }
  kill(owner_pid, SIGTERM);
  waitpid(owner_pid, NULL, 0);
  owner_pid = 0;
  usleep(200000);
  char evpath[200];
  snprintf(evpath, sizeof evpath, "%s/events", mnt);
  int ev = open(evpath, O_RDONLY | O_NONBLOCK);
  owner_pid = owner_start(0, hz, ms);
  if (owner_ready("tick", NULL) != 0) {
    printf("  never showed up\n");
    return;
  }
  char path[400];
  node_path(path, sizeof path, "tick");
  int pf = open(path, O_RDONLY);
  read_tick(pf);
  int expected = (int)((long)hz * ms / 1000);
  double *lat_poll = calloc((size_t)expected + 64, sizeof *lat_poll);
  double *lat_ev = calloc((size_t)expected + 64, sizeof *lat_ev);
  int n_poll = 0, n_ev = 0, wakeups = 0, lost = 0;
  int64_t last_poll = 0;
  char buf[65536], line[256];
  size_t have = 0;
  double end = now_us() + ms * 1000.0 + 300000;
  while (now_us() < end) {
    struct pollfd p[2] = {{.fd = pf, .events = POLLPRI},
                          {.fd = ev, .events = POLLIN}};
    if (poll(p, 2, 50) <= 0) {
      continue;
    }
    double at = now_us();
    if (slow_ms > 0) {
      usleep((useconds_t)slow_ms * 1000);
      at = now_us();
    }
    if (p[0].revents & (POLLPRI | POLLIN)) {
      wakeups++;
      int64_t t = read_tick(pf);
      if (t > 0 && t != last_poll && n_poll < expected + 64) {
        lat_poll[n_poll++] = at - (double)t;
        last_poll = t;
      }
    }
    if (p[1].revents & POLLIN) {
      ssize_t r = read(ev, buf + have, sizeof buf - have - 1);
      if (r > 0) {
        have += (size_t)r;
        buf[have] = '\0';
        char *s = buf, *nl;
        while ((nl = memchr(s, '\n', have - (size_t)(s - buf)))) {
          size_t len = (size_t)(nl - s);
          memcpy(line, s, len < sizeof line - 1 ? len : sizeof line - 1);
          line[len < sizeof line - 1 ? len : sizeof line - 1] = '\0';
          s = nl + 1;
          const char *v = strstr(line, "/tick ");
          if (strncmp(line, "set ", 4) == 0 && v && n_ev < expected + 64) {
            lat_ev[n_ev++] = at - (double)strtoll(v + 6, NULL, 10);
          } else if (strcmp(line, "lost") == 0) {
            lost++;
          }
        }
        have -= (size_t)(s - buf);
        memmove(buf, s, have);
      }
    }
  }
  printf("  %d Hz for %d ms: %d sets; the reader %d ms a wakeup\n", hz, ms,
         expected, slow_ms);
  printf("  poll(2) on the node (a generation per open file): %d wakeups, "
         "%d values seen (%.0f %%)\n",
         wakeups, n_poll, expected ? 100.0 * n_poll / expected : 0);
  stats("  set -> poll reader", lat_poll, n_poll);
  printf("  the root's events (a queue per reader): %d lines%s\n", n_ev,
         lost ? " (and lost)" : "");
  stats("  set -> events reader", lat_ev, n_ev);
  free(lat_poll);
  free(lat_ev);
  close(pf);
  close(ev);
}

/* --- inotify --- */

static void bench_inotify(void) {
  owner_pid = owner_start(0, 50, 300);
  if (owner_ready("tick", NULL) != 0) {
    printf("  never showed up\n");
    return;
  }
  char path[400];
  node_path(path, sizeof path, "tick");
  int in = inotify_init1(IN_NONBLOCK);
  int wd = inotify_add_watch(
      in, path, IN_MODIFY | IN_ATTRIB | IN_CLOSE_WRITE | IN_OPEN | IN_ACCESS);
  printf("  watch on a node: %s\n", wd >= 0 ? "taken" : strerror(errno));
  usleep(500000); /* the owner's sets (50 Hz, 300 ms) */
  char buf[4096];
  int owner_events = 0;
  ssize_t r;
  while ((r = read(in, buf, sizeof buf)) > 0) {
    for (char *p = buf; p < buf + r;) {
      owner_events++;
      p += sizeof(struct inotify_event) + ((struct inotify_event *)p)->len;
    }
  }
  int f = open(path, O_WRONLY | O_TRUNC);
  if (f >= 0) {
    (void)!write(f, "7\n", 2);
    close(f);
  }
  usleep(50000);
  unsigned mask = 0;
  int writer_events = 0;
  while ((r = read(in, buf, sizeof buf)) > 0) {
    for (char *p = buf; p < buf + r;) {
      struct inotify_event *e = (struct inotify_event *)p;
      mask |= e->mask;
      writer_events++;
      p += sizeof *e + e->len;
    }
  }
  printf("  the owner's ~15 sets: %d events\n", owner_events);
  printf("  a writer's echo: %d events (%s%s%s%s)\n", writer_events,
         mask & IN_OPEN ? "OPEN " : "", mask & IN_MODIFY ? "MODIFY " : "",
         mask & IN_ATTRIB ? "ATTRIB " : "",
         mask & IN_CLOSE_WRITE ? "CLOSE_WRITE" : "");
  close(in);
}

int main(int argc, char **argv) {
  const char *exe = "./ctui-nodefs";
  int a = 1;
  if (a + 1 < argc && strcmp(argv[a], "--nodefs") == 0) {
    exe = argv[a + 1];
    a += 2;
  }
  if (a >= argc) {
    fprintf(stderr, "usage: nodebench [--nodefs PATH] scale N... | rtt [K] |"
                    " notify HZ MS [SLOW] | inotify\n");
    return 2;
  }
  ctui_log_init(E_WRN);
  snprintf(dir, sizeof dir, "/tmp/nodebench.XXXXXX");
  if (!mkdtemp(dir)) {
    perror("mkdtemp");
    return 1;
  }
  snprintf(mnt, sizeof mnt, "%s/m", dir);
  snprintf(sock, sizeof sock, "%s/s", dir);
  mkdir(mnt, 0700);
  signal(SIGPIPE, SIG_IGN);
  daemon_start(exe);
  const char *what = argv[a++];
  if (strcmp(what, "scale") == 0) {
    for (; a < argc; a++) {
      bench_scale(atoi(argv[a]));
    }
  } else if (strcmp(what, "rtt") == 0) {
    bench_rtt(a < argc ? atoi(argv[a]) : 2000);
  } else if (strcmp(what, "notify") == 0 && a + 1 < argc) {
    bench_notify(atoi(argv[a]), atoi(argv[a + 1]),
                 a + 2 < argc ? atoi(argv[a + 2]) : 0);
  } else if (strcmp(what, "inotify") == 0) {
    bench_inotify();
  } else {
    fprintf(stderr, "nodebench: %s?\n", what);
  }
  cleanup();
  return 0;
}
