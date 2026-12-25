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

/* the value gsettings has for key, plain, into out ("" without it) */
static void gget(SETTINGS_UI *ui, const char *key, char *out, size_t cap) {
  out[0] = '\0';
  if (!ui->look.have_gsettings) {
    return;
  }

  char cmd[256];
  char line[256] = "";
  snprintf(cmd, sizeof cmd, "gsettings get " GSCHEMA " %s 2>/dev/null", key);
  FILE *file = popen(cmd, "r");

  if (file) {
    if (!fgets(line, sizeof line, file)) {
      line[0] = '\0';
    }

    pclose(file);
  }

  ctui_wm_look_unquote(line, out, cap);
}

/* gsettings set key to value (GVariant text): 0, or -1 */
static int gset(SETTINGS_UI *ui, const char *key, const char *value) {
  if (!ui->look.have_gsettings) {
    return -1;
  }

  const char *argv[] = {"gsettings", "set", GSCHEMA, key, value, NULL};
  return ctui_wm_spawn_run(argv, -1) == 0 ? 0 : -1;
}

/* GTK 3's settings.ini (and GTK 4's where it has one): key = value, NULL
 * removes it */
static void gtk_ini(const char *key, const char *value) {
  const char *x = getenv("XDG_CONFIG_HOME");
  char base[PATH_MAX];

  if (x && *x) {
    snprintf(base, sizeof base, "%s", x);
  }

  else {
    snprintf(base, sizeof base, "%s/.config",
             getenv("HOME") ? getenv("HOME") : ".");
  }

  for (int number = 3; number <= 4; number++) {
    char path[PATH_MAX + 32];
    snprintf(path, sizeof path, "%s/gtk-%d.0/settings.ini", base, number);

    if (number == 4 && access(path, F_OK) != 0) {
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
static void look_opts(SETTINGS_UI *ui, int slot) {
  int count = 0;
  while (ui->look.names[slot][count]) {
    count++;
  }

  free(ui->look.opts[slot]);
  ui->look.opts[slot] = calloc((size_t)count + 2, sizeof *ui->look.opts[slot]);
  int mode_at = 0;
  int found = 0;

  for (int i = 0; i < count; i++) {
    ui->look.opts[slot][mode_at++] = ui->look.names[slot][i];
    found |= strcmp(ui->look.names[slot][i], ui->look.cur[slot]) == 0;
  }

  if (!found && ui->look.cur[slot][0]) {
    ui->look.opts[slot][mode_at++] = ui->look.cur[slot];
  }

  ui->look.opt_count[slot] = mode_at;
}

static int opt_index(SETTINGS_UI *ui, int slot) {
  for (int i = 0; i < ui->look.opt_count[slot]; i++) {
    if (strcmp(ui->look.opts[slot][i], ui->look.cur[slot]) == 0) {
      return i;
    }
  }

  return 0;
}

void ctui_wm_settings_look_read(SETTINGS_UI *ui) {
  ui->look.have_gsettings = ctui_wm_settings_in_path("gsettings");
  static const CTUI_WM_LOOK_KIND kinds[3] = {
      CTUI_WM_LOOK_GTK, CTUI_WM_LOOK_ICONS, CTUI_WM_LOOK_CURSORS};
  static const char *const keys[3] = {"gtk-theme", "icon-theme",
                                      "cursor-theme"};

  for (int k = 0; k < 3; k++) {
    ctui_wm_look_free(ui->look.names[k]);
    ui->look.names[k] = ctui_wm_look_themes(kinds[k]);
    gget(ui, keys[k], ui->look.cur[k], sizeof ui->look.cur[k]);
    look_opts(ui, k);
  }

  char scheme[64];
  char size[16];

  gget(ui, "color-scheme", scheme, sizeof scheme);
  gget(ui, "cursor-size", size, sizeof size);
  gget(ui, "font-name", ui->look.font, sizeof ui->look.font);
  gget(ui, "monospace-font-name", ui->look.mono, sizeof ui->look.mono);
  ui->look.fe = (CTUI_ENTRY){.buf = ui->look.font,
                             .cap = sizeof ui->look.font,
                             .placeholder = "Cantarell 11",
                             .style = &ui->sh.style};
  ui->look.me = (CTUI_ENTRY){.buf = ui->look.mono,
                             .cap = sizeof ui->look.mono,
                             .placeholder = "Monospace 10",
                             .style = &ui->sh.style};
  ctui_entry_set(&ui->look.fe, ui->look.font);
  ctui_entry_set(&ui->look.me, ui->look.mono);
  CTUI_FORM_ROW *row = ui->look.rows;

  row[LK_H1] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = "Colours"};
  row[LK_STYLE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                  .label = "Style",
                                  .options = STYLES,
                                  .option_count = 3};

  for (int i = 0; i < 3; i++) {
    if (strcmp(scheme, SCHEMES[i]) == 0) {
      row[LK_STYLE].value = i;
    }
  }

  row[LK_G1] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  row[LK_H2] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = "Themes"};
  const char *labels[3] = {"Apps (GTK)", "Icons", "Cursor"};

  for (int k = 0; k < 3; k++) {
    row[LK_GTK + k] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                      .label = labels[k],
                                      .options = ui->look.opts[k],
                                      .option_count = ui->look.opt_count[k],
                                      .value = opt_index(ui, k),
                                      .disabled = ui->look.opt_count[k] == 0};
  }

  int number = atoi(size);
  row[LK_SIZE] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_SLIDER,
                      .label = "Cursor size",
                      .min = 16,
                      .max = 96,
                      .step = 8,
                      .value = number >= 16 && number <= 96 ? number : 24};
  row[LK_G2] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  row[LK_H3] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = "Fonts"};
  row[LK_FONT] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_ENTRY, .label = "Text", .entry = &ui->look.fe};
  row[LK_MONO] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_ENTRY, .label = "Monospace", .entry = &ui->look.me};

  if (!ui->look.read) {
    ui->look.form = (CTUI_FORM){.rows = ui->look.rows,
                                .count = LK_ROWS,
                                .drag = -1,
                                .style = &ui->sh.style};
    ctui_form_focus(&ui->look.form, LK_STYLE);
  }

  ui->look.read = 1;
  row[LK_STYLE].hint = "the portal's colour scheme: most apps switch at once";
  row[LK_GTK].hint = "GTK 3 apps: from their next start";
  row[LK_CURSOR].hint = "river's pointer at once, apps from their next start";
  row[LK_FONT].hint = "Enter sets it: \"Family Size\"";
}

/* the config's "wm" "cursor" and "cursor_size": river's pointer */

static char *wm_cursor_write(SETTINGS_UI *ui, const char *text, char *err,
                             size_t cap) {
  const char *theme_path[] = {"wm", "cursor", NULL};
  const char *size_path[] = {"wm", "cursor_size", NULL};
  CTUI_JSON value = {.type = CTUI_JSON_STRING, .string = ui->wm_cursor};
  CTUI_JSON size_json = {.type = CTUI_JSON_NUMBER,
                         .number = ui->wm_cursor_size};
  char *with_theme = ctui_wm_jsonedit_set(text, theme_path, &value, err, cap);
  char *with_size = with_theme ? ctui_wm_jsonedit_set(with_theme, size_path,
                                                      &size_json, err, cap)
                               : NULL;

  free(with_theme);
  return with_size;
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

void ctui_wm_settings_look_changed(SETTINGS_UI *ui, int row) {
  const CTUI_FORM_ROW *form_row = &ui->look.rows[row];
  char query[300];
  int rc = 0;

  switch (row) {
  case LK_STYLE:
    ctui_wm_look_quote(SCHEMES[form_row->value], query, sizeof query);
    rc = gset(ui, "color-scheme", query);
    gtk_ini("gtk-application-prefer-dark-theme", form_row->value == 1 ? "true"
                                                 : form_row->value == 2
                                                     ? "false"
                                                     : NULL);
    break;
  case LK_GTK:
  case LK_ICONS:
  case LK_CURSOR: {
    static const char *const keys[3] = {"gtk-theme", "icon-theme",
                                        "cursor-theme"};
    int slot = row - LK_GTK;
    const char *name = ui->look.opts[slot][form_row->value];

    ctui_wm_look_quote(name, query, sizeof query);
    rc = gset(ui, keys[slot], query);
    gtk_ini(ctui_wm_look_ini_key(keys[slot]), name);
    snprintf(ui->look.cur[slot], sizeof ui->look.cur[slot], "%s", name);

    if (row == LK_CURSOR) {
      default_cursor(name);
    }

    break;
  }

  case LK_SIZE:
    snprintf(query, sizeof query, "%d", form_row->value);
    rc = gset(ui, "cursor-size", query);
    gtk_ini("gtk-cursor-theme-size", query);
    break;
  case LK_FONT:
  case LK_MONO:
    ctui_wm_look_quote(form_row->entry->buf, query, sizeof query);
    rc = gset(ui, row == LK_FONT ? "font-name" : "monospace-font-name", query);

    if (row == LK_FONT) {
      gtk_ini("gtk-font-name", form_row->entry->buf);
    }

    break;
  default:
    return;
  }

  if (row == LK_CURSOR || row == LK_SIZE) {
    /* river's pointer: through the config, the WM reloads it */
    snprintf(ui->wm_cursor, sizeof ui->wm_cursor, "%s",
             ui->look.opts[2] && ui->look.opt_count[2]
                 ? ui->look.opts[2][ui->look.rows[LK_CURSOR].value]
                 : "default");
    ui->wm_cursor_size = ui->look.rows[LK_SIZE].value;
    ctui_wm_settings_list_commit(ui, wm_cursor_write);
  }

  else {
    ctui_wm_settings_status(ui, rc != 0,
                            rc == 0 ? "Set."
                            : ui->look.have_gsettings
                                ? "gsettings refused it."
                                : "No gsettings here: only GTK 3's "
                                  "settings.ini was written.");
  }
}

int ctui_wm_settings_look_key(SETTINGS_UI *ui,
                              const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (keypress->type == CTUI_KEY_CHAR && keypress->ch == 'o' &&
      ui->look.rows[ui->look.form.focus].kind != CTUI_FORM_ENTRY) {
    const char *tools[] = {"nwg-look", "qt6ct", "qt5ct", NULL};
    for (int i = 0; tools[i]; i++) {
      if (ctui_wm_settings_in_path(tools[i]) &&
          ctui_wm_settings_spawn_detached(tools[i]) == 0) {
        ctui_wm_settings_status(ui, 0, "%s opened.", tools[i]);
        return 1;
      }
    }

    ctui_wm_settings_status(ui, 1, "None of nwg-look, qt6ct is installed.");
    return 1;
  }

  int what = ctui_form_key(&ui->look.form, keypress);
  int row = ui->look.form.focus;

  if ((what == CTUI_FORM_CHANGED &&
       ui->look.rows[row].kind != CTUI_FORM_ENTRY) ||
      (what == CTUI_FORM_PRESSED &&
       ui->look.rows[row].kind == CTUI_FORM_ENTRY)) {
    ctui_wm_settings_look_changed(ui, row);
  }

  return what != CTUI_FORM_NONE;
}

void ctui_wm_settings_look_free(SETTINGS_UI *ui) {
  for (int k = 0; k < 3; k++) {
    ctui_wm_look_free(ui->look.names[k]);
    free(ui->look.opts[k]);
  }
}
