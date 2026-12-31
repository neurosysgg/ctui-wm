#define _GNU_SOURCE /* realpath() */

#include "app/appshell_internal.h"

#include "link/hostwin.h"

#include "base/config.h"
#include "base/hub.h"
#include "base/kittyctl.h"
#include "base/spawn.h"
#include "look/drawn.h"
#include "look/icon.h"
#include "look/lookconf.h"
#include "look/remote.h"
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
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s", dir);

  for (char *text = path + 1; *text; text++) {
    if (*text == '/') {
      *text = '\0';
      mkdir(path, 0700);
      *text = '/';
    }
  }

  mkdir(path, 0700);
}

static void log_path(CTUI_WM_APPSHELL *shell) {
  const char *st = getenv("XDG_STATE_HOME");
  const char *home = getenv("HOME");
  char dir[PATH_MAX / 2];

  if (st && *st) {
    snprintf(dir, sizeof dir, "%s/ctui-wm/apps", st);
  }

  else {
    snprintf(dir, sizeof dir, "%s/.local/state/ctui-wm/apps",
             home && *home ? home : "/tmp");
  }

  make_dirs(dir);
  snprintf(shell->log, sizeof shell->log, "%s/%s.log", dir, shell->name);
}

int ctui_wm_appshell_init(CTUI_WM_APPSHELL *shell, const char *name, int *argc,
                          char **argv) {
  *shell = (CTUI_WM_APPSHELL){.name = name, .style = ctui_style_default};
  int out = 1;

  for (int i = 1; i < *argc; i++) {
    if (strcmp(argv[i], "--") == 0) {
      while (i < *argc) {
        argv[out++] = argv[i++];
      }

      break;
    }

    if (strcmp(argv[i], "--popup") == 0) {
      shell->popup = 1;
    }

    else if (strcmp(argv[i], "--ui-nodes") == 0) {
      setenv("CTUI_UI_NODES", "1", 1);
    }

    else if (strncmp(argv[i], "--link=", 7) == 0) {
      char *end;
      long fd = strtol(argv[i] + 7, &end, 10);

      if (*end || end == argv[i] + 7 || fd < 3 || fd > 1023) {
        fprintf(stderr, "ctui-%s: --link=FD\n", name);
        return -1;
      }

      shell->link_fd = (int)fd;
    }

    else if (strncmp(argv[i], "--config=", 9) == 0) {
      if (!argv[i][9]) {
        fprintf(stderr, "ctui-%s: --config=PATH\n", name);
        return -1;
      }

      snprintf(shell->config, sizeof shell->config, "%s", argv[i] + 9);
    }

    else {
      argv[out++] = argv[i];
    }
  }

  *argc = out;
  argv[out] = NULL;

  if (!shell->config[0]) {
    snprintf(shell->config, sizeof shell->config, "%s",
             ctui_wm_config_default_path());
  }

  log_path(shell);
  ctui_log_set_path(shell->log);
  char err[512] = "";
  CTUI_WM_CONFIG *config = ctui_wm_config_load(shell->config, err, sizeof err);

  shell->frame = shell->popup;
  shell->frame_rgb[0] = shell->frame_rgb[1] = shell->frame_rgb[2] = 0x55;

  if (config) {
    shell->style = config->apps_style;
    if (config->apps_ui_nodes) {
      setenv("CTUI_UI_NODES", "1", 0); /* an environment's own wins */
    }

    char look_err[160];
    shell->has_look = ctui_look_parse(config->look, &shell->look, look_err,
                                      sizeof look_err) == 1;
    /* set here: apps copy the style (a dimmed one for a pane without the
     * focus); it declines until setup turns the drawing on */
    shell->style.control =
        shell->has_look ? ctui_wm_appshell_draw_control : NULL;
    shell->frame = shell->popup && config->popups.border;
    shell->frame_rounded = config->popups.rounded;

    if (config->popups.has_rgb) {
      memcpy(shell->frame_rgb, config->popups.rgb, sizeof shell->frame_rgb);
    }
  }

  /* over ssh, in a terminal that draws our controls itself: its look, with
   * a config or without (here, not at start(): the apps copy the style) */
  if (!shell->link_fd && ctui_look_remote_ask(&shell->look)) {
    shell->has_look = 1;
    shell->style.control = ctui_wm_appshell_draw_control;
  }

  if (shell->frame && (!config || !config->popups.has_rgb)) {
    ctui_wm_kitty_color8(shell->frame_rgb); /* kept grey if kitty won't say */
  }

  if (config) {
    ctui_wm_config_free(config);
  }

  shell->hub = ctui_wm_hub_alive(ctui_wm_hub_socket());
  /* ctui's log opens with ctui_init(): what went wrong waits till then */
  if (!config) {
    snprintf(shell->log_note, sizeof shell->log_note,
             "[CTUI_WM:APP] - %s: config not loaded, default colours: %s\n",
             name, err);
  }

  return 0;
}

/* focus reports only come in a popup */
static int on_focus(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)self;
  const CTUI_FOCUS_EVENT_DATA *data = event->event_data;

  if (!data->focused) {
    ctui_log(E_INF, "[CTUI_WM:APP] - popup lost the focus, closing\n");
    ctui_app_quit();
  }

  return 0;
}

int ctui_wm_appshell_split_at(const CTUI_WM_APPSHELL_SPLIT *split, int def,
                              int lo, int hi) {
  if (!split->at) {
    return def;
  }

  return split->at < lo ? lo : split->at > hi ? hi : split->at;
}

int ctui_wm_appshell_split_mouse(CTUI_WM_APPSHELL_SPLIT *split,
                                 const CTUI_MOUSE_EVENT_DATA *mouse, int x0,
                                 int col, int row0, int row1) {
  int on = mouse->col == col && mouse->row >= row0 && mouse->row < row1;
  if (split->dragging || on) {
    ctui_pointer_shape("ew-resize");
  }

  if (split->dragging) {
    if (mouse->action == CTUI_MOUSE_RELEASE || mouse->button < 0) {
      split->dragging =
          0; /* (a release gone elsewhere: the next plain motion) */
      return 1;
    }

    if (mouse->action == CTUI_MOUSE_MOTION && mouse->col - x0 != split->at) {
      split->at = mouse->col - x0 > 1 ? mouse->col - x0 : 1;
      return 1;
    }

    return mouse->action == CTUI_MOUSE_MOTION;
  }

  if (on && mouse->action == CTUI_MOUSE_PRESS && mouse->button == 0) {
    split->dragging = 1;
    split->at = col - x0;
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
/* the link the app draws over: a ctui-term pane's, or --link's to
 * ctui-host (ctui_wm_appshell_start()) */
static CTUI_HOSTWIN *g_term;

int ctui_wm_appshell_start(CTUI_WM_APPSHELL *shell, int verbosity,
                           CTUI_GFX_MODE *mode, int *rows, int *cols) {
  char why[160] = "";
  const char *link = getenv(CTUI_HOSTWIN_TERM_ENV);

  if (shell->link_fd) {
    ctui_log_init(verbosity);
    /* ours alone: not for the programs the app starts */
    fcntl(shell->link_fd, F_SETFD, FD_CLOEXEC);
    g_term = ctui_hostwin_adopt(shell->link_fd, rows, cols, why, sizeof why);

    if (!g_term) {
      ctui_logf(E_ERR, "[CTUI_WM:APP] - %s: no link on fd %d: %s\n",
                shell->name, shell->link_fd, why);
      ctui_log_shutdown();
      return -1;
    }

    shell->window = 1; /* the look drawn: ctui-host shows images */
    if (mode) {
      *mode = CTUI_GFX_KITTY;
    }

    ctui_logf(E_INF, "[CTUI_WM:APP] - %s over ctui-host's link: %dx%d\n",
              shell->name, *cols, *rows);
    return 0;
  }

  if (link && *link) {
    ctui_log_init(verbosity);
    g_term = ctui_hostwin_term(rows, cols, why, sizeof why);

    if (g_term) {
      shell->window = 1; /* the look drawn: ctui-term's host shows images */
      if (mode) {
        *mode = CTUI_GFX_KITTY;
      }

      ctui_logf(E_INF, "[CTUI_WM:APP] - %s over ctui-term's link: %dx%d\n",
                shell->name, *cols, *rows);
      return 0;
    }

    ctui_logf(E_INF, "[CTUI_WM:APP] - %s: the terminal (%s)\n", shell->name,
              why);
  }

  CTUI_GFX_MODE dflt = CTUI_GFX_ANSI16;
  if (ctui_init(verbosity, mode ? mode : &dflt) != 0) {
    return -1;
  }

  ctui_get_termsize(rows, cols);
  return 0;
}

void ctui_wm_appshell_attach(CTUI_WM_APPSHELL *shell, CTUI_SCREEN *screen) {
  (void)shell;
  if (g_term) {
    ctui_hostwin_attach(g_term, screen);
  }
}

void ctui_wm_appshell_stop(CTUI_WM_APPSHELL *shell) {
  (void)shell;
  ctui_hostwin_close(g_term);
  g_term = NULL;
}

int ctui_wm_appshell_linked(void) { return g_term != NULL; }

void ctui_wm_appshell_copy(const char *text, size_t len) {
  size_t text_len = ctui_util_base64_len(len);
  char *buf = malloc(text_len + 16);

  if (!buf) {
    return;
  }

  memcpy(buf, "\x1b]52;c;", 7);
  size_t end = ctui_util_base64_encode((const unsigned char *)text, len,
                                       buf + 7, text_len + 1);

  buf[7 + end] = '\x07';
  ctui_wm_appshell_osc(buf, 8 + end);
  free(buf);
}

void ctui_wm_appshell_osc(const char *bytes, size_t len) {
  if (g_term) {
    if (ctui_hostwin_osc(g_term, bytes, len) != 0) {
      /* a host that went (codes at the end), or one that never said */
      ctui_log(E_INF, "[CTUI_WM:APP] - an OSC the link didn't take\n");
    }

    return;
  }

  fwrite(bytes, 1, len, stdout);
  fflush(stdout);
}

void ctui_wm_appshell_setup(CTUI_WM_APPSHELL *shell, CTUI_APP *app,
                            CTUI_WIDGET *owner) {
  if (shell->log_note[0]) {
    ctui_log(E_WRN, shell->log_note);
  }

  ctui_logf(E_INF, "[CTUI_WM:APP] - %s up (hub %s, %s) @ tick %d\n",
            shell->name, shell->hub ? "answers" : "away",
            shell->popup ? "popup" : "window", ctui_tick_advance());
  app->quit_on_esc = 0;
  g_windowed = shell->window;
  /* the look: only where the terminal shows images (kitty) or in a window
   * of the app's own; the hook declines otherwise and the widgets draw
   * their glyphs */
  ctui_icon_enable(
      shell->has_look &&
      (shell->window || (ctui_gfx_detect_caps() & CTUI_GFX_KITTY) != 0));
  ctui_wm_lookicons_set(shell->has_look ? &shell->look : NULL);

  if (ctui_drawn_on()) {
    ctui_wm_appshell_under_hooks(shell, app);
  }

  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover (notes/hover.md) */
  ctui_kitty_keys_enable();

  if (shell->popup) {
    ctui_focus_enable();
    ctui_event_register("input", CTUI_FOCUS_EVENT, owner, on_focus);
  }

  char name[64];
  snprintf(name, sizeof name, "ctui-%s", shell->name);
  shell->ui = ctui_ui_auto(app, name);
}

void ctui_wm_appshell_done(CTUI_WM_APPSHELL *shell) {
  ctui_ui_close(shell->ui);
  shell->ui = NULL;
}

int ctui_wm_appshell_esc_quits(const CTUI_WM_APPSHELL *shell) {
  return shell->popup;
}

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

static void add(CTUI_BUF *buf, const char *text) {
  ctui_buf_add(buf, text, strlen(text));
}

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
  CTUI_WM_SPAWN spawn = {.argv = (const char *const *)argv,
                         .flags = CTUI_WM_SPAWN_DETACH};
  CTUI_WM_PROC proc;
  return ctui_wm_spawn(&spawn, &proc);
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
  size_t count = 0;

  for (const char *cur = title; *cur && count + 1 < sizeof clean; cur++) {
    unsigned char ch = (unsigned char)*cur;
    if (ch >= 0x20 && ch != 0x7f) {
      clean[count++] = *cur;
    }
  }

  clean[count] = '\0';
  if (g_term && strcmp(clean, g_title) != 0) {
    memcpy(g_title, clean, count + 1);
    ctui_hostwin_title(g_term, clean); /* the pane's */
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

  memcpy(g_title, clean, count + 1);
  title_write();
}

int ctui_wm_appshell_run_here(const char *cwd, char *const argv[]) {
  if (g_term) {
    ctui_hostwin_aside(g_term, 1); /* the pane shows its terminal */
  }

  else {
    ctui_suspend();
  }

  CTUI_WM_SPAWN spawn = {.argv = (const char *const *)argv,
                         .cwd = cwd,
                         .in = CTUI_WM_SPAWN_INHERIT,
                         .out = CTUI_WM_SPAWN_INHERIT,
                         .err = CTUI_WM_SPAWN_INHERIT};
  CTUI_WM_PROC proc;
  int rc = 127;

  if (ctui_wm_spawn(&spawn, &proc) == 0) {
    rc = ctui_wm_spawn_wait(&proc, -1);
  }

  else {
    fprintf(stderr, "can't run %s: %s\n", argv[0], strerror(errno));
  }

  if (g_term) {
    ctui_hostwin_aside(g_term, 0);
  }

  else {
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
  struct stat file_info;
  if (stat(path, &file_info) == 0 && S_ISDIR(file_info.st_mode)) {
    snprintf(dir, cap, "%s", path);
    return;
  }

  const char *slash = strrchr(path, '/');
  size_t len = slash ? (size_t)(slash - path) : 0;

  snprintf(dir, cap, "%.*s", (int)(len ? len : 1), len ? path : "/");
}

int ctui_wm_appshell_open(const CTUI_WM_APPSHELL *shell, const char *path) {
  char abs[PATH_MAX];
  if (absolute(path, abs, sizeof abs) != 0) {
    return -1;
  }

  if (shell->hub) {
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
  }

  else if (argv) {
    rc = spawn_detached(argv);
  }

  ctui_logf(rc == 0 ? E_INF : E_WRN, "[CTUI_WM:APP] - open %s here (%s): %s\n",
            abs, app ? app->id : "xdg-open", rc == 0 ? "started" : "failed");
  ctui_wm_apps_argv_free(argv);
  ctui_wm_apps_free(&apps);

  return rc;
}

int ctui_wm_appshell_tab(const CTUI_WM_APPSHELL *shell, const char *cwd,
                         char *const argv[]) {
  if (!shell->hub) {
    return -1;
  }

  CTUI_BUF msg = {0};
  int rc = ctui_wm_appshell_tab_msg(cwd, argv, &msg) == 0 ? tell(&msg) : -1;

  free(msg.s);
  ctui_logf(rc == 0 ? E_INF : E_WRN, "[CTUI_WM:APP] - %s in a tab: %s\n",
            argv[0], rc == 0 ? "sent" : "failed");
  return rc;
}

int ctui_wm_appshell_terminal(const CTUI_WM_APPSHELL *shell, const char *cwd,
                              char *const argv[]) {
  if (ctui_wm_appshell_tab(shell, cwd, argv) == 0) {
    return 0;
  }

  return ctui_wm_appshell_run_here(cwd, argv) < 0 ? -1 : 0;
}

/* --- choosing a file --- */

char **ctui_wm_appshell_choose_argv(const CTUI_WM_APPSHELL *shell,
                                    const char *mode, const char *dir,
                                    const char *name, const char *title,
                                    const char *const *filters,
                                    const char *out_file) {
  char exe_path[PATH_MAX] = "ctui-files";
  char self[PATH_MAX];
  ssize_t got = readlink("/proc/self/exe", self, sizeof self - 1);

  if (got > 0) {
    self[got] = '\0';
    char *slash = strrchr(self, '/');

    if (slash) {
      snprintf(exe_path, sizeof exe_path, "%.*s/ctui-files",
               (int)(slash - self), self);
      if (access(exe_path, X_OK) != 0) {
        snprintf(exe_path, sizeof exe_path, "ctui-files");
      }
    }
  }

  /* every string after the pointers, in one block */
  const char *parts[48];
  char *fmt[48];
  int slot = 0;
  char buf[5][PATH_MAX + 32];

  snprintf(buf[0], sizeof buf[0], "--chooser=%s", mode);
  snprintf(buf[1], sizeof buf[1], "--chooser-out=%s", out_file);
  parts[slot++] = exe_path;
  parts[slot++] = buf[0];
  parts[slot++] = buf[1];

  if (shell && shell->config[0]) {
    snprintf(buf[2], sizeof buf[2], "--config=%s", shell->config);
    parts[slot++] = buf[2];
  }

  if (title && *title) {
    snprintf(buf[3], sizeof buf[3], "--title=%s", title);
    parts[slot++] = buf[3];
  }

  if (name && *name) {
    snprintf(buf[4], sizeof buf[4], "--name=%s", name);
    parts[slot++] = buf[4];
  }

  int field_count = 0;
  for (int i = 0; filters && filters[i] && slot < 40; i++) {
    size_t len = strlen(filters[i]) + 10;
    fmt[field_count] = malloc(len);

    if (fmt[field_count]) {
      snprintf(fmt[field_count], len, "--filter=%s", filters[i]);
      parts[slot++] = fmt[field_count++];
    }
  }

  parts[slot++] = "--";
  parts[slot++] = dir && *dir ? dir : ".";
  size_t bytes = (size_t)(slot + 1) * sizeof(char *);

  for (int i = 0; i < slot; i++) {
    bytes += strlen(parts[i]) + 1;
  }

  char **argv = malloc(bytes);
  if (argv) {
    char *cur = (char *)(argv + slot + 1);
    for (int i = 0; i < slot; i++) {
      size_t len = strlen(parts[i]) + 1;
      memcpy(cur, parts[i], len);
      argv[i] = cur;
      cur += len;
    }

    argv[slot] = NULL;
  }

  for (int i = 0; i < field_count; i++) {
    free(fmt[i]);
  }

  return argv;
}

int ctui_wm_appshell_choose(const CTUI_WM_APPSHELL *shell, const char *mode,
                            const char *dir, const char *name,
                            const char *title, const char *const *filters,
                            char *out, size_t cap) {
  const char *value = getenv("XDG_RUNTIME_DIR");
  char tmp[PATH_MAX];
  snprintf(tmp, sizeof tmp, "%s/ctui-choose.XXXXXX",
           value && *value ? value : "/tmp");
  int fd = mkstemp(tmp);

  if (fd < 0) {
    return -1;
  }

  close(fd);
  char **argv =
      ctui_wm_appshell_choose_argv(shell, mode, dir, name, title, filters, tmp);
  int rc = argv ? ctui_wm_appshell_run_here(NULL, argv) : -1;
  free(argv);
  int picked = -1;

  if (rc >= 0) {
    picked = 0;
    FILE *file = fopen(tmp, "re");
    char line[PATH_MAX];

    if (file && fgets(line, sizeof line, file)) {
      line[strcspn(line, "\n")] = '\0';
      if (line[0] && strlen(line) < cap) {
        memcpy(out, line, strlen(line) + 1);
        picked = 1;
      }
    }

    if (file) {
      fclose(file);
    }
  }

  unlink(tmp);
  return picked;
}
