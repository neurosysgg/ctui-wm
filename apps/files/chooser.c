/* ctui-files as a file chooser (chooser.h) */
#define _GNU_SOURCE

#include "chooser.h"

#include "xdg/mime.h"
#include "json/json.h"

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

static void add_glob(CTUI_WM_FILES_FILTER *filter, const char *glob,
                     size_t len) {
  for (int i = 0; i < filter->nglobs; i++) {
    if (strlen(filter->globs[i]) == len &&
        !strncmp(filter->globs[i], glob, len)) {
      return;
    }
  }

  filter->globs = realloc(filter->globs,
                          sizeof *filter->globs * (size_t)(filter->nglobs + 1));
  filter->globs[filter->nglobs++] = strndup(glob, len);
}

/* every glob globs2 ("weight:type:glob[:flags]") gives a type matching
 * pattern ("image/png", or a glob over types): from the text given (the
 * tests), else the installed files' (mime.c's table) */
static void glob_found(const char *glob, void *ctx) {
  if (*glob) {
    add_glob(ctx, glob, strlen(glob));
  }
}

static void mime_globs(CTUI_WM_FILES_FILTER *filter, const char *pattern,
                       size_t plen, const char *globs2) {
  char pat[256];
  snprintf(pat, sizeof pat, "%.*s", (int)plen, pattern);

  if (!globs2) {
    ctui_wm_mime_globs_of(pat, glob_found, filter);
    return;
  }

  for (const char *text = globs2; text && *text;) {
    const char *end = strchr(text, '\n');
    size_t len = end ? (size_t)(end - text) : strlen(text);
    const char *type = memchr(text, ':', len);
    const char *glob =
        type ? memchr(type + 1, ':', len - (size_t)(type + 1 - text)) : NULL;

    if (text[0] != '#' && glob) {
      char title[256];
      snprintf(title, sizeof title, "%.*s", (int)(glob - type - 1), type + 1);
      const char *gend = memchr(glob + 1, ':', len - (size_t)(glob + 1 - text));
      size_t glen =
          gend ? (size_t)(gend - glob - 1) : len - (size_t)(glob + 1 - text);

      if (fnmatch(pat, title, 0) == 0 && glen) {
        add_glob(filter, glob + 1, glen);
      }
    }

    text = end ? end + 1 : text + len;
  }
}

int ctui_wm_files_filter_parse(CTUI_WM_FILES_FILTER *filter, const char *spec,
                               const char *globs2) {
  *filter = (CTUI_WM_FILES_FILTER){0};
  size_t text_len = strcspn(spec, "\t");

  if (!text_len) {
    return -1;
  }

  filter->name = strndup(spec, text_len);
  for (const char *text = spec + text_len; *text == '\t';) {
    text++;
    size_t len = strcspn(text, "\t");

    if (len > 5 && !strncmp(text, "glob:", 5)) {
      add_glob(filter, text + 5, len - 5);
    }

    else if (len > 5 && !strncmp(text, "mime:", 5)) {
      mime_globs(filter, text + 5, len - 5, globs2);
    }

    text += len;
  }

  return 0;
}

int ctui_wm_files_filter_match(const CTUI_WM_FILES_FILTER *filter,
                               const char *name) {
  for (int i = 0; i < filter->nglobs; i++) {
    if (fnmatch(filter->globs[i], name, FNM_CASEFOLD | FNM_PERIOD) == 0) {
      return 1;
    }
  }

  return 0;
}

void ctui_wm_files_filter_free(CTUI_WM_FILES_FILTER *filter) {
  free(filter->name);
  for (int i = 0; i < filter->nglobs; i++) {
    free(filter->globs[i]);
  }

  free(filter->globs);
  *filter = (CTUI_WM_FILES_FILTER){0};
}

char *ctui_wm_files_choose_msg(unsigned id, char *const *paths, int count) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"cmd\":\"chooser\",\"id\":%u,\"paths\":[", id);

  for (int i = 0; i < count; i++) {
    if (i) {
      ctui_buf_add(&buf, ",", 1);
    }

    ctui_json_quote(&buf, paths[i]);
  }

  ctui_buf_add(&buf, "]}", 2);
  return buf.s;
}
