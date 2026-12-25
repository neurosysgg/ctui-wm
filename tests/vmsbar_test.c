/* plugins/vms/vmsbar.c: the vms bar widget's arithmetic -- the machines'
 * CPU from their CPU time between two looks, the host's from /proc/stat,
 * its memory from /proc/meminfo -- and the one-row text. */
#define _GNU_SOURCE
#include "vmsbar.h"

#include "ctui.h"
#include "ctui_test.h"

#include <string.h>

int main(void) {
  ctui_log_init(E_ERR);
  CTUI_WM_VMSBAR_VM prev[2] = {
      {.name = "win11", .uuid = "u1", .cpu_ns = 10000000000ULL, .vcpus = 4},
      {.name = "arch", .uuid = "u2", .cpu_ns = 5000000000ULL, .vcpus = 2},
  };
  CTUI_WM_VMSBAR_VM cur[3] = {
      /* 2 s later: win11 used 4 s of CPU over 4 vCPUs = 50 % */
      {.name = "win11", .uuid = "u1", .cpu_ns = 14000000000ULL, .vcpus = 4},
      /* arch restarted: its counter went down */
      {.name = "arch", .uuid = "u2", .cpu_ns = 1000000ULL, .vcpus = 2},
      {.name = "new", .uuid = "u3", .cpu_ns = 5ULL, .vcpus = 1},
  };

  ctui_wm_vmsbar_rates(prev, 2, cur, 3, 2000);
  CTUI_TEST_ASSERT(cur[0].cpu_pct == 50 && cur[1].cpu_pct == 0 &&
                       cur[2].cpu_pct == -1,
                   "CPU of its own vCPUs; a restart counts 0; a new one waits "
                   "(%d %d %d)",
                   cur[0].cpu_pct, cur[1].cpu_pct, cur[2].cpu_pct);
  cur[0].cpu_ns = 30000000000ULL;
  ctui_wm_vmsbar_rates(prev, 2, cur, 1, 2000);
  CTUI_TEST_ASSERT(cur[0].cpu_pct == 100, "capped at 100");
  ctui_wm_vmsbar_rates(prev, 2, cur, 1, 0);
  CTUI_TEST_ASSERT(cur[0].cpu_pct == -1, "no time passed: not yet");

  unsigned long long busy;
  unsigned long long total;
  CTUI_TEST_ASSERT(ctui_wm_vmsbar_stat("cpu  100 5 50 800 45 0 0 0 0 0\n",
                                       &busy, &total) == 0 &&
                       total == 1000 && busy == 155,
                   "/proc/stat: idle and iowait aren't busy");
  CTUI_TEST_ASSERT(ctui_wm_vmsbar_stat("cpu0 1 2 3 4\n", &busy, &total) == -1 &&
                       ctui_wm_vmsbar_stat("intr 5\n", &busy, &total) == -1,
                   "only the summary line");
  CTUI_TEST_ASSERT(ctui_wm_vmsbar_mem("MemTotal:  1000 kB\nMemFree: 1 kB\n"
                                      "MemAvailable:  250 kB\n") == 75 &&
                       ctui_wm_vmsbar_mem("MemTotal: 1000 kB\n") == -1,
                   "/proc/meminfo: used = total less available");

  CTUI_WM_VMSBAR vmsbar = ctui_wm_vmsbar_make();
  char line[256];

  ctui_wm_vmsbar_line(&vmsbar, line, sizeof line);
  CTUI_TEST_ASSERT(!strcmp(line, "\xe2\xac\xa2 none"),
                   "no machines, no host "
                   "yet: %s",
                   line);
  vmsbar.vms[0] = (CTUI_WM_VMSBAR_VM){.name = "win11", .cpu_pct = 12};
  vmsbar.vms[1] = (CTUI_WM_VMSBAR_VM){.name = "arch", .cpu_pct = -1};
  vmsbar.count = 2;
  vmsbar.host_cpu = 23;
  ctui_wm_vmsbar_line(&vmsbar, line, sizeof line);
  CTUI_TEST_ASSERT(!strcmp(line, "\xe2\xac\xa2 win11 12% \xc2\xb7 arch "
                                 "\xe2\x94\x82 host 23%"),
                   "one row: each with its CPU once known, then the host (%s)",
                   line);
  snprintf(vmsbar.error, sizeof vmsbar.error, "no libvirt");
  ctui_wm_vmsbar_line(&vmsbar, line, sizeof line);
  CTUI_TEST_ASSERT(!strcmp(line, "\xe2\xac\xa2 no libvirt"), "an error says "
                                                             "so");
  ctui_log_shutdown();

  return ctui_test_summary();
}
