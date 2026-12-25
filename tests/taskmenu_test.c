/* super_launcher.c's task menu (a right-click on the tasks row): what it
 * does with an entry whose app can't be found. */
/* mkdtemp/setenv are POSIX, not C11 */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "base/jsonedit.h"
#include "ctui.h"
#include "ctui_test.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int main(void) {
  ctui_log_init(E_ALL);
  /* no desktop files anywhere */
  char dir[] = "/tmp/ctui-wm-taskmenu-XXXXXX";

  if (!mkdtemp(dir)) {
    perror("mkdtemp");
    return 1;
  }

  setenv("XDG_DATA_HOME", dir, 1);
  setenv("XDG_DATA_DIRS", dir, 1);

  /* the bar the click came from, so the menu has somewhere to go */
  static SUPER super;
  CHILD bar = {.pid = 1,
               .rect = {.y = 0, .w = 1920, .h = 30},
               .out_w = 1920,
               .out_h = 1080,
               .out_scale = 1.0};

  snprintf(bar.screen, sizeof bar.screen, "DP-1");
  snprintf(bar.zone, sizeof bar.zone, "bar");
  super.children = &bar;
  super.child_count = 1;

  /* a pinned app's button, its desktop file gone since the row was drawn */
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(
      "{\"cmd\": \"task-menu\", \"id\": \"gone.desktop\", \"launcher\": true,"
      " \"zone\": \"DP-1/bar\", \"col\": 3, \"rows\": 1}",
      err, sizeof err);

  ctui_wm_super_task_menu(&super, msg);
  CTUI_TEST_ASSERT(!super.menu.open,
                   "a pinned app that's gone: no menu (and no crash)");
  ctui_json_free(msg);
  ctui_wm_apps_free(&super.launcher.apps);

  /* pinning edits the config in place: the user's lines stay */
  const char *cfg = "{\n  // apps\n  \"launcher\": {\n"
                    "    \"pinned\": [\"a.desktop\", \"zen.desktop\",\n"
                    "               \"b.desktop\"],\n  },\n}\n";
  char *title = ctui_wm_super_pin_text(cfg, "c.desktop", 1, err, sizeof err);
  CTUI_JSON *value = title ? ctui_json_parse(title, err, sizeof err) : NULL;
  const CTUI_JSON *part =
      ctui_json_get(ctui_json_get(value, "launcher"), "pinned");

  CTUI_TEST_ASSERT(part && part->count == 4 &&
                       strcmp(part->items[3].string, "c.desktop") == 0,
                   "pin: the app goes last");
  CTUI_TEST_ASSERT(title && strstr(title, "// apps") &&
                       strstr(title, "[\"a.desktop\", \"zen.desktop\",\n"),
                   "pin: comments and the other items' lines kept");
  ctui_json_free(value);
  free(title);
  title = ctui_wm_super_pin_text(cfg, "zen", 0, err, sizeof err);
  value = title ? ctui_json_parse(title, err, sizeof err) : NULL;
  part = ctui_json_get(ctui_json_get(value, "launcher"), "pinned");
  CTUI_TEST_ASSERT(part && part->count == 2 &&
                       strcmp(part->items[0].string, "a.desktop") == 0 &&
                       strcmp(part->items[1].string, "b.desktop") == 0,
                   "unpin: by id with or without .desktop");
  ctui_json_free(value);
  free(title);
  title = ctui_wm_super_pin_text(cfg, "a.desktop", 1, err, sizeof err);
  CTUI_TEST_ASSERT(title && strcmp(title, cfg) == 0,
                   "pin: already pinned = as is");
  free(title);
  title = ctui_wm_super_pin_text("{ \"launcher\": {} }", "a.desktop", 1, err,
                                 sizeof err);
  value = title ? ctui_json_parse(title, err, sizeof err) : NULL;
  part = ctui_json_get(ctui_json_get(value, "launcher"), "pinned");
  CTUI_TEST_ASSERT(part && part->count == 1, "pin: no list yet = a new one");
  ctui_json_free(value);
  free(title);
  title = ctui_wm_super_pin_text("{ \"launcher\": { \"pinned\": [\"x\"] } }",
                                 "x", 0, err, sizeof err);
  value = title ? ctui_json_parse(title, err, sizeof err) : NULL;
  part = ctui_json_get(ctui_json_get(value, "launcher"), "pinned");
  CTUI_TEST_ASSERT(part && part->count == 0,
                   "unpin: the last one = an empty list");
  ctui_json_free(value);
  free(title);

  /* through the menu: a pinned app's entry offers Unpin, which edits the
   * config file and asks for a reload (SIGHUP, ignored here) */
  signal(SIGHUP, SIG_IGN);
  char apps[256];
  char desktop[300];
  char cfg_path[256];

  snprintf(apps, sizeof apps, "%s/applications", dir);
  mkdir(apps, 0700);
  snprintf(desktop, sizeof desktop, "%s/zen.desktop", apps);
  FILE *file = fopen(desktop, "w");

  if (file) {
    fputs("[Desktop Entry]\nType=Application\nName=Zen\nExec=zen\n", file);
    fclose(file);
  }

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", desktop);
  }

  snprintf(cfg_path, sizeof cfg_path, "%s/config.json", dir);
  file = fopen(cfg_path, "w");

  if (file) {
    fputs("{\n  \"screens\": { \"DP-1\": { \"zones\": { \"bar\": {\n"
          "    \"rect\": { \"edge\": \"top\", \"height\": \"30px\" },\n"
          "    \"content\": { \"widget\": \"clock\" } } } } },\n"
          "  \"launcher\": {\n    \"pinned\": [\"zen.desktop\"],\n  },\n}\n",
          file);
    fclose(file);
  }

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", cfg_path);
  }

  super.cfg = ctui_wm_config_load(cfg_path, err, sizeof err);
  super.config_path = cfg_path;
  super.launcher_on = 1;
  CTUI_TEST_ASSERT(super.cfg != NULL, "the scratch config loads (%s)", err);
  msg = ctui_json_parse(
      "{\"cmd\": \"task-menu\", \"id\": \"zen.desktop\", \"launcher\": true,"
      " \"zone\": \"DP-1/bar\", \"col\": 3, \"rows\": 1}",
      err, sizeof err);
  ctui_wm_super_task_menu(&super, msg);
  ctui_json_free(msg);
  const CTUI_WM_MENU_NODE *pin = NULL;

  for (int i = 0; super.menu.open && i < super.menu.root.count; i++) {
    const CTUI_WM_MENU_NODE *node = &super.menu.root.children[i];
    if (node->label && strstr(node->label, "pin")) {
      pin = node;
    }
  }

  CTUI_TEST_ASSERT(pin && strcmp(pin->label, "Unpin from the tasks row") == 0,
                   "a pinned app's menu offers Unpin");
  if (pin) {
    super.menu.clicked(&super.menu, pin->id, &super);
  }

  char *text = ctui_wm_jsonedit_load(cfg_path, err, sizeof err);
  CTUI_TEST_ASSERT(text && strstr(text, "\"pinned\": [],") &&
                       strstr(text, "\"clock\""),
                   "Unpin: taken out of the file, the rest kept");
  free(text);
  ctui_wm_menu_close(&super.menu);
  ctui_wm_config_free((CTUI_WM_CONFIG *)super.cfg);

  unlink(desktop);
  rmdir(apps);
  snprintf(desktop, sizeof desktop, "%s.bak", cfg_path);
  unlink(desktop);
  unlink(cfg_path);
  rmdir(dir);

  return ctui_test_summary();
}
