/* overlays: windows the supervisor opens in a running zone's kitty (the
 * notification popup, the OSD, the tray menu, the keyboard popups) */
#define _GNU_SOURCE

#include "super_internal.h"

/* a running zone on screen (NULL = any), whose kitty will host an overlay
 * (the notification popup, the OSD). A shared zone if there is one: its
 * kitty is already the one many surfaces live in, and a terminal zone's
 * strips would see the overlay in their `ls` */
const CHILD *ctui_wm_super_overlay_host(const SUPER *sv, const char *screen) {
  const CHILD *any = NULL;
  for (int i = 0; i < sv->child_count; i++) {
    const CHILD *c = &sv->children[i];
    if (c->pid > 0 && (!screen || strcmp(c->screen, screen) == 0)) {
      if (c->host >= 0) {
        return c;
      }
      any = any ? any : c;
    }
  }
  return any;
}

int ctui_wm_super_px(CTUI_WM_LEN len, int of) {
  return (int)(len.percent ? len.value * of / 100.0 : len.value);
}

/* runs `ctui-wm <subcmd>` as an overlay os-panel (panel: `kitten panel`
 * settings, NULL-terminated) in host's kitty: one more window in a running
 * kitty costs ~7 MB, a panel of its own ~110. Its cwd (and so its
 * ctui.log) is <state dir>/<subcmd>. keep_focus leaves kitty's own idea of
 * the focused window alone -- but then kitty never reports the new
 * window's focus-out to it. Returns 1 on success. */
int ctui_wm_super_overlay_launch(const SUPER *sv, const CHILD *host,
                                 const char *subcmd, const char *window_class,
                                 const char *const *panel, int keep_focus) {
  const char *args[] = {sv->self_exe,
                        subcmd,
                        "-c",
                        sv->config_path,
                        sv->verbosity == E_ALL ? "-v" : NULL,
                        NULL};
  char cwd[4096 + 72];
  snprintf(cwd, sizeof cwd, "%s/%s", sv->state_dir, subcmd);
  ctui_wm_super_mkdir_p(cwd);

  CTUI_WM_KITTY k = {0};
  snprintf(k.path, sizeof k.path, "%s",
           ctui_wm_super_child_socket(sv, host));
  CTUI_WM_LAUNCH spec = {.type = "os-panel",
                         .keep_focus = keep_focus,
                         .cwd = cwd,
                         .args = args,
                         .os_panel = panel,
                         .os_window_class = window_class};
  int id = ctui_wm_kitty_launch(&k, &spec);
  ctui_logf(id > 0 ? E_INF : E_WRN,
            "[CTUI_WM:SUPER] - %s launch in %s/%s: %s @ tick %d\n", subcmd,
            host->screen, host->zone, id > 0 ? "ok" : "failed",
            ctui_tick_advance());
  return id > 0;
}

/* --- keyboard popups (the clipboard's, the launcher) --- */

/* show the popup, or (toggle) hide it if it's up or on its way */
void ctui_wm_super_kbd_popup_toggle(SUPER *sv, POPUP *p, int toggle) {
  int up = ctui_wm_hub_count(sv->hub, p->role) > 0;
  int launching =
      !up && p->launched_at && ctui_wm_super_now_ms() - p->launched_at < 3000;
  if (toggle && (up || launching)) {
    if (up) {
      ctui_wm_hub_broadcast(sv->hub, p->role, p->close_msg);
    } else {
      p->cancel = 1;
    }
    p->wanted = 0;
    return;
  }
  if (!up && !launching) {
    p->wanted = 1;
    p->cancel = 0;
  }
}

/* its hello: close it right away if it was toggled off while launching */
void ctui_wm_super_kbd_popup_hello(SUPER *sv, POPUP *p, int client) {
  if (p->cancel) {
    p->cancel = 0;
    ctui_wm_hub_send(sv->hub, client, p->close_msg);
  }
}

/* centered, a quarter down the screen, keyboard-focused: `ctui-wm subcmd`
 * in a zone on screen (NULL: any) */
void ctui_wm_super_kbd_popup_launch(SUPER *sv, POPUP *p, const char *subcmd,
                                    const char *screen, CTUI_WM_LEN len,
                                    int rows) {
  p->wanted = 0;
  const CHILD *host = ctui_wm_super_overlay_host(sv, screen);
  if (!host) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - no running zone to show %s in\n",
              subcmd);
    return;
  }
  int width = ctui_wm_super_px(len, host->out_w);
  width = width < host->out_w ? width : host->out_w;
  char output[80], left[32], top[32], columns[32], lines[32];
  snprintf(output, sizeof output, "output-name=%s", host->screen);
  snprintf(left, sizeof left, "margin-left=%d", (host->out_w - width) / 2);
  snprintf(top, sizeof top, "margin-top=%d", host->out_h / 4);
  snprintf(columns, sizeof columns, "columns=%dpx", width);
  snprintf(lines, sizeof lines, "lines=%d", rows);
  const char *panel[] = {"edge=none",
                         "layer=overlay",
                         "focus-policy=on-demand",
                         output,
                         left,
                         top,
                         columns,
                         lines,
                         NULL};
  /* "dialog", not the tray menu's "tooltip": KWin activates a new dialog
   * layer surface (so the keyboard works without a click), but never a
   * tooltip. Without keep_focus, so a click elsewhere is a focus-out. */
  if (ctui_wm_super_overlay_launch(sv, host, subcmd, "dialog", panel, 0)) {
    p->launched_at = ctui_wm_super_now_ms();
  }
}
