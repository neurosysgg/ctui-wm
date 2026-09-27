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

static int g_dlg_mode;
static char g_rename_from[NAME_MAX + 1];
static CTUI_IO_WATCH *g_job_watch;
static CTUI_TIMER *g_job_timer;
static int g_job_cut;    /* it pastes a cut: the clipboard empties after */
static int g_job_cut_wl; /* ... and that cut came from the clipboard */
static int g_clip_local;

/* --- operations --- */

/* what an operation works on: the marked entries shown, else the
 * selection. Absolute paths, malloc'd; *n = 0 for none */
char **ctui_wm_files_ui_targets(int *n) {
  if (in_archive()) {
    return ctui_wm_files_ui_arc_targets(n);
  }
  *n = 0;
  int marked = ctui_wm_files_marked(&g_dir);
  CTUI_WM_FILE *sel = ctui_wm_files_ui_selected();
  if (!marked && !sel) {
    return NULL;
  }
  char **out = calloc((size_t)(marked ? marked : 1), sizeof *out);
  for (int i = 0; out && i < g_dir.shown_count; i++) {
    CTUI_WM_FILE *f = ctui_wm_files_at(&g_dir, i);
    if (marked ? !f->marked : f != sel) {
      continue;
    }
    char path[PATH_MAX];
    if (ctui_wm_files_join(&g_dir, f->name, path, sizeof path) == 0) {
      out[(*n)++] = strdup(path);
    }
  }
  return out;
}

void ctui_wm_files_ui_paths_free(char **paths, int n) {
  for (int i = 0; i < n; i++) {
    free(paths[i]);
  }
  free(paths);
}

/* "“a.txt”" or "3 items" */
static void what_of(char **paths, int n, char *out, size_t cap) {
  if (n == 1) {
    const char *s = strrchr(paths[0], '/');
    snprintf(out, cap, "\xe2\x80\x9c%s\xe2\x80\x9d", s ? s + 1 : paths[0]);
  } else {
    snprintf(out, cap, "%d items", n);
  }
}

void ctui_wm_files_ui_marks_clear(void) {
  for (int i = 0; i < g_dir.all_count; i++) {
    g_dir.all[i].marked = 0;
  }
  ctui_wm_files_ui_table_sync();
}

/* the table's marks back into the entries */
void ctui_wm_files_ui_marks_from_table(void) {
  for (int i = 0; g_marks && i < g_dir.shown_count; i++) {
    ctui_wm_files_at(&g_dir, i)->marked = g_marks[i];
  }
}

void ctui_wm_files_ui_mark_all(void) {
  int all = ctui_wm_files_marked(&g_dir) == g_dir.shown_count;
  for (int i = 0; i < g_dir.shown_count; i++) {
    ctui_wm_files_at(&g_dir, i)->marked = !all;
  }
  ctui_wm_files_ui_table_sync();
}

/* copy (or cut) the targets: to the clipboard, served by a child of ours
 * until something else is copied (wlsel.h) */
void ctui_wm_files_ui_clip_set(int op) {
  int n;
  char **paths = ctui_wm_files_ui_targets(&n);
  if (!n) {
    free(paths);
    return;
  }
  ctui_wm_files_clip_free(&g_clip);
  g_clip = (CTUI_WM_FILES_CLIP){.op = op, .paths = paths, .count = n};
  char *gnome = ctui_wm_files_clip_gnome(&g_clip);
  char *uris = ctui_wm_files_clip_uris(&g_clip);
  char *text = ctui_wm_files_clip_text(&g_clip);
  const char *cut = op == CTUI_WM_FILES_CUT ? "1" : "0";
  CTUI_WM_WLSEL_ITEM items[] = {
      {"x-special/gnome-copied-files", gnome, strlen(gnome)},
      {"text/uri-list", uris, strlen(uris)},
      {"application/x-kde-cutselection", cut, 1},
      {"text/plain;charset=utf-8", text, strlen(text)},
      {"text/plain", text, strlen(text)},
      {"UTF8_STRING", text, strlen(text)},
  };
  g_clip_local = ctui_wm_wlsel_serve(items, 6) != 0;
  free(gnome);
  free(uris);
  free(text);
  char what[NAME_MAX + 16];
  what_of(paths, n, what, sizeof what);
  ctui_wm_files_ui_status("%s %s%s", op == CTUI_WM_FILES_CUT ? "cut" : "copied",
                          what,
                          g_clip_local ? " (here only: no clipboard)" : "");
}

/* paste into this directory: the clipboard's files (nautilus', dolphin's,
 * ours), else our own last copy when the clipboard couldn't take it */
void ctui_wm_files_ui_paste(void) {
  CTUI_WM_FILES_CLIP c = {.op = CTUI_WM_FILES_COPY};
  static const char *const want[] = {"x-special/gnome-copied-files",
                                     "text/uri-list"};
  static const char *const kde[] = {"application/x-kde-cutselection"};
  char *data = NULL;
  size_t len;
  int which, from_wl = 0;
  if (ctui_wm_wlsel_get(want, 2, PASTE_MS, &data, &len, &which) == 0) {
    char *cut = NULL;
    if (which == 1 &&
        ctui_wm_wlsel_get(kde, 1, PASTE_MS, &cut, &len, &which) == 0) {
      c.op = cut[0] == '1' ? CTUI_WM_FILES_CUT : CTUI_WM_FILES_COPY;
      which = 1;
    }
    free(cut);
    from_wl = ctui_wm_files_clip_parse(&c, data, which == 0) == 0;
    free(data);
  }
  if (!from_wl) {
    if (!g_clip_local || !g_clip.count) {
      ctui_wm_files_ui_status("nothing to paste");
      return;
    }
    c.op = g_clip.op;
    c.paths = calloc((size_t)g_clip.count, sizeof *c.paths);
    for (int i = 0; i < g_clip.count; i++) {
      c.paths[c.count++] = strdup(g_clip.paths[i]);
    }
  }
  g_job_cut = c.op == CTUI_WM_FILES_CUT;
  g_job_cut_wl = from_wl;
  ctui_wm_files_ui_job_begin(g_job_cut ? CTUI_WM_FILES_JOB_MOVE
                                       : CTUI_WM_FILES_JOB_COPY,
                             c.paths, c.count, g_dir.path);
}

/* opens the dialog; buttons NULL-terminated, focus the one Enter picks */
void ctui_wm_files_ui_dialog_open(int mode, const char *title,
                                  CTUI_ENTRY *entry, int focus, ...) {
  g_dlg.title = title;
  g_dlg.text = g_dlg_text;
  g_dlg.entry = entry;
  g_dlg.progress = -1;
  g_dlg.button_count = 0;
  va_list ap;
  va_start(ap, focus);
  const char *b;
  while ((b = va_arg(ap, const char *)) &&
         g_dlg.button_count < CTUI_DIALOG_MAX_BUTTONS) {
    g_dlg.buttons[g_dlg.button_count++] = b;
  }
  va_end(ap);
  g_dlg.focus = focus;
  g_dlg.open = 1;
  g_dlg_mode = mode;
}

void ctui_wm_files_ui_mkdir_ask(void) {
  ctui_entry_clear(&g_name_entry);
  g_dlg_text[0] = '\0';
  g_name_entry.placeholder = "name";
  ctui_wm_files_ui_dialog_open(DLG_MKDIR, "New folder", &g_name_entry, 0,
                               "Create", "Cancel", DLG_END);
}

void ctui_wm_files_ui_rename_ask(void) {
  CTUI_WM_FILE *f = ctui_wm_files_ui_selected();
  if (!f) {
    return;
  }
  snprintf(g_rename_from, sizeof g_rename_from, "%s", f->name);
  ctui_entry_set(&g_name_entry, f->name);
  /* the cursor before the extension: the part one renames */
  const char *dot = f->is_dir ? NULL : strrchr(f->name, '.');
  if (dot && dot != f->name) {
    g_name_entry.cursor = (size_t)(dot - f->name);
  }
  g_dlg_text[0] = '\0';
  ctui_wm_files_ui_dialog_open(DLG_RENAME, "Rename", &g_name_entry, 0, "Rename",
                               "Cancel", DLG_END);
}

void ctui_wm_files_ui_delete_ask(void) {
  int n;
  char **paths = ctui_wm_files_ui_targets(&n);
  if (n) {
    char what[NAME_MAX + 16];
    what_of(paths, n, what, sizeof what);
    snprintf(g_dlg_text, sizeof g_dlg_text,
             "%s will be gone for good, not in the trash.", what);
    ctui_wm_files_ui_dialog_open(DLG_DELETE, "Delete for good?", NULL, 1,
                                 "Delete", "Cancel", DLG_END);
  }
  ctui_wm_files_ui_paths_free(paths, n);
}

void ctui_wm_files_ui_trash(void) {
  int n;
  char **paths = ctui_wm_files_ui_targets(&n);
  if (n) {
    ctui_wm_files_ui_job_begin(CTUI_WM_FILES_JOB_TRASH, paths, n, NULL);
  } else {
    free(paths);
  }
}

/* the trash: the marked entries (or the selection) back where they came
 * from */
void ctui_wm_files_ui_restore(void) {
  int n;
  char **paths = ctui_wm_files_ui_targets(&n);
  int ok = 0, bad = 0, err = 0;
  char last[PATH_MAX] = "";
  for (int i = 0; i < n; i++) {
    const char *name = strrchr(paths[i], '/') + 1;
    int rc = ctui_wm_files_restore(g_view_trash, name, last, sizeof last);
    if (rc == 0) {
      ok++;
    } else {
      bad++;
      err = -rc;
    }
  }
  ctui_wm_files_ui_paths_free(paths, n);
  ctui_wm_files_ui_marks_clear();
  ctui_wm_files_ui_go(g_dir.path, NULL);
  if (bad) {
    ctui_wm_files_ui_status("restored %d, %d failed: %s", ok, bad,
                            strerror(err));
  } else if (ok == 1) {
    size_t hl = strlen(g_home);
    int home = hl > 1 && !strncmp(last, g_home, hl) && last[hl] == '/';
    ctui_wm_files_ui_status("restored to %s%s", home ? "~" : "",
                            home ? last + hl : last);
  } else if (ok) {
    ctui_wm_files_ui_status("restored %d items", ok);
  }
}

void ctui_wm_files_ui_empty_ask(void) {
  if (!g_dir.all_count) {
    ctui_wm_files_ui_status("the trash is empty");
    return;
  }
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "%d item%s will be gone for good.", g_dir.all_count,
           g_dir.all_count == 1 ? "" : "s");
  ctui_wm_files_ui_dialog_open(DLG_EMPTY, "Empty the trash?", NULL, 1, "Empty",
                               "Cancel", DLG_END);
}

/* --- the job --- */

const char *ctui_wm_files_ui_job_verb(int kind, int done) {
  if (g_job_extract && kind == CTUI_WM_FILES_JOB_COPY) {
    return done ? "extracted" : "Extracting";
  }
  static const char *const verbs[][2] = {{"Copying", "copied"},
                                         {"Moving", "moved"},
                                         {"Moving to the trash", "trashed"},
                                         {"Deleting", "deleted"}};
  return verbs[kind][done];
}

/* the progress box's text, from the job */
static void progress_text(void) {
  char a[16], b[16];
  if (g_job.bytes_total > 0) {
    ctui_wm_files_size(g_job.bytes_done, a, sizeof a);
    ctui_wm_files_size(g_job.bytes_total, b, sizeof b);
  } else {
    snprintf(a, sizeof a, "%d", g_job.items_done);
    snprintf(b, sizeof b, "%d", g_job.items_total);
  }
  snprintf(g_dlg_text, sizeof g_dlg_text, "%s of %s%s%s", a, b,
           g_job.current[0] ? " \xc2\xb7 " : "", g_job.current);
  g_dlg.progress = ctui_wm_files_job_permille(&g_job) / 10;
}

static void progress_show(void) {
  ctui_wm_files_ui_dialog_open(DLG_PROGRESS,
                               ctui_wm_files_ui_job_verb(g_job.kind, 0), NULL,
                               0, "Cancel", DLG_END);
  progress_text();
}

static void conflict_show(void) {
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "\xe2\x80\x9c%s\xe2\x80\x9d is already there%s.",
           g_job.conflict_name,
           g_job.conflict_mixed ? " (a folder against a file)" : "");
  if (g_job.conflict_mixed) {
    ctui_wm_files_ui_dialog_open(DLG_CONFLICT, "Already there", NULL, 2, "Skip",
                                 "Skip all", "Keep both", "Cancel", DLG_END);
  } else {
    ctui_wm_files_ui_dialog_open(DLG_CONFLICT, "Already there", NULL, 0,
                                 "Replace", "Replace all", "Skip", "Skip all",
                                 "Keep both", "Cancel", DLG_END);
  }
}

static void job_end(void) {
  if (g_job_watch) {
    ctui_io_unwatch(g_job_watch);
    g_job_watch = NULL;
  }
  if (g_job_timer) {
    ctui_timer_cancel(g_job_timer);
    g_job_timer = NULL;
  }
  if (g_dlg_mode == DLG_PROGRESS || g_dlg_mode == DLG_CONFLICT) {
    g_dlg.open = 0;
    g_dlg_mode = DLG_NONE;
  }
  char what[NAME_MAX + 16];
  what_of(g_job.srcs, g_job.count, what, sizeof what);
  if (g_job.errors) {
    ctui_wm_files_ui_status("%s %s, %d failed: %s",
                            ctui_wm_files_ui_job_verb(g_job.kind, 1), what,
                            g_job.errors, g_job.error);
  } else if (g_job.cancelled) {
    ctui_wm_files_ui_status("%s: cancelled",
                            ctui_wm_files_ui_job_verb(g_job.kind, 0));
  } else {
    ctui_wm_files_ui_status("%s %s", ctui_wm_files_ui_job_verb(g_job.kind, 1),
                            what);
  }
  /* a cut pasted whole: nothing left to paste */
  if (g_job_cut && !g_job.errors && !g_job.cancelled) {
    if (g_job_cut_wl) {
      ctui_wm_wlsel_clear();
    }
    ctui_wm_files_clip_free(&g_clip);
  }
  int here = g_job.dest[0] && !strcmp(g_job.dest, g_dir.path);
  char first[256];
  snprintf(first, sizeof first, "%s", g_job.first);
  if (g_job.kind == CTUI_WM_FILES_JOB_TRASH ||
      g_job.kind == CTUI_WM_FILES_JOB_DELETE) {
    ctui_wm_files_ui_marks_clear();
  }
  if (g_trash[0]) {
    ctui_wm_files_trash_tidy(g_trash); /* deleted for good, moved out */
  }
  if (g_view_trash[0] && strcmp(g_view_trash, g_trash) != 0) {
    ctui_wm_files_trash_tidy(g_view_trash);
  }
  ctui_wm_files_job_free(&g_job);
  char keep[sizeof g_status];
  snprintf(keep, sizeof keep, "%s", g_status);
  ctui_wm_files_ui_go(g_dir.path, here && first[0] ? first : NULL);
  snprintf(g_status, sizeof g_status, "%s", keep);
  if (g_quit_armed) {
    ctui_app_quit();
  }
}

static int on_job(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  int what = ctui_wm_files_job_read(&g_job);
  if (what == CTUI_WM_FILES_JOB_DONE) {
    job_end();
  } else if (what == CTUI_WM_FILES_JOB_CONFLICT) {
    conflict_show();
  } else if (what == CTUI_WM_FILES_JOB_PROGRESS &&
             g_dlg_mode == DLG_PROGRESS) {
    progress_text();
  }
  return what != CTUI_WM_FILES_JOB_NOTHING;
}

static int on_job_timer(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  ctui_timer_cancel(g_job_timer);
  g_job_timer = NULL;
  if (g_job.from_child >= 0 && !g_dlg.open) {
    progress_show();
    return 1;
  }
  return 0;
}

/* starts a job over paths (taken over); dest for a copy or move */
void ctui_wm_files_ui_job_begin(int kind, char **paths, int n,
                                const char *dest) {
  if (g_job.from_child >= 0) {
    ctui_wm_files_ui_status("one thing at a time: %s is still running",
                            ctui_wm_files_ui_job_verb(g_job.kind, 0));
    ctui_wm_files_ui_paths_free(paths, n);
    return;
  }
  ctui_wm_files_job_free(&g_job);
  g_job_extract = 0;
  g_job.kind = kind;
  g_job.srcs = paths;
  g_job.count = n;
  snprintf(g_job.dest, sizeof g_job.dest, "%s", dest ? dest : "");
  snprintf(g_job.home_trash, sizeof g_job.home_trash, "%s", g_trash);
  if (ctui_wm_files_job_start(&g_job) != 0) {
    ctui_wm_files_ui_status("can't start: %s", strerror(errno));
    ctui_wm_files_job_free(&g_job);
    return;
  }
  g_job_watch = ctui_io_watch(g_job.from_child, CTUI_IO_READ, &g_dlg_w,
                              on_job);
  g_job_timer = ctui_timer_register(JOB_BOX_MS, &g_dlg_w, on_job_timer);
  ctui_wm_files_ui_status("%s...", ctui_wm_files_ui_job_verb(kind, 0));
}

/* the dialog closed: picked button pick, or -1 (Esc) */
void ctui_wm_files_ui_dialog_done(int pick) {
  int mode = g_dlg_mode;
  g_dlg_mode = DLG_NONE;
  const char *label = pick >= 0 ? g_dlg.buttons[pick] : "Cancel";
  switch (mode) {
  case DLG_MKDIR:
    if (pick == 0) {
      int rc = ctui_wm_files_mkdir(g_dir.path, g_name);
      if (rc == 0) {
        ctui_wm_files_ui_go(g_dir.path, g_name);
        ctui_wm_files_ui_status("made \xe2\x80\x9c%s\xe2\x80\x9d", g_name);
      } else {
        ctui_wm_files_ui_status("can't make \xe2\x80\x9c%s\xe2\x80\x9d: %s",
                                g_name, strerror(-rc));
      }
    }
    break;
  case DLG_RENAME:
    if (pick == 0 && strcmp(g_name, g_rename_from) != 0) {
      int rc = ctui_wm_files_rename(g_dir.path, g_rename_from, g_name);
      if (rc == 0) {
        ctui_wm_files_ui_go(g_dir.path, g_name);
        ctui_wm_files_ui_status("renamed to \xe2\x80\x9c%s\xe2\x80\x9d",
                                g_name);
      } else {
        ctui_wm_files_ui_status("can't rename: %s", rc == -EEXIST
                                                        ? "that name is taken"
                                                        : strerror(-rc));
      }
    }
    break;
  case DLG_EMPTY:
    if (pick == 0) {
      char **all = calloc((size_t)g_dir.all_count + 1, sizeof *all);
      int n = 0;
      for (int i = 0; all && i < g_dir.all_count; i++) {
        char p[PATH_MAX];
        if (ctui_wm_files_join(&g_dir, g_dir.all[i].name, p, sizeof p) ==
            0) {
          all[n++] = strdup(p);
        }
      }
      ctui_wm_files_ui_job_begin(CTUI_WM_FILES_JOB_DELETE, all, n, NULL);
    }
    break;
  case DLG_DELETE:
    if (pick == 0) {
      int n;
      char **paths = ctui_wm_files_ui_targets(&n);
      ctui_wm_files_ui_job_begin(CTUI_WM_FILES_JOB_DELETE, paths, n, NULL);
    }
    break;
  case DLG_REPLACE:
    if (pick == 0) {
      char *one[] = {g_replace_path};
      ctui_wm_files_ui_choose_finish(one, 1);
    }
    break;
  case DLG_PROGRESS:
    ctui_wm_files_job_cancel(&g_job);
    ctui_wm_files_ui_status("%s: cancelling...",
                            ctui_wm_files_ui_job_verb(g_job.kind, 0));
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
    ctui_wm_files_job_answer(&g_job, answer);
    if (answer != CTUI_WM_FILES_CANCEL) {
      progress_show();
    }
    break;
  }
  default:
    break;
  }
}
