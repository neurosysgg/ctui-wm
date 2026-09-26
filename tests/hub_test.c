/* The hub's socket (hub.c): telling a live supervisor's hub from a stale
 * socket file, which keeps a second supervisor from taking over the live
 * one's sockets (super.c). And the directory it lives in: only ever one
 * of ours (config.c). */
/* mkdtemp() is POSIX, not C11 */
#define _GNU_SOURCE

#include "config.h"
#include "hub.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static void on_msg(CTUI_WM_HUB *hub, int client, const CTUI_WM_JSON *msg,
                   void *userdata) {
  (void)hub, (void)client, (void)msg, (void)userdata;
}

static void test_runtime_dir(void) {
  char base[] = "/tmp/ctui-wm-rt-XXXXXX", link[64], err[512];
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
  int bound = bind(fd, (struct sockaddr *)&addr, sizeof addr) == 0;
  close(fd);
  CTUI_TEST_ASSERT(bound && access(path, F_OK) == 0 &&
                       !ctui_wm_hub_alive(path),
                   "a stale socket file: nobody there");
  hub = ctui_wm_hub_open(path, on_msg, NULL);
  CTUI_TEST_ASSERT(hub && ctui_wm_hub_alive(path),
                   "a new hub replaces the stale file");
  ctui_wm_hub_close(hub);

  unlink(path);
  rmdir(dir);
  return ctui_test_summary();
}
