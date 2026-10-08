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
  char p[4096];
  if (snprintf(p, sizeof p, "%s", dir) >= (int)sizeof p) {
    return -1;
  }
  for (char *c = p + 1;; c++) {
    if (*c == '/' || *c == '\0') {
      char k = *c;
      *c = '\0';
      if (mkdir(p, 0700) != 0 && errno != EEXIST) {
        return -1;
      }
      if (!k) {
        return 0;
      }
      *c = k;
    }
  }
}

int ctui_wm_web_style_file(const char *dir, const char *url, char *out,
                           size_t cap) {
  char site[256], cond[320];
  if (!strncasecmp(url, "file:", 5) || url[0] == '/') {
    snprintf(site, sizeof site, "local");
    snprintf(cond, sizeof cond, "url-prefix(\"file://\")");
  } else if ((!strncasecmp(url, "http://", 7) ||
              !strncasecmp(url, "https://", 8)) &&
             ctui_wm_cookies_url_site(url, site, sizeof site) == 0 &&
             !strchr(site, '/') && !strchr(site, '"') && site[0] != '.') {
    snprintf(cond, sizeof cond, "domain(\"%s\")", site);
  } else {
    return -1;
  }
  int n = snprintf(out, cap, "%s/%s.css", dir, site);
  if (n < 0 || (size_t)n >= cap) {
    return -1;
  }
  struct stat st;
  if (stat(out, &st) == 0) {
    return S_ISREG(st.st_mode) ? 0 : -1;
  }
  if (mkdirs(dir) != 0) {
    return -1;
  }
  FILE *f = fopen(out, "wx");
  if (!f) {
    return errno == EEXIST ? 0 : -1;
  }
  int ok = fprintf(f,
                   "/* ctui-web: %s's style (your own: after the page's "
                   "sheets, a rule of yours wins at equal specificity) */\n"
                   "@-moz-document %s {\n\n}\n",
                   site, cond) > 0;
  ok &= fclose(f) == 0;
  return ok ? 0 : -1;
}
