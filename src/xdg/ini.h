#ifndef CTUI_WM_INI_H
#define CTUI_WM_INI_H

#include <stddef.h>

/* INI-style files as the XDG specs write them (mimeapps.list, desktop
 * entries, GTK's settings.ini), edited in place: one key's line changed,
 * added at its section's end or removed, every other line (comments,
 * other keys, other sections, their order) left as it was. */

/* key's value in [section] into out: 1, or 0 if it isn't there */
int ctui_wm_ini_get(const char *text, const char *section, const char *key,
                    char *out, size_t cap);

/* text with key in [section] = value (NULL: its line removed); a missing
 * section added at the end. A new string (NULL out of memory) */
char *ctui_wm_ini_set(const char *text, const char *section, const char *key,
                      const char *value);

/* path's contents (a missing file: ""): a new string, or NULL */
char *ctui_wm_ini_load(const char *path);

/* text written to path through a temp file renamed in (the directory
 * made): 0, or -1 */
int ctui_wm_ini_save(const char *path, const char *text);

#endif
