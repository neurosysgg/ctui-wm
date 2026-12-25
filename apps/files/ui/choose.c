/* ctui-files as a file chooser (--chooser=MODE, chooser.h): the
 * filters, a save's name, answering the supervisor's request */
#define _GNU_SOURCE

#include "files_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* --- chooser mode --- */

int ctui_wm_files_ui_choosing_dir(FILES_UI *ui) {
  return ui->choose == CTUI_WM_FILES_CHOOSE_DIR ||
         ui->choose == CTUI_WM_FILES_CHOOSE_SAVE_FILES;
}

/* the view's file filter: a folder chooser shows folders only */
int ctui_wm_files_ui_keep_file(const CTUI_WM_FILE *file, void *ctx) {
  FILES_UI *ui = ctx;
  if (ctui_wm_files_ui_choosing_dir(ui)) {
    return 0;
  }

  return ui->cur_filter < 0 ||
         ctui_wm_files_filter_match(&ui->filters[ui->cur_filter], file->name);
}

const char *ctui_wm_files_ui_accept_label(FILES_UI *ui) {
  if (ui->choose_accept && ui->choose_accept[0]) {
    return ui->choose_accept;
  }

  return ui->choose == CTUI_WM_FILES_CHOOSE_SAVE         ? "Save"
         : ui->choose == CTUI_WM_FILES_CHOOSE_SAVE_FILES ? "Save here"
         : ui->choose == CTUI_WM_FILES_CHOOSE_DIR        ? "Select"
                                                         : "Open";
}

/* the answer: to the supervisor, or kept for stdout; then quit */
void ctui_wm_files_ui_choose_finish(FILES_UI *ui, char **paths, int count) {
  char *msg = ctui_wm_files_choose_msg(ui->choose_id, paths, count);
  if (!ui->choose_id || !ctui_wm_hubconn_connected(&ui->choose_conn) ||
      ctui_wm_hubconn_send(&ui->choose_conn, msg) != 0) {
    for (int i = 0; i < count; i++) {
      ui->picked =
          realloc(ui->picked, sizeof *ui->picked * (size_t)(ui->npicked + 1));
      ui->picked[ui->npicked++] = strdup(paths[i]);
    }
  }

  free(msg);
  ctui_app_quit();
}

/* quitting: a chooser that quits has chosen nothing */
void ctui_wm_files_ui_quit_app(FILES_UI *ui) {
  if (ui->choose) {
    ctui_wm_files_ui_choose_finish(ui, NULL, 0);
    return;
  }

  ctui_app_quit();
}

void ctui_wm_files_ui_choose_filter_next(FILES_UI *ui) {
  if (!ui->nfilters) {
    return;
  }

  ui->cur_filter = ui->cur_filter + 1 >= ui->nfilters ? -1 : ui->cur_filter + 1;
  ctui_wm_files_ui_review(ui);
  ctui_wm_files_ui_status(
      ui, "showing %s",
      ui->cur_filter < 0 ? "all files" : ui->filters[ui->cur_filter].name);
}

/* the accept button, ctrl+s, F10, or Enter on a file */
void ctui_wm_files_ui_choose_accept(FILES_UI *ui) {
  char path[PATH_MAX];
  CTUI_WM_FILE *sel = ctui_wm_files_ui_selected(ui);

  /* search results aren't a folder: a folder chooser takes the selected
   * one, a save goes to the selected result's folder first */
  if (ui->srch.active && ui->choose != CTUI_WM_FILES_CHOOSE_OPEN &&
      ui->choose != CTUI_WM_FILES_CHOOSE_OPEN_MULTI) {
    if (ctui_wm_files_ui_choosing_dir(ui) && sel && sel->is_dir &&
        ctui_wm_files_join(&ui->dir, sel->name, path, sizeof path) == 0) {
      char *one[] = {path};
      ctui_wm_files_ui_choose_finish(ui, one, 1);
    }

    else if (!sel) {
      ctui_wm_files_ui_status(ui, "nothing found to pick");
    }

    else if (ctui_wm_files_ui_choosing_dir(ui)) {
      ctui_wm_files_ui_status(ui, "pick a folder");
    }

    else if (sel->is_dir) {
      ctui_wm_files_ui_open_selected(ui); /* a folder: saving into it */
    }

    else {
      ctui_wm_files_ui_search_reveal(ui);
      ctui_wm_files_ui_status(ui, "its folder: enter saves here");
    }

    return;
  }

  switch (ui->choose) {
  case CTUI_WM_FILES_CHOOSE_DIR:
  case CTUI_WM_FILES_CHOOSE_SAVE_FILES: {
    char *one[] = {ui->dir.path};
    ctui_wm_files_ui_choose_finish(ui, one, 1);
    return;
  }

  case CTUI_WM_FILES_CHOOSE_SAVE: {
    if (!ui->save_name[0]) {
      ui->focus = FOCUS_NAME;
      ctui_wm_files_ui_status(ui, "type a name");
      return;
    }

    if (ctui_wm_files_name_check(ui->save_name) != 0 ||
        ctui_wm_files_join(&ui->dir, ui->save_name, path, sizeof path) != 0) {
      ctui_wm_files_ui_status(
          ui, "\xe2\x80\x9c%s\xe2\x80\x9d can't be a file's name",
          ui->save_name);
      return;
    }

    struct stat file_info;
    if (stat(path, &file_info) == 0 && S_ISDIR(file_info.st_mode)) {
      ctui_wm_files_ui_go(ui, path, NULL);
      ctui_entry_clear(&ui->save_entry);
      return;
    }

    if (lstat(path, &file_info) == 0) {
      snprintf(ui->replace_path, sizeof ui->replace_path, "%s", path);
      snprintf(ui->dlg_text, sizeof ui->dlg_text,
               "\xe2\x80\x9c%s\xe2\x80\x9d is already there. Replace it?",
               ui->save_name);
      ctui_wm_files_ui_dialog_open(ui, DLG_REPLACE, "Replace?", NULL, 1,
                                   "Replace", "Cancel", DLG_END);

      return;
    }

    char *one[] = {path};
    ctui_wm_files_ui_choose_finish(ui, one, 1);
    return;
  }

  default:
    break;
  }

  /* open: the marked files (several allowed), else the selection */
  int count;
  char **paths = ctui_wm_files_ui_targets(ui, &count);
  int files = 0;

  for (int i = 0; i < count; i++) {
    struct stat file_info;
    if (stat(paths[i], &file_info) == 0 && !S_ISDIR(file_info.st_mode)) {
      paths[files++] = paths[i];
    }

    else {
      free(paths[i]);
    }
  }

  if (!files && sel && sel->is_dir) {
    ctui_wm_files_ui_open_selected(ui); /* a folder: into it */
  }

  else if (!files) {
    ctui_wm_files_ui_status(ui, "pick a file");
  }

  else if (files > 1 && ui->choose != CTUI_WM_FILES_CHOOSE_OPEN_MULTI) {
    ctui_wm_files_ui_status(ui, "one file only");
  }

  else {
    ctui_wm_files_ui_choose_finish(ui, paths, files);
  }

  ctui_wm_files_ui_paths_free(paths, files);
}

int ctui_wm_files_ui_on_choose_message(CTUI_WM_HUBCONN *conn,
                                       const CTUI_JSON *msg) {
  (void)conn;
  if (msg && ctui_json_get(msg, "close")) {
    ctui_app_quit(); /* the app gave up: no answer wanted */
  }

  return 0;
}
