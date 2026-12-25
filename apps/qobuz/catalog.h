#ifndef CTUI_WM_QOBUZ_CATALOG_H
#define CTUI_WM_QOBUZ_CATALOG_H

#include "json/json.h"

#include <stddef.h>

/* Qobuz's albums and tracks as its replies give them (album/get,
 * purchase/getUserPurchases, track/getFileUrl), read into what a sync
 * needs. Strings are malloc'd ("" when the reply leaves one out). */

typedef struct {
  long long id;
  char *title; /* with its version: "Song (Live)" */
  char *artist, *composer, *isrc, *copyright;
  int number, disc; /* track_number, media_number (1 when not said) */
  int duration;     /* seconds */
  int bits;         /* the best there is: 24 */
  double khz;       /* 96, 44.1 */
} CTUI_WM_QOBUZ_TRACK;

typedef struct {
  char *id; /* Qobuz's album ids are strings */
  char *title, *artist, *date /* "YYYY-MM-DD" or "" */, *genre, *label, *upc,
      *copyright, *cover /* the large picture's URL */;
  int total, discs;       /* tracks_count, media_count */
  CTUI_WM_QOBUZ_TRACK *t; /* those the reply holds: album/get's all of
                           * them, a purchased track's album that one */
  int n;
} CTUI_WM_QOBUZ_ALBUM;

/* an album object (album/get's reply, a purchase list's item, a track's
 * "album") into a, its tracks.items too: 0, or -1 with why in err (no id,
 * out of memory). Free a after either way. */
int ctui_wm_qobuz_album_parse(const CTUI_JSON *json, CTUI_WM_QOBUZ_ALBUM *album,
                              char *err, size_t err_cap);
/* a track object into `track` (album, when given, fills the artist it leaves
 * out): 0, or -1 (no id) */
int ctui_wm_qobuz_track_parse(const CTUI_JSON *json,
                              const CTUI_WM_QOBUZ_ALBUM *album,
                              CTUI_WM_QOBUZ_TRACK *track);
void ctui_wm_qobuz_track_free(CTUI_WM_QOBUZ_TRACK *track);
void ctui_wm_qobuz_album_free(CTUI_WM_QOBUZ_ALBUM *album);

/* purchases: albums, and single tracks each as its album holding only it */
typedef struct {
  CTUI_WM_QOBUZ_ALBUM *a;
  int n, cap;
} CTUI_WM_QOBUZ_ALBUMS;

/* a purchase/getUserPurchases page (type "albums" or "tracks") appended
 * to `albums`: the items it held (*total: how many there are in all), or -1
 * with why in err */
int ctui_wm_qobuz_purchases_parse(const CTUI_JSON *json, const char *type,
                                  CTUI_WM_QOBUZ_ALBUMS *albums, int *total,
                                  char *err, size_t err_cap);
void ctui_wm_qobuz_albums_free(CTUI_WM_QOBUZ_ALBUMS *albums);

/* where a track's file is (track/getFileUrl's reply) */
typedef struct {
  char *url;  /* malloc'd; never logged or shown: it is signed */
  int format; /* format_id: 27, 7, 6, 5 */
  int bits;
  double khz;
  char mime[64]; /* "audio/flac", "audio/mpeg" */
} CTUI_WM_QOBUZ_FILE;

/* the reply into `file`: 0, or -1 with why in err (a 30 s sample: not bought
 * or no subscription; only segments; no URL) */
int ctui_wm_qobuz_file_parse(const CTUI_JSON *json, CTUI_WM_QOBUZ_FILE *file,
                             char *err, size_t err_cap);
void ctui_wm_qobuz_file_free(CTUI_WM_QOBUZ_FILE *file);

#endif
