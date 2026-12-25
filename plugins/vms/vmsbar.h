#ifndef CTUI_WM_VMSBAR_H
#define CTUI_WM_VMSBAR_H

#include "json/json.h"

#include "ctui.h"

#include <libvirt/libvirt.h>

/* "widget": "vms" (plugins/vms): the running virtual machines and the
 * host's load, for a bar -- libvirt read-only, polled, so a zone showing
 * it is the only process with libvirt in it.
 *  - 1 row: "⬢ win11 12% · arch 3% │ host 23%" (the busiest first), or
 *    "⬢ none │ host 23%".
 *  - 2+ rows: a row per running machine, name, a bar of its CPU (of its
 *    own vCPUs) and memory; the last row the host's CPU and memory.
 * A click opens ctui-vms in a tab of the terminal zone (the hub's "app"
 * command). Without libvirt (or no permission) it says so and tries
 * again every 10 s. */

#define CTUI_WM_VMSBAR_MAX 32

typedef struct {
  char name[64];
  char uuid[VIR_UUID_STRING_BUFLEN];
  unsigned long long cpu_ns; /* CPU time so far */
  int vcpus;
  unsigned long long mem_kib;
  int cpu_pct; /* over the last interval, of its vCPUs; -1 = not yet */
} CTUI_WM_VMSBAR_VM;

typedef struct {
  unsigned char fg, bg, dim_fg, bar_fg;
  int every_ms; /* how often it looks */
  char uri[256];

  virConnectPtr conn;
  char error[128]; /* why there's no connection ("" = connected) */
  CTUI_WM_VMSBAR_VM vms[CTUI_WM_VMSBAR_MAX];
  int count;
  long long sampled_ms; /* when vms were read (monotonic) */
  /* the host: /proc/stat's busy and total jiffies last time, its CPU %,
   * memory used % (-1 = not yet) */
  unsigned long long host_busy, host_total;
  int host_cpu, host_mem;
  CTUI_TIMER *timer;
} CTUI_WM_VMSBAR;

CTUI_WM_VMSBAR ctui_wm_vmsbar_make(void);

/* the next sample of the machines (already sorted busiest first by the
 * caller or not): each one's CPU % from the one before with the same uuid,
 * dt_ms apart. Machines not seen before get -1. */
void ctui_wm_vmsbar_rates(const CTUI_WM_VMSBAR_VM *prev, int prev_n,
                          CTUI_WM_VMSBAR_VM *cur, int count, long long dt_ms);

/* /proc/stat's first line ("cpu  user nice system idle iowait irq
 * softirq steal ...") into busy and total jiffies: 0, or -1 */
int ctui_wm_vmsbar_stat(const char *line, unsigned long long *busy,
                        unsigned long long *total);
/* /proc/meminfo's text: the % of memory in use (MemTotal less
 * MemAvailable), -1 if it doesn't say */
int ctui_wm_vmsbar_mem(const char *meminfo);

/* the one-row text into out */
void ctui_wm_vmsbar_line(const CTUI_WM_VMSBAR *vmsbar, char *out, size_t cap);

void ctui_wm_vmsbar_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the plugin's widget slot (plugin.h); uri: the config's "vms" "uri"
 * (NULL: libvirt's default) unless the widget's own "uri" says */
CTUI_WIDGET *ctui_wm_vmsbar_build(const CTUI_JSON *section, char *err,
                                  size_t cap);
/* the config's "vms" "uri", from the plugin's init */
void ctui_wm_vmsbar_default_uri(const char *uri);

#endif
