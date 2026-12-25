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
  size_t off = 0;
  for (const char *cur = path; *cur;) {
    size_t len = strcspn(cur, "/");
    if (len == 2 && cur[0] == '.' && cur[1] == '.') {
      return NULL;
    }

    if (len && !(len == 1 && cur[0] == '.')) {
      if (off + (off ? 1 : 0) + len + 1 > cap) {
        return NULL;
      }

      if (off) {
        out[off++] = '/';
      }

      memcpy(out + off, cur, len);
      off += len;
    }

    cur += len + (cur[len] == '/');
  }

  if (!off) {
    return NULL;
  }

  out[off] = '\0';
  return out;
}

/* a reader for every format and compression libarchive knows */
static struct archive *open_read(const char *path, char *err, size_t cap) {
  struct archive *reader = archive_read_new();
  archive_read_support_filter_all(reader);
  archive_read_support_format_all(reader);

  if (archive_read_open_filename(reader, path, 64 * 1024) != ARCHIVE_OK) {
    snprintf(err, cap, "%s",
             archive_error_string(reader) ? archive_error_string(reader)
                                          : "not an archive");
    archive_read_free(reader);
    return NULL;
  }

  return reader;
}

static const char *entry_path(struct archive_entry *entry) {
  const char *path = archive_entry_pathname_utf8(entry);
  return path ? path : archive_entry_pathname(entry);
}

int ctui_wm_archive_list(const char *archive, CTUI_WM_ARCHIVE_ENTRY **out,
                         int *count, char *err, size_t err_cap) {
  *out = NULL;
  *count = 0;
  struct archive *reader = open_read(archive, err, err_cap);

  if (!reader) {
    return -1;
  }

  int cap = 0;
  int rc = 0;
  struct archive_entry *entry;

  for (;;) {
    int result = archive_read_next_header(reader, &entry);
    if (result == ARCHIVE_EOF) {
      break;
    }

    if (result < ARCHIVE_WARN) {
      snprintf(err, err_cap, "%s", archive_error_string(reader));
      rc = -1;
      break;
    }

    char path[4096];
    const char *raw = entry_path(entry);

    if (raw && ctui_wm_archive_tidy(raw, path, sizeof path)) {
      if (*count == cap) {
        cap = cap ? cap * 2 : 64;
        *out = realloc(*out, (size_t)cap * sizeof **out);
      }

      mode_t type = archive_entry_filetype(entry);
      (*out)[(*count)++] = (CTUI_WM_ARCHIVE_ENTRY){
          .path = strdup(path),
          .size = archive_entry_size(entry),
          .mtime = archive_entry_mtime(entry),
          .mode = archive_entry_perm(entry),
          .is_dir = type == AE_IFDIR,
          .is_link = type == AE_IFLNK,
      };
    }

    archive_read_data_skip(reader);
  }

  archive_read_free(reader);
  if (rc != 0) {
    ctui_wm_archive_list_free(*out, *count);
    *out = NULL;
    *count = 0;
  }

  return rc;
}

void ctui_wm_archive_list_free(CTUI_WM_ARCHIVE_ENTRY *entry, int count) {
  for (int i = 0; i < count; i++) {
    free(entry[i].path);
  }

  free(entry);
}

/* path is one of members, or below one */
static int wanted(const char *path, const char *const *members, int count) {
  for (int i = 0; i < count; i++) {
    size_t len = strlen(members[i]);
    if (!strncmp(path, members[i], len) && (!path[len] || path[len] == '/')) {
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
    int result = archive_read_data_block(in, &buf, &size, &off);
    if (result == ARCHIVE_EOF) {
      return ARCHIVE_OK;
    }

    if (result < ARCHIVE_WARN ||
        archive_write_data_block(out, buf, size, off) < ARCHIVE_WARN) {
      return ARCHIVE_FATAL;
    }
  }
}

int ctui_wm_archive_extract(const char *archive, const char *const *members,
                            int count, const char *dest, char *err,
                            size_t err_cap) {
  struct archive *reader = open_read(archive, err, err_cap);
  if (!reader) {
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

    archive_read_free(reader);
    return -1;
  }

  struct archive *w = archive_write_disk_new();
  archive_write_disk_set_options(
      w, ARCHIVE_EXTRACT_TIME | ARCHIVE_EXTRACT_PERM |
             ARCHIVE_EXTRACT_SECURE_NODOTDOT | ARCHIVE_EXTRACT_SECURE_SYMLINKS |
             ARCHIVE_EXTRACT_SECURE_NOABSOLUTEPATHS);
  archive_write_disk_set_standard_lookup(w);
  int rc = 0;
  int found = 0;
  struct archive_entry *entry;

  for (;;) {
    int result = archive_read_next_header(reader, &entry);
    if (result == ARCHIVE_EOF) {
      break;
    }

    if (result < ARCHIVE_WARN) {
      snprintf(err, err_cap, "%s", archive_error_string(reader));
      rc = -1;
      break;
    }

    char path[4096];
    const char *raw = entry_path(entry);

    if (!raw || !ctui_wm_archive_tidy(raw, path, sizeof path) ||
        !wanted(path, members, count)) {
      archive_read_data_skip(reader);
      continue;
    }

    found = 1;
    archive_entry_set_pathname(entry, path);
    /* a hard link names another entry: tidied the same way */
    const char *hardlink = archive_entry_hardlink(entry);
    char link[4096];

    if (hardlink && ctui_wm_archive_tidy(hardlink, link, sizeof link)) {
      archive_entry_set_hardlink(entry, link);
    }

    if (archive_write_header(w, entry) < ARCHIVE_WARN ||
        (archive_entry_size(entry) > 0 && copy_data(reader, w) != ARCHIVE_OK) ||
        archive_write_finish_entry(w) < ARCHIVE_WARN) {
      snprintf(err, err_cap, "%s: %s", path,
               archive_error_string(w)        ? archive_error_string(w)
               : archive_error_string(reader) ? archive_error_string(reader)
                                              : strerror(errno));
      rc = -1;
      break;
    }
  }

  archive_write_free(w);
  archive_read_free(reader);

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
