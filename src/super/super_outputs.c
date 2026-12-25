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

static int seen(const SUPER *super, const char *name) {
  for (int i = 0; i < super->outputs_seen_count; i++) {
    if (strcmp(super->outputs_seen[i], name) == 0) {
      return 1;
    }
  }

  return 0;
}

void ctui_wm_super_outputs_apply(SUPER *super, int plugged) {
  if (!super->cfg || super->cfg->output_count == 0) {
    return;
  }

  char err[256];
  CTUI_WM_OUTMAN *outman = ctui_wm_outman_open(err, sizeof err);

  if (!outman) {
    if (!super->outputs_told) {
      ctui_logf(E_WRN, "[CTUI_WM:OUTPUTS] - \"outputs\" not applied: %s\n",
                err);
      super->outputs_told = 1;
    }

    return;
  }

  const CTUI_WM_OUTHEAD *heads;
  int total = ctui_wm_outman_heads(outman, &heads);
  CTUI_WM_OUTPUT_CFG sets[MAX_HEADS];
  int count = 0;
  int on_after = 0;
  char names[256] = "";

  for (int i = 0; i < total; i++) {
    const CTUI_WM_OUTPUT_CFG *config = NULL;
    for (int k = 0; k < super->cfg->output_count; k++) {
      if (strcmp(super->cfg->outputs[k].name, heads[i].name) == 0) {
        config = &super->cfg->outputs[k];
      }
    }

    if (plugged && seen(super, heads[i].name)) {
      config = NULL; /* there before: left as it is */
    }

    on_after += config ? config->enabled : heads[i].enabled;
    if (config && ctui_wm_outman_differs(&heads[i], config) &&
        count < MAX_HEADS) {
      sets[count++] = *config;
      size_t len = strlen(names);

      snprintf(names + len, sizeof names - len, "%s%s", len ? ", " : "",
               config->name);
    }
  }

  super->outputs_seen_count = 0;
  for (int i = 0; i < total && i < MAX_HEADS; i++) {
    snprintf(super->outputs_seen[super->outputs_seen_count++],
             sizeof super->outputs_seen[0], "%s", heads[i].name);
  }

  if (count == 0) {
    ctui_logf(E_INF, "[CTUI_WM:OUTPUTS] - %s\n",
              plugged ? "no new monitor to set up"
                      : "the monitors are as configured");
  }

  else if (on_after == 0) {
    /* nothing left to draw on, nothing to change it back with */
    ctui_logf(E_ERR, "[CTUI_WM:OUTPUTS] - not applied: \"outputs\" would "
                     "turn every monitor off\n");
  }

  else if (ctui_wm_outman_apply(outman, sets, count, 0, err, sizeof err) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:OUTPUTS] - %s: not applied: %s\n", names, err);
  }

  else {
    ctui_logf(E_INF, "[CTUI_WM:OUTPUTS] - %s: applied\n", names);
  }

  ctui_wm_outman_close(outman);
}
