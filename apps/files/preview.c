#define _GNU_SOURCE

#include "preview.h"

#include "xdg/mime.h"
#include "json/buf.h"

#include "ctui.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void ctui_wm_files_perms(mode_t mode, char out[11]) {
  out[0] = S_ISDIR(mode)    ? 'd'
           : S_ISLNK(mode)  ? 'l'
           : S_ISCHR(mode)  ? 'c'
           : S_ISBLK(mode)  ? 'b'
           : S_ISFIFO(mode) ? 'p'
           : S_ISSOCK(mode) ? 's'
                            : '-';
  static const char rwx[] = "rwxrwxrwx";

  for (int i = 0; i < 9; i++) {
    out[1 + i] = mode & (0400 >> i) ? rwx[i] : '-';
  }

  out[10] = '\0';
}

void ctui_wm_files_preview_free(CTUI_WM_FILES_PREVIEW *view) {
  free(view->body);
  view->body = NULL;
  view->len = 0;
}

static int by_name(const void *a, const void *b) {
  const char *x = *(char *const *)a;
  const char *y = *(char *const *)b;
  int order = ctui_wm_files_natcmp(x, y);

  return order ? order : strcmp(x, y); /* a1 / a01, README / readme */
}

/* a directory's names (no dotfiles; directories with a '/'), sorted; the
 * count of them into *count */
static void list_dir(CTUI_WM_FILES_PREVIEW *view, const char *path,
                     int *count) {
  *count = 0;
  DIR *folder = opendir(path);

  if (!folder) {
    return;
  }

  char *names[CTUI_WM_FILES_PREVIEW_NAMES] = {0};
  int total = 0;
  struct dirent *entry;

  while ((entry = readdir(folder))) {
    if (entry->d_name[0] == '.') {
      continue;
    }

    (*count)++;
    if (total == CTUI_WM_FILES_PREVIEW_NAMES) {
      continue;
    }

    int dir = entry->d_type == DT_DIR;
    if (entry->d_type == DT_UNKNOWN || entry->d_type == DT_LNK) {
      struct stat file_info;
      int fd = dirfd(folder);

      dir = fd >= 0 && fstatat(fd, entry->d_name, &file_info, 0) == 0 &&
            S_ISDIR(file_info.st_mode);
    }

    if (asprintf(&names[total], "%s%s", entry->d_name, dir ? "/" : "") >= 0) {
      total++;
    }
  }

  closedir(folder);
  qsort(names, (size_t)total, sizeof *names, by_name);
  CTUI_BUF buf = {0};

  for (int i = 0; i < total; i++) {
    ctui_buf_add(&buf, names[i], strlen(names[i]));
    ctui_buf_add(&buf, "\n", 1);
    free(names[i]);
  }

  if (*count > total) {
    ctui_buf_printf(&buf, "\xe2\x80\xa6 and %d more\n", *count - total);
  }

  view->body = buf.s;
  view->len = buf.len;
}

/* a text file's head, cut at its last whole line (and never inside a
 * UTF-8 sequence) */
static void read_head(CTUI_WM_FILES_PREVIEW *view, const char *path) {
  int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
  if (fd < 0) {
    return;
  }

  char *buf = malloc(CTUI_WM_FILES_PREVIEW_MAX + 1);
  ssize_t got = buf ? read(fd, buf, CTUI_WM_FILES_PREVIEW_MAX) : -1;

  close(fd);
  if (got <= 0) {
    free(buf);
    return;
  }

  size_t len = (size_t)got;
  if (len == CTUI_WM_FILES_PREVIEW_MAX) {
    char *newline = memrchr(buf, '\n', len);
    if (newline) {
      len = (size_t)(newline - buf) + 1;
    }

    while (len > 0 && ((unsigned char)buf[len - 1] & 0xc0) == 0x80) {
      len--;
    }
  }

  buf[len] = '\0';
  view->body = buf;
  view->len = len;
}

void ctui_wm_files_preview(CTUI_WM_FILES_PREVIEW *view, const char *path,
                           const CTUI_WM_FILE *file, time_t now) {
  *view = (CTUI_WM_FILES_PREVIEW){0};
  char when[64];
  char perms[11];
  char size[32];

  ctui_wm_files_time(file->mtime, now, when, sizeof when);
  ctui_wm_files_perms(file->mode, perms);

  if (file->broken) {
    snprintf(view->type, sizeof view->type, "inode/symlink");
    char to[PATH_MAX] = "";
    ssize_t got = readlink(path, to, sizeof to - 1);

    to[got > 0 ? got : 0] = '\0';
    snprintf(view->info, sizeof view->info, "a link to nothing\n-> %.400s", to);
    return;
  }

  if (file->is_dir) {
    snprintf(view->type, sizeof view->type, "inode/directory");
    int count;
    list_dir(view, path, &count);
    snprintf(view->info, sizeof view->info, "folder, %d item%s\n%s  %s", count,
             count == 1 ? "" : "s", perms, when);

    return;
  }

  if (ctui_wm_mime_type(path, view->type, sizeof view->type) != 0) {
    snprintf(view->type, sizeof view->type, "application/octet-stream");
  }

  ctui_wm_files_size(file->size, size, sizeof size);
  snprintf(view->info, sizeof view->info, "%s, %s\n%s  %s", view->type, size,
           perms, when);

  /* text by its type, or by its content: JSON, scripts, configs have
   * types of their own but no NUL in them */
  if (S_ISREG(file->mode) && file->size > 0) {
    read_head(view, path);
    if (view->body && strncmp(view->type, "text/", 5) != 0 &&
        memchr(view->body, '\0', view->len)) {
      ctui_wm_files_preview_free(view);
    }
  }
}
