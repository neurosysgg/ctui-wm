/* ctui-files: an archive shown as a folder (arcview.h), its members
 * taken out to a temporary folder to open or copy them */
#define _GNU_SOURCE

#include "files_internal.h"

#include <dirent.h>
#include <errno.h>
#include <ftw.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* an archive shown as a folder (files_internal.h) */

/* --- archives, shown as folders (arcview.h) --- */

/* the copy job started by X in an archive: says "extracted" */

void ctui_wm_files_ui_arc_leave(FILES_UI *ui) {
  if (ui->arc.ops && ui->arc.e) {
    ui->arc.ops->list_free(ui->arc.e, ui->arc.n);
  }

  ui->arc.e = NULL;
  ui->arc.n = 0;
  ui->arc.file[0] = ui->arc.inner[0] = '\0';
}

/* the folder inner of the archive shown; 0, or -1 (nothing changes) */
int ctui_wm_files_ui_arc_go(FILES_UI *ui, const char *inner,
                            const char *select) {
  CTUI_WM_FILES_DIR next = {
      .hidden = ui->dir.hidden, .sort = ui->dir.sort, .desc = ui->dir.desc};
  if (ctui_wm_files_arc_dir(&next, ui->arc.file, ui->arc.e, ui->arc.n, inner) !=
      0) {
    ctui_wm_files_free(&next);
    return -1;
  }

  snprintf(ui->arc.inner, sizeof ui->arc.inner, "%s", inner);
  ctui_wm_files_ui_show(ui, &next, select, "");
  return 0;
}

/* path (an archive by its name) opened as a folder: 0, or -1 when it
 * can't be read as one (then it opens like any file) */
int ctui_wm_files_ui_arc_open(FILES_UI *ui, const char *path) {
  char err[256] = "";
  if (!ui->arc.ops) {
    const CTUI_WM_PLUGIN *plugin =
        ctui_wm_plugin_load("archive", NULL, err, sizeof err);
    ui->arc.ops = plugin ? plugin->archive : NULL;

    if (!ui->arc.ops) {
      ctui_logf(E_WRN, "[CTUI_WM:FILES] - no archive plugin: %s\n", err);
      return -1;
    }
  }

  CTUI_WM_ARCHIVE_ENTRY *entry;
  int count;

  if (ui->arc.ops->list(path, &entry, &count, err, sizeof err) != 0) {
    ctui_logf(E_INF, "[CTUI_WM:FILES] - %s isn't readable as an archive: %s\n",
              path, err);
    return -1;
  }

  ctui_wm_files_ui_arc_leave(ui);
  ui->arc.e = entry;
  ui->arc.n = count;
  snprintf(ui->arc.file, sizeof ui->arc.file, "%s", path);
  ui->dir.filter[0] = '\0';

  if (ctui_wm_files_ui_arc_go(ui, "", NULL) != 0) {
    ctui_wm_files_ui_arc_leave(ui);
    return -1;
  }

  ctui_wm_files_ui_status(ui, "%d entr%s, read-only: X extracts, y copies out",
                          count, count == 1 ? "y" : "ies");
  return 0;
}

/* up one folder inside the archive, or out of it (it selected) */
void ctui_wm_files_ui_arc_up(FILES_UI *ui) {
  char inner[PATH_MAX];
  char child[256];
  snprintf(inner, sizeof inner, "%s", ui->arc.inner);
  char *slash = strrchr(inner, '/');

  if (!inner[0]) {
    char file[PATH_MAX];
    snprintf(file, sizeof file, "%s", ui->arc.file);
    char *text = strrchr(file, '/');

    snprintf(child, sizeof child, "%.255s", text + 1);
    text[text == file ? 1 : 0] = '\0';
    ctui_wm_files_ui_go(ui, file, child);

    return;
  }

  snprintf(child, sizeof child, "%.255s", slash ? slash + 1 : inner);
  if (slash) {
    *slash = '\0';
  }

  else {
    inner[0] = '\0';
  }

  ui->dir.filter[0] = '\0';
  ctui_wm_files_ui_arc_go(ui, inner, child);
}

/* name (in the folder shown) as a path inside the archive */
void ctui_wm_files_ui_arc_member(FILES_UI *ui, const char *name, char *out,
                                 size_t cap) {
  snprintf(out, cap, "%s%s%s", ui->arc.inner, ui->arc.inner[0] ? "/" : "",
           name);
}

static int rm_one(const char *path, const struct stat *file_info, int flag,
                  struct FTW *ftw);

/* scratch folders left by a ctui-files that's gone (killed before its
 * exit could remove them) */
static void arc_sweep(const char *base) {
  DIR *folder = opendir(base);
  struct dirent *entry;

  while (folder && (entry = readdir(folder))) {
    int pid;
    char path[PATH_MAX + 300];

    if (sscanf(entry->d_name, "extract-%d-", &pid) == 1 && pid > 0 &&
        kill(pid, 0) != 0 && errno == ESRCH) {
      snprintf(path, sizeof path, "%s/%s", base, entry->d_name);
      nftw(path, rm_one, 16, FTW_DEPTH | FTW_PHYS);
    }
  }

  if (folder) {
    closedir(folder);
  }
}

/* members (paths inside) taken out below the scratch folder: their paths
 * there (malloc'd), `count` kept; NULL with a status when it fails */
char **ctui_wm_files_ui_arc_extract(FILES_UI *ui, char **members, int count) {
  char err[256] = "";
  if (!ui->arc.tmp[0]) {
    const char *cache = getenv("XDG_CACHE_HOME");
    char base[PATH_MAX + 32];

    if (cache && cache[0] == '/') {
      snprintf(base, sizeof base, "%s/ctui-files", cache);
    }

    else {
      snprintf(base, sizeof base, "%s/.cache/ctui-files", ui->home);
    }

    for (char *cur = base + 1; *cur; cur++) {
      /* mkdir -p */
      if (*cur == '/') {
        *cur = '\0';
        mkdir(base, 0700);
        *cur = '/';
      }
    }

    mkdir(base, 0700);
    arc_sweep(base);
    snprintf(ui->arc.tmp, sizeof ui->arc.tmp, "%.*s/extract-%d-XXXXXX",
             (int)(sizeof ui->arc.tmp - 32), base, (int)getpid());

    if (!mkdtemp(ui->arc.tmp)) {
      ctui_wm_files_ui_status(ui, "can't make a folder to extract to: %s",
                              strerror(errno));
      ui->arc.tmp[0] = '\0';
      return NULL;
    }
  }

  if (ui->arc.ops->extract(ui->arc.file, (const char *const *)members, count,
                           ui->arc.tmp, err, sizeof err) != 0) {
    ctui_wm_files_ui_status(ui, "can't extract: %s", err);
    return NULL;
  }

  char **out = calloc((size_t)count + 1, sizeof *out);
  for (int i = 0; out && i < count; i++) {
    char path[PATH_MAX * 2];
    snprintf(path, sizeof path, "%s/%s", ui->arc.tmp, members[i]);
    out[i] = strdup(path);
  }

  return out;
}

/* the marked entries (or the selection) taken out: their paths there */
char **ctui_wm_files_ui_arc_targets(FILES_UI *ui, int *count) {
  *count = 0;
  int marked = ctui_wm_files_marked(&ui->dir);
  CTUI_WM_FILE *sel = ctui_wm_files_ui_selected(ui);

  if (!marked && !sel) {
    return NULL;
  }

  char **members = calloc((size_t)(marked ? marked : 1), sizeof *members);
  int mark_at = 0;

  for (int i = 0; members && i < ui->dir.shown_count; i++) {
    CTUI_WM_FILE *file = ctui_wm_files_at(&ui->dir, i);
    if (marked ? !file->marked : file != sel) {
      continue;
    }

    char path[PATH_MAX];
    ctui_wm_files_ui_arc_member(ui, file->name, path, sizeof path);
    members[mark_at++] = strdup(path);
  }

  char **out =
      mark_at ? ctui_wm_files_ui_arc_extract(ui, members, mark_at) : NULL;
  for (int i = 0; i < mark_at; i++) {
    free(members[i]);
  }

  free(members);
  *count = out ? mark_at : 0;
  return out;
}

/* "X": the marked entries (or the selection) into the archive's folder,
 * by the copy job (its progress, its questions about names taken) */
void ctui_wm_files_ui_arc_extract_here(FILES_UI *ui) {
  int count;
  char **paths = ctui_wm_files_ui_arc_targets(ui, &count);

  if (!count) {
    free(paths);
    return;
  }

  char dir[PATH_MAX];
  snprintf(dir, sizeof dir, "%s", ui->arc.file);
  char *slash = strrchr(dir, '/');

  slash[slash == dir ? 1 : 0] = '\0';
  ctui_wm_files_ui_job_begin(ui, CTUI_WM_FILES_JOB_COPY, paths, count, dir);
  ui->job_extract = ui->job.from_child >= 0;
}

static int rm_one(const char *path, const struct stat *file_info, int flag,
                  struct FTW *ftw) {
  (void)file_info;
  (void)flag;
  (void)ftw;
  remove(path);

  return 0;
}

/* at exit: the scratch folder goes */
void ctui_wm_files_ui_arc_cleanup(FILES_UI *ui) {
  ctui_wm_files_ui_arc_leave(ui);
  if (ui->arc.tmp[0]) {
    nftw(ui->arc.tmp, rm_one, 16, FTW_DEPTH | FTW_PHYS);
  }
}
