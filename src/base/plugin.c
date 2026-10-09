/* dlopen(), readlink() are POSIX: not C11 */
#define _GNU_SOURCE

#include "base/plugin.h"

#include "ctui.h"

#include <dlfcn.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_PLUGINS 8

typedef struct {
  void *handle;
  CTUI_WM_PLUGIN vt; /* the plugin's slots, NULL past its own size */
} LOADED;

/* the process's plugins: each dlopen()ed once, whoever asks (process-wide
 * by nature: the libraries are) */
static LOADED g_loaded[MAX_PLUGINS];
static int g_count;

int ctui_wm_plugin_validate(const CTUI_WM_PLUGIN *p, size_t size,
                            const char *name, char *err, size_t err_cap) {
  if (size < offsetof(CTUI_WM_PLUGIN, fini) || p->size != size) {
    snprintf(err, err_cap, "%s: not a ctui-wm plugin (size %zu)", name, size);
    return -1;
  }
  if (p->abi != CTUI_WM_PLUGIN_ABI) {
    snprintf(err, err_cap, "%s: built for plugin ABI %d, this is %d", name,
             p->abi, CTUI_WM_PLUGIN_ABI);
    return -1;
  }
  if (p->config_size != sizeof(CTUI_WM_CONFIG)) {
    snprintf(err, err_cap,
             "%s: built against another ctui-wm (config %zu bytes, this "
             "one %zu): reinstall both",
             name, p->config_size, sizeof(CTUI_WM_CONFIG));
    return -1;
  }
  if (!p->name || strcmp(p->name, name) != 0) {
    snprintf(err, err_cap, "%s: calls itself \"%s\"", name,
             p->name ? p->name : "");
    return -1;
  }
  if (!p->init) {
    snprintf(err, err_cap, "%s: has no init", name);
    return -1;
  }
  return 0;
}

/* dir/name.so, if it's there */
static int candidate(const char *dir, size_t len, const char *name, char *out,
                     size_t cap) {
  if (!len) {
    return 0;
  }
  snprintf(out, cap, "%.*s/%s.so", (int)len, dir, name);
  return access(out, R_OK) == 0;
}

static int find(const char *name, char *out, size_t cap) {
  const char *path = getenv("CTUI_WM_PLUGIN_PATH");
  for (const char *p = path; p && *p;) {
    size_t len = strcspn(p, ":");
    if (candidate(p, len, name, out, cap)) {
      return 0;
    }
    p += len + (p[len] == ':');
  }
  char exe[PATH_MAX];
  ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
  if (n <= 0) {
    return -1;
  }
  exe[n] = '\0';
  char *slash = strrchr(exe, '/');
  if (!slash) {
    return -1;
  }
  *slash = '\0';
  char dir[PATH_MAX + 32];
  snprintf(dir, sizeof dir, "%s/plugins", exe);
  if (candidate(dir, strlen(dir), name, out, cap)) {
    return 0;
  }
  snprintf(dir, sizeof dir, "%s/../lib/ctui-wm", exe);
  return candidate(dir, strlen(dir), name, out, cap) ? 0 : -1;
}

const CTUI_WM_PLUGIN *ctui_wm_plugin_load(const char *name,
                                          const CTUI_WM_CONFIG *cfg, char *err,
                                          size_t err_cap) {
  for (int i = 0; i < g_count; i++) {
    if (strcmp(g_loaded[i].vt.name, name) == 0) {
      return &g_loaded[i].vt;
    }
  }
  char path[PATH_MAX + 64];
  if (g_count == MAX_PLUGINS) {
    snprintf(err, err_cap, "%s: too many plugins loaded", name);
    return NULL;
  }
  if (find(name, path, sizeof path) != 0) {
    snprintf(err, err_cap, "%s: no %s.so (make install?)", name, name);
    return NULL;
  }
  void *handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
  if (!handle) {
    snprintf(err, err_cap, "%s: %s", name, dlerror());
    return NULL;
  }
  const CTUI_WM_PLUGIN *raw = dlsym(handle, "ctui_wm_plugin");
  if (!raw) {
    snprintf(err, err_cap, "%s: %s exports no ctui_wm_plugin", name, path);
    dlclose(handle);
    return NULL;
  }
  if (ctui_wm_plugin_validate(raw, raw->size, name, err, err_cap) != 0) {
    dlclose(handle);
    return NULL;
  }
  LOADED *l = &g_loaded[g_count];
  memset(&l->vt, 0, sizeof l->vt);
  memcpy(&l->vt, raw, raw->size < sizeof l->vt ? raw->size : sizeof l->vt);
  l->handle = handle;
  if (l->vt.init(cfg) != 0) {
    snprintf(err, err_cap, "%s: init failed", name);
    dlclose(handle);
    return NULL;
  }
  g_count++;
  ctui_logf(E_INF, "[CTUI_WM:PLUGIN] - %s from %s @ tick %d\n", name, path,
            ctui_tick_advance());
  return &l->vt;
}

void ctui_wm_plugin_unload_all(void) {
  while (g_count > 0) {
    LOADED *l = &g_loaded[--g_count];
    if (l->vt.fini) {
      l->vt.fini();
    }
    dlclose(l->handle);
  }
}
