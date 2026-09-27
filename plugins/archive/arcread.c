/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "arcread.h"

#include <archive.h>
#include <archive_entry.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

char *ctui_wm_archive_tidy(const char *path, char *out, size_t cap) {
  size_t o = 0;
  for (const char *p = path; *p;) {
    size_t n = strcspn(p, "/");
    if (n == 2 && p[0] == '.' && p[1] == '.') {
      return NULL;
    }
    if (n && !(n == 1 && p[0] == '.')) {
      if (o + (o ? 1 : 0) + n + 1 > cap) {
        return NULL;
      }
      if (o) {
        out[o++] = '/';
      }
      memcpy(out + o, p, n);
      o += n;
    }
    p += n + (p[n] == '/');
  }
  if (!o) {
    return NULL;
  }
  out[o] = '\0';
  return out;
}

/* a reader for every format and compression libarchive knows */
static struct archive *open_read(const char *path, char *err, size_t cap) {
  struct archive *a = archive_read_new();
  archive_read_support_filter_all(a);
  archive_read_support_format_all(a);
  if (archive_read_open_filename(a, path, 64 * 1024) != ARCHIVE_OK) {
    snprintf(err, cap, "%s", archive_error_string(a) ? archive_error_string(a)
                                                     : "not an archive");
    archive_read_free(a);
    return NULL;
  }
  return a;
}

static const char *entry_path(struct archive_entry *e) {
  const char *p = archive_entry_pathname_utf8(e);
  return p ? p : archive_entry_pathname(e);
}

int ctui_wm_archive_list(const char *archive, CTUI_WM_ARCHIVE_ENTRY **out,
                         int *n, char *err, size_t err_cap) {
  *out = NULL;
  *n = 0;
  struct archive *a = open_read(archive, err, err_cap);
  if (!a) {
    return -1;
  }
  int cap = 0, rc = 0;
  struct archive_entry *e;
  for (;;) {
    int r = archive_read_next_header(a, &e);
    if (r == ARCHIVE_EOF) {
      break;
    }
    if (r < ARCHIVE_WARN) {
      snprintf(err, err_cap, "%s", archive_error_string(a));
      rc = -1;
      break;
    }
    char path[4096];
    const char *raw = entry_path(e);
    if (raw && ctui_wm_archive_tidy(raw, path, sizeof path)) {
      if (*n == cap) {
        cap = cap ? cap * 2 : 64;
        *out = realloc(*out, (size_t)cap * sizeof **out);
      }
      mode_t type = archive_entry_filetype(e);
      (*out)[(*n)++] = (CTUI_WM_ARCHIVE_ENTRY){
          .path = strdup(path),
          .size = archive_entry_size(e),
          .mtime = archive_entry_mtime(e),
          .mode = archive_entry_perm(e),
          .is_dir = type == AE_IFDIR,
          .is_link = type == AE_IFLNK,
      };
    }
    archive_read_data_skip(a);
  }
  archive_read_free(a);
  if (rc != 0) {
    ctui_wm_archive_list_free(*out, *n);
    *out = NULL;
    *n = 0;
  }
  return rc;
}

void ctui_wm_archive_list_free(CTUI_WM_ARCHIVE_ENTRY *e, int n) {
  for (int i = 0; i < n; i++) {
    free(e[i].path);
  }
  free(e);
}

/* path is one of members, or below one */
static int wanted(const char *path, const char *const *members, int n) {
  for (int i = 0; i < n; i++) {
    size_t l = strlen(members[i]);
    if (!strncmp(path, members[i], l) && (!path[l] || path[l] == '/')) {
      return 1;
    }
  }
  return 0;
}

static int copy_data(struct archive *in, struct archive *out) {
  const void *buf;
  size_t size;
  la_int64_t off;
  for (;;) {
    int r = archive_read_data_block(in, &buf, &size, &off);
    if (r == ARCHIVE_EOF) {
      return ARCHIVE_OK;
    }
    if (r < ARCHIVE_WARN || archive_write_data_block(out, buf, size, off) <
                                ARCHIVE_WARN) {
      return ARCHIVE_FATAL;
    }
  }
}

int ctui_wm_archive_extract(const char *archive, const char *const *members,
                            int n, const char *dest, char *err,
                            size_t err_cap) {
  struct archive *a = open_read(archive, err, err_cap);
  if (!a) {
    return -1;
  }
  /* written from inside dest, paths relative: libarchive's checks (no
   * "..", no absolute path, no link on the way) then cover it all */
  int back = open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (back < 0 || chdir(dest) != 0) {
    snprintf(err, err_cap, "%s: %s", dest, strerror(errno));
    if (back >= 0) {
      close(back);
    }
    archive_read_free(a);
    return -1;
  }
  struct archive *w = archive_write_disk_new();
  archive_write_disk_set_options(
      w, ARCHIVE_EXTRACT_TIME | ARCHIVE_EXTRACT_PERM |
             ARCHIVE_EXTRACT_SECURE_NODOTDOT |
             ARCHIVE_EXTRACT_SECURE_SYMLINKS |
             ARCHIVE_EXTRACT_SECURE_NOABSOLUTEPATHS);
  archive_write_disk_set_standard_lookup(w);
  int rc = 0, found = 0;
  struct archive_entry *e;
  for (;;) {
    int r = archive_read_next_header(a, &e);
    if (r == ARCHIVE_EOF) {
      break;
    }
    if (r < ARCHIVE_WARN) {
      snprintf(err, err_cap, "%s", archive_error_string(a));
      rc = -1;
      break;
    }
    char path[4096];
    const char *raw = entry_path(e);
    if (!raw || !ctui_wm_archive_tidy(raw, path, sizeof path) ||
        !wanted(path, members, n)) {
      archive_read_data_skip(a);
      continue;
    }
    found = 1;
    archive_entry_set_pathname(e, path);
    /* a hard link names another entry: tidied the same way */
    const char *hl = archive_entry_hardlink(e);
    char link[4096];
    if (hl && ctui_wm_archive_tidy(hl, link, sizeof link)) {
      archive_entry_set_hardlink(e, link);
    }
    if (archive_write_header(w, e) < ARCHIVE_WARN ||
        (archive_entry_size(e) > 0 && copy_data(a, w) != ARCHIVE_OK) ||
        archive_write_finish_entry(w) < ARCHIVE_WARN) {
      snprintf(err, err_cap, "%s: %s", path,
               archive_error_string(w)   ? archive_error_string(w)
               : archive_error_string(a) ? archive_error_string(a)
                                         : strerror(errno));
      rc = -1;
      break;
    }
  }
  archive_write_free(w);
  archive_read_free(a);
  if (fchdir(back) != 0) {
    snprintf(err, err_cap, "can't go back: %s", strerror(errno));
    rc = -1;
  }
  close(back);
  if (rc == 0 && !found) {
    snprintf(err, err_cap, "not in the archive");
    rc = -1;
  }
  return rc;
}
