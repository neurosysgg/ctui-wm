#define _GNU_SOURCE /* realpath() */

#include "app/appshell.h"

#include "base/config.h"
#include "base/hub.h"
#include "base/kittyctl.h"
#include "base/spawn.h"
#include "look/lookconf.h"
#include "widgets/drawn.h"
#include "widgets/icon.h"
#include "xdg/mime.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* mkdir -p for dir (a scratch copy is cut at each '/') */
static void make_dirs(const char *dir) {
  char p[PATH_MAX];
  snprintf(p, sizeof p, "%s", dir);
  for (char *s = p + 1; *s; s++) {
    if (*s == '/') {
      *s = '\0';
      mkdir(p, 0700);
      *s = '/';
    }
  }
  mkdir(p, 0700);
}

static void log_path(CTUI_WM_APPSHELL *sh) {
  const char *st = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
  char dir[PATH_MAX / 2];
  if (st && *st) {
    snprintf(dir, sizeof dir, "%s/ctui-wm/apps", st);
  } else {
    snprintf(dir, sizeof dir, "%s/.local/state/ctui-wm/apps",
             home && *home ? home : "/tmp");
  }
  make_dirs(dir);
  snprintf(sh->log, sizeof sh->log, "%s/%s.log", dir, sh->name);
}

/* a view's scrollbar down c->rows cells of col: the first row shown
 * snapped to a quarter of a cell, so scrolling through a long text paints
 * rows * 4 images at most, not one per pixel */
static int draw_scrollbar(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                          int col, const CTUI_CONTROL *c, unsigned char bg) {
  int rows = c->rows > 0 ? c->rows : 1, room = c->max - c->span;
  long long steps = rows * 4LL, first = c->value;
  if (room > steps) {
    first = (first * steps + room / 2) / room * room / steps;
  }
  CTUI_WM_CONTROL d = {.kind = CTUI_WM_CTL_SCROLL,
                       .value = (int)first,
                       .max = c->max,
                       .span = c->span};
  unsigned int id = ctui_wm_drawn_id(&d, ctui_wm_drawn_look(), 1, rows);
  ctui_wm_drawn_put(self, comp, row, col, id, 1, rows, bg);
  return id != 0;
}

/* --- controls under text --- */

/* What the app widgets put under their text (buttons, fields, group
 * boxes, a dialog's frame): one list for the whole frame, set up by the
 * app's render hooks (setup). Every placement is noted with the cells over
 * it once the widget that put it is drawn; one whose cells a later widget
 * draws over (a dialog over a form: the app's cells are all on the
 * terminal's background, so the image would show through) is dropped
 * before the frame goes out. */
typedef struct {
  size_t at;    /* its cells in g_under.snap */
  int recolour; /* its text in the look's (a button's, a field's) */
  int off;
} UNDER_NOTE;

static struct {
  CTUI_WM_DRAWN_UNDER u;
  UNDER_NOTE *note;
  int cap_note, noted;
  CTUI_CELL *snap;
  size_t nsnap, cap_snap;
  int hooked;            /* the app's render hooks are ours */
  unsigned char fg, dim; /* the style's: the look's text, disabled */
} g_under;

/* the cells under the placements put since the last call, as they are */
static void under_note(const CTUI_COMPOSITOR *comp) {
  CTUI_WM_DRAWN_UNDER *u = &g_under.u;
  for (; g_under.noted < u->nnext; g_under.noted++) {
    const CTUI_WM_DRAWN_PUT *p = &u->next[g_under.noted];
    size_t n = (size_t)p->cols * (size_t)p->rows;
    if (g_under.nsnap + n > g_under.cap_snap) {
      size_t cap = (g_under.nsnap + n) * 2;
      CTUI_CELL *g = realloc(g_under.snap, cap * sizeof *g);
      if (!g) {
        return;
      }
      g_under.snap = g;
      g_under.cap_snap = cap;
    }
    UNDER_NOTE *k = &g_under.note[g_under.noted];
    k->at = g_under.nsnap;
    for (int r = 0; r < p->rows; r++) {
      int y = p->row - 1 + r;
      for (int c = 0; c < p->cols; c++) {
        int x = p->col - 1 + c;
        g_under.snap[g_under.nsnap++] = y < comp->rows && x < comp->cols
                                            ? comp->cells[y * comp->cols + x]
                                            : (CTUI_CELL){0};
      }
    }
  }
}

static void under_begin(void *arg) {
  (void)arg;
  ctui_wm_drawn_under_begin(&g_under.u);
  g_under.noted = 0;
  g_under.nsnap = 0;
}

static void under_rendered(CTUI_WIDGET *w, CTUI_COMPOSITOR *comp, void *arg) {
  (void)w, (void)arg;
  under_note(comp);
}

/* p's cells as noted (still the widget's own): 1 */
static int under_kept(const CTUI_COMPOSITOR *comp, const CTUI_WM_DRAWN_PUT *p,
                      const UNDER_NOTE *k) {
  const CTUI_CELL *was = g_under.snap + k->at;
  for (int r = 0; r < p->rows; r++) {
    int y = p->row - 1 + r;
    for (int c = 0; c < p->cols; c++, was++) {
      int x = p->col - 1 + c;
      if (y >= comp->rows || x >= comp->cols ||
          memcmp(was, &comp->cells[y * comp->cols + x], sizeof *was) != 0) {
        return 0;
      }
    }
  }
  return 1;
}

/* the text over a button, a field or a panel in the look's ink: the
 * terminal's own would be on the look's face (a dark terminal's light text
 * on 95's silver). The style's plain and dim text become the look's text
 * (its disabled marks on something off); other colours (an error's) and
 * cells with a background of their own (an entry's cursor) stay. */
static void under_recolour(CTUI_COMPOSITOR *comp, const CTUI_WM_DRAWN_PUT *p,
                           int off) {
  const CTUI_WM_LOOK *l = ctui_wm_drawn_look();
  const unsigned char *ink =
      l->color[off ? CTUI_WM_LOOK_DISABLED : CTUI_WM_LOOK_TEXT];
  for (int r = 0; r < p->rows; r++) {
    int y = p->row - 1 + r;
    for (int c = 0; c < p->cols; c++) {
      int x = p->col - 1 + c;
      if (y >= comp->rows || x >= comp->cols) {
        continue;
      }
      CTUI_CELL *cell = &comp->cells[y * comp->cols + x];
      if (cell->color_mode != CTUI_COLOR_MODE_BASIC ||
          cell->bg != CTUI_COLOR_DEFAULT ||
          (cell->fg != g_under.fg && cell->fg != g_under.dim &&
           cell->fg != CTUI_COLOR_DEFAULT)) {
        continue;
      }
      cell->color_mode = CTUI_COLOR_MODE_RGB_FG;
      cell->fg_r = ink[0];
      cell->fg_g = ink[1];
      cell->fg_b = ink[2];
    }
  }
}

static void under_end(CTUI_COMPOSITOR *comp, void *arg) {
  (void)arg;
  under_note(comp);
  CTUI_WM_DRAWN_UNDER *u = &g_under.u;
  int kept = 0;
  for (int i = 0; i < u->nnext && i < g_under.noted; i++) {
    if (!under_kept(comp, &u->next[i], &g_under.note[i])) {
      continue;
    }
    if (g_under.note[i].recolour) {
      under_recolour(comp, &u->next[i], g_under.note[i].off);
    }
    u->next[kept++] = u->next[i];
  }
  u->nnext = kept;
  ctui_wm_drawn_under_end(u);
}

/* c under rows rows of cols cells from (row, col) at z, its text
 * recoloured or not: 1 if it will be */
static int under(CTUI_WIDGET *self, int row, int col, int cols, int rows,
                 const CTUI_WM_CONTROL *c, int z, int recolour) {
  int n = g_under.u.nnext;
  if (n >= g_under.cap_note) {
    int cap = g_under.cap_note ? g_under.cap_note * 2 : 32;
    UNDER_NOTE *g = realloc(g_under.note, (size_t)cap * sizeof *g);
    if (!g) {
      return 0;
    }
    g_under.note = g;
    g_under.cap_note = cap;
  }
  if (!ctui_wm_drawn_under_z(&g_under.u, self, row, col, c, cols, rows, z)) {
    return 0;
  }
  g_under.note[n] =
      (UNDER_NOTE){.recolour = recolour, .off = !!(c->flags & CTUI_WM_CTL_OFF)};
  return 1;
}

/* a group box's or a dialog frame's rows: box, its heading's opening */
static int under_box(CTUI_WIDGET *self, int row, int col, int cols,
                     const CTUI_CONTROL *c, int box, int z) {
  int rows = c->rows > 1 ? c->rows : 1;
  for (int r = 0; r < rows; r++) {
    int top = r == 0, bottom = r == rows - 1;
    CTUI_WM_CONTROL d = {
        .kind = CTUI_WM_CTL_BOX,
        .span = cols,
        .box = (uint8_t)box,
        .sides = 0xf,
        .place =
            (uint8_t)((top ? CTUI_WM_BOX_TOP : 0) |
                      (bottom ? CTUI_WM_BOX_BOTTOM : 0) |
                      (box == CTUI_WM_BOX_OUTSET
                           ? CTUI_WM_BOX_THICK
                           : CTUI_WM_BOX_FLUSH_X |
                                 (bottom && !top ? CTUI_WM_BOX_FLUSH : 0))),
        .gap = (uint16_t)(top && c->label_cols > 0 ? c->label : 0),
        .gap_cols = (uint16_t)(top && c->label_cols > 0 ? c->label_cols : 0)};
    if (!under(self, row + r, col, cols, 1, &d, z, 0)) {
      return r > 0; /* the rows put stay; a first that won't: the glyphs */
    }
  }
  return 1;
}

/* the kinds ctui's widgets draw under their text (style.h) */
static int draw_under(CTUI_WIDGET *self, int row, int col, int cols,
                      const CTUI_CONTROL *c) {
  if (!g_under.hooked) {
    return 0;
  }
  CTUI_WM_CONTROL d = {0};
  unsigned off = c->disabled ? CTUI_WM_CTL_OFF : 0;
  switch (c->kind) {
  case CTUI_CONTROL_BUTTON:
    d.kind = CTUI_WM_CTL_BUTTON;
    d.flags = off | (c->focused ? CTUI_WM_CTL_FOCUSED : 0);
    return under(self, row, col, cols, 1, &d, CTUI_WM_DRAWN_UNDER_Z, 1);
  case CTUI_CONTROL_CHOICE:
    d.glyph = CTUI_WM_GLYPH_DOWN;
    /* fall through */
  case CTUI_CONTROL_FIELD:
    d.kind = CTUI_WM_CTL_FIELD;
    d.flags = off;
    if (c->kind == CTUI_CONTROL_FIELD && col > 0) {
      /* a cell's margin before the text, where there's room for it */
      col--;
      cols++;
    }
    return under(self, row, col, cols, 1, &d, CTUI_WM_DRAWN_UNDER_Z, 1);
  case CTUI_CONTROL_GROUP:
    return under_box(self, row, col, cols, c, CTUI_WM_BOX_GROOVE,
                     CTUI_WM_DRAWN_UNDER_Z - 8);
  case CTUI_CONTROL_FRAME:
    return under_box(self, row, col, cols, c, CTUI_WM_BOX_OUTSET,
                     CTUI_WM_DRAWN_UNDER_Z - 4);
  default:
    return 0;
  }
}

/* the style's control hook (ctui's widgets/style.h): an app widget's
 * control as the look draws it, over the cells its glyphs would take --
 * or under its text */
static int draw_control(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                        int col, int cols, const CTUI_CONTROL *c,
                        unsigned char bg, void *arg) {
  (void)arg;
  if (!ctui_wm_drawn_on()) {
    return 0;
  }
  if (c->kind >= CTUI_CONTROL_BUTTON) {
    return draw_under(self, row, col, cols, c);
  }
  CTUI_WM_CONTROL d = {.value = c->value, .max = c->max};
  switch (c->kind) {
  case CTUI_CONTROL_TOGGLE:
    d.kind = CTUI_WM_CTL_TOGGLE;
    d.flags = c->value ? CTUI_WM_CTL_CHECKED : 0;
    break;
  case CTUI_CONTROL_SLIDER:
    d.kind = CTUI_WM_CTL_SLIDER;
    break;
  case CTUI_CONTROL_PROGRESS:
    d.kind = CTUI_WM_CTL_LEVEL;
    break;
  case CTUI_CONTROL_SCROLLBAR:
    return draw_scrollbar(self, comp, row, col, c, bg);
  default:
    return 0;
  }
  d.flags |= (c->disabled ? CTUI_WM_CTL_OFF : 0) |
             (c->focused ? CTUI_WM_CTL_HOVER : 0);
  return ctui_wm_drawn_or_text(self, comp, row, col, &d, cols, NULL, cols, 0,
                               bg) > 0;
}

int ctui_wm_appshell_init(CTUI_WM_APPSHELL *sh, const char *name, int *argc,
                          char **argv) {
  *sh = (CTUI_WM_APPSHELL){.name = name, .style = ctui_style_default};
  int out = 1;
  for (int i = 1; i < *argc; i++) {
    if (strcmp(argv[i], "--") == 0) {
      while (i < *argc) {
        argv[out++] = argv[i++];
      }
      break;
    }
    if (strcmp(argv[i], "--popup") == 0) {
      sh->popup = 1;
    } else if (strncmp(argv[i], "--config=", 9) == 0) {
      if (!argv[i][9]) {
        fprintf(stderr, "ctui-%s: --config=PATH\n", name);
        return -1;
      }
      snprintf(sh->config, sizeof sh->config, "%s", argv[i] + 9);
    } else {
      argv[out++] = argv[i];
    }
  }
  *argc = out;
  argv[out] = NULL;
  if (!sh->config[0]) {
    snprintf(sh->config, sizeof sh->config, "%s",
             ctui_wm_config_default_path());
  }

  log_path(sh);
  ctui_log_set_path(sh->log);
  char err[512] = "";
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(sh->config, err, sizeof err);
  sh->frame = sh->popup;
  sh->frame_rgb[0] = sh->frame_rgb[1] = sh->frame_rgb[2] = 0x55;
  if (cfg) {
    sh->style = cfg->apps_style;
    char look_err[160];
    sh->has_look = ctui_wm_look_parse(cfg->look, &sh->look, look_err,
                                      sizeof look_err) == 1;
    /* set here: apps copy the style (a dimmed one for a pane without the
     * focus); it declines until setup turns the drawing on */
    sh->style.control = sh->has_look ? draw_control : NULL;
    sh->frame = sh->popup && cfg->popups.border;
    sh->frame_rounded = cfg->popups.rounded;
    if (cfg->popups.has_rgb) {
      memcpy(sh->frame_rgb, cfg->popups.rgb, sizeof sh->frame_rgb);
    }
  }
  if (sh->frame && (!cfg || !cfg->popups.has_rgb)) {
    ctui_wm_kitty_color8(sh->frame_rgb); /* kept grey if kitty won't say */
  }
  if (cfg) {
    ctui_wm_config_free(cfg);
  }
  sh->hub = ctui_wm_hub_alive(ctui_wm_hub_socket());
  /* ctui's log opens with ctui_init(): what went wrong waits till then */
  if (!cfg) {
    snprintf(sh->log_note, sizeof sh->log_note,
             "[CTUI_WM:APP] - %s: config not loaded, default colours: %s\n",
             name, err);
  }
  return 0;
}

void ctui_wm_appshell_under_hooks(const CTUI_WM_APPSHELL *sh, CTUI_APP *app) {
  app->render_begin = under_begin;
  app->rendered = under_rendered;
  app->render_end = under_end;
  g_under.hooked = 1;
  g_under.fg = sh->style.fg;
  g_under.dim = sh->style.dim_fg;
}

int ctui_wm_appshell_under_shown(void) { return g_under.u.nput; }

int ctui_wm_appshell_panel(CTUI_WIDGET *self, int row, int col, int cols,
                           int rows) {
  CTUI_WM_CONTROL c = {.kind = CTUI_WM_CTL_PANEL};
  return g_under.hooked && ctui_wm_drawn_on() &&
         under(self, row, col, cols, rows, &c, CTUI_WM_DRAWN_UNDER_Z, 1);
}

int ctui_wm_appshell_control(const CTUI_WM_APPSHELL *sh, CTUI_WIDGET *self,
                             CTUI_COMPOSITOR *comp, int row, int col, int cols,
                             const CTUI_CONTROL *c, unsigned char bg) {
  return ctui_style_control(&sh->style, self, comp, row, col, cols, c, bg);
}

/* focus reports only come in a popup */
static int on_focus(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_FOCUS_EVENT_DATA *f = ev->event_data;
  if (!f->focused) {
    ctui_log(E_INF, "[CTUI_WM:APP] - popup lost the focus, closing\n");
    ctui_app_quit();
  }
  return 0;
}

void ctui_wm_appshell_setup(CTUI_WM_APPSHELL *sh, CTUI_APP *app,
                            CTUI_WIDGET *owner) {
  if (sh->log_note[0]) {
    ctui_log(E_WRN, sh->log_note);
  }
  ctui_logf(E_INF, "[CTUI_WM:APP] - %s up (hub %s, %s) @ tick %d\n", sh->name,
            sh->hub ? "answers" : "away", sh->popup ? "popup" : "window",
            ctui_tick_advance());
  app->quit_on_esc = 0;
  /* the look: only where the terminal shows images (kitty); the hook
   * declines otherwise and the widgets draw their glyphs */
  ctui_wm_icon_enable(sh->has_look &&
                      (ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0);
  ctui_wm_drawn_set_look(sh->has_look ? &sh->look : NULL);
  if (ctui_wm_drawn_on()) {
    ctui_wm_appshell_under_hooks(sh, app);
  }
  ctui_mouse_enable(CTUI_MOUSE_TRACK_DRAG);
  ctui_kitty_keys_enable();
  if (sh->popup) {
    ctui_focus_enable();
    ctui_event_register("input", CTUI_FOCUS_EVENT, owner, on_focus);
  }
}

int ctui_wm_appshell_esc_quits(const CTUI_WM_APPSHELL *sh) { return sh->popup; }

/* path made absolute into out (it needn't exist: a file about to be made
 * is still named from the cwd); a URL (https:, mailto:, ...) as it is,
 * unless a file by that relative name is there */
static int absolute(const char *path, char *out, size_t cap) {
  if (path[0] == '/' ||
      (ctui_wm_mime_is_url(path) && access(path, F_OK) != 0)) {
    return snprintf(out, cap, "%s", path) < (int)cap ? 0 : -1;
  }
  char cwd[PATH_MAX];
  if (!getcwd(cwd, sizeof cwd)) {
    return -1;
  }
  return snprintf(out, cap, "%s/%s", cwd, path) < (int)cap ? 0 : -1;
}

static void add(CTUI_WM_BUF *b, const char *s) {
  ctui_wm_buf_add(b, s, strlen(s));
}

int ctui_wm_appshell_open_msg(const char *path, CTUI_WM_BUF *out) {
  char abs[PATH_MAX];
  if (absolute(path, abs, sizeof abs) != 0) {
    return -1;
  }
  add(out, "{\"cmd\":\"app\",\"action\":\"open\",\"path\":");
  ctui_wm_json_quote(out, abs);
  add(out, "}");
  return 0;
}

int ctui_wm_appshell_tab_msg(const char *cwd, char *const argv[],
                             CTUI_WM_BUF *out) {
  char abs[PATH_MAX];
  if (!cwd ? !getcwd(abs, sizeof abs) : absolute(cwd, abs, sizeof abs) != 0) {
    return -1;
  }
  add(out, "{\"cmd\":\"app\",\"action\":\"tab\",\"cwd\":");
  ctui_wm_json_quote(out, abs);
  add(out, ",\"argv\":[");
  for (int i = 0; argv[i]; i++) {
    if (i) {
      add(out, ",");
    }
    ctui_wm_json_quote(out, argv[i]);
  }
  add(out, "]}");
  return 0;
}

static int tell(const CTUI_WM_BUF *msg) {
  return msg->s && ctui_wm_hub_tell(ctui_wm_hub_socket(), msg->s) == 0 ? 0 : -1;
}

/* argv, detached: its own session, no terminal (it'd draw over ours), and
 * a grandchild, so nothing is left to reap */
static int spawn_detached(char *const argv[]) {
  CTUI_WM_SPAWN s = {.argv = (const char *const *)argv,
                     .flags = CTUI_WM_SPAWN_DETACH};
  CTUI_WM_PROC p;
  return ctui_wm_spawn(&s, &p);
}

static char g_title[256];

static void title_pop(void) {
  printf("\x1b[23;2t"); /* the title from before ours */
  fflush(stdout);
}

static void title_write(void) {
  printf("\x1b]2;%s\x1b\\", g_title);
  fflush(stdout);
}

void ctui_wm_appshell_title(const char *title) {
  char clean[sizeof g_title];
  size_t n = 0;
  for (const char *p = title; *p && n + 1 < sizeof clean; p++) {
    unsigned char c = (unsigned char)*p;
    if (c >= 0x20 && c != 0x7f) {
      clean[n++] = *p;
    }
  }
  clean[n] = '\0';
  if (strcmp(clean, g_title) == 0) {
    return;
  }
  static int pushed;
  if (!pushed) {
    pushed = 1;
    printf("\x1b[22;2t"); /* the terminal's title onto its stack */
    atexit(title_pop);
  }
  memcpy(g_title, clean, n + 1);
  title_write();
}

int ctui_wm_appshell_run_here(const char *cwd, char *const argv[]) {
  ctui_suspend();
  CTUI_WM_SPAWN s = {.argv = (const char *const *)argv,
                     .cwd = cwd,
                     .in = CTUI_WM_SPAWN_INHERIT,
                     .out = CTUI_WM_SPAWN_INHERIT,
                     .err = CTUI_WM_SPAWN_INHERIT};
  CTUI_WM_PROC p;
  int rc = 127;
  if (ctui_wm_spawn(&s, &p) == 0) {
    rc = ctui_wm_spawn_wait(&p, -1);
  } else {
    fprintf(stderr, "can't run %s: %s\n", argv[0], strerror(errno));
  }
  ctui_resume();
  if (g_title[0]) {
    title_write(); /* an editor or a shell may have set its own */
  }
  ctui_logf(rc == 0 ? E_INF : E_WRN, "[CTUI_WM:APP] - ran %s here: %d\n",
            argv[0], rc);
  return rc == 127 ? -1 : rc;
}

/* the directory a path opens in: itself for a directory, else its own */
static void dir_of(const char *path, char *dir, size_t cap) {
  struct stat st;
  if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
    snprintf(dir, cap, "%s", path);
    return;
  }
  const char *slash = strrchr(path, '/');
  size_t n = slash ? (size_t)(slash - path) : 0;
  snprintf(dir, cap, "%.*s", (int)(n ? n : 1), n ? path : "/");
}

int ctui_wm_appshell_open(const CTUI_WM_APPSHELL *sh, const char *path) {
  char abs[PATH_MAX];
  if (absolute(path, abs, sizeof abs) != 0) {
    return -1;
  }
  if (sh->hub) {
    CTUI_WM_BUF msg = {0};
    int rc = ctui_wm_appshell_open_msg(abs, &msg) == 0 ? tell(&msg) : -1;
    free(msg.s);
    ctui_logf(rc == 0 ? E_INF : E_WRN,
              "[CTUI_WM:APP] - open %s through the hub: %s\n", abs,
              rc == 0 ? "sent" : "failed");
    if (rc == 0) {
      return 0;
    }
  }
  CTUI_WM_APPS apps = {0};
  ctui_wm_apps_scan(&apps, NULL);
  const CTUI_WM_APP *app = NULL;
  char **argv = ctui_wm_mime_open_argv(&apps, abs, &app);
  int rc = -1;
  if (argv && app && app->terminal) {
    char dir[PATH_MAX];
    dir_of(abs, dir, sizeof dir);
    rc = ctui_wm_appshell_run_here(dir, argv) < 0 ? -1 : 0;
  } else if (argv) {
    rc = spawn_detached(argv);
  }
  ctui_logf(rc == 0 ? E_INF : E_WRN, "[CTUI_WM:APP] - open %s here (%s): %s\n",
            abs, app ? app->id : "xdg-open", rc == 0 ? "started" : "failed");
  ctui_wm_apps_argv_free(argv);
  ctui_wm_apps_free(&apps);
  return rc;
}

int ctui_wm_appshell_tab(const CTUI_WM_APPSHELL *sh, const char *cwd,
                         char *const argv[]) {
  if (!sh->hub) {
    return -1;
  }
  CTUI_WM_BUF msg = {0};
  int rc = ctui_wm_appshell_tab_msg(cwd, argv, &msg) == 0 ? tell(&msg) : -1;
  free(msg.s);
  ctui_logf(rc == 0 ? E_INF : E_WRN, "[CTUI_WM:APP] - %s in a tab: %s\n",
            argv[0], rc == 0 ? "sent" : "failed");
  return rc;
}

int ctui_wm_appshell_terminal(const CTUI_WM_APPSHELL *sh, const char *cwd,
                              char *const argv[]) {
  if (ctui_wm_appshell_tab(sh, cwd, argv) == 0) {
    return 0;
  }
  return ctui_wm_appshell_run_here(cwd, argv) < 0 ? -1 : 0;
}

/* --- choosing a file --- */

char **ctui_wm_appshell_choose_argv(const CTUI_WM_APPSHELL *sh,
                                    const char *mode, const char *dir,
                                    const char *name, const char *title,
                                    const char *const *filters,
                                    const char *out_file) {
  char exe[PATH_MAX] = "ctui-files";
  char self[PATH_MAX];
  ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
  if (n > 0) {
    self[n] = '\0';
    char *slash = strrchr(self, '/');
    if (slash) {
      snprintf(exe, sizeof exe, "%.*s/ctui-files", (int)(slash - self), self);
      if (access(exe, X_OK) != 0) {
        snprintf(exe, sizeof exe, "ctui-files");
      }
    }
  }
  /* every string after the pointers, in one block */
  const char *parts[48];
  char *fmt[48];
  int k = 0;
  char buf[5][PATH_MAX + 32];
  snprintf(buf[0], sizeof buf[0], "--chooser=%s", mode);
  snprintf(buf[1], sizeof buf[1], "--chooser-out=%s", out_file);
  parts[k++] = exe;
  parts[k++] = buf[0];
  parts[k++] = buf[1];
  if (sh && sh->config[0]) {
    snprintf(buf[2], sizeof buf[2], "--config=%s", sh->config);
    parts[k++] = buf[2];
  }
  if (title && *title) {
    snprintf(buf[3], sizeof buf[3], "--title=%s", title);
    parts[k++] = buf[3];
  }
  if (name && *name) {
    snprintf(buf[4], sizeof buf[4], "--name=%s", name);
    parts[k++] = buf[4];
  }
  int nf = 0;
  for (int i = 0; filters && filters[i] && k < 40; i++) {
    size_t len = strlen(filters[i]) + 10;
    fmt[nf] = malloc(len);
    if (fmt[nf]) {
      snprintf(fmt[nf], len, "--filter=%s", filters[i]);
      parts[k++] = fmt[nf++];
    }
  }
  parts[k++] = "--";
  parts[k++] = dir && *dir ? dir : ".";
  size_t bytes = (size_t)(k + 1) * sizeof(char *);
  for (int i = 0; i < k; i++) {
    bytes += strlen(parts[i]) + 1;
  }
  char **argv = malloc(bytes);
  if (argv) {
    char *p = (char *)(argv + k + 1);
    for (int i = 0; i < k; i++) {
      size_t len = strlen(parts[i]) + 1;
      memcpy(p, parts[i], len);
      argv[i] = p;
      p += len;
    }
    argv[k] = NULL;
  }
  for (int i = 0; i < nf; i++) {
    free(fmt[i]);
  }
  return argv;
}

int ctui_wm_appshell_choose(const CTUI_WM_APPSHELL *sh, const char *mode,
                            const char *dir, const char *name,
                            const char *title, const char *const *filters,
                            char *out, size_t cap) {
  const char *rt = getenv("XDG_RUNTIME_DIR");
  char tmp[PATH_MAX];
  snprintf(tmp, sizeof tmp, "%s/ctui-choose.XXXXXX", rt && *rt ? rt : "/tmp");
  int fd = mkstemp(tmp);
  if (fd < 0) {
    return -1;
  }
  close(fd);
  char **argv =
      ctui_wm_appshell_choose_argv(sh, mode, dir, name, title, filters, tmp);
  int rc = argv ? ctui_wm_appshell_run_here(NULL, argv) : -1;
  free(argv);
  int picked = -1;
  if (rc >= 0) {
    picked = 0;
    FILE *f = fopen(tmp, "re");
    char line[PATH_MAX];
    if (f && fgets(line, sizeof line, f)) {
      line[strcspn(line, "\n")] = '\0';
      if (line[0] && strlen(line) < cap) {
        memcpy(out, line, strlen(line) + 1);
        picked = 1;
      }
    }
    if (f) {
      fclose(f);
    }
  }
  unlink(tmp);
  return picked;
}
