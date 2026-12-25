#define _GNU_SOURCE

#include "base/fileread.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

char *ctui_wm_file_read(const char *path, size_t *len) {
  FILE *file = fopen(path, "rbe");
  if (!file) {
    return NULL;
  }

  size_t cap = 4096;
  size_t size = 0;
  char *buf = malloc(cap);
  int bad = !buf;

  while (!bad) {
    size_t want = cap - size - 1;
    size_t got = fread(buf + size, 1, want, file);

    size += got;
    if (got < want) {
      /* the end, or an error: no read after either */
      bad = ferror(file);
      break;
    }

    char *more = realloc(buf, cap * 2);
    if (!more) {
      bad = 1;
      break;
    }

    buf = more;
    cap *= 2;
  }

  int saved_errno = errno;
  fclose(file);

  if (bad) {
    free(buf);
    errno = saved_errno ? saved_errno : EIO;
    return NULL;
  }

  buf[size] = '\0';
  if (len) {
    *len = size;
  }

  return buf;
}
