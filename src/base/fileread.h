#ifndef CTUI_WM_FILEREAD_H
#define CTUI_WM_FILEREAD_H

#include <stddef.h>

/* path's contents, malloc'd and NUL-terminated ("" for an empty file),
 * their length in *len (NULL: not wanted); NULL with errno set if it
 * can't be opened or read. Reads to the end: pipes and /proc files too.
 * Every file read whole in ctui-wm goes through here; a file of its own
 * so the plugins that link single sources (moz.so's ini.c, river.so's
 * memory.c) don't need config.c. */
char *ctui_wm_file_read(const char *path, size_t *len);

#endif
