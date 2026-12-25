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
  size_t len = strlen(name);

  for (int i = 0; ext[i]; i++) {
    size_t text_len = strlen(ext[i]);
    if (len > text_len) {
      size_t slot = 0;
      while (slot < text_len &&
             tolower((unsigned char)name[len - text_len + slot]) ==
                 ext[i][slot]) {
        slot++;
      }

      if (slot == text_len) {
        return 1;
      }
    }
  }

  return 0;
}

/* the entry of `dir` called name (len bytes of it), or -1 */
static int child(const CTUI_WM_FILES_DIR *dir, const char *name, size_t len) {
  for (int i = 0; i < dir->all_count; i++) {
    if (strlen(dir->all[i].name) == len &&
        !strncmp(dir->all[i].name, name, len)) {
      return i;
    }
  }

  return -1;
}

int ctui_wm_files_arc_dir(CTUI_WM_FILES_DIR *dir, const char *archive,
                          const CTUI_WM_ARCHIVE_ENTRY *entry, int count,
                          const char *inner) {
  free(dir->all);
  free(dir->shown);
  dir->all = NULL;
  dir->shown = NULL;
  dir->all_count = dir->shown_count = 0;
  dir->error = 0;
  snprintf(dir->path, sizeof dir->path, "%s%s%s", archive, *inner ? "/" : "",
           inner);
  size_t text_len = strlen(inner);
  int is_folder = !*inner;
  int cap = 0;

  for (int i = 0; i < count; i++) {
    const char *cur = entry[i].path;
    if (*inner) {
      if (strncmp(cur, inner, text_len) != 0 ||
          (cur[text_len] && cur[text_len] != '/')) {
        continue;
      }

      if (!cur[text_len]) {
        /* inner itself */
        is_folder = is_folder || entry[i].is_dir;
        continue;
      }

      is_folder = 1; /* something below it */
      cur += text_len + 1;
    }

    size_t len = strcspn(cur, "/");
    int deeper = cur[len] == '/';
    int at = child(dir, cur, len);

    if (at < 0) {
      if (dir->all_count == cap) {
        cap = cap ? cap * 2 : 32;
        dir->all = realloc(dir->all, (size_t)cap * sizeof *dir->all);
      }

      at = dir->all_count++;
      dir->all[at] =
          (CTUI_WM_FILE){.name = strndup(cur, len), .mode = S_IFDIR | 0755};
    }

    CTUI_WM_FILE *file = &dir->all[at];
    if (deeper) {
      /* an implied folder: as new as what's in it */
      file->is_dir = 1;
      file->mtime = (time_t)entry[i].mtime > file->mtime
                        ? (time_t)entry[i].mtime
                        : file->mtime;
      continue;
    }

    file->is_dir = file->is_dir || entry[i].is_dir;
    file->is_link = entry[i].is_link;
    file->size = entry[i].is_dir ? 0 : entry[i].size;
    file->mtime = (time_t)entry[i].mtime;
    file->mode = (entry[i].is_dir    ? S_IFDIR
                  : entry[i].is_link ? S_IFLNK
                                     : S_IFREG) |
                 (entry[i].mode & 07777);
    file->exec = !entry[i].is_dir && (entry[i].mode & 0111);
  }

  if (!is_folder) {
    for (int i = 0; i < dir->all_count; i++) {
      free(dir->all[i].name);
    }

    free(dir->all);
    dir->all = NULL;
    dir->all_count = 0;
    dir->error = ENOENT;

    return -1;
  }

  dir->shown =
      calloc((size_t)(dir->all_count ? dir->all_count : 1), sizeof *dir->shown);
  ctui_wm_files_view(dir);
  return 0;
}
