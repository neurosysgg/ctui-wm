#ifndef CTUI_WM_FILES_PLACES_H
#define CTUI_WM_FILES_PLACES_H

#include "saved.h"

#include <limits.h>

/* The sidebar's places, grouped: "Places" (home, the XDG user dirs that
 * exist, the root, the trash), "Bookmarks" (GTK's bookmarks file, the one
 * nautilus and the file choosers share), "Devices" (what's mounted under
 * /run/media, /media, /mnt) and "Searches" (saved.h's). */

#define CTUI_WM_FILES_PLACES_MAX (64 + CTUI_WM_FILES_SAVED_MAX)

typedef struct {
  char label[128];
  char path[PATH_MAX]; /* "" for a group's heading */
  int search;          /* a saved search: 1 + its index (path its "in") */
} CTUI_WM_FILES_PLACE;

typedef struct {
  CTUI_WM_FILES_PLACE items[CTUI_WM_FILES_PLACES_MAX];
  int count;
} CTUI_WM_FILES_PLACES;

/* reads them all again. home: $HOME; config: $XDG_CONFIG_HOME (or
 * home/.config); mounts: a mounts table (/proc/self/mounts); trash: the
 * home trash's files/ folder, listed last under Places (NULL: not), then
 * "Trash on NAME" for every mounted file system whose own trash (for
 * our uid: .Trash-UID or .Trash/UID at its top) holds something */
void ctui_wm_files_places_load(CTUI_WM_FILES_PLACES *places, const char *home,
                               const char *config, const char *mounts,
                               const char *trash);

/* the "Searches" group (s's, none when empty) in place of the one there,
 * last */
void ctui_wm_files_places_searches(CTUI_WM_FILES_PLACES *places,
                                   const CTUI_WM_FILES_SAVED *saved);

/* "%20" and friends decoded in place (a bookmark's file:// URL) */
void ctui_wm_files_url_decode(char *text);

#endif
