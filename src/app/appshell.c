#define _GNU_SOURCE /* realpath() */

#include "app/appshell_internal.h"

#include "app/hostwin.h"

#include "base/config.h"
#include "base/hub.h"
#include "base/kittyctl.h"
#include "base/spawn.h"
#include "look/drawn.h"
#include "look/icon.h"
#include "look/lookconf.h"
#include "widgets/lookicons.h"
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
    } else if (strcmp(argv[i], "--ui-nodes") == 0) {
      setenv("CTUI_UI_NODES", "1", 1);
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
    if (cfg->apps_ui_nodes) {
      setenv("CTUI_UI_NODES", "1", 0); /* an environment's own wins */
    }
    char look_err[160];
    sh->has_look =
        ctui_look_parse(cfg->look, &sh->look, look_err, sizeof look_err) == 1;
    /* set here: apps copy the style (a dimmed one for a pane without the
     * focus); it declines until setup turns the drawing on */
    sh->style.control = sh->has_look ? ctui_wm_appshell_draw_control : NULL;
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

int ctui_wm_appshell_split_at(const CTUI_WM_APPSHELL_SPLIT *s, int def, int lo,
                              int hi) {
  if (!s->at) {
    return def;
  }
  return s->at < lo ? lo : s->at > hi ? hi : s->at;
}

int ctui_wm_appshell_split_mouse(CTUI_WM_APPSHELL_SPLIT *s,
                                 const CTUI_MOUSE_EVENT_DATA *m, int x0,
                                 int col, int row0, int row1) {
  int on = m->col == col && m->row >= row0 && m->row < row1;
  if (s->dragging || on) {
    ctui_pointer_shape("ew-resize");
  }
  if (s->dragging) {
    if (m->action == CTUI_MOUSE_RELEASE || m->button < 0) {
      s->dragging = 0; /* (a release gone elsewhere: the next plain motion) */
      return 1;
    }
    if (m->action == CTUI_MOUSE_MOTION && m->col - x0 != s->at) {
      s->at = m->col - x0 > 1 ? m->col - x0 : 1;
      return 1;
    }
    return m->action == CTUI_MOUSE_MOTION;
  }
  if (on && m->action == CTUI_MOUSE_PRESS && m->button == 0) {
    s->dragging = 1;
    s->at = col - x0;
    return 1;
  }
  return 0;
}

void ctui_wm_appshell_relayout(CTUI_APP *app) {
  for (int i = 0; i < app->count; i++) {
    ctui_widget_init(app->widgets[i], app->comp);
  }
}

/* the app in a window of its own (sh->window at setup): no terminal
 * title (ctui_wm_appshell_title()) */
static int g_windowed;
/* a ctui-term pane's link the app draws over (ctui_wm_appshell_start()) */
static CTUI_WM_HOSTWIN *g_term;

int ctui_wm_appshell_start(CTUI_WM_APPSHELL *sh, int verbosity,
                           CTUI_GFX_MODE *gfx, int *rows, int *cols) {
  char why[160] = "";
  const char *link = getenv(CTUI_WM_TERM_LINK_ENV);
  if (link && *link) {
    ctui_log_init(verbosity);
    g_term = ctui_wm_hostwin_term(rows, cols, why, sizeof why);
    if (g_term) {
      sh->window = 1; /* the look drawn: ctui-term's host shows images */
      if (gfx) {
        *gfx = CTUI_GFX_KITTY;
      }
      ctui_logf(E_INF, "[CTUI_WM:APP] - %s over ctui-term's link: %dx%d\n",
                sh->name, *cols, *rows);
      return 0;
    }
    ctui_logf(E_INF, "[CTUI_WM:APP] - %s: the terminal (%s)\n", sh->name, why);
  }
  CTUI_GFX_MODE dflt = CTUI_GFX_ANSI16;
  if (ctui_init(verbosity, gfx ? gfx : &dflt) != 0) {
    return -1;
  }
  ctui_get_termsize(rows, cols);
  return 0;
}

void ctui_wm_appshell_attach(CTUI_WM_APPSHELL *sh, CTUI_SCREEN *screen) {
  (void)sh;
  if (g_term) {
    ctui_wm_hostwin_attach(g_term, screen);
  }
}

void ctui_wm_appshell_stop(CTUI_WM_APPSHELL *sh) {
  (void)sh;
  ctui_wm_hostwin_close(g_term);
  g_term = NULL;
}

int ctui_wm_appshell_linked(void) { return g_term != NULL; }

void ctui_wm_appshell_copy(const char *s, size_t n) {
  size_t bl = ctui_util_base64_len(n);
  char *b = malloc(bl + 16);
  if (!b) {
    return;
  }
  memcpy(b, "\x1b]52;c;", 7);
  size_t e =
      ctui_util_base64_encode((const unsigned char *)s, n, b + 7, bl + 1);
  b[7 + e] = '\x07';
  ctui_wm_appshell_osc(b, 8 + e);
  free(b);
}

void ctui_wm_appshell_osc(const char *bytes, size_t n) {
  if (g_term) {
    if (ctui_wm_hostwin_osc(g_term, bytes, n) != 0) {
      /* a host that went (codes at the end), or one that never said */
      ctui_log(E_INF, "[CTUI_WM:APP] - an OSC the link didn't take\n");
    }
    return;
  }
  fwrite(bytes, 1, n, stdout);
  fflush(stdout);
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
  g_windowed = sh->window;
  /* the look: only where the terminal shows images (kitty) or in a window
   * of the app's own; the hook declines otherwise and the widgets draw
   * their glyphs */
  ctui_icon_enable(sh->has_look && (sh->window || (ctui_gfx_detect_caps() &
                                                   CTUI_GFX_KITTY) != 0));
  ctui_wm_lookicons_set(sh->has_look ? &sh->look : NULL);
  if (ctui_drawn_on()) {
    ctui_wm_appshell_under_hooks(sh, app);
  }
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover (notes/hover.md) */
  ctui_kitty_keys_enable();
  if (sh->popup) {
    ctui_focus_enable();
    ctui_event_register("input", CTUI_FOCUS_EVENT, owner, on_focus);
  }
  char name[64];
  snprintf(name, sizeof name, "ctui-%s", sh->name);
  sh->ui = ctui_ui_auto(app, name);
}

void ctui_wm_appshell_done(CTUI_WM_APPSHELL *sh) {
  ctui_ui_close(sh->ui);
  sh->ui = NULL;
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

static void add(CTUI_BUF *b, const char *s) { ctui_buf_add(b, s, strlen(s)); }

int ctui_wm_appshell_open_msg(const char *path, CTUI_BUF *out) {
  char abs[PATH_MAX];
  if (absolute(path, abs, sizeof abs) != 0) {
    return -1;
  }
  add(out, "{\"cmd\":\"app\",\"action\":\"open\",\"path\":");
  ctui_json_quote(out, abs);
  add(out, "}");
  return 0;
}

int ctui_wm_appshell_tab_msg(const char *cwd, char *const argv[],
                             CTUI_BUF *out) {
  char abs[PATH_MAX];
  if (!cwd ? !getcwd(abs, sizeof abs) : absolute(cwd, abs, sizeof abs) != 0) {
    return -1;
  }
  add(out, "{\"cmd\":\"app\",\"action\":\"tab\",\"cwd\":");
  ctui_json_quote(out, abs);
  add(out, ",\"argv\":[");
  for (int i = 0; argv[i]; i++) {
    if (i) {
      add(out, ",");
    }
    ctui_json_quote(out, argv[i]);
  }
  add(out, "]}");
  return 0;
}

static int tell(const CTUI_BUF *msg) {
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

/* the terminal's title as we set it (one terminal a process: its title
 * stack popped at exit); none in a window of the app's own (its title is
 * the window's, and the pop at exit would land in the shell it came
 * from) */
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
  if (g_term && strcmp(clean, g_title) != 0) {
    memcpy(g_title, clean, n + 1);
    ctui_wm_hostwin_title(g_term, clean); /* the pane's */
    return;
  }
  if (g_windowed || strcmp(clean, g_title) == 0) {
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
  if (g_term) {
    ctui_wm_hostwin_aside(g_term, 1); /* the pane shows its terminal */
  } else {
    ctui_suspend();
  }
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
  if (g_term) {
    ctui_wm_hostwin_aside(g_term, 0);
  } else {
    ctui_resume();
    if (g_title[0]) {
      title_write(); /* an editor or a shell may have set its own */
    }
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
    CTUI_BUF msg = {0};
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
  CTUI_BUF msg = {0};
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
