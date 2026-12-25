/* The hub's socket (hub.c): telling a live supervisor's hub from a stale
 * socket file, which keeps a second supervisor from taking over the live
 * one's sockets (super.c). And the directory it lives in: only ever one
 * of ours (config.c). */
/* mkdtemp() is POSIX, not C11 */
#define _GNU_SOURCE

#include "base/config.h"
#include "base/hub.h"

#include "ctui.h"
#include "ctui_test.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static void on_msg(CTUI_WM_HUB *hub, int client, const CTUI_JSON *msg,
                   void *userdata) {
  (void)hub, (void)client, (void)msg, (void)userdata;
}

static void test_runtime_dir(void) {
  char base[] = "/tmp/ctui-wm-rt-XXXXXX";
  char link[64];
  char err[512];

  CTUI_TEST_ASSERT(mkdtemp(base) != NULL, "a scratch runtime dir");
  setenv("XDG_RUNTIME_DIR", base, 1);
  const char *dir = ctui_wm_runtime_dir();

  CTUI_TEST_ASSERT(strncmp(dir, base, strlen(base)) == 0 &&
                       strcmp(dir + strlen(base), "/ctui-wm") == 0,
                   "under $XDG_RUNTIME_DIR: %s", dir);
  CTUI_TEST_ASSERT(ctui_wm_runtime_dir_trusted(err, sizeof err) == 0,
                   "made, 0700, ours");
  chmod(dir, 0755);
  CTUI_TEST_ASSERT(ctui_wm_runtime_dir_trusted(err, sizeof err) != 0,
                   "others may enter: refused (%s)", err);
  rmdir(dir);
  snprintf(link, sizeof link, "%s/elsewhere", base);
  mkdir(link, 0700);
  symlink(link, dir);
  CTUI_TEST_ASSERT(ctui_wm_runtime_dir_trusted(err, sizeof err) != 0,
                   "a link, even to a good directory: refused");
  unlink(dir);
  rmdir(link);
  rmdir(base);

  unsetenv("XDG_RUNTIME_DIR");
  char want[64];

  snprintf(want, sizeof want, "/tmp/ctui-wm-%u", (unsigned)getuid());
  CTUI_TEST_ASSERT(strcmp(ctui_wm_runtime_dir(), want) == 0 &&
                       strncmp(ctui_wm_hub_socket(), want, strlen(want)) == 0,
                   "without it: a /tmp dir per user (%s)", want);
}

/* M6: every hub widget of a zone holds its own connection, and the
 * user's config alone has ~25 of them; the old cap of 32 left a popup or
 * two refused */
static void test_many_clients(const char *path) {
  enum { N = 40 };
  CTUI_WM_HUB *hub = ctui_wm_hub_open(path, on_msg, NULL);
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  snprintf(addr.sun_path, sizeof addr.sun_path, "%s", path);
  int fds[N];
  int i = 0;

  for (int round = 0; round < 400 && ctui_wm_hub_count(hub, "w") < N; round++) {
    /* one at a time, the hub taking each: a blocking connect() past the
     * backlog would wait on the hub forever */
    if (i < N) {
      fds[i] = socket(AF_UNIX, SOCK_STREAM, 0);
      if (fds[i] >= 0 &&
          connect(fds[i], (struct sockaddr *)&addr, sizeof addr) == 0) {
        (void)!write(fds[i], "{\"hello\":\"w\"}\n", 14);
      }

      i++;
    }

    struct pollfd pfds[CTUI_WM_HUB_MAX_CLIENTS + 1];
    int count = ctui_wm_hub_prepare(hub, pfds, CTUI_WM_HUB_MAX_CLIENTS + 1);

    if (poll(pfds, (nfds_t)count, 20) > 0) {
      ctui_wm_hub_dispatch(hub, pfds, count);
    }
  }

  CTUI_TEST_ASSERT(ctui_wm_hub_count(hub, "w") == N,
                   "%d clients at once are all taken (%d)", N,
                   ctui_wm_hub_count(hub, "w"));
  for (int k = 0; k < i; k++) {
    close(fds[k]);
  }

  ctui_wm_hub_close(hub);
}

/* a snapshot bigger than the socket buffer (a long notification history)
 * used to drop its client, which reconnected for the same snapshot, and
 * so on: it now waits in the hub and goes out as the client reads */
static void test_big_snapshot(const char *path) {
  CTUI_WM_HUB *hub = ctui_wm_hub_open(path, on_msg, NULL);
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  snprintf(addr.sun_path, sizeof addr.sun_path, "%s", path);
  int fd = socket(AF_UNIX, SOCK_STREAM, 0);

  if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
    CTUI_TEST_ASSERT(0, "a client connects");
  }

  (void)!write(fd, "{\"hello\":\"w\"}\n", 14);
  struct pollfd pfds[CTUI_WM_HUB_MAX_CLIENTS + 1];

  for (int round = 0; round < 50 && ctui_wm_hub_count(hub, "w") < 1; round++) {
    int count = ctui_wm_hub_prepare(hub, pfds, CTUI_WM_HUB_MAX_CLIENTS + 1);
    if (poll(pfds, (nfds_t)count, 20) > 0) {
      ctui_wm_hub_dispatch(hub, pfds, count);
    }
  }

  size_t big = 2u << 20;
  char *line = malloc(big + 1);

  memset(line, 'x', big);
  line[big] = '\0';
  ctui_wm_hub_broadcast(hub, "w", line);
  ctui_wm_hub_broadcast(hub, "w", "after");
  size_t got = 0;
  size_t lines = 0;
  char buf[65536];

  for (int round = 0; round < 2000 && lines < 2; round++) {
    int total = ctui_wm_hub_prepare(hub, pfds, CTUI_WM_HUB_MAX_CLIENTS + 1);
    pfds[total++] = (struct pollfd){.fd = fd, .events = POLLIN};
    poll(pfds, (nfds_t)total, 20);
    ctui_wm_hub_dispatch(hub, pfds, total - 1);

    if (pfds[total - 1].revents & POLLIN) {
      ssize_t got_len = read(fd, buf, sizeof buf);
      if (got_len <= 0) {
        break;
      }

      for (ssize_t k = 0; k < got_len; k++) {
        lines += buf[k] == '\n';
      }

      got += (size_t)got_len;
    }
  }

  CTUI_TEST_ASSERT(lines == 2 && got == big + 1 + 6 &&
                       ctui_wm_hub_count(hub, "w") == 1,
                   "a 2 MiB line arrives whole, the next after it, the "
                   "client kept (%zu bytes, %zu lines)",
                   got, lines);
  free(line);
  close(fd);
  ctui_wm_hub_close(hub);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_runtime_dir();
  char dir[] = "/tmp/ctui-wm-hub-XXXXXX";
  CTUI_TEST_ASSERT(mkdtemp(dir) != NULL, "a scratch dir");
  char path[64];

  snprintf(path, sizeof path, "%s/hub.sock", dir);

  CTUI_TEST_ASSERT(!ctui_wm_hub_alive(path), "no socket: nobody there");

  CTUI_WM_HUB *hub = ctui_wm_hub_open(path, on_msg, NULL);
  CTUI_TEST_ASSERT(hub && ctui_wm_hub_alive(path), "a listening hub answers");
  ctui_wm_hub_close(hub);
  CTUI_TEST_ASSERT(!ctui_wm_hub_alive(path), "closed: nobody there");

  /* what a killed supervisor leaves behind: the file, nobody listening */
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  snprintf(addr.sun_path, sizeof addr.sun_path, "%s", path);
  int fd = socket(AF_UNIX, SOCK_STREAM, 0);
  int bound = fd >= 0 && bind(fd, (struct sockaddr *)&addr, sizeof addr) == 0;

  if (fd >= 0) {
    close(fd);
  }

  CTUI_TEST_ASSERT(bound && access(path, F_OK) == 0 && !ctui_wm_hub_alive(path),
                   "a stale socket file: nobody there");
  hub = ctui_wm_hub_open(path, on_msg, NULL);
  CTUI_TEST_ASSERT(hub && ctui_wm_hub_alive(path),
                   "a new hub replaces the stale file");
  ctui_wm_hub_close(hub);

  test_many_clients(path);
  test_big_snapshot(path);

  unlink(path);
  rmdir(dir);
  return ctui_test_summary();
}
