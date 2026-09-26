/* super_launcher.c's task menu (a right-click on the tasks row): what it
 * does with an entry whose app can't be found. */
/* mkdtemp/setenv are POSIX, not C11 */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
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
  static SUPER sv;
  CHILD bar = {.pid = 1, .rect = {.y = 0, .w = 1920, .h = 30},
               .out_w = 1920, .out_h = 1080, .out_scale = 1.0};
  snprintf(bar.screen, sizeof bar.screen, "DP-1");
  snprintf(bar.zone, sizeof bar.zone, "bar");
  sv.children = &bar;
  sv.child_count = 1;

  /* a pinned app's button, its desktop file gone since the row was drawn */
  char err[128];
  CTUI_WM_JSON *msg = ctui_wm_json_parse(
      "{\"cmd\": \"task-menu\", \"id\": \"gone.desktop\", \"launcher\": true,"
      " \"zone\": \"DP-1/bar\", \"col\": 3, \"rows\": 1}",
      err, sizeof err);
  ctui_wm_super_task_menu(&sv, msg);
  CTUI_TEST_ASSERT(!sv.menu.open,
                   "a pinned app that's gone: no menu (and no crash)");
  ctui_wm_json_free(msg);
  ctui_wm_apps_free(&sv.launcher.apps);

  rmdir(dir);
  return ctui_test_summary();
}
