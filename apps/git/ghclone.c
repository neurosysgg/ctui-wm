/* ctui-git's GitHub clones in memory: see ghclone.h */
#define _GNU_SOURCE

#include "ghclone.h"

#include <dirent.h>
#include <errno.h>
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BIG_KB (256ll << 10) /* 256 MB */

void ctui_wm_gh_clone_root(char *out, size_t cap) {
  const char *value = getenv("XDG_RUNTIME_DIR");
  if (value && value[0] == '/') {
    snprintf(out, cap, "%s/ctui-git", value);
  }

  else {
    snprintf(out, cap, "/tmp/ctui-git-%u", (unsigned)getuid());
  }
}

/* an owner's or a repo's name: GitHub's letters, digits, - _ . */
static int name_ok(const char *text, size_t len) {
  if (len == 0 || len > 100 || (len == 1 && text[0] == '.') ||
      (len == 2 && text[0] == '.' && text[1] == '.')) {
    return 0;
  }

  for (size_t i = 0; i < len; i++) {
    char ch = text[i];
    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
          (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.')) {
      return 0;
    }
  }

  return 1;
}

int ctui_wm_gh_clone_dir(const char *root, long pid, const char *full_name,
                         char *out, size_t cap) {
  const char *slash = full_name ? strchr(full_name, '/') : NULL;
  if (!slash || !root[0] || !name_ok(full_name, (size_t)(slash - full_name)) ||
      !name_ok(slash + 1, strlen(slash + 1))) {
    return -1;
  }

  int written = snprintf(out, cap, "%s/%ld/%s", root, pid, full_name);
  return written > 0 && (size_t)written < cap ? 0 : -1;
}

static int rm_one(const char *path, const struct stat *file_info, int flag,
                  struct FTW *walk) {
  (void)file_info;
  (void)walk;
  int rc = flag == FTW_DP ? rmdir(path) : unlink(path);

  return rc != 0 && errno != ENOENT ? -1 : 0;
}

int ctui_wm_gh_rmtree(const char *dir) {
  if (access(dir, F_OK) != 0 && errno == ENOENT) {
    return 0;
  }

  return nftw(dir, rm_one, 16, FTW_DEPTH | FTW_PHYS | FTW_MOUNT) == 0 ? 0 : -1;
}

int ctui_wm_gh_clone_sweep(const char *root, int (*alive)(long pid)) {
  DIR *folder = opendir(root);
  if (!folder) {
    return 0;
  }

  int removed = 0;
  struct dirent *entry;

  while ((entry = readdir(folder))) {
    char *end;
    errno = 0;
    long pid = strtol(entry->d_name, &end, 10);

    if (entry->d_name[0] < '0' || entry->d_name[0] > '9' || *end || errno ||
        pid <= 0 || alive(pid)) {
      continue;
    }

    char path[4096];
    if (snprintf(path, sizeof path, "%s/%s", root, entry->d_name) <
            (int)sizeof path &&
        ctui_wm_gh_rmtree(path) == 0) {
      removed++;
    }
  }

  closedir(folder);
  return removed;
}

int ctui_wm_gh_clone_args(const char *url, const char *dir, const char **argv) {
  if (!url || strncmp(url, "https://", 8) != 0 || !dir || !dir[0]) {
    return -1;
  }

  int count = 0;
  argv[count++] = "clone";
  argv[count++] = "--filter=blob:none";
  argv[count++] = "--no-checkout";
  argv[count++] = "--progress";
  argv[count++] = "--";
  argv[count++] = url;
  argv[count++] = dir;
  argv[count] = NULL;

  return 0;
}

int ctui_wm_gh_keep_args(const char *url, const char *from, const char *dest,
                         const char **argv) {
  if (!url || strncmp(url, "https://", 8) != 0 || !from || !from[0] || !dest ||
      !dest[0]) {
    return -1;
  }

  int count = 0;
  argv[count++] = "clone";
  argv[count++] = "--filter=blob:none";
  argv[count++] = "--reference-if-able";
  argv[count++] = from;
  argv[count++] = "--dissociate";
  argv[count++] = "--progress";
  argv[count++] = "--";
  argv[count++] = url;
  argv[count++] = dest;
  argv[count] = NULL;

  return 0;
}

int ctui_wm_gh_clone_big(long long size_kb, unsigned long long free_bytes) {
  return size_kb > BIG_KB ||
         (unsigned long long)(size_kb > 0 ? size_kb : 0) * 1024 >
             free_bytes / 2;
}

/* the line of `text` that ends before end (a \r or \n, or `text`'s end),
 * skipping empty ones: its start and length, 0 = none */
static size_t line_before(const char *text, size_t end, const char **start) {
  while (end > 0 && (text[end - 1] == '\r' || text[end - 1] == '\n')) {
    end--;
  }

  size_t begin = end;
  while (begin > 0 && text[begin - 1] != '\r' && text[begin - 1] != '\n') {
    begin--;
  }

  *start = text + begin;
  return end - begin;
}

static void put_line(const char *text, size_t len, char *out, size_t cap) {
  size_t off = 0;
  for (size_t i = 0; i < len && off + 1 < cap; i++) {
    unsigned char ch = (unsigned char)text[i];
    out[off++] = ch < 0x20 || ch == 0x7f ? ' ' : (char)ch;
  }

  while (off > 0 && out[off - 1] == ' ') {
    off--;
  }

  out[off] = '\0';
}

void ctui_wm_git_last_line(const char *tail, char *out, size_t cap) {
  const char *cur;
  size_t len = line_before(tail, strlen(tail), &cur);

  put_line(cur, len, out, cap);
}

void ctui_wm_git_fail_line(const char *tail, char *out, size_t cap) {
  size_t end = strlen(tail);
  const char *cur;
  size_t len;

  while ((len = line_before(tail, end, &cur)) > 0) {
    if (!strncmp(cur, "fatal: ", 7) || !strncmp(cur, "error: ", 7)) {
      put_line(cur + 7, len - 7, out, cap);
      return;
    }

    end = (size_t)(cur - tail);
  }

  ctui_wm_git_last_line(tail, out, cap);
}
