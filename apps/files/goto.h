#ifndef CTUI_WM_FILES_GOTO_H
#define CTUI_WM_FILES_GOTO_H

#include <stddef.h>

/* ctui-files' "Go to" box (`:`): a folder typed, zsh completing it as
 * `cd` would (launcher/zcomp.h through the launcher's candidates). The
 * text in the box is plain (no shell quoting); these turn it into zsh's
 * line and back, and into the folder to go to. */

/* the line zsh completes for typed: "cd " + typed quoted for the shell,
 * made absolute from cwd unless it starts with '/' or '~' (zsh completes
 * in a folder of its own) */
void ctui_wm_files_goto_line(const char *typed, const char *cwd, char *out,
                             size_t cap);

/* a completed line (a candidate's insert: "cd " + quoted) back into box
 * text: unquoted, without the "cd " */
void ctui_wm_files_goto_text(const char *insert, char *out, size_t cap);

/* typed as an absolute, tidy path: "~" and "~/" from home, relative from
 * cwd. 0, or -1 if it's empty or doesn't fit */
int ctui_wm_files_goto_resolve(const char *typed, const char *cwd,
                               const char *home, char *out, size_t cap);

#endif
