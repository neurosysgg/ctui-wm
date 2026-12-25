/* overlays: windows the supervisor opens in a running zone's kitty (the
 * notification popup, the OSD, the tray menu, the keyboard popups) */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include <math.h>

/* a running zone on screen (NULL = any) to host an overlay (the
 * notification popup, the OSD): a ctui-host zone first -- the screen's
 * popups go where its zones are drawn (notes/kittyless.md z6) -- unless
 * kitty_only (a popup that needs kitty: the chooser is another program,
 * a terminal app of its own); then a shared zone, whose
 * kitty is already the one many surfaces live in (a terminal zone's
 * strips would see the overlay in their `ls`); then any */
static const CHILD *overlay_host(const SUPER *super, const char *screen,
                                 int kitty_only) {
  const CHILD *shared = NULL;
  const CHILD *any = NULL;

  for (int i = 0; i < super->child_count; i++) {
    const CHILD *child = &super->children[i];
    int ctui = child->host >= 0 && super->hosts[child->host].ctui;

    if (child->pid <= 0 || child->parked ||
        (screen && strcmp(child->screen, screen))) {
      continue;
    }

    if (ctui) {
      if (!kitty_only) {
        return child;
      }
    }

    else if (child->host >= 0) {
      shared = shared ? shared : child;
    }

    else {
      any = any ? any : child;
    }
  }

  return shared ? shared : any;
}

/* overlay_host(), or any screen's while screen has none running (its
 * monitor unplugged): a popup elsewhere beats none */
const CHILD *ctui_wm_super_overlay_host(const SUPER *super,
                                        const char *screen) {
  const CHILD *child = overlay_host(super, screen, 0);
  return child || !screen ? child : overlay_host(super, NULL, 0);
}

const CHILD *ctui_wm_super_overlay_kitty(const SUPER *super,
                                         const char *screen) {
  const CHILD *child = overlay_host(super, screen, 1);
  return child || !screen ? child : overlay_host(super, NULL, 1);
}

const CHILD *ctui_wm_super_popup_in(const SUPER *super, const CHILD *at) {
  if (!at->cfg || !ctui_wm_zone_kitty_terminal(at->cfg)) {
    return at; /* a ctui-host zone's too: on the host (z6) */
  }

  const CHILD *in = ctui_wm_super_overlay_host(super, at->screen);
  return in ? in : at;
}

int ctui_wm_super_px(CTUI_WM_LEN len, int whole) {
  return (int)(len.percent ? len.value * whole / 100.0 : len.value);
}

/* runs `ctui-wm <subcmd>` as an overlay os-panel (panel: `kitten panel`
 * settings, NULL-terminated) in host's kitty: one more window in a running
 * kitty costs ~7 MB, a panel of its own ~110. Its cwd (and so its
 * ctui.log) is <state dir>/<subcmd>. keep_focus leaves kitty's own idea of
 * the focused window alone -- but then kitty never reports the new
 * window's focus-out to it. Returns 1 on success. */
/* the window kitty makes for panel (`kitten panel` settings) on host's
 * screen, in logical px, as `--window=WxH@SCALE` into out: an axis sized
 * in px or by the screen known (kitty adds 1 px to a sized one:
 * glfw/wl_window.c calculate_layer_size()), one sized in cells 0 -- the
 * popup knows its cells (widgets/frame.h) */
void ctui_wm_super_overlay_window(const CHILD *host, const char *const *panel,
                                  char *out, size_t cap) {
  /* top right bottom left */
  int px[2] = {0, 0};
  int margin[4] = {0, 0, 0, 0};
  const char *edge = "none";
  static const char *const margins[] = {
      "margin-top=", "margin-right=", "margin-bottom=", "margin-left="};

  for (int i = 0; panel && panel[i]; i++) {
    const char *cur = panel[i];
    int axis = strncmp(cur, "columns=", 8) == 0 ? 0
               : strncmp(cur, "lines=", 6) == 0 ? 1
                                                : -1;

    if (axis >= 0) {
      const char *value = strchr(cur, '=') + 1;
      size_t len = strlen(value);

      px[axis] =
          len > 2 && strcmp(value + len - 2, "px") == 0 ? atoi(value) + 1 : 0;
    }

    else if (strncmp(cur, "edge=", 5) == 0) {
      edge = cur + 5;
    }

    for (int match_at = 0; match_at < 4; match_at++) {
      if (strncmp(cur, margins[match_at], strlen(margins[match_at])) == 0) {
        margin[match_at] = atoi(cur + strlen(margins[match_at]));
      }
    }
  }

  /* an edge panel spans its edge, less its margins */
  if (strcmp(edge, "top") == 0 || strcmp(edge, "bottom") == 0) {
    px[0] = host->out_w - margin[1] - margin[3];
  }

  else if (strcmp(edge, "left") == 0 || strcmp(edge, "right") == 0) {
    px[1] = host->out_h - margin[0] - margin[2];
  }

  snprintf(out, cap, "--window=%dx%d@%g", px[0] > 0 ? px[0] : 0,
           px[1] > 0 ? px[1] : 0, host->out_scale > 0 ? host->out_scale : 1);
}

static int overlay_launch(const SUPER *super, const CHILD *host,
                          const char *subcmd, const char *target,
                          const char *window_class, const char *const *panel,
                          int keep_focus) {
  const char *args[8] = {super->self_exe, subcmd, "-c", super->config_path};
  int count = 4;

  if (super->verbosity == E_ALL) {
    args[count++] = "-v";
  }

  char window[64];
  ctui_wm_super_overlay_window(host, panel, window, sizeof window);
  args[count++] = window;

  if (target) {
    args[count++] = target;
  }

  char cwd[4096 + 72];
  snprintf(cwd, sizeof cwd, "%s/%s", super->state_dir, subcmd);
  ctui_wm_super_mkdir_p(cwd);

  if (host->host >= 0 && super->hosts[host->host].ctui) {
    args[count] = NULL;
    return ctui_wm_super_host_popup(super, host, args, cwd, window_class,
                                    panel);
  }

  CTUI_WM_KITTY kitty = {0};
  snprintf(kitty.path, sizeof kitty.path, "%s",
           ctui_wm_super_child_socket(super, host));
  CTUI_WM_LAUNCH spec = {.type = "os-panel",
                         .keep_focus = keep_focus,
                         .cwd = cwd,
                         .args = args,
                         .os_panel = panel,
                         .os_window_class = window_class};
  int id = ctui_wm_kitty_launch(&kitty, &spec);

  ctui_logf(id > 0 ? E_INF : E_WRN,
            "[CTUI_WM:SUPER] - %s launch in %s/%s: %s @ tick %d\n", subcmd,
            host->screen, host->zone, id > 0 ? "ok" : "failed",
            ctui_tick_advance());
  return id > 0;
}

int ctui_wm_super_overlay_launch_argv(const SUPER *super, const CHILD *host,
                                      const char *const *args, const char *cwd,
                                      const char *window_class,
                                      const char *const *panel) {
  CTUI_WM_KITTY kitty = {0};
  snprintf(kitty.path, sizeof kitty.path, "%s",
           ctui_wm_super_child_socket(super, host));
  CTUI_WM_LAUNCH spec = {.type = "os-panel",
                         .cwd = cwd,
                         .args = args,
                         .os_panel = panel,
                         .os_window_class = window_class};
  int id = ctui_wm_kitty_launch(&kitty, &spec);

  ctui_logf(id > 0 ? E_INF : E_WRN,
            "[CTUI_WM:SUPER] - %s launch in %s/%s: %s @ tick %d\n", args[0],
            host->screen, host->zone, id > 0 ? "ok" : "failed",
            ctui_tick_advance());
  return id > 0;
}

int ctui_wm_super_overlay_launch_target(const SUPER *super, const CHILD *host,
                                        const char *subcmd, const char *target,
                                        const char *window_class,
                                        const char *const *panel) {
  return overlay_launch(super, host, subcmd, target, window_class, panel, 0);
}

int ctui_wm_super_overlay_launch(const SUPER *super, const CHILD *host,
                                 const char *subcmd, const char *window_class,
                                 const char *const *panel, int keep_focus) {
  return overlay_launch(super, host, subcmd, NULL, window_class, panel,
                        keep_focus);
}

/* --- keyboard popups (the clipboard's, the launcher) --- */

/* show the popup, or (toggle) hide it if it's up or on its way */
void ctui_wm_super_kbd_popup_toggle(SUPER *super, POPUP *popup, int toggle) {
  int up = ctui_wm_hub_count(super->hub, popup->role) > 0;
  int launching = !up && popup->launched_at &&
                  ctui_wm_super_now_ms() - popup->launched_at < 3000;

  if (toggle && (up || launching)) {
    if (up) {
      ctui_wm_hub_broadcast(super->hub, popup->role, popup->close_msg);
    }

    else {
      popup->cancel = 1;
    }

    popup->wanted = 0;
    return;
  }

  if (!up && !launching) {
    popup->wanted = 1;
    popup->cancel = 0;
  }
}

/* its hello: close it right away if it was toggled off while launching */
void ctui_wm_super_kbd_popup_hello(SUPER *super, POPUP *popup, int client) {
  if (popup->cancel) {
    popup->cancel = 0;
    ctui_wm_hub_send(super->hub, client, popup->close_msg);
  }
}

/* centered, a quarter down the screen, keyboard-focused: `ctui-wm subcmd`
 * in a zone on screen (NULL: any) */
void ctui_wm_super_kbd_popup_launch(SUPER *super, POPUP *popup,
                                    const char *subcmd, const char *screen,
                                    CTUI_WM_LEN len, int rows) {
  popup->wanted = 0;
  rows += super->cfg->popups.rows;
  const CHILD *host = ctui_wm_super_overlay_host(super, screen);

  if (!host) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - no running zone to show %s in\n",
              subcmd);
    return;
  }

  int width = ctui_wm_super_px(len, host->out_w);
  width = width < host->out_w ? width : host->out_w;
  char output[80];
  char left[32];
  char top[32];
  char columns[32];
  char lines[32];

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
  if (ctui_wm_super_overlay_launch(super, host, subcmd, "dialog", panel, 0)) {
    popup->launched_at = ctui_wm_super_now_ms();
  }
}

/* --- widget popups: a one-row widget's full form, under its click --- */

/* columns and lines of the popups, unless the widget's "popup" says */
static const struct {
  const char *widget;
  int cols, lines;
} WPOP_SIZES[] = {{"network", 48, 14},   {"battery", 40, 8},
                  {"bluetooth", 44, 10}, {"devices", 48, 8},
                  {"wiz", 46, 12},       {"hidpp", 48, 9},
                  {"vpn", 44, 20}};

void ctui_wm_super_wpopup_command(SUPER *super, int client,
                                  const CTUI_JSON *msg) {
  (void)client;
  long now = ctui_wm_super_now_ms();
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "open");

  if (strcmp(action, "closing") == 0) {
    snprintf(super->wpop.closed_key, sizeof super->wpop.closed_key, "%s",
             ctui_json_str(ctui_json_get(msg, "key"), ""));
    super->wpop.closed_at = now;

    if (strcmp(super->wpop.key, super->wpop.closed_key) == 0) {
      super->wpop.key[0] = '\0';
    }

    return;
  }

  char screen[64];
  char zone[64];
  char key[200];
  int index = ctui_json_int(ctui_json_get(msg, "index"), -1);
  /* or a widget by name, not in the config ("wiz", the lights' popup),
   * with an argument for it: SCREEN/ZONE/NAME=ARG */
  const char *named = ctui_json_str(ctui_json_get(msg, "widget"), NULL);
  const char *arg = ctui_json_str(ctui_json_get(msg, "arg"), "");

  if (sscanf(ctui_json_str(ctui_json_get(msg, "zone"), ""), "%63[^/]/%63s",
             screen, zone) != 2 ||
      (index < 0 && !named) || (named && strpbrk(named, "/= ")) ||
      strpbrk(arg, "/ ")) {
    return;
  }

  if (named) {
    snprintf(key, sizeof key, "%s/%s/%s=%s", screen, zone, named, arg);
  }

  else {
    snprintf(key, sizeof key, "%s/%s/%d", screen, zone, index);
  }

  int up = ctui_wm_hub_count(super->hub, "widgetpopup") > 0;
  int same = strcmp(super->wpop.key, key) == 0;

  if (same && !up && now - super->wpop.launched_at < 2000) {
    return; /* on its way */
  }

  if (up) {
    ctui_wm_hub_broadcast(super->hub, "widgetpopup",
                          "{\"widget_popup_close\":true}");
  }

  /* a second click closes it -- whichever of the click and the popup's
   * focus-out reaches us first */
  if ((up && same) || (strcmp(super->wpop.closed_key, key) == 0 &&
                       now - super->wpop.closed_at < 500)) {
    super->wpop.key[0] = '\0';
    return;
  }

  const CHILD *host = ctui_wm_super_find_child(super, screen, zone);
  const CTUI_JSON *content =
      host && !named ? ctui_wm_content_nth(host->cfg->content, index) : NULL;

  if (!host || (!content && !named)) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - widget popup: no %s\n", key);
    return;
  }

  const char *widget =
      named ? named : ctui_json_str(ctui_json_get(content, "widget"), "");
  int cols = 44;
  int lines = 10;

  for (size_t i = 0; i < sizeof WPOP_SIZES / sizeof *WPOP_SIZES; i++) {
    if (strcmp(widget, WPOP_SIZES[i].widget) == 0) {
      cols = WPOP_SIZES[i].cols;
      lines = WPOP_SIZES[i].lines;
    }
  }

  const CTUI_JSON *pop = ctui_json_get(content, "popup");
  cols = ctui_json_int(ctui_json_get(pop, "columns"), cols);
  lines = ctui_json_int(ctui_json_get(pop, "lines"), lines);
  cols = (cols > 10 ? cols : 10) + super->cfg->popups.cols;
  lines = (lines > 2 ? lines : 2) + super->cfg->popups.rows;

  /* the zone's cell size in logical px (kitty reports device px), as for
   * the tray menu; a zone in the lower half gets the popup above it */
  int zcols = ctui_json_int(ctui_json_get(msg, "cols"), 0);
  int zrows = ctui_json_int(ctui_json_get(msg, "rows"), 0);
  int xpixel = ctui_json_int(ctui_json_get(msg, "xpixel"), 0);
  int ypixel = ctui_json_int(ctui_json_get(msg, "ypixel"), 0);
  int col = ctui_json_int(ctui_json_get(msg, "col"), 0);

  zcols = zcols > 0 ? zcols : 1;
  zrows = zrows > 0 ? zrows : 1;
  int cell_w = xpixel > 0 ? (int)ceil(xpixel / host->out_scale / zcols)
                          : host->rect.w / zcols;
  int cell_h = ypixel > 0 ? (int)ceil(ypixel / host->out_scale / zrows)
                          : host->rect.h / zrows;

  cell_w = cell_w > 0 ? cell_w : 8;
  cell_h = cell_h > 0 ? cell_h : 16;
  int max_lines = host->out_h / cell_h - 2;
  lines = lines < max_lines ? lines : (max_lines > 2 ? max_lines : 2);
  int x = host->rect.x + col * cell_w;

  if (x + cols * cell_w > host->out_w) {
    x = host->out_w - cols * cell_w;
  }

  /* under the row clicked (a tall column's), else above it; without a
   * row, under the zone -- above it for a zone in the lower half */
  int row = ctui_json_int(ctui_json_get(msg, "row"), -1);
  int y;

  if (row >= 0) {
    int at = host->rect.y + row * cell_h;
    y = at + cell_h + lines * cell_h <= host->out_h ? at + cell_h
                                                    : at - lines * cell_h;
  }

  else {
    int above = host->rect.y + host->rect.h / 2 > host->out_h / 2;
    y = above ? host->rect.y - lines * cell_h : host->rect.y + host->rect.h;
  }

  char output[80];
  char left[32];
  char top[32];
  char ncols[32];
  char nlines[32];

  snprintf(output, sizeof output, "output-name=%s", host->screen);
  snprintf(left, sizeof left, "margin-left=%d", x > 0 ? x : 0);
  snprintf(top, sizeof top, "margin-top=%d", y > 0 ? y : 0);
  snprintf(ncols, sizeof ncols, "columns=%d", cols);
  snprintf(nlines, sizeof nlines, "lines=%d", lines);
  const char *panel[] = {"edge=none",
                         "layer=overlay",
                         "focus-policy=on-demand",
                         output,
                         left,
                         top,
                         ncols,
                         nlines,
                         NULL};
  /* "dialog" without keep_focus, like the keyboard popups: KWin activates
   * it, and a click elsewhere reaches it as a focus-out. Placed by the
   * zone clicked, in a kitty that can hold it */
  const CHILD *in = ctui_wm_super_popup_in(super, host);

  if (!in) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - widget popup: no kitty for %s\n", key);
    return;
  }

  if (overlay_launch(super, in, "widget-popup", key, "dialog", panel, 0)) {
    snprintf(super->wpop.key, sizeof super->wpop.key, "%s", key);
    super->wpop.launched_at = now;
  }
}
