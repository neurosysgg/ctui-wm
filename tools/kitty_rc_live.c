/* Every remote-control command ctui-wm sends, against a real kitty: run by
 * tools/check_kitty_rc.py (a kitten panel with remote control in a
 * headless sway, a proxy recording what goes over the socket). Each line
 * of output is "ok NAME" or "FAIL NAME"; kitty's own error for a failure
 * is in ctui.log. The calls are the client's own (src/base/kittyctl.c)
 * or, where ctui-wm builds the payload elsewhere (mux.c, super_reload.c,
 * the shot plugin), the same fields through ctui_wm_kitty_send().
 *
 *   tools/kitty_rc_live SOCKET */
#define _POSIX_C_SOURCE 200809L

#include "base/kittyctl.h"

#include "ctui.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int g_fail;

static void result(const char *name, int ok) {
  printf("%s %s\n", ok ? "ok" : "FAIL", name);
  fflush(stdout);
  g_fail |= !ok;
}

/* an array's i-th item, NULL past its end */
static CTUI_JSON *at(const CTUI_JSON *value, int i) {
  return value && value->type == CTUI_JSON_ARRAY && i < value->count
             ? &value->items[i]
             : NULL;
}

static int send0(const CTUI_WM_KITTY *kitty, const char *cmd,
                 const CTUI_WM_KITTY_FIELD *field, int count) {
  CTUI_JSON *data = NULL;
  int rc = ctui_wm_kitty_send(kitty, cmd, field, count, &data);

  ctui_json_free(data);
  return rc;
}

int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: kitty_rc_live SOCKET\n");
    return 2;
  }

  ctui_log_init(E_ALL);
  CTUI_WM_KITTY kitty = {0};
  snprintf(kitty.path, sizeof kitty.path, "%s", argv[1]);

  CTUI_JSON *listing = ctui_wm_kitty_ls(&kitty);
  result("ls", listing != NULL);
  /* the panel's own window and tab */
  CTUI_JSON *tab0 = at(ctui_json_get(at(listing, 0), "tabs"), 0);
  int tab_id = (int)ctui_json_int(ctui_json_get(tab0, "id"), 0);
  int win0 = (int)ctui_json_int(
      ctui_json_get(at(ctui_json_get(tab0, "windows"), 0), "id"), 0);
  ctui_json_free(listing);

  CTUI_JSON *colors = NULL;
  result("get-colors",
         ctui_wm_kitty_send(&kitty, "get-colors", NULL, 0, &colors) == 0 &&
             colors != NULL);
  ctui_json_free(colors);

  const char *sleep_args[] = {"sleep", "60", NULL};
  const char *env[] = {"CTUI_RC=$HOME", NULL};
  CTUI_WM_LAUNCH win = {.type = "window",
                        .location = "vsplit",
                        .bias = 0.4,
                        .next_to = win0,
                        .tab = tab_id,
                        .keep_focus = 1,
                        .cwd = "/tmp",
                        .var = "ctui_rc=1",
                        .env = env,
                        .args = sleep_args};
  int win_made = ctui_wm_kitty_launch(&kitty, &win);
  result("launch window", win_made > 0);
  CTUI_WM_LAUNCH tab = {.type = "tab", .args = sleep_args};
  int tab_made = ctui_wm_kitty_launch(&kitty, &tab);
  result("launch tab", tab_made > 0);
  const char *panel[] = {"edge=none", "lines=2", "columns=10", NULL};
  CTUI_WM_LAUNCH os_panel = {.type = "os-panel",
                             .os_panel = panel,
                             .os_window_class = "ctui-rc-test",
                             .args = sleep_args};
  int panel_made = ctui_wm_kitty_launch(&kitty, &os_panel);

  result("launch os-panel", panel_made > 0);

  result("set-user-vars",
         ctui_wm_kitty_set_var(&kitty, win_made, "ctui_rc=2") == 0);
  result("action", ctui_wm_kitty_action(&kitty, win_made, "scroll_end") == 0);
  result("resize-window",
         ctui_wm_kitty_resize(&kitty, win_made, "horizontal", 1) == 0);
  const double pad[4] = {1, 2, 3, 4};
  result("set-spacing", ctui_wm_kitty_set_padding(&kitty, win_made, pad) == 0);

  char match[32];
  snprintf(match, sizeof match, "id:%d", win_made);
  CTUI_WM_KITTY_FIELD title[] = {CTUI_WM_KF_STR("match", match),
                                 CTUI_WM_KF_BOOL("temporary", 0),
                                 CTUI_WM_KF_STR("title", "ctui rc")};
  result("set-window-title", send0(&kitty, "set-window-title", title, 3) == 0);
  CTUI_WM_KITTY_FIELD opacity[] = {CTUI_WM_KF_FLOAT("opacity", 0.5),
                                   CTUI_WM_KF_STR("match_window", match)};
  result("set-background-opacity",
         send0(&kitty, "set-background-opacity", opacity, 2) == 0);
  /* the backdrop's picture: a 1x1 PNG in the accent, streamed to the
   * panel's OS window */
  static const unsigned char png[] =
      "\x89PNG\r\n\x1a\n\x00\x00\x00\x0dIHDR\x00\x00\x00\x01\x00\x00\x00\x01"
      "\x08\x06\x00\x00\x00\x1f\x15\xc4\x89\x00\x00\x00\x0dIDAT\x78\x9c\x63"
      "\x68\x88\x38\xf1\x1f\x00\x05\x9c\x02\xa0\x5c\xc8\x81\x43\x00\x00\x00"
      "\x00IEND\xae\x42\x60\x82";
  result("set-background-image",
         ctui_wm_kitty_set_background(&kitty, win0, png, sizeof png - 1,
                                      "tiled") == 0);
  CTUI_WM_KITTY_FIELD detach[] = {CTUI_WM_KF_STR("match", match),
                                  CTUI_WM_KF_STR("target_tab", "new"),
                                  CTUI_WM_KF_BOOL("stay_in_tab", 1)};

  result("detach-window", send0(&kitty, "detach-window", detach, 3) == 0);

  result("focus-window",
         ctui_wm_kitty_match(&kitty, "focus-window", "id", win_made, 1) == 0);
  result("focus-tab", ctui_wm_kitty_match(&kitty, "focus-tab", "window_id",
                                          tab_made, 1) == 0);

  const char *lines3[] = {"lines=3", NULL};
  result("resize-os-window (a panel)",
         ctui_wm_kitty_panel_set(&kitty, panel_made, lines3) == 0);
  const char *lines2[] = {"lines=2", NULL};
  CTUI_WM_KITTY_FIELD all[] = {
      CTUI_WM_KF_STR("action", "os-panel"), CTUI_WM_KF_LIST("os_panel", lines2),
      CTUI_WM_KF_BOOL("incremental", 1), CTUI_WM_KF_BOOL("all", 1)};
  result("resize-os-window (all)",
         send0(&kitty, "resize-os-window", all, 4) == 0);

  /* a sleep takes SIGWINCH as nothing (move_zone's nudge) */
  const char *winch[] = {"SIGWINCH", NULL};
  CTUI_WM_KITTY_FIELD sig[] = {CTUI_WM_KF_LIST("signals", winch),
                               CTUI_WM_KF_STR("match", match)};

  result("signal-child", send0(&kitty, "signal-child", sig, 2) == 0);

  result("close-window",
         ctui_wm_kitty_match(&kitty, "close-window", "id", panel_made, 1) == 0);
  result("close-tab", ctui_wm_kitty_match(&kitty, "close-tab", "window_id",
                                          tab_made, 1) == 0);
  ctui_log_shutdown();

  return g_fail;
}
