/* sway's side of the wlroots window list (sway.c): finding a window in a
 * GET_TREE reply, an output's origin, the placing command, and
 * ctui_wm_sway_place() against a fake sway (a forked child answering the
 * i3 IPC protocol on a socket). The Wayland side (wltop.c) runs against a
 * real nested sway/labwc (see HISTORY.md). */
/* mkdtemp, fork */
#define _GNU_SOURCE

#include "base/config.h"
#include "compositor/sway.h"
#include "compositor/windows.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

static char g_dir[] = "/tmp/ctui-wm-sway-XXXXXX";

/* two outputs; a tiled kitty (id 4), two zen windows (5 tiled, 7
 * floating, both titled differently), an X11 steam (9) */
static const char TREE[] =
    "{\"id\":1,\"type\":\"root\",\"nodes\":["
    " {\"id\":2,\"type\":\"output\",\"name\":\"DP-1\",\"nodes\":["
    "  {\"id\":3,\"type\":\"workspace\",\"nodes\":["
    "   {\"id\":4,\"type\":\"con\",\"app_id\":\"kitty\",\"name\":\"zsh\"},"
    "   {\"id\":5,\"type\":\"con\",\"app_id\":\"zen\",\"name\":\"Mail\"}],"
    "   \"floating_nodes\":["
    "   {\"id\":7,\"type\":\"floating_con\",\"app_id\":\"zen\","
    "    \"name\":\"News\"}]}]},"
    " {\"id\":8,\"type\":\"output\",\"name\":\"HDMI-A-1\",\"nodes\":["
    "  {\"id\":6,\"type\":\"workspace\",\"nodes\":["
    "   {\"id\":9,\"type\":\"con\",\"app_id\":null,"
    "    \"window_properties\":{\"class\":\"steam\"},\"name\":\"Steam\"}]}"
    "]}]}";

static const char OUTPUTS[] =
    "[{\"name\":\"HDMI-A-1\",\"rect\":{\"x\":0,\"y\":0,\"width\":2560,"
    "\"height\":1440}},{\"name\":\"DP-1\",\"rect\":{\"x\":2560,\"y\":0,"
    "\"width\":2560,\"height\":1440}}]";

static void test_tree(void) {
  char err[128] = "";
  CTUI_JSON *tree = ctui_json_parse(TREE, err, sizeof err);
  CTUI_TEST_ASSERT(tree != NULL, "the tree parses: %s", tree ? "" : err);
  CTUI_TEST_ASSERT(ctui_wm_sway_find(tree, "kitty", "zsh") == 4,
                   "a tiled window by app_id and title");
  CTUI_TEST_ASSERT(ctui_wm_sway_find(tree, "zen", "Mail") == 5 &&
                       ctui_wm_sway_find(tree, "zen", "News") == 7,
                   "the title picks between windows of one app, floating "
                   "ones included");
  CTUI_TEST_ASSERT(ctui_wm_sway_find(tree, "zen", "(retitled)") == 7,
                   "no title match: the newest window of the app");
  CTUI_TEST_ASSERT(ctui_wm_sway_find(tree, "steam", "Steam") == 9,
                   "an X11 window by its class");
  CTUI_TEST_ASSERT(ctui_wm_sway_find(tree, "nope", "") == -1,
                   "an app with no window: -1");
  ctui_json_free(tree);

  CTUI_JSON *outs = ctui_json_parse(OUTPUTS, err, sizeof err);
  int x = -1, y = -1;
  CTUI_TEST_ASSERT(ctui_wm_sway_output_origin(outs, "DP-1", &x, &y) == 0 &&
                       x == 2560 && y == 0,
                   "an output's origin");
  CTUI_TEST_ASSERT(ctui_wm_sway_output_origin(outs, "WL-1", &x, &y) == -1,
                   "an unknown output: -1");
  ctui_json_free(outs);

  CTUI_BUF b = {0};
  ctui_wm_sway_place_cmd(&b, 7, 2995, 40, 2115, 1360);
  CTUI_TEST_ASSERT(strcmp(b.s, "[con_id=7] floating enable, resize set "
                               "width 2115 px height 1360 px, move absolute "
                               "position 2995 px 40 px, focus") == 0,
                   "the placing command: %s", b.s);
  free(b.s);
}

/* --- a fake sway --- */

static int read_all(int fd, void *buf, size_t n) {
  for (size_t off = 0; off < n;) {
    ssize_t r = read(fd, (char *)buf + off, n - off);
    if (r <= 0) {
      return -1;
    }
    off += (size_t)r;
  }
  return 0;
}

static void answer(int fd, uint32_t type, const char *body) {
  uint32_t len = (uint32_t)strlen(body);
  char head[14];
  memcpy(head, "i3-ipc", 6);
  memcpy(head + 6, &len, 4);
  memcpy(head + 10, &type, 4);
  if (write(fd, head, sizeof head) != sizeof head ||
      write(fd, body, len) != (ssize_t)len) {
    _exit(3);
  }
}

/* answers one client until it hangs up; a RUN_COMMAND's payload goes to
 * <dir>/cmd, and is answered with success unless it names con 5 */
static void fake_sway(int lfd) {
  int fd = accept(lfd, NULL, NULL);
  char head[14];
  while (fd >= 0 && read_all(fd, head, sizeof head) == 0) {
    uint32_t len, type;
    memcpy(&len, head + 6, 4);
    memcpy(&type, head + 10, 4);
    char *body = calloc(1, (size_t)len + 1);
    read_all(fd, body, len);
    if (type == 3) {
      answer(fd, type, OUTPUTS);
    } else if (type == 4) {
      answer(fd, type, TREE);
    } else if (type == 0) {
      char path[128];
      snprintf(path, sizeof path, "%s/cmd", g_dir);
      FILE *f = fopen(path, "w");
      if (f) {
        fputs(body, f);
        fclose(f);
      } else {
        CTUI_TEST_ASSERT(0, "can't write %s", path);
      }
      answer(fd, type,
             strstr(body, "con_id=5]")
                 ? "[{\"success\":false,\"error\":\"nope\"}]"
                 : "[{\"success\":true}]");
    }
    free(body);
  }
  _exit(0);
}

/* runs ctui_wm_sway_place() against a fresh fake; *cmd gets the command
 * it received ("" if none) */
static int place(const char *app_id, const char *title, const char *output,
                 char *cmd, size_t cap) {
  char sock[128], path[128];
  snprintf(sock, sizeof sock, "%s/sway.sock", g_dir);
  snprintf(path, sizeof path, "%s/cmd", g_dir);
  unlink(sock);
  unlink(path);
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  strcpy(addr.sun_path, sock);
  int lfd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (lfd < 0 || bind(lfd, (struct sockaddr *)&addr, sizeof addr) != 0) {
    CTUI_TEST_ASSERT(0, "a socket for the fake sway");
    if (lfd >= 0) {
      close(lfd);
    }
    cmd[0] = '\0';
    return -1;
  }
  listen(lfd, 1);
  pid_t pid = fork();
  if (pid == 0) {
    fake_sway(lfd);
  }
  close(lfd);
  int rc = ctui_wm_sway_place(sock, app_id, title, output, 435, 40, 2115, 1360);
  waitpid(pid, NULL, 0);
  cmd[0] = '\0';
  FILE *f = fopen(path, "r");
  if (f) {
    size_t n = fread(cmd, 1, cap - 1, f);
    cmd[n] = '\0';
    fclose(f);
  }
  return rc;
}

static void test_place(void) {
  char cmd[512];
  CTUI_TEST_ASSERT(place("zen", "News", "DP-1", cmd, sizeof cmd) == 0 &&
                       strcmp(cmd, "[con_id=7] floating enable, resize set "
                                   "width 2115 px height 1360 px, move "
                                   "absolute position 2995 px 40 px, "
                                   "focus") == 0,
                   "placing asks for the tree, then moves the window in "
                   "layout coordinates: %s",
                   cmd);
  CTUI_TEST_ASSERT(place("zen", "Mail", "DP-1", cmd, sizeof cmd) == -1 &&
                       strstr(cmd, "con_id=5]"),
                   "a command sway refuses: -1");
  CTUI_TEST_ASSERT(place("nope", "", "DP-1", cmd, sizeof cmd) == -1 && !cmd[0],
                   "no such window: -1, no command");
  CTUI_TEST_ASSERT(place("kitty", "zsh", "WL-9", cmd, sizeof cmd) == -1 &&
                       !cmd[0],
                   "no such output: -1, no command");
  char gone[160];
  snprintf(gone, sizeof gone, "%s/gone.sock", g_dir);
  CTUI_TEST_ASSERT(ctui_wm_sway_place(gone, "zen", "", "DP-1", 0, 0, 1, 1) ==
                       -1,
                   "no sway at the socket: -1");
}

/* the store's typed side, as the wlr backend fills it */
static void test_store(void) {
  CTUI_WM_WINDOWS ws;
  ctui_wm_windows_init(&ws);
  CTUI_WM_WINDOW w = {.id = "wlr-1", .app = "zen", .cls = "zen"};
  CTUI_TEST_ASSERT(ctui_wm_windows_set(&ws, &w) == 1 &&
                       strcmp(ws.windows[0].caption, "") == 0 &&
                       strcmp(ws.windows[0].output, "") == 0,
                   "NULL fields come in as \"\"");
  CTUI_TEST_ASSERT(ctui_wm_windows_set(&ws, &w) == 0,
                   "the same again is no change");
  CTUI_TEST_ASSERT(ctui_wm_windows_set_active(&ws, "wlr-1") == 1 &&
                       ctui_wm_windows_set_active(&ws, "wlr-1") == 0,
                   "the active window, once");
  CTUI_TEST_ASSERT(
      ctui_wm_windows_command(&ws, "activate", "wlr-1") == -1 &&
          ctui_wm_windows_place(&ws, "wlr-1", "DP-1", 0, 0, 1, 1) == -1 &&
          ctui_wm_windows_next_ms(&ws, 0) == -1,
      "no backend: commands refused, no deadline");
  CTUI_BUF b = {0};
  ctui_wm_windows_json(&ws, &b);
  CTUI_TEST_ASSERT(strstr(b.s, "\"desktops\":[]") &&
                       strstr(b.s, "\"active\":\"wlr-1\",\"desktop\":\"\"}"),
                   "no desktops: on all of them, no current one");
  free(b.s);
  CTUI_TEST_ASSERT(ctui_wm_windows_remove(&ws, "wlr-1") == 1 && ws.count == 0,
                   "removed");
  ctui_wm_windows_free(&ws);
}

static CTUI_WM_CONFIG *load(const char *json, char *err, size_t cap) {
  char path[128];
  snprintf(path, sizeof path, "%s/config.json", g_dir);
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(json, f);
    fclose(f);
  } else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }
  return ctui_wm_config_load(path, err, cap);
}

static void test_config(void) {
  char err[512] = "";
  CTUI_WM_CONFIG *cfg =
      load("{\"windows\": {}, \"screens\": {}}", err, sizeof err);
  CTUI_TEST_ASSERT(cfg && cfg->windows &&
                       strcmp(cfg->windows_backend, "auto") == 0,
                   "\"windows\": {} picks the backend itself");
  ctui_wm_config_free(cfg);
  cfg = load("{\"windows\": {\"backend\": \"wlr\"}, \"screens\": {}}", err,
             sizeof err);
  CTUI_TEST_ASSERT(cfg && strcmp(cfg->windows_backend, "wlr") == 0,
                   "or is told");
  ctui_wm_config_free(cfg);
  cfg = load("{\"windows\": {\"backend\": \"x11\"}, \"screens\": {}}", err,
             sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "\"backend\" must be"),
                   "an unknown backend is an error: %s", err);
  ctui_wm_config_free(cfg);
}

int main(void) {
  ctui_log_init(E_ALL);
  if (!mkdtemp(g_dir)) {
    perror("mkdtemp");
    return 1;
  }
  test_tree();
  test_place();
  test_store();
  test_config();
  char cmd[160];
  snprintf(cmd, sizeof cmd, "rm -rf %s", g_dir);
  if (system(cmd) != 0) {
    printf("couldn't clean up %s\n", g_dir);
  }
  return ctui_test_summary();
}
