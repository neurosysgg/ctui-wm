/* ctui-dial without a screen (notes/dial.md): the "dial" config, the
 * recent directories and their shared file (launcher/dirs.h), the rows a
 * filter leaves, the digit keys, what a pick runs and the argv that execs
 * it. Its screen and the exec into the shell are checked by
 * tools/screens/dial.c and by hand under pty_harness (HISTORY.md). */
/* mkdtemp/setenv are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "base/config.h"
#include "dial/dial.h"
#include "launcher/dirs.h"
#include "launcher/launcher.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_dir[] = "/tmp/ctui-wm-dial-XXXXXX";

static void make_dir(const char *rel) {
  char path[4096];
  snprintf(path, sizeof path, "%s/%s", g_dir, rel);
  mkdir(path, 0700);
}

static void write_file(const char *rel, const char *text) {
  char path[4096];
  snprintf(path, sizeof path, "%s/%s", g_dir, rel);
  FILE *file = fopen(path, "w");

  CTUI_TEST_ASSERT(file != NULL, "can't write %s", path);
  if (file) {
    fputs(text, file);
    fclose(file);
  }
}

static CTUI_WM_CONFIG *parse(const char *dial, char *err, size_t cap) {
  char text[2048];
  snprintf(text, sizeof text, "{\"screens\": {}%s%s}",
           dial ? ", \"dial\": " : "", dial ? dial : "");
  return ctui_wm_config_parse(text, "t", err, cap);
}

static void test_config(void) {
  char err[512] = "";
  CTUI_WM_CONFIG *config = parse(NULL, err, sizeof err);

  CTUI_TEST_ASSERT(config && !config->dial.enabled && config->dial.recent == 8,
                   "no \"dial\": off, 8 recent");
  ctui_wm_config_free(config);
  config =
      parse("{\"pinned\": [{\"dir\": \"~/p\"}, {\"app\": \"x.desktop\", "
            "\"label\": \"X\"}, {\"run\": \"ssh nas\", \"dir\": \"/tmp\"}],"
            " \"recent\": 3}",
            err, sizeof err);
  CTUI_TEST_ASSERT(config && config->dial.enabled &&
                       config->dial.tile_count == 3 && config->dial.recent == 3,
                   "three tiles, 3 recent (%s)", err);
  CTUI_TEST_ASSERT(config && !config->dial.on_exit_dial,
                   "\"on_exit\" unset: a pane closes as before");

  if (config) {
    const CTUI_WM_DIAL_TILE *tile = config->dial.tiles;
    CTUI_TEST_ASSERT(tile[0].kind == CTUI_WM_DIAL_DIR &&
                         strcmp(tile[0].dir, "~/p") == 0 && !tile[0].label,
                     "a dir tile");
    CTUI_TEST_ASSERT(tile[1].kind == CTUI_WM_DIAL_APP &&
                         strcmp(tile[1].label, "X") == 0,
                     "an app tile with its label");
    CTUI_TEST_ASSERT(tile[2].kind == CTUI_WM_DIAL_RUN &&
                         strcmp(tile[2].dir, "/tmp") == 0,
                     "a run tile with its folder");
  }

  ctui_wm_config_free(config);
  config = parse("{\"on_exit\": \"dial\"}", err, sizeof err);
  CTUI_TEST_ASSERT(config && config->dial.on_exit_dial,
                   "\"on_exit\": \"dial\" (%s)", err);
  ctui_wm_config_free(config);
  config = parse("{\"pinned\": [{\"dir\": \"/\"}], \"workspaces\": [{\"name\": "
                 "\"code\", \"layout\": \"halves\", \"panes\": [{\"run\": "
                 "\"claude\", \"dir\": \"ask\"}, {\"run\": \"ctui-top\"}]}]}",
                 err, sizeof err);
  CTUI_TEST_ASSERT(config && config->dial.ws_count == 1 &&
                       config->dial.workspaces[0].pane_count == 2 &&
                       config->dial.workspaces[0].asks &&
                       config->dial.tile_count == 2 &&
                       config->dial.tiles[1].kind == CTUI_WM_DIAL_WORKSPACE &&
                       strcmp(config->dial.tiles[1].label, "code") == 0,
                   "a workspace: a tile after the pinned ones (%s)", err);
  ctui_wm_config_free(config);
  config = parse("{\"on_exit\": \"close\"}", err, sizeof err);
  CTUI_TEST_ASSERT(config && !config->dial.on_exit_dial,
                   "\"on_exit\": \"close\"");
  ctui_wm_config_free(config);
  static const char *const bad[] = {
      "[]",
      "{\"pinned\": {}}",
      "{\"pinned\": [{}]}",
      "{\"pinned\": [{\"app\": \"x\", \"dir\": \"/\"}]}",
      "{\"pinned\": [{\"dir\": 3}]}",
      "{\"pinned\": [{\"dir\": \"\"}]}",
      "{\"pinned\": [{\"dir\": \"/\", \"colour\": \"red\"}]}",
      "{\"recent\": -1}",
      "{\"recent\": \"8\"}",
      "{\"tiles\": []}",
      "{\"on_exit\": \"shell\"}",
      "{\"on_exit\": true}",
      "{\"workspaces\": {}}",
      "{\"workspaces\": [{\"name\": \"x\", \"layout\": \"tiles\", "
      "\"panes\": [{}]}]}",
      "{\"workspaces\": [{\"name\": \"x\", \"layout\": \"halves\", "
      "\"panes\": [{}, {}, {}]}]}",
      "{\"workspaces\": [{\"name\": \"x\", \"layout\": \"halves\", "
      "\"panes\": []}]}",
      "{\"workspaces\": [{\"name\": \"x\", \"layout\": \"halves\", "
      "\"panes\": [{\"run\": \"a\\tb\"}]}]}",
      "{\"workspaces\": [{\"layout\": \"halves\", \"panes\": [{}]}]}",
  };

  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    err[0] = '\0';
    config = parse(bad[i], err, sizeof err);
    CTUI_TEST_ASSERT(!config && strstr(err, "dial"), "refused: %s (%s)", bad[i],
                     err);
    ctui_wm_config_free(config);
  }
}

static int never(const char *path) { return strstr(path, "gone") == NULL; }

static void test_dirs(void) {
  CTUI_WM_DIRS dirs = {.max = 3};
  long now = 1000000;

  CTUI_TEST_ASSERT(ctui_wm_dirs_add(&dirs, "/a/b/", now) == 1 &&
                       strcmp(dirs.d[0].path, "/a/b") == 0,
                   "a trailing slash dropped");
  CTUI_TEST_ASSERT(!ctui_wm_dirs_add(&dirs, "/", now) &&
                       !ctui_wm_dirs_add(&dirs, getenv("HOME"), now) &&
                       !ctui_wm_dirs_add(&dirs, "rel", now) && dirs.count == 1,
                   "/, home and relative paths aren't kept");
  ctui_wm_dirs_add(&dirs, "/a/b", now + 10);
  CTUI_TEST_ASSERT(dirs.count == 1 && dirs.d[0].count == 2 &&
                       dirs.d[0].last == now + 10,
                   "a second visit counts");
  ctui_wm_dirs_add(&dirs, "/old", now - 40 * 86400);
  ctui_wm_dirs_add(&dirs, "/c", now);
  ctui_wm_dirs_add(&dirs, "/d", now);
  CTUI_TEST_ASSERT(dirs.count == 3, "at most max");
  int old = 0;

  for (int i = 0; i < dirs.count; i++) {
    old |= strcmp(dirs.d[i].path, "/old") == 0;
  }

  CTUI_TEST_ASSERT(!old, "the weakest made room");
  ctui_wm_dirs_rank(&dirs, now);
  CTUI_TEST_ASSERT(strcmp(dirs.d[0].path, "/a/b") == 0 &&
                       strcmp(dirs.d[1].path, "/c") == 0 &&
                       strcmp(dirs.d[2].path, "/d") == 0,
                   "ranked: most visits, then the path");
  ctui_wm_dirs_add(&dirs, "/gone", now);
  CTUI_TEST_ASSERT(ctui_wm_dirs_prune(&dirs, never) == 1 && dirs.count == 2,
                   "a gone one pruned (%d)", dirs.count);
  ctui_wm_dirs_free(&dirs);

  /* the shared file, two writers in turn */
  char file[4200];
  snprintf(file, sizeof file, "%s/dirs.json", g_dir);
  CTUI_TEST_ASSERT(ctui_wm_dirs_note(file, "/x", now) == 0 &&
                       ctui_wm_dirs_note(file, "/y", now + 1) == 0 &&
                       ctui_wm_dirs_note(file, "/x", now + 2) == 0,
                   "noted");
  CTUI_TEST_ASSERT(ctui_wm_dirs_note(file, "/", now) == 0,
                   "/ noted as nothing");
  CTUI_WM_DIRS back = {0};

  CTUI_TEST_ASSERT(ctui_wm_dirs_read(&back, file) == 0 && back.count == 2,
                   "read back (%d)", back.count);
  ctui_wm_dirs_rank(&back, now + 2);
  CTUI_TEST_ASSERT(back.count == 2 && strcmp(back.d[0].path, "/x") == 0 &&
                       back.d[0].count == 2 && back.d[0].last == now + 2,
                   "the file keeps counts and times");
  ctui_wm_dirs_free(&back);
  write_file("junk.json", "{nope");
  snprintf(file, sizeof file, "%s/junk.json", g_dir);
  CTUI_TEST_ASSERT(ctui_wm_dirs_read(&back, file) == -1 && back.count == 0,
                   "junk reads as empty");
  snprintf(file, sizeof file, "%s/missing.json", g_dir);
  CTUI_TEST_ASSERT(ctui_wm_dirs_read(&back, file) == 0 && back.count == 0,
                   "missing reads as empty");
  ctui_wm_dirs_free(&back);

  char path[4200];
  char st[4200];

  snprintf(st, sizeof st, "%s/state", g_dir);
  setenv("XDG_STATE_HOME", st, 1);
  ctui_wm_dirs_path(path, sizeof path);
  snprintf(file, sizeof file, "%s/state/ctui-wm/dirs.json", g_dir);
  struct stat info;

  snprintf(st, sizeof st, "%s/state/ctui-wm", g_dir);
  CTUI_TEST_ASSERT(strcmp(path, file) == 0 && stat(st, &info) == 0,
                   "the shared path, its folder made: %s", path);
}

/* a launcher with one GUI app and one terminal app in g_dir/apps */
static void launcher_setup(CTUI_WM_LAUNCHER *launcher) {
  make_dir("apps");
  write_file("apps/gui.desktop", "[Desktop Entry]\nType=Application\n"
                                 "Name=Gooey\nExec=gooey %U\n");
  write_file("apps/term.desktop", "[Desktop Entry]\nType=Application\n"
                                  "Name=Termy\nExec=termy --it's\n"
                                  "Terminal=true\n");
  char apps[4200];
  snprintf(apps, sizeof apps, "%s/apps", g_dir);
  const char *dirs[] = {apps, NULL};

  ctui_wm_launcher_init(launcher);
  launcher->home = g_dir;
  ctui_wm_apps_scan(&launcher->apps, dirs);
  ctui_wm_launcher_scan_path(launcher, "/nonexistent");
}

static void test_rows(void) {
  char err[512] = "";
  char text[1024];
  snprintf(text, sizeof text,
           "{\"pinned\": [{\"dir\": \"~/proj\"}, {\"app\": \"gui.desktop\"},"
           " {\"app\": \"term.desktop\"}, {\"run\": \"ssh nas\", \"label\":"
           " \"nas\"}, {\"app\": \"missing.desktop\"}], \"recent\": 2}");
  CTUI_WM_CONFIG *config = parse(text, err, sizeof err);

  CTUI_TEST_ASSERT(config != NULL, "config (%s)", err);
  if (!config) {
    return;
  }

  CTUI_WM_LAUNCHER launcher;
  launcher_setup(&launcher);
  make_dir("proj");
  make_dir("music");
  CTUI_WM_DIRS dirs = {0};
  long now = 2000000;
  char music_path[4200];

  snprintf(music_path, sizeof music_path, "%s/music", g_dir);
  ctui_wm_dirs_add(&dirs, music_path, now);
  ctui_wm_dirs_add(&dirs, "/srv/projects", now);
  ctui_wm_dirs_add(&dirs, "/srv/projects", now);
  ctui_wm_dirs_add(&dirs, "/var/three", now);
  CTUI_WM_DIAL dial;
  ctui_wm_dial_init(&dial, &config->dial, &launcher, &dirs, "/here", now);
  CTUI_TEST_ASSERT(dirs.count == 0 && dial.dirs.count == 3, "dirs taken over");

  ctui_wm_dial_filter(&dial, "");
  CTUI_TEST_ASSERT(dial.tile_rows == 5 && dial.dir_rows == 2 &&
                       dial.row_count == 7,
                   "empty: every tile, recent dirs (%d %d %d)", dial.tile_rows,
                   dial.dir_rows, dial.row_count);
  CTUI_TEST_ASSERT(
      dial.rows[0].key == 1 && dial.rows[4].key == 5 &&
          dial.rows[5].kind == CTUI_WM_DIAL_ROW_DIR && dial.rows[5].key == 1 &&
          strcmp(dial.dirs.d[dial.rows[5].index].path, "/srv/projects") == 0,
      "digits, the most visited dir first");
  char label[512];

  ctui_wm_dial_tile_label(&dial, 0, label, sizeof label);
  CTUI_TEST_ASSERT(strcmp(label, "~/proj") == 0, "dir label: %s", label);
  ctui_wm_dial_tile_label(&dial, 1, label, sizeof label);
  CTUI_TEST_ASSERT(strcmp(label, "Gooey") == 0, "app label: %s", label);
  ctui_wm_dial_tile_label(&dial, 3, label, sizeof label);
  CTUI_TEST_ASSERT(strcmp(label, "nas") == 0, "own label: %s", label);
  ctui_wm_dial_tile_label(&dial, 4, label, sizeof label);
  CTUI_TEST_ASSERT(strcmp(label, "missing.desktop") == 0,
                   "a missing app's id: %s", label);
  CTUI_TEST_ASSERT(ctui_wm_dial_key_row(&dial, 2, 0) == 1 &&
                       ctui_wm_dial_key_row(&dial, 2, 1) == 6 &&
                       ctui_wm_dial_key_row(&dial, 3, 1) == -1 &&
                       ctui_wm_dial_key_row(&dial, 0, 0) == -1,
                   "digit keys");

  CTUI_WM_DIAL_ACT act;
  CTUI_TEST_ASSERT(ctui_wm_dial_accept(&dial, "", -1, &act) ==
                           CTUI_WM_DIAL_SHELL &&
                       strcmp(act.cwd, "/here") == 0,
                   "Enter on nothing: the shell here");
  snprintf(music_path, sizeof music_path, "%s/proj", g_dir);
  CTUI_TEST_ASSERT(ctui_wm_dial_accept(&dial, "", 0, &act) ==
                           CTUI_WM_DIAL_SHELL &&
                       strcmp(act.cwd, music_path) == 0,
                   "a dir tile: the shell there (%s)", act.cwd);
  CTUI_TEST_ASSERT(
      ctui_wm_dial_accept(&dial, "", 1, &act) == CTUI_WM_DIAL_GUI &&
          strcmp(act.arg, "gui.desktop") == 0 && strcmp(act.cwd, "/here") == 0,
      "a GUI app: started elsewhere");
  CTUI_TEST_ASSERT(ctui_wm_dial_accept(&dial, "", 2, &act) ==
                           CTUI_WM_DIAL_LINE &&
                       strcmp(act.arg, "'termy' '--it'\\''s'") == 0,
                   "a terminal app: its argv quoted as a line (%s)", act.arg);
  CTUI_TEST_ASSERT(
      ctui_wm_dial_accept(&dial, "", 3, &act) == CTUI_WM_DIAL_LINE &&
          strcmp(act.arg, "ssh nas") == 0 && strcmp(act.cwd, "/here") == 0,
      "a run tile");
  CTUI_TEST_ASSERT(ctui_wm_dial_accept(&dial, "", 4, &act) == CTUI_WM_DIAL_NONE,
                   "a missing app: nothing");
  CTUI_TEST_ASSERT(ctui_wm_dial_accept(&dial, "", 5, &act) ==
                           CTUI_WM_DIAL_SHELL &&
                       strcmp(act.cwd, "/srv/projects") == 0,
                   "a recent dir");

  ctui_wm_dial_filter(&dial, "pro");
  CTUI_TEST_ASSERT(
      dial.tile_rows == 1 && dial.rows[0].index == 0 && dial.dir_rows == 1 &&
          dial.rows[1].kind == CTUI_WM_DIAL_ROW_DIR,
      "\"pro\": the tile and the dir (%d %d)", dial.tile_rows, dial.dir_rows);
  ctui_wm_dial_filter(&dial, "goo");
  int app = -1;

  for (int i = 0; i < dial.row_count; i++) {
    if (dial.rows[i].kind == CTUI_WM_DIAL_ROW_CAND &&
        launcher.cands[dial.rows[i].index].kind == CTUI_WM_CAND_APP) {
      app = i;
    }
  }

  CTUI_TEST_ASSERT(dial.tile_rows == 1 && app > 0,
                   "\"goo\": the tile and the launcher's app");
  CTUI_TEST_ASSERT(app > 0 && ctui_wm_dial_accept(&dial, "goo", app, &act) ==
                                  CTUI_WM_DIAL_GUI,
                   "the launcher's app: started elsewhere");
  ctui_wm_dial_filter(&dial, "ls -la");
  CTUI_TEST_ASSERT(dial.tile_rows == 0 && dial.dir_rows == 0,
                   "a line with arguments: no tiles or dirs");
  CTUI_TEST_ASSERT(
      ctui_wm_dial_accept(&dial, "ls -la", -1, &act) == CTUI_WM_DIAL_LINE &&
          strcmp(act.arg, "ls -la") == 0 && strcmp(act.cwd, "/here") == 0,
      "the line as typed runs here");
  /* Tier 2: zsh's answer replaces the launcher's paths, for that line */
  dial.zsh_rows = "opt\t1\t\t\t--almost-all\t\t\tlist . and ..\n"
                  "opt\t1\t\t\t--author\t\t\t\n";
  ctui_wm_dial_filter(&dial, "ls --a");
  int zone_cols = 0;

  for (int i = 0; i < dial.row_count; i++) {
    zone_cols += dial.rows[i].kind == CTUI_WM_DIAL_ROW_CAND &&
                 launcher.cands[dial.rows[i].index].kind == CTUI_WM_CAND_ARG;
  }

  CTUI_TEST_ASSERT(
      zone_cols == 2 && !launcher.zsh &&
          strcmp(launcher.cands[dial.rows[0].index].label, "--almost-all") == 0,
      "zsh's rows as the candidates, in its order (%d); the "
      "launcher's zsh flag left off",
      zone_cols);
  ctui_wm_dial_filter(&dial, "goo");
  CTUI_TEST_ASSERT(dial.tile_rows > 0, "a first word: zsh's rows not used");
  dial.zsh_rows = NULL;
  ctui_wm_dial_filter(&dial, "~/mu");
  int dir = -1;

  for (int i = 0; i < dial.row_count; i++) {
    if (dial.rows[i].kind == CTUI_WM_DIAL_ROW_CAND &&
        launcher.cands[dial.rows[i].index].kind == CTUI_WM_CAND_PATH) {
      dir = i;
    }
  }

  snprintf(music_path, sizeof music_path, "%s/music", g_dir);
  CTUI_TEST_ASSERT(dir >= 0 &&
                       ctui_wm_dial_accept(&dial, "~/mu", dir, &act) ==
                           CTUI_WM_DIAL_SHELL &&
                       strcmp(act.cwd, music_path) == 0,
                   "a typed path to a folder: the shell there (%s)", act.cwd);

  char *argv[6];
  ctui_wm_dial_accept(&dial, "", -1, &act);
  ctui_wm_dial_argv("/bin/zsh", &act, argv);
  CTUI_TEST_ASSERT(strcmp(argv[0], "/bin/zsh") == 0 && !argv[1],
                   "a shell: just the shell");
  snprintf(act.arg, sizeof act.arg, "ls");
  act.kind = CTUI_WM_DIAL_LINE;
  ctui_wm_dial_argv("/bin/zsh", &act, argv);
  CTUI_TEST_ASSERT(strcmp(argv[1], "-ic") == 0 &&
                       strcmp(argv[3], "/bin/zsh") == 0 &&
                       strcmp(argv[4], "ls") == 0 && !argv[5],
                   "a line: eval'd, the shell exec'd after it");
  ctui_wm_dial_argv("/usr/bin/fish", &act, argv);
  CTUI_TEST_ASSERT(strstr(argv[2], "$argv[2]") != NULL, "fish's own form");

  ctui_wm_dial_free(&dial);

  /* the Meta launcher's recent folders (launcher.h): by their last part */
  snprintf(music_path, sizeof music_path, "%s/music", g_dir);
  ctui_wm_dirs_add(&launcher.dirs, music_path, now);
  ctui_wm_dirs_add(&launcher.dirs, "/srv/mus box", now);
  launcher.now = now;
  ctui_wm_launcher_complete(&launcher, "mus");
  int found = 0;
  int outside = 0;

  for (int i = 0; i < launcher.cand_count; i++) {
    const CTUI_WM_CAND *cand = &launcher.cands[i];
    if (cand->kind == CTUI_WM_CAND_PATH &&
        strcmp(cand->label, "~/music") == 0 &&
        strcmp(cand->insert, "~/music/") == 0 && cand->is_dir) {
      found = i + 1;
    }

    outside |= cand->kind == CTUI_WM_CAND_PATH &&
               strcmp(cand->insert, "/srv/mus\\ box/") == 0;
  }

  CTUI_TEST_ASSERT(found && outside,
                   "the launcher offers recent folders, home's as ~, "
                   "escaped");
  char arg[4200];

  CTUI_TEST_ASSERT(found &&
                       ctui_wm_launcher_accept(&launcher, "mus", found - 1, arg,
                                               sizeof arg) ==
                           CTUI_WM_RUN_OPEN &&
                       strcmp(arg, music_path) == 0,
                   "Enter on one opens it (%s)", arg);
  ctui_wm_launcher_complete(&launcher, "zzz");
  CTUI_TEST_ASSERT(launcher.cand_count == 0, "no match, no folder");
  ctui_wm_launcher_free(&launcher);
  ctui_wm_config_free(config);
}

/* the programs' folders (notes/dial.md calls 6-7): progs.json's entries,
 * a tile's program, the tile opened on them, a pick run there */
static void test_progs(void) {
  CTUI_WM_DIRS places = {0};
  long now = 3000000;

  ctui_wm_dirs_add_prog(&places, "claude", "/w/a", now - 100);
  ctui_wm_dirs_add_prog(&places, "claude", "/w/b", now);
  ctui_wm_dirs_add_prog(&places, "claude", "/w/b", now);
  ctui_wm_dirs_add_prog(&places, "termy", "/w/a", now);
  ctui_wm_dirs_add(&places, "/w/a", now);
  CTUI_TEST_ASSERT(places.count == 4,
                   "a program and a folder are one entry (%d)", places.count);
  ctui_wm_dirs_rank(&places, now);
  int idx[8];
  int total = ctui_wm_dirs_of_prog(&places, "claude", idx, 8);
  CTUI_TEST_ASSERT(total == 2 && strcmp(places.d[idx[0]].path, "/w/b") == 0 &&
                       places.d[idx[0]].count == 2,
                   "claude's folders, the more used first");
  CTUI_BUF buf = {0};
  ctui_wm_dirs_json(&places, &buf);
  CTUI_JSON *doc = ctui_json_parse(buf.s, NULL, 0);
  CTUI_WM_DIRS back = {0};

  CTUI_TEST_ASSERT(doc && ctui_wm_dirs_load(&back, doc) && back.count == 4 &&
                       ctui_wm_dirs_of_prog(&back, "termy", idx, 8) == 1 &&
                       strstr(buf.s, "\"prog\":\"claude\""),
                   "the program kept through JSON (%s)", buf.s);
  ctui_json_free(doc);
  free(buf.s);
  ctui_wm_dirs_free(&back);
  char file[4200];

  snprintf(file, sizeof file, "%s/progs.json", g_dir);
  CTUI_TEST_ASSERT(ctui_wm_dirs_note_prog(file, "claude", "/w/c", now) == 0 &&
                       ctui_wm_dirs_note_prog(file, "", "/w/c", now) == -1,
                   "noted in the file; a nameless program refused");
  ctui_wm_dirs_read(&back, file);
  CTUI_TEST_ASSERT(back.count == 1 && strcmp(back.d[0].prog, "claude") == 0,
                   "read back");
  ctui_wm_dirs_free(&back);

  char err[512] = "";
  CTUI_WM_CONFIG *config =
      parse("{\"pinned\": [{\"run\": \"claude --resume\"}, {\"run\": "
            "\"claude\", \"dir\": \"/fixed\"}, {\"app\": \"term.desktop\"}, "
            "{\"app\": \"gui.desktop\"}, {\"run\": \"htop\"}]}",
            err, sizeof err);

  CTUI_TEST_ASSERT(config != NULL, "config (%s)", err);
  if (!config) {
    ctui_wm_dirs_free(&places);
    return;
  }

  CTUI_WM_LAUNCHER launcher;
  launcher_setup(&launcher);

  CTUI_WM_DIAL dial;
  ctui_wm_dial_init(&dial, &config->dial, &launcher, NULL, "/here", now);
  ctui_wm_dial_set_progs(&dial, &places);
  char prog[64];

  CTUI_TEST_ASSERT(
      ctui_wm_dial_tile_prog(&dial, 0, prog, sizeof prog) &&
          strcmp(prog, "claude") == 0 &&
          !ctui_wm_dial_tile_prog(&dial, 1, prog, sizeof prog) &&
          ctui_wm_dial_tile_prog(&dial, 2, prog, sizeof prog) &&
          strcmp(prog, "termy") == 0 &&
          !ctui_wm_dial_tile_prog(&dial, 3, prog, sizeof prog),
      "a run tile's first word, a terminal app's argv[0]; not with a fixed "
      "dir, nor a GUI app");
  CTUI_TEST_ASSERT(ctui_wm_dial_tile_dirs(&dial, 0) == 2 &&
                       ctui_wm_dial_tile_dirs(&dial, 2) == 1 &&
                       ctui_wm_dial_tile_dirs(&dial, 4) == 0,
                   "their folders counted");
  CTUI_TEST_ASSERT(!ctui_wm_dial_open(&dial, 4) && dial.open == -1,
                   "a tile without folders isn't opened");
  CTUI_TEST_ASSERT(ctui_wm_dial_open(&dial, 0) && dial.open == 0,
                   "claude opened");
  ctui_wm_dial_filter(&dial, "");
  CTUI_TEST_ASSERT(dial.prog_rows == 2 && dial.row_count == 3 &&
                       dial.rows[0].kind == CTUI_WM_DIAL_ROW_PROGDIR &&
                       dial.rows[0].key == 1 &&
                       dial.rows[2].kind == CTUI_WM_DIAL_ROW_TILE &&
                       dial.rows[2].key == 0,
                   "opened: its folders by digit, then the tile itself on 0");
  CTUI_WM_DIAL_ACT act;
  CTUI_TEST_ASSERT(ctui_wm_dial_key_row(&dial, 1, 0) == 0 &&
                       ctui_wm_dial_accept(&dial, "", 0, &act) ==
                           CTUI_WM_DIAL_LINE &&
                       strcmp(act.cwd, "/w/b") == 0 &&
                       strcmp(act.arg, "claude --resume") == 0,
                   "1: the tile's line in its best folder (%s)", act.cwd);
  CTUI_TEST_ASSERT(ctui_wm_dial_accept(&dial, "", 2, &act) ==
                           CTUI_WM_DIAL_LINE &&
                       strcmp(act.cwd, "/here") == 0,
                   "0: the tile here");
  ctui_wm_dial_filter(&dial, "/w/a");
  CTUI_TEST_ASSERT(dial.prog_rows == 1 &&
                       strcmp(dial.progs.d[dial.rows[0].index].path, "/w/a") ==
                           0,
                   "the line filters the folders");
  ctui_wm_dial_open(&dial, 2);
  ctui_wm_dial_filter(&dial, "");
  CTUI_TEST_ASSERT(ctui_wm_dial_accept(&dial, "", 0, &act) ==
                           CTUI_WM_DIAL_LINE &&
                       strcmp(act.cwd, "/w/a") == 0 && strstr(act.arg, "termy"),
                   "a terminal app in its folder (%s)", act.cwd);
  ctui_wm_dial_open(&dial, -1);
  ctui_wm_dial_filter(&dial, "clau");
  CTUI_TEST_ASSERT(dial.tile_rows == 2 && dial.prog_rows == 2 &&
                       dial.rows[2].kind == CTUI_WM_DIAL_ROW_PROGDIR &&
                       dial.rows[2].tile == 0,
                   "typing claude: its tiles, then its folders (%d %d)",
                   dial.tile_rows, dial.prog_rows);
  ctui_wm_dial_free(&dial);
  ctui_wm_launcher_free(&launcher);
  ctui_wm_config_free(config);
}

/* workspaces (call 8): what the dial's pane runs, the verb for the rest,
 * the asked folder from the program's folders and the recent ones */
static void test_workspaces(void) {
  char err[512] = "";
  CTUI_WM_CONFIG *config = parse(
      "{\"workspaces\": [{\"name\": \"code\", \"layout\": \"halves\", "
      "\"panes\": [{\"run\": \"claude\", \"dir\": \"ask\"}, {\"run\": "
      "\"ctui-top\"}]}, {\"name\": \"quad\", \"layout\": \"quad\", \"panes\": "
      "[{}, {\"run\": \"htop\", \"dir\": \"/var\"}, {\"dir\": \"~/x\"}]}]}",
      err, sizeof err);

  CTUI_TEST_ASSERT(config != NULL, "config (%s)", err);
  if (!config) {
    return;
  }

  CTUI_WM_LAUNCHER launcher;
  launcher_setup(&launcher);

  long now = 4000000;
  CTUI_WM_DIRS dirs = {0};
  CTUI_WM_DIRS places = {0};

  ctui_wm_dirs_add(&dirs, "/w/recent", now);
  ctui_wm_dirs_add(&dirs, "/w/proj", now);
  ctui_wm_dirs_add_prog(&places, "claude", "/w/proj", now);
  CTUI_WM_DIAL dial;
  ctui_wm_dial_init(&dial, &config->dial, &launcher, &dirs, "/here", now);
  ctui_wm_dial_set_progs(&dial, &places);
  ctui_wm_dial_filter(&dial, "");
  CTUI_WM_DIAL_ACT act;
  CTUI_TEST_ASSERT(dial.tile_rows == 2 &&
                       ctui_wm_dial_accept(&dial, "", 1, &act) ==
                           CTUI_WM_DIAL_SHELL &&
                       strcmp(act.cwd, "/here") == 0,
                   "quad: the dial's pane a shell here");

  char want[600];
  snprintf(want, sizeof want, "quad\t/var\thtop\t%s/x\t", dial.home);
  CTUI_TEST_ASSERT(strcmp(act.ws, want) == 0,
                   "... the rest: in order, a fixed dir, ~ expanded, an "
                   "empty line a shell (%s)",
                   act.ws);
  CTUI_TEST_ASSERT(ctui_wm_dial_open(&dial, 0) && dial.open == 0,
                   "code asks: it opens");
  ctui_wm_dial_filter(&dial, "");
  CTUI_TEST_ASSERT(
      dial.prog_rows == 1 && dial.dir_rows == 1 && dial.row_count == 3 &&
          dial.rows[1].kind == CTUI_WM_DIAL_ROW_DIR && dial.rows[1].key == 2 &&
          strcmp(dial.dirs.d[dial.rows[1].index].path, "/w/recent") == 0,
      "claude's folders, then the recent ones not among them, "
      "then the tile");
  CTUI_TEST_ASSERT(ctui_wm_dial_key_row(&dial, 2, 0) == 1,
                   "opened: a recent folder by its plain digit");
  CTUI_TEST_ASSERT(
      ctui_wm_dial_accept(&dial, "", 1, &act) == CTUI_WM_DIAL_LINE &&
          strcmp(act.cwd, "/w/recent") == 0 && strcmp(act.arg, "claude") == 0 &&
          strcmp(act.ws, "halves\t/w/recent\tctui-top") == 0,
      "a folder picked: claude there, ctui-top beside it in the "
      "same (%s)",
      act.ws);
  CTUI_TEST_ASSERT(ctui_wm_dial_accept(&dial, "", 2, &act) ==
                           CTUI_WM_DIAL_LINE &&
                       strcmp(act.cwd, "/here") == 0,
                   "0: here");
  ctui_wm_dial_open(&dial, -1);
  ctui_wm_dial_filter(&dial, "claude");
  CTUI_TEST_ASSERT(dial.prog_rows == 0, "typing claude: not the workspace's "
                                        "folders");
  ctui_wm_dial_free(&dial);
  ctui_wm_launcher_free(&launcher);
  ctui_wm_config_free(config);
}

static void test_tilde(void) {
  char out[256];
  ctui_wm_dial_tilde("/home/u", "/home/u/x", out, sizeof out);
  CTUI_TEST_ASSERT(strcmp(out, "~/x") == 0, "~/x: %s", out);
  ctui_wm_dial_tilde("/home/u", "/home/user", out, sizeof out);
  CTUI_TEST_ASSERT(strcmp(out, "/home/user") == 0, "not a prefix: %s", out);
  ctui_wm_dial_expand("/home/u", "/w", "~", out, sizeof out);
  CTUI_TEST_ASSERT(strcmp(out, "/home/u") == 0, "~ alone: %s", out);
  ctui_wm_dial_expand("/home/u", "/w", "rel/x", out, sizeof out);
  CTUI_TEST_ASSERT(strcmp(out, "/w/rel/x") == 0, "relative: %s", out);
  ctui_wm_dial_expand("/home/u", "/w", "~x", out, sizeof out);
  CTUI_TEST_ASSERT(strcmp(out, "/w/~x") == 0, "~user isn't ours: %s", out);
}

int main(void) {
  ctui_log_init(E_ALL);
  if (!mkdtemp(g_dir)) {
    perror("mkdtemp");
    return 1;
  }

  test_config();
  test_dirs();
  test_rows();
  test_progs();
  test_workspaces();
  test_tilde();
  char cmd[4200];

  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);
  if (system(cmd) != 0) {
    fprintf(stderr, "couldn't remove %s\n", g_dir);
  }

  return ctui_test_summary();
}
