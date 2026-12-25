/* struct ucred (SO_PEERCRED) */
#define _GNU_SOURCE

#include "memory.h"

#include "base/fileread.h"
#include "json/json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

static const char *const MODES[] = {"tile", "float", "fullscreen"};

static CTUI_WM_RWM_MODE mode_parse(const char *text) {
  for (int i = 0; i < 3; i++) {
    if (strcmp(text, MODES[i]) == 0) {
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

  char path[64];
  char stat[1024];
  snprintf(path, sizeof path, "/proc/%d/stat", (int)cred.pid);
  FILE *file = fopen(path, "r");

  if (!file) {
    return -1;
  }

  size_t got = fread(stat, 1, sizeof stat - 1, file);
  fclose(file);
  stat[got] = '\0';
  /* field 22, counted after the ")" that ends comm (which may hold
   * spaces and parentheses) */
  char *cur = strrchr(stat, ')');

  for (int field = 2; cur && field < 22; field++) {
    cur = strchr(cur + 1, ' ');
  }

  if (!cur) {
    return -1;
  }

  snprintf(instance, cap, "%d:%llu", (int)cred.pid,
           strtoull(cur + 1, NULL, 10));
  return 0;
}

void ctui_wm_rwm_mem_add(CTUI_WM_RWM_MEMORY *memory,
                         const CTUI_WM_RWM_MEM *item) {
  if (memory->count == memory->cap) {
    int cap = memory->cap ? memory->cap * 2 : 16;
    CTUI_WM_RWM_MEM *items =
        realloc(memory->items, (size_t)cap * sizeof *items);

    if (!items) {
      return;
    }

    memory->items = items;
    memory->cap = cap;
  }

  memory->items[memory->count++] = *item;
}

const CTUI_WM_RWM_MEM *ctui_wm_rwm_mem_find(const CTUI_WM_RWM_MEMORY *memory,
                                            const char *id) {
  for (int i = 0; id && i < memory->count; i++) {
    if (strcmp(memory->items[i].id, id) == 0) {
      return &memory->items[i];
    }
  }

  return NULL;
}

void ctui_wm_rwm_mem_clear(CTUI_WM_RWM_MEMORY *memory) {
  free(memory->items);
  memory->items = NULL;
  memory->count = memory->cap = 0;
}

char *ctui_wm_rwm_mem_json(const CTUI_WM_RWM_MEMORY *memory) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"instance\":");
  ctui_json_quote(&buf, memory->instance);
  ctui_buf_printf(&buf, ",\"windows\":[");

  for (int i = 0; i < memory->count; i++) {
    const CTUI_WM_RWM_MEM *item = &memory->items[i];
    ctui_buf_printf(&buf, "%s\n{\"id\":", i ? "," : "");
    ctui_json_quote(&buf, item->id);
    ctui_buf_printf(&buf, ",\"output\":");
    ctui_json_quote(&buf, item->output);
    ctui_buf_printf(&buf, ",\"mode\":\"%s\",\"before_fs\":\"%s\",\"zone\":",
                    MODES[item->mode], MODES[item->before_fs]);
    ctui_json_quote(&buf, item->zone);
    ctui_buf_printf(&buf, ",\"box\":[%d,%d,%d,%d],\"parent\":", item->box.x,
                    item->box.y, item->box.w, item->box.h);
    ctui_json_quote(&buf, item->parent);
    ctui_buf_printf(&buf, "}");
  }

  ctui_buf_printf(&buf, "]}\n");
  return buf.s;
}

void ctui_wm_rwm_mem_parse(const char *text, const char *instance,
                           CTUI_WM_RWM_MEMORY *out) {
  snprintf(out->instance, sizeof out->instance, "%s", instance);
  char err[128];
  CTUI_JSON *root = text ? ctui_json_parse(text, err, sizeof err) : NULL;
  const char *theirs = ctui_json_str(ctui_json_get(root, "instance"), "");
  CTUI_JSON *wins = ctui_json_get(root, "windows");

  if (!*instance || strcmp(theirs, instance) != 0 || !wins ||
      wins->type != CTUI_JSON_ARRAY) {
    ctui_json_free(root);
    return;
  }

  for (int i = 0; i < wins->count; i++) {
    const CTUI_JSON *w = &wins->items[i];
    const char *id = ctui_json_str(ctui_json_get(w, "id"), "");

    if (!*id) {
      continue;
    }

    CTUI_WM_RWM_MEM mem = {0};
    snprintf(mem.id, sizeof mem.id, "%s", id);
    snprintf(mem.output, sizeof mem.output, "%s",
             ctui_json_str(ctui_json_get(w, "output"), ""));
    mem.mode = mode_parse(ctui_json_str(ctui_json_get(w, "mode"), ""));
    mem.before_fs =
        mode_parse(ctui_json_str(ctui_json_get(w, "before_fs"), ""));

    if (mem.before_fs == CTUI_WM_RWM_MODE_FULLSCREEN) {
      mem.before_fs = CTUI_WM_RWM_MODE_TILE;
    }

    snprintf(mem.zone, sizeof mem.zone, "%s",
             ctui_json_str(ctui_json_get(w, "zone"), ""));
    snprintf(mem.parent, sizeof mem.parent, "%s",
             ctui_json_str(ctui_json_get(w, "parent"), ""));
    const CTUI_JSON *box = ctui_json_get(w, "box");

    if (box && box->type == CTUI_JSON_ARRAY && box->count == 4) {
      mem.box = (CTUI_WM_RWM_BOX){
          ctui_json_int(&box->items[0], 0), ctui_json_int(&box->items[1], 0),
          ctui_json_int(&box->items[2], 0), ctui_json_int(&box->items[3], 0)};
    }

    if (mem.mode == CTUI_WM_RWM_MODE_FLOAT &&
        (mem.box.w <= 0 || mem.box.h <= 0)) {
      mem.mode = CTUI_WM_RWM_MODE_TILE;
    }

    ctui_wm_rwm_mem_add(out, &mem);
  }

  ctui_json_free(root);
}

void ctui_wm_rwm_mem_load(const char *path, const char *instance,
                          CTUI_WM_RWM_MEMORY *out) {
  char *text = ctui_wm_file_read(path, NULL);
  ctui_wm_rwm_mem_parse(text, instance, out);
  free(text);
}

int ctui_wm_rwm_mem_save(const char *path, const char *json) {
  char tmp[4200];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  FILE *file = fopen(tmp, "w");

  if (!file) {
    return -1;
  }

  int ok = fputs(json, file) >= 0;
  ok = fclose(file) == 0 && ok;

  if (!ok || rename(tmp, path) != 0) {
    remove(tmp);
    return -1;
  }

  return 0;
}
