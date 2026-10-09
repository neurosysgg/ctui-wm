/* The sysmon widget (widgets/sysview.c) over a scratch /proc + /sys tree:
 * its "show" names, two ticks (only what it shows read, the histories
 * pushed), then its shapes: meters on one row, stacked meters, graphs,
 * each as text and in a look; its click's hub command. */
#define _GNU_SOURCE

#include "widgets/sysview.h"

#include "ctui.h"
#include "ctui_test.h"

#include "drawn_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_root[] = "/tmp/ctui-wm-sysmon-XXXXXX";

/* rel's file under the root, its directories made */
static void put(const char *rel, const char *text) {
  char path[1024];
  snprintf(path, sizeof path, "%s/%s", g_root, rel);
  for (char *s = path + strlen(g_root) + 1; *s; s++) {
    if (*s == '/') {
      *s = '\0';
      mkdir(path, 0755);
      *s = '/';
    }
  }
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(text, f);
    fclose(f);
  }
}

static const char NET_HEAD[] =
    "Inter-|   Receive                            |  Transmit\n"
    " face |bytes    packets errs drop fifo frame compressed multicast|"
    "bytes    packets errs drop fifo colls carrier compressed\n";

static void first_tick(void) {
  put("proc/stat", "cpu  1000 0 500 8000 100 0 0 0 0 0\n"
                   "cpu0 500 0 250 4000 50 0 0 0 0 0\n"
                   "cpu1 500 0 250 4000 50 0 0 0 0 0\n");
  put("proc/meminfo", "MemTotal:        1000 kB\n"
                      "MemFree:          200 kB\n"
                      "MemAvailable:     600 kB\n");
  char net[512];
  snprintf(net, sizeof net,
           "%s    lo:  900000      10    0    0    0     0          0     0 "
           "  900000      10    0    0    0     0       0          0\n"
           "  eth0:    5000      50    0    0    0     0          0     0 "
           "    2000      20    0    0    0     0       0          0\n"
           "  wlan0:   1000      10    0    0    0     0          0     0 "
           "     100       1    0    0    0     0       0          0\n",
           NET_HEAD);
  put("proc/net/dev", net);
  put("sys/class/net/lo/operstate", "unknown\n");
  put("sys/class/net/eth0/operstate", "up\n");
  put("sys/class/net/wlan0/operstate", "up\n");
}

static void second_tick(void) {
  /* a second later: 150 of 200 ticks busy, 50 of them the kernel's */
  put("proc/stat", "cpu  1100 0 550 8040 110 0 0 0 0 0\n"
                   "cpu0 600 0 250 4000 50 0 0 0 0 0\n"
                   "cpu1 500 0 300 4040 60 0 0 0 0 0\n");
  char net[512];
  snprintf(net, sizeof net,
           "%s  eth0:  205000      70    0    0    0     0          0     0 "
           "    3000      25    0    0    0     0       0          0\n"
           "  wlan0:   1000      10    0    0    0     0          0     0 "
           "     100       1    0    0    0     0       0          0\n",
           NET_HEAD);
  put("proc/net/dev", net);
}

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static CTUI_SCREEN *render(CTUI_WM_SYSVIEW *sv, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, sv, ctui_wm_sysview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);
  return screen;
}

static void test_kinds(void) {
  CTUI_TEST_ASSERT(ctui_wm_sysview_kind("cpu") == CTUI_WM_SYSVIEW_CPU &&
                       ctui_wm_sysview_kind("net") == CTUI_WM_SYSVIEW_NET &&
                       ctui_wm_sysview_kind("disk") == -1 &&
                       ctui_wm_sysview_kind("") == -1,
                   "\"show\"'s names: cpu, mem, gpu, net");
  CTUI_WM_SYSVIEW sv = ctui_wm_sysview_make();
  CTUI_TEST_ASSERT(sv.nshow == 2 && sv.show[0] == CTUI_WM_SYSVIEW_CPU &&
                       sv.show[1] == CTUI_WM_SYSVIEW_MEM && sv.every_ms == 2000,
                   "the default: cpu and mem every 2 s");
  char cmd[512];
  setenv("HOME", "/home/me", 1);
  CTUI_TEST_ASSERT(ctui_wm_sysview_click(cmd, sizeof cmd) &&
                       !strcmp(cmd, "{\"cmd\":\"app\",\"action\":\"tab\","
                                    "\"cwd\":\"/home/me\",\"argv\":"
                                    "[\"ctui-top\"]}"),
                   "a click: ctui-top in a tab at home (%s)", cmd);
}

static void test_widget(void) {
  CTUI_TEST_ASSERT(mkdtemp(g_root) != NULL, "a scratch root");
  first_tick();
  CTUI_WM_SYSVIEW sv = ctui_wm_sysview_make();
  sv.show[0] = CTUI_WM_SYSVIEW_CPU;
  sv.show[1] = CTUI_WM_SYSVIEW_MEM;
  sv.show[2] = CTUI_WM_SYSVIEW_GPU;
  sv.show[3] = CTUI_WM_SYSVIEW_NET;
  sv.nshow = 4;
  ctui_wm_sysview_start(&sv, g_root);
  ctui_wm_sysview_tick(&sv, 10000);
  CTUI_TEST_ASSERT(sv.cpu.count == 0 && sv.mem.count == 1 &&
                       sv.mem.v[0] == 40 && sv.rx.count == 0 &&
                       !strcmp(sv.net, "eth0"),
                   "first tick: no CPU rate yet, memory 40 %%, the busiest "
                   "interface that's up and not lo (%s)",
                   sv.net);
  CTUI_TEST_ASSERT(!ctui_wm_sysview_shows(&sv, CTUI_WM_SYSVIEW_GPU) &&
                       ctui_wm_sysview_shows(&sv, CTUI_WM_SYSVIEW_NET),
                   "no card: no GPU shown");
  CTUI_TEST_ASSERT(sv.t.nprocs == 0 && sv.t.ndisks == 0,
                   "no process scan, no disks: only what it shows");

  second_tick();
  ctui_wm_sysview_tick(&sv, 11000);
  CTUI_TEST_ASSERT(sv.cpu.count == 1 && sv.cpu.v[0] == 75 &&
                       sv.kern.v[0] == 25 && sv.rx.count == 1 &&
                       sv.rx.v[0] == 200000 && sv.tx.v[0] == 1000,
                   "second tick: CPU 75 %% (kernel 25), eth0 200000 B/s in, "
                   "1000 out (%d %d %.0f %.0f)",
                   sv.cpu.v[0], sv.kern.v[0], sv.rx.v[0], sv.tx.v[0]);

  /* --- one row: meters side by side --- */
  CTUI_SCREEN *s = render(&sv, 1, 80);
  CTUI_TEST_ASSERT(!sv.graphs && ctui_test_row_contains(s, 0, "CPU ") &&
                       ctui_test_row_contains(s, 0, " 75%") &&
                       ctui_test_row_contains(s, 0, "MEM ") &&
                       ctui_test_row_contains(s, 0, " 40%") &&
                       ctui_test_row_contains(s, 0,
                                              "NET \xe2\x96\xbc 195K "
                                              "\xe2\x96\xb2 1.0K") &&
                       !ctui_test_row_contains(s, 0, "GPU"),
                   "one row: CPU, MEM as meters with their numbers, the "
                   "network's rates, no GPU");
  CTUI_TEST_ASSERT(ctui_test_row_contains(s, 0, "\xe2\x96\x88") &&
                       ctui_test_row_contains(s, 0, "\xe2\x96\x91"),
                   "without a look: block meters");
  ctui_screen_free(s);

  s = render(&sv, 1, 200);
  CTUI_TEST_ASSERT(
      ctui_test_cell(s, 0, 0) == 'C' && ctui_test_cell(s, 0, 24) == 'M' &&
          ctui_test_cell(s, 0, 48) == 'N' && ctui_test_cell(s, 0, 19) == '7',
      "a wide bar: meters %d columns wide, packed", CTUI_WM_SYSVIEW_METER_MAX);
  ctui_screen_free(s);

  /* --- three rows: stacked --- */
  s = render(&sv, 3, 40);
  CTUI_TEST_ASSERT(!sv.graphs && ctui_test_row_contains(s, 0, "CPU ") &&
                       ctui_test_row_contains(s, 1, "MEM ") &&
                       ctui_test_row_contains(s, 2, "NET "),
                   "a row each: stacked meters");
  ctui_screen_free(s);

  /* --- tall: graphs --- */
  s = render(&sv, 15, 40);
  CTUI_TEST_ASSERT(sv.graphs && ctui_test_row_contains(s, 0, "CPU 75 %") &&
                       ctui_test_row_contains(s, 5,
                                              "Memory 40 % \xc2\xb7 "
                                              "400K of 1.0M") &&
                       ctui_test_row_contains(s, 10, "eth0 \xe2\x96\xbc"),
                   "three rows each and more: a heading over each graph");
  CTUI_TEST_ASSERT(ctui_test_row_contains(s, 3, "\xe2\x96\x88") &&
                       !ctui_test_row_contains(s, 4, "\xe2\x96\x88"),
                   "without a look: block columns, a blank row between");
  ctui_screen_free(s);

  /* --- in a look --- */
  drawn_begin();
  s = render(&sv, 1, 80);
  CTUI_TEST_ASSERT(drawn_cells(s, 0) > 20 &&
                       ctui_test_row_contains(s, 0, " 75%") &&
                       !ctui_test_row_contains(s, 0, "\xe2\x96\x91"),
                   "in a look: the meters drawn (LEVEL), the numbers text");
  ctui_screen_free(s);
  s = render(&sv, 15, 40);
  CTUI_TEST_ASSERT(drawn_at(s, 1, 0, 40) && drawn_at(s, 3, 0, 40) &&
                       !drawn_cells(s, 4) && drawn_at(s, 6, 0, 40) &&
                       drawn_at(s, 14, 0, 40) &&
                       ctui_test_row_contains(s, 0, "CPU 75 %"),
                   "... the graphs drawn, one live image each");
  ctui_screen_free(s);
  for (int k = 0; k < CTUI_WM_SYSVIEW_KINDS; k++) {
    ctui_drawn_live_free(&sv.live[k]);
  }
  drawn_end();

  ctui_wm_top_free(&sv.t);
  char rm[128];
  snprintf(rm, sizeof rm, "rm -rf '%s'", g_root);
  CTUI_TEST_ASSERT(system(rm) == 0, "the scratch root removed");
}

int main(void) {
  test_kinds();
  test_widget();
  return ctui_test_summary();
}
