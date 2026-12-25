/* The Alt+Tab window switcher's popup. River's WM (rwm_action.c) does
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

static void clear_ids(SUPER *super) {
  for (int i = 0; i < super->sw.count; i++) {
    free(super->sw.ids[i]);
  }

  free(super->sw.ids);
  super->sw.ids = NULL;
  super->sw.count = 0;
}

static void take_ids(SUPER *super, const CTUI_JSON *ids) {
  if (!ids || ids->type != CTUI_JSON_ARRAY) {
    return;
  }

  clear_ids(super);
  super->sw.ids =
      calloc((size_t)(ids->count ? ids->count : 1), sizeof *super->sw.ids);

  for (int i = 0; i < ids->count; i++) {
    const char *id = ctui_json_str(&ids->items[i], NULL);
    if (id) {
      super->sw.ids[super->sw.count++] = strdup(id);
    }
  }
}

/* the list to the popup (client), or to every one (-1) */
void ctui_wm_super_switcher_send(SUPER *super, int client) {
  if (!super->sw.since) {
    return;
  }

  ctui_wm_super_windows_icons(super);
  const char *sel = super->sw.sel >= 0 && super->sw.sel < super->sw.count
                        ? super->sw.ids[super->sw.sel]
                        : "";
  CTUI_BUF buf = {0};

  ctui_wm_windows_json_pick(&super->windows, super->sw.ids, super->sw.count,
                            sel, &buf);
  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "switcher", buf.s);
  }

  else {
    ctui_wm_hub_send(super->hub, client, buf.s);
  }

  free(buf.s);
}

void ctui_wm_super_switcher_hello(SUPER *super, int client) {
  if (super->sw.since) {
    ctui_wm_super_switcher_send(super, client);
  }

  else {
    ctui_wm_hub_send(super->hub, client, "{\"switcher_close\":1}");
  }
}

void ctui_wm_super_switcher_gone(SUPER *super) { super->sw.launched_at = 0; }

void ctui_wm_super_switcher_command(SUPER *super, int client,
                                    const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");

  if (strcmp(action, "hide") == 0) {
    if (super->sw.since) {
      ctui_logf(E_DBG, "[CTUI_WM:SWITCHER] - hide @ tick %d\n",
                ctui_tick_advance());
    }

    super->sw.since = 0;
    clear_ids(super);
    ctui_wm_hub_broadcast(super->hub, "switcher", "{\"switcher_close\":1}");

    return;
  }

  if (strcmp(action, "show") != 0 && strcmp(action, "select") != 0) {
    return;
  }

  if (strcmp(action, "show") == 0 || !super->sw.since) {
    super->sw.since = ctui_wm_super_now_ms();
    snprintf(super->sw.output, sizeof super->sw.output, "%s",
             ctui_json_str(ctui_json_get(msg, "output"), ""));
  }

  take_ids(super, ctui_json_get(msg, "ids"));
  super->sw.sel = ctui_json_int(ctui_json_get(msg, "sel"), 0);
  ctui_wm_super_switcher_send(super, -1);
}

long ctui_wm_super_switcher_next_ms(const SUPER *super, long now) {
  if (!super->sw.since || super->sw.launched_at) {
    return -1;
  }

  /* "wm": {"switcher": {"delay": ms}} */
  double delay = ctui_json_num(
      ctui_json_get(ctui_json_get(super->cfg->wm, "switcher"), "delay"),
      SWITCHER_DELAY_MS);
  long at = super->sw.since + (delay > 0 ? (long)delay : 0);
  return at > now ? at - now : 0;
}

/* centered across, a quarter down the screen the switch started on; never
 * takes the keyboard (the WM's bindings drive it) */
void ctui_wm_super_switcher_tick(SUPER *super, long now) {
  if (ctui_wm_super_switcher_next_ms(super, now) != 0) {
    return;
  }

  super->sw.launched_at = now; /* one try per switch */
  const CHILD *host = ctui_wm_super_overlay_host(
      super, super->sw.output[0] ? super->sw.output : NULL);

  if (!host) {
    ctui_logf(E_WRN, "[CTUI_WM:SWITCHER] - no running zone to show it in\n");
    return;
  }

  int lines = super->sw.count < SWITCHER_MAX_LINES ? super->sw.count
                                                   : SWITCHER_MAX_LINES;
  lines = (lines > 1 ? lines : 1) + super->cfg->popups.rows;
  int width = host->out_w * 30 / 100;

  width = width > 320 ? width : 320;
  width = width < host->out_w ? width : host->out_w;
  char output[80];
  char left[32];
  char top[32];
  char columns[32];
  char nlines[32];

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

  ctui_wm_super_overlay_launch(super, host, "switcher-popup", "switcher", panel,
                               1);
}

void ctui_wm_super_switcher_free(SUPER *super) { clear_ids(super); }
