/* The launcher without a screen or a supervisor: desktop entries (parsing,
 * the XDG precedence, Exec field codes), Tier 1 completion against a
 * scratch $HOME/$PATH/applications dir, Tab/Enter, the history and its
 * file, the popup widget, pinned apps in the tasks row, the KWin bridge's
 * place command and the "launcher" config. The live parts (spawning,
 * tabs, placing a real window) are checked on DP-1, see HISTORY.md. */
/* strdup/mkdtemp/setenv are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "base/config.h"
#include "compositor/kwin.h"
#include "launcher/launcher.h"
#include "look/icon.h"
#include "widgets/launchview.h"
#include "widgets/winlist.h"
#include "xdg/apps.h"

#include "drawn_fixture.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_dir[] = "/tmp/ctui-wm-launcher-XXXXXX";

static void write_file(const char *rel, const char *text, int mode) {
  char path[4096];
  snprintf(path, sizeof path, "%s/%s", g_dir, rel);
  FILE *file = fopen(path, "w");

  if (file) {
    fputs(text, file);
    fclose(file);
  }

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }

  chmod(path, (mode_t)mode);
}

static void make_dir(const char *rel) {
  char path[4096];
  snprintf(path, sizeof path, "%s/%s", g_dir, rel);
  mkdir(path, 0700);
}

static int argv_is(char **argv, const char *const *want) {
  int i = 0;
  for (; argv && argv[i] && want[i]; i++) {
    if (strcmp(argv[i], want[i]) != 0) {
      return 0;
    }
  }

  return argv && !argv[i] && !want[i];
}

static char **exec_argv(const char *exec, const char *icon) {
  CTUI_WM_APP app = {.id = "t.desktop",
                     .path = "/x/t.desktop",
                     .name = "Test App",
                     .exec = (char *)exec,
                     .icon = (char *)icon};
  return ctui_wm_apps_argv(&app);
}

static int cand_index(const CTUI_WM_LAUNCHER *launcher, const char *label) {
  for (int i = 0; i < launcher->cand_count; i++) {
    if (strcmp(launcher->cands[i].label, label) == 0) {
      return i;
    }
  }

  return -1;
}

static const CTUI_CELL *cell_at(const CTUI_SCREEN *screen, int row, int col) {
  return &screen->cells[row * screen->cols + col];
}

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static CTUI_SCREEN *render_lv(CTUI_WM_LAUNCHVIEW *view, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget = ctui_widget_make(0, 0, 0, 0, view,
                                        ctui_wm_launchview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);

  return screen;
}

static int type(CTUI_WM_LAUNCHVIEW *view, const char *text) {
  char out[4200];
  int what = 0;

  for (const char *cur = text; *cur; cur++) {
    CTUI_KEYPRESS_EVENT_DATA keypress = {.type = CTUI_KEY_CHAR,
                                         .ch = (uint8_t)*cur};
    what |= ctui_wm_launchview_key(view, &keypress, out, sizeof out);
  }

  return what;
}

static int press(CTUI_WM_LAUNCHVIEW *view, CTUI_KEYTYPE key_type, unsigned mods,
                 char *out, size_t cap) {
  CTUI_KEYPRESS_EVENT_DATA keypress = {.type = key_type, .mods = mods};
  out[0] = '\0';
  return ctui_wm_launchview_key(view, &keypress, out, cap);
}

static void test_parse(void) {
  CTUI_WM_APP app;
  int rc = ctui_wm_apps_parse(&app,
                              "# a comment\n"
                              "[Desktop Entry]\n"
                              "Type=Application\n"
                              "Name=Files\n"
                              "Name[de]=Dateien\n"
                              "Name[en_GB]=Files (GB)\n"
                              "GenericName=File Manager\n"
                              "Keywords=folder;explorer;\n"
                              "Exec=nautilus --new-window %U\n"
                              "Icon=org.gnome.Nautilus\n"
                              "StartupWMClass=org.gnome.Nautilus\n"
                              "Terminal=false\n"
                              "[Desktop Action new]\n"
                              "Name=New Window\n"
                              "Exec=nope\n",
                              "en_GB", "KDE");

  CTUI_TEST_ASSERT(rc == 0 && strcmp(app.name, "Files (GB)") == 0 &&
                       strcmp(app.generic, "File Manager") == 0 &&
                       strcmp(app.keywords, "folder;explorer;") == 0 &&
                       strcmp(app.exec, "nautilus --new-window %U") == 0 &&
                       strcmp(app.wmclass, "org.gnome.Nautilus") == 0 &&
                       !app.terminal && !app.hidden,
                   "an entry parses: the ll_CC name wins");
  CTUI_TEST_ASSERT(app.action_count == 0,
                   "an action group Actions= doesn't list is ignored");
  ctui_wm_app_free(&app);
  rc = ctui_wm_apps_parse(&app,
                          "[Desktop Entry]\nType=Application\nName=Zen\n"
                          "Exec=zen %u\nIcon=zen\n"
                          "Actions=new-private-window;broken;new-window;\n"
                          "[Desktop Action new-window]\n"
                          "Name=New Window\nName[de]=Neues Fenster\n"
                          "Exec=zen --new-window %u\n"
                          "[Desktop Action broken]\nName=No Exec\n"
                          "[Desktop Action new-private-window]\n"
                          "Name=New Private Window\n"
                          "Exec=zen --private-window %u --class %c\n"
                          "Icon=private\n",
                          "de_DE", "");
  CTUI_TEST_ASSERT(
      rc == 0 && app.action_count == 2 &&
          strcmp(app.actions[0].id, "new-private-window") == 0 &&
          strcmp(app.actions[0].icon, "private") == 0 &&
          strcmp(app.actions[1].name, "Neues Fenster") == 0 &&
          strcmp(app.actions[1].exec, "zen --new-window %u") == 0 &&
          !*app.actions[1].icon,
      "actions in Actions= order, localized, without Exec left out");
  char **argv = ctui_wm_apps_action_argv(&app, 0);

  CTUI_TEST_ASSERT(argv_is(argv, (const char *[]){"zen", "--private-window",
                                                  "--class", "Zen", NULL}) &&
                       !ctui_wm_apps_action_argv(&app, 2),
                   "an action's argv takes the app's field codes");
  ctui_wm_apps_argv_free(argv);
  ctui_wm_app_free(&app);
  rc = ctui_wm_apps_parse(&app,
                          "[Desktop Entry]\nType=Application\nName=Files\n"
                          "Name[de]=Dateien\nExec=x\n",
                          "de_AT", "");
  CTUI_TEST_ASSERT(rc == 0 && strcmp(app.name, "Dateien") == 0,
                   "the language alone (de for de_AT) beats no suffix");
  ctui_wm_app_free(&app);
  rc = ctui_wm_apps_parse(&app,
                          "[Desktop Entry]\nType=Application\nName=Htop\n"
                          "Exec=htop\nTerminal=true\nNoDisplay=true\n",
                          "", "KDE");
  CTUI_TEST_ASSERT(rc == 0 && app.terminal && app.hidden,
                   "Terminal and NoDisplay are read");
  ctui_wm_app_free(&app);
  rc = ctui_wm_apps_parse(&app,
                          "[Desktop Entry]\nType=Application\nName=G\n"
                          "Exec=g\nOnlyShowIn=GNOME;Unity;\n",
                          "", "KDE");
  int only = rc == 0 && app.hidden;

  ctui_wm_app_free(&app);
  rc = ctui_wm_apps_parse(&app,
                          "[Desktop Entry]\nType=Application\nName=G\n"
                          "Exec=g\nNotShowIn=KDE;\n",
                          "", "ubuntu:KDE");
  CTUI_TEST_ASSERT(only && rc == 0 && app.hidden,
                   "OnlyShowIn without our desktop / NotShowIn with it hide");
  ctui_wm_app_free(&app);
  rc = ctui_wm_apps_parse(&app,
                          "[Desktop Entry]\nType=Application\nName=T\n"
                          "Exec=t\nTryExec=/nonexistent/ctui-wm-nope\n",
                          "", "");
  CTUI_TEST_ASSERT(rc == 0 && app.hidden, "a missing TryExec hides it");
  ctui_wm_app_free(&app);
  CTUI_TEST_ASSERT(
      ctui_wm_apps_parse(&app, "[Desktop Entry]\nType=Link\nName=L\nURL=x\n",
                         "", "") == -1 &&
          ctui_wm_apps_parse(&app,
                             "[Desktop Entry]\nType=Application\n"
                             "Name=N\n",
                             "", "") == -1 &&
          ctui_wm_apps_parse(&app, "Name=N\nExec=x\n", "", "") == -1,
      "links, entries without Exec and files without the group aren't apps");
  CTUI_TEST_ASSERT(
      ctui_wm_apps_parse(&app, "[Desktop Entry]\nHidden=true\n", "", "") == 1,
      "Hidden=true is a deleted entry");
  rc = ctui_wm_apps_parse(&app,
                          "[Desktop Entry]\r\nType=Application\r\n"
                          "Name=A\\sB\r\nExec=x\r\n",
                          "", "");
  CTUI_TEST_ASSERT(rc == 0 && strcmp(app.name, "A B") == 0,
                   "CRLF lines and the \\s escape");
  ctui_wm_app_free(&app);
}

static void test_exec(void) {
  char **values = exec_argv("nautilus --new-window %U", "");
  CTUI_TEST_ASSERT(
      argv_is(values, (const char *[]){"nautilus", "--new-window", NULL}),
      "%%U alone is dropped");
  ctui_wm_apps_argv_free(values);
  values =
      exec_argv("app --file=%f \"two words\" %% \"a \\\"q\\\" \\\\ b\"", "");
  CTUI_TEST_ASSERT(
      argv_is(values, (const char *[]){"app", "--file=", "two words", "%",
                                       "a \"q\" \\ b", NULL}),
      "codes inside a word, quotes, %%%% and quoted escapes");
  ctui_wm_apps_argv_free(values);
  values = exec_argv("app %i --name %c --desktop %k \"\"", "appicon");
  CTUI_TEST_ASSERT(
      argv_is(values,
              (const char *[]){"app", "--icon", "appicon", "--name", "Test App",
                               "--desktop", "/x/t.desktop", "", NULL}),
      "%%i, %%c, %%k and an empty quoted argument");
  ctui_wm_apps_argv_free(values);
  values = exec_argv("app %i", "");
  CTUI_TEST_ASSERT(argv_is(values, (const char *[]){"app", NULL}),
                   "%%i without an Icon is dropped");
  ctui_wm_apps_argv_free(values);
  CTUI_TEST_ASSERT(exec_argv("app \"open", "") == NULL,
                   "an unbalanced quote doesn't parse");
}

static void test_scan(CTUI_WM_APPS *apps) {
  make_dir("user");
  make_dir("sys");
  make_dir("sys/kde4");
  write_file("sys/files.desktop",
             "[Desktop Entry]\nType=Application\nName=Files\n"
             "GenericName=File Manager\nKeywords=folder;explorer;\n"
             "Exec=nautilus --new-window %U\nIcon=folder\n"
             "StartupWMClass=org.gnome.Nautilus\n",
             0644);
  write_file("sys/gone.desktop",
             "[Desktop Entry]\nType=Application\nName=Gone\nExec=gone\n", 0644);
  write_file("user/gone.desktop", "[Desktop Entry]\nHidden=true\n", 0644);
  write_file("sys/browser.desktop",
             "[Desktop Entry]\nType=Application\nName=Old Browser\n"
             "Exec=browser\n",
             0644);
  write_file("user/browser.desktop",
             "[Desktop Entry]\nType=Application\nName=Zen Browser\n"
             "GenericName=Web Browser\nExec=/opt/zen/zen %u\n",
             0644);
  write_file("sys/kde4/okular.desktop",
             "[Desktop Entry]\nType=Application\nName=Okular\n"
             "Exec=okular %U\n",
             0644);
  write_file("sys/htop.desktop",
             "[Desktop Entry]\nType=Application\nName=Htop\n"
             "GenericName=Process Viewer\nExec=htop\nTerminal=true\n",
             0644);
  write_file("sys/secret.desktop",
             "[Desktop Entry]\nType=Application\nName=Firewall Helper\n"
             "Exec=fwhelper\nNoDisplay=true\n",
             0644);
  write_file("sys/firewall.desktop",
             "[Desktop Entry]\nType=Application\nName=Firewall\n"
             "Exec=firewall-config\n",
             0644);
  write_file("sys/notes.txt", "not an entry", 0644);
  char user[4200];
  char sys[4200];

  snprintf(user, sizeof user, "%s/user", g_dir);
  snprintf(sys, sizeof sys, "%s/sys", g_dir);
  const char *dirs[] = {user, sys, NULL};

  ctui_wm_apps_scan(apps, dirs);

  CTUI_TEST_ASSERT(apps->count == 6, "6 apps indexed (got %d)", apps->count);
  CTUI_TEST_ASSERT(ctui_wm_apps_find(apps, "gone.desktop") == NULL,
                   "a Hidden=true user copy deletes the system entry");
  const CTUI_WM_APP *app = ctui_wm_apps_find(apps, "browser");

  CTUI_TEST_ASSERT(app && strcmp(app->name, "Zen Browser") == 0,
                   "the user's copy wins; found without \".desktop\" too");
  CTUI_TEST_ASSERT(ctui_wm_apps_find(apps, "kde4-okular.desktop") != NULL,
                   "a subdir's entries get dir-prefixed ids");
  CTUI_TEST_ASSERT(
      strcmp(apps->apps[0].name, "Files") == 0 &&
          strcmp(apps->apps[apps->count - 1].name, "Zen Browser") == 0,
      "sorted by name");
  const CTUI_WM_APP *files_app = ctui_wm_apps_find(apps, "files.desktop");

  CTUI_TEST_ASSERT(files_app && ctui_wm_apps_owns(files_app, "files", "") &&
                       ctui_wm_apps_owns(files_app, "", "org.gnome.nautilus") &&
                       !ctui_wm_apps_owns(files_app, "nautilus", "Nautilus"),
                   "a window belongs by desktop file name or WM class");
  CTUI_TEST_ASSERT(ctui_wm_apps_owns(app, "", "BROWSER"),
                   "or by a class matching the id");

  /* only some ids, read directly (the dial's pinned apps, first frame) */
  CTUI_WM_APPS few = {0};
  const char *ids[] = {"browser", "gone.desktop", "htop.desktop", "nope"};
  ctui_wm_apps_scan_ids(&few, dirs, ids, 4);
  const CTUI_WM_APP *few_browser = ctui_wm_apps_find(&few, "browser.desktop");

  CTUI_TEST_ASSERT(few.count == 2 && few_browser &&
                       strcmp(few_browser->name, "Zen Browser") == 0 &&
                       ctui_wm_apps_find(&few, "htop") &&
                       !ctui_wm_apps_find(&few, "gone") &&
                       !ctui_wm_apps_find(&few, "files"),
                   "scan_ids: only those ids, the user's copy first, a "
                   "Hidden=true one deleting, a missing one skipped (%d)",
                   few.count);
  ctui_wm_apps_scan_ids(&few, dirs, ids, 0);
  CTUI_TEST_ASSERT(few.count == 0 && !few.apps, "no ids: nothing read");
  ctui_wm_apps_free(&few);
}

static void test_complete(CTUI_WM_LAUNCHER *launcher) {
  make_dir("bin");
  write_file("bin/htop", "#!/bin/sh\n", 0755);
  write_file("bin/firefox", "#!/bin/sh\n", 0755);
  write_file("bin/fire-starter", "#!/bin/sh\n", 0755);
  write_file("bin/readme", "not executable", 0644);
  make_dir("bin/firedir");
  char bin[4200];
  char path[8500];

  snprintf(bin, sizeof bin, "%s/bin", g_dir);
  snprintf(path, sizeof path, "%s:%s:/nonexistent", bin, bin);
  ctui_wm_launcher_scan_path(launcher, path);
  CTUI_TEST_ASSERT(launcher->exec_count == 3 &&
                       strcmp(launcher->execs[0], "fire-starter") == 0,
                   "$PATH: executable files only, sorted, no duplicates");

  make_dir("home");
  make_dir("home/Projects");
  make_dir("home/Pictures");
  make_dir("home/My Docs");
  make_dir("home/.config");
  make_dir("home/Music");
  make_dir("home/Musicals");
  write_file("home/Pitch.txt", "x", 0644);
  write_file("home/Projects/run.sh", "#!/bin/sh\n", 0755);
  write_file("home/projects-notes", "x", 0644);
  static char home[4200];

  snprintf(home, sizeof home, "%s/home", g_dir);
  launcher->home = home;
  launcher->now = 1000000;

  ctui_wm_launcher_complete(launcher, "fire");
  CTUI_TEST_ASSERT(!launcher->arg_mode && launcher->cand_count == 3 &&
                       strcmp(launcher->cands[0].label, "Firewall") == 0 &&
                       launcher->cands[0].kind == CTUI_WM_CAND_APP &&
                       cand_index(launcher, "Firewall Helper") < 0,
                   "a name-prefix app first; NoDisplay ones not offered");
  CTUI_TEST_ASSERT(strcmp(launcher->cands[1].label, "fire-starter") == 0 &&
                       strcmp(launcher->cands[1].insert, "fire-starter ") ==
                           0 &&
                       launcher->cands[1].kind == CTUI_WM_CAND_EXEC,
                   "then $PATH commands (completing with a space)");
  ctui_wm_launcher_complete(launcher, "htop");
  CTUI_TEST_ASSERT(launcher->cand_count == 2 &&
                       strcmp(launcher->cands[0].label, "Htop") == 0 &&
                       strcmp(launcher->cands[1].label, "htop") == 0,
                   "the app, then the exact command");
  ctui_wm_launcher_complete(launcher, "naut");
  CTUI_TEST_ASSERT(launcher->cand_count == 1 &&
                       strcmp(launcher->cands[0].label, "Files") == 0,
                   "apps match by their Exec's program too");
  ctui_wm_launcher_complete(launcher, "EXPLOR");
  CTUI_TEST_ASSERT(launcher->cand_count == 1 &&
                       strcmp(launcher->cands[0].label, "Files") == 0,
                   "and by keywords, ignoring case");
  ctui_wm_launcher_complete(launcher, "brow");
  CTUI_TEST_ASSERT(launcher->cand_count == 1 &&
                       strcmp(launcher->cands[0].label, "Zen Browser") == 0,
                   "a word inside the name");

  /* history: frecency reorders within a tier, lines are offered */
  ctui_wm_launcher_hist_add(launcher, 0, "firefox --private-window",
                            launcher->now - 60);
  ctui_wm_launcher_hist_add(launcher, 0, "firefox --private-window",
                            launcher->now - 50);
  ctui_wm_launcher_hist_add(launcher, 1, "kde4-okular.desktop",
                            launcher->now - 40);
  ctui_wm_launcher_complete(launcher, "fire");
  int line = cand_index(launcher, "firefox --private-window");

  CTUI_TEST_ASSERT(line == 1 && launcher->cands[line].kind == CTUI_WM_CAND_LINE,
                   "a history line starting with the input ranks above "
                   "commands");
  ctui_wm_launcher_complete(launcher, "");
  CTUI_TEST_ASSERT(
      launcher->cand_count == 2 &&
          strcmp(launcher->cands[0].label, "firefox --private-window") == 0 &&
          strcmp(launcher->cands[1].label, "Okular") == 0,
      "an empty line lists the history, most used first");

  /* paths */
  ctui_wm_launcher_complete(launcher, "~/P");
  CTUI_TEST_ASSERT(!launcher->arg_mode && launcher->cand_count == 3 &&
                       strcmp(launcher->cands[0].label, "Pictures/") == 0 &&
                       strcmp(launcher->cands[0].insert, "~/Pictures/") == 0 &&
                       cand_index(launcher, "projects-notes") < 0,
                   "~/P: exact-case matches only when there are some");
  ctui_wm_launcher_complete(launcher, "~/pro");
  CTUI_TEST_ASSERT(launcher->cand_count == 1 &&
                       strcmp(launcher->cands[0].label, "projects-notes") == 0,
                   "(projects-notes is the one exact-case match)");
  ctui_wm_launcher_complete(launcher, "~/PRO");
  CTUI_TEST_ASSERT(launcher->cand_count == 2,
                   "no exact-case match: case-insensitive ones");
  ctui_wm_launcher_complete(launcher, "~/");
  CTUI_TEST_ASSERT(cand_index(launcher, ".config/") < 0 &&
                       cand_index(launcher, "My Docs/") >= 0,
                   "dotfiles only when the name starts with a dot");
  ctui_wm_launcher_complete(launcher, "~/.c");
  CTUI_TEST_ASSERT(launcher->cand_count == 1 &&
                       strcmp(launcher->cands[0].label, ".config/") == 0,
                   "... like this");
  ctui_wm_launcher_complete(launcher, "ls ~/My");
  CTUI_TEST_ASSERT(launcher->arg_mode && launcher->cand_count == 1 &&
                       strcmp(launcher->cands[0].insert, "ls ~/My\\ Docs/") ==
                           0,
                   "an argument completes as a path, spaces escaped");
  ctui_wm_launcher_complete(launcher, "cat Proj");
  CTUI_TEST_ASSERT(launcher->cand_count == 1 &&
                       strcmp(launcher->cands[0].insert, "cat Projects/") == 0,
                   "relative paths are against $HOME");
  ctui_wm_launcher_complete(launcher, "cat Pitch");
  CTUI_TEST_ASSERT(launcher->cand_count == 1 &&
                       strcmp(launcher->cands[0].insert, "cat Pitch.txt ") == 0,
                   "a file as an argument completes with a space");
  write_file("home/Pitch\rid\x02\x02", "x", 0644);
  ctui_wm_launcher_complete(launcher, "cat Pitch");
  CTUI_TEST_ASSERT(launcher->cand_count == 1 &&
                       strcmp(launcher->cands[0].insert, "cat Pitch.txt ") == 0,
                   "a name with control bytes isn't offered (they'd reach "
                   "zsh as keystrokes)");
  ctui_wm_launcher_complete(launcher, "cat My\\ Docs/../Pi");
  CTUI_TEST_ASSERT(
      launcher->cand_count == 2 &&
          strcmp(launcher->cands[0].insert, "cat My\\ Docs/../Pictures/") == 0,
      "an escaped space in the typed dir is understood");
  ctui_wm_launcher_complete(launcher, "firefox ");
  CTUI_TEST_ASSERT(launcher->arg_mode && launcher->cand_count == 1 &&
                       launcher->cands[0].kind == CTUI_WM_CAND_LINE,
                   "after a space: earlier lines starting with the input");

  /* Tab */
  char out[4096];
  ctui_wm_launcher_complete(launcher, "~/Mu");
  CTUI_TEST_ASSERT(
      ctui_wm_launcher_tab(launcher, "~/Mu", -1, out, sizeof out) &&
          strcmp(out, "~/Music") == 0,
      "Tab with nothing selected: the common part (\"%s\")", out);
  ctui_wm_launcher_complete(launcher, "~/P");
  CTUI_TEST_ASSERT(!ctui_wm_launcher_tab(launcher, "~/P", -1, out, sizeof out),
                   "no longer common part: nothing changes");
  CTUI_TEST_ASSERT(ctui_wm_launcher_tab(launcher, "~/P", 1, out, sizeof out) &&
                       strcmp(out, launcher->cands[1].insert) == 0,
                   "Tab on a selection takes it (\"%s\")", out);

  /* Enter */
  char arg[4096];
  ctui_wm_launcher_complete(launcher, "fire");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(launcher, "fire", 0, arg,
                                           sizeof arg) == CTUI_WM_RUN_APP &&
                       strcmp(arg, "firewall.desktop") == 0,
                   "Enter on an app starts it by id");
  int starter = cand_index(launcher, "fire-starter");

  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(launcher, "fire", starter, arg,
                                           sizeof arg) == CTUI_WM_RUN_LINE &&
                       strcmp(arg, "fire-starter") == 0,
                   "on a command runs it");
  ctui_wm_launcher_complete(launcher, "~/Pro");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(launcher, "~/Pro", 0, arg,
                                           sizeof arg) == CTUI_WM_RUN_OPEN &&
                       strcmp(arg + strlen(home), "/Projects") == 0 &&
                       strncmp(arg, home, strlen(home)) == 0,
                   "on a dir opens it (absolute, no trailing slash)");
  ctui_wm_launcher_complete(launcher, "~/Projects/r");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(launcher, "~/Projects/r", 0, arg,
                                           sizeof arg) == CTUI_WM_RUN_LINE &&
                       strcmp(arg, "~/Projects/run.sh") == 0,
                   "on an executable file runs it");
  ctui_wm_launcher_complete(launcher, "ls -la ~/Pro");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(launcher, "  ls -la ~/Pro ", -1, arg,
                                           sizeof arg) == CTUI_WM_RUN_LINE &&
                       strcmp(arg, "ls -la ~/Pro") == 0,
                   "nothing selected: the line as typed, trimmed");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(launcher, "echo a\\ ", -1, arg,
                                           sizeof arg) == CTUI_WM_RUN_LINE &&
                       strcmp(arg, "echo a\\ ") == 0,
                   "an escaped trailing space stays");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(launcher, "   ", -1, arg,
                                           sizeof arg) == CTUI_WM_RUN_NONE,
                   "a blank line runs nothing");

  char esc[256];
  char raw[256];

  ctui_wm_launcher_escape("~/a b&c~", esc, sizeof esc);
  ctui_wm_launcher_unescape(esc, raw, sizeof raw);
  CTUI_TEST_ASSERT(strcmp(esc, "~/a\\ b\\&c\\~") == 0 &&
                       strcmp(raw, "~/a b&c~") == 0,
                   "escaping keeps a leading ~ and round-trips");
}

/* searches (sites.h, i6a): `!KEY q`, `? q`, `KEY q` when KEY is no
 * command; a KEY that is one only offers it; the history's `!KEY q` */
static void test_search(CTUI_WM_LAUNCHER *launcher) {
  char err[128];
  ctui_wm_sites_merge(
      &launcher->sites,
      "{\"default\": \"ddg\", \"sites\": {"
      "\"ddg\": {\"name\": \"DDG\", \"url\": \"https://d.example/?q={q}\"},"
      "\"gh\": {\"name\": \"GitHub\", \"url\": \"https://gh.example/?q={q}\","
      " \"home\": \"https://gh.example/\", \"aliases\": [\"git\"]},"
      "\"htop\": {\"name\": \"Htop\", \"url\": \"https://h.example/{q}\"},"
      "\"evil\": {\"name\": \"Evil\", \"url\": \"file:///etc/{q}\"}}}",
      0, err, sizeof err);
  char arg[4096];
  char url[4096];
  char canon[512];
  const CTUI_WM_SITE *site = NULL;

  CTUI_TEST_ASSERT(
      ctui_wm_launcher_search(launcher, "  gh  two words ", &site, url,
                              sizeof url, canon, sizeof canon) == 2 &&
          strcmp(url, "https://gh.example/?q=two%20words") == 0 &&
          strcmp(canon, "!gh two words") == 0 &&
          strcmp(site->name, "GitHub") == 0,
      "`gh two words`: a search, kept as `!gh two words` (%s)", canon);
  CTUI_TEST_ASSERT(
      ctui_wm_launcher_search(launcher, "htop x", NULL, url, sizeof url, canon,
                              sizeof canon) == 1 &&
          ctui_wm_launcher_search(launcher, "!htop x", NULL, url, sizeof url,
                                  canon, sizeof canon) == 2,
      "a key that is a command too: only with !");
  CTUI_TEST_ASSERT(ctui_wm_launcher_search(launcher, "? what is", NULL, url,
                                           sizeof url, canon,
                                           sizeof canon) == 2 &&
                       strcmp(url, "https://d.example/?q=what%20is") == 0 &&
                       strcmp(canon, "? what is") == 0,
                   "`? q`: the default site");
  CTUI_TEST_ASSERT(
      ctui_wm_launcher_search(launcher, "gh", NULL, url, sizeof url, canon,
                              sizeof canon) == 0 &&
          ctui_wm_launcher_search(launcher, "nope x", NULL, url, sizeof url,
                                  canon, sizeof canon) == 0 &&
          ctui_wm_launcher_search(launcher, "?x", NULL, url, sizeof url, canon,
                                  sizeof canon) == 0,
      "not searches: a bare key, an unknown one, `?x`");
  CTUI_TEST_ASSERT(
      ctui_wm_launcher_search(launcher, "!GIT", NULL, url, sizeof url, canon,
                              sizeof canon) == 2 &&
          strcmp(url, "https://gh.example/") == 0 && strcmp(canon, "!gh") == 0,
      "`!GIT`: an alias in any case, no query = the home");

  ctui_wm_launcher_complete(launcher, "gh ctui");
  CTUI_TEST_ASSERT(launcher->arg_mode && launcher->presel == 0 &&
                       launcher->cands[0].kind == CTUI_WM_CAND_SITE &&
                       strcmp(launcher->cands[0].label, "GitHub: ctui") == 0,
                   "the search first and preselected");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(launcher, "gh ctui", -1, arg,
                                           sizeof arg) == CTUI_WM_RUN_SEARCH &&
                       strcmp(arg, "!gh ctui") == 0,
                   "Enter on the line as typed: the search");
  ctui_wm_launcher_complete(launcher, "htop -d 5");
  CTUI_TEST_ASSERT(launcher->presel == -1 && launcher->cand_count >= 1 &&
                       launcher->cands[0].kind == CTUI_WM_CAND_SITE,
                   "a command's key: the search offered, not preselected");
  CTUI_TEST_ASSERT(
      ctui_wm_launcher_accept(launcher, "htop -d 5", -1, arg, sizeof arg) ==
              CTUI_WM_RUN_LINE &&
          ctui_wm_launcher_accept(launcher, "htop -d 5", 0, arg, sizeof arg) ==
              CTUI_WM_RUN_SEARCH &&
          strcmp(arg, "!htop -d 5") == 0,
      "... Enter runs the command, the search picked searches");
  ctui_wm_launcher_add_zsh(launcher, "htop -d 5", "g\t1\t\t\t-d\t\t\t\n");
  CTUI_TEST_ASSERT(launcher->cands[0].kind == CTUI_WM_CAND_SITE &&
                       launcher->cands[1].kind == CTUI_WM_CAND_ARG,
                   "zsh's matches go after the search offered");

  ctui_wm_launcher_complete(launcher, "!g");
  CTUI_TEST_ASSERT(!launcher->arg_mode && launcher->cand_count == 1 &&
                       strcmp(launcher->cands[0].label, "!gh") == 0 &&
                       strcmp(launcher->cands[0].insert, "!gh ") == 0,
                   "`!g`: the sites it may be (by key or alias, once)");
  ctui_wm_launcher_complete(launcher, "!");
  CTUI_TEST_ASSERT(launcher->cand_count == 4, "`!`: every site (%d)",
                   launcher->cand_count);
  ctui_wm_launcher_complete(launcher, "?");
  CTUI_TEST_ASSERT(launcher->cand_count == 1 &&
                       strcmp(launcher->cands[0].insert, "? ") == 0,
                   "`?`: the default");
  ctui_wm_launcher_complete(launcher, "htop");
  int slot = -1;
  int x = -1;

  for (int i = 0; i < launcher->cand_count; i++) {
    slot = launcher->cands[i].kind == CTUI_WM_CAND_SITE ? i : slot;
    x = launcher->cands[i].kind == CTUI_WM_CAND_EXEC ? i : x;
  }

  CTUI_TEST_ASSERT(x >= 0 && slot > x &&
                       strcmp(launcher->cands[slot].insert, "!htop ") == 0,
                   "a bare key that's a command: the command first, the "
                   "search after it (as `!htop `)");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(launcher, "htop", slot, arg,
                                           sizeof arg) == CTUI_WM_RUN_SEARCH &&
                       strcmp(arg, "!htop") == 0,
                   "... Enter on it: the site's home");

  ctui_wm_launcher_hist_add(launcher, 0, "!gh ctui-wm", 1000000);
  ctui_wm_launcher_complete(launcher, "gh ctui");
  int h = -1;

  for (int i = 0; i < launcher->cand_count; i++) {
    h = launcher->cands[i].kind == CTUI_WM_CAND_LINE ? i : h;
  }

  CTUI_TEST_ASSERT(h > 0 &&
                       strcmp(launcher->cands[h].label, "!gh ctui-wm") == 0,
                   "the history's `!gh ctui-wm` matches `gh ctui` too");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(launcher, "gh ctui", h, arg,
                                           sizeof arg) == CTUI_WM_RUN_SEARCH &&
                       strcmp(arg, "!gh ctui-wm") == 0,
                   "... and searches again, not a shell line");
  /* fuzz (sites): a fresh launcher, a path argument matching nothing --
   * no list yet to sort (UB under SAN=1 once) */
  CTUI_WM_LAUNCHER fresh;
  ctui_wm_launcher_init(&fresh);
  ctui_wm_launcher_complete(&fresh, "x /nonexistent/zzz");
  CTUI_TEST_ASSERT(fresh.cand_count == 0 && fresh.arg_mode,
                   "nothing for a path that isn't there");
  ctui_wm_launcher_free(&fresh);

  ctui_wm_sites_free(&launcher->sites);
  ctui_wm_launcher_complete(launcher, "gh ctui");
  CTUI_TEST_ASSERT(launcher->presel == -1 &&
                       ctui_wm_launcher_accept(launcher, "gh ctui", -1, arg,
                                               sizeof arg) == CTUI_WM_RUN_LINE,
                   "no sites: a command line as before");
}

static void test_history(CTUI_WM_LAUNCHER *launcher) {
  CTUI_WM_LAUNCHER h;
  ctui_wm_launcher_init(&h);
  h.hist_max = 3;
  ctui_wm_launcher_hist_add(&h, 0, "a", 100);
  ctui_wm_launcher_hist_add(&h, 0, "a", 200);
  ctui_wm_launcher_hist_add(&h, 1, "a", 200);
  ctui_wm_launcher_hist_add(&h, 0, "b", 50);
  CTUI_TEST_ASSERT(h.hist_count == 3 && h.hist[0].count == 2 &&
                       h.hist[0].last == 200,
                   "the same line counts up; an app and a line are separate");
  ctui_wm_launcher_hist_add(&h, 0, "c \"quoted\"", 300);
  CTUI_TEST_ASSERT(h.hist_count == 3 &&
                       strcmp(h.hist[2].key, "c \"quoted\"") == 0 &&
                       strcmp(h.hist[0].key, "a") == 0,
                   "full: the weakest, oldest entry (b) makes room");

  char path[4200];
  snprintf(path, sizeof path, "%s/launcher.json", g_dir);
  CTUI_TEST_ASSERT(ctui_wm_launcher_hist_write(&h, path) == 0,
                   "the history file is written");
  CTUI_WM_LAUNCHER reloaded;
  ctui_wm_launcher_init(&reloaded);
  CTUI_TEST_ASSERT(ctui_wm_launcher_hist_read(&reloaded, path) == 0 &&
                       reloaded.hist_count == 3 && reloaded.hist[1].app &&
                       strcmp(reloaded.hist[2].key, "c \"quoted\"") == 0 &&
                       reloaded.hist[0].count == 2 &&
                       reloaded.hist[2].last == 300,
                   "and read back the same");
  CTUI_TEST_ASSERT(
      ctui_wm_launcher_hist_read(&reloaded, "/nonexistent/x.json") == 0,
      "a missing file is an empty history, not an error");
  ctui_wm_launcher_free(&reloaded);
  ctui_wm_launcher_free(&h);
  (void)launcher;
}

static void test_popup(CTUI_WM_LAUNCHER *src) {
  CTUI_WM_LAUNCHVIEW view = ctui_wm_launchview_make();
  /* borrow the scratch index/PATH/home (freed with src, not here) */
  view.l.apps = src->apps;
  view.l.execs = src->execs;
  view.l.exec_count = src->exec_count;
  view.l.home = src->home;
  ctui_wm_launchview_refresh(&view);

  CTUI_TEST_ASSERT(type(&view, "fire") & CTUI_WM_LAUNCHVIEW_REDRAW,
                   "typing redraws");
  CTUI_SCREEN *screen = render_lv(&view, 8, 70);

  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "\xe2\x80\xba fire") &&
                       ctui_test_row_contains(screen, 0, " 3"),
                   "the line and the count on top");
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 1, "  Firewall  app") &&
          ctui_test_row_contains(screen, 2, "  fire-starter  command"),
      "the candidates with their kind");
  CTUI_TEST_ASSERT(cell_at(screen, 1, 3)->bg == view.sel_bg &&
                       cell_at(screen, 2, 3)->bg != view.sel_bg,
                   "the first is selected");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 7, "run") &&
                       ctui_test_row_contains(screen, 7, "in a tab"),
                   "the hint row at the bottom");
  ctui_screen_free(screen);
  /* in a look: the line a field, the list a list box, the selection's bar
   * inside its edges */
  drawn_begin();
  screen = render_lv(&view, 8, 70);
  const CTUI_DRAWN_PUT *drawn_put = view.under.put;

  CTUI_TEST_ASSERT(view.under.nput == 3 && drawn_put[0].row == 1 &&
                       drawn_put[1].row == 2 && drawn_put[1].col == 1 &&
                       drawn_put[1].cols == 70 && drawn_put[1].rows == 6 &&
                       drawn_put[1].z < drawn_put[2].z &&
                       drawn_put[2].row == 2 && drawn_put[2].col == 2 &&
                       drawn_put[2].cols == 68,
                   "in a look: a field, a list box under the list, the bar "
                   "within it (%d)",
                   view.under.nput);
  ctui_screen_free(screen);
  drawn_end();
  ctui_drawn_under_clear(&view.under);

  char out[4200];
  int what = press(&view, CTUI_KEY_ENTER, 0, out, sizeof out);

  CTUI_TEST_ASSERT(
      what == (CTUI_WM_LAUNCHVIEW_SEND | CTUI_WM_LAUNCHVIEW_CLOSE) &&
          strcmp(out, "{\"cmd\":\"launcher\",\"action\":\"run\","
                      "\"kind\":\"app\",\"mode\":\"\","
                      "\"arg\":\"firewall.desktop\"}") == 0,
      "Enter runs the app and closes: %s", out);
  press(&view, CTUI_KEY_DOWN, 0, out, sizeof out);
  press(&view, CTUI_KEY_ENTER, CTUI_MOD_SHIFT, out, sizeof out);
  CTUI_TEST_ASSERT(strstr(out, "\"kind\":\"line\",\"mode\":\"tab\","
                               "\"arg\":\"fire-starter\""),
                   "shift+Enter on a command: in a tab");
  press(&view, CTUI_KEY_ENTER, CTUI_MOD_CTRL, out, sizeof out);
  CTUI_TEST_ASSERT(strstr(out, "\"mode\":\"place\""),
                   "ctrl+Enter: into the zone");

  press(&view, CTUI_KEY_TAB, 0, out, sizeof out);
  CTUI_TEST_ASSERT(strcmp(view.input, "fire-starter ") == 0 && view.sel == -1 &&
                       view.l.arg_mode,
                   "Tab takes the selection; with arguments nothing is "
                   "selected");
  type(&view, "~/Pr");
  press(&view, CTUI_KEY_TAB, 0, out, sizeof out);
  CTUI_TEST_ASSERT(strcmp(view.input, "fire-starter ~/Projects/") == 0,
                   "Tab on an argument completes the path (\"%s\")",
                   view.input);
  press(&view, CTUI_KEY_ENTER, 0, out, sizeof out);
  CTUI_TEST_ASSERT(strstr(out, "\"arg\":\"fire-starter ~/Projects/\""),
                   "Enter with nothing selected runs the line: %s", out);
  type(&view, "\x17");
  CTUI_TEST_ASSERT(strcmp(view.input, "fire-starter ~/") == 0,
                   "ctrl+w drops the last path part (\"%s\")", view.input);
  type(&view, "\x15");
  CTUI_TEST_ASSERT(view.input[0] == '\0' && view.sel == -1,
                   "ctrl+u clears the line");
  CTUI_TEST_ASSERT(press(&view, CTUI_KEY_ENTER, 0, out, sizeof out) == 0,
                   "Enter on nothing does nothing");
  CTUI_TEST_ASSERT(press(&view, CTUI_KEY_ESC, 0, out, sizeof out) ==
                       CTUI_WM_LAUNCHVIEW_CLOSE,
                   "Esc closes");

  /* app icons: asked for once they're shown, drawn once they're in */
  type(&view, "naut");
  screen = render_lv(&view, 8, 70);
  ctui_screen_free(screen);
  char *req = ctui_wm_launchview_icon_request(&view);

  CTUI_TEST_ASSERT(req && strcmp(req, "{\"cmd\":\"launcher\",\"action\":"
                                      "\"icons\",\"names\":[\"folder\"]}") == 0,
                   "a shown app's Icon= is asked for (%s)", req ? req : "none");
  free(req);
  req = ctui_wm_launchview_icon_request(&view);
  CTUI_TEST_ASSERT(!req, "once");
  free(req);
  char ierr[128];
  CTUI_JSON *icons = ctui_json_parse(
      "{\"launcher_icons\":{\"folder\":\"/f.png\"}}", ierr, sizeof ierr);

  CTUI_TEST_ASSERT(ctui_wm_launchview_load(&view, icons), "the answer's taken");
  ctui_json_free(icons);
  ctui_icon_enable(1);
  screen = render_lv(&view, 8, 70);
  CTUI_TEST_ASSERT(
      cell_at(screen, 1, 2)->ch == CTUI_GFX_KITTY_PLACEHOLDER &&
          cell_at(screen, 1, 3)->ch == CTUI_GFX_KITTY_PLACEHOLDER &&
          ctui_test_row_contains(screen, 1, " Files  File Manager") &&
          cell_at(screen, 1, 5)->ch == 'F',
      "the icon in front, the label behind it");
  ctui_screen_free(screen);
  ctui_icon_enable(0);
  ctui_icon_reset();
  type(&view, "\x15");

  /* the cursor */
  type(&view, "fire ~/Pr");
  press(&view, CTUI_KEY_LEFT, CTUI_MOD_CTRL, out, sizeof out);
  press(&view, CTUI_KEY_LEFT, CTUI_MOD_CTRL, out, sizeof out);
  CTUI_TEST_ASSERT(view.after == strlen("~/Pr"),
                   "ctrl+left: a word back, / separates (after %zu)",
                   view.after);
  press(&view, CTUI_KEY_LEFT, CTUI_MOD_CTRL, out, sizeof out);
  press(&view, CTUI_KEY_RIGHT, 0, out, sizeof out);
  type(&view, "x");
  CTUI_TEST_ASSERT(strcmp(view.input, "fxire ~/Pr") == 0,
                   "typing inserts at the cursor (\"%s\")", view.input);
  type(&view, "\x7f");
  CTUI_TEST_ASSERT(strcmp(view.input, "fire ~/Pr") == 0 &&
                       view.l.cand_count > 0 && view.sel == -1,
                   "backspace before it; the part before it completes, "
                   "nothing preselected (%d)",
                   view.l.cand_count);
  press(&view, CTUI_KEY_RIGHT, CTUI_MOD_CTRL, out, sizeof out);
  press(&view, CTUI_KEY_DOWN, 0, out, sizeof out);
  press(&view, CTUI_KEY_DOWN, 0, out, sizeof out);
  press(&view, CTUI_KEY_TAB, 0, out, sizeof out);
  CTUI_TEST_ASSERT(strcmp(view.input, "fire-starter  ~/Pr") == 0 &&
                       view.after == strlen(" ~/Pr"),
                   "Tab completes what's before it and keeps the rest "
                   "(\"%s\")",
                   view.input);
  press(&view, CTUI_KEY_DELETE, 0, out, sizeof out);
  type(&view, "\x0b");
  CTUI_TEST_ASSERT(strcmp(view.input, "fire-starter ") == 0 && view.after == 0,
                   "delete, ctrl+k (\"%s\")", view.input);
  type(&view, "a\x01");
  CTUI_TEST_ASSERT(view.after == strlen(view.input), "ctrl+a: the start");
  press(&view, CTUI_KEY_END, 0, out, sizeof out);
  press(&view, CTUI_KEY_HOME, 0, out, sizeof out);
  press(&view, CTUI_KEY_RIGHT, CTUI_MOD_CTRL, out, sizeof out);
  type(&view, "\x15");
  CTUI_TEST_ASSERT(strcmp(view.input, " a") == 0 && view.after == 2,
                   "ctrl+u: everything before it (\"%s\")", view.input);
  type(&view, "\x05\x17\x17");
  screen = render_lv(&view, 8, 70);
  CTUI_TEST_ASSERT(
      view.input[0] == '\0' &&
          ctui_test_row_contains(screen, 0, "\xe2\x80\xba \xe2\x96\x8f"),
      "ctrl+e, ctrl+w; the cursor is drawn");
  ctui_screen_free(screen);
  type(&view, "echo hello");

  for (int i = 0; i < 5; i++) {
    press(&view, CTUI_KEY_LEFT, 0, out, sizeof out);
  }

  screen = render_lv(&view, 8, 70);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "echo \xe2\x96\x8fhello"),
                   "... where it is");
  ctui_screen_free(screen);
  press(&view, CTUI_KEY_ENTER, 0, out, sizeof out);
  CTUI_TEST_ASSERT(strstr(out, "\"arg\":\"echo hello\""),
                   "Enter runs the whole line: %s", out);
  type(&view, "\x05\x15");

  type(&view, "zz-no-such");
  screen = render_lv(&view, 8, 70);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "runs it as a command"),
                   "no match: says Enter runs it anyway");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(press(&view, CTUI_KEY_ENTER, 0, out, sizeof out) &&
                       strstr(out, "\"arg\":\"zz-no-such\""),
                   "... and it does");

  /* the history arrives: ranked by it, and a NoDisplay app is offered
   * once it's pinned or in the history */
  type(&view, "\x15"
              "fire");
  CTUI_TEST_ASSERT(cand_index(&view.l, "Firewall Helper") < 0,
                   "(a NoDisplay app isn't offered by itself)");
  const char *pins[] = {"secret.desktop", NULL};
  view.pinned = pins;
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(
      "{\"launcher\":{\"history\":[{\"key\":\"fire-starter --x\","
      "\"app\":false,\"count\":3,\"last\":1}]}}",
      err, sizeof err);

  CTUI_TEST_ASSERT(ctui_wm_launchview_load(&view, msg) &&
                       cand_index(&view.l, "Firewall Helper") >= 0 &&
                       cand_index(&view.l, "fire-starter --x") >= 0,
                   "the history loads; the pinned NoDisplay app is offered");
  ctui_json_free(msg);
  msg = ctui_json_parse("{\"windows\":[]}", err, sizeof err);
  CTUI_TEST_ASSERT(!ctui_wm_launchview_load(&view, msg),
                   "other messages aren't taken");
  ctui_json_free(msg);

  /* mouse: hover selects, a click runs */
  screen = render_lv(&view, 8, 70);
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(
      ctui_wm_launchview_mouse(&view, 2, 5, 0, 1, out, sizeof out) ==
              CTUI_WM_LAUNCHVIEW_REDRAW &&
          view.sel == 1,
      "hovering row 2 selects the second");
  CTUI_TEST_ASSERT(
      ctui_wm_launchview_mouse(&view, 1, 5, 0, 0, out, sizeof out) &
              CTUI_WM_LAUNCHVIEW_SEND &&
          strstr(out, "\"kind\":\"app\""),
      "a click runs the entry under it");
  CTUI_TEST_ASSERT(
      ctui_wm_launchview_mouse(&view, 6, 5, 0, 0, out, sizeof out) == 0,
      "a click below the entries does nothing");

  /* don't free the borrowed parts */
  view.l.apps = (CTUI_WM_APPS){0};
  view.l.execs = NULL;
  view.l.exec_count = 0;
  ctui_wm_launchview_free(&view);
}

static void test_tasks(void) {
  CTUI_WM_WINLIST winlist = ctui_wm_winlist_make(1);
  const char *snap =
      "{\"windows\":["
      "{\"id\":\"{a}\",\"caption\":\"Terminal\",\"class\":\"kitty\","
      "\"output\":\"DP-1\",\"desktops\":[]},"
      "{\"id\":\"{b}\",\"caption\":\"Mail\",\"class\":\"thunderbird\","
      "\"output\":\"DP-1\",\"desktops\":[]},"
      "{\"id\":\"{c}\",\"caption\":\"Page - Zen\",\"class\":\"zen\","
      "\"output\":\"DP-1\",\"desktops\":[]}],"
      "\"active\":\"{a}\",\"desktop\":\"1\","
      "\"pinned\":[{\"id\":\"files.desktop\",\"name\":\"Files\","
      "\"icon_path\":\"\",\"windows\":[]},"
      "{\"id\":\"zen.desktop\",\"name\":\"Zen\",\"icon_path\":\"\","
      "\"windows\":[\"{c}\"]}]}";
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(snap, err, sizeof err);

  CTUI_TEST_ASSERT(msg && ctui_wm_winlist_load(&winlist, msg),
                   "snapshot loads");
  CTUI_TEST_ASSERT(winlist.count == 4 && winlist.items[0].launcher &&
                       strcmp(winlist.items[0].id, "files.desktop") == 0 &&
                       strcmp(winlist.items[1].id, "{c}") == 0 &&
                       strcmp(winlist.items[2].id, "{a}") == 0 &&
                       strcmp(winlist.items[3].id, "{b}") == 0,
                   "pinned first (a launcher for Files, Zen's window), then "
                   "the rest in order");
  CTUI_SCREEN *screen = ctui_screen_create(1, 80);
  CTUI_WIDGET widget = ctui_widget_make(0, 0, 0, 0, &winlist,
                                        ctui_wm_winlist_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, 1, 80);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, " Files ") &&
                       cell_at(screen, 0, 1)->fg == winlist.dim_fg,
                   "the launcher entry is dimmed");
  char out[512];

  CTUI_TEST_ASSERT(ctui_wm_winlist_click(&winlist, 0, 1, 0, out, sizeof out) &&
                       strcmp(out, "{\"cmd\":\"launcher\",\"action\":\"run\","
                                   "\"kind\":\"app\",\"mode\":\"\","
                                   "\"arg\":\"files.desktop\"}") == 0,
                   "clicking it starts the app: %s", out);
  CTUI_TEST_ASSERT(!ctui_wm_winlist_click(&winlist, 0, 1, 1, out, sizeof out),
                   "a middle click on it does nothing");
  CTUI_TEST_ASSERT(ctui_wm_winlist_cycle(&winlist, 1, out, sizeof out) &&
                       strstr(out, "\"{b}\""),
                   "the wheel cycles windows only (after {a} comes {b})");
  CTUI_TEST_ASSERT(ctui_wm_winlist_cycle(&winlist, -1, out, sizeof out) &&
                       strstr(out, "\"{c}\""),
                   "(and before {a}, Zen's {c}, skipping Files)");
  ctui_app_free(&app);
  ctui_screen_free(screen);

  winlist.pinned = 0;
  ctui_wm_winlist_load(&winlist, msg);
  CTUI_TEST_ASSERT(winlist.count == 3 && !winlist.items[0].launcher &&
                       strcmp(winlist.items[0].id, "{a}") == 0,
                   "\"pinned\": false: just the windows");
  ctui_wm_winlist_clear(&winlist);
  ctui_json_free(msg);
}

static void test_kwin(void) {
  CTUI_WM_WINDOWS kwin_windows;
  CTUI_WM_KWIN kwin;

  ctui_wm_windows_init(&kwin_windows);
  ctui_wm_kwin_attach(&kwin, &kwin_windows);
  char err[128] = "";
  CTUI_JSON *event1 = ctui_json_parse(
      "{\"ev\":\"window\",\"id\":\"{a}\",\"caption\":\"A\"}", err, sizeof err);
  CTUI_JSON *event2 = ctui_json_parse(
      "{\"ev\":\"window\",\"id\":\"{b}\",\"caption\":\"B\"}", err, sizeof err);
  ctui_wm_windows_event(&kwin_windows, event1);
  unsigned before = kwin_windows.next_seq;

  ctui_wm_windows_event(&kwin_windows, event2);
  ctui_wm_windows_event(&kwin_windows, event1);
  CTUI_TEST_ASSERT(kwin_windows.windows[1].seq == before &&
                       kwin_windows.windows[0].seq < before &&
                       kwin_windows.next_seq == before + 1,
                   "each new window gets the next seq; updates keep theirs");
  CTUI_TEST_ASSERT(ctui_wm_windows_place(&kwin_windows, "{b}", "DP-1", 425, 32,
                                         2112, 1310) == 0 &&
                       kwin.queued == 1,
                   "a place command queues");
  CTUI_TEST_ASSERT(strcmp(kwin.queue[0],
                          "{\"action\":\"place\",\"id\":\"{b}\","
                          "\"output\":\"DP-1\",\"x\":425,"
                          "\"y\":32,\"w\":2112,\"h\":1310}") == 0,
                   "as JSON the script reads: %s", kwin.queue[0]);
  CTUI_TEST_ASSERT(
      ctui_wm_windows_place(&kwin_windows, "{nope}", "DP-1", 0, 0, 1, 1) == -1,
      "not for an unknown window");
  CTUI_BUF script = {0};

  ctui_wm_kwin_script(&script, "org.test");
  CTUI_TEST_ASSERT(strstr(script.s, "c.action === \"place\"") &&
                       strstr(script.s, "w.frameGeometry ="),
                   "the script knows the place action");
  free(script.s);
  ctui_json_free(event1);
  ctui_json_free(event2);
  ctui_wm_windows_free(&kwin_windows);
}

static void test_config(void) {
  char path[4200];
  char err[512];

  snprintf(path, sizeof path, "%s/config.json", g_dir);
  write_file("config.json",
             "{\"launcher\": {\"pinned\": [\"zen.desktop\", \"kitty.desktop\"],"
             " \"zone\": \"DP-1/main\", \"width\": \"50%\"},"
             " \"screens\": {\"DP-1\": {\"zones\": {}}}}",
             0644);
  CTUI_WM_CONFIG *config = ctui_wm_config_load(path, err, sizeof err);

  CTUI_TEST_ASSERT(
      config && config->launcher.enabled &&
          strcmp(config->launcher.pinned[1], "kitty.desktop") == 0 &&
          !config->launcher.pinned[2] &&
          strcmp(config->launcher.zone, "DP-1/main") == 0 &&
          config->launcher.width.percent && config->launcher.lines == 14 &&
          config->launcher.history == 200,
      "the launcher config parses, with defaults (%s)", config ? "" : err);
  ctui_wm_config_free(config);
  write_file("config.json", "{\"screens\": {}}", 0644);
  config = ctui_wm_config_load(path, err, sizeof err);
  CTUI_TEST_ASSERT(config && !config->launcher.enabled &&
                       config->launcher.pinned && !config->launcher.pinned[0],
                   "absent: off, with an empty pinned list");
  ctui_wm_config_free(config);
  write_file("config.json",
             "{\"launcher\": {\"pinned\": [\"a\", 3]}, \"screens\": {}}", 0644);
  config = ctui_wm_config_load(path, err, sizeof err);
  CTUI_TEST_ASSERT(!config && strstr(err, "pinned"), "a bad pin is an error");
  write_file("config.json",
             "{\"launcher\": {\"zone\": \"main\"}, \"screens\": {}}", 0644);
  config = ctui_wm_config_load(path, err, sizeof err);
  CTUI_TEST_ASSERT(!config && strstr(err, "zone"), "so is a zone without a "
                                                   "screen");
}

int main(void) {
  ctui_log_init(E_ALL);
  if (!mkdtemp(g_dir)) {
    perror("mkdtemp");
    return 1;
  }

  test_parse();
  test_exec();
  CTUI_WM_LAUNCHER launcher;
  ctui_wm_launcher_init(&launcher);
  test_scan(&launcher.apps);
  test_complete(&launcher);
  test_history(&launcher);
  test_search(&launcher);
  test_popup(&launcher);
  ctui_wm_launcher_free(&launcher);
  test_tasks();
  test_kwin();
  test_config();

  char cmd[4200];
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);

  if (system(cmd) != 0) {
    fprintf(stderr, "couldn't remove %s\n", g_dir);
  }

  return ctui_test_summary();
}
