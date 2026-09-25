#ifndef CTUI_WM_PLUGIN_H
#define CTUI_WM_PLUGIN_H

#include "config.h"

#include <stddef.h>

/* Plugins: shared objects (plugins/NAME.so, installed in
 * <prefix>/lib/ctui-wm/) loaded with dlopen() when something needs them,
 * so their libraries stay out of every other ctui-wm process. A plugin
 * uses ctui and ctui-wm straight from the binary (it's linked -rdynamic)
 * and exports one vtable, `const CTUI_WM_PLUGIN ctui_wm_plugin`:
 *   - a NULL slot is "not implemented": the slots it fills are what it
 *     can do (the lock screen fills `lock`), so the host checks a slot
 *     rather than a list of capabilities;
 *   - `init` is required (ctui_wm_plugin_validate());
 *   - GUI slots deal in ctui types (a CTUI_WIDGET for a whole element);
 *   - slots are only ever appended: `size` is the struct the plugin was
 *     built with, and slots past it read as NULL. CTUI_WM_PLUGIN_ABI goes
 *     up only when a slot's meaning changes, and config_size catches a
 *     plugin built against another CTUI_WM_CONFIG (a partial install).
 *
 * Where NAME.so is looked for, first match wins: each directory in
 * $CTUI_WM_PLUGIN_PATH (':'-separated), plugins/ next to the binary (the
 * build tree), ../lib/ctui-wm/ from it (installed). */

#define CTUI_WM_PLUGIN_ABI 1

typedef struct {
  /* what the plugin was built against */
  int abi;
  size_t size;        /* sizeof(CTUI_WM_PLUGIN) */
  size_t config_size; /* sizeof(CTUI_WM_CONFIG) */
  const char *name;   /* its file's NAME */

  /* required: 0, or -1 (logged) if it can't run */
  int (*init)(const CTUI_WM_CONFIG *cfg);
  /* before it's unloaded */
  void (*fini)(void);

  /* `ctui-wm lock` (plugins/lock/lock.h): the exit status */
  int (*lock)(const CTUI_WM_CONFIG *cfg, int preview, int ready_fd);
} CTUI_WM_PLUGIN;

/* how a plugin fills in the fields every one has */
#define CTUI_WM_PLUGIN_HEADER(NAME)                                         \
  .abi = CTUI_WM_PLUGIN_ABI, .size = sizeof(CTUI_WM_PLUGIN),                \
  .config_size = sizeof(CTUI_WM_CONFIG), .name = (NAME)

/* whether p (size bytes of it) is a usable plugin called name: 0, or -1
 * with why in err */
int ctui_wm_plugin_validate(const CTUI_WM_PLUGIN *p, size_t size,
                            const char *name, char *err, size_t err_cap);

/* finds, loads, validates and inits plugin name: its vtable (slots
 * past what it was built with are NULL), or NULL with why in err */
const CTUI_WM_PLUGIN *ctui_wm_plugin_load(const char *name,
                                          const CTUI_WM_CONFIG *cfg,
                                          char *err, size_t err_cap);
/* fini and dlclose every loaded plugin */
void ctui_wm_plugin_unload_all(void);

#endif
