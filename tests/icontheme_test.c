/* mkdtemp()/setenv() are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

/* icontheme.c, the freedesktop icon theme lookup, against a made-up tree
 * of themes (HOME and the XDG dirs pointed into a scratch dir): sizes,
 * Inherits, hicolor last, the dash fallback, loops, the user's theme from
 * kdeglobals/GTK. Then icons.c running a real lookup child with it. */
#include "xdg/icons.h"
#include "xdg/icontheme.h"

#include "ctui.h"
#include "ctui_test.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static char g_root[64];

static void mkdirs(const char *rel) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s", g_root, rel);

  for (char *cur = path + strlen(g_root) + 1; *cur; cur++) {
    if (*cur == '/') {
      *cur = '\0';
      mkdir(path, 0700);
      *cur = '/';
    }
  }

  mkdir(path, 0700);
}

/* writes text into root/rel, making its directories */
static void put(const char *rel, const char *text) {
  char dir[512];
  char path[512];
  snprintf(dir, sizeof dir, "%s", rel);
  char *slash = strrchr(dir, '/');

  if (slash) {
    *slash = '\0';
    mkdirs(dir);
  }

  snprintf(path, sizeof path, "%s/%s", g_root, rel);
  FILE *file = fopen(path, "w");

  if (file) {
    fputs(text, file);
    fclose(file);
  }
}

/* whether theme's lookup of name at size ends in root/want */
static int finds(const char *theme, const char *name, int size,
                 const char *want) {
  char out[1024];
  char full[512];
  snprintf(full, sizeof full, "%s/%s", g_root, want);
  int rc = ctui_wm_icontheme_find(theme, name, size, out, sizeof out);

  if (rc != 0 || strcmp(out, full) != 0) {
    fprintf(stderr, "  %s/%s@%d: got %s, want %s\n", theme ? theme : "-", name,
            size, rc == 0 ? out : "(nothing)", full);
    return 0;
  }

  return 1;
}

static void build_tree(void) {
  put("data/icons/t/index.theme",
      "[Icon Theme]\nName=T\n"
      "Inherits=hicolor,base\n"
      "Directories=apps/16,apps/48,apps/scalable,status/22\n"
      "\n[apps/16]\nSize=16\nType=Fixed\n"
      "[apps/48]\nSize=48\nType=Fixed\n"
      "[apps/scalable]\nSize=64\nMinSize=32\nMaxSize=512\nType=Scalable\n"
      "[status/22]\nSize=22\n");
  put("data/icons/t/apps/16/sized.png", "");
  put("data/icons/t/apps/48/sized.png", "");
  put("data/icons/t/apps/16/small.png", "");
  put("data/icons/t/apps/scalable/vector.svg", "");
  put("data/icons/t/apps/48/both.svg", "");
  put("data/icons/t/apps/48/both.png", "");
  put("data/icons/t/apps/48/jet.png", "");
  put("data/icons/t/status/22/near.png", "");

  put("data/icons/base/index.theme",
      "[Icon Theme]\nName=Base\nDirectories=apps/32\n"
      "[apps/32]\nSize=32\nType=Threshold\nThreshold=4\n");
  put("data/icons/base/apps/32/inherited.png", "");
  put("data/icons/base/apps/32/everywhere.png", "");

  put("data/icons/hicolor/index.theme",
      "[Icon Theme]\nName=Hicolor\nDirectories=48x48/apps\n"
      "[48x48/apps]\nSize=48\nType=Threshold\n");
  put("data/icons/hicolor/48x48/apps/everywhere.png", "");
  put("data/icons/hicolor/48x48/apps/jet-uuid.png", "");
  put("data/icons/hicolor/48x48/apps/only-hicolor.png", "");
  put("data/icons/loose.png", "");

  put("data/icons/loop1/index.theme",
      "[Icon Theme]\nInherits=loop2\nDirectories=\n");
  put("data/icons/loop2/index.theme",
      "[Icon Theme]\nInherits=loop1\nDirectories=\n");
}

static void test_find(void) {
  CTUI_TEST_ASSERT(finds("t", "sized", 48, "data/icons/t/apps/48/sized.png"),
                   "the directory of the asked size wins over an earlier one");
  CTUI_TEST_ASSERT(finds("t", "sized", 40, "data/icons/t/apps/48/sized.png"),
                   "no exact size: the closest");
  CTUI_TEST_ASSERT(finds("t", "small", 64, "data/icons/t/apps/16/small.png"),
                   "only a far size: still that");
  CTUI_TEST_ASSERT(
      finds("t", "vector", 64, "data/icons/t/apps/scalable/vector.svg"),
      "Scalable covers MinSize..MaxSize");
  CTUI_TEST_ASSERT(finds("t", "both", 48, "data/icons/t/apps/48/both.png"),
                   ".png before .svg in the same directory");
  CTUI_TEST_ASSERT(finds("t", "near", 23, "data/icons/t/status/22/near.png"),
                   "no Type: Threshold (2 by default)");
  CTUI_TEST_ASSERT(
      finds("t", "inherited", 64, "data/icons/base/apps/32/inherited.png"),
      "missing from the theme: its Inherits");
  CTUI_TEST_ASSERT(
      finds("t", "everywhere", 48, "data/icons/base/apps/32/everywhere.png"),
      "hicolor last, even when a theme inherits it first");
  CTUI_TEST_ASSERT(finds("t", "only-hicolor", 48,
                         "data/icons/hicolor/48x48/apps/only-hicolor.png"),
                   "... but it's still searched");
  CTUI_TEST_ASSERT(finds("t", "jet-uuid", 48, "data/icons/t/apps/48/jet.png"),
                   "a shorter name in the theme beats the exact one in "
                   "hicolor (as KDE/GTK)");
  CTUI_TEST_ASSERT(
      finds("t", "near-symbolic", 22, "data/icons/t/status/22/near.png"),
      "-symbolic dropped when the theme only has the plain one");
  CTUI_TEST_ASSERT(finds("t", "loose", 48, "data/icons/loose.png"),
                   "unthemed: straight from a base dir");
  char out[512];

  CTUI_TEST_ASSERT(ctui_wm_icontheme_find("t", "absent", 48, out, sizeof out) ==
                       -1,
                   "not anywhere: -1");
  CTUI_TEST_ASSERT(
      ctui_wm_icontheme_find("loop1", "absent", 48, out, sizeof out) == -1,
      "an Inherits loop ends");
  CTUI_TEST_ASSERT(finds("nosuch", "everywhere", 48,
                         "data/icons/hicolor/48x48/apps/everywhere.png"),
                   "a theme that isn't installed: hicolor");
}

static void test_default(void) {
  char theme[128];
  ctui_wm_icontheme_default(theme, sizeof theme);
  CTUI_TEST_ASSERT(strcmp(theme, "hicolor") == 0, "no settings: hicolor");
  put("config/gtk-3.0/settings.ini",
      "[Settings]\ngtk-theme-name=X\ngtk-icon-theme-name = gtk-icons\n");
  ctui_wm_icontheme_default(theme, sizeof theme);
  CTUI_TEST_ASSERT(strcmp(theme, "gtk-icons") == 0, "GTK's settings.ini");
  put("config/kdedefaults/kdeglobals", "[Icons]\nTheme=kde-default\n");
  ctui_wm_icontheme_default(theme, sizeof theme);
  CTUI_TEST_ASSERT(strcmp(theme, "kde-default") == 0,
                   "Plasma's kdedefaults over GTK");
  put("config/kdeglobals", "[General]\nTheme=wrong\n[Icons]\nTheme=t\n");
  ctui_wm_icontheme_default(theme, sizeof theme);
  CTUI_TEST_ASSERT(strcmp(theme, "t") == 0,
                   "kdeglobals' own [Icons] over the defaults");
  CTUI_TEST_ASSERT(finds(NULL, "sized", 48, "data/icons/t/apps/48/sized.png"),
                   "no theme given: the user's");
}

/* icons.c's lookup child now resolves names itself: a PNG comes back as
 * it is (SVGs would need rsvg-convert: not tested here) */
static void on_changed(CTUI_WM_ICONS *icons, void *userdata) {
  (void)icons;
  (*(int *)userdata)++;
}

static void test_icons_child(void) {
  char cache[128];
  snprintf(cache, sizeof cache, "%s/cache", g_root);
  CTUI_WM_ICONS icons;
  ctui_wm_icons_init(&icons, cache);

  int changed = 0;
  icons.changed = on_changed;
  icons.userdata = &changed;
  CTUI_TEST_ASSERT(ctui_wm_icons_name(&icons, "sized", NULL) == NULL,
                   "a lookup starts: pending");

  for (int i = 0; i < 200 && !changed; i++) {
    struct pollfd polls[1];
    int count = ctui_wm_icons_prepare(&icons, polls, 1);

    poll(polls, (nfds_t)count, 20);
    ctui_wm_icons_dispatch(&icons, polls, count);

    while (waitpid(-1, NULL, WNOHANG) > 0) {
    }
  }

  const char *got = ctui_wm_icons_name(&icons, "sized", NULL);
  /* 64 px wanted: 48 is closer than 16 */
  char want[512];

  snprintf(want, sizeof want, "%s/data/icons/t/apps/48/sized.png", g_root);
  CTUI_TEST_ASSERT(changed == 1 && got && strcmp(got, want) == 0,
                   "... and finds the theme's PNG, in the child");
  ctui_wm_icons_free(&icons);
}

int main(void) {
  ctui_log_init(E_ALL);
  snprintf(g_root, sizeof g_root, "/tmp/ctui-wm-icontheme.XXXXXX");

  if (!mkdtemp(g_root)) {
    return 1;
  }

  char path[512];
  setenv("HOME", g_root, 1);
  snprintf(path, sizeof path, "%s/data", g_root);
  setenv("XDG_DATA_HOME", path, 1);
  setenv("XDG_DATA_DIRS", path, 1);
  snprintf(path, sizeof path, "%s/config", g_root);
  setenv("XDG_CONFIG_HOME", path, 1);
  build_tree();
  test_find();
  test_default();
  test_icons_child();
  char cmd[128];

  snprintf(cmd, sizeof cmd, "rm -rf %s", g_root);
  (void)!system(cmd);
  ctui_log_shutdown();

  return ctui_test_summary();
}
