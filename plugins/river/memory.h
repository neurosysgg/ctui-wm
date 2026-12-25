#ifndef CTUI_WM_RWM_MEMORY_H
#define CTUI_WM_RWM_MEMORY_H

#include "rules.h"

#include <stddef.h>

/* Where each window was, kept in a file so that a restarted WM (crash,
 * upgrade) puts the windows river hands it back where they were, instead
 * of re-tiling them all under the pointer. Keyed by river's window
 * identifier, which river never reuses -- within one river: the file
 * carries river's instance (pid + start time) and another one's is
 * ignored. */

typedef enum {
  CTUI_WM_RWM_MODE_TILE,
  CTUI_WM_RWM_MODE_FLOAT,
  CTUI_WM_RWM_MODE_FULLSCREEN,
} CTUI_WM_RWM_MODE;

typedef struct {
  char id[48];
  char output[64];
  CTUI_WM_RWM_MODE mode, before_fs;
  char zone[64];       /* a tiled one's zone, "" = its area */
  CTUI_WM_RWM_BOX box; /* a floating one's, relative to its output */
  char parent[48];     /* a dialog's window: river may not say again */
} CTUI_WM_RWM_MEM;

typedef struct {
  char instance[64];
  CTUI_WM_RWM_MEM *items;
  int count, cap;
} CTUI_WM_RWM_MEMORY;

/* "PID:STARTTIME" of the process at the other end of a unix socket (the
 * compositor, from the Wayland fd); 0, or -1 with instance "" */
int ctui_wm_rwm_instance(int fd, char *instance, size_t cap);

/* appends one (no dedup: the caller builds a fresh memory each time) */
void ctui_wm_rwm_mem_add(CTUI_WM_RWM_MEMORY *memory,
                         const CTUI_WM_RWM_MEM *item);
const CTUI_WM_RWM_MEM *ctui_wm_rwm_mem_find(const CTUI_WM_RWM_MEMORY *memory,
                                            const char *id);
void ctui_wm_rwm_mem_clear(CTUI_WM_RWM_MEMORY *memory);

/* the file's JSON (malloc'd) and back: parsing keeps only entries of
 * instance (another river's, or a bad file, gives an empty memory) */
char *ctui_wm_rwm_mem_json(const CTUI_WM_RWM_MEMORY *memory);
void ctui_wm_rwm_mem_parse(const char *text, const char *instance,
                           CTUI_WM_RWM_MEMORY *out);

/* read path into out (empty when missing or not this instance's); write
 * m through a temporary file + rename: 0, or -1 */
void ctui_wm_rwm_mem_load(const char *path, const char *instance,
                          CTUI_WM_RWM_MEMORY *out);
int ctui_wm_rwm_mem_save(const char *path, const char *json);

#endif
