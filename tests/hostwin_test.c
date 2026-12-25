/* the host's "window" (notes/kittyless.md z8 step 1): the message an app
 * sends (ctui's link/hostwin.c, whose own tests run its end against a
 * fake host) parsed by base/hostmsg.c, the names a window and a surface
 * may take, hostctl making a window as a surface */
#define _GNU_SOURCE

#include "base/hostmsg.h"
#include "host/hostctl.h"
#include "link/hostwin.h"

#include "link/link.h"

#include "ctui.h"
#include "ctui_test.h"

#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

static int parse(const char *msg, CTUI_WM_HOSTMSG_OP *op, char *name,
                 CTUI_WM_HOSTSET *hosts) {
  char err[128];
  return ctui_wm_hostmsg_parse(msg, strlen(msg), op, name, hosts, err,
                               sizeof err);
}

static void test_message(void) {
  char msg[CTUI_WM_HOSTMSG_MAX];
  int count = ctui_hostwin_msg(msg, sizeof msg, "app/42.1", "System\nMonitor",
                               "ctui-top", 1280, 800);
  CTUI_TEST_ASSERT(count > 0 && strcmp(msg, "window app/42.1\ntitle=System\n"
                                            "app-id=ctui-top\ncolumns=1280px\n"
                                            "lines=800px\n") == 0,
                   "the app's message: the title up to its newline, the "
                   "app id, its size in px (%s)",
                   msg);
  CTUI_WM_HOSTMSG_OP op;
  char name[CTUI_WM_HOSTMSG_NAME];
  CTUI_WM_HOSTSET hosts;
  ctui_wm_hostset_init(&hosts);

  int rc = parse(msg, &op, name, &hosts);
  CTUI_TEST_ASSERT(
      rc == 0 && op == CTUI_WM_HOSTMSG_WINDOW && hosts.window &&
          strcmp(name, "app/42.1") == 0 && strcmp(hosts.title, "System") == 0 &&
          strcmp(hosts.app_id, "ctui-top") == 0 && hosts.columns == 1280 &&
          !hosts.columns_cells && hosts.lines == 800,
      "split back: a window, its name, title, app id and size");
  CTUI_WM_HOSTLAYER hostlayer;
  ctui_wm_hostset_layer(&hosts, 10, 20, 120, &hostlayer);
  CTUI_TEST_ASSERT(hostlayer.w == 1280 && hostlayer.h == 800,
                   "its size as a free panel's: 1280 x 800");
  count = ctui_hostwin_msg(msg, sizeof msg, "app/1.1", NULL, NULL, 0, 0);
  ctui_wm_hostset_init(&hosts);
  CTUI_TEST_ASSERT(count > 0 && parse(msg, &op, name, &hosts) == 0 &&
                       hosts.title[0] == '\0' && hosts.columns == 1024 &&
                       hosts.lines == 640,
                   "no title, no app id, no size: none sent, 1024 x 640");

  static const char *const bad[] = {
      "window DP-1/bar",       /* a zone's name */
      "surface app/42.1",      /* an app's */
      "window app/1.1\ntitle", /* no "=" */
  };
  int refused = 0;

  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    ctui_wm_hostset_init(&hosts);
    refused += parse(bad[i], &op, name, &hosts) == -1;
  }

  CTUI_TEST_ASSERT(refused == (int)(sizeof bad / sizeof *bad),
                   "a window only by an app's name, a surface never by one "
                   "(%d of %zu refused)",
                   refused, sizeof bad / sizeof *bad);
  ctui_wm_hostset_init(&hosts);
  CTUI_TEST_ASSERT(parse("set app/42.1\ntitle=Top", &op, name, &hosts) == 0 &&
                       strcmp(hosts.title, "Top") == 0,
                   "set: a title for it");
}

/* --- hostctl with a recording backend --- */

typedef struct {
  int made, set, closed, window, attached, parked, execs;
  char title[256];
} REC;

static void *rec_make(void *ctx, const char *name, const CTUI_WM_HOSTSET *hosts,
                      int fd) {
  (void)name;
  REC *record = ctx;

  close(fd);
  record->made++;
  record->window = hosts->window;
  snprintf(record->title, sizeof record->title, "%s", hosts->title);

  return record;
}

static int rec_set(void *ctx, void *surf, const CTUI_WM_HOSTSET *hosts) {
  (void)surf;
  REC *record = ctx;

  record->set++;
  snprintf(record->title, sizeof record->title, "%s", hosts->title);
  return 0;
}

static void rec_close(void *ctx, void *surf) {
  (void)surf;
  ((REC *)ctx)->closed++;
}

static int rec_attach(void *ctx, void *surf, const CTUI_WM_HOSTSET *hosts) {
  (void)surf;
  REC *record = ctx;

  record->attached++;
  snprintf(record->title, sizeof record->title, "%s", hosts->output);
  return strcmp(hosts->output, "GONE") == 0 ? -1 : 0;
}

static void rec_park(void *ctx, void *surf) {
  (void)surf;
  ((REC *)ctx)->parked++;
}

static void rec_exec(void *ctx) { ((REC *)ctx)->execs++; }

static const CTUI_WM_HOSTCTL_OPS REC_OPS = {.make = rec_make,
                                            .set = rec_set,
                                            .close = rec_close,
                                            .attach = rec_attach,
                                            .park = rec_park,
                                            .exec = rec_exec};

static int any_fd(void) {
  int pair[2];
  if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair) != 0) {
    return -1;
  }

  close(pair[1]);
  return pair[0];
}

static void test_hostctl(void) {
  REC record = {0};
  CTUI_WM_HOSTCTL *ctl = ctui_wm_hostctl_new(&REC_OPS, &record);
  const char *win = "window app/7.1\ntitle=Top\ncolumns=800px\nlines=600px";
  int rc = ctui_wm_hostctl_msg(ctl, win, strlen(win), any_fd());
  CTUI_TEST_ASSERT(rc == 0 && record.made == 1 && record.window &&
                       strcmp(record.title, "Top") == 0 &&
                       ctui_wm_hostctl_count(ctl) == 1,
                   "a window made as a surface is, told it's a window");
  const char *set = "set app/7.1\ntitle=Top - 3 %";

  rc = ctui_wm_hostctl_msg(ctl, set, strlen(set), -1);
  CTUI_TEST_ASSERT(rc == 0 && record.set == 1 &&
                       strcmp(record.title, "Top - 3 %") == 0,
                   "its app's title as a set on top");
  CTUI_TEST_ASSERT(ctui_wm_hostctl_msg(ctl, win, strlen(win), -1) == -1 &&
                       record.made == 1,
                   "a window without its link: refused");
  const char *zone = "surface app/7.1";

  CTUI_TEST_ASSERT(ctui_wm_hostctl_msg(ctl, zone, strlen(zone), any_fd()) ==
                           -1 &&
                       record.closed == 0 && ctui_wm_hostctl_count(ctl) == 1,
                   "a surface by the window's name: refused, the window kept");
  ctui_wm_hostctl_free(ctl);
  CTUI_TEST_ASSERT(record.closed == 1, "freed: the window closed");

  /* a monitor gone and back, a re-exec, a handoff's surface */
  record = (REC){0};
  ctl = ctui_wm_hostctl_new(&REC_OPS, &record);
  const char *made = "surface DP-1/main\noutput-name=DP-1\nlayer=bottom";
  ctui_wm_hostctl_msg(ctl, made, strlen(made), any_fd());
  const char *park = "park DP-1/main";
  const char *back = "attach DP-1/main\noutput-name=DP-1";

  CTUI_TEST_ASSERT(ctui_wm_hostctl_msg(ctl, park, strlen(park), -1) == 0 &&
                       record.parked == 1 && ctui_wm_hostctl_count(ctl) == 1,
                   "park: the backend's, the surface kept in the table");
  CTUI_TEST_ASSERT(ctui_wm_hostctl_msg(ctl, back, strlen(back), -1) == 0 &&
                       record.attached == 1 &&
                       strcmp(record.title, "DP-1") == 0,
                   "attach: made again at its settings");
  const char *nope = "park DP-9/none";
  CTUI_TEST_ASSERT(ctui_wm_hostctl_msg(ctl, nope, strlen(nope), -1) == -1 &&
                       record.parked == 1,
                   "park of a surface it hasn't: refused");
  const char *bad = "attach DP-1/main\noutput-name=GONE";
  CTUI_TEST_ASSERT(ctui_wm_hostctl_msg(ctl, bad, strlen(bad), -1) == -1 &&
                       record.closed == 1 && ctui_wm_hostctl_count(ctl) == 0,
                   "an attach that fails: the surface closed");
  const char *ex = "exec host";
  CTUI_TEST_ASSERT(ctui_wm_hostctl_msg(ctl, ex, strlen(ex), any_fd()) == 0 &&
                       record.execs == 1,
                   "exec: the backend's (an fd with it closed)");
  CTUI_WM_HOSTSET hostset;
  ctui_wm_hostset_init(&hostset);
  snprintf(hostset.output, sizeof hostset.output, "HDMI-A-1");
  const char *name;
  const CTUI_WM_HOSTSET *got;
  void *surf = NULL;

  CTUI_TEST_ASSERT(
      ctui_wm_hostctl_adopt(ctl, "HDMI-A-1/bar", &hostset, &record) == 0 &&
          ctui_wm_hostctl_entry(ctl, 0, &name, &got, &surf) == 0 &&
          strcmp(name, "HDMI-A-1/bar") == 0 &&
          strcmp(got->output, "HDMI-A-1") == 0 && surf == &record &&
          ctui_wm_hostctl_entry(ctl, 1, &name, &got, &surf) == -1,
      "a handoff's surface adopted: its name, settings, handle");
  ctui_wm_hostctl_free(ctl);
}

int main(void) {
  ctui_log_init(E_WRN | E_ERR);
  signal(SIGPIPE, SIG_IGN);
  test_message();
  test_hostctl();
  ctui_log_shutdown();

  return ctui_test_summary();
}
