/* The hub's socket (hub.c): telling a live supervisor's hub from a stale
 * socket file, which keeps a second supervisor from taking over the live
 * one's sockets (super.c). */
/* mkdtemp() is POSIX, not C11 */
#define _GNU_SOURCE

#include "hub.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static void on_msg(CTUI_WM_HUB *hub, int client, const CTUI_WM_JSON *msg,
                   void *userdata) {
  (void)hub, (void)client, (void)msg, (void)userdata;
}

int main(void) {
  ctui_log_init(E_ALL);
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
