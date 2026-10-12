/* a file's tags, rating and comment in its extended attributes
 * (xtags.h) */
#define _GNU_SOURCE

#include "xtags.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include <sys/xattr.h>

#define TAGS "user.xdg.tags"
#define RATING "user.baloo.rating"
#define COMMENT "user.xdg.comment"

/* attribute name of path into out (NUL-terminated): its length, -1 none */
static ssize_t get(const char *path, const char *name, char *out, size_t cap) {
  ssize_t n = getxattr(path, name, out, cap - 1);
  if (n < 0) {
    return -1;
  }
  out[n] = '\0';
  return n;
}

int ctui_wm_files_xattrs_read(const char *path, CTUI_WM_FILES_XATTRS *x) {
  x->tags[0] = x->comment[0] = '\0';
  x->rating = -1;
  /* one call tells whether there's anything (most files: nothing) */
  char names[1024];
  ssize_t n = listxattr(path, names, sizeof names);
  if (n <= 0 && !(n < 0 && errno == ERANGE)) {
    return 0;
  }
  int any = 0;
  char raw[CTUI_WM_FILES_TAGS_MAX];
  if (get(path, TAGS, raw, sizeof raw) > 0) {
    any |= ctui_wm_files_tags_tidy(raw, x->tags, sizeof x->tags) > 0;
  }
  char r[16];
  if (get(path, RATING, r, sizeof r) > 0) {
    char *end;
    long v = strtol(r, &end, 10);
    if (end != r && v >= 0 && v <= 10) {
      x->rating = (int)v;
      any = 1;
    }
  }
  if (get(path, COMMENT, x->comment, sizeof x->comment) > 0) {
    /* a line: what's past the first line break dropped */
    x->comment[strcspn(x->comment, "\r\n")] = '\0';
    any |= x->comment[0] != '\0';
  }
  return any;
}

static int put(const char *path, const char *name, const char *value) {
  if (value && *value) {
    return setxattr(path, name, value, strlen(value), 0);
  }
  return removexattr(path, name) == 0 || errno == ENODATA ? 0 : -1;
}

int ctui_wm_files_xattrs_write(const char *path,
                               const CTUI_WM_FILES_XATTRS *x) {
  char r[16] = "";
  if (x->rating >= 0) {
    snprintf(r, sizeof r, "%d", x->rating > 10 ? 10 : x->rating);
  }
  if (put(path, TAGS, x->tags) != 0 || put(path, RATING, r) != 0 ||
      put(path, COMMENT, x->comment) != 0) {
    return -1;
  }
  return 0;
}

int ctui_wm_files_stars(int rating) {
  return rating < 0 ? -1 : (rating + 1) / 2;
}

/* the next tag of a list from *p: its start and length (trimmed), 0 at
 * the end */
static int next_tag(const char **p, const char **start, size_t *len) {
  while (**p) {
    const char *s = *p;
    size_t n = strcspn(s, ",");
    *p = s + n + (s[n] == ',');
    while (n && (*s == ' ' || *s == '\t')) {
      s++;
      n--;
    }
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) {
      n--;
    }
    if (n) {
      *start = s;
      *len = n;
      return 1;
    }
  }
  return 0;
}

static int has_n(const char *list, const char *tag, size_t len) {
  const char *p = list, *s;
  size_t n;
  while (next_tag(&p, &s, &n)) {
    if (n == len && !strncasecmp(s, tag, n)) {
      return 1;
    }
  }
  return 0;
}

int ctui_wm_files_tags_has(const char *list, const char *tag) {
  return has_n(list, tag, strlen(tag));
}

/* tag appended to out (o its length) unless it's there: the count */
static int append(char *out, size_t cap, size_t *o, const char *tag,
                  size_t len) {
  out[*o] = '\0';
  if (has_n(out, tag, len) || *o + len + 2 > cap) {
    return 0;
  }
  if (*o) {
    out[(*o)++] = ',';
  }
  memcpy(out + *o, tag, len);
  *o += len;
  out[*o] = '\0';
  return 1;
}

int ctui_wm_files_tags_tidy(const char *list, char *out, size_t cap) {
  size_t o = 0;
  int count = 0;
  const char *p = list, *s;
  size_t n;
  out[0] = '\0';
  while (next_tag(&p, &s, &n)) {
    count += append(out, cap, &o, s, n);
  }
  return count;
}

void ctui_wm_files_tags_edit(const char *list, const char *add,
                             const char *drop, char *out, size_t cap) {
  size_t o = 0;
  const char *p = list, *s;
  size_t n;
  out[0] = '\0';
  while (next_tag(&p, &s, &n)) {
    if (!has_n(drop, s, n)) {
      append(out, cap, &o, s, n);
    }
  }
  for (p = add; next_tag(&p, &s, &n);) {
    append(out, cap, &o, s, n);
  }
}

void ctui_wm_files_xattrs_shared(char *const *paths, int n,
                                 CTUI_WM_FILES_XATTRS *out, int *mixed) {
  *out = (CTUI_WM_FILES_XATTRS){.rating = -1};
  *mixed = 0;
  for (int i = 0; i < n; i++) {
    CTUI_WM_FILES_XATTRS x;
    ctui_wm_files_xattrs_read(paths[i], &x);
    if (i == 0) {
      *out = x;
      continue;
    }
    /* the tags both have */
    char keep[CTUI_WM_FILES_TAGS_MAX];
    size_t o = 0;
    const char *p = out->tags, *s;
    size_t len;
    keep[0] = '\0';
    while (next_tag(&p, &s, &len)) {
      if (has_n(x.tags, s, len)) {
        append(keep, sizeof keep, &o, s, len);
      }
    }
    memcpy(out->tags, keep, o + 1);
    if (x.rating != out->rating) {
      *mixed |= CTUI_WM_FILES_MIXED_RATING;
    }
    if (strcmp(x.comment, out->comment)) {
      *mixed |= CTUI_WM_FILES_MIXED_COMMENT;
    }
  }
  if (*mixed & CTUI_WM_FILES_MIXED_RATING) {
    out->rating = -1;
  }
  if (*mixed & CTUI_WM_FILES_MIXED_COMMENT) {
    out->comment[0] = '\0';
  }
}

int ctui_wm_files_xattrs_apply(char *const *paths, int n,
                               const CTUI_WM_FILES_XATTRS *before,
                               const CTUI_WM_FILES_XATTRS *after,
                               void (*done)(void *ud, const char *path,
                                            const CTUI_WM_FILES_XATTRS *x),
                               void *ud) {
  /* what the edit added and took away of the shared tags */
  char add[CTUI_WM_FILES_TAGS_MAX], drop[CTUI_WM_FILES_TAGS_MAX];
  ctui_wm_files_tags_edit(after->tags, "", before->tags, add, sizeof add);
  ctui_wm_files_tags_edit(before->tags, "", after->tags, drop, sizeof drop);
  int rating = after->rating != before->rating;
  int comment = strcmp(after->comment, before->comment) != 0;
  int written = 0;
  for (int i = 0; i < n; i++) {
    CTUI_WM_FILES_XATTRS x;
    ctui_wm_files_xattrs_read(paths[i], &x);
    char tags[CTUI_WM_FILES_TAGS_MAX];
    ctui_wm_files_tags_edit(x.tags, add, drop, tags, sizeof tags);
    snprintf(x.tags, sizeof x.tags, "%s", tags);
    if (rating) {
      x.rating = after->rating;
    }
    if (comment) {
      snprintf(x.comment, sizeof x.comment, "%s", after->comment);
    }
    if (ctui_wm_files_xattrs_write(paths[i], &x) != 0) {
      if (!written) {
        return -1;
      }
      continue;
    }
    written++;
    if (done) {
      done(ud, paths[i], &x);
    }
  }
  return written;
}

void ctui_wm_files_xattrs_copy_fd(int from, int to) {
  char names[4096], value[65536];
  ssize_t n = flistxattr(from, names, sizeof names);
  for (ssize_t i = 0; i < n; i += (ssize_t)strlen(names + i) + 1) {
    if (strncmp(names + i, "user.", 5)) {
      continue; /* security.*, system.*: not ours to carry */
    }
    ssize_t v = fgetxattr(from, names + i, value, sizeof value);
    if (v >= 0) {
      fsetxattr(to, names + i, value, (size_t)v, 0);
    }
  }
}

void ctui_wm_files_xattrs_copy_path(const char *from, const char *to) {
  char names[4096], value[65536];
  ssize_t n = llistxattr(from, names, sizeof names);
  for (ssize_t i = 0; i < n; i += (ssize_t)strlen(names + i) + 1) {
    if (strncmp(names + i, "user.", 5)) {
      continue;
    }
    ssize_t v = lgetxattr(from, names + i, value, sizeof value);
    if (v >= 0) {
      lsetxattr(to, names + i, value, (size_t)v, 0);
    }
  }
}
