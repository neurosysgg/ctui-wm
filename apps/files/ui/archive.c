/* ctui-files: an archive shown as a folder (arcview.h), its members
 * taken out to a temporary folder to open or copy them */
#define _GNU_SOURCE

#include "files_internal.h"

#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ftw.h>
#include <sys/stat.h>
#include <unistd.h>

/* an archive shown as a folder (files_internal.h) */
CTUI_WM_FILES_UI_ARC g_arc;

/* --- archives, shown as folders (arcview.h) --- */

/* the copy job started by X in an archive: says "extracted" */
int g_job_extract;

void ctui_wm_files_ui_arc_leave(void) {
  if (g_arc.ops && g_arc.e) {
    g_arc.ops->list_free(g_arc.e, g_arc.n);
  }
  g_arc.e = NULL;
  g_arc.n = 0;
  g_arc.file[0] = g_arc.inner[0] = '\0';
}

/* the folder inner of the archive shown; 0, or -1 (nothing changes) */
int ctui_wm_files_ui_arc_go(const char *inner, const char *select) {
  CTUI_WM_FILES_DIR next = {.hidden = g_dir.hidden,
                            .sort = g_dir.sort,
                            .desc = g_dir.desc};
  if (ctui_wm_files_arc_dir(&next, g_arc.file, g_arc.e, g_arc.n, inner) != 0) {
    ctui_wm_files_free(&next);
    return -1;
  }
  snprintf(g_arc.inner, sizeof g_arc.inner, "%s", inner);
  ctui_wm_files_ui_show(&next, select, "");
  return 0;
}

/* path (an archive by its name) opened as a folder: 0, or -1 when it
 * can't be read as one (then it opens like any file) */
int ctui_wm_files_ui_arc_open(const char *path) {
  char err[256] = "";
  if (!g_arc.ops) {
    const CTUI_WM_PLUGIN *p = ctui_wm_plugin_load("archive", NULL, err,
                                                  sizeof err);
    g_arc.ops = p ? p->archive : NULL;
    if (!g_arc.ops) {
      ctui_logf(E_WRN, "[CTUI_WM:FILES] - no archive plugin: %s\n", err);
      return -1;
    }
  }
  CTUI_WM_ARCHIVE_ENTRY *e;
  int n;
  if (g_arc.ops->list(path, &e, &n, err, sizeof err) != 0) {
    ctui_logf(E_INF, "[CTUI_WM:FILES] - %s isn't readable as an archive: %s\n",
              path, err);
    return -1;
  }
  ctui_wm_files_ui_arc_leave();
  g_arc.e = e;
  g_arc.n = n;
  snprintf(g_arc.file, sizeof g_arc.file, "%s", path);
  g_dir.filter[0] = '\0';
  if (ctui_wm_files_ui_arc_go("", NULL) != 0) {
    ctui_wm_files_ui_arc_leave();
    return -1;
  }
  ctui_wm_files_ui_status("%d entr%s, read-only: X extracts, y copies out", n,
                          n == 1 ? "y" : "ies");
  return 0;
}

/* up one folder inside the archive, or out of it (it selected) */
void ctui_wm_files_ui_arc_up(void) {
  char inner[PATH_MAX], child[256];
  snprintf(inner, sizeof inner, "%s", g_arc.inner);
  char *slash = strrchr(inner, '/');
  if (!inner[0]) {
    char file[PATH_MAX];
    snprintf(file, sizeof file, "%s", g_arc.file);
    char *s = strrchr(file, '/');
    snprintf(child, sizeof child, "%.255s", s + 1);
    s[s == file ? 1 : 0] = '\0';
    ctui_wm_files_ui_go(file, child);
    return;
  }
  snprintf(child, sizeof child, "%.255s", slash ? slash + 1 : inner);
  if (slash) {
    *slash = '\0';
  } else {
    inner[0] = '\0';
  }
  g_dir.filter[0] = '\0';
  ctui_wm_files_ui_arc_go(inner, child);
}

/* name (in the folder shown) as a path inside the archive */
void ctui_wm_files_ui_arc_member(const char *name, char *out, size_t cap) {
  snprintf(out, cap, "%s%s%s", g_arc.inner, g_arc.inner[0] ? "/" : "", name);
}

static int rm_one(const char *path, const struct stat *st, int flag,
                  struct FTW *ftw);

/* scratch folders left by a ctui-files that's gone (killed before its
 * exit could remove them) */
static void arc_sweep(const char *base) {
  DIR *d = opendir(base);
  struct dirent *e;
  while (d && (e = readdir(d))) {
    int pid;
    char path[PATH_MAX + 300];
    if (sscanf(e->d_name, "extract-%d-", &pid) == 1 && pid > 0 &&
        kill(pid, 0) != 0 && errno == ESRCH) {
      snprintf(path, sizeof path, "%s/%s", base, e->d_name);
      nftw(path, rm_one, 16, FTW_DEPTH | FTW_PHYS);
    }
  }
  if (d) {
    closedir(d);
  }
}

/* members (paths inside) taken out below the scratch folder: their paths
 * there (malloc'd), n kept; NULL with a status when it fails */
char **ctui_wm_files_ui_arc_extract(char **members, int n) {
  char err[256] = "";
  if (!g_arc.tmp[0]) {
    const char *cache = getenv("XDG_CACHE_HOME");
    char base[PATH_MAX + 32];
    if (cache && cache[0] == '/') {
      snprintf(base, sizeof base, "%s/ctui-files", cache);
    } else {
      snprintf(base, sizeof base, "%s/.cache/ctui-files", g_home);
    }
    for (char *p = base + 1; *p; p++) { /* mkdir -p */
      if (*p == '/') {
        *p = '\0';
        mkdir(base, 0700);
        *p = '/';
      }
    }
    mkdir(base, 0700);
    arc_sweep(base);
    snprintf(g_arc.tmp, sizeof g_arc.tmp, "%.*s/extract-%d-XXXXXX",
             (int)(sizeof g_arc.tmp - 32), base, (int)getpid());
    if (!mkdtemp(g_arc.tmp)) {
      ctui_wm_files_ui_status("can't make a folder to extract to: %s",
                              strerror(errno));
      g_arc.tmp[0] = '\0';
      return NULL;
    }
  }
  if (g_arc.ops->extract(g_arc.file, (const char *const *)members, n,
                         g_arc.tmp, err, sizeof err) != 0) {
    ctui_wm_files_ui_status("can't extract: %s", err);
    return NULL;
  }
  char **out = calloc((size_t)n + 1, sizeof *out);
  for (int i = 0; out && i < n; i++) {
    char p[PATH_MAX * 2];
    snprintf(p, sizeof p, "%s/%s", g_arc.tmp, members[i]);
    out[i] = strdup(p);
  }
  return out;
}

/* the marked entries (or the selection) taken out: their paths there */
char **ctui_wm_files_ui_arc_targets(int *n) {
  *n = 0;
  int marked = ctui_wm_files_marked(&g_dir);
  CTUI_WM_FILE *sel = ctui_wm_files_ui_selected();
  if (!marked && !sel) {
    return NULL;
  }
  char **members = calloc((size_t)(marked ? marked : 1), sizeof *members);
  int m = 0;
  for (int i = 0; members && i < g_dir.shown_count; i++) {
    CTUI_WM_FILE *f = ctui_wm_files_at(&g_dir, i);
    if (marked ? !f->marked : f != sel) {
      continue;
    }
    char p[PATH_MAX];
    ctui_wm_files_ui_arc_member(f->name, p, sizeof p);
    members[m++] = strdup(p);
  }
  char **out = m ? ctui_wm_files_ui_arc_extract(members, m) : NULL;
  for (int i = 0; i < m; i++) {
    free(members[i]);
  }
  free(members);
  *n = out ? m : 0;
  return out;
}

/* "X": the marked entries (or the selection) into the archive's folder,
 * by the copy job (its progress, its questions about names taken) */
void ctui_wm_files_ui_arc_extract_here(void) {
  int n;
  char **paths = ctui_wm_files_ui_arc_targets(&n);
  if (!n) {
    free(paths);
    return;
  }
  char dir[PATH_MAX];
  snprintf(dir, sizeof dir, "%s", g_arc.file);
  char *slash = strrchr(dir, '/');
  slash[slash == dir ? 1 : 0] = '\0';
  ctui_wm_files_ui_job_begin(CTUI_WM_FILES_JOB_COPY, paths, n, dir);
  g_job_extract = g_job.from_child >= 0;
}

static int rm_one(const char *path, const struct stat *st, int flag,
                  struct FTW *ftw) {
  (void)st;
  (void)flag;
  (void)ftw;
  remove(path);
  return 0;
}

/* at exit: the scratch folder goes */
void ctui_wm_files_ui_arc_cleanup(void) {
  ctui_wm_files_ui_arc_leave();
  if (g_arc.tmp[0]) {
    nftw(g_arc.tmp, rm_one, 16, FTW_DEPTH | FTW_PHYS);
  }
}
