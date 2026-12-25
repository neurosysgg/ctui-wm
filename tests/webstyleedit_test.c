/* ctui-web's Style for This Site... (apps/web/styleedit.c): the site's file
 * in the styles folder made with its @-moz-document block (the folder
 * too), a local page's local.css, one already there left alone, no file
 * for an address without a site. */
#define _GNU_SOURCE

#include "web/styleedit.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *read_all(const char *path) {
  static char buf[1024];
  buf[0] = '\0';
  FILE *file = fopen(path, "r");

  if (file) {
    size_t got = fread(buf, 1, sizeof buf - 1, file);
    buf[got] = '\0';
    fclose(file);
  }

  return buf;
}

int main(void) {
  ctui_log_init(E_ERR);
  char tmp[] = "/tmp/ctui-styleedit-XXXXXX";

  if (!mkdtemp(tmp)) {
    CTUI_TEST_ASSERT(0, "a scratch folder");
    return ctui_test_summary();
  }

  char dir[128];
  char path[256];

  snprintf(dir, sizeof dir, "%s/conf/ctui-web/styles", tmp);
  CTUI_TEST_ASSERT(
      ctui_wm_web_style_file(dir, "https://www.bbc.co.uk/news", path,
                             sizeof path) == 0 &&
          strstr(path, "/conf/ctui-web/styles/bbc.co.uk.css") &&
          strstr(read_all(path), "@-moz-document domain(\"bbc.co.uk\") {"),
      "the site's file made, the folders too, its block waiting (%s)", path);
  FILE *file = fopen(path, "w");

  if (file) {
    fputs("mine", file);
    fclose(file);
  }

  CTUI_TEST_ASSERT(ctui_wm_web_style_file(dir, "http://bbc.co.uk/", path,
                                          sizeof path) == 0 &&
                       !strcmp(read_all(path), "mine"),
                   "already there: left as it is");
  char local[256];
  CTUI_TEST_ASSERT(ctui_wm_web_style_file(dir, "file:///home/u/x.html", local,
                                          sizeof local) == 0 &&
                       strstr(local, "/local.css") &&
                       strstr(read_all(local), "url-prefix(\"file://\")"),
                   "a local page: local.css");
  char none[256];

  CTUI_TEST_ASSERT(
      ctui_wm_web_style_file(dir, "about:home", none, sizeof none) == -1 &&
          ctui_wm_web_style_file(dir, "https://x.test/", none, 8) == -1,
      "no site: none; a path too long: none");
  unlink(path);
  unlink(local);
  rmdir(dir);
  snprintf(dir, sizeof dir, "%s/conf/ctui-web", tmp);
  rmdir(dir);
  snprintf(dir, sizeof dir, "%s/conf", tmp);
  rmdir(dir);
  rmdir(tmp);

  return ctui_test_summary();
}
