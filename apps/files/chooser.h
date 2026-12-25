#ifndef CTUI_WM_FILES_CHOOSER_H
#define CTUI_WM_FILES_CHOOSER_H

#include <stddef.h>

/* ctui-files as a file chooser (--chooser=MODE, the supervisor's portal
 * backend, services/chooser.h): the modes, the portal's filters, and the
 * answer it sends back. */

enum {
  CTUI_WM_FILES_CHOOSE_NONE = 0,   /* not a chooser */
  CTUI_WM_FILES_CHOOSE_OPEN,       /* one file */
  CTUI_WM_FILES_CHOOSE_OPEN_MULTI, /* files (the marked ones) */
  CTUI_WM_FILES_CHOOSE_DIR,        /* a folder */
  CTUI_WM_FILES_CHOOSE_SAVE,       /* a name in a folder */
  CTUI_WM_FILES_CHOOSE_SAVE_FILES, /* a folder to save into */
};

/* "open", "open-multiple", "dir", "save", "save-files" -> a mode; NONE
 * for anything else */
int ctui_wm_files_choose_mode(const char *name);

/* one of the portal's filters: a name and the globs a file may match (its
 * MIME patterns turned into their globs) */
typedef struct {
  char *name;
  char **globs;
  int nglobs;
} CTUI_WM_FILES_FILTER;

/* from "NAME\tglob:*.png\tmime:image/png" (services/chooser.h); globs2:
 * shared-mime-info's globs2 text(s) to look MIME patterns up in, NULL =
 * read the installed ones. 0, or -1 for a spec without a name */
int ctui_wm_files_filter_parse(CTUI_WM_FILES_FILTER *filter, const char *spec,
                               const char *globs2);
/* a file's name matches (any case) */
int ctui_wm_files_filter_match(const CTUI_WM_FILES_FILTER *filter,
                               const char *name);
void ctui_wm_files_filter_free(CTUI_WM_FILES_FILTER *filter);

/* the answer for the supervisor, malloc'd:
 * {"cmd":"chooser","id":ID,"paths":[...]} (none: a cancel) */
char *ctui_wm_files_choose_msg(unsigned id, char *const *paths, int count);

#endif
