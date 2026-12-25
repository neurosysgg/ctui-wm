#ifndef CTUI_WM_QOBUZ_SYNC_H
#define CTUI_WM_QOBUZ_SYNC_H

#include "account.h"
#include "api.h"
#include "catalog.h"

#include <stddef.h>

/* The user's purchases into their music folder (notes/music-streaming.md
 * q4): each bought track downloaded once, in the best format bought up to
 * the one asked for, as music_dir/ARTIST/ALBUM (YEAR)/NN TITLE.flac with
 * its tags, the album's cover beside it as cover.jpg. What's done is kept
 * in the state dir's purchases.json (track id -> file), so a sync fetches
 * only what's new; a file already where one would go is left alone (the
 * user's own copy, a zip from the shop). Only purchases: nothing streamed
 * is ever written. */

/* a path component of `text`: '/' and control characters as '-' or dropped,
 * no leading dot, no trailing blanks or dots, at most 120 bytes (cut at a
 * character's start); "" -> "_" */
void ctui_wm_qobuz_name_part(const char *text, char *out, size_t cap);

/* where track `qobuz_track` of album a goes (ext "flac", "mp3"): 0, or -1 if it
 * doesn't fit */
int ctui_wm_qobuz_track_path(const char *music_dir,
                             const CTUI_WM_QOBUZ_ALBUM *qobuz_album,
                             const CTUI_WM_QOBUZ_TRACK *qobuz_track,
                             const char *ext, char *out, size_t cap);

/* t's Vorbis comments ("FIELD=value") into tags[0..max-1], NULL-ended,
 * the strings in b (pointers into it: valid until b changes): how many */
int ctui_wm_qobuz_tags(const CTUI_WM_QOBUZ_ALBUM *album,
                       const CTUI_WM_QOBUZ_TRACK *qobuz_track, CTUI_BUF *buf,
                       const char **tags, int max);

/* the memo: track ids done, and where they went */
typedef struct {
  long long *id;
  char **path;
  int n, cap;
} CTUI_WM_QOBUZ_MEMO;

/* dir's purchases.json into `memo` (none: empty): 0, or -1 with why in err */
int ctui_wm_qobuz_memo_load(const char *dir, CTUI_WM_QOBUZ_MEMO *memo,
                            char *err, size_t err_cap);
int ctui_wm_qobuz_memo_save(const char *dir, const CTUI_WM_QOBUZ_MEMO *memo,
                            char *err, size_t err_cap);
/* id's path, or NULL */
const char *ctui_wm_qobuz_memo_get(const CTUI_WM_QOBUZ_MEMO *memo,
                                   long long id);
int ctui_wm_qobuz_memo_set(CTUI_WM_QOBUZ_MEMO *memo, long long id,
                           const char *path);
void ctui_wm_qobuz_memo_free(CTUI_WM_QOBUZ_MEMO *memo);

/* every purchase into `albums`: the albums (their tracks left for the sync's
 * album/get), the single tracks each in its album: 0, or -1 with why in
 * err */
int ctui_wm_qobuz_purchases(const CTUI_WM_QOBUZ *qobuz,
                            CTUI_WM_QOBUZ_ALBUMS *albums, char *err,
                            size_t err_cap);

typedef struct {
  CTUI_WM_QOBUZ *q; /* its secret settled by the first signed call */
  const CTUI_WM_QOBUZ_CONF *c;
  const char *dir; /* the state dir (the memo) */
  int dry;         /* only say what would be fetched */
  /* a line of what's happening ("+ path", "= path (there)", "! ...") */
  void (*say)(void *ctx, const char *line);
  /* a download's bytes so far, of total (0: not said); NULL: not wanted */
  void (*progress)(void *ctx, size_t got, size_t total);
  void *ctx;
} CTUI_WM_QOBUZ_SYNC;

typedef struct {
  int fetched, there, failed;
} CTUI_WM_QOBUZ_SYNCED;

/* `albums`'s tracks not done yet fetched (album/get first where `albums`
 * holds only the album): 0 (some may have failed: synced->failed, each said),
 * or -1 with why in err when it can't go on (the memo, the token refused) */
int ctui_wm_qobuz_sync(const CTUI_WM_QOBUZ_SYNC *sync,
                       CTUI_WM_QOBUZ_ALBUMS *albums,
                       CTUI_WM_QOBUZ_SYNCED *synced, char *err, size_t err_cap);

#endif
