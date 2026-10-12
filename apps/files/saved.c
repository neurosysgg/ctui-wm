/* ctui-files: saved searches (saved.h) */
#define _GNU_SOURCE

#include "saved.h"

#include "ctui.h"
#include "json/jsonedit.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

int ctui_wm_files_saved_path(char *out, size_t cap) {
  const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
  int n = xdg && xdg[0] == '/'
              ? snprintf(out, cap, "%s/ctui-files/searches.json", xdg)
          : home && home[0]
              ? snprintf(out, cap, "%s/.config/ctui-files/searches.json", home)
              : -1;
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

static int find(const CTUI_WM_FILES_SAVED *s, const char *name) {
  for (int i = 0; i < s->count; i++) {
    if (!strcmp(s->items[i].name, name)) {
      return i;
    }
  }
  return -1;
}

/* 1 if s fits into cap bytes whole */
static int fits(const char *s, size_t cap) { return strlen(s) < cap; }

void ctui_wm_files_saved_load(CTUI_WM_FILES_SAVED *s, const char *path) {
  s->count = 0;
  char err[256];
  char *text = ctui_json_edit_load(path, err, sizeof err);
  if (!text) {
    return; /* none saved yet */
  }
  CTUI_JSON *doc = ctui_json_parse(text, err, sizeof err);
  free(text);
  if (!doc || doc->type != CTUI_JSON_ARRAY) {
    ctui_logf(E_WRN, "[CTUI_WM:FILES] - %s: %s @ tick %d\n", path,
              doc ? "not a list" : err, ctui_tick_advance());
    ctui_json_free(doc);
    return;
  }
  for (int i = 0; i < doc->count && s->count < CTUI_WM_FILES_SAVED_MAX; i++) {
    const CTUI_JSON *it = &doc->items[i];
    const char *name = ctui_json_str(ctui_json_get(it, "name"), "");
    const char *query = ctui_json_str(ctui_json_get(it, "query"), "");
    const char *in = ctui_json_str(ctui_json_get(it, "in"), "~");
    if (!name[0] || !query[0] || find(s, name) >= 0 ||
        !fits(name, sizeof s->items[0].name) ||
        !fits(query, sizeof s->items[0].query) ||
        !fits(in, sizeof s->items[0].in)) {
      continue;
    }
    CTUI_WM_FILES_SAVED_ITEM *o = &s->items[s->count++];
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->query, sizeof o->query, "%s", query);
    snprintf(o->in, sizeof o->in, "%s", in[0] ? in : "~");
  }
  ctui_json_free(doc);
}

/* s as a JSON string, its UTF-8 kept (ctui_json_quote's \u escapes are
 * for wire formats; this file is read by people too) */
static void quote(CTUI_BUF *b, const char *s) {
  ctui_buf_add(b, "\"", 1);
  for (; *s; s++) {
    unsigned char c = (unsigned char)*s;
    if (c == '"' || c == '\\') {
      char e[2] = {'\\', (char)c};
      ctui_buf_add(b, e, 2);
    } else if (c < 0x20) {
      ctui_buf_printf(b, "\\u%04x", c);
    } else {
      ctui_buf_add(b, s, 1);
    }
  }
  ctui_buf_add(b, "\"", 1);
}

/* path's folder (and its parents) made */
static int mkdirs(const char *path) {
  char p[PATH_MAX];
  snprintf(p, sizeof p, "%s", path);
  char *slash = strrchr(p, '/');
  if (!slash || slash == p) {
    return 0;
  }
  *slash = '\0';
  for (char *c = p + 1;; c++) {
    if (*c == '/' || *c == '\0') {
      char was = *c;
      *c = '\0';
      if (mkdir(p, 0755) != 0 && errno != EEXIST) {
        return -1;
      }
      if (!was) {
        return 0;
      }
      *c = was;
    }
  }
}

int ctui_wm_files_saved_write(const CTUI_WM_FILES_SAVED *s, const char *path,
                              char *err, size_t cap) {
  if (mkdirs(path) != 0) {
    snprintf(err, cap, "%s: %s", path, strerror(errno));
    return -1;
  }
  CTUI_BUF b = {0};
  ctui_buf_add(&b, "[", 1);
  for (int i = 0; i < s->count; i++) {
    const CTUI_WM_FILES_SAVED_ITEM *it = &s->items[i];
    ctui_buf_add(&b, i ? ",\n  {\"name\": " : "\n  {\"name\": ", i ? 13 : 12);
    quote(&b, it->name);
    ctui_buf_add(&b, ", \"query\": ", 11);
    quote(&b, it->query);
    ctui_buf_add(&b, ", \"in\": ", 8);
    quote(&b, it->in);
    ctui_buf_add(&b, "}", 1);
  }
  ctui_buf_add(&b, s->count ? "\n]\n" : "]\n", s->count ? 3 : 2);
  int rc = ctui_json_edit_save(path, b.s, err, cap);
  free(b.s);
  return rc;
}

int ctui_wm_files_saved_put(CTUI_WM_FILES_SAVED *s, const char *name,
                            const char *query, const char *in,
                            const char *home) {
  char dir[PATH_MAX];
  size_t hl = home ? strlen(home) : 0;
  if (hl > 1 && !strncmp(in, home, hl) && (in[hl] == '/' || !in[hl])) {
    snprintf(dir, sizeof dir, "~%s", in + hl);
  } else {
    snprintf(dir, sizeof dir, "%s", in);
  }
  int i = find(s, name);
  if ((i < 0 && s->count == CTUI_WM_FILES_SAVED_MAX) || !name[0] || !query[0] ||
      !fits(name, sizeof s->items[0].name) ||
      !fits(query, sizeof s->items[0].query) ||
      !fits(dir, sizeof s->items[0].in)) {
    return -1;
  }
  if (i < 0) {
    i = s->count++;
  }
  CTUI_WM_FILES_SAVED_ITEM *o = &s->items[i];
  snprintf(o->name, sizeof o->name, "%s", name);
  snprintf(o->query, sizeof o->query, "%s", query);
  snprintf(o->in, sizeof o->in, "%s", dir);
  return i;
}

void ctui_wm_files_saved_remove(CTUI_WM_FILES_SAVED *s, int i) {
  if (i < 0 || i >= s->count) {
    return;
  }
  memmove(&s->items[i], &s->items[i + 1],
          sizeof s->items[0] * (size_t)(s->count - i - 1));
  s->count--;
}

void ctui_wm_files_saved_dir(const CTUI_WM_FILES_SAVED_ITEM *item,
                             const char *home, char *out, size_t cap) {
  if (item->in[0] == '~' && (item->in[1] == '/' || !item->in[1])) {
    snprintf(out, cap, "%s%s", home, item->in + 1);
  } else {
    snprintf(out, cap, "%s", item->in);
  }
}
