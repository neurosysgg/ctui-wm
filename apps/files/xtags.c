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
  ssize_t got = getxattr(path, name, out, cap - 1);
  if (got < 0) {
    return -1;
  }

  out[got] = '\0';
  return got;
}

int ctui_wm_files_xattrs_read(const char *path, CTUI_WM_FILES_XATTRS *x) {
  x->tags[0] = x->comment[0] = '\0';
  x->rating = -1;
  /* one call tells whether there's anything (most files: nothing) */
  char names[1024];
  ssize_t got = listxattr(path, names, sizeof names);

  if (got <= 0 && !(got < 0 && errno == ERANGE)) {
    return 0;
  }

  int any = 0;
  char raw[CTUI_WM_FILES_TAGS_MAX];

  if (get(path, TAGS, raw, sizeof raw) > 0) {
    any |= ctui_wm_files_tags_tidy(raw, x->tags, sizeof x->tags) > 0;
  }

  char rest[16];
  if (get(path, RATING, rest, sizeof rest) > 0) {
    char *end;
    long number = strtol(rest, &end, 10);

    if (end != rest && number >= 0 && number <= 10) {
      x->rating = (int)number;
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
  char rest[16] = "";
  if (x->rating >= 0) {
    snprintf(rest, sizeof rest, "%d", x->rating > 10 ? 10 : x->rating);
  }

  if (put(path, TAGS, x->tags) != 0 || put(path, RATING, rest) != 0 ||
      put(path, COMMENT, x->comment) != 0) {
    return -1;
  }

  return 0;
}

int ctui_wm_files_stars(int rating) {
  return rating < 0 ? -1 : (rating + 1) / 2;
}

/* the next tag of a list from *cur_at: its start and length (trimmed), 0 at
 * the end */
static int next_tag(const char **cur_at, const char **start, size_t *len) {
  while (**cur_at) {
    const char *text = *cur_at;
    size_t text_len = strcspn(text, ",");

    *cur_at = text + text_len + (text[text_len] == ',');
    while (text_len && (*text == ' ' || *text == '\t')) {
      text++;
      text_len--;
    }

    while (text_len &&
           (text[text_len - 1] == ' ' || text[text_len - 1] == '\t')) {
      text_len--;
    }

    if (text_len) {
      *start = text;
      *len = text_len;
      return 1;
    }
  }

  return 0;
}

static int has_n(const char *list, const char *tag, size_t len) {
  const char *cur = list;
  const char *text;
  size_t size;

  while (next_tag(&cur, &text, &size)) {
    if (size == len && !strncasecmp(text, tag, size)) {
      return 1;
    }
  }

  return 0;
}

int ctui_wm_files_tags_has(const char *list, const char *tag) {
  return has_n(list, tag, strlen(tag));
}

/* tag appended to out (`out_at` its length) unless it's there: the count */
static int append(char *out, size_t cap, size_t *out_at, const char *tag,
                  size_t len) {
  out[*out_at] = '\0';
  if (has_n(out, tag, len) || *out_at + len + 2 > cap) {
    return 0;
  }

  if (*out_at) {
    out[(*out_at)++] = ',';
  }

  memcpy(out + *out_at, tag, len);
  *out_at += len;
  out[*out_at] = '\0';

  return 1;
}

int ctui_wm_files_tags_tidy(const char *list, char *out, size_t cap) {
  size_t off = 0;
  int count = 0;
  const char *cur = list;
  const char *text;
  size_t len;

  out[0] = '\0';
  while (next_tag(&cur, &text, &len)) {
    count += append(out, cap, &off, text, len);
  }

  return count;
}

void ctui_wm_files_tags_edit(const char *list, const char *add,
                             const char *drop, char *out, size_t cap) {
  size_t off = 0;
  const char *cur = list;
  const char *text;
  size_t len;

  out[0] = '\0';
  while (next_tag(&cur, &text, &len)) {
    if (!has_n(drop, text, len)) {
      append(out, cap, &off, text, len);
    }
  }

  for (cur = add; next_tag(&cur, &text, &len);) {
    append(out, cap, &off, text, len);
  }
}

void ctui_wm_files_xattrs_shared(char *const *paths, int count,
                                 CTUI_WM_FILES_XATTRS *out, int *mixed) {
  *out = (CTUI_WM_FILES_XATTRS){.rating = -1};
  *mixed = 0;

  for (int i = 0; i < count; i++) {
    CTUI_WM_FILES_XATTRS x;
    ctui_wm_files_xattrs_read(paths[i], &x);

    if (i == 0) {
      *out = x;
      continue;
    }

    /* the tags both have */
    char keep[CTUI_WM_FILES_TAGS_MAX];
    size_t off = 0;
    const char *cur = out->tags;
    const char *text;
    size_t len;

    keep[0] = '\0';
    while (next_tag(&cur, &text, &len)) {
      if (has_n(x.tags, text, len)) {
        append(keep, sizeof keep, &off, text, len);
      }
    }

    memcpy(out->tags, keep, off + 1);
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

int ctui_wm_files_xattrs_apply(char *const *paths, int count,
                               const CTUI_WM_FILES_XATTRS *before,
                               const CTUI_WM_FILES_XATTRS *after,
                               void (*done)(void *user_data, const char *path,
                                            const CTUI_WM_FILES_XATTRS *xattrs),
                               void *ctx) {
  /* what the edit added and took away of the shared tags */
  char add[CTUI_WM_FILES_TAGS_MAX];
  char drop[CTUI_WM_FILES_TAGS_MAX];

  ctui_wm_files_tags_edit(after->tags, "", before->tags, add, sizeof add);
  ctui_wm_files_tags_edit(before->tags, "", after->tags, drop, sizeof drop);
  int rating = after->rating != before->rating;
  int comment = strcmp(after->comment, before->comment) != 0;
  int written = 0;

  for (int i = 0; i < count; i++) {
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
      done(ctx, paths[i], &x);
    }
  }

  return written;
}

void ctui_wm_files_xattrs_copy_fd(int from, int to) {
  char names[4096];
  char value[65536];
  ssize_t got = flistxattr(from, names, sizeof names);

  for (ssize_t i = 0; i < got; i += (ssize_t)strlen(names + i) + 1) {
    if (strncmp(names + i, "user.", 5)) {
      continue; /* security.*, system.*: not ours to carry */
    }

    ssize_t got_len = fgetxattr(from, names + i, value, sizeof value);
    if (got_len >= 0) {
      fsetxattr(to, names + i, value, (size_t)got_len, 0);
    }
  }
}

void ctui_wm_files_xattrs_copy_path(const char *from, const char *to) {
  char names[4096];
  char value[65536];
  ssize_t got = llistxattr(from, names, sizeof names);

  for (ssize_t i = 0; i < got; i += (ssize_t)strlen(names + i) + 1) {
    if (strncmp(names + i, "user.", 5)) {
      continue;
    }

    ssize_t got_len = lgetxattr(from, names + i, value, sizeof value);
    if (got_len >= 0) {
      lsetxattr(to, names + i, value, (size_t)got_len, 0);
    }
  }
}
