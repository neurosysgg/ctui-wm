/* ctui-files: operations on the marked files -- the clipboard, new
 * folders, renames, the trash -- the dialog, and the job (ops.h) doing
 * the copying, moving and deleting in a child */
#define _GNU_SOURCE

#include "files_internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JOB_BOX_MS 300 /* a job's progress box, once it's taken this long */
#define PASTE_MS 1000  /* the clipboard's owner has this long to answer */

/* --- operations --- */

/* what an operation works on: the marked entries shown, else the
 * selection. Absolute paths, malloc'd; *count = 0 for none */
char **ctui_wm_files_ui_targets(FILES_UI *ui, int *count) {
  if (in_archive(ui)) {
    return ctui_wm_files_ui_arc_targets(ui, count);
  }

  *count = 0;
  int marked = ctui_wm_files_marked(&ui->dir);
  CTUI_WM_FILE *sel = ctui_wm_files_ui_selected(ui);

  if (!marked && !sel) {
    return NULL;
  }

  char **out = calloc((size_t)(marked ? marked : 1), sizeof *out);
  for (int i = 0; out && i < ui->dir.shown_count; i++) {
    CTUI_WM_FILE *file = ctui_wm_files_at(&ui->dir, i);
    if (marked ? !file->marked : file != sel) {
      continue;
    }

    char path[PATH_MAX];
    if (ctui_wm_files_join(&ui->dir, file->name, path, sizeof path) == 0) {
      out[(*count)++] = strdup(path);
    }
  }

  return out;
}

void ctui_wm_files_ui_paths_free(char **paths, int count) {
  for (int i = 0; i < count; i++) {
    free(paths[i]);
  }

  free(paths);
}

/* "“a.txt”" or "3 items" */
static void what_of(char **paths, int count, char *out, size_t cap) {
  if (count == 1) {
    const char *text = strrchr(paths[0], '/');
    snprintf(out, cap, "\xe2\x80\x9c%s\xe2\x80\x9d",
             text ? text + 1 : paths[0]);
  }

  else {
    snprintf(out, cap, "%d items", count);
  }
}

void ctui_wm_files_ui_marks_clear(FILES_UI *ui) {
  for (int i = 0; i < ui->dir.all_count; i++) {
    ui->dir.all[i].marked = 0;
  }

  ctui_wm_files_ui_table_sync(ui);
}

/* the table's marks back into the entries */
void ctui_wm_files_ui_marks_from_table(FILES_UI *ui) {
  for (int i = 0; ui->marks && i < ui->dir.shown_count; i++) {
    ctui_wm_files_at(&ui->dir, i)->marked = ui->marks[i];
  }
}

void ctui_wm_files_ui_mark_all(FILES_UI *ui) {
  int all = ctui_wm_files_marked(&ui->dir) == ui->dir.shown_count;
  for (int i = 0; i < ui->dir.shown_count; i++) {
    ctui_wm_files_at(&ui->dir, i)->marked = !all;
  }

  ctui_wm_files_ui_table_sync(ui);
}

/* copy (or cut) the targets: to the clipboard, served by a child of ours
 * until something else is copied (wlsel.h) */
void ctui_wm_files_ui_clip_set(FILES_UI *ui, int op) {
  int total;
  char **paths = ctui_wm_files_ui_targets(ui, &total);

  if (!total) {
    free(paths);
    return;
  }

  ctui_wm_files_clip_free(&ui->clip);
  ui->clip = (CTUI_WM_FILES_CLIP){.op = op, .paths = paths, .count = total};
  char *gnome = ctui_wm_files_clip_gnome(&ui->clip);
  char *uris = ctui_wm_files_clip_uris(&ui->clip);
  char *text = ctui_wm_files_clip_text(&ui->clip);
  const char *cut = op == CTUI_WM_FILES_CUT ? "1" : "0";
  CTUI_WM_WLSEL_ITEM items[] = {
      {"x-special/gnome-copied-files", gnome, strlen(gnome)},
      {"text/uri-list", uris, strlen(uris)},
      {"application/x-kde-cutselection", cut, 1},
      {"text/plain;charset=utf-8", text, strlen(text)},
      {"text/plain", text, strlen(text)},
      {"UTF8_STRING", text, strlen(text)},
  };

  ui->clip_local = ctui_wm_wlsel_serve(items, 6) != 0;
  free(gnome);
  free(uris);
  free(text);
  char what[NAME_MAX + 16];

  what_of(paths, total, what, sizeof what);
  ctui_wm_files_ui_status(ui, "%s %s%s",
                          op == CTUI_WM_FILES_CUT ? "cut" : "copied", what,
                          ui->clip_local ? " (here only: no clipboard)" : "");
}

/* paste into this directory: the clipboard's files (nautilus', dolphin's,
 * ours), else our own last copy when the clipboard couldn't take it */
void ctui_wm_files_ui_paste(FILES_UI *ui) {
  if (ui->srch.active) {
    ctui_wm_files_ui_status(ui, "not in search results: o opens a "
                                "result's folder");
    return;
  }

  CTUI_WM_FILES_CLIP files_clip = {.op = CTUI_WM_FILES_COPY};
  static const char *const want[] = {"x-special/gnome-copied-files",
                                     "text/uri-list"};
  static const char *const kde[] = {"application/x-kde-cutselection"};
  char *data = NULL;
  size_t len;
  int which;
  int from_wl = 0;

  if (ctui_wm_wlsel_get(want, 2, PASTE_MS, &data, &len, &which) == 0) {
    char *cut = NULL;
    if (which == 1 &&
        ctui_wm_wlsel_get(kde, 1, PASTE_MS, &cut, &len, &which) == 0) {
      files_clip.op = cut[0] == '1' ? CTUI_WM_FILES_CUT : CTUI_WM_FILES_COPY;
      which = 1;
    }

    free(cut);
    from_wl = ctui_wm_files_clip_parse(&files_clip, data, which == 0) == 0;
    free(data);
  }

  if (!from_wl) {
    if (!ui->clip_local || !ui->clip.count) {
      ctui_wm_files_ui_status(ui, "nothing to paste");
      return;
    }

    files_clip.op = ui->clip.op;
    files_clip.paths = calloc((size_t)ui->clip.count, sizeof *files_clip.paths);

    for (int i = 0; i < ui->clip.count; i++) {
      files_clip.paths[files_clip.count++] = strdup(ui->clip.paths[i]);
    }
  }

  ui->job_cut = files_clip.op == CTUI_WM_FILES_CUT;
  ui->job_cut_wl = from_wl;
  ctui_wm_files_ui_job_begin(
      ui, ui->job_cut ? CTUI_WM_FILES_JOB_MOVE : CTUI_WM_FILES_JOB_COPY,
      files_clip.paths, files_clip.count, ui->dir.path);
}

/* opens the dialog; buttons NULL-terminated, focus the one Enter picks */
void ctui_wm_files_ui_dialog_open(FILES_UI *ui, int mode, const char *title,
                                  CTUI_ENTRY *entry, int focus, ...) {
  ui->dlg.title = title;
  ui->dlg.text = ui->dlg_text;
  ui->dlg.entry = entry;
  ui->dlg.progress = -1;
  ui->dlg.button_count = 0;
  va_list ap;
  va_start(ap, focus);
  const char *buf;

  while ((buf = va_arg(ap, const char *)) &&
         ui->dlg.button_count < CTUI_DIALOG_MAX_BUTTONS) {
    ui->dlg.buttons[ui->dlg.button_count++] = buf;
  }

  va_end(ap);
  ui->dlg.focus = focus;
  ui->dlg.open = 1;
  ui->dlg_mode = mode;
}

void ctui_wm_files_ui_mkdir_ask(FILES_UI *ui) {
  if (ui->srch.active) {
    ctui_wm_files_ui_status(ui, "not in search results: o opens a "
                                "result's folder");
    return;
  }

  ctui_entry_clear(&ui->name_entry);
  ui->dlg_text[0] = '\0';
  ui->name_entry.placeholder = "name";
  ctui_wm_files_ui_dialog_open(ui, DLG_MKDIR, "New folder", &ui->name_entry, 0,
                               "Create", "Cancel", DLG_END);
}

void ctui_wm_files_ui_rename_ask(FILES_UI *ui) {
  if (ui->srch.active) {
    ctui_wm_files_ui_status(ui, "not in search results: o opens a "
                                "result's folder");
    return;
  }

  CTUI_WM_FILE *file = ctui_wm_files_ui_selected(ui);
  if (!file) {
    return;
  }

  snprintf(ui->rename_from, sizeof ui->rename_from, "%s", file->name);
  ctui_entry_set(&ui->name_entry, file->name);
  /* the cursor before the extension: the part one renames */
  const char *dot = file->is_dir ? NULL : strrchr(file->name, '.');

  if (dot && dot != file->name) {
    ui->name_entry.cursor = (size_t)(dot - file->name);
  }

  ui->dlg_text[0] = '\0';
  ctui_wm_files_ui_dialog_open(ui, DLG_RENAME, "Rename", &ui->name_entry, 0,
                               "Rename", "Cancel", DLG_END);
}

void ctui_wm_files_ui_delete_ask(FILES_UI *ui) {
  int count;
  char **paths = ctui_wm_files_ui_targets(ui, &count);

  if (count) {
    char what[NAME_MAX + 16];
    what_of(paths, count, what, sizeof what);
    snprintf(ui->dlg_text, sizeof ui->dlg_text,
             "%s will be gone for good, not in the trash.", what);
    ctui_wm_files_ui_dialog_open(ui, DLG_DELETE, "Delete for good?", NULL, 1,
                                 "Delete", "Cancel", DLG_END);
  }

  ctui_wm_files_ui_paths_free(paths, count);
}

void ctui_wm_files_ui_trash(FILES_UI *ui) {
  int count;
  char **paths = ctui_wm_files_ui_targets(ui, &count);

  if (count) {
    ctui_wm_files_ui_job_begin(ui, CTUI_WM_FILES_JOB_TRASH, paths, count, NULL);
  }

  else {
    free(paths);
  }
}

/* the trash: the marked entries (or the selection) back where they came
 * from */
void ctui_wm_files_ui_restore(FILES_UI *ui) {
  int count;
  char **paths = ctui_wm_files_ui_targets(ui, &count);
  int ok = 0;
  int bad = 0;
  int err = 0;
  char last[PATH_MAX] = "";

  for (int i = 0; i < count; i++) {
    const char *name = strrchr(paths[i], '/') + 1;
    int rc = ctui_wm_files_restore(ui->view_trash, name, last, sizeof last);

    if (rc == 0) {
      ok++;
    }

    else {
      bad++;
      err = -rc;
    }
  }

  ctui_wm_files_ui_paths_free(paths, count);
  ctui_wm_files_ui_marks_clear(ui);
  ctui_wm_files_ui_refresh(ui, NULL);

  if (bad) {
    ctui_wm_files_ui_status(ui, "restored %d, %d failed: %s", ok, bad,
                            strerror(err));
  }

  else if (ok == 1) {
    size_t len = strlen(ui->home);
    int home = len > 1 && !strncmp(last, ui->home, len) && last[len] == '/';

    ctui_wm_files_ui_status(ui, "restored to %s%s", home ? "~" : "",
                            home ? last + len : last);
  }

  else if (ok) {
    ctui_wm_files_ui_status(ui, "restored %d items", ok);
  }
}

void ctui_wm_files_ui_empty_ask(FILES_UI *ui) {
  if (!ui->dir.all_count) {
    ctui_wm_files_ui_status(ui, "the trash is empty");
    return;
  }

  snprintf(ui->dlg_text, sizeof ui->dlg_text,
           "%d item%s will be gone for good.", ui->dir.all_count,
           ui->dir.all_count == 1 ? "" : "s");
  ctui_wm_files_ui_dialog_open(ui, DLG_EMPTY, "Empty the trash?", NULL, 1,
                               "Empty", "Cancel", DLG_END);
}

/* --- the job --- */

const char *ctui_wm_files_ui_job_verb(FILES_UI *ui, int kind, int done) {
  if (ui->job_extract && kind == CTUI_WM_FILES_JOB_COPY) {
    return done ? "extracted" : "Extracting";
  }

  static const char *const verbs[][2] = {{"Copying", "copied"},
                                         {"Moving", "moved"},
                                         {"Moving to the trash", "trashed"},
                                         {"Deleting", "deleted"}};
  return verbs[kind][done];
}

/* the progress box's text, from the job */
static void progress_text(FILES_UI *ui) {
  char done_text[16];
  char total_text[16];

  if (ui->job.bytes_total > 0) {
    ctui_wm_files_size(ui->job.bytes_done, done_text, sizeof done_text);
    ctui_wm_files_size(ui->job.bytes_total, total_text, sizeof total_text);
  }

  else {
    snprintf(done_text, sizeof done_text, "%d", ui->job.items_done);
    snprintf(total_text, sizeof total_text, "%d", ui->job.items_total);
  }

  snprintf(ui->dlg_text, sizeof ui->dlg_text, "%s of %s%s%s", done_text,
           total_text, ui->job.current[0] ? " \xc2\xb7 " : "", ui->job.current);
  ui->dlg.progress = ctui_wm_files_job_permille(&ui->job) / 10;
}

static void progress_show(FILES_UI *ui) {
  ctui_wm_files_ui_dialog_open(ui, DLG_PROGRESS,
                               ctui_wm_files_ui_job_verb(ui, ui->job.kind, 0),
                               NULL, 0, "Cancel", DLG_END);
  progress_text(ui);
}

static void conflict_show(FILES_UI *ui) {
  snprintf(ui->dlg_text, sizeof ui->dlg_text,
           "\xe2\x80\x9c%s\xe2\x80\x9d is already there%s.",
           ui->job.conflict_name,
           ui->job.conflict_mixed ? " (a folder against a file)" : "");
  if (ui->job.conflict_mixed) {
    ctui_wm_files_ui_dialog_open(ui, DLG_CONFLICT, "Already there", NULL, 2,
                                 "Skip", "Skip all", "Keep both", "Cancel",
                                 DLG_END);
  }

  else {
    ctui_wm_files_ui_dialog_open(ui, DLG_CONFLICT, "Already there", NULL, 0,
                                 "Replace", "Replace all", "Skip", "Skip all",
                                 "Keep both", "Cancel", DLG_END);
  }
}

static void job_end(FILES_UI *ui) {
  if (ui->job_watch) {
    ctui_io_unwatch(ui->job_watch);
    ui->job_watch = NULL;
  }

  if (ui->job_timer) {
    ctui_timer_cancel(ui->job_timer);
    ui->job_timer = NULL;
  }

  if (ui->dlg_mode == DLG_PROGRESS || ui->dlg_mode == DLG_CONFLICT) {
    ui->dlg.open = 0;
    ui->dlg_mode = DLG_NONE;
  }

  char what[NAME_MAX + 16];
  what_of(ui->job.srcs, ui->job.count, what, sizeof what);

  if (ui->job.errors) {
    ctui_wm_files_ui_status(ui, "%s %s, %d failed: %s",
                            ctui_wm_files_ui_job_verb(ui, ui->job.kind, 1),
                            what, ui->job.errors, ui->job.error);
  }

  else if (ui->job.cancelled) {
    ctui_wm_files_ui_status(ui, "%s: cancelled",
                            ctui_wm_files_ui_job_verb(ui, ui->job.kind, 0));
  }

  else {
    ctui_wm_files_ui_status(
        ui, "%s %s", ctui_wm_files_ui_job_verb(ui, ui->job.kind, 1), what);
  }

  /* a cut pasted whole: nothing left to paste */
  if (ui->job_cut && !ui->job.errors && !ui->job.cancelled) {
    if (ui->job_cut_wl) {
      ctui_wm_wlsel_clear();
    }

    ctui_wm_files_clip_free(&ui->clip);
  }

  int here = ui->job.dest[0] && !strcmp(ui->job.dest, ui->dir.path);
  char first[256];

  snprintf(first, sizeof first, "%s", ui->job.first);
  if (ui->job.kind == CTUI_WM_FILES_JOB_TRASH ||
      ui->job.kind == CTUI_WM_FILES_JOB_DELETE) {
    ctui_wm_files_ui_marks_clear(ui);
  }

  if (ui->trash[0]) {
    ctui_wm_files_trash_tidy(ui->trash); /* deleted for good, moved out */
  }

  if (ui->view_trash[0] && strcmp(ui->view_trash, ui->trash) != 0) {
    ctui_wm_files_trash_tidy(ui->view_trash);
  }

  ctui_wm_files_job_free(&ui->job);
  char keep[sizeof ui->status];

  snprintf(keep, sizeof keep, "%s", ui->status);
  ctui_wm_files_ui_refresh(ui, here && first[0] ? first : NULL);
  snprintf(ui->status, sizeof ui->status, "%s", keep);

  if (ui->quit_armed) {
    ctui_app_quit();
  }
}

static int on_job(CTUI_WIDGET *self, CTUI_EVENT *event) {
  FILES_UI *ui = FILES_UI_OF(self, dlg_w);
  (void)event;
  int what = ctui_wm_files_job_read(&ui->job);

  if (what == CTUI_WM_FILES_JOB_DONE) {
    job_end(ui);
  }

  else if (what == CTUI_WM_FILES_JOB_CONFLICT) {
    conflict_show(ui);
  }

  else if (what == CTUI_WM_FILES_JOB_PROGRESS && ui->dlg_mode == DLG_PROGRESS) {
    progress_text(ui);
  }

  return what != CTUI_WM_FILES_JOB_NOTHING;
}

static int on_job_timer(CTUI_WIDGET *self, CTUI_EVENT *event) {
  FILES_UI *ui = FILES_UI_OF(self, dlg_w);
  (void)event;
  ctui_timer_cancel(ui->job_timer);
  ui->job_timer = NULL;

  if (ui->job.from_child >= 0 && !ui->dlg.open) {
    progress_show(ui);
    return 1;
  }

  return 0;
}

/* starts a job over paths (taken over); dest for a copy or move */
void ctui_wm_files_ui_job_begin(FILES_UI *ui, int kind, char **paths, int total,
                                const char *dest) {
  if (ui->job.from_child >= 0) {
    ctui_wm_files_ui_status(ui, "one thing at a time: %s is still running",
                            ctui_wm_files_ui_job_verb(ui, ui->job.kind, 0));
    ctui_wm_files_ui_paths_free(paths, total);
    return;
  }

  ctui_wm_files_job_free(&ui->job);
  ui->job_extract = 0;
  ui->job.kind = kind;
  ui->job.srcs = paths;
  ui->job.count = total;
  snprintf(ui->job.dest, sizeof ui->job.dest, "%s", dest ? dest : "");
  snprintf(ui->job.home_trash, sizeof ui->job.home_trash, "%s", ui->trash);

  if (ctui_wm_files_job_start(&ui->job) != 0) {
    ctui_wm_files_ui_status(ui, "can't start: %s", strerror(errno));
    ctui_wm_files_job_free(&ui->job);
    return;
  }

  ui->job_watch =
      ctui_io_watch(ui->job.from_child, CTUI_IO_READ, &ui->dlg_w, on_job);
  ui->job_timer = ctui_timer_register(JOB_BOX_MS, &ui->dlg_w, on_job_timer);
  ctui_wm_files_ui_status(ui, "%s...", ctui_wm_files_ui_job_verb(ui, kind, 0));
}

/* the dialog closed: picked button pick, or -1 (Esc) */
void ctui_wm_files_ui_dialog_done(FILES_UI *ui, int pick) {
  int mode = ui->dlg_mode;
  ui->dlg_mode = DLG_NONE;
  const char *label = pick >= 0 ? ui->dlg.buttons[pick] : "Cancel";

  switch (mode) {
  case DLG_MKDIR:
    if (pick == 0) {
      int rc = ctui_wm_files_mkdir(ui->dir.path, ui->name);
      if (rc == 0) {
        ctui_wm_files_ui_go(ui, ui->dir.path, ui->name);
        ctui_wm_files_ui_status(ui, "made \xe2\x80\x9c%s\xe2\x80\x9d",
                                ui->name);
      }

      else {
        ctui_wm_files_ui_status(ui, "can't make \xe2\x80\x9c%s\xe2\x80\x9d: %s",
                                ui->name, strerror(-rc));
      }
    }

    break;
  case DLG_RENAME:
    if (pick == 0 && strcmp(ui->name, ui->rename_from) != 0) {
      int rc = ctui_wm_files_rename(ui->dir.path, ui->rename_from, ui->name);
      if (rc == 0) {
        ctui_wm_files_ui_go(ui, ui->dir.path, ui->name);
        ctui_wm_files_ui_status(ui, "renamed to \xe2\x80\x9c%s\xe2\x80\x9d",
                                ui->name);
      }

      else {
        ctui_wm_files_ui_status(ui, "can't rename: %s",
                                rc == -EEXIST ? "that name is taken"
                                              : strerror(-rc));
      }
    }

    break;
  case DLG_EMPTY:
    if (pick == 0) {
      char **all = calloc((size_t)ui->dir.all_count + 1, sizeof *all);
      int count = 0;

      for (int i = 0; all && i < ui->dir.all_count; i++) {
        char text[PATH_MAX];
        if (ctui_wm_files_join(&ui->dir, ui->dir.all[i].name, text,
                               sizeof text) == 0) {
          all[count++] = strdup(text);
        }
      }

      ctui_wm_files_ui_job_begin(ui, CTUI_WM_FILES_JOB_DELETE, all, count,
                                 NULL);
    }

    break;
  case DLG_DELETE:
    if (pick == 0) {
      int total;
      char **paths = ctui_wm_files_ui_targets(ui, &total);

      ctui_wm_files_ui_job_begin(ui, CTUI_WM_FILES_JOB_DELETE, paths, total,
                                 NULL);
    }

    break;
  case DLG_SAVE_SEARCH:
    if (pick == 0) {
      ctui_wm_files_ui_save_done(ui);
    }

    break;
  case DLG_FORGET:
    if (pick == 0) {
      ctui_wm_files_ui_forget_done(ui);
    }

    ui->forget = -1;
    break;
  case DLG_REPLACE:
    if (pick == 0) {
      char *one[] = {ui->replace_path};
      ctui_wm_files_ui_choose_finish(ui, one, 1);
    }

    break;
  case DLG_PROGRESS:
    ctui_wm_files_job_cancel(&ui->job);
    ctui_wm_files_ui_status(ui, "%s: cancelling...",
                            ctui_wm_files_ui_job_verb(ui, ui->job.kind, 0));
    break;
  case DLG_CONFLICT: {
    static const struct {
      const char *label;
      int answer;
    } answers[] = {{"Replace", CTUI_WM_FILES_REPLACE},
                   {"Replace all", CTUI_WM_FILES_REPLACE_ALL},
                   {"Skip", CTUI_WM_FILES_SKIP},
                   {"Skip all", CTUI_WM_FILES_SKIP_ALL},
                   {"Keep both", CTUI_WM_FILES_KEEP}};
    int answer = CTUI_WM_FILES_CANCEL;

    for (size_t i = 0; i < sizeof answers / sizeof *answers; i++) {
      if (!strcmp(label, answers[i].label)) {
        answer = answers[i].answer;
      }
    }

    ctui_wm_files_job_answer(&ui->job, answer);
    if (answer != CTUI_WM_FILES_CANCEL) {
      progress_show(ui);
    }

    break;
  }

  default:
    break;
  }
}
