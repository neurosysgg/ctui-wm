/* .desktop files (any package's, or one downloaded into
 * ~/.local/share/applications): the entry, its Exec lines as argv, and
 * the INI reader/writer under mimeapps.list and friends */
#include "fuzz.h"

#include "xdg/apps.h"
#include "xdg/ini.h"

static void argv_free(char **argv) {
  if (argv) {
    ctui_wm_apps_argv_free(argv);
  }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  char *text = fuzz_str(data, size);
  CTUI_WM_APP app = {0};
  int rc = ctui_wm_apps_parse(&app, text, "de_DE", "KDE:GNOME");

  app.id = strdup("fuzz.desktop"); /* the caller's, after (as apps.c) */
  app.path = strdup("/tmp/fuzz.desktop");

  if (rc == 0) {
    argv_free(ctui_wm_apps_argv(&app));
    argv_free(ctui_wm_apps_argv_for(&app, "/tmp/a file"));
    argv_free(ctui_wm_apps_argv_for(&app, "https://example.org/?a=%20"));

    for (int i = 0; i < 4; i++) {
      argv_free(ctui_wm_apps_action_argv(&app, i));
    }
  }

  ctui_wm_app_free(&app);
  char value[512];
  ctui_wm_ini_get(text, "Default Applications", "text/plain", value,
                  sizeof value);
  char *set = ctui_wm_ini_set(text, "Default Applications", "text/plain",
                              "fuzz.desktop");

  if (set) {
    int got = ctui_wm_ini_get(set, "Default Applications", "text/plain", value,
                              sizeof value);
    FUZZ_CHECK(got == 1 && !strcmp(value, "fuzz.desktop"),
               "ini_set's value doesn't read back (%d, \"%s\")", got,
               got ? value : "");
    free(set);
  }

  free(ctui_wm_ini_set(text, "Default Applications", "text/plain", NULL));
  free(text);
  return 0;
}
