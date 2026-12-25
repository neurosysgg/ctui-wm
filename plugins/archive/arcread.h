#ifndef CTUI_WM_ARCREAD_H
#define CTUI_WM_ARCREAD_H

#include "base/plugin.h"

/* Archives through libarchive (zip, tar and its compressions, 7z, iso,
 * cpio, rar, ...): what's inside, and taking some of it out. The
 * `archive` slot's functions (plugin.h); kept apart from the vtable so the
 * tests link this directly. Touches nothing of the host's. */

int ctui_wm_archive_list(const char *archive, CTUI_WM_ARCHIVE_ENTRY **out,
                         int *count, char *err, size_t err_cap);
void ctui_wm_archive_list_free(CTUI_WM_ARCHIVE_ENTRY *entry, int count);
int ctui_wm_archive_extract(const char *archive, const char *const *members,
                            int count, const char *dest, char *err,
                            size_t err_cap);

/* an entry's path as list() gives it: "./a//b/" -> "a/b"; NULL when
 * nothing is left or it climbs out (".." anywhere). Returns out. */
char *ctui_wm_archive_tidy(const char *path, char *out, size_t cap);

#endif
