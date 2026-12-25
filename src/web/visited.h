#ifndef CTUI_WM_WEB_VISITED_H
#define CTUI_WM_WEB_VISITED_H

#include <stddef.h>
#include <stdint.h>

/* The pages followed (PLAN.md n3, visited links): a set of URLs kept in
 * $XDG_STATE_HOME/ctui-web/visited, a line per visit ("SECONDS URL"),
 * appended -- by every ctui-web running, each line one write(), so two
 * never interleave. Loaded at open; visits older than KEEP_DAYS dropped
 * then, and the file written again when it holds mostly stale lines. A
 * URL is kept as its hash (FNV-1a 64), its fragment part of it -- "#name"
 * links are their own, as in browsers. In memory without a path. */

typedef struct {
  uint64_t hash;
  long long seen; /* Unix seconds, the last visit; 0 = an empty slot */
} CTUI_WM_VISITED_SLOT;

typedef struct {
  CTUI_WM_VISITED_SLOT *slot; /* open addressing, cap a power of 2 */
  size_t cap, n;
  char path[4096]; /* "" = memory only */
} CTUI_WM_VISITED;

/* $XDG_STATE_HOME/ctui-web/visited (~/.local/state/... without it) into
 * out: 0, or -1 if it doesn't fit (or there's no home) */
int ctui_wm_visited_path(char *out, size_t cap);

/* `visited` loaded from path (NULL: memory only; a missing file is an empty
 * set, its folder made on the first add): 0, or -1 without memory */
int ctui_wm_visited_open(CTUI_WM_VISITED *visited, const char *path);
void ctui_wm_visited_free(CTUI_WM_VISITED *visited);

/* url visited at now (Unix seconds): written when it's new or last seen
 * a day or more before. 1 if it was new, 0 if not, -1 (no memory) */
int ctui_wm_visited_add(CTUI_WM_VISITED *visited, const char *url,
                        long long now);
/* 1 if url was visited */
int ctui_wm_visited_has(const CTUI_WM_VISITED *visited, const char *url);

#endif
