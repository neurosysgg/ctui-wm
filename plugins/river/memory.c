/* struct ucred (SO_PEERCRED) */
#define _GNU_SOURCE

#include "memory.h"

#include "json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

static const char *const MODES[] = {"tile", "float", "fullscreen"};

static CTUI_WM_RWM_MODE mode_parse(const char *s) {
  for (int i = 0; i < 3; i++) {
    if (strcmp(s, MODES[i]) == 0) {
      return (CTUI_WM_RWM_MODE)i;
    }
  }
  return CTUI_WM_RWM_MODE_TILE;
}

int ctui_wm_rwm_instance(int fd, char *instance, size_t cap) {
  instance[0] = '\0';
  struct ucred cred;
  socklen_t len = sizeof cred;
  if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0 ||
      cred.pid <= 0) {
    return -1;
  }
  char path[64], stat[1024];
  snprintf(path, sizeof path, "/proc/%d/stat", (int)cred.pid);
  FILE *f = fopen(path, "r");
  if (!f) {
    return -1;
  }
  size_t n = fread(stat, 1, sizeof stat - 1, f);
  fclose(f);
  stat[n] = '\0';
  /* field 22, counted after the ")" that ends comm (which may hold
   * spaces and parentheses) */
  char *p = strrchr(stat, ')');
  for (int field = 2; p && field < 22; field++) {
    p = strchr(p + 1, ' ');
  }
  if (!p) {
    return -1;
  }
  snprintf(instance, cap, "%d:%llu", (int)cred.pid, strtoull(p + 1, NULL, 10));
  return 0;
}

void ctui_wm_rwm_mem_add(CTUI_WM_RWM_MEMORY *m, const CTUI_WM_RWM_MEM *item) {
  if (m->count == m->cap) {
    int cap = m->cap ? m->cap * 2 : 16;
    CTUI_WM_RWM_MEM *items = realloc(m->items, (size_t)cap * sizeof *items);
    if (!items) {
      return;
    }
    m->items = items;
    m->cap = cap;
  }
  m->items[m->count++] = *item;
}

const CTUI_WM_RWM_MEM *ctui_wm_rwm_mem_find(const CTUI_WM_RWM_MEMORY *m,
                                            const char *id) {
  for (int i = 0; id && i < m->count; i++) {
    if (strcmp(m->items[i].id, id) == 0) {
      return &m->items[i];
    }
  }
  return NULL;
}

void ctui_wm_rwm_mem_clear(CTUI_WM_RWM_MEMORY *m) {
  free(m->items);
  m->items = NULL;
  m->count = m->cap = 0;
}

char *ctui_wm_rwm_mem_json(const CTUI_WM_RWM_MEMORY *m) {
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "{\"instance\":");
  ctui_wm_json_quote(&b, m->instance);
  ctui_wm_buf_printf(&b, ",\"windows\":[");
  for (int i = 0; i < m->count; i++) {
    const CTUI_WM_RWM_MEM *e = &m->items[i];
    ctui_wm_buf_printf(&b, "%s\n{\"id\":", i ? "," : "");
    ctui_wm_json_quote(&b, e->id);
    ctui_wm_buf_printf(&b, ",\"output\":");
    ctui_wm_json_quote(&b, e->output);
    ctui_wm_buf_printf(&b, ",\"mode\":\"%s\",\"before_fs\":\"%s\",\"zone\":",
                       MODES[e->mode], MODES[e->before_fs]);
    ctui_wm_json_quote(&b, e->zone);
    ctui_wm_buf_printf(&b, ",\"box\":[%d,%d,%d,%d],\"parent\":", e->box.x,
                       e->box.y, e->box.w, e->box.h);
    ctui_wm_json_quote(&b, e->parent);
    ctui_wm_buf_printf(&b, "}");
  }
  ctui_wm_buf_printf(&b, "]}\n");
  return b.s;
}

void ctui_wm_rwm_mem_parse(const char *text, const char *instance,
                           CTUI_WM_RWM_MEMORY *out) {
  snprintf(out->instance, sizeof out->instance, "%s", instance);
  char err[128];
  CTUI_WM_JSON *root = text ? ctui_wm_json_parse(text, err, sizeof err) : NULL;
  const char *theirs =
      ctui_wm_json_str(ctui_wm_json_get(root, "instance"), "");
  CTUI_WM_JSON *wins = ctui_wm_json_get(root, "windows");
  if (!*instance || strcmp(theirs, instance) != 0 || !wins ||
      wins->type != CTUI_WM_JSON_ARRAY) {
    ctui_wm_json_free(root);
    return;
  }
  for (int i = 0; i < wins->count; i++) {
    const CTUI_WM_JSON *w = &wins->items[i];
    const char *id = ctui_wm_json_str(ctui_wm_json_get(w, "id"), "");
    if (!*id) {
      continue;
    }
    CTUI_WM_RWM_MEM e = {0};
    snprintf(e.id, sizeof e.id, "%s", id);
    snprintf(e.output, sizeof e.output, "%s",
             ctui_wm_json_str(ctui_wm_json_get(w, "output"), ""));
    e.mode = mode_parse(ctui_wm_json_str(ctui_wm_json_get(w, "mode"), ""));
    e.before_fs =
        mode_parse(ctui_wm_json_str(ctui_wm_json_get(w, "before_fs"), ""));
    if (e.before_fs == CTUI_WM_RWM_MODE_FULLSCREEN) {
      e.before_fs = CTUI_WM_RWM_MODE_TILE;
    }
    snprintf(e.zone, sizeof e.zone, "%s",
             ctui_wm_json_str(ctui_wm_json_get(w, "zone"), ""));
    snprintf(e.parent, sizeof e.parent, "%s",
             ctui_wm_json_str(ctui_wm_json_get(w, "parent"), ""));
    const CTUI_WM_JSON *box = ctui_wm_json_get(w, "box");
    if (box && box->type == CTUI_WM_JSON_ARRAY && box->count == 4) {
      e.box = (CTUI_WM_RWM_BOX){(int)ctui_wm_json_num(&box->items[0], 0),
                                (int)ctui_wm_json_num(&box->items[1], 0),
                                (int)ctui_wm_json_num(&box->items[2], 0),
                                (int)ctui_wm_json_num(&box->items[3], 0)};
    }
    if (e.mode == CTUI_WM_RWM_MODE_FLOAT && (e.box.w <= 0 || e.box.h <= 0)) {
      e.mode = CTUI_WM_RWM_MODE_TILE;
    }
    ctui_wm_rwm_mem_add(out, &e);
  }
  ctui_wm_json_free(root);
}

void ctui_wm_rwm_mem_load(const char *path, const char *instance,
                          CTUI_WM_RWM_MEMORY *out) {
  char *text = NULL;
  FILE *f = fopen(path, "r");
  if (f) {
    size_t cap = 0, len = 0, n;
    char chunk[4096];
    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) {
      if (len + n + 1 > cap) {
        cap = (len + n + 1) * 2;
        char *t = realloc(text, cap);
        if (!t) {
          break;
        }
        text = t;
      }
      memcpy(text + len, chunk, n);
      len += n;
      text[len] = '\0';
    }
    fclose(f);
  }
  ctui_wm_rwm_mem_parse(text, instance, out);
  free(text);
}

int ctui_wm_rwm_mem_save(const char *path, const char *json) {
  char tmp[4200];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  FILE *f = fopen(tmp, "w");
  if (!f) {
    return -1;
  }
  int ok = fputs(json, f) >= 0;
  ok = fclose(f) == 0 && ok;
  if (!ok || rename(tmp, path) != 0) {
    remove(tmp);
    return -1;
  }
  return 0;
}
