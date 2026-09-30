#ifndef CTUI_WM_FEEDS_MEDIA_H
#define CTUI_WM_FEEDS_MEDIA_H

#include <stddef.h>

/* ctui-feeds' downloaded episodes (PLAN.md "Integrations", i4): files in
 * $XDG_CACHE_HOME/ctui-feeds/media, one per enclosure URL, named
 * "HASH-NAME" (HASH: the URL's FNV-1a, NAME: the URL's last path segment,
 * made safe, with an extension). What's there is the whole state: a file
 * is a finished download, "FILE.part" one under way or broken off
 * (web/fetch.h resumes it). Nothing in the feeds' own state, so the
 * watcher needn't know. */

enum {
  CTUI_WM_FEEDS_MEDIA_NONE = 0,
  CTUI_WM_FEEDS_MEDIA_PART, /* a .part: under way or broken off */
  CTUI_WM_FEEDS_MEDIA_DONE,
};

/* the most the folder holds, finished and partial alike; beyond it the
 * least recently used go (played ones count as used) */
#define CTUI_WM_FEEDS_MEDIA_CAP (2LL << 30)

/* $XDG_CACHE_HOME/ctui-feeds/media (~/.cache/... without it) into out:
 * 0, or -1 */
int ctui_wm_feeds_media_dir(char *out, size_t cap);

/* where url's download goes in dir; type (the enclosure's, or NULL) gives
 * the extension when the URL's name has none. 0, or -1 if it doesn't fit */
int ctui_wm_feeds_media_path(const char *dir, const char *url, const char *type,
                             char *out, size_t cap);

/* path's state (CTUI_WM_FEEDS_MEDIA_*), its size (the .part's while
 * partial) into *size if non-NULL */
int ctui_wm_feeds_media_state(const char *path, long long *size);

/* path and its .part removed: how many files went */
int ctui_wm_feeds_media_remove(const char *path);

/* path marked used now (it was played): the trim keeps it longer */
void ctui_wm_feeds_media_touch(const char *path);

/* the least recently used downloads in dir removed (never keep, or its
 * .part) until the rest is at most cap bytes: how many went */
int ctui_wm_feeds_media_trim(const char *dir, long long cap, const char *keep);

/* whether our own player (ctui-audio: libsndfile) plays path's kind --
 * mp3, Ogg Vorbis/Opus, FLAC, WAV; not AAC/M4A or video, which go to the
 * desktop's default app */
int ctui_wm_feeds_media_ours(const char *path);

#endif
