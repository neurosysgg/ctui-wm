/* The Alt+Tab window switcher's popup. River's window manager (rwm.c) does
 * the switching -- the order, the selection, the focus on Alt's release --
 * and tells us {"cmd":"switcher","action":"show","ids":[...],"sel":N,
 * "output"}, then "select" (a new "sel", maybe new "ids") and "hide". We
 * show the list as a `ctui-wm switcher-popup` overlay once the switch has
 * lasted SWITCHER_DELAY_MS ("delay" under "wm" "switcher"), so a quick
 * Alt+Tab never flashes one. */
/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "super/super_internal.h"

#define SWITCHER_DELAY_MS 120
#define SWITCHER_MAX_LINES 12

static void clear_ids(SUPER *sv) {
  for (int i = 0; i < sv->sw.count; i++) {
    free(sv->sw.ids[i]);
  }
  free(sv->sw.ids);
  sv->sw.ids = NULL;
  sv->sw.count = 0;
}

static void take_ids(SUPER *sv, const CTUI_WM_JSON *ids) {
  if (!ids || ids->type != CTUI_WM_JSON_ARRAY) {
    return;
  }
  clear_ids(sv);
  sv->sw.ids =
      calloc((size_t)(ids->count ? ids->count : 1), sizeof *sv->sw.ids);
  for (int i = 0; i < ids->count; i++) {
    const char *id = ctui_wm_json_str(&ids->items[i], NULL);
    if (id) {
      sv->sw.ids[sv->sw.count++] = strdup(id);
    }
  }
}

/* the list to the popup (client), or to every one (-1) */
void ctui_wm_super_switcher_send(SUPER *sv, int client) {
  if (!sv->sw.since) {
    return;
  }
  ctui_wm_super_windows_icons(sv);
  const char *sel = sv->sw.sel >= 0 && sv->sw.sel < sv->sw.count
                        ? sv->sw.ids[sv->sw.sel]
                        : "";
  CTUI_WM_BUF b = {0};
  ctui_wm_windows_json_pick(&sv->windows, sv->sw.ids, sv->sw.count, sel, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "switcher", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

void ctui_wm_super_switcher_hello(SUPER *sv, int client) {
  if (sv->sw.since) {
    ctui_wm_super_switcher_send(sv, client);
  } else {
    ctui_wm_hub_send(sv->hub, client, "{\"switcher_close\":1}");
  }
}

void ctui_wm_super_switcher_gone(SUPER *sv) { sv->sw.launched_at = 0; }

void ctui_wm_super_switcher_command(SUPER *sv, int client,
                                    const CTUI_WM_JSON *msg) {
  (void)client;
  const char *action = ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "");
  if (strcmp(action, "hide") == 0) {
    if (sv->sw.since) {
      ctui_logf(E_DBG, "[CTUI_WM:SWITCHER] - hide @ tick %d\n",
                ctui_tick_advance());
    }
    sv->sw.since = 0;
    clear_ids(sv);
    ctui_wm_hub_broadcast(sv->hub, "switcher", "{\"switcher_close\":1}");
    return;
  }
  if (strcmp(action, "show") != 0 && strcmp(action, "select") != 0) {
    return;
  }
  if (strcmp(action, "show") == 0 || !sv->sw.since) {
    sv->sw.since = ctui_wm_super_now_ms();
    snprintf(sv->sw.output, sizeof sv->sw.output, "%s",
             ctui_wm_json_str(ctui_wm_json_get(msg, "output"), ""));
  }
  take_ids(sv, ctui_wm_json_get(msg, "ids"));
  sv->sw.sel = (int)ctui_wm_json_num(ctui_wm_json_get(msg, "sel"), 0);
  ctui_wm_super_switcher_send(sv, -1);
}

long ctui_wm_super_switcher_next_ms(const SUPER *sv, long now) {
  if (!sv->sw.since || sv->sw.launched_at) {
    return -1;
  }
  /* "wm": {"switcher": {"delay": ms}} */
  double delay = ctui_wm_json_num(
      ctui_wm_json_get(ctui_wm_json_get(sv->cfg->wm, "switcher"), "delay"),
      SWITCHER_DELAY_MS);
  long at = sv->sw.since + (delay > 0 ? (long)delay : 0);
  return at > now ? at - now : 0;
}

/* centered across, a quarter down the screen the switch started on; never
 * takes the keyboard (the WM's bindings drive it) */
void ctui_wm_super_switcher_tick(SUPER *sv, long now) {
  if (ctui_wm_super_switcher_next_ms(sv, now) != 0) {
    return;
  }
  sv->sw.launched_at = now; /* one try per switch */
  const CHILD *host =
      ctui_wm_super_overlay_host(sv, sv->sw.output[0] ? sv->sw.output : NULL);
  if (!host) {
    ctui_logf(E_WRN, "[CTUI_WM:SWITCHER] - no running zone to show it in\n");
    return;
  }
  int lines =
      sv->sw.count < SWITCHER_MAX_LINES ? sv->sw.count : SWITCHER_MAX_LINES;
  lines = (lines > 1 ? lines : 1) + sv->cfg->popups.rows;
  int width = host->out_w * 30 / 100;
  width = width > 320 ? width : 320;
  width = width < host->out_w ? width : host->out_w;
  char output[80], left[32], top[32], columns[32], nlines[32];
  snprintf(output, sizeof output, "output-name=%s", host->screen);
  snprintf(left, sizeof left, "margin-left=%d", (host->out_w - width) / 2);
  snprintf(top, sizeof top, "margin-top=%d", host->out_h / 4);
  snprintf(columns, sizeof columns, "columns=%dpx", width);
  snprintf(nlines, sizeof nlines, "lines=%d", lines);
  const char *panel[] = {"edge=none",
                         "layer=overlay",
                         "focus-policy=not-allowed",
                         output,
                         left,
                         top,
                         columns,
                         nlines,
                         NULL};
  ctui_wm_super_overlay_launch(sv, host, "switcher-popup", "switcher", panel,
                               1);
}

void ctui_wm_super_switcher_free(SUPER *sv) { clear_ids(sv); }
