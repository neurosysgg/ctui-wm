/* xdg/ini.c: INI files edited in place (mimeapps.list, desktop entries,
 * settings.ini) */
#include "xdg/ini.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TEXT = "# mine\n"
                          "[Added Associations]\n"
                          "text/plain=gedit.desktop;\n"
                          "\n"
                          "[Default Applications]\n"
                          "text/html = firefox.desktop;\n"
                          "# a comment\n"
                          "image/png=feh.desktop;\n"
                          "\n";

static int same(char *got, const char *want) {
  int ok = got && strcmp(got, want) == 0;
  if (!ok) {
    printf("---- got:\n%s---- want:\n%s----\n", got ? got : "(NULL)\n", want);
  }
  free(got);
  return ok;
}

int main(void) {
  ctui_log_init(E_ALL);
  char v[64];
  CTUI_TEST_ASSERT(ctui_wm_ini_get(TEXT, "Default Applications", "text/html",
                                   v, sizeof v) &&
                       strcmp(v, "firefox.desktop;") == 0 &&
                       !ctui_wm_ini_get(TEXT, "Default Applications",
                                        "text/plain", v, sizeof v),
                   "a key read in its section only, blanks around '='");
  CTUI_TEST_ASSERT(
      same(ctui_wm_ini_set(TEXT, "Default Applications", "text/html",
                           "zen.desktop;"),
           "# mine\n[Added Associations]\ntext/plain=gedit.desktop;\n\n"
           "[Default Applications]\ntext/html = zen.desktop;\n"
           "# a comment\nimage/png=feh.desktop;\n\n"),
      "a value replaced, its line's layout kept");
  CTUI_TEST_ASSERT(
      same(ctui_wm_ini_set(TEXT, "Added Associations", "image/png",
                           "eog.desktop;"),
           "# mine\n[Added Associations]\ntext/plain=gedit.desktop;\n"
           "image/png=eog.desktop;\n\n"
           "[Default Applications]\ntext/html = firefox.desktop;\n"
           "# a comment\nimage/png=feh.desktop;\n\n"),
      "a new key after its section's last line, before the blank");
  CTUI_TEST_ASSERT(
      same(ctui_wm_ini_set(TEXT, "Default Applications", "image/png", NULL),
           "# mine\n[Added Associations]\ntext/plain=gedit.desktop;\n\n"
           "[Default Applications]\ntext/html = firefox.desktop;\n"
           "# a comment\n\n"),
      "a key removed with its line");
  CTUI_TEST_ASSERT(
      same(ctui_wm_ini_set("[Desktop Entry]\nName=x", "Desktop Entry",
                           "Hidden", "true"),
           "[Desktop Entry]\nName=x\nHidden=true\n"),
      "a file without a last newline");
  CTUI_TEST_ASSERT(same(ctui_wm_ini_set("", "Settings", "gtk-theme-name",
                                        "Adwaita"),
                        "[Settings]\ngtk-theme-name=Adwaita\n") &&
                       same(ctui_wm_ini_set("a=1\n", "S", "k", "v"),
                            "a=1\n\n[S]\nk=v\n") &&
                       same(ctui_wm_ini_set(TEXT, "Nope", "k", NULL),
                            TEXT),
                   "a section made; removing from none: unchanged");
  ctui_log_shutdown();
  return ctui_test_summary();
}
