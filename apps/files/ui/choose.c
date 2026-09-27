/* ctui-files as a file chooser (--chooser=MODE, chooser.h): the
 * filters, a save's name, answering the supervisor's request */
#define _GNU_SOURCE

#include "files_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* --- chooser mode --- */

int ctui_wm_files_ui_choosing_dir(void) {
  return g_choose == CTUI_WM_FILES_CHOOSE_DIR ||
         g_choose == CTUI_WM_FILES_CHOOSE_SAVE_FILES;
}

/* the view's file filter: a folder chooser shows folders only */
int ctui_wm_files_ui_keep_file(const CTUI_WM_FILE *f, void *ctx) {
  (void)ctx;
  if (ctui_wm_files_ui_choosing_dir()) {
    return 0;
  }
  return g_cur_filter < 0 ||
         ctui_wm_files_filter_match(&g_filters[g_cur_filter], f->name);
}

const char *ctui_wm_files_ui_accept_label(void) {
  if (g_choose_accept && g_choose_accept[0]) {
    return g_choose_accept;
  }
  return g_choose == CTUI_WM_FILES_CHOOSE_SAVE         ? "Save"
         : g_choose == CTUI_WM_FILES_CHOOSE_SAVE_FILES ? "Save here"
         : g_choose == CTUI_WM_FILES_CHOOSE_DIR        ? "Select"
                                                       : "Open";
}

/* the answer: to the supervisor, or kept for stdout; then quit */
void ctui_wm_files_ui_choose_finish(char **paths, int n) {
  char *msg = ctui_wm_files_choose_msg(g_choose_id, paths, n);
  if (!g_choose_id || !ctui_wm_hubconn_connected(&g_choose_conn) ||
      ctui_wm_hubconn_send(&g_choose_conn, msg) != 0) {
    for (int i = 0; i < n; i++) {
      g_picked = realloc(g_picked, sizeof *g_picked * (size_t)(g_npicked + 1));
      g_picked[g_npicked++] = strdup(paths[i]);
    }
  }
  free(msg);
  ctui_app_quit();
}

/* quitting: a chooser that quits has chosen nothing */
void ctui_wm_files_ui_quit_app(void) {
  if (g_choose) {
    ctui_wm_files_ui_choose_finish(NULL, 0);
    return;
  }
  ctui_app_quit();
}

void ctui_wm_files_ui_choose_filter_next(void) {
  if (!g_nfilters) {
    return;
  }
  g_cur_filter = g_cur_filter + 1 >= g_nfilters ? -1 : g_cur_filter + 1;
  ctui_wm_files_ui_review();
  ctui_wm_files_ui_status("showing %s", g_cur_filter < 0
                                            ? "all files"
                                            : g_filters[g_cur_filter].name);
}

/* the accept button, ctrl+s, F10, or Enter on a file */
void ctui_wm_files_ui_choose_accept(void) {
  char path[PATH_MAX];
  CTUI_WM_FILE *sel = ctui_wm_files_ui_selected();
  switch (g_choose) {
  case CTUI_WM_FILES_CHOOSE_DIR:
  case CTUI_WM_FILES_CHOOSE_SAVE_FILES: {
    char *one[] = {g_dir.path};
    ctui_wm_files_ui_choose_finish(one, 1);
    return;
  }
  case CTUI_WM_FILES_CHOOSE_SAVE: {
    if (!g_save_name[0]) {
      g_focus = FOCUS_NAME;
      ctui_wm_files_ui_status("type a name");
      return;
    }
    if (ctui_wm_files_name_check(g_save_name) != 0 ||
        ctui_wm_files_join(&g_dir, g_save_name, path, sizeof path) != 0) {
      ctui_wm_files_ui_status(
          "\xe2\x80\x9c%s\xe2\x80\x9d can't be a file's name", g_save_name);
      return;
    }
    struct stat st;
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
      ctui_wm_files_ui_go(path, NULL);
      ctui_entry_clear(&g_save_entry);
      return;
    }
    if (lstat(path, &st) == 0) {
      snprintf(g_replace_path, sizeof g_replace_path, "%s", path);
      snprintf(g_dlg_text, sizeof g_dlg_text,
               "\xe2\x80\x9c%s\xe2\x80\x9d is already there. Replace it?",
               g_save_name);
      ctui_wm_files_ui_dialog_open(DLG_REPLACE, "Replace?", NULL, 1, "Replace",
                                   "Cancel", DLG_END);
      return;
    }
    char *one[] = {path};
    ctui_wm_files_ui_choose_finish(one, 1);
    return;
  }
  default:
    break;
  }
  /* open: the marked files (several allowed), else the selection */
  int n;
  char **paths = ctui_wm_files_ui_targets(&n);
  int files = 0;
  for (int i = 0; i < n; i++) {
    struct stat st;
    if (stat(paths[i], &st) == 0 && !S_ISDIR(st.st_mode)) {
      paths[files++] = paths[i];
    } else {
      free(paths[i]);
    }
  }
  if (!files && sel && sel->is_dir) {
    ctui_wm_files_ui_open_selected(); /* a folder: into it */
  } else if (!files) {
    ctui_wm_files_ui_status("pick a file");
  } else if (files > 1 && g_choose != CTUI_WM_FILES_CHOOSE_OPEN_MULTI) {
    ctui_wm_files_ui_status("one file only");
  } else {
    ctui_wm_files_ui_choose_finish(paths, files);
  }
  ctui_wm_files_ui_paths_free(paths, files);
}

int ctui_wm_files_ui_on_choose_message(CTUI_WM_HUBCONN *conn,
                                       const CTUI_WM_JSON *msg) {
  (void)conn;
  if (msg && ctui_wm_json_get(msg, "close")) {
    ctui_app_quit(); /* the app gave up: no answer wanted */
  }
  return 0;
}
