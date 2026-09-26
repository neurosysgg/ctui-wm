/* the config's "outputs": each monitor's mode, position, scale, ...,
 * applied through wlr-output-management (compositor/outman.h) at start, on
 * a reload and to a monitor plugged in -- what river has no config of its
 * own for (kanshi's job elsewhere). Only what differs is applied, so the
 * change events it causes settle at once; a change made meanwhile by
 * something else (ctui-settings' preview, wlr-randr) stays until the next
 * reload. */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "compositor/outman.h"

#include <stdio.h>
#include <string.h>

#define MAX_HEADS 16

/* the heads there at the last look, to tell a plugged-in one */
static char g_seen[MAX_HEADS][64];
static int g_seen_count;

static int seen(const char *name) {
  for (int i = 0; i < g_seen_count; i++) {
    if (strcmp(g_seen[i], name) == 0) {
      return 1;
    }
  }
  return 0;
}

void ctui_wm_super_outputs_apply(SUPER *sv, int plugged) {
  static int told; /* no wlr-output-management: said once */
  if (!sv->cfg || sv->cfg->output_count == 0) {
    return;
  }
  char err[256];
  CTUI_WM_OUTMAN *m = ctui_wm_outman_open(err, sizeof err);
  if (!m) {
    if (!told) {
      ctui_logf(E_WRN, "[CTUI_WM:OUTPUTS] - \"outputs\" not applied: %s\n",
                err);
      told = 1;
    }
    return;
  }
  const CTUI_WM_OUTHEAD *heads;
  int n = ctui_wm_outman_heads(m, &heads);
  CTUI_WM_OUTPUT_CFG sets[MAX_HEADS];
  int count = 0, on_after = 0;
  char names[256] = "";
  for (int i = 0; i < n; i++) {
    const CTUI_WM_OUTPUT_CFG *c = NULL;
    for (int k = 0; k < sv->cfg->output_count; k++) {
      if (strcmp(sv->cfg->outputs[k].name, heads[i].name) == 0) {
        c = &sv->cfg->outputs[k];
      }
    }
    if (plugged && seen(heads[i].name)) {
      c = NULL; /* there before: left as it is */
    }
    on_after += c ? c->enabled : heads[i].enabled;
    if (c && ctui_wm_outman_differs(&heads[i], c) &&
        count < MAX_HEADS) {
      sets[count++] = *c;
      size_t len = strlen(names);
      snprintf(names + len, sizeof names - len, "%s%s", len ? ", " : "",
               c->name);
    }
  }
  g_seen_count = 0;
  for (int i = 0; i < n && i < MAX_HEADS; i++) {
    snprintf(g_seen[g_seen_count++], sizeof g_seen[0], "%s", heads[i].name);
  }
  if (count == 0) {
    ctui_logf(E_INF, "[CTUI_WM:OUTPUTS] - %s\n",
              plugged ? "no new monitor to set up"
                      : "the monitors are as configured");
  } else if (on_after == 0) {
    /* nothing left to draw on, nothing to change it back with */
    ctui_logf(E_ERR, "[CTUI_WM:OUTPUTS] - not applied: \"outputs\" would "
                     "turn every monitor off\n");
  } else if (ctui_wm_outman_apply(m, sets, count, 0, err, sizeof err) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:OUTPUTS] - %s: not applied: %s\n", names, err);
  } else {
    ctui_logf(E_INF, "[CTUI_WM:OUTPUTS] - %s: applied\n", names);
  }
  ctui_wm_outman_close(m);
}
