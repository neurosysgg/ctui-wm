/* strndup(), S_IFDIR and friends */
#define _DEFAULT_SOURCE

#include "arcview.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

int ctui_wm_files_arc_name(const char *name) {
  static const char *const ext[] = {
      ".zip",     ".jar",    ".tar",      ".tar.gz", ".tgz",     ".tar.bz2",
      ".tbz2",    ".tbz",    ".tar.xz",   ".txz",    ".tar.zst", ".tzst",
      ".tar.lz4", ".tar.lz", ".tar.lzma", ".7z",     ".rar",     ".iso",
      ".cpio",    ".xpi",    ".cbz",      ".cbr",    NULL};
  size_t n = strlen(name);
  for (int i = 0; ext[i]; i++) {
    size_t l = strlen(ext[i]);
    if (n > l) {
      size_t k = 0;
      while (k < l && tolower((unsigned char)name[n - l + k]) == ext[i][k]) {
        k++;
      }
      if (k == l) {
        return 1;
      }
    }
  }
  return 0;
}

/* the entry of d called name (len bytes of it), or -1 */
static int child(const CTUI_WM_FILES_DIR *d, const char *name, size_t len) {
  for (int i = 0; i < d->all_count; i++) {
    if (strlen(d->all[i].name) == len && !strncmp(d->all[i].name, name, len)) {
      return i;
    }
  }
  return -1;
}

int ctui_wm_files_arc_dir(CTUI_WM_FILES_DIR *d, const char *archive,
                          const CTUI_WM_ARCHIVE_ENTRY *e, int n,
                          const char *inner) {
  free(d->all);
  free(d->shown);
  d->all = NULL;
  d->shown = NULL;
  d->all_count = d->shown_count = 0;
  d->error = 0;
  snprintf(d->path, sizeof d->path, "%s%s%s", archive, *inner ? "/" : "",
           inner);
  size_t il = strlen(inner);
  int is_folder = !*inner;
  int cap = 0;
  for (int i = 0; i < n; i++) {
    const char *p = e[i].path;
    if (*inner) {
      if (strncmp(p, inner, il) != 0 || (p[il] && p[il] != '/')) {
        continue;
      }
      if (!p[il]) { /* inner itself */
        is_folder = is_folder || e[i].is_dir;
        continue;
      }
      is_folder = 1; /* something below it */
      p += il + 1;
    }
    size_t len = strcspn(p, "/");
    int deeper = p[len] == '/';
    int at = child(d, p, len);
    if (at < 0) {
      if (d->all_count == cap) {
        cap = cap ? cap * 2 : 32;
        d->all = realloc(d->all, (size_t)cap * sizeof *d->all);
      }
      at = d->all_count++;
      d->all[at] =
          (CTUI_WM_FILE){.name = strndup(p, len), .mode = S_IFDIR | 0755};
    }
    CTUI_WM_FILE *f = &d->all[at];
    if (deeper) { /* an implied folder: as new as what's in it */
      f->is_dir = 1;
      f->mtime = (time_t)e[i].mtime > f->mtime ? (time_t)e[i].mtime : f->mtime;
      continue;
    }
    f->is_dir = f->is_dir || e[i].is_dir;
    f->is_link = e[i].is_link;
    f->size = e[i].is_dir ? 0 : e[i].size;
    f->mtime = (time_t)e[i].mtime;
    f->mode = (e[i].is_dir    ? S_IFDIR
               : e[i].is_link ? S_IFLNK
                              : S_IFREG) |
              (e[i].mode & 07777);
    f->exec = !e[i].is_dir && (e[i].mode & 0111);
  }
  if (!is_folder) {
    for (int i = 0; i < d->all_count; i++) {
      free(d->all[i].name);
    }
    free(d->all);
    d->all = NULL;
    d->all_count = 0;
    d->error = ENOENT;
    return -1;
  }
  d->shown =
      calloc((size_t)(d->all_count ? d->all_count : 1), sizeof *d->shown);
  ctui_wm_files_view(d);
  return 0;
}
