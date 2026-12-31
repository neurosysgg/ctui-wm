/* sigaction() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

/* the zone process: one ctui app filling one zone's kitty panel
 * (zone/zone.h) */

#include "zone/zone_internal.h"

#include "look/drawn.h"
#include "look/icon.h"
#include "look/png.h"
#include "look/remote.h"

#include "base/kittyctl.h"
#include "base/winsize.h"
#include "link/link.h"

#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* --- the zone app --- */

/* the root always fills the whole panel; whatever layout it came with
 * (a split's ctui_split_layout: ctui_wm_zone_here.root_layout) runs after,
 * against that geometry */
static void root_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;

  if (ctui_wm_zone_here.root_layout) {
    ctui_wm_zone_here.root_layout(self, comp);
  }
}

/* ESC is an ordinary key in a zone (quit_on_esc = 0); ctrl+c still ends a
 * standalone dev run -- under the supervisor that's just a restart */
static int handle_ctrl_c(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)self;
  CTUI_KEYPRESS_EVENT_DATA *keypress = event->event_data;

  if (keypress->type == CTUI_KEY_CHAR && keypress->ch == 0x03) {
    ctui_app_quit();
  }

  return 0;
}

/* SIGUSR2 (the supervisor, after it re-exec'd into a new build): quit, so
 * main() can re-exec us in place. Only zones listen (g_reexec.on): popups
 * are short-lived. The handler just wakes the loop through a pipe (a
 * global: a signal handler has nothing else to find it by) */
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

static int handle_reexec(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)self;
  (void)event;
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

  struct sigaction action = {.sa_handler = on_sigusr2};
  sigemptyset(&action.sa_mask);
  sigaction(SIGUSR2, &action, NULL);
  ctui_io_watch(g_reexec.pipe[0], CTUI_IO_READ, root, handle_reexec);
}

int ctui_wm_zone_reexec_wanted(void) { return g_reexec.wanted; }

/* SIGTERM / SIGHUP (the supervisor stopping or restarting the zone, its
 * kitty window closed): quit through the loop instead of dying in place,
 * so ctui_shutdown() removes what we left outside the process -- a kitty
 * image's buffers in /dev/shm (viz) stayed behind at every restart. The
 * pipe a global: the handler's */
static int g_stop_pipe[2] = {-1, -1};

static void on_stop(int sig) {
  (void)sig;
  if (g_stop_pipe[1] >= 0) {
    (void)!write(g_stop_pipe[1], "", 1);
  }
}

static int handle_stop(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)self;
  (void)event;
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

  struct sigaction action = {.sa_handler = on_stop};
  sigemptyset(&action.sa_mask);
  sigaction(SIGTERM, &action, NULL);
  sigaction(SIGHUP, &action, NULL);
  ctui_io_watch(g_stop_pipe[0], CTUI_IO_READ, root, handle_stop);
}

/* --- the face: a zone as a bar in the look (config.h's "face") --- */

void ctui_wm_zone_set_box(int w, int h, double scale) {
  ctui_wm_zone_here.box.w = w;
  ctui_wm_zone_here.box.h = h;
  ctui_wm_zone_here.box.scale = scale;
}

int ctui_wm_zone_parse_box(const char *text) {
  int w;
  int h;
  double scale;
  char end;

  if (sscanf(text, "%dx%d@%lf%c", &w, &h, &scale, &end) != 3 || w < 1 ||
      h < 1 || w > 65535 || h > 65535 || !(scale > 0 && scale <= 16)) {
    return -1;
  }

  ctui_wm_zone_set_box(w, h, scale);
  return 0;
}

int ctui_wm_zone_parse_window(const char *text) {
  int w;
  int h;
  double scale;
  char end;

  if (sscanf(text, "%dx%d@%lf%c", &w, &h, &scale, &end) != 3 || w < 0 ||
      h < 0 || w > 65535 || h > 65535 || !(scale > 0 && scale <= 16)) {
    return -1;
  }

  ctui_wm_zone_here.window.w = w;
  ctui_wm_zone_here.window.h = h;
  ctui_wm_zone_here.window.scale = scale;

  return 0;
}

int ctui_wm_zone_window(int *w, int *h, double *scale) {
  if (ctui_wm_zone_here.window.scale <= 0) {
    return -1;
  }

  *w = ctui_wm_zone_here.window.w;
  *h = ctui_wm_zone_here.window.h;
  *scale = ctui_wm_zone_here.window.scale;

  return 0;
}

/* without the box: the bar under every cell (a control under text, at
 * the bottom of their z-order: a task button sits on it), then the
 * widgets */
static void face_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_drawn_under_begin(&ctui_wm_zone_here.face.under);
  CTUI_LOOK_CONTROL bar = {.kind = CTUI_LOOK_CTL_BAR,
                           .sides = (uint8_t)ctui_wm_zone_here.face.sides};

  ctui_drawn_under_z(&ctui_wm_zone_here.face.under, self, 0, 0, &bar, self->w,
                     self->h, CTUI_DRAWN_UNDER_Z - 1);
  ctui_drawn_under_end(&ctui_wm_zone_here.face.under);
  ctui_wm_zone_here.face.render(self, comp);
}

/* the sides of a bar along edge facing the screen (1 << top, right,
 * bottom, left); a free zone's none */
static int face_sides(CTUI_WM_EDGE edge) {
  switch (edge) {
  case CTUI_WM_EDGE_TOP:
    return 4;
  case CTUI_WM_EDGE_BOTTOM:
    return 1;
  case CTUI_WM_EDGE_LEFT:
    return 2;
  case CTUI_WM_EDGE_RIGHT:
    return 8;
  default:
    return 0;
  }
}

/* the image a link's host shows the bar as */
#define FACE_LINK_ID 0x6F0000u

/* with the box, over a link: the bar as kitty's background image would
 * be -- under every placement (z INT_MIN: the drawn wells and fields are
 * at CTUI_DRAWN_UNDER_Z and below) and the cells on the default
 * background, over the whole
 * surface, padding included: placed from the cells' origin back by the
 * inset as the host scales it (ctui's vk.c, ctui_vk_set_pad()), the strip
 * stretched along the bar by the host */
static int face_background_link(const CTUI_LOOK *look, int sides) {
  int s120 = (int)lround(ctui_wm_zone_here.box.scale * 120.0);
  s120 = s120 > 0 ? s120 : 120;
  int top = (ctui_wm_zone_here.face.pad[0] * s120 + 60) / 120;
  int left = (ctui_wm_zone_here.face.pad[3] * s120 + 60) / 120;
  int shown_w = (int)lround(ctui_wm_zone_here.box.w * (double)s120 / 120.0);
  int shown_h = (int)lround(ctui_wm_zone_here.box.h * (double)s120 / 120.0);
  int across = sides & (2 | 8); /* a left / right bar: a row of px */
  int w = across ? shown_w : 1;
  int h = across ? 1 : shown_h;

  if (shown_w <= 0 || shown_h <= 0) {
    return -1;
  }

  CTUI_LOOK_CONTROL bar = {.kind = CTUI_LOOK_CTL_BAR, .sides = (uint8_t)sides};
  unsigned char *rgba = malloc((size_t)w * (size_t)h * 4);

  if (!rgba) {
    return -1;
  }

  ctui_look_control_paint(&bar, look, rgba, w, h);
  int rc = ctui_gfx_display_px(1, 1, 1, 1, -left, -top, shown_w, shown_h, rgba,
                               w, h, FACE_LINK_ID, INT_MIN);

  free(rgba);
  return rc;
}

/* with the box: the bar as the background image of our kitty window,
 * which covers its padding and what the cells leave over too -- a strip
 * across the bar (1 px wide for a top / bottom one, as tall as the
 * window in device px), which kitty's "tiled" layout repeats along it
 * ("clamped" shows it once, the rest bare).
 * 0, or -1 (the cells' bar instead) */
static int face_background(const CTUI_LOOK *look, int sides) {
  if (ctui_wm_zone_here.box.w && ctui_wm_zone_here.link.link) {
    return face_background_link(look, sides);
  }

  CTUI_WM_KITTY kitty;
  if (!ctui_wm_zone_here.box.w || ctui_wm_kitty_from_env(&kitty) != 0 ||
      kitty.self_id <= 0) {
    return -1;
  }

  int across = sides & (2 | 8); /* a left / right bar: a row of px */
  /* kitty makes an edge panel 1 px more than asked (glfw/wl_window.c,
   * calculate_layer_size(): `1. + spacing`) */
  int w = across ? (int)lround((ctui_wm_zone_here.box.w + 1) *
                               ctui_wm_zone_here.box.scale)
                 : 1;
  int h = across ? 1
                 : (int)lround((ctui_wm_zone_here.box.h + 1) *
                               ctui_wm_zone_here.box.scale);
  CTUI_LOOK_CONTROL bar = {.kind = CTUI_LOOK_CTL_BAR, .sides = (uint8_t)sides};
  char path[4096];
  ctui_drawn_path(&bar, look, w, h, path, sizeof path);
  unsigned char *rgba = malloc((size_t)w * (size_t)h * 4);

  ctui_look_control_paint(&bar, look, rgba, w, h);
  mkdir(ctui_drawn_dir(), 0700);
  int rc = ctui_look_png_write(path, rgba, w, h);
  free(rgba);
  FILE *file = rc == 0 ? fopen(path, "rb") : NULL;
  unsigned char *png = NULL;
  long len = -1;

  if (file && fseek(file, 0, SEEK_END) == 0 && (len = ftell(file)) > 0 &&
      fseek(file, 0, SEEK_SET) == 0 && (png = malloc((size_t)len)) &&
      fread(png, 1, (size_t)len, file) == (size_t)len) {
    rc = ctui_wm_kitty_set_background(&kitty, kitty.self_id, png, (size_t)len,
                                      "tiled");
  }

  else {
    rc = -1;
  }

  if (file) {
    fclose(file);
  }

  free(png);
  return rc;
}

/* z in the look's face: the colours of its kitty window (OSC 10 / 11:
 * the padding and every cell on the default take them) -- the backdrop's
 * fill; the look, or NULL without one (or kitty's images) */
static const CTUI_LOOK *face_colours(const CTUI_WM_ZONE *z) {
  return z && z->face ? ctui_wm_zone_look_colours(CTUI_LOOK_FACE) : NULL;
}

const CTUI_LOOK *ctui_wm_zone_look_colours(int role) {
  const CTUI_LOOK *look = ctui_drawn_look();
  CTUI_LINK *link = ctui_wm_zone_here.link.link;

  if (!look || !ctui_drawn_on() || (!link && !isatty(STDOUT_FILENO)) ||
      role < 0 || role >= CTUI_LOOK_ROLES) {
    return NULL;
  }

  const unsigned char *bg = look->color[role];
  const unsigned char *fg = look->color[CTUI_LOOK_TEXT];

  if (link) {
    ctui_link_set_default(link,
                          (uint32_t)fg[0] << 16 | (uint32_t)fg[1] << 8 | fg[2],
                          (uint32_t)bg[0] << 16 | (uint32_t)bg[1] << 8 | bg[2]);
    return look;
  }

  char osc[96];
  int written = snprintf(osc, sizeof osc,
                         "\x1b]11;rgb:%02x/%02x/%02x\x1b\\"
                         "\x1b]10;rgb:%02x/%02x/%02x\x1b\\",
                         bg[0], bg[1], bg[2], fg[0], fg[1], fg[2]);

  if (written > 0 && (size_t)written < sizeof osc) {
    (void)!write(STDOUT_FILENO, osc, (size_t)written);
  }

  return look;
}

/* z as a bar of the look's face: its colours, the bar its background
 * (or, without the box, drawn under root's cells) */
static void face_set(const CTUI_WM_ZONE *z, CTUI_WIDGET *root) {
  const CTUI_LOOK *look = face_colours(z);
  if (!look) {
    return;
  }

  ctui_wm_zone_here.face.sides = face_sides(z->edge);
  for (int i = 0; i < 4; i++) {
    /* as the supervisor tells the host (pt at 96 dpi) */
    ctui_wm_zone_here.face.pad[i] =
        z->padding ? (int)lround(z->pad[i] * 96.0 / 72.0) : 0;
  }

  if (face_background(look, ctui_wm_zone_here.face.sides) == 0) {
    ctui_wm_zone_here.face.background = 1;
    return;
  }

  ctui_wm_zone_here.face.render = root->render;
  root->render = face_render;
}

/* the box the supervisor wrote when it moved this zone in place (a resize
 * too), over the argv's, which a move leaves as it was. 1 if it changed */
static int box_reread(void) {
  if (!ctui_wm_zone_here.screen || !ctui_wm_zone_here.zone) {
    return 0;
  }

  char *text = ctui_wm_config_read(
      ctui_wm_zone_box_path(ctui_wm_zone_here.screen, ctui_wm_zone_here.zone));
  if (!text) {
    return 0;
  }

  int w = ctui_wm_zone_here.box.w;
  int h = ctui_wm_zone_here.box.h;
  double scale = ctui_wm_zone_here.box.scale;
  text[strcspn(text, "\n")] = '\0';
  int ok = ctui_wm_zone_parse_box(text) == 0;

  free(text);
  return ok && (w != ctui_wm_zone_here.box.w || h != ctui_wm_zone_here.box.h ||
                fabs(scale - ctui_wm_zone_here.box.scale) > 1e-9);
}

/* a resize (kitty's, or the supervisor's SIGWINCH after a move that kept
 * the cell grid): a new box gets the bar's image redrawn to it */
static int handle_resize(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)self;
  (void)event;

  if (box_reread() && ctui_wm_zone_here.face.background) {
    int rc = face_background(ctui_drawn_look(), ctui_wm_zone_here.face.sides);
    ctui_logf(rc == 0 ? E_INF : E_WRN,
              "[CTUI_WM:ZONE] - box now %dx%d@%g: the bar %s @ tick %d\n",
              ctui_wm_zone_here.box.w, ctui_wm_zone_here.box.h,
              ctui_wm_zone_here.box.scale, rc == 0 ? "redrawn" : "not redrawn",
              ctui_tick_advance());
  }

  return 0;
}

/* a new grid from the host: what the widgets' clicks tell the supervisor */
static int handle_link_resize(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)self;
  const CTUI_RESIZE_EVENT_DATA *data = event->event_data;

  if (data) {
    ctui_wm_winsize_set(data->rows, data->cols);
  }

  return 0;
}

/* runs root as the whole app until quit/EOF */
int ctui_wm_zone_run_root(CTUI_WIDGET *root) {
  ctui_wm_zone_here.root_layout = root->layout;
  root->layout = root_layout;

  int rows;
  int cols;
  CTUI_LINK *link = ctui_wm_zone_here.link.link;

  if (link) {
    rows = ctui_wm_zone_here.link.rows;
    cols = ctui_wm_zone_here.link.cols;
  }

  else {
    ctui_get_termsize(&rows, &cols);
  }

  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET *widgets[] = {root};
  CTUI_APP app;

  if (ctui_app_init(&app, widgets, 1, rows, cols) != 0) {
    ctui_screen_free(screen);
    ctui_shutdown();
    fprintf(stderr, "ctui-wm: failed to init app\n");

    return 1;
  }

  app.quit_on_esc = 0;
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, root, handle_ctrl_c);

  if (g_reexec.on) {
    reexec_listen(root);
    ctui_event_register("terminal", CTUI_RESIZE_EVENT, root, handle_resize);
  }

  if (link) {
    ctui_wm_winsize_set(rows, cols);
    ctui_event_register("terminal", CTUI_RESIZE_EVENT, root,
                        handle_link_resize);
  }

  stop_listen(root);
  ctui_wm_widget_setups_run();

  if (link) {
    ctui_link_attach(link, screen);
  }

  ctui_app_run(&app, screen, 0);

  ctui_app_free(&app);
  if (link) {
    ctui_link_close(link);
    ctui_wm_zone_here.link.link = NULL;
  }

  ctui_screen_free(screen);
  ctui_shutdown();

  if (ctui_gfx_remote()) {
    /* a shell's terminal comes back after us, not a window of our own: its
     * colours again (ctui_wm_zone_look_colours()) */
    (void)!write(STDOUT_FILENO, "\x1b]110\x1b\\\x1b]111\x1b\\", 14);
  }

  return 0;
}

void ctui_wm_zone_set_link(int fd) { ctui_wm_zone_here.link.fd = fd; }

/* the link's end on the zone's fd: its first grid, images through it.
 * 0, or -1 (logged) */
int ctui_wm_zone_link_open(const char *screen, const char *zone,
                           int verbosity) {
  ctui_log_init(verbosity);
  char err[256];
  int fd = ctui_wm_zone_here.link.fd;

  /* CTUI_GFX_KITTY alone, as in a kitty: a widget's gfx renderer runs only
   * when the tier is exactly its mode (ctui's widget.c), the text stays
   * truecolor either way */
  ctui_wm_zone_here.link.link =
      ctui_link_open(fd, CTUI_GFX_KITTY, &ctui_wm_zone_here.link.rows,
                     &ctui_wm_zone_here.link.cols, err, sizeof err);
  if (!ctui_wm_zone_here.link.link) {
    ctui_logf(E_ERR, "[CTUI_WM:ZONE] - %s/%s: no link on fd %d: %s\n", screen,
              zone, fd, err);
    ctui_log_shutdown();
    return -1;
  }

  ctui_logf(E_INF, "[CTUI_WM:ZONE] - %s/%s through the link: %dx%d @ tick %d\n",
            screen, zone, ctui_wm_zone_here.link.cols,
            ctui_wm_zone_here.link.rows, ctui_tick_advance());
  return 0;
}

int ctui_wm_zone_run(const CTUI_WM_CONFIG *config, const char *screen,
                     const char *zone, int verbosity) {
  const CTUI_WM_ZONE *z = ctui_wm_config_find(config, screen, zone);
  int linked = ctui_wm_zone_here.link.fd >= 0;

  if (linked) {
    /* the host paints images as kitty does: placeholders and pixels */
    if (ctui_wm_zone_link_open(screen, zone, verbosity) != 0) {
      return 1;
    }

    ctui_wm_zone_kitty_set(1);
    ctui_icon_enable(1);
  }

  else {
    /* text stays truecolor; kitty graphics only for a plugin widget's
     * pixels (the icons are placeholders, fine in either) */
    CTUI_GFX_MODE mode =
        z && !z->backdrop && ctui_wm_zone_uses_plugin(z->content)
            ? CTUI_GFX_KITTY
            : CTUI_GFX_TRUECOLOR;
    /* over ssh: a terminal that draws our controls itself (its look is
     * then ours, ctui_wm_zone_set_look()) */
    CTUI_LOOK remote;
    ctui_look_remote_ask(&remote);

    if (ctui_init(verbosity, &mode) != 0) {
      fprintf(stderr, "ctui-wm: failed to init terminal\n");
      return 1;
    }

    ctui_wm_zone_kitty_set(mode == CTUI_GFX_KITTY);
    /* icons are kitty images (widgets/icon.h); the text stays truecolor */
    ctui_icon_enable((ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0);
  }

  ctui_logf(E_INF, "[CTUI_WM:ZONE] - starting %s/%s @ tick %d\n", screen, zone,
            ctui_tick_advance());
  CTUI_WM_KITTY kitty;

  if (!linked && z && z->padding && ctui_wm_kitty_from_env(&kitty) == 0 &&
      kitty.self_id > 0 &&
      ctui_wm_kitty_set_padding(&kitty, kitty.self_id, z->pad) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:ZONE] - %s/%s: kitty took no padding\n", screen,
              zone);
  }

  char err[512]; /* shown by the root while it runs, below */
  ctui_wm_zone_begin(config, screen, zone);
  CTUI_WIDGET *root = NULL;

  if (!z) {
    snprintf(err, sizeof err, "ctui-wm: no zone \"%s/%s\" in the config",
             screen, zone);
  }

  else if (z->backdrop) {
    root = ctui_wm_zone_build_backdrop(config, screen, z, err, sizeof err);
  }

  else {
    root = ctui_wm_build(z->content, err, sizeof err);
  }

  if (!root) {
    ctui_logf(E_ERR, "[CTUI_WM:ZONE] - %s/%s: %s\n", screen, zone, err);
    ctui_wm_widget_setups_drop();
    root = ctui_wm_zone_make_text(err, CTUI_COLOR_RED, CTUI_COLOR_DEFAULT, 0);
  }

  box_reread();
  if (z && !z->backdrop) {
    face_set(z, root);
  }

  else if (z) {
    face_colours(z);
  }

  /* a linked zone can't carry its link across an exec: SIGUSR2 ends it,
   * and the supervisor starts it again on the new build */
  g_reexec.on = !linked;
  return ctui_wm_zone_run_root(root);
}

int ctui_wm_zone_check(const CTUI_WM_CONFIG *config, const char *screen,
                       const char *zone, char *err, size_t err_cap) {
  ctui_wm_zone_begin(config, screen, zone);
  const CTUI_WM_ZONE *z = ctui_wm_config_find(config, screen, zone);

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
