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
  const char *rt = getenv("XDG_RUNTIME_DIR");
  if (rt && rt[0] == '/') {
    snprintf(out, cap, "%s/ctui-git", rt);
  } else {
    snprintf(out, cap, "/tmp/ctui-git-%u", (unsigned)getuid());
  }
}

/* an owner's or a repo's name: GitHub's letters, digits, - _ . */
static int name_ok(const char *s, size_t n) {
  if (n == 0 || n > 100 || (n == 1 && s[0] == '.') ||
      (n == 2 && s[0] == '.' && s[1] == '.')) {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')) {
      return 0;
    }
  }
  return 1;
}

int ctui_wm_gh_clone_dir(const char *root, long pid, const char *full_name,
                         char *out, size_t cap) {
  const char *slash = full_name ? strchr(full_name, '/') : NULL;
  if (!slash || !root[0] ||
      !name_ok(full_name, (size_t)(slash - full_name)) ||
      !name_ok(slash + 1, strlen(slash + 1))) {
    return -1;
  }
  int n = snprintf(out, cap, "%s/%ld/%s", root, pid, full_name);
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

static int rm_one(const char *path, const struct stat *st, int flag,
                  struct FTW *f) {
  (void)st;
  (void)f;
  int r = flag == FTW_DP ? rmdir(path) : unlink(path);
  return r != 0 && errno != ENOENT ? -1 : 0;
}

int ctui_wm_gh_rmtree(const char *dir) {
  if (access(dir, F_OK) != 0 && errno == ENOENT) {
    return 0;
  }
  return nftw(dir, rm_one, 16, FTW_DEPTH | FTW_PHYS | FTW_MOUNT) == 0 ? 0 : -1;
}

int ctui_wm_gh_clone_sweep(const char *root, int (*alive)(long pid)) {
  DIR *d = opendir(root);
  if (!d) {
    return 0;
  }
  int removed = 0;
  struct dirent *e;
  while ((e = readdir(d))) {
    char *end;
    errno = 0;
    long pid = strtol(e->d_name, &end, 10);
    if (e->d_name[0] < '0' || e->d_name[0] > '9' || *end || errno ||
        pid <= 0 || alive(pid)) {
      continue;
    }
    char p[4096];
    if (snprintf(p, sizeof p, "%s/%s", root, e->d_name) < (int)sizeof p &&
        ctui_wm_gh_rmtree(p) == 0) {
      removed++;
    }
  }
  closedir(d);
  return removed;
}

int ctui_wm_gh_clone_args(const char *url, const char *dir,
                          const char **argv) {
  if (!url || strncmp(url, "https://", 8) != 0 || !dir || !dir[0]) {
    return -1;
  }
  int n = 0;
  argv[n++] = "clone";
  argv[n++] = "--filter=blob:none";
  argv[n++] = "--no-checkout";
  argv[n++] = "--progress";
  argv[n++] = "--";
  argv[n++] = url;
  argv[n++] = dir;
  argv[n] = NULL;
  return 0;
}

int ctui_wm_gh_keep_args(const char *url, const char *from, const char *dest,
                         const char **argv) {
  if (!url || strncmp(url, "https://", 8) != 0 || !from || !from[0] ||
      !dest || !dest[0]) {
    return -1;
  }
  int n = 0;
  argv[n++] = "clone";
  argv[n++] = "--filter=blob:none";
  argv[n++] = "--reference-if-able";
  argv[n++] = from;
  argv[n++] = "--dissociate";
  argv[n++] = "--progress";
  argv[n++] = "--";
  argv[n++] = url;
  argv[n++] = dest;
  argv[n] = NULL;
  return 0;
}

int ctui_wm_gh_clone_big(long long size_kb, unsigned long long free_bytes) {
  return size_kb > BIG_KB ||
         (unsigned long long)(size_kb > 0 ? size_kb : 0) * 1024 >
             free_bytes / 2;
}

/* the line of s that ends before end (a \r or \n, or s's end), skipping
 * empty ones: its start and length, 0 = none */
static size_t line_before(const char *s, size_t end, const char **start) {
  while (end > 0 && (s[end - 1] == '\r' || s[end - 1] == '\n')) {
    end--;
  }
  size_t b = end;
  while (b > 0 && s[b - 1] != '\r' && s[b - 1] != '\n') {
    b--;
  }
  *start = s + b;
  return end - b;
}

static void put_line(const char *s, size_t n, char *out, size_t cap) {
  size_t o = 0;
  for (size_t i = 0; i < n && o + 1 < cap; i++) {
    unsigned char c = (unsigned char)s[i];
    out[o++] = c < 0x20 || c == 0x7f ? ' ' : (char)c;
  }
  while (o > 0 && out[o - 1] == ' ') {
    o--;
  }
  out[o] = '\0';
}

void ctui_wm_git_last_line(const char *tail, char *out, size_t cap) {
  const char *p;
  size_t n = line_before(tail, strlen(tail), &p);
  put_line(p, n, out, cap);
}

void ctui_wm_git_fail_line(const char *tail, char *out, size_t cap) {
  size_t end = strlen(tail);
  const char *p;
  size_t n;
  while ((n = line_before(tail, end, &p)) > 0) {
    if (!strncmp(p, "fatal: ", 7) || !strncmp(p, "error: ", 7)) {
      put_line(p + 7, n - 7, out, cap);
      return;
    }
    end = (size_t)(p - tail);
  }
  ctui_wm_git_last_line(tail, out, cap);
}
