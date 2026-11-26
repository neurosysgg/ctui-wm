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
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(text, f);
    fclose(f);
  } else {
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

static int cand_index(const CTUI_WM_LAUNCHER *l, const char *label) {
  for (int i = 0; i < l->cand_count; i++) {
    if (strcmp(l->cands[i].label, label) == 0) {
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

static CTUI_SCREEN *render_lv(CTUI_WM_LAUNCHVIEW *lv, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, lv, ctui_wm_launchview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);
  return screen;
}

static int type(CTUI_WM_LAUNCHVIEW *lv, const char *text) {
  char out[4200];
  int what = 0;
  for (const char *p = text; *p; p++) {
    CTUI_KEYPRESS_EVENT_DATA kp = {.type = CTUI_KEY_CHAR, .ch = (uint8_t)*p};
    what |= ctui_wm_launchview_key(lv, &kp, out, sizeof out);
  }
  return what;
}

static int press(CTUI_WM_LAUNCHVIEW *lv, CTUI_KEYTYPE t, unsigned mods,
                 char *out, size_t cap) {
  CTUI_KEYPRESS_EVENT_DATA kp = {.type = t, .mods = mods};
  out[0] = '\0';
  return ctui_wm_launchview_key(lv, &kp, out, cap);
}

static void test_parse(void) {
  CTUI_WM_APP a;
  int rc = ctui_wm_apps_parse(&a,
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
  CTUI_TEST_ASSERT(rc == 0 && strcmp(a.name, "Files (GB)") == 0 &&
                       strcmp(a.generic, "File Manager") == 0 &&
                       strcmp(a.keywords, "folder;explorer;") == 0 &&
                       strcmp(a.exec, "nautilus --new-window %U") == 0 &&
                       strcmp(a.wmclass, "org.gnome.Nautilus") == 0 &&
                       !a.terminal && !a.hidden,
                   "an entry parses: the ll_CC name wins");
  CTUI_TEST_ASSERT(a.action_count == 0,
                   "an action group Actions= doesn't list is ignored");
  ctui_wm_app_free(&a);
  rc = ctui_wm_apps_parse(&a,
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
      rc == 0 && a.action_count == 2 &&
          strcmp(a.actions[0].id, "new-private-window") == 0 &&
          strcmp(a.actions[0].icon, "private") == 0 &&
          strcmp(a.actions[1].name, "Neues Fenster") == 0 &&
          strcmp(a.actions[1].exec, "zen --new-window %u") == 0 &&
          !*a.actions[1].icon,
      "actions in Actions= order, localized, without Exec left out");
  char **av = ctui_wm_apps_action_argv(&a, 0);
  CTUI_TEST_ASSERT(argv_is(av, (const char *[]){"zen", "--private-window",
                                                "--class", "Zen", NULL}) &&
                       !ctui_wm_apps_action_argv(&a, 2),
                   "an action's argv takes the app's field codes");
  ctui_wm_apps_argv_free(av);
  ctui_wm_app_free(&a);
  rc = ctui_wm_apps_parse(&a,
                          "[Desktop Entry]\nType=Application\nName=Files\n"
                          "Name[de]=Dateien\nExec=x\n",
                          "de_AT", "");
  CTUI_TEST_ASSERT(rc == 0 && strcmp(a.name, "Dateien") == 0,
                   "the language alone (de for de_AT) beats no suffix");
  ctui_wm_app_free(&a);
  rc = ctui_wm_apps_parse(&a,
                          "[Desktop Entry]\nType=Application\nName=Htop\n"
                          "Exec=htop\nTerminal=true\nNoDisplay=true\n",
                          "", "KDE");
  CTUI_TEST_ASSERT(rc == 0 && a.terminal && a.hidden,
                   "Terminal and NoDisplay are read");
  ctui_wm_app_free(&a);
  rc = ctui_wm_apps_parse(&a,
                          "[Desktop Entry]\nType=Application\nName=G\n"
                          "Exec=g\nOnlyShowIn=GNOME;Unity;\n",
                          "", "KDE");
  int only = rc == 0 && a.hidden;
  ctui_wm_app_free(&a);
  rc = ctui_wm_apps_parse(&a,
                          "[Desktop Entry]\nType=Application\nName=G\n"
                          "Exec=g\nNotShowIn=KDE;\n",
                          "", "ubuntu:KDE");
  CTUI_TEST_ASSERT(only && rc == 0 && a.hidden,
                   "OnlyShowIn without our desktop / NotShowIn with it hide");
  ctui_wm_app_free(&a);
  rc = ctui_wm_apps_parse(&a,
                          "[Desktop Entry]\nType=Application\nName=T\n"
                          "Exec=t\nTryExec=/nonexistent/ctui-wm-nope\n",
                          "", "");
  CTUI_TEST_ASSERT(rc == 0 && a.hidden, "a missing TryExec hides it");
  ctui_wm_app_free(&a);
  CTUI_TEST_ASSERT(
      ctui_wm_apps_parse(&a, "[Desktop Entry]\nType=Link\nName=L\nURL=x\n", "",
                         "") == -1 &&
          ctui_wm_apps_parse(&a,
                             "[Desktop Entry]\nType=Application\n"
                             "Name=N\n",
                             "", "") == -1 &&
          ctui_wm_apps_parse(&a, "Name=N\nExec=x\n", "", "") == -1,
      "links, entries without Exec and files without the group aren't apps");
  CTUI_TEST_ASSERT(
      ctui_wm_apps_parse(&a, "[Desktop Entry]\nHidden=true\n", "", "") == 1,
      "Hidden=true is a deleted entry");
  rc = ctui_wm_apps_parse(&a,
                          "[Desktop Entry]\r\nType=Application\r\n"
                          "Name=A\\sB\r\nExec=x\r\n",
                          "", "");
  CTUI_TEST_ASSERT(rc == 0 && strcmp(a.name, "A B") == 0,
                   "CRLF lines and the \\s escape");
  ctui_wm_app_free(&a);
}

static void test_exec(void) {
  char **v = exec_argv("nautilus --new-window %U", "");
  CTUI_TEST_ASSERT(
      argv_is(v, (const char *[]){"nautilus", "--new-window", NULL}),
      "%%U alone is dropped");
  ctui_wm_apps_argv_free(v);
  v = exec_argv("app --file=%f \"two words\" %% \"a \\\"q\\\" \\\\ b\"", "");
  CTUI_TEST_ASSERT(argv_is(v, (const char *[]){"app", "--file=", "two words",
                                               "%", "a \"q\" \\ b", NULL}),
                   "codes inside a word, quotes, %%%% and quoted escapes");
  ctui_wm_apps_argv_free(v);
  v = exec_argv("app %i --name %c --desktop %k \"\"", "appicon");
  CTUI_TEST_ASSERT(
      argv_is(v,
              (const char *[]){"app", "--icon", "appicon", "--name", "Test App",
                               "--desktop", "/x/t.desktop", "", NULL}),
      "%%i, %%c, %%k and an empty quoted argument");
  ctui_wm_apps_argv_free(v);
  v = exec_argv("app %i", "");
  CTUI_TEST_ASSERT(argv_is(v, (const char *[]){"app", NULL}),
                   "%%i without an Icon is dropped");
  ctui_wm_apps_argv_free(v);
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
  char user[4200], sys[4200];
  snprintf(user, sizeof user, "%s/user", g_dir);
  snprintf(sys, sizeof sys, "%s/sys", g_dir);
  const char *dirs[] = {user, sys, NULL};
  ctui_wm_apps_scan(apps, dirs);

  CTUI_TEST_ASSERT(apps->count == 6, "6 apps indexed (got %d)", apps->count);
  CTUI_TEST_ASSERT(ctui_wm_apps_find(apps, "gone.desktop") == NULL,
                   "a Hidden=true user copy deletes the system entry");
  const CTUI_WM_APP *b = ctui_wm_apps_find(apps, "browser");
  CTUI_TEST_ASSERT(b && strcmp(b->name, "Zen Browser") == 0,
                   "the user's copy wins; found without \".desktop\" too");
  CTUI_TEST_ASSERT(ctui_wm_apps_find(apps, "kde4-okular.desktop") != NULL,
                   "a subdir's entries get dir-prefixed ids");
  CTUI_TEST_ASSERT(
      strcmp(apps->apps[0].name, "Files") == 0 &&
          strcmp(apps->apps[apps->count - 1].name, "Zen Browser") == 0,
      "sorted by name");
  const CTUI_WM_APP *f = ctui_wm_apps_find(apps, "files.desktop");
  CTUI_TEST_ASSERT(f && ctui_wm_apps_owns(f, "files", "") &&
                       ctui_wm_apps_owns(f, "", "org.gnome.nautilus") &&
                       !ctui_wm_apps_owns(f, "nautilus", "Nautilus"),
                   "a window belongs by desktop file name or WM class");
  CTUI_TEST_ASSERT(ctui_wm_apps_owns(b, "", "BROWSER"),
                   "or by a class matching the id");

  /* only some ids, read directly (the dial's pinned apps, first frame) */
  CTUI_WM_APPS few = {0};
  const char *ids[] = {"browser", "gone.desktop", "htop.desktop", "nope"};
  ctui_wm_apps_scan_ids(&few, dirs, ids, 4);
  const CTUI_WM_APP *fb = ctui_wm_apps_find(&few, "browser.desktop");
  CTUI_TEST_ASSERT(
      few.count == 2 && fb && strcmp(fb->name, "Zen Browser") == 0 &&
          ctui_wm_apps_find(&few, "htop") && !ctui_wm_apps_find(&few, "gone") &&
          !ctui_wm_apps_find(&few, "files"),
      "scan_ids: only those ids, the user's copy first, a "
      "Hidden=true one deleting, a missing one skipped (%d)",
      few.count);
  ctui_wm_apps_scan_ids(&few, dirs, ids, 0);
  CTUI_TEST_ASSERT(few.count == 0 && !few.apps, "no ids: nothing read");
  ctui_wm_apps_free(&few);
}

static void test_complete(CTUI_WM_LAUNCHER *l) {
  make_dir("bin");
  write_file("bin/htop", "#!/bin/sh\n", 0755);
  write_file("bin/firefox", "#!/bin/sh\n", 0755);
  write_file("bin/fire-starter", "#!/bin/sh\n", 0755);
  write_file("bin/readme", "not executable", 0644);
  make_dir("bin/firedir");
  char bin[4200], path[8500];
  snprintf(bin, sizeof bin, "%s/bin", g_dir);
  snprintf(path, sizeof path, "%s:%s:/nonexistent", bin, bin);
  ctui_wm_launcher_scan_path(l, path);
  CTUI_TEST_ASSERT(l->exec_count == 3 &&
                       strcmp(l->execs[0], "fire-starter") == 0,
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
  l->home = home;
  l->now = 1000000;

  ctui_wm_launcher_complete(l, "fire");
  CTUI_TEST_ASSERT(!l->arg_mode && l->cand_count == 3 &&
                       strcmp(l->cands[0].label, "Firewall") == 0 &&
                       l->cands[0].kind == CTUI_WM_CAND_APP &&
                       cand_index(l, "Firewall Helper") < 0,
                   "a name-prefix app first; NoDisplay ones not offered");
  CTUI_TEST_ASSERT(strcmp(l->cands[1].label, "fire-starter") == 0 &&
                       strcmp(l->cands[1].insert, "fire-starter ") == 0 &&
                       l->cands[1].kind == CTUI_WM_CAND_EXEC,
                   "then $PATH commands (completing with a space)");
  ctui_wm_launcher_complete(l, "htop");
  CTUI_TEST_ASSERT(l->cand_count == 2 &&
                       strcmp(l->cands[0].label, "Htop") == 0 &&
                       strcmp(l->cands[1].label, "htop") == 0,
                   "the app, then the exact command");
  ctui_wm_launcher_complete(l, "naut");
  CTUI_TEST_ASSERT(l->cand_count == 1 &&
                       strcmp(l->cands[0].label, "Files") == 0,
                   "apps match by their Exec's program too");
  ctui_wm_launcher_complete(l, "EXPLOR");
  CTUI_TEST_ASSERT(l->cand_count == 1 &&
                       strcmp(l->cands[0].label, "Files") == 0,
                   "and by keywords, ignoring case");
  ctui_wm_launcher_complete(l, "brow");
  CTUI_TEST_ASSERT(l->cand_count == 1 &&
                       strcmp(l->cands[0].label, "Zen Browser") == 0,
                   "a word inside the name");

  /* history: frecency reorders within a tier, lines are offered */
  ctui_wm_launcher_hist_add(l, 0, "firefox --private-window", l->now - 60);
  ctui_wm_launcher_hist_add(l, 0, "firefox --private-window", l->now - 50);
  ctui_wm_launcher_hist_add(l, 1, "kde4-okular.desktop", l->now - 40);
  ctui_wm_launcher_complete(l, "fire");
  int line = cand_index(l, "firefox --private-window");
  CTUI_TEST_ASSERT(line == 1 && l->cands[line].kind == CTUI_WM_CAND_LINE,
                   "a history line starting with the input ranks above "
                   "commands");
  ctui_wm_launcher_complete(l, "");
  CTUI_TEST_ASSERT(l->cand_count == 2 &&
                       strcmp(l->cands[0].label, "firefox --private-window") ==
                           0 &&
                       strcmp(l->cands[1].label, "Okular") == 0,
                   "an empty line lists the history, most used first");

  /* paths */
  ctui_wm_launcher_complete(l, "~/P");
  CTUI_TEST_ASSERT(!l->arg_mode && l->cand_count == 3 &&
                       strcmp(l->cands[0].label, "Pictures/") == 0 &&
                       strcmp(l->cands[0].insert, "~/Pictures/") == 0 &&
                       cand_index(l, "projects-notes") < 0,
                   "~/P: exact-case matches only when there are some");
  ctui_wm_launcher_complete(l, "~/pro");
  CTUI_TEST_ASSERT(l->cand_count == 1 &&
                       strcmp(l->cands[0].label, "projects-notes") == 0,
                   "(projects-notes is the one exact-case match)");
  ctui_wm_launcher_complete(l, "~/PRO");
  CTUI_TEST_ASSERT(l->cand_count == 2,
                   "no exact-case match: case-insensitive ones");
  ctui_wm_launcher_complete(l, "~/");
  CTUI_TEST_ASSERT(cand_index(l, ".config/") < 0 &&
                       cand_index(l, "My Docs/") >= 0,
                   "dotfiles only when the name starts with a dot");
  ctui_wm_launcher_complete(l, "~/.c");
  CTUI_TEST_ASSERT(l->cand_count == 1 &&
                       strcmp(l->cands[0].label, ".config/") == 0,
                   "... like this");
  ctui_wm_launcher_complete(l, "ls ~/My");
  CTUI_TEST_ASSERT(l->arg_mode && l->cand_count == 1 &&
                       strcmp(l->cands[0].insert, "ls ~/My\\ Docs/") == 0,
                   "an argument completes as a path, spaces escaped");
  ctui_wm_launcher_complete(l, "cat Proj");
  CTUI_TEST_ASSERT(l->cand_count == 1 &&
                       strcmp(l->cands[0].insert, "cat Projects/") == 0,
                   "relative paths are against $HOME");
  ctui_wm_launcher_complete(l, "cat Pitch");
  CTUI_TEST_ASSERT(l->cand_count == 1 &&
                       strcmp(l->cands[0].insert, "cat Pitch.txt ") == 0,
                   "a file as an argument completes with a space");
  write_file("home/Pitch\rid\x02\x02", "x", 0644);
  ctui_wm_launcher_complete(l, "cat Pitch");
  CTUI_TEST_ASSERT(l->cand_count == 1 &&
                       strcmp(l->cands[0].insert, "cat Pitch.txt ") == 0,
                   "a name with control bytes isn't offered (they'd reach "
                   "zsh as keystrokes)");
  ctui_wm_launcher_complete(l, "cat My\\ Docs/../Pi");
  CTUI_TEST_ASSERT(
      l->cand_count == 2 &&
          strcmp(l->cands[0].insert, "cat My\\ Docs/../Pictures/") == 0,
      "an escaped space in the typed dir is understood");
  ctui_wm_launcher_complete(l, "firefox ");
  CTUI_TEST_ASSERT(l->arg_mode && l->cand_count == 1 &&
                       l->cands[0].kind == CTUI_WM_CAND_LINE,
                   "after a space: earlier lines starting with the input");

  /* Tab */
  char out[4096];
  ctui_wm_launcher_complete(l, "~/Mu");
  CTUI_TEST_ASSERT(ctui_wm_launcher_tab(l, "~/Mu", -1, out, sizeof out) &&
                       strcmp(out, "~/Music") == 0,
                   "Tab with nothing selected: the common part (\"%s\")", out);
  ctui_wm_launcher_complete(l, "~/P");
  CTUI_TEST_ASSERT(!ctui_wm_launcher_tab(l, "~/P", -1, out, sizeof out),
                   "no longer common part: nothing changes");
  CTUI_TEST_ASSERT(ctui_wm_launcher_tab(l, "~/P", 1, out, sizeof out) &&
                       strcmp(out, l->cands[1].insert) == 0,
                   "Tab on a selection takes it (\"%s\")", out);

  /* Enter */
  char arg[4096];
  ctui_wm_launcher_complete(l, "fire");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(l, "fire", 0, arg, sizeof arg) ==
                           CTUI_WM_RUN_APP &&
                       strcmp(arg, "firewall.desktop") == 0,
                   "Enter on an app starts it by id");
  int starter = cand_index(l, "fire-starter");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(l, "fire", starter, arg,
                                           sizeof arg) == CTUI_WM_RUN_LINE &&
                       strcmp(arg, "fire-starter") == 0,
                   "on a command runs it");
  ctui_wm_launcher_complete(l, "~/Pro");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(l, "~/Pro", 0, arg, sizeof arg) ==
                           CTUI_WM_RUN_OPEN &&
                       strcmp(arg + strlen(home), "/Projects") == 0 &&
                       strncmp(arg, home, strlen(home)) == 0,
                   "on a dir opens it (absolute, no trailing slash)");
  ctui_wm_launcher_complete(l, "~/Projects/r");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(l, "~/Projects/r", 0, arg,
                                           sizeof arg) == CTUI_WM_RUN_LINE &&
                       strcmp(arg, "~/Projects/run.sh") == 0,
                   "on an executable file runs it");
  ctui_wm_launcher_complete(l, "ls -la ~/Pro");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(l, "  ls -la ~/Pro ", -1, arg,
                                           sizeof arg) == CTUI_WM_RUN_LINE &&
                       strcmp(arg, "ls -la ~/Pro") == 0,
                   "nothing selected: the line as typed, trimmed");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(l, "echo a\\ ", -1, arg,
                                           sizeof arg) == CTUI_WM_RUN_LINE &&
                       strcmp(arg, "echo a\\ ") == 0,
                   "an escaped trailing space stays");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(l, "   ", -1, arg, sizeof arg) ==
                       CTUI_WM_RUN_NONE,
                   "a blank line runs nothing");

  char esc[256], raw[256];
  ctui_wm_launcher_escape("~/a b&c~", esc, sizeof esc);
  ctui_wm_launcher_unescape(esc, raw, sizeof raw);
  CTUI_TEST_ASSERT(strcmp(esc, "~/a\\ b\\&c\\~") == 0 &&
                       strcmp(raw, "~/a b&c~") == 0,
                   "escaping keeps a leading ~ and round-trips");
}

/* searches (sites.h, i6a): `!KEY q`, `? q`, `KEY q` when KEY is no
 * command; a KEY that is one only offers it; the history's `!KEY q` */
static void test_search(CTUI_WM_LAUNCHER *l) {
  char err[128];
  ctui_wm_sites_merge(
      &l->sites,
      "{\"default\": \"ddg\", \"sites\": {"
      "\"ddg\": {\"name\": \"DDG\", \"url\": \"https://d.example/?q={q}\"},"
      "\"gh\": {\"name\": \"GitHub\", \"url\": \"https://gh.example/?q={q}\","
      " \"home\": \"https://gh.example/\", \"aliases\": [\"git\"]},"
      "\"htop\": {\"name\": \"Htop\", \"url\": \"https://h.example/{q}\"},"
      "\"evil\": {\"name\": \"Evil\", \"url\": \"file:///etc/{q}\"}}}",
      0, err, sizeof err);
  char arg[4096], url[4096], canon[512];
  const CTUI_WM_SITE *site = NULL;
  CTUI_TEST_ASSERT(
      ctui_wm_launcher_search(l, "  gh  two words ", &site, url, sizeof url,
                              canon, sizeof canon) == 2 &&
          strcmp(url, "https://gh.example/?q=two%20words") == 0 &&
          strcmp(canon, "!gh two words") == 0 &&
          strcmp(site->name, "GitHub") == 0,
      "`gh two words`: a search, kept as `!gh two words` (%s)", canon);
  CTUI_TEST_ASSERT(ctui_wm_launcher_search(l, "htop x", NULL, url, sizeof url,
                                           canon, sizeof canon) == 1 &&
                       ctui_wm_launcher_search(l, "!htop x", NULL, url,
                                               sizeof url, canon,
                                               sizeof canon) == 2,
                   "a key that is a command too: only with !");
  CTUI_TEST_ASSERT(ctui_wm_launcher_search(l, "? what is", NULL, url,
                                           sizeof url, canon,
                                           sizeof canon) == 2 &&
                       strcmp(url, "https://d.example/?q=what%20is") == 0 &&
                       strcmp(canon, "? what is") == 0,
                   "`? q`: the default site");
  CTUI_TEST_ASSERT(ctui_wm_launcher_search(l, "gh", NULL, url, sizeof url,
                                           canon, sizeof canon) == 0 &&
                       ctui_wm_launcher_search(l, "nope x", NULL, url,
                                               sizeof url, canon,
                                               sizeof canon) == 0 &&
                       ctui_wm_launcher_search(l, "?x", NULL, url, sizeof url,
                                               canon, sizeof canon) == 0,
                   "not searches: a bare key, an unknown one, `?x`");
  CTUI_TEST_ASSERT(ctui_wm_launcher_search(l, "!GIT", NULL, url, sizeof url,
                                           canon, sizeof canon) == 2 &&
                       strcmp(url, "https://gh.example/") == 0 &&
                       strcmp(canon, "!gh") == 0,
                   "`!GIT`: an alias in any case, no query = the home");

  ctui_wm_launcher_complete(l, "gh ctui");
  CTUI_TEST_ASSERT(l->arg_mode && l->presel == 0 &&
                       l->cands[0].kind == CTUI_WM_CAND_SITE &&
                       strcmp(l->cands[0].label, "GitHub: ctui") == 0,
                   "the search first and preselected");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(l, "gh ctui", -1, arg, sizeof arg) ==
                           CTUI_WM_RUN_SEARCH &&
                       strcmp(arg, "!gh ctui") == 0,
                   "Enter on the line as typed: the search");
  ctui_wm_launcher_complete(l, "htop -d 5");
  CTUI_TEST_ASSERT(l->presel == -1 && l->cand_count >= 1 &&
                       l->cands[0].kind == CTUI_WM_CAND_SITE,
                   "a command's key: the search offered, not preselected");
  CTUI_TEST_ASSERT(
      ctui_wm_launcher_accept(l, "htop -d 5", -1, arg, sizeof arg) ==
              CTUI_WM_RUN_LINE &&
          ctui_wm_launcher_accept(l, "htop -d 5", 0, arg, sizeof arg) ==
              CTUI_WM_RUN_SEARCH &&
          strcmp(arg, "!htop -d 5") == 0,
      "... Enter runs the command, the search picked searches");
  ctui_wm_launcher_add_zsh(l, "htop -d 5", "g\t1\t\t\t-d\t\t\t\n");
  CTUI_TEST_ASSERT(l->cands[0].kind == CTUI_WM_CAND_SITE &&
                       l->cands[1].kind == CTUI_WM_CAND_ARG,
                   "zsh's matches go after the search offered");

  ctui_wm_launcher_complete(l, "!g");
  CTUI_TEST_ASSERT(!l->arg_mode && l->cand_count == 1 &&
                       strcmp(l->cands[0].label, "!gh") == 0 &&
                       strcmp(l->cands[0].insert, "!gh ") == 0,
                   "`!g`: the sites it may be (by key or alias, once)");
  ctui_wm_launcher_complete(l, "!");
  CTUI_TEST_ASSERT(l->cand_count == 4, "`!`: every site (%d)", l->cand_count);
  ctui_wm_launcher_complete(l, "?");
  CTUI_TEST_ASSERT(l->cand_count == 1 && strcmp(l->cands[0].insert, "? ") == 0,
                   "`?`: the default");
  ctui_wm_launcher_complete(l, "htop");
  int k = -1, x = -1;
  for (int i = 0; i < l->cand_count; i++) {
    k = l->cands[i].kind == CTUI_WM_CAND_SITE ? i : k;
    x = l->cands[i].kind == CTUI_WM_CAND_EXEC ? i : x;
  }
  CTUI_TEST_ASSERT(x >= 0 && k > x && strcmp(l->cands[k].insert, "!htop ") == 0,
                   "a bare key that's a command: the command first, the "
                   "search after it (as `!htop `)");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(l, "htop", k, arg, sizeof arg) ==
                           CTUI_WM_RUN_SEARCH &&
                       strcmp(arg, "!htop") == 0,
                   "... Enter on it: the site's home");

  ctui_wm_launcher_hist_add(l, 0, "!gh ctui-wm", 1000000);
  ctui_wm_launcher_complete(l, "gh ctui");
  int h = -1;
  for (int i = 0; i < l->cand_count; i++) {
    h = l->cands[i].kind == CTUI_WM_CAND_LINE ? i : h;
  }
  CTUI_TEST_ASSERT(h > 0 && strcmp(l->cands[h].label, "!gh ctui-wm") == 0,
                   "the history's `!gh ctui-wm` matches `gh ctui` too");
  CTUI_TEST_ASSERT(ctui_wm_launcher_accept(l, "gh ctui", h, arg, sizeof arg) ==
                           CTUI_WM_RUN_SEARCH &&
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

  ctui_wm_sites_free(&l->sites);
  ctui_wm_launcher_complete(l, "gh ctui");
  CTUI_TEST_ASSERT(l->presel == -1 &&
                       ctui_wm_launcher_accept(l, "gh ctui", -1, arg,
                                               sizeof arg) == CTUI_WM_RUN_LINE,
                   "no sites: a command line as before");
}

static void test_history(CTUI_WM_LAUNCHER *l) {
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
  CTUI_WM_LAUNCHER r;
  ctui_wm_launcher_init(&r);
  CTUI_TEST_ASSERT(ctui_wm_launcher_hist_read(&r, path) == 0 &&
                       r.hist_count == 3 && r.hist[1].app &&
                       strcmp(r.hist[2].key, "c \"quoted\"") == 0 &&
                       r.hist[0].count == 2 && r.hist[2].last == 300,
                   "and read back the same");
  CTUI_TEST_ASSERT(ctui_wm_launcher_hist_read(&r, "/nonexistent/x.json") == 0,
                   "a missing file is an empty history, not an error");
  ctui_wm_launcher_free(&r);
  ctui_wm_launcher_free(&h);
  (void)l;
}

static void test_popup(CTUI_WM_LAUNCHER *src) {
  CTUI_WM_LAUNCHVIEW lv = ctui_wm_launchview_make();
  /* borrow the scratch index/PATH/home (freed with src, not here) */
  lv.l.apps = src->apps;
  lv.l.execs = src->execs;
  lv.l.exec_count = src->exec_count;
  lv.l.home = src->home;
  ctui_wm_launchview_refresh(&lv);

  CTUI_TEST_ASSERT(type(&lv, "fire") & CTUI_WM_LAUNCHVIEW_REDRAW,
                   "typing redraws");
  CTUI_SCREEN *screen = render_lv(&lv, 8, 70);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "\xe2\x80\xba fire") &&
                       ctui_test_row_contains(screen, 0, " 3"),
                   "the line and the count on top");
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 1, "  Firewall  app") &&
          ctui_test_row_contains(screen, 2, "  fire-starter  command"),
      "the candidates with their kind");
  CTUI_TEST_ASSERT(cell_at(screen, 1, 3)->bg == lv.sel_bg &&
                       cell_at(screen, 2, 3)->bg != lv.sel_bg,
                   "the first is selected");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 7, "run") &&
                       ctui_test_row_contains(screen, 7, "in a tab"),
                   "the hint row at the bottom");
  ctui_screen_free(screen);
  /* in a look: the line a field, the list a list box, the selection's bar
   * inside its edges */
  drawn_begin();
  screen = render_lv(&lv, 8, 70);
  const CTUI_DRAWN_PUT *p = lv.under.put;
  CTUI_TEST_ASSERT(lv.under.nput == 3 && p[0].row == 1 && p[1].row == 2 &&
                       p[1].col == 1 && p[1].cols == 70 && p[1].rows == 6 &&
                       p[1].z < p[2].z && p[2].row == 2 && p[2].col == 2 &&
                       p[2].cols == 68,
                   "in a look: a field, a list box under the list, the bar "
                   "within it (%d)",
                   lv.under.nput);
  ctui_screen_free(screen);
  drawn_end();
  ctui_drawn_under_clear(&lv.under);

  char out[4200];
  int what = press(&lv, CTUI_KEY_ENTER, 0, out, sizeof out);
  CTUI_TEST_ASSERT(
      what == (CTUI_WM_LAUNCHVIEW_SEND | CTUI_WM_LAUNCHVIEW_CLOSE) &&
          strcmp(out, "{\"cmd\":\"launcher\",\"action\":\"run\","
                      "\"kind\":\"app\",\"mode\":\"\","
                      "\"arg\":\"firewall.desktop\"}") == 0,
      "Enter runs the app and closes: %s", out);
  press(&lv, CTUI_KEY_DOWN, 0, out, sizeof out);
  press(&lv, CTUI_KEY_ENTER, CTUI_MOD_SHIFT, out, sizeof out);
  CTUI_TEST_ASSERT(strstr(out, "\"kind\":\"line\",\"mode\":\"tab\","
                               "\"arg\":\"fire-starter\""),
                   "shift+Enter on a command: in a tab");
  press(&lv, CTUI_KEY_ENTER, CTUI_MOD_CTRL, out, sizeof out);
  CTUI_TEST_ASSERT(strstr(out, "\"mode\":\"place\""),
                   "ctrl+Enter: into the zone");

  press(&lv, CTUI_KEY_TAB, 0, out, sizeof out);
  CTUI_TEST_ASSERT(strcmp(lv.input, "fire-starter ") == 0 && lv.sel == -1 &&
                       lv.l.arg_mode,
                   "Tab takes the selection; with arguments nothing is "
                   "selected");
  type(&lv, "~/Pr");
  press(&lv, CTUI_KEY_TAB, 0, out, sizeof out);
  CTUI_TEST_ASSERT(strcmp(lv.input, "fire-starter ~/Projects/") == 0,
                   "Tab on an argument completes the path (\"%s\")", lv.input);
  press(&lv, CTUI_KEY_ENTER, 0, out, sizeof out);
  CTUI_TEST_ASSERT(strstr(out, "\"arg\":\"fire-starter ~/Projects/\""),
                   "Enter with nothing selected runs the line: %s", out);
  type(&lv, "\x17");
  CTUI_TEST_ASSERT(strcmp(lv.input, "fire-starter ~/") == 0,
                   "ctrl+w drops the last path part (\"%s\")", lv.input);
  type(&lv, "\x15");
  CTUI_TEST_ASSERT(lv.input[0] == '\0' && lv.sel == -1,
                   "ctrl+u clears the line");
  CTUI_TEST_ASSERT(press(&lv, CTUI_KEY_ENTER, 0, out, sizeof out) == 0,
                   "Enter on nothing does nothing");
  CTUI_TEST_ASSERT(press(&lv, CTUI_KEY_ESC, 0, out, sizeof out) ==
                       CTUI_WM_LAUNCHVIEW_CLOSE,
                   "Esc closes");

  /* app icons: asked for once they're shown, drawn once they're in */
  type(&lv, "naut");
  screen = render_lv(&lv, 8, 70);
  ctui_screen_free(screen);
  char *req = ctui_wm_launchview_icon_request(&lv);
  CTUI_TEST_ASSERT(req && strcmp(req, "{\"cmd\":\"launcher\",\"action\":"
                                      "\"icons\",\"names\":[\"folder\"]}") == 0,
                   "a shown app's Icon= is asked for (%s)", req ? req : "none");
  free(req);
  req = ctui_wm_launchview_icon_request(&lv);
  CTUI_TEST_ASSERT(!req, "once");
  free(req);
  char ierr[128];
  CTUI_JSON *icons = ctui_json_parse(
      "{\"launcher_icons\":{\"folder\":\"/f.png\"}}", ierr, sizeof ierr);
  CTUI_TEST_ASSERT(ctui_wm_launchview_load(&lv, icons), "the answer's taken");
  ctui_json_free(icons);
  ctui_icon_enable(1);
  screen = render_lv(&lv, 8, 70);
  CTUI_TEST_ASSERT(
      cell_at(screen, 1, 2)->ch == CTUI_GFX_KITTY_PLACEHOLDER &&
          cell_at(screen, 1, 3)->ch == CTUI_GFX_KITTY_PLACEHOLDER &&
          ctui_test_row_contains(screen, 1, " Files  File Manager") &&
          cell_at(screen, 1, 5)->ch == 'F',
      "the icon in front, the label behind it");
  ctui_screen_free(screen);
  ctui_icon_enable(0);
  ctui_icon_reset();
  type(&lv, "\x15");

  /* the cursor */
  type(&lv, "fire ~/Pr");
  press(&lv, CTUI_KEY_LEFT, CTUI_MOD_CTRL, out, sizeof out);
  press(&lv, CTUI_KEY_LEFT, CTUI_MOD_CTRL, out, sizeof out);
  CTUI_TEST_ASSERT(lv.after == strlen("~/Pr"),
                   "ctrl+left: a word back, / separates (after %zu)", lv.after);
  press(&lv, CTUI_KEY_LEFT, CTUI_MOD_CTRL, out, sizeof out);
  press(&lv, CTUI_KEY_RIGHT, 0, out, sizeof out);
  type(&lv, "x");
  CTUI_TEST_ASSERT(strcmp(lv.input, "fxire ~/Pr") == 0,
                   "typing inserts at the cursor (\"%s\")", lv.input);
  type(&lv, "\x7f");
  CTUI_TEST_ASSERT(strcmp(lv.input, "fire ~/Pr") == 0 && lv.l.cand_count > 0 &&
                       lv.sel == -1,
                   "backspace before it; the part before it completes, "
                   "nothing preselected (%d)",
                   lv.l.cand_count);
  press(&lv, CTUI_KEY_RIGHT, CTUI_MOD_CTRL, out, sizeof out);
  press(&lv, CTUI_KEY_DOWN, 0, out, sizeof out);
  press(&lv, CTUI_KEY_DOWN, 0, out, sizeof out);
  press(&lv, CTUI_KEY_TAB, 0, out, sizeof out);
  CTUI_TEST_ASSERT(strcmp(lv.input, "fire-starter  ~/Pr") == 0 &&
                       lv.after == strlen(" ~/Pr"),
                   "Tab completes what's before it and keeps the rest "
                   "(\"%s\")",
                   lv.input);
  press(&lv, CTUI_KEY_DELETE, 0, out, sizeof out);
  type(&lv, "\x0b");
  CTUI_TEST_ASSERT(strcmp(lv.input, "fire-starter ") == 0 && lv.after == 0,
                   "delete, ctrl+k (\"%s\")", lv.input);
  type(&lv, "a\x01");
  CTUI_TEST_ASSERT(lv.after == strlen(lv.input), "ctrl+a: the start");
  press(&lv, CTUI_KEY_END, 0, out, sizeof out);
  press(&lv, CTUI_KEY_HOME, 0, out, sizeof out);
  press(&lv, CTUI_KEY_RIGHT, CTUI_MOD_CTRL, out, sizeof out);
  type(&lv, "\x15");
  CTUI_TEST_ASSERT(strcmp(lv.input, " a") == 0 && lv.after == 2,
                   "ctrl+u: everything before it (\"%s\")", lv.input);
  type(&lv, "\x05\x17\x17");
  screen = render_lv(&lv, 8, 70);
  CTUI_TEST_ASSERT(
      lv.input[0] == '\0' &&
          ctui_test_row_contains(screen, 0, "\xe2\x80\xba \xe2\x96\x8f"),
      "ctrl+e, ctrl+w; the cursor is drawn");
  ctui_screen_free(screen);
  type(&lv, "echo hello");
  for (int i = 0; i < 5; i++) {
    press(&lv, CTUI_KEY_LEFT, 0, out, sizeof out);
  }
  screen = render_lv(&lv, 8, 70);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "echo \xe2\x96\x8fhello"),
                   "... where it is");
  ctui_screen_free(screen);
  press(&lv, CTUI_KEY_ENTER, 0, out, sizeof out);
  CTUI_TEST_ASSERT(strstr(out, "\"arg\":\"echo hello\""),
                   "Enter runs the whole line: %s", out);
  type(&lv, "\x05\x15");

  type(&lv, "zz-no-such");
  screen = render_lv(&lv, 8, 70);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "runs it as a command"),
                   "no match: says Enter runs it anyway");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(press(&lv, CTUI_KEY_ENTER, 0, out, sizeof out) &&
                       strstr(out, "\"arg\":\"zz-no-such\""),
                   "... and it does");

  /* the history arrives: ranked by it, and a NoDisplay app is offered
   * once it's pinned or in the history */
  type(&lv, "\x15"
            "fire");
  CTUI_TEST_ASSERT(cand_index(&lv.l, "Firewall Helper") < 0,
                   "(a NoDisplay app isn't offered by itself)");
  const char *pins[] = {"secret.desktop", NULL};
  lv.pinned = pins;
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(
      "{\"launcher\":{\"history\":[{\"key\":\"fire-starter --x\","
      "\"app\":false,\"count\":3,\"last\":1}]}}",
      err, sizeof err);
  CTUI_TEST_ASSERT(ctui_wm_launchview_load(&lv, msg) &&
                       cand_index(&lv.l, "Firewall Helper") >= 0 &&
                       cand_index(&lv.l, "fire-starter --x") >= 0,
                   "the history loads; the pinned NoDisplay app is offered");
  ctui_json_free(msg);
  msg = ctui_json_parse("{\"windows\":[]}", err, sizeof err);
  CTUI_TEST_ASSERT(!ctui_wm_launchview_load(&lv, msg),
                   "other messages aren't taken");
  ctui_json_free(msg);

  /* mouse: hover selects, a click runs */
  screen = render_lv(&lv, 8, 70);
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_launchview_mouse(&lv, 2, 5, 0, 1, out, sizeof out) ==
                           CTUI_WM_LAUNCHVIEW_REDRAW &&
                       lv.sel == 1,
                   "hovering row 2 selects the second");
  CTUI_TEST_ASSERT(ctui_wm_launchview_mouse(&lv, 1, 5, 0, 0, out, sizeof out) &
                           CTUI_WM_LAUNCHVIEW_SEND &&
                       strstr(out, "\"kind\":\"app\""),
                   "a click runs the entry under it");
  CTUI_TEST_ASSERT(ctui_wm_launchview_mouse(&lv, 6, 5, 0, 0, out, sizeof out) ==
                       0,
                   "a click below the entries does nothing");

  /* don't free the borrowed parts */
  lv.l.apps = (CTUI_WM_APPS){0};
  lv.l.execs = NULL;
  lv.l.exec_count = 0;
  ctui_wm_launchview_free(&lv);
}

static void test_tasks(void) {
  CTUI_WM_WINLIST wl = ctui_wm_winlist_make(1);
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
  CTUI_TEST_ASSERT(msg && ctui_wm_winlist_load(&wl, msg), "snapshot loads");
  CTUI_TEST_ASSERT(wl.count == 4 && wl.items[0].launcher &&
                       strcmp(wl.items[0].id, "files.desktop") == 0 &&
                       strcmp(wl.items[1].id, "{c}") == 0 &&
                       strcmp(wl.items[2].id, "{a}") == 0 &&
                       strcmp(wl.items[3].id, "{b}") == 0,
                   "pinned first (a launcher for Files, Zen's window), then "
                   "the rest in order");
  CTUI_SCREEN *screen = ctui_screen_create(1, 80);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, &wl, ctui_wm_winlist_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, 1, 80);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, " Files ") &&
                       cell_at(screen, 0, 1)->fg == wl.dim_fg,
                   "the launcher entry is dimmed");
  char out[512];
  CTUI_TEST_ASSERT(ctui_wm_winlist_click(&wl, 0, 1, 0, out, sizeof out) &&
                       strcmp(out, "{\"cmd\":\"launcher\",\"action\":\"run\","
                                   "\"kind\":\"app\",\"mode\":\"\","
                                   "\"arg\":\"files.desktop\"}") == 0,
                   "clicking it starts the app: %s", out);
  CTUI_TEST_ASSERT(!ctui_wm_winlist_click(&wl, 0, 1, 1, out, sizeof out),
                   "a middle click on it does nothing");
  CTUI_TEST_ASSERT(ctui_wm_winlist_cycle(&wl, 1, out, sizeof out) &&
                       strstr(out, "\"{b}\""),
                   "the wheel cycles windows only (after {a} comes {b})");
  CTUI_TEST_ASSERT(ctui_wm_winlist_cycle(&wl, -1, out, sizeof out) &&
                       strstr(out, "\"{c}\""),
                   "(and before {a}, Zen's {c}, skipping Files)");
  ctui_app_free(&app);
  ctui_screen_free(screen);

  wl.pinned = 0;
  ctui_wm_winlist_load(&wl, msg);
  CTUI_TEST_ASSERT(wl.count == 3 && !wl.items[0].launcher &&
                       strcmp(wl.items[0].id, "{a}") == 0,
                   "\"pinned\": false: just the windows");
  ctui_wm_winlist_clear(&wl);
  ctui_json_free(msg);
}

static void test_kwin(void) {
  CTUI_WM_WINDOWS k;
  CTUI_WM_KWIN kw;
  ctui_wm_windows_init(&k);
  ctui_wm_kwin_attach(&kw, &k);
  char err[128] = "";
  CTUI_JSON *e1 = ctui_json_parse(
      "{\"ev\":\"window\",\"id\":\"{a}\",\"caption\":\"A\"}", err, sizeof err);
  CTUI_JSON *e2 = ctui_json_parse(
      "{\"ev\":\"window\",\"id\":\"{b}\",\"caption\":\"B\"}", err, sizeof err);
  ctui_wm_windows_event(&k, e1);
  unsigned before = k.next_seq;
  ctui_wm_windows_event(&k, e2);
  ctui_wm_windows_event(&k, e1);
  CTUI_TEST_ASSERT(k.windows[1].seq == before && k.windows[0].seq < before &&
                       k.next_seq == before + 1,
                   "each new window gets the next seq; updates keep theirs");
  CTUI_TEST_ASSERT(
      ctui_wm_windows_place(&k, "{b}", "DP-1", 425, 32, 2112, 1310) == 0 &&
          kw.queued == 1,
      "a place command queues");
  CTUI_TEST_ASSERT(strcmp(kw.queue[0], "{\"action\":\"place\",\"id\":\"{b}\","
                                       "\"output\":\"DP-1\",\"x\":425,"
                                       "\"y\":32,\"w\":2112,\"h\":1310}") == 0,
                   "as JSON the script reads: %s", kw.queue[0]);
  CTUI_TEST_ASSERT(ctui_wm_windows_place(&k, "{nope}", "DP-1", 0, 0, 1, 1) ==
                       -1,
                   "not for an unknown window");
  CTUI_BUF script = {0};
  ctui_wm_kwin_script(&script, "org.test");
  CTUI_TEST_ASSERT(strstr(script.s, "c.action === \"place\"") &&
                       strstr(script.s, "w.frameGeometry ="),
                   "the script knows the place action");
  free(script.s);
  ctui_json_free(e1);
  ctui_json_free(e2);
  ctui_wm_windows_free(&k);
}

static void test_config(void) {
  char path[4200], err[512];
  snprintf(path, sizeof path, "%s/config.json", g_dir);
  write_file("config.json",
             "{\"launcher\": {\"pinned\": [\"zen.desktop\", \"kitty.desktop\"],"
             " \"zone\": \"DP-1/main\", \"width\": \"50%\"},"
             " \"screens\": {\"DP-1\": {\"zones\": {}}}}",
             0644);
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(path, err, sizeof err);
  CTUI_TEST_ASSERT(
      cfg && cfg->launcher.enabled &&
          strcmp(cfg->launcher.pinned[1], "kitty.desktop") == 0 &&
          !cfg->launcher.pinned[2] &&
          strcmp(cfg->launcher.zone, "DP-1/main") == 0 &&
          cfg->launcher.width.percent && cfg->launcher.lines == 14 &&
          cfg->launcher.history == 200,
      "the launcher config parses, with defaults (%s)", cfg ? "" : err);
  ctui_wm_config_free(cfg);
  write_file("config.json", "{\"screens\": {}}", 0644);
  cfg = ctui_wm_config_load(path, err, sizeof err);
  CTUI_TEST_ASSERT(cfg && !cfg->launcher.enabled && cfg->launcher.pinned &&
                       !cfg->launcher.pinned[0],
                   "absent: off, with an empty pinned list");
  ctui_wm_config_free(cfg);
  write_file("config.json",
             "{\"launcher\": {\"pinned\": [\"a\", 3]}, \"screens\": {}}", 0644);
  cfg = ctui_wm_config_load(path, err, sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "pinned"), "a bad pin is an error");
  write_file("config.json",
             "{\"launcher\": {\"zone\": \"main\"}, \"screens\": {}}", 0644);
  cfg = ctui_wm_config_load(path, err, sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "zone"), "so is a zone without a "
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
  CTUI_WM_LAUNCHER l;
  ctui_wm_launcher_init(&l);
  test_scan(&l.apps);
  test_complete(&l);
  test_history(&l);
  test_search(&l);
  test_popup(&l);
  ctui_wm_launcher_free(&l);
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
