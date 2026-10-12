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

#define MAX_PLUGINS 16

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
  if (size >= offsetof(CTUI_WM_PLUGIN, bind) + sizeof p->bind && p->uses &&
      !p->bind) {
    snprintf(err, err_cap, "%s: uses plugins but has no bind", name);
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

/* err = "name -> " + err: a used plugin's failure as its user's */
static void blame(const char *name, char *err, size_t err_cap) {
  char why[512];
  snprintf(why, sizeof why, "%s", err);
  snprintf(err, err_cap, "%s -> %s", name, why);
}

/* plugin name loaded with what it uses; chain[0..depth) its users being
 * loaded above it, *cycle set when one of them comes round again */
static const CTUI_WM_PLUGIN *load(const char *name, const CTUI_WM_CONFIG *cfg,
                                  const char **chain, int depth, int *cycle,
                                  char *err, size_t err_cap);

/* the plugins p uses, each loaded (depth first) into used[] in its order:
 * 0, or -1 with why in err */
static int load_uses(const CTUI_WM_PLUGIN *p, const CTUI_WM_CONFIG *cfg,
                     const char **chain, int depth, int *cycle,
                     const CTUI_WM_PLUGIN **used, char *err, size_t err_cap) {
  for (int i = 0; p->uses[i].name; i++) {
    if (i == MAX_PLUGINS) {
      snprintf(err, err_cap, "%s: uses more than %d plugins", p->name,
               MAX_PLUGINS);
      return -1;
    }
    const CTUI_WM_PLUGIN_USE *u = &p->uses[i];
    used[i] = load(u->name, cfg, chain, depth + 1, cycle, err, err_cap);
    if (used[i]) {
      continue;
    }
    if (u->required || *cycle) {
      blame(p->name, err, err_cap);
      return -1;
    }
    ctui_logf(E_INF, "[CTUI_WM:PLUGIN] - %s: without %s (%s) @ tick %d\n",
              p->name, u->name, err, ctui_tick_advance());
    err[0] = '\0';
  }
  return 0;
}

static const CTUI_WM_PLUGIN *load(const char *name, const CTUI_WM_CONFIG *cfg,
                                  const char **chain, int depth, int *cycle,
                                  char *err, size_t err_cap) {
  for (int i = 0; i < g_count; i++) {
    if (strcmp(g_loaded[i].vt.name, name) == 0) {
      return &g_loaded[i].vt;
    }
  }
  for (int i = 0; i < depth; i++) {
    if (strcmp(chain[i], name) == 0) {
      snprintf(err, err_cap, "%s: a cycle", name);
      *cycle = 1;
      return NULL;
    }
  }
  if (depth > MAX_PLUGINS || g_count == MAX_PLUGINS) {
    snprintf(err, err_cap, "%s: too many plugins loaded", name);
    return NULL;
  }
  chain[depth] = name;
  char path[PATH_MAX + 64];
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
  CTUI_WM_PLUGIN vt;
  memset(&vt, 0, sizeof vt);
  memcpy(&vt, raw, raw->size < sizeof vt ? raw->size : sizeof vt);
  if (vt.uses) {
    const CTUI_WM_PLUGIN *used[MAX_PLUGINS] = {0};
    if (load_uses(&vt, cfg, chain, depth, cycle, used, err, err_cap) != 0) {
      dlclose(handle);
      return NULL;
    }
    if (g_count == MAX_PLUGINS) {
      snprintf(err, err_cap, "%s: too many plugins loaded", name);
      dlclose(handle);
      return NULL;
    }
    vt.bind(used);
  }
  if (vt.init(cfg) != 0) {
    snprintf(err, err_cap, "%s: init failed", name);
    dlclose(handle);
    return NULL;
  }
  LOADED *l = &g_loaded[g_count++];
  l->vt = vt;
  l->handle = handle;
  ctui_logf(E_INF, "[CTUI_WM:PLUGIN] - %s from %s @ tick %d\n", name, path,
            ctui_tick_advance());
  return &l->vt;
}

const CTUI_WM_PLUGIN *ctui_wm_plugin_load(const char *name,
                                          const CTUI_WM_CONFIG *cfg, char *err,
                                          size_t err_cap) {
  const char *chain[MAX_PLUGINS + 1];
  int cycle = 0;
  return load(name, cfg, chain, 0, &cycle, err, err_cap);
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
