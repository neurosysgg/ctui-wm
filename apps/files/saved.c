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
  const char *xdg = getenv("XDG_CONFIG_HOME");
  const char *home = getenv("HOME");
  int written =
      xdg && xdg[0] == '/'
          ? snprintf(out, cap, "%s/ctui-files/searches.json", xdg)
      : home && home[0]
          ? snprintf(out, cap, "%s/.config/ctui-files/searches.json", home)
          : -1;

  return written > 0 && (size_t)written < cap ? 0 : -1;
}

static int find(const CTUI_WM_FILES_SAVED *saved, const char *name) {
  for (int i = 0; i < saved->count; i++) {
    if (!strcmp(saved->items[i].name, name)) {
      return i;
    }
  }

  return -1;
}

/* 1 if `text` fits into cap bytes whole */
static int fits(const char *text, size_t cap) { return strlen(text) < cap; }

void ctui_wm_files_saved_load(CTUI_WM_FILES_SAVED *saved, const char *path) {
  saved->count = 0;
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

  for (int i = 0; i < doc->count && saved->count < CTUI_WM_FILES_SAVED_MAX;
       i++) {
    const CTUI_JSON *item = &doc->items[i];
    const char *name = ctui_json_str(ctui_json_get(item, "name"), "");
    const char *query = ctui_json_str(ctui_json_get(item, "query"), "");
    const char *in = ctui_json_str(ctui_json_get(item, "in"), "~");

    if (!name[0] || !query[0] || find(saved, name) >= 0 ||
        !fits(name, sizeof saved->items[0].name) ||
        !fits(query, sizeof saved->items[0].query) ||
        !fits(in, sizeof saved->items[0].in)) {
      continue;
    }

    CTUI_WM_FILES_SAVED_ITEM *saved_item = &saved->items[saved->count++];
    snprintf(saved_item->name, sizeof saved_item->name, "%s", name);
    snprintf(saved_item->query, sizeof saved_item->query, "%s", query);
    snprintf(saved_item->in, sizeof saved_item->in, "%s", in[0] ? in : "~");
  }

  ctui_json_free(doc);
}

/* `text` as a JSON string, its UTF-8 kept (ctui_json_quote's \u escapes are
 * for wire formats; this file is read by people too) */
static void quote(CTUI_BUF *buf, const char *text) {
  ctui_buf_add(buf, "\"", 1);
  for (; *text; text++) {
    unsigned char ch = (unsigned char)*text;
    if (ch == '"' || ch == '\\') {
      char end[2] = {'\\', (char)ch};
      ctui_buf_add(buf, end, 2);
    }

    else if (ch < 0x20) {
      ctui_buf_printf(buf, "\\u%04x", ch);
    }

    else {
      ctui_buf_add(buf, text, 1);
    }
  }

  ctui_buf_add(buf, "\"", 1);
}

/* path's folder (and its parents) made */
static int mkdirs(const char *path) {
  char file_path[PATH_MAX];
  snprintf(file_path, sizeof file_path, "%s", path);
  char *slash = strrchr(file_path, '/');

  if (!slash || slash == file_path) {
    return 0;
  }

  *slash = '\0';
  for (char *c = file_path + 1;; c++) {
    if (*c == '/' || *c == '\0') {
      char was = *c;
      *c = '\0';

      if (mkdir(file_path, 0755) != 0 && errno != EEXIST) {
        return -1;
      }

      if (!was) {
        return 0;
      }

      *c = was;
    }
  }
}

int ctui_wm_files_saved_write(const CTUI_WM_FILES_SAVED *saved,
                              const char *path, char *err, size_t cap) {
  if (mkdirs(path) != 0) {
    snprintf(err, cap, "%s: %s", path, strerror(errno));
    return -1;
  }

  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "[", 1);

  for (int i = 0; i < saved->count; i++) {
    const CTUI_WM_FILES_SAVED_ITEM *item = &saved->items[i];
    ctui_buf_add(&buf, i ? ",\n  {\"name\": " : "\n  {\"name\": ", i ? 13 : 12);
    quote(&buf, item->name);
    ctui_buf_add(&buf, ", \"query\": ", 11);
    quote(&buf, item->query);
    ctui_buf_add(&buf, ", \"in\": ", 8);
    quote(&buf, item->in);
    ctui_buf_add(&buf, "}", 1);
  }

  ctui_buf_add(&buf, saved->count ? "\n]\n" : "]\n", saved->count ? 3 : 2);
  int rc = ctui_json_edit_save(path, buf.s, err, cap);

  free(buf.s);
  return rc;
}

int ctui_wm_files_saved_put(CTUI_WM_FILES_SAVED *saved, const char *name,
                            const char *query, const char *in,
                            const char *home) {
  char dir[PATH_MAX];
  size_t len = home ? strlen(home) : 0;

  if (len > 1 && !strncmp(in, home, len) && (in[len] == '/' || !in[len])) {
    snprintf(dir, sizeof dir, "~%s", in + len);
  }

  else {
    snprintf(dir, sizeof dir, "%s", in);
  }

  int i = find(saved, name);
  if ((i < 0 && saved->count == CTUI_WM_FILES_SAVED_MAX) || !name[0] ||
      !query[0] || !fits(name, sizeof saved->items[0].name) ||
      !fits(query, sizeof saved->items[0].query) ||
      !fits(dir, sizeof saved->items[0].in)) {
    return -1;
  }

  if (i < 0) {
    i = saved->count++;
  }

  CTUI_WM_FILES_SAVED_ITEM *item = &saved->items[i];
  snprintf(item->name, sizeof item->name, "%s", name);
  snprintf(item->query, sizeof item->query, "%s", query);
  snprintf(item->in, sizeof item->in, "%s", dir);

  return i;
}

void ctui_wm_files_saved_remove(CTUI_WM_FILES_SAVED *saved, int i) {
  if (i < 0 || i >= saved->count) {
    return;
  }

  memmove(&saved->items[i], &saved->items[i + 1],
          sizeof saved->items[0] * (size_t)(saved->count - i - 1));
  saved->count--;
}

void ctui_wm_files_saved_dir(const CTUI_WM_FILES_SAVED_ITEM *item,
                             const char *home, char *out, size_t cap) {
  if (item->in[0] == '~' && (item->in[1] == '/' || !item->in[1])) {
    snprintf(out, cap, "%s%s", home, item->in + 1);
  }

  else {
    snprintf(out, cap, "%s", item->in);
  }
}
