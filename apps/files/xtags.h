#ifndef CTUI_WM_FILES_XTAGS_H
#define CTUI_WM_FILES_XTAGS_H

#include <stddef.h>

/* What a file says about itself in its extended attributes, the
 * freedesktop names Dolphin (Baloo) uses too, so either shows the other's
 * (notes/files-search.md f6 step 4):
 *   user.xdg.tags     tags, comma-separated ("music,to do")
 *   user.baloo.rating 0-10, half stars (Dolphin); shown and asked as 0-5
 *   user.xdg.comment  a line of text
 * They follow the file through a rename, a move and ctui-files' copy.
 * File systems without user attributes (vfat, exfat, some FUSE ones)
 * refuse them: ENOTSUP. */

#define CTUI_WM_FILES_TAGS_MAX 1024 /* the list, joined */
#define CTUI_WM_FILES_COMMENT_MAX 1024

typedef struct {
  char tags[CTUI_WM_FILES_TAGS_MAX]; /* "a,b": trimmed, none empty, "" none */
  int rating;                        /* 0-10 as stored, -1 none */
  char comment[CTUI_WM_FILES_COMMENT_MAX];
} CTUI_WM_FILES_XATTRS;

/* path's (a link: its target's) into *x: 1 it has any, 0 none (or its
 * file system has none) */
int ctui_wm_files_xattrs_read(const char *path, CTUI_WM_FILES_XATTRS *x);
/* x written to path, each attribute removed where x has none: 0, or -1
 * with errno (ENOTSUP: no attributes there) */
int ctui_wm_files_xattrs_write(const char *path, const CTUI_WM_FILES_XATTRS *x);

/* a rating as stars (0-5: half stars rounded up), -1 for none */
int ctui_wm_files_stars(int rating);

/* list ("a, b,,c ") tidied into out: each tag trimmed, empty ones and
 * repeats dropped, joined with ","; how many */
int ctui_wm_files_tags_tidy(const char *list, char *out, size_t cap);
/* 1 if the tidy list has tag (whole, any case) */
int ctui_wm_files_tags_has(const char *list, const char *tag);
/* list (tidy) with add's tags added and drop's removed, into out */
void ctui_wm_files_tags_edit(const char *list, const char *add,
                             const char *drop, char *out, size_t cap);

/* --- several files at once (ctui-files' `t`) --- */

/* what n files share: the tags all of them have, the rating and comment
 * if they all agree. *mixed: CTUI_WM_FILES_MIXED_* where they don't */
enum { CTUI_WM_FILES_MIXED_RATING = 1, CTUI_WM_FILES_MIXED_COMMENT = 2 };
void ctui_wm_files_xattrs_shared(char *const *paths, int count,
                                 CTUI_WM_FILES_XATTRS *out, int *mixed);
/* before (what they shared) edited into after, onto each of `count` files: the
 * tags added and removed (each file's others kept), the rating and
 * comment where after changed them. done(path, its attributes now) for
 * each written. How many were, -1 when the first failed (errno) */
int ctui_wm_files_xattrs_apply(char *const *paths, int count,
                               const CTUI_WM_FILES_XATTRS *before,
                               const CTUI_WM_FILES_XATTRS *after,
                               void (*done)(void *userdata, const char *path,
                                            const CTUI_WM_FILES_XATTRS *xattrs),
                               void *ctx);

/* every user.* attribute of the file at from onto to (both open fds):
 * best effort, a target without attributes keeps none */
void ctui_wm_files_xattrs_copy_fd(int from, int to);
/* the same by path, links not followed (a folder's, after its copy) */
void ctui_wm_files_xattrs_copy_path(const char *from, const char *to);

#endif
