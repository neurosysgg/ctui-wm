/* The start menu (super_start.c): the tree ctui_wm_super_start_build()
 * makes from the config's "start", an app index and the launcher's
 * history, and what its ids run. The popup and the clicks go the tray
 * menu's way (menu_test, taskmenu_test); the widget: tests/zone_test.c. */
/* mkdtemp/setenv are POSIX, not C11 */
#define _GNU_SOURCE

#include "super/super_internal.h"
#include "widgets/startview.h"

#include "drawn_fixture.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_dir[64];

static void desktop(const char *id, const char *name, const char *icon) {
  char path[256];
  snprintf(path, sizeof path, "%s/applications/%s", g_dir, id);
  FILE *file = fopen(path, "w");

  if (file) {
    fprintf(file,
            "[Desktop Entry]\nType=Application\nName=%s\nExec=true\n%s%s\n",
            name, icon ? "Icon=" : "", icon ? icon : "");
    fclose(file);
  }
}

/* the labels of root's children, "|" between, "-" a separator, "Name>" a
 * submenu (a static buffer) */
static const char *labels(const CTUI_WM_MENU_NODE *root) {
  static char text[1024];
  text[0] = '\0';

  for (int i = 0; i < root->count; i++) {
    const CTUI_WM_MENU_NODE *node = &root->children[i];
    size_t len = strlen(text);

    snprintf(text + len, sizeof text - len, "%s%s%s", i ? "|" : "",
             node->separator ? "-"
             : node->label   ? node->label
                             : "?",
             node->submenu ? ">" : "");
  }

  return text;
}

static CTUI_JSON *parse(const char *text) {
  char err[128];
  return ctui_json_parse(text, err, sizeof err);
}

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static CTUI_SCREEN *render(CTUI_WM_STARTVIEW *view, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, view, ctui_wm_startview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);

  return screen;
}

static void test_widget(void) {
  CTUI_WM_STARTVIEW view = ctui_wm_startview_make();
  view.zone = "DP-1/topbar";
  CTUI_SCREEN *screen = render(&view, 1, 20);

  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, " Start ") && view.w == 7,
                   "no look: the word");
  ctui_screen_free(screen);
  char err[64];
  char cmd[512];
  CTUI_JSON *msg =
      ctui_json_parse("{\"start\": {\"open\": true}}", err, sizeof err);

  CTUI_TEST_ASSERT(ctui_wm_startview_load(&view, msg) && view.open,
                   "the supervisor says it's open");
  ctui_json_free(msg);
  screen = render(&view, 1, 20);
  const CTUI_CELL *cell = &screen->cells[2];

  CTUI_TEST_ASSERT(cell->bg == CTUI_COLOR_CYAN, "... lit while open");
  ctui_screen_free(screen);
  view.cols = 200;
  view.rows = 1;
  view.xpixel = 1800;
  view.ypixel = 20;
  CTUI_TEST_ASSERT(
      ctui_wm_startview_click(&view, 2, cmd, sizeof cmd) &&
          strcmp(cmd,
                 "{\"cmd\":\"start\",\"zone\":\"DP-1/topbar\",\"col\":2,"
                 "\"cols\":200,\"rows\":1,\"xpixel\":1800,\"ypixel\":20}") ==
              0 &&
          !ctui_wm_startview_click(&view, 7, cmd, sizeof cmd),
      "a click on it asks for the menu there (%s); past it, nothing", cmd);
  drawn_begin();
  view.open = 0;
  screen = render(&view, 1, 20);
  unsigned closed = (unsigned)screen->cells[0].fg_r << 16 |
                    (unsigned)screen->cells[0].fg_g << 8 |
                    screen->cells[0].fg_b;

  CTUI_TEST_ASSERT(drawn_at(screen, 0, 0, CTUI_WM_STARTVIEW_COLS) &&
                       view.w == CTUI_WM_STARTVIEW_COLS &&
                       !ctui_test_row_contains(screen, 0, "Start"),
                   "in a look: the button drawn, 3 cells");
  ctui_screen_free(screen);
  view.open = 1;
  screen = render(&view, 1, 20);
  unsigned pressed = (unsigned)screen->cells[0].fg_r << 16 |
                     (unsigned)screen->cells[0].fg_g << 8 |
                     screen->cells[0].fg_b;

  CTUI_TEST_ASSERT(drawn_at(screen, 0, 0, CTUI_WM_STARTVIEW_COLS) &&
                       pressed != closed,
                   "... pressed while open: another image");
  ctui_screen_free(screen);
  drawn_end();
}

int main(void) {
  ctui_log_init(0);
  snprintf(g_dir, sizeof g_dir, "/tmp/ctui-wm-start-XXXXXX");

  if (!mkdtemp(g_dir)) {
    return 1;
  }

  char apps_dir[128];
  snprintf(apps_dir, sizeof apps_dir, "%s/applications", g_dir);
  mkdir(apps_dir, 0700);
  desktop("ctui-files.desktop", "Files", "ctui-files");
  desktop("ctui-git.desktop", "Git", "ctui-git");
  desktop("ctui-wm-docs.desktop", "Manual", NULL);
  desktop("zen.desktop", "Zen Browser", "zen");
  desktop("gimp.desktop", "GIMP", "gimp");
  const char *dirs[] = {apps_dir, NULL};
  CTUI_WM_APPS apps = {0};
  ctui_wm_apps_scan(&apps, dirs);

  CTUI_WM_HIST hist[] = {
      {.key = "zen.desktop", .app = 1, .count = 40, .last = 100},
      {.key = "htop", .app = 0, .count = 12, .last = 50},
      {.key = "gone.desktop", .app = 1, .count = 30, .last = 90},
      {.key = "ctui-files.desktop", .app = 1, .count = 20, .last = 80},
      {.key = "gimp.desktop", .app = 1, .count = 12, .last = 60},
  };
  int new_h = (int)(sizeof hist / sizeof *hist);

  CTUI_WM_MENU_NODE root = {0};
  CTUI_WM_START start;
  char err[256] = "";
  int rc = ctui_wm_super_start_build(NULL, &apps, hist, new_h, 1, &root, &start,
                                     err, sizeof err);
  CTUI_TEST_ASSERT(
      rc == 0 && strcmp(labels(&root), "Files|Git|Manual|-|Zen Browser|GIMP|"
                                       "htop|Run…|-|Lock|Suspend|-|Log out>|"
                                       "Reboot>|Power off>") == 0,
      "the default: ctui's apps installed, the most used (uninstalled and "
      "listed ones left out; the later of equals first), Run…, the session "
      "(%s)",
      labels(&root));
  const CTUI_WM_MENU_NODE *zen = &root.children[4];
  CTUI_TEST_ASSERT(zen->icon_name && strcmp(zen->icon_name, "zen") == 0 &&
                       zen->id >= 1 && zen->id <= start.count &&
                       start.entries[zen->id - 1].kind == CTUI_WM_START_APP &&
                       strcmp(start.entries[zen->id - 1].arg, "zen.desktop") ==
                           0,
                   "an app: its name and icon, its id starts it by desktop id");
  const CTUI_WM_MENU_NODE *htop = &root.children[6];
  CTUI_TEST_ASSERT(start.entries[htop->id - 1].kind == CTUI_WM_START_LINE &&
                       strcmp(start.entries[htop->id - 1].arg, "htop") == 0,
                   "a command line from the history runs as one");
  const CTUI_WM_MENU_NODE *logout = &root.children[12];
  CTUI_TEST_ASSERT(
      logout->count == 1 && logout->id > start.count &&
          strcmp(logout->children[0].label, "Log out now") == 0 &&
          start.entries[logout->children[0].id - 1].kind ==
              CTUI_WM_START_SESSION &&
          strcmp(start.entries[logout->children[0].id - 1].arg, "logout") == 0,
      "the session's: \"Log out now\" in a submenu confirms it");
  int unique = 1;

  for (int i = 0; i < root.count; i++) {
    for (int j = i + 1; j < root.count; j++) {
      unique &= root.children[i].id != root.children[j].id;
    }
  }

  CTUI_TEST_ASSERT(unique, "every node its own id");
  ctui_wm_super_start_free(&start);
  ctui_wm_menu_node_clear(&root);

  rc = ctui_wm_super_start_build(NULL, &apps, NULL, 0, 0, &root, &start, err,
                                 sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && strcmp(labels(&root),
                                     "Files|Git|Manual|-|Lock|Suspend|-|"
                                     "Log out>|Reboot>|Power off>") == 0,
                   "no history, no launcher: no frequent, no Run…, one "
                   "separator (%s)",
                   labels(&root));
  ctui_wm_super_start_free(&start);
  ctui_wm_menu_node_clear(&root);

  CTUI_JSON *cfg =
      parse("{\"items\": [\"-\", {\"app\": \"gimp.desktop\"}, {\"app\": "
            "\"nope.desktop\"}, {\"name\": \"Top\", \"exec\": \"kitty htop\", "
            "\"icon\": \"utilities-system-monitor\"}, \"-\", \"-\", {\"name\": "
            "\"Web\", \"items\": [{\"app\": \"zen.desktop\"}, \"ctui-apps\"]}, "
            "\"frequent\", \"-\"]}");
  rc = ctui_wm_super_start_build(cfg, &apps, hist, new_h, 1, &root, &start, err,
                                 sizeof err);
  CTUI_TEST_ASSERT(
      rc == 0 && strcmp(labels(&root), "GIMP|Top|-|Web>|htop") == 0,
      "the user's items in their order: an app (one not installed left out), "
      "a command, a submenu; separators never lead, double or end; frequent "
      "without what's listed (%s)",
      labels(&root));
  CTUI_TEST_ASSERT(
      strcmp(labels(&root.children[3]), "Zen Browser|Files|Git|Manual") == 0,
      "... the submenu's own (%s)", labels(&root.children[3]));
  const CTUI_WM_START_ENTRY *top = &start.entries[root.children[1].id - 1];

  CTUI_TEST_ASSERT(
      top->kind == CTUI_WM_START_EXEC && strcmp(top->arg, "kitty htop") == 0 &&
          strcmp(top->name, "Top") == 0 &&
          strcmp(root.children[1].icon_name, "utilities-system-monitor") == 0,
      "a command entry: run by $SHELL -c, its icon");
  ctui_wm_super_start_free(&start);
  ctui_wm_menu_node_clear(&root);
  ctui_json_free(cfg);

  static const char *const bad[] = {
      "[\"run\"]",
      "{\"items\": \"run\"}",
      "{\"items\": [\"apps\"]}",
      "{\"items\": [3]}",
      "{\"items\": [{\"name\": \"x\"}]}",
      "{\"items\": [{\"app\": \"a\", \"exec\": \"b\"}]}",
      "{\"items\": [{\"name\": \"x\", \"exec\": 1}]}",
      "{\"items\": [{\"name\": \"x\", \"exec\": \"y\", \"colour\": \"z\"}]}",
      "{\"items\": [], \"extra\": 1}",
      "{\"items\": [{\"name\": \"a\", \"items\": [{\"name\": \"b\", "
      "\"items\": [{\"name\": \"c\", \"items\": [{\"name\": \"d\", "
      "\"items\": [{\"name\": \"e\", \"items\": []}]}]}]}]}]}",
  };
  int all = 1;

  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    cfg = parse(bad[i]);
    err[0] = '\0';
    rc = ctui_wm_super_start_build(cfg, &apps, NULL, 0, 1, &root, &start, err,
                                   sizeof err);

    if (rc != -1 || !strstr(err, "start") || root.count || start.count) {
      all = 0;
      fprintf(stderr, "not refused: %s (%s)\n", bad[i], err);
    }

    ctui_json_free(cfg);
  }

  CTUI_TEST_ASSERT(all, "not a list, an unknown word or key, a half entry, "
                        "5 submenus deep: an error, nothing built");
  cfg = parse("{\"items\": [\"session\"]}");
  rc = ctui_wm_super_start_build(cfg, NULL, NULL, 0, 1, &root, &start, err,
                                 sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && root.count == 6,
                   "no app index (`ctui-wm check`): builds all the same");
  ctui_wm_super_start_free(&start);
  ctui_wm_menu_node_clear(&root);
  ctui_json_free(cfg);

  ctui_wm_apps_free(&apps);
  test_widget();
  char cmd[128];

  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);
  CTUI_TEST_ASSERT(system(cmd) == 0, "cleaned up");
  return ctui_test_summary();
}
