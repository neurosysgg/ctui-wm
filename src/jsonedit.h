#ifndef CTUI_WM_JSONEDIT_H
#define CTUI_WM_JSONEDIT_H

#include "json.h"

#include <stddef.h>

/* Edits of a hand-written config (JSON with comments, json.h) in place:
 * an edit touches only the bytes of the member it's about, so comments,
 * layout and every other byte stay as the user wrote them. A path is the
 * object keys from the top, NULL-terminated; an array is a value like any
 * other (a changed one is written again whole, comments between its items
 * lost). Every result is parsed again and compared with the tree the edit
 * should have made; one that doesn't match is refused, not returned. */

/* text with path's value set to v: replaced where it is, else added as
 * the last member of its object (with the objects on the way that are
 * missing), indented like its siblings. A new string, or NULL with a
 * message in err (a path through a non-object, text that doesn't parse) */
char *ctui_wm_jsonedit_set(const char *text, const char *const *path,
                           const CTUI_WM_JSON *v, char *err, size_t err_cap);

/* text without path's member (its line too, when it had one of its own;
 * comments above it stay): a new string (a copy when there's no such
 * member), or NULL with err */
char *ctui_wm_jsonedit_remove(const char *text, const char *const *path,
                              char *err, size_t err_cap);

/* v as a config writes it, its lines after the first indented by indent:
 * a short array or object on one line ({ "a": 1 }), a longer one a member
 * per line; strings keep their UTF-8, numbers the fewest digits that read
 * back the same */
void ctui_wm_jsonedit_write(CTUI_WM_BUF *b, const CTUI_WM_JSON *v,
                            const char *indent);

/* path's contents: a new string, or NULL with err */
char *ctui_wm_jsonedit_load(const char *path, char *err, size_t err_cap);

/* text over the file at path (a symlink's target): parsed first (text
 * that doesn't parse isn't written), the old contents kept in
 * PATH.bak, the new one written to a temp file and renamed in, the old
 * file's mode kept. 0, or -1 with err */
int ctui_wm_jsonedit_save(const char *path, const char *text, char *err,
                          size_t err_cap);

#endif
