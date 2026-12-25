#ifndef CTUI_WM_FILES_METACACHE_H
#define CTUI_WM_FILES_METACACHE_H

#include "base/plugin.h"

#include <sys/stat.h>

/* plugins/meta's records kept between searches (notes/files-search.md f4):
 * $XDG_CACHE_HOME/ctui-files/meta.ndjson, a line per file -- its path,
 * size, mtime in ns, then the fields meta read, as --format=json writes
 * them (jq reads it) -- after a header line naming meta's version and
 * field count (another, or a broken file, starts it afresh). A search
 * looks a file up by path, size and mtime before opening it, and appends
 * what it had to read; a file meta couldn't read is kept too (no
 * fields), so it isn't opened every time. Covers aren't kept. The file
 * is read whole when opened (ctui's json/record.h: no tree) and
 * rewritten without its superseded lines on close once they're a good
 * share of it; two searches appending at once is fine (O_APPEND, a line
 * a write). */

typedef struct CTUI_WM_FILES_CACHE CTUI_WM_FILES_CACHE;

/* meta's cache at path (NULL: the default; its folder made): NULL when
 * it can't be (no memory, an unwritable folder: searching goes on
 * without) */
CTUI_WM_FILES_CACHE *ctui_wm_files_cache_open(const CTUI_WM_META_OPS *meta,
                                              const char *path);

/* path (absolute, or from the cwd) with st's size and mtime: 1 a hit,
 * *out its record (NULL: meta couldn't read it; valid until the next call
 * or close), 0 not there or stale */
int ctui_wm_files_cache_get(CTUI_WM_FILES_CACHE *cache, const char *path,
                            const struct stat *file_info,
                            const CTUI_WM_META_REC **out);
/* what meta read of path (`rec` NULL: nothing) appended */
void ctui_wm_files_cache_put(CTUI_WM_FILES_CACHE *cache, const char *path,
                             const struct stat *file_info,
                             const CTUI_WM_META_REC *rec);

/* how it went: lookups that hit, missed, lines written */
typedef struct {
  long long hits, misses, written, lines;
} CTUI_WM_FILES_CACHE_STATS;
void ctui_wm_files_cache_stats(const CTUI_WM_FILES_CACHE *cache,
                               CTUI_WM_FILES_CACHE_STATS *st);

/* closed; compacted first when its superseded lines are worth it */
void ctui_wm_files_cache_close(CTUI_WM_FILES_CACHE *cache);

/* the default file: $XDG_CACHE_HOME/ctui-files/meta.ndjson */
int ctui_wm_files_cache_path(char *out, size_t cap);

#endif
