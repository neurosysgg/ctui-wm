#ifndef CTUI_WM_FILES_ARCVIEW_H
#define CTUI_WM_FILES_ARCVIEW_H

#include "dir.h"

#include "base/plugin.h"

/* ctui-files' archive view: a folder inside an archive shown like any
 * directory, from the archive's listing (plugins/archive, plugin.h). */

/* the folder inner ("" = the top) of archive, listed as e[n], into d: its
 * children, folders only implied by deeper paths too (d->path becomes
 * "archive/inner"; d's view settings kept). 0, or -1 when inner is no
 * folder in it (d then holds nothing) */
int ctui_wm_files_arc_dir(CTUI_WM_FILES_DIR *d, const char *archive,
                          const CTUI_WM_ARCHIVE_ENTRY *e, int n,
                          const char *inner);

/* name looks like an archive (its extension: zip, tar and its
 * compressions, 7z, rar, iso, ...) */
int ctui_wm_files_arc_name(const char *name);

#endif
