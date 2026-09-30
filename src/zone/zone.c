/* sigaction() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

/* the zone process: one ctui app filling one zone's kitty panel
 * (zone/zone.h) */

#include "zone/zone_internal.h"

#include "widgets/icon.h"

#include "base/kittyctl.h"

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* --- the zone app --- */

/* the root always fills the whole panel; whatever layout it came with
 * (a split's ctui_split_layout) runs after, against that geometry */
static void (*g_root_inner_layout)(CTUI_WIDGET *, CTUI_COMPOSITOR *);

static void root_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
  if (g_root_inner_layout) {
    g_root_inner_layout(self, comp);
  }
}

/* ESC is an ordinary key in a zone (quit_on_esc = 0); ctrl+c still ends a
 * standalone dev run -- under the supervisor that's just a restart */
static int handle_ctrl_c(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 0x03) {
    ctui_app_quit();
  }
  return 0;
}

/* SIGUSR2 (the supervisor, after it re-exec'd into a new build): quit, so
 * main() can re-exec us in place. Only zones listen (g_reexec.on): popups
 * are short-lived. The handler just wakes the loop through a pipe */
static struct {
  int on, wanted;
  int pipe[2];
} g_reexec = {.pipe = {-1, -1}};

static void on_sigusr2(int sig) {
  (void)sig;
  if (g_reexec.pipe[1] >= 0) {
    (void)!write(g_reexec.pipe[1], "", 1);
  }
}

static int handle_reexec(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  char buf[16];
  while (read(g_reexec.pipe[0], buf, sizeof buf) > 0) {
  }
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - %s/%s: re-exec asked for @ tick %d\n",
            ctui_wm_zone_here.screen, ctui_wm_zone_here.zone,
            ctui_tick_advance());
  g_reexec.wanted = 1;
  ctui_app_quit();
  return 1;
}

static void reexec_listen(CTUI_WIDGET *root) {
  if (pipe(g_reexec.pipe) != 0) {
    return;
  }
  for (int i = 0; i < 2; i++) {
    fcntl(g_reexec.pipe[i], F_SETFD, FD_CLOEXEC);
    fcntl(g_reexec.pipe[i], F_SETFL, O_NONBLOCK);
  }
  struct sigaction sa = {.sa_handler = on_sigusr2};
  sigemptyset(&sa.sa_mask);
  sigaction(SIGUSR2, &sa, NULL);
  ctui_io_watch(g_reexec.pipe[0], CTUI_IO_READ, root, handle_reexec);
}

int ctui_wm_zone_reexec_wanted(void) { return g_reexec.wanted; }

/* SIGTERM / SIGHUP (the supervisor stopping or restarting the zone, its
 * kitty window closed): quit through the loop instead of dying in place,
 * so ctui_shutdown() removes what we left outside the process -- a kitty
 * image's buffers in /dev/shm (viz) stayed behind at every restart */
static int g_stop_pipe[2] = {-1, -1};

static void on_stop(int sig) {
  (void)sig;
  if (g_stop_pipe[1] >= 0) {
    (void)!write(g_stop_pipe[1], "", 1);
  }
}

static int handle_stop(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  char buf[16];
  while (read(g_stop_pipe[0], buf, sizeof buf) > 0) {
  }
  ctui_app_quit();
  return 1;
}

static void stop_listen(CTUI_WIDGET *root) {
  if (pipe(g_stop_pipe) != 0) {
    return;
  }
  for (int i = 0; i < 2; i++) {
    fcntl(g_stop_pipe[i], F_SETFD, FD_CLOEXEC);
    fcntl(g_stop_pipe[i], F_SETFL, O_NONBLOCK);
  }
  struct sigaction sa = {.sa_handler = on_stop};
  sigemptyset(&sa.sa_mask);
  sigaction(SIGTERM, &sa, NULL);
  sigaction(SIGHUP, &sa, NULL);
  ctui_io_watch(g_stop_pipe[0], CTUI_IO_READ, root, handle_stop);
}

/* runs root as the whole app until quit/EOF */
int ctui_wm_zone_run_root(CTUI_WIDGET *root) {
  g_root_inner_layout = root->layout;
  root->layout = root_layout;

  int rows, cols;
  ctui_get_termsize(&rows, &cols);
  CTUI_SCREEN *scr = ctui_screen_create(rows, cols);
  CTUI_WIDGET *widgets[] = {root};
  CTUI_APP app;
  if (ctui_app_init(&app, widgets, 1, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-wm: failed to init app\n");
    return 1;
  }
  app.quit_on_esc = 0;
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, root, handle_ctrl_c);
  if (g_reexec.on) {
    reexec_listen(root);
  }
  stop_listen(root);
  ctui_wm_widget_setups_run();

  ctui_app_run(&app, scr, 0);

  ctui_app_free(&app);
  ctui_screen_free(scr);
  ctui_shutdown();
  return 0;
}

int ctui_wm_zone_run(const CTUI_WM_CONFIG *cfg, const char *screen,
                     const char *zone, int verbosity) {
  const CTUI_WM_ZONE *z = ctui_wm_config_find(cfg, screen, zone);
  /* text stays truecolor; kitty graphics only for a plugin widget's
   * pixels (the icons are placeholders, fine in either) */
  CTUI_GFX_MODE mode = z && !z->backdrop && ctui_wm_zone_uses_plugin(z->content)
                           ? CTUI_GFX_KITTY
                           : CTUI_GFX_TRUECOLOR;
  if (ctui_init(verbosity, &mode) != 0) {
    fprintf(stderr, "ctui-wm: failed to init terminal\n");
    return 1;
  }
  ctui_wm_zone_kitty_set(mode == CTUI_GFX_KITTY);
  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting %s/%s @ tick %d\n", screen, zone,
            ctui_tick_advance());
  /* icons are kitty images (widgets/icon.h); the text stays truecolor */
  ctui_wm_icon_enable((ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0);
  CTUI_WM_KITTY kitty;
  if (z && z->padding && ctui_wm_kitty_from_env(&kitty) == 0 &&
      kitty.self_id > 0 &&
      ctui_wm_kitty_set_padding(&kitty, kitty.self_id, z->pad) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:ZONE] - %s/%s: kitty took no padding\n", screen,
              zone);
  }

  static char err[512];
  ctui_wm_zone_begin(cfg, screen, zone);
  CTUI_WIDGET *root = NULL;
  if (!z) {
    snprintf(err, sizeof err, "ctui-wm: no zone \"%s/%s\" in the config",
             screen, zone);
  } else if (z->backdrop) {
    root = ctui_wm_zone_build_backdrop(cfg, screen, z, err, sizeof err);
  } else {
    root = ctui_wm_build(z->content, err, sizeof err);
  }
  if (!root) {
    ctui_logf(E_ERR, "[CTUI_WM:ZONE] - %s/%s: %s\n", screen, zone, err);
    ctui_wm_widget_setups_drop();
    root = ctui_wm_zone_make_text(err, CTUI_COLOR_RED, CTUI_COLOR_DEFAULT, 0);
  }
  g_reexec.on = 1;
  return ctui_wm_zone_run_root(root);
}

int ctui_wm_zone_check(const CTUI_WM_CONFIG *cfg, const char *screen,
                       const char *zone, char *err, size_t err_cap) {
  ctui_wm_zone_begin(cfg, screen, zone);
  const CTUI_WM_ZONE *z = ctui_wm_config_find(cfg, screen, zone);
  if (!z) {
    snprintf(err, err_cap, "no zone \"%s/%s\" in the config", screen, zone);
    return -1;
  }
  /* a backdrop asks kitty and the outputs while building: skipped */
  CTUI_WIDGET *root =
      z->backdrop ? NULL : ctui_wm_build(z->content, err, err_cap);
  ctui_wm_widget_setups_drop(); /* nothing runs: the tree is only looked at */
  return z->backdrop || root ? 0 : -1;
}
