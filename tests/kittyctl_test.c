/* The kitty remote-control client (kittyctl.c) against a fake kitty: a
 * unix socket served by a forked child, so the wire format and the
 * transport's failure modes can be checked without a real kitty. */
/* fork/sockets/mkdtemp are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "base/kittyctl.h"

#include "ctui.h"
#include "ctui_test.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static char g_dir[] = "/tmp/ctui-wm-kittyctl-XXXXXX";

typedef enum {
  SERVE_REPLY,
  SERVE_HANG_UP,
  SERVE_STALL,
  SERVE_SLOW,
  SERVE_RECORD, /* the request into g_dir/req, then ok */
} SERVE;

/* a fake kitty at path answering one connection, forked; its pid */
static pid_t serve(const char *path, SERVE how) {
  int listen_fd = socket(AF_UNIX, SOCK_STREAM, 0);
  struct sockaddr_un addr = {.sun_family = AF_UNIX};

  snprintf(addr.sun_path, sizeof addr.sun_path, "%s", path);
  unlink(path);

  if (listen_fd < 0 ||
      bind(listen_fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
      listen(listen_fd, 1) != 0) {
    perror("fake kitty");
    exit(1);
  }

  pid_t pid = fork();
  if (pid != 0) {
    close(listen_fd);
    return pid;
  }

  int fd = accept(listen_fd, NULL, NULL);
  if (how == SERVE_HANG_UP) {
    /* gone without reading a byte: the client's write hits EPIPE */
    close(fd);
    _exit(0);
  }

  if (how == SERVE_STALL) {
    /* a wedged kitty: connected, never reads */
    pause();
    _exit(0);
  }

  char req[4096];
  size_t len = 0;

  while (len < sizeof req - 1) {
    ssize_t got = read(fd, req + len, sizeof req - 1 - len);
    if (got <= 0) {
      break;
    }

    len += (size_t)got;
    req[len] = '\0';

    if (strstr(req, "\x1b\\")) {
      break;
    }
  }

  if (how == SERVE_RECORD) {
    char out[256];
    snprintf(out, sizeof out, "%s/req", g_dir);
    FILE *file = fopen(out, "w");

    if (file) {
      fwrite(req, 1, len, file);
      fclose(file);
    }

    static const char OK_REPLY[] = "\x1bP@kitty-cmd{\"ok\": true}\x1b\\";
    (void)!write(fd, OK_REPLY, sizeof OK_REPLY - 1);
    close(fd);
    _exit(0);
  }

  static const char REPLY[] =
      "\x1bP@kitty-cmd{\"ok\": true, \"data\": \"[{\\\"id\\\": 4}]\"}\x1b\\";
  if (how == SERVE_SLOW) {
    /* one byte per write, so both markers arrive split across reads */
    for (size_t i = 0; i < sizeof REPLY - 1; i++) {
      (void)!write(fd, REPLY + i, 1);
      nanosleep(&(struct timespec){.tv_nsec = 200000}, NULL);
    }

    close(fd);
    _exit(0);
  }

  static const char WANT[] = "\x1bP@kitty-cmd{\"cmd\":\"ls\",";
  int ok = strncmp(req, WANT, sizeof WANT - 1) == 0;

  (void)!write(fd, REPLY, ok ? sizeof REPLY - 1 : 0);
  close(fd);
  _exit(ok ? 0 : 1);
}

static void test_round_trip(void) {
  CTUI_WM_KITTY kitty = {0};
  snprintf(kitty.path, sizeof kitty.path, "%s/rt.sock", g_dir);
  pid_t pid = serve(kitty.path, SERVE_REPLY);
  CTUI_JSON *listing = ctui_wm_kitty_ls(&kitty);
  int status = -1;

  waitpid(pid, &status, 0);
  CTUI_TEST_ASSERT(WIFEXITED(status) && WEXITSTATUS(status) == 0,
                   "the request is framed as ESC P @kitty-cmd {\"cmd\": ...}");
  CTUI_TEST_ASSERT(
      listing && listing->type == CTUI_JSON_ARRAY && listing->count == 1 &&
          ctui_json_num(ctui_json_get(&listing->items[0], "id"), 0) == 4,
      "ls's reply is unwrapped and its JSON string parsed");
  ctui_json_free(listing);
}

static void test_padding(void) {
  CTUI_WM_KITTY kitty = {0};
  snprintf(kitty.path, sizeof kitty.path, "%s/pad.sock", g_dir);
  pid_t pid = serve(kitty.path, SERVE_RECORD);
  int rc =
      ctui_wm_kitty_set_padding(&kitty, 7, (const double[4]){3, 0, 0, 7.5});
  waitpid(pid, NULL, 0);
  char path[256];
  char req[1024] = "";
  snprintf(path, sizeof path, "%s/req", g_dir);
  FILE *file = fopen(path, "r");

  if (file) {
    req[fread(req, 1, sizeof req - 1, file)] = '\0';
    fclose(file);
  }

  unlink(path);
  CTUI_TEST_ASSERT(rc == 0 && strstr(req, "\"cmd\":\"set-spacing\"") &&
                       strstr(req,
                              "\"match_window\":\"id:7\",\"settings\":"
                              "{\"padding-top\":3,\"padding-right\":0,"
                              "\"padding-bottom\":0,\"padding-left\":7.5}"),
                   "padding: set-spacing on the window, every side in pt");
}

static void test_hang_up(void) {
  /* the default disposition, as in the supervisor: a SIGPIPE would end
   * this test process right here */
  signal(SIGPIPE, SIG_DFL);
  CTUI_WM_KITTY kitty = {0};
  snprintf(kitty.path, sizeof kitty.path, "%s/hup.sock", g_dir);
  pid_t pid = serve(kitty.path, SERVE_HANG_UP);
  /* bigger than a socket buffer, so it's still being written when the
   * peer is gone */
  size_t len = 4 << 20;
  char *payload = malloc(len + 16);

  memcpy(payload, "{\"x\":\"", 6);
  memset(payload + 6, 'a', len);
  memcpy(payload + 6 + len, "\"}", 3);
  int rc = ctui_wm_kitty_call(&kitty, "ls", payload, NULL);

  waitpid(pid, NULL, 0);
  free(payload);
  CTUI_TEST_ASSERT(rc == -1,
                   "a kitty hanging up mid-request is an error, not a "
                   "SIGPIPE");
}

static void test_split_reply(void) {
  CTUI_WM_KITTY kitty = {0};
  snprintf(kitty.path, sizeof kitty.path, "%s/slow.sock", g_dir);
  pid_t pid = serve(kitty.path, SERVE_SLOW);
  CTUI_JSON *listing = ctui_wm_kitty_ls(&kitty);

  waitpid(pid, NULL, 0);
  CTUI_TEST_ASSERT(listing && listing->type == CTUI_JSON_ARRAY &&
                       listing->count == 1,
                   "a reply trickling in byte by byte is still found");
  ctui_json_free(listing);
}

static void test_stall(void) {
  CTUI_WM_KITTY kitty = {0};
  snprintf(kitty.path, sizeof kitty.path, "%s/stall.sock", g_dir);
  pid_t pid = serve(kitty.path, SERVE_STALL);
  size_t len = 4 << 20;
  char *payload = malloc(len + 16);

  memcpy(payload, "{\"x\":\"", 6);
  memset(payload + 6, 'a', len);
  memcpy(payload + 6 + len, "\"}", 3);
  struct timespec now;
  struct timespec ended;
  clock_gettime(CLOCK_MONOTONIC, &now);
  int rc = ctui_wm_kitty_call(&kitty, "ls", payload, NULL);

  clock_gettime(CLOCK_MONOTONIC, &ended);
  kill(pid, SIGKILL);
  waitpid(pid, NULL, 0);
  free(payload);
  CTUI_TEST_ASSERT(rc == -1 && ended.tv_sec - now.tv_sec < 5,
                   "a kitty that never reads fails the call in bounded "
                   "time instead of blocking the caller");
}

int main(void) {
  ctui_log_init(E_ALL);
  if (!mkdtemp(g_dir)) {
    perror("mkdtemp");
    return 1;
  }

  test_round_trip();
  test_padding();
  test_hang_up();
  test_split_reply();
  test_stall();
  char remove_cmd[128];

  snprintf(remove_cmd, sizeof remove_cmd, "rm -rf '%s'", g_dir);
  (void)!system(remove_cmd);

  /* launch payloads: kitty expands $VAR in --env and --cwd */
  {
    const char *env[] = {"CTUI_WM_SHELL_CMD='nvim' 'a$HOME.txt'", NULL};
    CTUI_WM_LAUNCH spec = {.type = "tab", .cwd = "/tmp/plain", .env = env};
    CTUI_BUF buf = {0};

    ctui_wm_kitty_launch_payload(&spec, &buf);
    CTUI_TEST_ASSERT(strstr(buf.s, "'a$$HOME.txt'") &&
                         strstr(buf.s, "\"cwd\":\"/tmp/plain\"") &&
                         !strstr(buf.s, "\"args\""),
                     "env values escaped, a plain cwd as is: %s", buf.s);
    free(buf.s);

    const char *args[] = {"nvim", "x", NULL};
    CTUI_WM_LAUNCH dollar = {.cwd = "/tmp/d$HOME", .args = args};

    buf = (CTUI_BUF){0};
    ctui_wm_kitty_launch_payload(&dollar, &buf);
    CTUI_TEST_ASSERT(!strstr(buf.s, "\"cwd\"") &&
                         strstr(buf.s, "\"args\":[\"/bin/sh\",\"-c\","
                                       "\"cd -- \\\"$1\\\" || exit; shift; "
                                       "exec \\\"$@\\\"\",\"sh\","
                                       "\"/tmp/d$HOME\",\"nvim\",\"x\"]"),
                     "a cwd with a $: cd'ed into by sh: %s", buf.s);
    free(buf.s);

    setenv("SHELL", "/usr/bin/zsh", 1);
    CTUI_WM_LAUNCH shell = {.cwd = "/tmp/$x"};

    buf = (CTUI_BUF){0};
    ctui_wm_kitty_launch_payload(&shell, &buf);
    CTUI_TEST_ASSERT(strstr(buf.s, "\"/tmp/$x\",\"/usr/bin/zsh\"]") != NULL,
                     "no args: the user's shell after the cd: %s", buf.s);
    free(buf.s);
  }

  /* payloads typed by kitty's protocol_spec */
  {
    CTUI_BUF payload = {0};
    const double pad[4] = {1, 2, 3, 4.5};
    CTUI_WM_KITTY_FIELD spawn_fields[] = {
        CTUI_WM_KF_STR("match_window", "id:3"),
        CTUI_WM_KF_SPACING("settings", pad)};

    CTUI_TEST_ASSERT(
        ctui_wm_kitty_payload("set-spacing", spawn_fields, 2, &payload) == 0 &&
            !strcmp(payload.s, "{\"match_window\":\"id:3\",\"settings\":{"
                               "\"padding-top\":1,\"padding-right\":2,"
                               "\"padding-bottom\":3,\"padding-left\":4.5}}"),
        "fields in the given order, a spacing dict: %s", payload.s);
    free(payload.s);

    payload = (CTUI_BUF){0};
    CTUI_WM_KITTY_FIELD act[] = {CTUI_WM_KF_STR("action", "close_window")};

    CTUI_TEST_ASSERT(ctui_wm_kitty_payload("action", act, 1, &payload) == 0,
                     "a required field (action+) by its plain name");
    free(payload.s);

    payload = (CTUI_BUF){0};
    CTUI_WM_KITTY_FIELD bad[] = {CTUI_WM_KF_STR("axis", "sideways")};
    CTUI_WM_KITTY_FIELD typo[] = {CTUI_WM_KF_STR("matc", "id:1")};
    CTUI_WM_KITTY_FIELD type[] = {CTUI_WM_KF_STR("increment", "2")};
    CTUI_WM_KITTY_FIELD nul[] = {CTUI_WM_KF_LIST("var", NULL)};

    CTUI_TEST_ASSERT(
        ctui_wm_kitty_payload("resize-window", bad, 1, &payload) == -1 &&
            ctui_wm_kitty_payload("resize-window", typo, 1, &payload) == -1 &&
            ctui_wm_kitty_payload("resize-window", type, 1, &payload) == -1 &&
            ctui_wm_kitty_payload("set-user-vars", nul, 1, &payload) == -1 &&
            ctui_wm_kitty_payload("no-such-command", act, 1, &payload) == -1,
        "refused: a value outside the choices, an unknown field, another "
        "type, no value, an unknown command");
    free(payload.s);
  }

  return ctui_test_summary();
}
