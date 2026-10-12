/* ctui-files' index: its change file (fileindex.h) */
/* flock(), O_CLOEXEC are BSD / POSIX */
#define _GNU_SOURCE

#include "fileindex.h"

#include "base/fileread.h"
#include "json/buf.h"
#include "json/json.h"
#include "json/record.h"

#include <fcntl.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

/* a file in the index's folder: "index.NAME" */
static int beside(const char *index, const char *name, char *out, size_t cap) {
  const char *slash = strrchr(index, '/');
  int n = snprintf(out, cap, "%.*sindex.%s",
                   slash ? (int)(slash - index + 1) : 0, index, name);
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

int ctui_wm_files_index_changes_path(const char *index, char *out, size_t cap) {
  return beside(index, "changes", out, cap);
}

int ctui_wm_files_index_lock_path(const char *index, char *out, size_t cap) {
  return beside(index, "lock", out, cap);
}

typedef struct {
  const char *dir;
  long long mtime_ns;
  int has_mtime;
} LINE;

/* (folder, mtime) pairs, open addressing: what's noted already */
typedef struct {
  char *dir;
  long long mtime_ns;
} SEEN;

struct CTUI_WM_FILES_IX_CHANGES {
  char path[PATH_MAX], lock[PATH_MAX];
  SEEN *seen;
  unsigned mask;
  int n;    /* pairs */
  int dirs; /* folders, each once */
};

static unsigned hash(const char *s) {
  uint32_t h = 2166136261u;
  for (; *s; s++) {
    h = (h ^ (unsigned char)*s) * 16777619u;
  }
  return h;
}

/* -1 no memory, 0 there already, 1 added (*new_dir: no pair for that
 * folder before) */
static int add(CTUI_WM_FILES_IX_CHANGES *c, const char *dir, long long mtime,
               int *new_dir) {
  if ((unsigned)(c->n + 1) * 2 > c->mask + 1) {
    unsigned slots = c->mask ? (c->mask + 1) * 2 : 256;
    SEEN *g = calloc(slots, sizeof *g);
    if (!g) {
      return -1;
    }
    for (unsigned i = 0; c->seen && i <= c->mask; i++) {
      if (c->seen[i].dir) {
        unsigned h = hash(c->seen[i].dir) & (slots - 1);
        while (g[h].dir) {
          h = (h + 1) & (slots - 1);
        }
        g[h] = c->seen[i];
      }
    }
    free(c->seen);
    c->seen = g;
    c->mask = slots - 1;
  }
  *new_dir = 1;
  unsigned h = hash(dir) & c->mask;
  for (; c->seen[h].dir; h = (h + 1) & c->mask) {
    if (!strcmp(c->seen[h].dir, dir)) {
      *new_dir = 0;
      if (c->seen[h].mtime_ns == mtime) {
        return 0;
      }
    }
  }
  if (!(c->seen[h].dir = strdup(dir))) {
    return -1;
  }
  c->seen[h].mtime_ns = mtime;
  c->n++;
  c->dirs += *new_dir;
  return 1;
}

CTUI_WM_FILES_IX_CHANGES *ctui_wm_files_index_changes_open(const char *index) {
  CTUI_WM_FILES_IX_CHANGES *c = calloc(1, sizeof *c);
  if (!c || ctui_wm_files_index_changes_path(index, c->path, sizeof c->path) ||
      ctui_wm_files_index_lock_path(index, c->lock, sizeof c->lock)) {
    free(c);
    return NULL;
  }
  size_t len = 0;
  char *text = ctui_wm_file_read(c->path, &len);
  if (!text) {
    return c; /* none yet */
  }
  static const CTUI_JSON_REC_FIELD F[] = {
      {"dir", CTUI_JSON_REC_STR, offsetof(LINE, dir), -1},
      {"mtime_ns", CTUI_JSON_REC_LLONG, offsetof(LINE, mtime_ns),
       offsetof(LINE, has_mtime)},
  };
  CTUI_JSON_REC *r = ctui_json_rec_new(F, 2);
  CTUI_JSON_ARENA a = {0};
  for (char *p = text; r && p < text + len;) {
    char *nl = memchr(p, '\n', (size_t)(text + len - p));
    if (!nl) {
      break; /* a line cut short (a write under way) */
    }
    LINE l = {0};
    int fresh;
    ctui_json_arena_reset(&a);
    if (ctui_json_rec_read(r, p, (size_t)(nl - p), &l, &a) == 0 && l.dir &&
        l.has_mtime && add(c, l.dir, l.mtime_ns, &fresh) < 0) {
      break;
    }
    p = nl + 1;
  }
  ctui_json_arena_free(&a);
  ctui_json_rec_free(r);
  free(text);
  return c;
}

void ctui_wm_files_index_changes_note(CTUI_WM_FILES_IX_CHANGES *c,
                                      const char *dir, long long mtime_ns,
                                      int added, int gone) {
  int fresh;
  if (!c || add(c, dir, mtime_ns, &fresh) != 1) {
    return;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"dir\":");
  ctui_json_quote(&b, dir);
  ctui_buf_printf(&b, ",\"mtime_ns\":%lld,\"added\":%d,\"gone\":%d}\n",
                  mtime_ns, added, gone);
  /* not while a rebuild runs (it holds the lock for seconds, and sees
   * all this itself) */
  int lfd = open(c->lock, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
  if (b.s && lfd >= 0 && flock(lfd, LOCK_EX | LOCK_NB) == 0) {
    int fd = open(c->path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd >= 0) {
      /* one write: a line whole against another search's (a short one
       * is a line cut short, which readers pass over) */
      ssize_t put = write(fd, b.s, b.len);
      (void)put;
      close(fd);
    }
  }
  if (lfd >= 0) {
    close(lfd); /* the lock with it */
  }
  free(b.s);
}

int ctui_wm_files_index_changes_count(const CTUI_WM_FILES_IX_CHANGES *c) {
  return c ? c->dirs : 0;
}

void ctui_wm_files_index_changes_close(CTUI_WM_FILES_IX_CHANGES *c) {
  if (!c) {
    return;
  }
  for (unsigned i = 0; c->seen && i <= c->mask; i++) {
    free(c->seen[i].dir);
  }
  free(c->seen);
  free(c);
}

int ctui_wm_files_index_stale(const char *index) {
  char def[PATH_MAX], err[256];
  if (!index) {
    if (ctui_wm_files_index_path(def, sizeof def) != 0) {
      return -1;
    }
    index = def;
  }
  CTUI_WM_FILES_INDEX *ix = ctui_wm_files_index_open(index, err, sizeof err);
  if (!ix) {
    return -1;
  }
  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(ix, &in);
  ctui_wm_files_index_close(ix);
  CTUI_WM_FILES_IX_CHANGES *c = ctui_wm_files_index_changes_open(index);
  int n = ctui_wm_files_index_changes_count(c);
  ctui_wm_files_index_changes_close(c);
  int over = in.dirs / CTUI_WM_FILES_IX_STALE_SHARE;
  return n > (over > 256 ? over : 256);
}
