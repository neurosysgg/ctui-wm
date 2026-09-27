/* ctui-files as a file chooser (chooser.h) */
#define _GNU_SOURCE

#include "chooser.h"

#include "base/json.h"

#include <fnmatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int ctui_wm_files_choose_mode(const char *name) {
  static const struct {
    const char *name;
    int mode;
  } MODES[] = {{"open", CTUI_WM_FILES_CHOOSE_OPEN},
               {"open-multiple", CTUI_WM_FILES_CHOOSE_OPEN_MULTI},
               {"dir", CTUI_WM_FILES_CHOOSE_DIR},
               {"save", CTUI_WM_FILES_CHOOSE_SAVE},
               {"save-files", CTUI_WM_FILES_CHOOSE_SAVE_FILES}};
  for (size_t i = 0; i < sizeof MODES / sizeof *MODES; i++) {
    if (!strcmp(name, MODES[i].name)) {
      return MODES[i].mode;
    }
  }
  return CTUI_WM_FILES_CHOOSE_NONE;
}

static void add_glob(CTUI_WM_FILES_FILTER *f, const char *glob, size_t n) {
  for (int i = 0; i < f->nglobs; i++) {
    if (strlen(f->globs[i]) == n && !strncmp(f->globs[i], glob, n)) {
      return;
    }
  }
  f->globs = realloc(f->globs, sizeof *f->globs * (size_t)(f->nglobs + 1));
  f->globs[f->nglobs++] = strndup(glob, n);
}

/* the installed globs2 files, one after the other */
static char *read_globs2(void) {
  char dirs[8192];
  const char *home = getenv("XDG_DATA_HOME");
  const char *sys = getenv("XDG_DATA_DIRS");
  if (home && home[0]) {
    snprintf(dirs, sizeof dirs, "%s:%s", home,
             sys && sys[0] ? sys : "/usr/local/share:/usr/share");
  } else {
    snprintf(dirs, sizeof dirs, "%s/.local/share:%s",
             getenv("HOME") ? getenv("HOME") : "",
             sys && sys[0] ? sys : "/usr/local/share:/usr/share");
  }
  char *all = NULL;
  size_t len = 0;
  for (char *d = strtok(dirs, ":"); d; d = strtok(NULL, ":")) {
    char path[4096 + 32];
    snprintf(path, sizeof path, "%s/mime/globs2", d);
    FILE *fp = fopen(path, "r");
    if (!fp) {
      continue;
    }
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, fp)) > 0) {
      all = realloc(all, len + n + 1);
      memcpy(all + len, buf, n);
      len += n;
    }
    fclose(fp);
    all = realloc(all, len + 2);
    all[len++] = '\n';
  }
  if (all) {
    all[len] = '\0';
  }
  return all;
}

/* every glob globs2 ("weight:type:glob[:flags]") gives a type matching
 * pattern ("image/png", or a glob over types) */
static void mime_globs(CTUI_WM_FILES_FILTER *f, const char *pattern,
                       size_t plen, const char *globs2) {
  char pat[256];
  snprintf(pat, sizeof pat, "%.*s", (int)plen, pattern);
  for (const char *s = globs2; s && *s;) {
    const char *end = strchr(s, '\n');
    size_t n = end ? (size_t)(end - s) : strlen(s);
    const char *type = memchr(s, ':', n);
    const char *glob = type ? memchr(type + 1, ':', n - (size_t)(type + 1 - s))
                            : NULL;
    if (s[0] != '#' && glob) {
      char t[256];
      snprintf(t, sizeof t, "%.*s", (int)(glob - type - 1), type + 1);
      const char *gend = memchr(glob + 1, ':', n - (size_t)(glob + 1 - s));
      size_t glen = gend ? (size_t)(gend - glob - 1)
                         : n - (size_t)(glob + 1 - s);
      if (fnmatch(pat, t, 0) == 0 && glen) {
        add_glob(f, glob + 1, glen);
      }
    }
    s = end ? end + 1 : s + n;
  }
}

int ctui_wm_files_filter_parse(CTUI_WM_FILES_FILTER *f, const char *spec,
                               const char *globs2) {
  *f = (CTUI_WM_FILES_FILTER){0};
  size_t n = strcspn(spec, "\t");
  if (!n) {
    return -1;
  }
  f->name = strndup(spec, n);
  char *owned = NULL;
  for (const char *s = spec + n; *s == '\t';) {
    s++;
    size_t len = strcspn(s, "\t");
    if (len > 5 && !strncmp(s, "glob:", 5)) {
      add_glob(f, s + 5, len - 5);
    } else if (len > 5 && !strncmp(s, "mime:", 5)) {
      if (!globs2 && !owned) {
        owned = read_globs2();
      }
      mime_globs(f, s + 5, len - 5, globs2 ? globs2 : owned);
    }
    s += len;
  }
  free(owned);
  return 0;
}

int ctui_wm_files_filter_match(const CTUI_WM_FILES_FILTER *f,
                               const char *name) {
  for (int i = 0; i < f->nglobs; i++) {
    if (fnmatch(f->globs[i], name, FNM_CASEFOLD | FNM_PERIOD) == 0) {
      return 1;
    }
  }
  return 0;
}

void ctui_wm_files_filter_free(CTUI_WM_FILES_FILTER *f) {
  free(f->name);
  for (int i = 0; i < f->nglobs; i++) {
    free(f->globs[i]);
  }
  free(f->globs);
  *f = (CTUI_WM_FILES_FILTER){0};
}

char *ctui_wm_files_choose_msg(unsigned id, char *const *paths, int n) {
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "{\"cmd\":\"chooser\",\"id\":%u,\"paths\":[", id);
  for (int i = 0; i < n; i++) {
    if (i) {
      ctui_wm_buf_add(&b, ",", 1);
    }
    ctui_wm_json_quote(&b, paths[i]);
  }
  ctui_wm_buf_add(&b, "]}", 2);
  return b.s;
}
