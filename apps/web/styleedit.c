/* The shown site's style file (styleedit.h). */
#define _GNU_SOURCE

#include "styleedit.h"

#include "web/cookies.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

/* dir and its parents made (0700) */
static int mkdirs(const char *dir) {
  char path[4096];
  if (snprintf(path, sizeof path, "%s", dir) >= (int)sizeof path) {
    return -1;
  }

  for (char *c = path + 1;; c++) {
    if (*c == '/' || *c == '\0') {
      char key = *c;
      *c = '\0';

      if (mkdir(path, 0700) != 0 && errno != EEXIST) {
        return -1;
      }

      if (!key) {
        return 0;
      }

      *c = key;
    }
  }
}

int ctui_wm_web_style_file(const char *dir, const char *url, char *out,
                           size_t cap) {
  char site[256];
  char cond[320];

  if (!strncasecmp(url, "file:", 5) || url[0] == '/') {
    snprintf(site, sizeof site, "local");
    snprintf(cond, sizeof cond, "url-prefix(\"file://\")");
  }

  else if ((!strncasecmp(url, "http://", 7) ||
            !strncasecmp(url, "https://", 8)) &&
           ctui_wm_cookies_url_site(url, site, sizeof site) == 0 &&
           !strchr(site, '/') && !strchr(site, '"') && site[0] != '.') {
    snprintf(cond, sizeof cond, "domain(\"%s\")", site);
  }

  else {
    return -1;
  }

  int written = snprintf(out, cap, "%s/%s.css", dir, site);
  if (written < 0 || (size_t)written >= cap) {
    return -1;
  }

  struct stat file_info;
  if (stat(out, &file_info) == 0) {
    return S_ISREG(file_info.st_mode) ? 0 : -1;
  }

  if (mkdirs(dir) != 0) {
    return -1;
  }

  FILE *file = fopen(out, "wx");
  if (!file) {
    return errno == EEXIST ? 0 : -1;
  }

  int ok = fprintf(file,
                   "/* ctui-web: %s's style (your own: after the page's "
                   "sheets, a rule of yours wins at equal specificity) */\n"
                   "@-moz-document %s {\n\n}\n",
                   site, cond) > 0;
  ok &= fclose(file) == 0;
  return ok ? 0 : -1;
}
