#ifndef CTUI_WM_FILES_PREVIEW_H
#define CTUI_WM_FILES_PREVIEW_H

#include "dir.h"

#include <stddef.h>

#define CTUI_WM_FILES_PREVIEW_MAX (64 * 1024) /* a text file's head */
#define CTUI_WM_FILES_PREVIEW_NAMES 500       /* a directory's listing */

/* What the preview pane shows for one entry: a few lines about it (type,
 * size, when, permissions) and a body -- a directory's names, a text
 * file's first CTUI_WM_FILES_PREVIEW_MAX bytes (cut at the last whole
 * line; text by its type, or any file without a NUL byte in them) -- or
 * no body for anything else. */
typedef struct {
  char type[128]; /* the MIME type, "inode/directory", ... */
  char info[512]; /* the lines above the body, '\n'-separated */
  char *body;     /* malloc'd, may be NULL */
  size_t len;
} CTUI_WM_FILES_PREVIEW;

/* fills `view` for `file`, found at path (now: the times' reference). Always
 * gives the info; the body only when it could be read. */
void ctui_wm_files_preview(CTUI_WM_FILES_PREVIEW *view, const char *path,
                           const CTUI_WM_FILE *file, time_t now);
void ctui_wm_files_preview_free(CTUI_WM_FILES_PREVIEW *view);

/* "drwxr-xr-x"-style for mode */
void ctui_wm_files_perms(mode_t mode, char out[11]);

#endif
