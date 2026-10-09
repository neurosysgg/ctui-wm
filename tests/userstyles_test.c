/* src/web/userstyles.c: the user's style sheets read from their folder in
 * name order (only *.css, no hidden ones, none too big), changed / new /
 * removed files noticed at a refresh, turned off and on, the folder's
 * path. */
#define _GNU_SOURCE

#include "web/userstyles.h"

#include "ctui.h"
#include "ctui_test.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_dir[64];
/* the app's sheets */
static CTUI_WM_USERSTYLES g_us;

static void put(const char *name, const char *text, long mtime) {
  char path[256];
  snprintf(path, sizeof path, "%s/%s", g_dir, name);
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(text, f);
    fclose(f);
  }
  struct timespec ts[2] = {{mtime, 0}, {mtime, 0}};
  utimensat(AT_FDCWD, path, ts, 0);
}

static const char *names(void) {
  static char got[256];
  got[0] = '\0';
  size_t len;
  const char *name;
  for (int i = 0; ctui_wm_userstyles_get(&g_us, i, &len, &name); i++) {
    size_t l = strlen(got);
    snprintf(got + l, sizeof got - l, "%s%s", i ? "|" : "", name);
  }
  return got;
}

static void test_folder(void) {
  snprintf(g_dir, sizeof g_dir, "/tmp/ctui-userstyles-XXXXXX");
  if (!mkdtemp(g_dir)) {
    CTUI_TEST_ASSERT(0, "a scratch folder");
    return;
  }
  put("b.css", "p{color:red}", 1000);
  put("a.css", "i{color:blue}", 1000);
  put(".hidden.css", "x{}", 1000);
  put("notes.txt", "x{}", 1000);
  put("css", "x{}", 1000);
  CTUI_TEST_ASSERT(ctui_wm_userstyles_open(&g_us, g_dir) == 0 &&
                       !strcmp(names(), "a.css|b.css") &&
                       ctui_wm_userstyles_count(&g_us) == 2,
                   "the folder's *.css in name order, no hidden or other "
                   "files (%s)",
                   names());
  size_t len = 0;
  const char *name = NULL;
  const char *t = ctui_wm_userstyles_get(&g_us, 1, &len, &name);
  CTUI_TEST_ASSERT(t && len == 12 && !strcmp(t, "p{color:red}") &&
                       !ctui_wm_userstyles_get(&g_us, 2, &len, &name) &&
                       !ctui_wm_userstyles_get(&g_us, -1, &len, &name),
                   "a sheet's text and length; none past the last");
  CTUI_TEST_ASSERT(ctui_wm_userstyles_refresh(&g_us) == 0,
                   "nothing changed: nothing taken in");
  put("b.css", "p{color:green}", 2000);
  CTUI_TEST_ASSERT(ctui_wm_userstyles_refresh(&g_us) == 1 &&
                       (t = ctui_wm_userstyles_get(&g_us, 1, &len, &name)) &&
                       !strcmp(t, "p{color:green}"),
                   "a changed file read again");
  char path[256];
  snprintf(path, sizeof path, "%s/a.css", g_dir);
  unlink(path);
  put("c.css", "q{}", 1000);
  CTUI_TEST_ASSERT(ctui_wm_userstyles_refresh(&g_us) == 1 &&
                       !strcmp(names(), "b.css|c.css"),
                   "a removed one gone, a new one in (%s)", names());
  snprintf(path, sizeof path, "%s/big.css", g_dir);
  FILE *f = fopen(path, "w");
  if (f) {
    fseek(f, (1 << 20) + 10, SEEK_SET);
    fputc('x', f);
    fclose(f);
  }
  ctui_wm_userstyles_refresh(&g_us);
  CTUI_TEST_ASSERT(!strcmp(names(), "b.css|c.css"),
                   "a sheet over 1 MB left out");
  unlink(path);
  ctui_wm_userstyles_set_on(&g_us, 0);
  CTUI_TEST_ASSERT(!ctui_wm_userstyles_on(&g_us) &&
                       !ctui_wm_userstyles_get(&g_us, 0, &len, &name) &&
                       ctui_wm_userstyles_count(&g_us) == 2,
                   "off: none given, still read");
  ctui_wm_userstyles_set_on(&g_us, 1);
  CTUI_TEST_ASSERT(ctui_wm_userstyles_get(&g_us, 0, &len, &name) != NULL,
                   "on again");
  ctui_wm_userstyles_close(&g_us);
  CTUI_TEST_ASSERT(!ctui_wm_userstyles_get(&g_us, 0, &len, &name) &&
                       ctui_wm_userstyles_refresh(&g_us) == 0,
                   "closed: none");
  CTUI_TEST_ASSERT(ctui_wm_userstyles_open(&g_us, "/nonexistent/styles") == 0 &&
                       ctui_wm_userstyles_count(&g_us) == 0,
                   "a missing folder: none yet");
  ctui_wm_userstyles_close(&g_us);
  const char *names_left[] = {"b.css", "c.css", ".hidden.css", "notes.txt",
                              "css"};
  for (size_t i = 0; i < sizeof names_left / sizeof *names_left; i++) {
    snprintf(path, sizeof path, "%s/%s", g_dir, names_left[i]);
    unlink(path);
  }
  rmdir(g_dir);
}

static void test_path(void) {
  char p[256];
  setenv("XDG_CONFIG_HOME", "/x/conf", 1);
  CTUI_TEST_ASSERT(ctui_wm_userstyles_path(p, sizeof p) == 0 &&
                       !strcmp(p, "/x/conf/ctui-web/styles"),
                   "under XDG_CONFIG_HOME");
  setenv("XDG_CONFIG_HOME", "relative", 1);
  setenv("HOME", "/home/u", 1);
  CTUI_TEST_ASSERT(ctui_wm_userstyles_path(p, sizeof p) == 0 &&
                       !strcmp(p, "/home/u/.config/ctui-web/styles"),
                   "a relative XDG_CONFIG_HOME ignored: ~/.config");
  CTUI_TEST_ASSERT(ctui_wm_userstyles_path(p, 8) == -1, "too long: -1");
}

int main(void) {
  ctui_log_init(E_ERR);
  test_folder();
  test_path();
  return ctui_test_summary();
}
