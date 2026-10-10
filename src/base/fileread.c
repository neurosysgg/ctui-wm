#define _GNU_SOURCE

#include "base/fileread.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

char *ctui_wm_file_read(const char *path, size_t *len) {
  FILE *f = fopen(path, "rbe");
  if (!f) {
    return NULL;
  }
  size_t cap = 4096, n = 0;
  char *buf = malloc(cap);
  int bad = !buf;
  while (!bad) {
    size_t want = cap - n - 1;
    size_t got = fread(buf + n, 1, want, f);
    n += got;
    if (got < want) { /* the end, or an error: no read after either */
      bad = ferror(f);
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
  int e = errno;
  fclose(f);
  if (bad) {
    free(buf);
    errno = e ? e : EIO;
    return NULL;
  }
  buf[n] = '\0';
  if (len) {
    *len = n;
  }
  return buf;
}
