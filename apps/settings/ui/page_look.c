/* ctui-settings' Appearance page: the apps' colours, the GTK, icon and
 * cursor themes, the fonts (settings_internal.h) */
#define _GNU_SOURCE /* fork, popen, dup2 */

#include "settings_internal.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/* appearance */

static const char *const STYLES[] = {"default", "dark", "light"};
static const char *const SCHEMES[] = {"default", "prefer-dark", "prefer-light"};
#define GSCHEMA "org.gnome.desktop.interface"

LOOK_PAGE g_look;

/* the value gsettings has for key, plain, into out ("" without it) */
static void gget(const char *key, char *out, size_t cap) {
  out[0] = '\0';
  if (!g_look.have_gsettings) {
    return;
  }
  char cmd[256], line[256] = "";
  snprintf(cmd, sizeof cmd, "gsettings get " GSCHEMA " %s 2>/dev/null", key);
  FILE *f = popen(cmd, "r");
  if (f) {
    if (!fgets(line, sizeof line, f)) {
      line[0] = '\0';
    }
    pclose(f);
  }
  ctui_wm_look_unquote(line, out, cap);
}

/* gsettings set key to value (GVariant text): 0, or -1 */
static int gset(const char *key, const char *value) {
  if (!g_look.have_gsettings) {
    return -1;
  }
  pid_t pid = fork();
  if (pid == 0) {
    int fd = open("/dev/null", O_RDWR);
    if (fd >= 0) {
      dup2(fd, 0);
      dup2(fd, 1);
      dup2(fd, 2);
    }
    execlp("gsettings", "gsettings", "set", GSCHEMA, key, value, (char *)NULL);
    _exit(127);
  }
  int st = 0;
  if (pid < 0 || waitpid(pid, &st, 0) < 0) {
    return -1;
  }
  return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -1;
}

/* GTK 3's settings.ini (and GTK 4's where it has one): key = value, NULL
 * removes it */
static void gtk_ini(const char *key, const char *value) {
  const char *x = getenv("XDG_CONFIG_HOME");
  char base[PATH_MAX];
  if (x && *x) {
    snprintf(base, sizeof base, "%s", x);
  } else {
    snprintf(base, sizeof base, "%s/.config",
             getenv("HOME") ? getenv("HOME") : ".");
  }
  for (int v = 3; v <= 4; v++) {
    char path[PATH_MAX + 32];
    snprintf(path, sizeof path, "%s/gtk-%d.0/settings.ini", base, v);
    if (v == 4 && access(path, F_OK) != 0) {
      continue; /* GTK 4 reads gsettings; its file only if there is one */
    }
    char *text = ctui_wm_ini_load(path);
    char *out = text ? ctui_wm_ini_set(text, "Settings", key, value) : NULL;
    if (out && strcmp(out, text) != 0) {
      ctui_wm_ini_save(path, out);
    }
    free(text);
    free(out);
  }
}

/* options: the installed themes, the one set added if it isn't */
static void look_opts(int k) {
  int n = 0;
  while (g_look.names[k][n]) {
    n++;
  }
  free(g_look.opts[k]);
  g_look.opts[k] = calloc((size_t)n + 2, sizeof *g_look.opts[k]);
  int m = 0, found = 0;
  for (int i = 0; i < n; i++) {
    g_look.opts[k][m++] = g_look.names[k][i];
    found |= strcmp(g_look.names[k][i], g_look.cur[k]) == 0;
  }
  if (!found && g_look.cur[k][0]) {
    g_look.opts[k][m++] = g_look.cur[k];
  }
  g_look.opt_count[k] = m;
}

static int opt_index(int k) {
  for (int i = 0; i < g_look.opt_count[k]; i++) {
    if (strcmp(g_look.opts[k][i], g_look.cur[k]) == 0) {
      return i;
    }
  }
  return 0;
}

void ctui_wm_settings_look_read(void) {
  g_look.have_gsettings = ctui_wm_settings_in_path("gsettings");
  static const CTUI_WM_LOOK_KIND kinds[3] = {
      CTUI_WM_LOOK_GTK, CTUI_WM_LOOK_ICONS, CTUI_WM_LOOK_CURSORS};
  static const char *const keys[3] = {"gtk-theme", "icon-theme",
                                      "cursor-theme"};
  for (int k = 0; k < 3; k++) {
    ctui_wm_look_free(g_look.names[k]);
    g_look.names[k] = ctui_wm_look_themes(kinds[k]);
    gget(keys[k], g_look.cur[k], sizeof g_look.cur[k]);
    look_opts(k);
  }
  char scheme[64], size[16];
  gget("color-scheme", scheme, sizeof scheme);
  gget("cursor-size", size, sizeof size);
  gget("font-name", g_look.font, sizeof g_look.font);
  gget("monospace-font-name", g_look.mono, sizeof g_look.mono);
  g_look.fe = (CTUI_ENTRY){.buf = g_look.font,
                           .cap = sizeof g_look.font,
                           .placeholder = "Cantarell 11",
                           .style = &g_sh.style};
  g_look.me = (CTUI_ENTRY){.buf = g_look.mono,
                           .cap = sizeof g_look.mono,
                           .placeholder = "Monospace 10",
                           .style = &g_sh.style};
  ctui_entry_set(&g_look.fe, g_look.font);
  ctui_entry_set(&g_look.me, g_look.mono);
  CTUI_FORM_ROW *r = g_look.rows;
  r[LK_H1] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = "Colours"};
  r[LK_STYLE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                .label = "Style",
                                .options = STYLES,
                                .option_count = 3};
  for (int i = 0; i < 3; i++) {
    if (strcmp(scheme, SCHEMES[i]) == 0) {
      r[LK_STYLE].value = i;
    }
  }
  r[LK_G1] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  r[LK_H2] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = "Themes"};
  const char *labels[3] = {"Apps (GTK)", "Icons", "Cursor"};
  for (int k = 0; k < 3; k++) {
    r[LK_GTK + k] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                    .label = labels[k],
                                    .options = g_look.opts[k],
                                    .option_count = g_look.opt_count[k],
                                    .value = opt_index(k),
                                    .disabled = g_look.opt_count[k] == 0};
  }
  int sz = atoi(size);
  r[LK_SIZE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_SLIDER,
                               .label = "Cursor size",
                               .min = 16,
                               .max = 96,
                               .step = 8,
                               .value = sz >= 16 && sz <= 96 ? sz : 24};
  r[LK_G2] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  r[LK_H3] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = "Fonts"};
  r[LK_FONT] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_ENTRY, .label = "Text", .entry = &g_look.fe};
  r[LK_MONO] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_ENTRY, .label = "Monospace", .entry = &g_look.me};
  if (!g_look.read) {
    g_look.form = (CTUI_FORM){.rows = g_look.rows,
                              .count = LK_ROWS,
                              .drag = -1,
                              .style = &g_sh.style};
    ctui_form_focus(&g_look.form, LK_STYLE);
  }
  g_look.read = 1;
  r[LK_STYLE].hint = "the portal's colour scheme: most apps switch at once";
  r[LK_GTK].hint = "GTK 3 apps: from their next start";
  r[LK_CURSOR].hint = "river's pointer at once, apps from their next start";
  r[LK_FONT].hint = "Enter sets it: \"Family Size\"";
}

/* the config's "wm" "cursor" and "cursor_size": river's pointer */
static char g_wm_cursor[128];
static int g_wm_cursor_size;

static char *wm_cursor_write(const char *text, char *err, size_t cap) {
  const char *p1[] = {"wm", "cursor", NULL};
  const char *p2[] = {"wm", "cursor_size", NULL};
  CTUI_WM_JSON v = {.type = CTUI_WM_JSON_STRING, .string = g_wm_cursor};
  CTUI_WM_JSON n = {.type = CTUI_WM_JSON_NUMBER, .number = g_wm_cursor_size};
  char *a = ctui_wm_jsonedit_set(text, p1, &v, err, cap);
  char *b = a ? ctui_wm_jsonedit_set(a, p2, &n, err, cap) : NULL;
  free(a);
  return b;
}

/* ~/.icons/default/index.theme: X11 apps' default cursor */
static void default_cursor(const char *theme) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/.icons/default/index.theme",
           getenv("HOME") ? getenv("HOME") : ".");
  char *text = ctui_wm_ini_load(path);
  char *out =
      text ? ctui_wm_ini_set(text, "Icon Theme", "Inherits", theme) : NULL;
  if (out && strcmp(out, text) != 0) {
    ctui_wm_ini_save(path, out);
  }
  free(text);
  free(out);
}

void ctui_wm_settings_look_changed(int row) {
  const CTUI_FORM_ROW *r = &g_look.rows[row];
  char q[300];
  int rc = 0;
  switch (row) {
  case LK_STYLE:
    ctui_wm_look_quote(SCHEMES[r->value], q, sizeof q);
    rc = gset("color-scheme", q);
    gtk_ini("gtk-application-prefer-dark-theme", r->value == 1   ? "true"
                                                 : r->value == 2 ? "false"
                                                                 : NULL);
    break;
  case LK_GTK:
  case LK_ICONS:
  case LK_CURSOR: {
    static const char *const keys[3] = {"gtk-theme", "icon-theme",
                                        "cursor-theme"};
    int k = row - LK_GTK;
    const char *name = g_look.opts[k][r->value];
    ctui_wm_look_quote(name, q, sizeof q);
    rc = gset(keys[k], q);
    gtk_ini(ctui_wm_look_ini_key(keys[k]), name);
    snprintf(g_look.cur[k], sizeof g_look.cur[k], "%s", name);
    if (row == LK_CURSOR) {
      default_cursor(name);
    }
    break;
  }
  case LK_SIZE:
    snprintf(q, sizeof q, "%d", r->value);
    rc = gset("cursor-size", q);
    gtk_ini("gtk-cursor-theme-size", q);
    break;
  case LK_FONT:
  case LK_MONO:
    ctui_wm_look_quote(r->entry->buf, q, sizeof q);
    rc = gset(row == LK_FONT ? "font-name" : "monospace-font-name", q);
    if (row == LK_FONT) {
      gtk_ini("gtk-font-name", r->entry->buf);
    }
    break;
  default:
    return;
  }
  if (row == LK_CURSOR || row == LK_SIZE) {
    /* river's pointer: through the config, the WM reloads it */
    snprintf(g_wm_cursor, sizeof g_wm_cursor, "%s",
             g_look.opts[2] && g_look.opt_count[2]
                 ? g_look.opts[2][g_look.rows[LK_CURSOR].value]
                 : "default");
    g_wm_cursor_size = g_look.rows[LK_SIZE].value;
    ctui_wm_settings_list_commit(wm_cursor_write);
  } else {
    ctui_wm_settings_status(rc != 0, rc == 0 ? "Set."
                                     : g_look.have_gsettings
                                         ? "gsettings refused it."
                                         : "No gsettings here: only GTK 3's "
                                           "settings.ini was written.");
  }
}

int ctui_wm_settings_look_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 'o' &&
      g_look.rows[g_look.form.focus].kind != CTUI_FORM_ENTRY) {
    const char *tools[] = {"nwg-look", "qt6ct", "qt5ct", NULL};
    for (int i = 0; tools[i]; i++) {
      if (ctui_wm_settings_in_path(tools[i]) &&
          ctui_wm_settings_spawn_detached(tools[i]) == 0) {
        ctui_wm_settings_status(0, "%s opened.", tools[i]);
        return 1;
      }
    }
    ctui_wm_settings_status(1, "None of nwg-look, qt6ct is installed.");
    return 1;
  }
  int what = ctui_form_key(&g_look.form, kp);
  int row = g_look.form.focus;
  if ((what == CTUI_FORM_CHANGED && g_look.rows[row].kind != CTUI_FORM_ENTRY) ||
      (what == CTUI_FORM_PRESSED && g_look.rows[row].kind == CTUI_FORM_ENTRY)) {
    ctui_wm_settings_look_changed(row);
  }
  return what != CTUI_FORM_NONE;
}

void ctui_wm_settings_look_free(void) {
  for (int k = 0; k < 3; k++) {
    ctui_wm_look_free(g_look.names[k]);
    free(g_look.opts[k]);
  }
}
