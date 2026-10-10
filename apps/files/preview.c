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

void ctui_wm_files_preview_free(CTUI_WM_FILES_PREVIEW *p) {
  free(p->body);
  p->body = NULL;
  p->len = 0;
}

static int by_name(const void *a, const void *b) {
  const char *x = *(char *const *)a, *y = *(char *const *)b;
  int c = ctui_wm_files_natcmp(x, y);
  return c ? c : strcmp(x, y); /* a1 / a01, README / readme */
}

/* a directory's names (no dotfiles; directories with a '/'), sorted; the
 * count of them into *count */
static void list_dir(CTUI_WM_FILES_PREVIEW *p, const char *path, int *count) {
  *count = 0;
  DIR *d = opendir(path);
  if (!d) {
    return;
  }
  char *names[CTUI_WM_FILES_PREVIEW_NAMES] = {0};
  int n = 0;
  struct dirent *de;
  while ((de = readdir(d))) {
    if (de->d_name[0] == '.') {
      continue;
    }
    (*count)++;
    if (n == CTUI_WM_FILES_PREVIEW_NAMES) {
      continue;
    }
    int dir = de->d_type == DT_DIR;
    if (de->d_type == DT_UNKNOWN || de->d_type == DT_LNK) {
      struct stat st;
      int fd = dirfd(d);
      dir = fd >= 0 && fstatat(fd, de->d_name, &st, 0) == 0 &&
            S_ISDIR(st.st_mode);
    }
    if (asprintf(&names[n], "%s%s", de->d_name, dir ? "/" : "") >= 0) {
      n++;
    }
  }
  closedir(d);
  qsort(names, (size_t)n, sizeof *names, by_name);
  CTUI_BUF b = {0};
  for (int i = 0; i < n; i++) {
    ctui_buf_add(&b, names[i], strlen(names[i]));
    ctui_buf_add(&b, "\n", 1);
    free(names[i]);
  }
  if (*count > n) {
    ctui_buf_printf(&b, "\xe2\x80\xa6 and %d more\n", *count - n);
  }
  p->body = b.s;
  p->len = b.len;
}

/* a text file's head, cut at its last whole line (and never inside a
 * UTF-8 sequence) */
static void read_head(CTUI_WM_FILES_PREVIEW *p, const char *path) {
  int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
  if (fd < 0) {
    return;
  }
  char *buf = malloc(CTUI_WM_FILES_PREVIEW_MAX + 1);
  ssize_t n = buf ? read(fd, buf, CTUI_WM_FILES_PREVIEW_MAX) : -1;
  close(fd);
  if (n <= 0) {
    free(buf);
    return;
  }
  size_t len = (size_t)n;
  if (len == CTUI_WM_FILES_PREVIEW_MAX) {
    char *nl = memrchr(buf, '\n', len);
    if (nl) {
      len = (size_t)(nl - buf) + 1;
    }
    while (len > 0 && ((unsigned char)buf[len - 1] & 0xc0) == 0x80) {
      len--;
    }
  }
  buf[len] = '\0';
  p->body = buf;
  p->len = len;
}

void ctui_wm_files_preview(CTUI_WM_FILES_PREVIEW *p, const char *path,
                           const CTUI_WM_FILE *f, time_t now) {
  *p = (CTUI_WM_FILES_PREVIEW){0};
  char when[64], perms[11], size[32];
  ctui_wm_files_time(f->mtime, now, when, sizeof when);
  ctui_wm_files_perms(f->mode, perms);
  if (f->broken) {
    snprintf(p->type, sizeof p->type, "inode/symlink");
    char to[PATH_MAX] = "";
    ssize_t n = readlink(path, to, sizeof to - 1);
    to[n > 0 ? n : 0] = '\0';
    snprintf(p->info, sizeof p->info, "a link to nothing\n-> %.400s", to);
    return;
  }
  if (f->is_dir) {
    snprintf(p->type, sizeof p->type, "inode/directory");
    int count;
    list_dir(p, path, &count);
    snprintf(p->info, sizeof p->info, "folder, %d item%s\n%s  %s", count,
             count == 1 ? "" : "s", perms, when);
    return;
  }
  if (ctui_wm_mime_type(path, p->type, sizeof p->type) != 0) {
    snprintf(p->type, sizeof p->type, "application/octet-stream");
  }
  ctui_wm_files_size(f->size, size, sizeof size);
  snprintf(p->info, sizeof p->info, "%s, %s\n%s  %s", p->type, size, perms,
           when);
  /* text by its type, or by its content: JSON, scripts, configs have
   * types of their own but no NUL in them */
  if (S_ISREG(f->mode) && f->size > 0) {
    read_head(p, path);
    if (p->body && strncmp(p->type, "text/", 5) != 0 &&
        memchr(p->body, '\0', p->len)) {
      ctui_wm_files_preview_free(p);
    }
  }
}
