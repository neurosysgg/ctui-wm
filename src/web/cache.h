#ifndef CTUI_WM_WEB_CACHE_H
#define CTUI_WM_WEB_CACHE_H

#include <stddef.h>

/* Replies kept on disk, a file per URL (named by its hash; the URL inside
 * it, so a collision is a miss), with what revalidates one (ETag,
 * Last-Modified) and how long it's fresh (Cache-Control's max-age).
 * Written to a temporary file and renamed in, so threads and processes
 * sharing a folder never read half a reply. A hit's file is touched:
 * trimming drops the least recently used first. */

typedef struct {
  char *body; /* malloc'd, NUL-terminated */
  size_t len;
  char etag[128], modified[64], type[128];
  char *where;       /* malloc'd: the URL a redirect led to, NULL = url's own */
  long long fetched; /* Unix seconds */
  long long max_age; /* seconds it stays fresh; -1 = the server didn't say */
} CTUI_WM_CACHED;

/* $XDG_CACHE_HOME/ctui-wm/web (~/.cache/... without it) into out: 0, or -1
 * if it doesn't fit (or there's no home) */
int ctui_wm_cache_dir(char *out, size_t cap);

/* url's entry in dir: 1 with `cached` filled (free with cached_free()), 0 if
 * there's none (`cached` empty) */
int ctui_wm_cache_get(const char *dir, const char *url, CTUI_WM_CACHED *cached);
/* `cached` kept as url's entry in dir (made if missing): 0, or -1 (logged) */
int ctui_wm_cache_put(const char *dir, const char *url,
                      const CTUI_WM_CACHED *cached);
void ctui_wm_cache_cached_free(CTUI_WM_CACHED *cached);

/* 1 if `cached` may be used at now without asking the server */
int ctui_wm_cache_fresh(const CTUI_WM_CACHED *cached, long long now);

/* the least recently used entries removed until dir holds at most cap
 * bytes: how many were */
int ctui_wm_cache_trim(const char *dir, long long cap);

#endif
