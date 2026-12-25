/* A zone process as the supervisor runs one (zone/zone.c): on a pty of
 * its own in a child, its kitty kitty_fake.h's (KITTY_LISTEN_ON), the
 * suite the terminal. Its padding and its bar in the look asked of kitty,
 * the bar redrawn when the box file says it was resized, and how it ends:
 * SIGTERM, SIGUSR2 (re-exec wanted), its terminal hanging up. And the
 * overlays (zone/overlay.c) the same way, a hub of the suite's answering
 * them as the supervisor would: a widget popup, the tray menu's popup. */
/* posix_openpt/setsid/kill are POSIX, not C11 */
#define _GNU_SOURCE

#include "base/config.h"
#include "base/hub.h"
#include "link/link.h"
#include "zone/zone.h"

#include "ctui.h"
#include "ctui_test.h"
#include "kitty_fake.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static char root[] = "/tmp/ctui-wm-zonerun-XXXXXX";
static char cfg_path[256], kitty_dir[256], kitty_sock[256];

/* the supervisor's side of the hub: what the overlays said (a line each,
 * "ROLE MSG"), and the menu it shows them */
static CTUI_WM_HUB *g_hub;
static CTUI_BUF g_heard;
/* what the child drew since it started */
static CTUI_BUF g_drawn;

static const char MENU[] =
    "{\"menu\":{\"open\":true,\"gen\":5,\"key\":\"tray:x\",\"title\":"
    "\"x\",\"up\":false,\"anchor_y\":30,\"cell_h\":20,\"items\":["
    "{\"id\":1,\"label\":\"Alpha\",\"enabled\":true,\"separator\":false,"
    "\"toggle\":\"\",\"state\":0},"
    "{\"id\":2,\"label\":\"Bravo\",\"enabled\":true,\"separator\":false,"
    "\"toggle\":\"\",\"state\":0}]}}";

static void on_hub(CTUI_WM_HUB *hub, int client, const CTUI_JSON *msg,
                   void *userdata) {
  (void)userdata;
  if (!msg) {
    return;
  }

  const char *role = ctui_wm_hub_role(hub, client);
  ctui_buf_printf(&g_heard, "%s ", role);
  ctui_json_write(&g_heard, msg);
  ctui_buf_add(&g_heard, "\n", 1);

  if (ctui_json_get(msg, "hello") && strcmp(role, "menu") == 0) {
    ctui_wm_hub_send(hub, client, MENU);
  }
}

static void hub_pump(void) {
  struct pollfd pfds[CTUI_WM_HUB_MAX_CLIENTS + 1];
  int count = ctui_wm_hub_prepare(g_hub, pfds, CTUI_WM_HUB_MAX_CLIENTS + 1);

  if (poll(pfds, (nfds_t)count, 0) > 0) {
    ctui_wm_hub_dispatch(g_hub, pfds, count);
  }
}

/* whether the hub heard a line holding `text` */
static int heard(const char *text) {
  return g_heard.s && strstr(g_heard.s, text);
}

static void write_text(const char *path, const char *text) {
  FILE *file = fopen(path, "w");
  if (file) {
    fputs(text, file);
    fclose(file);
  }
}

static void sleep_ms(long ms) {
  nanosleep(
      &(struct timespec){.tv_sec = ms / 1000, .tv_nsec = (ms % 1000) * 1000000},
      NULL);
}

/* how many requests to the fake kitty hold every one of the strings */
static int asked(const char *const *want) {
  char path[300];
  snprintf(path, sizeof path, "%s/requests", kitty_dir);
  char *text = ctui_wm_config_read(path);
  int count = 0;

  for (const char *line = text; line && *line;) {
    const char *newline = strchr(line, '\n');
    size_t len = newline ? (size_t)(newline - line) : strlen(line);
    int all = 1;

    for (int i = 0; all && want[i]; i++) {
      const char *hit = strstr(line, want[i]);
      all = hit && hit < line + len;
    }

    count += all;
    line = newline ? newline + 1 : NULL;
  }

  free(text);
  return count;
}

typedef struct {
  pid_t pid;
  int master; /* the terminal's side, -1 once hung up */
} ZONE;

/* reads what the child drew into g_drawn, and serves the hub, for ms */
static void drain(ZONE *z, long ms) {
  for (long when = 0; when < ms; when += 10) {
    char buf[8192];
    ssize_t got;

    while (z->master >= 0 && (got = read(z->master, buf, sizeof buf)) > 0) {
      ctui_buf_add(&g_drawn, buf, (size_t)got);
    }

    hub_pump();
    sleep_ms(10);
  }
}

/* until the hub heard `text` (or the child drew it, drawn): 0, or -1 after
 * 5 s */
static int await_text(ZONE *z, const char *text, int drawn) {
  for (int i = 0; i < 250; i++) {
    if (drawn ? g_drawn.s && strstr(g_drawn.s, text) != NULL : heard(text)) {
      return 0;
    }

    drain(z, 20);
  }

  return -1;
}

/* until `count` requests hold want's strings: 0, or -1 after 5 s */
static int await_asked(ZONE *z, const char *const *want, int count) {
  for (int i = 0; i < 250; i++) {
    if (asked(want) >= count) {
      return 0;
    }

    drain(z, 20);
  }

  return -1;
}

/* clang's coverage runtime, there in a COV=1 build only: a child leaving
 * by _exit() writes its counts first (exit() would run the suite's own
 * atexit work in it too) */
extern int __llvm_profile_write_file(void) __attribute__((weak));

static void child_exit(int rc) {
  if (__llvm_profile_write_file) {
    __llvm_profile_write_file();
  }

  _exit(rc);
}

/* what a child runs on its pty, with the config; arg is the test's */
typedef int (*RUNNER)(const CTUI_WM_CONFIG *config, const char *arg);

/* T-1/zone as the supervisor's zone command runs it; 42 when it wants a
 * re-exec */
static int run_zone(const CTUI_WM_CONFIG *config, const char *zone) {
  /* what the supervisor's zone command passes */
  ctui_wm_zone_set_box(1280, 30, 1);
  int rc = ctui_wm_zone_run(config, "T-1", zone, E_ALL);
  return ctui_wm_zone_reexec_wanted() ? 42 : rc;
}

/* run(`config`, arg) in a child on a pty of cols x rows, in dir (its
 * ctui.log); its exit status is run's */
static ZONE child_start(const char *dir, RUNNER run, const char *arg, int cols,
                        int rows) {
  ZONE z = {.pid = -1, .master = posix_openpt(O_RDWR | O_NOCTTY)};
  if (z.master < 0 || grantpt(z.master) != 0 || unlockpt(z.master) != 0) {
    return z;
  }

  struct winsize size = {.ws_row = (unsigned short)rows,
                         .ws_col = (unsigned short)cols,
                         .ws_xpixel = (unsigned short)(cols * 10),
                         .ws_ypixel = (unsigned short)(rows * 20)};
  ioctl(z.master, TIOCSWINSZ, &size);
  const char *slave = ptsname(z.master);
  char slave_path[128];

  snprintf(slave_path, sizeof slave_path, "%s", slave ? slave : "");
  fflush(stdout);
  z.pid = fork();

  if (z.pid == 0) {
    setsid();
    int fd = open(slave_path, O_RDWR);

    if (fd < 0) {
      _exit(120);
    }

    ioctl(fd, TIOCSCTTY, 0);
    dup2(fd, 0);
    dup2(fd, 1);
    dup2(fd, 2);
    close(fd);
    close(z.master);
    char path[300];

    snprintf(path, sizeof path, "%s/%s", root, dir);
    mkdir(path, 0700);

    if (chdir(path) != 0) {
      _exit(121);
    }

    char err[256];
    CTUI_WM_CONFIG *config = ctui_wm_config_load(cfg_path, err, sizeof err);

    if (!config) {
      _exit(122);
    }

    child_exit(run(config, arg));
  }

  fcntl(z.master, F_SETFL, O_NONBLOCK);
  g_drawn.len = 0;

  if (g_drawn.s) {
    g_drawn.s[0] = '\0';
  }

  return z;
}

/* a signal to the zone's child; nothing if it never started (never
 * kill(-1): every process of ours) */
static void zone_kill(const ZONE *z, int sig) {
  if (z->pid > 0) {
    kill(z->pid, sig);
  }
}

static ZONE zone_start(const char *zone, int cols, int rows) {
  return child_start(zone, run_zone, zone, cols, rows);
}

/* the zone's exit status within 5 s (drawing meanwhile), -1 if it's
 * still running then (killed) */
static int zone_wait(ZONE *z) {
  if (z->pid <= 0) {
    return -1;
  }

  for (int i = 0; i < 250; i++) {
    int status;
    if (waitpid(z->pid, &status, WNOHANG) == z->pid) {
      return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    }

    drain(z, 20);
  }

  zone_kill(z, SIGKILL);
  waitpid(z->pid, NULL, 0);
  return -1;
}

static void zone_close(ZONE *z) {
  if (z->master >= 0) {
    close(z->master);
    z->master = -1;
  }
}

/* the bar: its padding and its bar image asked of kitty at start; a new
 * box (a resize the supervisor moved it through) redraws the image, a
 * resize without one doesn't; SIGTERM ends it */
static void test_bar(void) {
  ZONE z = zone_start("bar", 120, 1);
  CTUI_TEST_ASSERT(z.pid > 0, "the zone runs on a pty");
  CTUI_TEST_ASSERT(await_asked(&z,
                               (const char *[]){"\"cmd\":\"set-spacing\"",
                                                "\"padding-top\":2",
                                                "\"match_window\"", NULL},
                               1) == 0,
                   "its padding asked of its kitty window");
  /* an image's stream ends with an empty chunk: one per image */
  const char *const bg[] = {"\"cmd\":\"set-background-image\"", "\"data\":\"\"",
                            "\"layout\":\"tiled\"", NULL};

  CTUI_TEST_ASSERT(await_asked(&z, bg, 1) == 0,
                   "its bar in the look: kitty's background image, tiled");

  /* moved and resized by the supervisor: the file first, then a
   * SIGWINCH (kitty's, or the supervisor's nudge) */
  write_text(ctui_wm_zone_box_path("T-1", "bar"), "1280x36@1\n");
  zone_kill(&z, SIGWINCH);
  CTUI_TEST_ASSERT(await_asked(&z, bg, 2) == 0,
                   "a new box: the bar's image drawn again");
  zone_kill(&z, SIGWINCH);
  drain(&z, 300);
  CTUI_TEST_ASSERT(asked(bg) == 2, "a resize with the same box: not again");

  zone_kill(&z, SIGTERM);
  CTUI_TEST_ASSERT(zone_wait(&z) == 0, "SIGTERM: it ends, cleanly");
  zone_close(&z);
}

/* --- a zone over ctui's link (ctui-host's, "renderer": "ctui") --- */

/* the host's end: the frames' text and size, the default colours */
static struct {
  char row0[512];
  char text[4096]; /* every row, a '\n' after each */
  int rows, cols, frames;
  uint32_t fg, bg;
  int defaults;
} g_link;

static int link_frame(void *ctx, const CTUI_SCREEN *screen) {
  (void)ctx;
  g_link.rows = screen->rows;
  g_link.cols = screen->cols;
  g_link.frames++;
  size_t off = 0;

  for (int c = 0; c < screen->cols && off + 8 < sizeof g_link.row0; c++) {
    uint32_t ch = screen->cells[c].ch;
    g_link.row0[off++] = ch >= ' ' && ch < 0x7f ? (char)ch
                         : ch == 0              ? ' '
                                                : '?';
  }

  g_link.row0[off] = '\0';
  off = 0;

  for (int r = 0; r < screen->rows; r++) {
    for (int c = 0; c < screen->cols && off + 2 < sizeof g_link.text; c++) {
      uint32_t ch = screen->cells[r * screen->cols + c].ch;
      g_link.text[off++] = ch >= ' ' && ch < 0x7f ? (char)ch : ' ';
    }

    if (off + 2 < sizeof g_link.text) {
      g_link.text[off++] = '\n';
    }
  }

  g_link.text[off] = '\0';
  return 0;
}

static void link_default(void *ctx, uint32_t fg, uint32_t bg) {
  (void)ctx;
  g_link.fg = fg;
  g_link.bg = bg;
  g_link.defaults++;
}

/* the zone's end, and the host's (a fork without an exec keeps it: closed
 * in the child, so the host's close reaches the zone) */
static int g_link_fd = -1, g_host_fd = -1;

/* T-1/zone over the link on g_link_fd, as `ctui-wm zone --link=3` */
static int run_linked(const CTUI_WM_CONFIG *config, const char *zone) {
  ctui_wm_zone_set_box(1280, 30, 1);
  close(g_host_fd);
  ctui_wm_zone_set_link(g_link_fd);

  return ctui_wm_zone_run(config, "T-1", zone, E_ALL);
}

/* the host's end read for ms, or until done() */
static void link_pump(CTUI_WM_HUB *unused, CTUI_LINK_HOST *h, long ms,
                      int (*done)(void)) {
  (void)unused;
  for (long when = 0; when < ms && !(done && done()); when += 10) {
    struct pollfd poll_fd = {.fd = ctui_link_host_fd(h), .events = POLLIN};
    if (poll(&poll_fd, 1, 10) > 0 && ctui_link_host_read(h) < 0) {
      return;
    }

    hub_pump();
  }
}

static int link_drew(void) { return strchr(g_link.row0, ':') != NULL; }
static int link_wide(void) { return g_link.cols == 100 && link_drew(); }

/* a plugin's pixels over the link: the images the host's sink is handed */
static struct {
  int begun, committed;
  unsigned char px[4 * 4096 * 64];
  /* the last display_px(): where, how big, the picture's size, z */
  int px_calls, x, y, w, h, iw, ih, z;
} g_img;

static void img_display(void *ctx, int row_at, int col, int cc, int corner,
                        const unsigned char *rgba, int w, int h, unsigned id,
                        int z) {
  (void)ctx, (void)row_at, (void)col, (void)cc, (void)corner, (void)rgba,
      (void)w, (void)h, (void)id, (void)z;
}
static unsigned char *img_begin(void *ctx, unsigned id, int w, int h,
                                int keep) {
  (void)ctx, (void)id, (void)keep;
  g_img.begun++;
  return (size_t)w * (size_t)h * 4 <= sizeof g_img.px ? g_img.px : NULL;
}
static void img_commit(void *ctx, unsigned id, int row_at, int col, int cc,
                       int corner, int z) {
  (void)ctx, (void)id, (void)row_at, (void)col, (void)cc, (void)corner, (void)z;
  g_img.committed++;
}
static void img_id(void *ctx, unsigned id) { (void)ctx, (void)id; }
static void img_file(void *ctx, unsigned id, const char *cur, int cols,
                     int rows) {
  (void)ctx, (void)id, (void)cur, (void)cols, (void)rows;
}
static void img_rgba(void *ctx, unsigned id, const unsigned char *rgba, int w,
                     int h, int cols, int rows) {
  (void)ctx, (void)id, (void)rgba, (void)w, (void)h, (void)cols, (void)rows;
}
static void img_px(void *ctx, int row_at, int col, int cc, int corner, int x,
                   int y, int w, int h, const unsigned char *rgba, int image_w,
                   int image_h, unsigned id, int z) {
  (void)ctx, (void)row_at, (void)col, (void)cc, (void)corner, (void)rgba,
      (void)id;
  g_img.px_calls++;
  g_img.x = x;
  g_img.y = y;
  g_img.w = w;
  g_img.h = h;
  g_img.iw = image_w;
  g_img.ih = image_h;
  g_img.z = z;
}
static void img_wipe(void *ctx, unsigned id, unsigned count, unsigned total,
                     double x, double value, double edge) {
  (void)ctx, (void)id, (void)count, (void)total, (void)x, (void)value,
      (void)edge;
}
static void img_put(void *ctx, unsigned id, unsigned placement, int row_at,
                    int col, int cols, int rows, int z) {
  (void)ctx, (void)id, (void)placement, (void)row_at, (void)col, (void)cols,
      (void)rows, (void)z;
}
static void img_unput(void *ctx, unsigned id, unsigned placement) {
  (void)ctx, (void)id, (void)placement;
}
static void img_flush(void *ctx) { (void)ctx; }

static const CTUI_GFX_SINK g_gfx_sink = {
    img_display, img_begin, img_commit, img_id,   img_id,
    img_file,    img_rgba,  img_px,     img_wipe, img_put,
    img_unput,   img_flush, NULL,       NULL};

static void test_link(void) {
  int pair[2];
  CTUI_TEST_ASSERT(
      socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) == 0,
      "a socketpair for the link");
  int asked_before = asked((const char *[]){"\"cmd\":", NULL});

  memset(&g_link, 0, sizeof g_link);
  memset(&g_img, 0, sizeof g_img);
  CTUI_LINK_HOST_SINKS sinks = {.screen =
                                    &(CTUI_SCREEN_SINK){.frame = link_frame},
                                .gfx = &g_gfx_sink,
                                .set_default = link_default};
  CTUI_LINK_HOST *h = ctui_link_host_new(pair[0], &sinks);

  CTUI_TEST_ASSERT(h && ctui_link_host_grid(h, 1, 120, 10, 20) == 0,
                   "the host's end: a 120x1 grid");
  g_link_fd = pair[1];
  g_host_fd = pair[0];
  ZONE z = child_start("bar", run_linked, "bar", 120, 1);

  close(pair[1]);
  /* no pty to read: the child's terminal is this suite's, unused */
  link_pump(NULL, h, 5000, link_drew);
  CTUI_TEST_ASSERT(
      z.pid > 0 && link_drew() && g_link.cols == 120 && g_link.rows == 1,
      "its first frame over the link: the clock, 120x1 (%s)", g_link.row0);
  CTUI_TEST_ASSERT(g_link.defaults > 0 && g_link.bg != g_link.fg,
                   "the look's face as the link's default colours "
                   "(%06x on %06x)",
                   (unsigned)g_link.fg, (unsigned)g_link.bg);
  CTUI_TEST_ASSERT(asked((const char *[]){"\"cmd\":", NULL}) == asked_before,
                   "nothing asked of a kitty: no padding, no background image");
  CTUI_TEST_ASSERT(g_img.px_calls == 1 && g_img.x == 0 && g_img.y == -3 &&
                       g_img.w == 1280 && g_img.h == 36 && g_img.iw == 1 &&
                       g_img.ih == 36 && g_img.z == INT_MIN,
                   "the bar as kitty's background image would be: a 1x36 "
                   "strip over the whole 1280x36 box (the box file test_bar "
                   "left), from 3 px above "
                   "the cells (2 pt of padding), under default cells (%d: "
                   "%d,%d %dx%d of %dx%d)",
                   g_img.px_calls, g_img.x, g_img.y, g_img.w, g_img.h, g_img.iw,
                   g_img.ih);

  CTUI_TEST_ASSERT(ctui_link_host_grid(h, 1, 100, 10, 20) == 0,
                   "a new grid, 100x1");
  link_pump(NULL, h, 5000, link_wide);
  CTUI_TEST_ASSERT(link_wide(), "drawn again at 100 columns");

  zone_kill(&z, SIGTERM);
  int rc = -1;

  for (int i = 0; i < 250 && rc < 0; i++) {
    int status;
    if (waitpid(z.pid, &status, WNOHANG) == z.pid) {
      rc = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    }

    /* (returns at once when the zone closed its end) */
    link_pump(NULL, h, 20, NULL);
    sleep_ms(20);
  }

  CTUI_TEST_ASSERT(rc == 0, "SIGTERM: it ends, cleanly (%d)", rc);
  ctui_link_host_free(h);

  /* the host going ends it too */
  CTUI_TEST_ASSERT(
      socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) == 0,
      "another socketpair");
  memset(&g_link, 0, sizeof g_link);
  h = ctui_link_host_new(pair[0], &sinks);
  ctui_link_host_grid(h, 1, 120, 10, 20);
  g_link_fd = pair[1];
  g_host_fd = pair[0];
  z = child_start("bar", run_linked, "bar", 120, 1);
  close(pair[1]);
  link_pump(NULL, h, 5000, link_drew);
  ctui_link_host_free(h);
  rc = -1;

  for (int i = 0; i < 250 && rc < 0; i++) {
    int status;
    if (waitpid(z.pid, &status, WNOHANG) == z.pid) {
      rc = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    }

    sleep_ms(20);
  }

  CTUI_TEST_ASSERT(rc == 0, "the host closing its end: it ends (%d)", rc);
  g_link_fd = -1;
}

static int img_sent(void) { return g_img.committed > 0; }

/* the viz zone over a link: its frames as images, as in a kitty -- its
 * gfx renderer runs only when the tier is exactly CTUI_GFX_KITTY, so a
 * link opened as TRUECOLOR | KITTY drew the text bars instead */
static void test_link_viz(void) {
  int pair[2];
  CTUI_TEST_ASSERT(
      socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) == 0,
      "a socketpair for the viz's link");
  memset(&g_link, 0, sizeof g_link);
  memset(&g_img, 0, sizeof g_img);
  CTUI_LINK_HOST_SINKS sinks = {.screen =
                                    &(CTUI_SCREEN_SINK){.frame = link_frame},
                                .gfx = &g_gfx_sink,
                                .set_default = link_default};
  CTUI_LINK_HOST *h = ctui_link_host_new(pair[0], &sinks);

  ctui_link_host_grid(h, 2, 40, 9, 19);
  g_link_fd = pair[1];
  g_host_fd = pair[0];
  ZONE z = child_start("viz", run_linked, "viz", 40, 2);

  close(pair[1]);
  link_pump(NULL, h, 5000, img_sent);
  CTUI_TEST_ASSERT(z.pid > 0 && g_img.begun > 0 && g_img.committed > 0,
                   "the viz's frame through the link as an image (%d begun, "
                   "%d committed)",
                   g_img.begun, g_img.committed);
  zone_kill(&z, SIGTERM);

  for (int i = 0; i < 250; i++) {
    if (waitpid(z.pid, NULL, WNOHANG) == z.pid) {
      break;
    }

    link_pump(NULL, h, 20, NULL);
    sleep_ms(20);
  }

  ctui_link_host_free(h);
  g_link_fd = -1;
}

/* a box file there at start wins over the argv's (a zone re-exec'd in
 * place after a move keeps its old argv); SIGUSR2 asks for that re-exec */
static void test_reexec(void) {
  ZONE z = zone_start("bar", 120, 1);
  const char *const bg[] = {"\"cmd\":\"set-background-image\"", "\"data\":\"\"",
                            NULL};
  int before = asked(bg);

  CTUI_TEST_ASSERT(await_asked(&z, bg, before + 1) == 0, "the bar again");
  zone_kill(&z, SIGWINCH);
  drain(&z, 300);
  CTUI_TEST_ASSERT(asked(bg) == before + 1,
                   "the file's box from the start: a resize changes nothing");
  zone_kill(&z, SIGUSR2);
  CTUI_TEST_ASSERT(zone_wait(&z) == 42, "SIGUSR2: it ends wanting a re-exec");
  zone_close(&z);
}

/* its terminal gone (kitty died first): it ends instead of spinning on
 * the dead tty (ctui 93d8daa) */
static void test_hangup(void) {
  ZONE z = zone_start("free", 40, 3);
  drain(&z, 500);
  zone_close(&z);
  int rc = zone_wait(&z);

  CTUI_TEST_ASSERT(rc >= 0, "its terminal hung up: it ends (%d)", rc);
}

static int run_wpopup(const CTUI_WM_CONFIG *config, const char *zone) {
  ctui_wm_zone_parse_window("300x0@1");
  return ctui_wm_widget_popup_run(config, "T-1", zone, 0, NULL, E_ALL);
}

static int run_menu(const CTUI_WM_CONFIG *config, const char *arg) {
  (void)arg;
  return ctui_wm_menu_run(config, E_ALL);
}

/* the app's own messages a host is sent: a popup's settings */
static char g_app[256];
static void link_app(void *ctx, const void *msg, size_t len) {
  (void)ctx;
  len = len < sizeof g_app - 1 ? len : sizeof g_app - 1;
  memcpy(g_app, msg, len);
  g_app[len] = '\0';
}

static int run_linked_wpopup(const CTUI_WM_CONFIG *config, const char *zone) {
  close(g_host_fd);
  ctui_wm_zone_set_link(g_link_fd);
  ctui_wm_zone_parse_window("300x0@1");

  return ctui_wm_widget_popup_run(config, "T-1", zone, 0, NULL, E_ALL);
}

static int heard_hello(void) {
  return g_heard.s && strstr(g_heard.s, "widgetpopup {\"hello\"") != NULL;
}
static int heard_closing(void) {
  return g_heard.s && strstr(g_heard.s, "\"action\":\"closing\"") != NULL;
}
static int app_said(void) { return g_app[0] != '\0'; }
static int popup_up(void) { return heard_hello() && g_link.frames > 0; }

/* a widget popup on ctui-host (notes/kittyless.md z6): drawn over the
 * link, fitting itself to its cells through the host (kitty's
 * resize-os-window otherwise), closed by the host's focus-out */
static void test_link_popup(void) {
  int pair[2];
  CTUI_TEST_ASSERT(
      socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) == 0,
      "a socketpair for the popup's link");
  memset(&g_link, 0, sizeof g_link);
  g_app[0] = '\0';
  g_heard.len = 0;

  if (g_heard.s) {
    g_heard.s[0] = '\0';
  }

  CTUI_LINK_HOST_SINKS sinks = {.screen =
                                    &(CTUI_SCREEN_SINK){.frame = link_frame},
                                .gfx = &g_gfx_sink,
                                .set_default = link_default,
                                .app = link_app};
  CTUI_LINK_HOST *h = ctui_link_host_new(pair[0], &sinks);

  ctui_link_host_grid(h, 6, 40, 10, 20);
  g_link_fd = pair[1];
  g_host_fd = pair[0];
  ZONE z = child_start("wpopup", run_linked_wpopup, "free", 40, 6);

  close(pair[1]);
  link_pump(NULL, h, 10000, popup_up);
  link_pump(NULL, h, 5000, app_said);
  CTUI_TEST_ASSERT(heard_hello() && g_link.frames > 0,
                   "drawn over the link, its hello on the hub");
  CTUI_TEST_ASSERT(strcmp(g_app, "columns=40\n") == 0,
                   "its width fitted to its whole cells through the host: "
                   "\"columns=40\" (%s)",
                   g_app);
  CTUI_EVENT event = {.type = CTUI_FOCUS_EVENT,
                      .event_data = &(CTUI_FOCUS_EVENT_DATA){.focused = 1}};

  ctui_link_host_event(h, &event);
  event.event_data = &(CTUI_FOCUS_EVENT_DATA){.focused = 0};
  ctui_link_host_event(h, &event);
  /* (the link closes as it ends: the hub read on after it) */
  link_pump(NULL, h, 5000, heard_closing);

  for (int i = 0; i < 250 && !heard_closing(); i++) {
    hub_pump();
    sleep_ms(10);
  }

  CTUI_TEST_ASSERT(heard_closing(),
                   "the host's focus-out: it tells the supervisor it closes");
  int rc = -1;

  for (int i = 0; i < 250 && rc < 0; i++) {
    int status;
    if (waitpid(z.pid, &status, WNOHANG) == z.pid) {
      rc = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    }

    /* (returns at once once the popup closed its end) */
    link_pump(NULL, h, 20, NULL);
    sleep_ms(20);
  }

  CTUI_TEST_ASSERT(rc == 0, "and ends (%d)", rc);
  zone_close(&z);
  ctui_link_host_free(h);
  g_link_fd = -1;
}

/* the full form of a clicked widget: its content alone, framed; Esc
 * closes it (telling the supervisor), so does the supervisor */
static void test_widget_popup(void) {
  ZONE z = child_start("wpopup", run_wpopup, "free", 40, 6);
  CTUI_TEST_ASSERT(await_text(&z, "widgetpopup {\"hello\"", 0) == 0,
                   "the widget popup says hello on the hub");
  CTUI_TEST_ASSERT(await_text(&z, "hi", 1) == 0, "it shows the widget");
  (void)!write(z.master, "\x1b", 1);
  CTUI_TEST_ASSERT(
      await_text(&z,
                 "{\"cmd\":\"widget_popup\",\"action\":\"closing\","
                 "\"key\":\"T-1/free/0\"}",
                 0) == 0,
      "Esc: it tells the supervisor which popup closes");
  CTUI_TEST_ASSERT(zone_wait(&z) == 0, "and ends");
  zone_close(&z);

  g_heard.len = 0;
  g_heard.s[0] = '\0';
  z = child_start("wpopup", run_wpopup, "free", 40, 6);
  await_text(&z, "widgetpopup {\"hello\"", 0);
  ctui_wm_hub_broadcast(g_hub, "widgetpopup", "{\"widget_popup_close\":1}");
  CTUI_TEST_ASSERT(zone_wait(&z) == 0, "closed by the supervisor: it ends");
  zone_close(&z);

  /* one that isn't in the config says so */
  z = child_start("wpopup", run_wpopup, "nope", 60, 6);
  CTUI_TEST_ASSERT(await_text(&z, "no widget T-1/nope/0", 1) == 0,
                   "a widget that isn't there: the popup says so");
  zone_kill(&z, SIGTERM);
  zone_wait(&z);
  zone_close(&z);
}

/* the tray menu's popup: the menu from the hub, a key's click back to it,
 * gone when the supervisor closes the menu */
static void test_menu(void) {
  ZONE z = child_start("menu", run_menu, NULL, 30, 6);
  CTUI_TEST_ASSERT(await_text(&z, "Bravo", 1) == 0,
                   "the menu popup shows the items it was sent");
  (void)!write(z.master, "\x1b[B", 3);
  drain(&z, 100);
  (void)!write(z.master, "\x1b[B\r", 4);
  CTUI_TEST_ASSERT(
      await_text(&z,
                 "menu {\"cmd\":\"menu\",\"action\":\"click\",\"gen\":5,"
                 "\"id\":2}",
                 0) == 0,
      "down, down, Enter: Bravo's click, with the menu's gen");
  ctui_wm_hub_broadcast(g_hub, "menu",
                        "{\"menu\":{\"open\":false,\"gen\":5,\"items\":[]}}");
  CTUI_TEST_ASSERT(zone_wait(&z) == 0, "the menu closed: the popup ends");
  zone_close(&z);
}

/* the keyboard popups and the rest, run as the supervisor launches them
 * (by name: arg) */
static const struct {
  const char *name, *role, *show, *close;
  int (*run)(const CTUI_WM_CONFIG *, int);
} OVERLAYS[] = {
    /* close NULL: it ends when the supervisor goes away */
    {"osd", "osd",
     "{\"osd\":{\"visible\":true,\"label\":\"Volume\",\"value\":40}}",
     "{\"osd\":{\"visible\":false}}", ctui_wm_osd_run},
    {"clippopup", "clippopup", NULL, "{\"clipboard_close\":1}",
     ctui_wm_clippopup_run},
    {"launcher", "launcher", NULL, "{\"launcher_close\":1}",
     ctui_wm_launcher_popup_run},
    {"switcher", "switcher", NULL, "{\"switcher_close\":1}",
     ctui_wm_switcher_popup_run},
    {"prompt", "prompt", NULL, NULL, ctui_wm_prompt_popup_run},
    {"popup", "popup", NULL, NULL, ctui_wm_popup_run},
};

static int run_overlay_named(const CTUI_WM_CONFIG *config, const char *name) {
  for (size_t i = 0; i < sizeof OVERLAYS / sizeof *OVERLAYS; i++) {
    if (strcmp(OVERLAYS[i].name, name) == 0) {
      ctui_wm_zone_parse_window("400x0@1");
      return OVERLAYS[i].run(config, E_ALL);
    }
  }

  return 99;
}

/* each says hello as its role, and ends on the supervisor's word -- the
 * close messages super.c's POPUPs send -- or when it's gone */
static void test_overlays(void) {
  for (size_t i = 0; i < sizeof OVERLAYS / sizeof *OVERLAYS; i++) {
    g_heard.len = 0;
    g_heard.s[0] = '\0';
    ZONE z = child_start(OVERLAYS[i].name, run_overlay_named, OVERLAYS[i].name,
                         50, 8);
    char hello[64];

    snprintf(hello, sizeof hello, "%s {\"hello\"", OVERLAYS[i].role);
    CTUI_TEST_ASSERT(await_text(&z, hello, 0) == 0, "%s: says hello",
                     OVERLAYS[i].name);

    if (OVERLAYS[i].show) {
      ctui_wm_hub_broadcast(g_hub, OVERLAYS[i].role, OVERLAYS[i].show);
      CTUI_TEST_ASSERT(await_text(&z, "Volume", 1) == 0, "%s: shows it",
                       OVERLAYS[i].name);
    }

    if (OVERLAYS[i].close) {
      ctui_wm_hub_broadcast(g_hub, OVERLAYS[i].role, OVERLAYS[i].close);
    }

    else {
      ctui_wm_hub_close(g_hub);
      g_hub = ctui_wm_hub_open(ctui_wm_hub_socket(), on_hub, NULL);
    }

    CTUI_TEST_ASSERT(zone_wait(&z) == 0, "%s: %s, it ends", OVERLAYS[i].name,
                     OVERLAYS[i].close ? OVERLAYS[i].close
                                       : "the supervisor gone");
    zone_close(&z);
  }
}

/* the launcher popup reads the apps and $PATH only after its first
 * frame (launchview.c handle_scan): the list has them all the same once
 * typed into -- here $PATH a dir holding one command of its own */
static int run_launcher_path(const CTUI_WM_CONFIG *config, const char *dir) {
  setenv("PATH", dir, 1);
  ctui_wm_zone_parse_window("400x0@1");
  return ctui_wm_launcher_popup_run(config, E_ALL);
}

static void test_launcher_scan(void) {
  char dir[300];
  char exe[340];

  snprintf(dir, sizeof dir, "%s/scanpath", root);
  mkdir(dir, 0700);
  snprintf(exe, sizeof exe, "%s/zzscanprobe", dir);
  write_text(exe, "#!/bin/sh\n");
  chmod(exe, 0700);
  g_heard.len = 0;
  g_heard.s[0] = '\0';
  ZONE z = child_start("launcher-scan", run_launcher_path, dir, 50, 8);

  CTUI_TEST_ASSERT(await_text(&z, "launcher {\"hello\"", 0) == 0,
                   "launcher: says hello");
  (void)!write(z.master, "zzscan", 6);
  CTUI_TEST_ASSERT(await_text(&z, "zzscanprobe", 1) == 0,
                   "launcher: $PATH read after its first frame, its command "
                   "offered once typed");
  ctui_wm_hub_broadcast(g_hub, "launcher", "{\"launcher_close\":1}");
  CTUI_TEST_ASSERT(zone_wait(&z) == 0, "launcher: closed, it ends");
  zone_close(&z);
}

/* the same overlays on ctui-host (notes/kittyless.md z6: the popups a
 * screen picks), each over a link as the supervisor starts them there:
 * its hello, drawn over the link (the OSD's label too), ended by the
 * supervisor's word or its going */
static const char *g_overlay;
static int run_linked_overlay(const CTUI_WM_CONFIG *config, const char *name) {
  close(g_host_fd);
  ctui_wm_zone_set_link(g_link_fd);
  return run_overlay_named(config, name);
}
static int overlay_up(void) {
  char hello[64];
  snprintf(hello, sizeof hello, "%s {\"hello\"", g_overlay);
  return g_heard.s && strstr(g_heard.s, hello) && g_link.frames > 0;
}
static int link_volume(void) { return strstr(g_link.text, "Volume") != NULL; }

static void test_link_overlays(void) {
  CTUI_LINK_HOST_SINKS sinks = {.screen =
                                    &(CTUI_SCREEN_SINK){.frame = link_frame},
                                .gfx = &g_gfx_sink,
                                .set_default = link_default,
                                .app = link_app};
  for (size_t i = 0; i < sizeof OVERLAYS / sizeof *OVERLAYS; i++) {
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0) {
      CTUI_TEST_ASSERT(0, "a socketpair for %s's link", OVERLAYS[i].name);
      return;
    }

    memset(&g_link, 0, sizeof g_link);
    g_heard.len = 0;
    g_heard.s[0] = '\0';
    g_overlay = OVERLAYS[i].role;
    CTUI_LINK_HOST *h = ctui_link_host_new(pair[0], &sinks);

    ctui_link_host_grid(h, 8, 50, 10, 20);
    g_link_fd = pair[1];
    g_host_fd = pair[0];
    ZONE z = child_start(OVERLAYS[i].name, run_linked_overlay, OVERLAYS[i].name,
                         50, 8);

    close(pair[1]);
    link_pump(NULL, h, 10000, overlay_up);
    CTUI_TEST_ASSERT(overlay_up(),
                     "%s on ctui-host: its hello, drawn over "
                     "the link",
                     OVERLAYS[i].name);

    if (OVERLAYS[i].show) {
      ctui_wm_hub_broadcast(g_hub, OVERLAYS[i].role, OVERLAYS[i].show);
      link_pump(NULL, h, 5000, link_volume);
      CTUI_TEST_ASSERT(link_volume(), "%s on ctui-host: shows it",
                       OVERLAYS[i].name);
    }

    if (OVERLAYS[i].close) {
      ctui_wm_hub_broadcast(g_hub, OVERLAYS[i].role, OVERLAYS[i].close);
    }

    else {
      ctui_wm_hub_close(g_hub);
      g_hub = ctui_wm_hub_open(ctui_wm_hub_socket(), on_hub, NULL);
    }

    int rc = -1;
    for (int try_at = 0; try_at < 250 && rc < 0; try_at++) {
      int status;
      if (waitpid(z.pid, &status, WNOHANG) == z.pid) {
        rc = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
      }

      /* its pty read too: its last writes mustn't block it */
      link_pump(NULL, h, 10, NULL);
      drain(&z, 10);
    }

    CTUI_TEST_ASSERT(rc == 0, "%s on ctui-host: ends (%d)", OVERLAYS[i].name,
                     rc);
    if (rc < 0) {
      zone_kill(&z, SIGKILL);
      waitpid(z.pid, NULL, 0);
    }

    zone_close(&z);
    ctui_link_host_free(h);
    g_link_fd = -1;
  }
}

/* the vms plugin's bar (libvirt's test driver: a running guest "test"):
 * a row per machine and the host's, a click asking the supervisor for
 * ctui-vms in a tab; without libvirt it says so */
static void test_vms(void) {
  ZONE z = zone_start("vms", 60, 3);
  CTUI_TEST_ASSERT(await_text(&z, "host", 1) == 0 &&
                       await_text(&z, "test", 1) == 0,
                   "the vms bar: the guest's row and the host's");
  const char *click = "\x1b[<0;3;1M\x1b[<0;3;1m";

  (void)!write(z.master, click, strlen(click));
  CTUI_TEST_ASSERT(await_text(&z, "\"cmd\":\"app\",\"action\":\"tab\"", 0) ==
                           0 &&
                       heard("\"argv\":[\"ctui-vms\"]"),
                   "a click: ctui-vms in a tab, asked of the supervisor");
  zone_kill(&z, SIGTERM);
  zone_wait(&z);
  zone_close(&z);
  z = zone_start("novms", 60, 1);
  CTUI_TEST_ASSERT(await_text(&z, "no libvirt", 1) == 0,
                   "a uri libvirt can't open: said");
  zone_kill(&z, SIGTERM);
  zone_wait(&z);
  zone_close(&z);
}

int main(int argc, char **argv) {
  if (argc > 1 && strcmp(argv[1], "fake-kitty") == 0) {
    return kitty_fake_main(argc - 2, argv + 2);
  }

  ctui_log_init(E_ALL);
  if (!mkdtemp(root)) {
    perror("mkdtemp");
    return 1;
  }

  char path[300];
  snprintf(path, sizeof path, "%s/run", root);
  mkdir(path, 0700);
  setenv("XDG_RUNTIME_DIR", path, 1);
  snprintf(path, sizeof path, "%s/state", root);
  setenv("XDG_STATE_HOME", path, 1);
  snprintf(path, sizeof path, "%s/cache", root);
  setenv("XDG_CACHE_HOME", path, 1);
  setenv("HOME", root, 1);
  unsetenv("WAYLAND_DISPLAY");
  mkdir(ctui_wm_runtime_dir(), 0700);
  /* the plugins (vms.so) from the checkout: the zones run in dirs of
   * their own */
  char cwd[4096];
  char plugins[4200];

  if (getcwd(cwd, sizeof cwd)) {
    snprintf(plugins, sizeof plugins, "%s/plugins", cwd);
    setenv("CTUI_WM_PLUGIN_PATH", plugins, 1);
  }

  /* the zones' kitty */
  snprintf(kitty_dir, sizeof kitty_dir, "%s/kitty", root);
  mkdir(kitty_dir, 0700);
  snprintf(kitty_sock, sizeof kitty_sock, "%s/kitty.sock", root);
  char listen[300];

  snprintf(listen, sizeof listen, "--listen-on=unix:%s", kitty_sock);
  fflush(stdout);
  pid_t kitty = fork();

  if (kitty == 0) {
    if (chdir(kitty_dir) != 0) {
      _exit(1);
    }

    char *args[] = {listen, NULL};
    _exit(kitty_fake_main(1, args));
  }

  for (int i = 0; i < 200 && access(kitty_sock, F_OK) != 0; i++) {
    sleep_ms(10);
  }

  snprintf(path, sizeof path, "unix:%s", kitty_sock);
  setenv("KITTY_LISTEN_ON", path, 1);
  setenv("KITTY_WINDOW_ID", "1", 1);

  snprintf(cfg_path, sizeof cfg_path, "%s/config.json", root);
  write_text(
      cfg_path,
      "{ \"look\": \"nt-dark\", \"screens\": { \"T-1\": { \"size\": "
      "\"1280x720\", \"zones\": {\n"
      "  \"bar\": { \"rect\": { \"edge\": \"top\", \"height\": "
      "\"30px\" }, \"padding\": { \"top\": 2 },"
      "    \"renderer\": \"kitty\", \"content\": { \"widget\": \"clock\" } },\n"
      "  \"free\": { \"rect\": { \"x\": \"0%\", \"y\": \"10%\", \"w\": "
      "\"20%\", \"h\": \"10%\" }, \"renderer\": \"kitty\", \"content\": { \"widget\": "
      "\"text\", \"text\": \"hi\" } },\n"
      "  \"vms\": { \"rect\": { \"x\": \"0%\", \"y\": \"30%\", \"w\": "
      "\"40%\", \"h\": \"10%\" }, \"renderer\": \"kitty\", \"content\": { \"widget\": "
      "\"vms\", \"uri\": \"test:///default\", \"every\": 0.5 } },\n"
      "  \"novms\": { \"rect\": { \"x\": \"0%\", \"y\": \"50%\", \"w\": "
      "\"40%\", \"h\": \"10%\" }, \"renderer\": \"kitty\", \"content\": { \"widget\": "
      "\"vms\", \"uri\": \"nosuchdriver:///\" } },\n"
      "  \"viz\": { \"rect\": { \"x\": \"0%\", \"y\": \"70%\", \"w\": "
      "\"20%\", \"h\": \"5%\" }, \"renderer\": \"kitty\", \"content\": { \"widget\": \"viz\" } }\n"
      "} } } }\n");

  g_hub = ctui_wm_hub_open(ctui_wm_hub_socket(), on_hub, NULL);
  test_bar();
  test_link();
  test_link_viz();
  test_reexec();
  test_hangup();
  test_widget_popup();
  test_link_popup();
  test_link_overlays();
  test_menu();
  test_overlays();
  test_launcher_scan();
  test_vms();
  ctui_wm_hub_close(g_hub);
  free(g_heard.s);
  free(g_drawn.s);

  kill(kitty, SIGKILL);
  waitpid(kitty, NULL, 0);

  if (!getenv("CTUI_WM_TEST_KEEP")) {
    char cmd[400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    CTUI_TEST_ASSERT(system(cmd) == 0, "scratch dir removed");
  }

  return ctui_test_summary();
}
