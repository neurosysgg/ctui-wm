/* ctui-files' index: its change file (fileindex.h) */
/* flock(), O_CLOEXEC are BSD / POSIX */
#define _GNU_SOURCE

#include "fileindex.h"
#include "ixjson.h"

#include "base/fileread.h"
#include "json/buf.h"

#include <fcntl.h>
#include <limits.h>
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

/* a (folder, mtime) noted: its note, the strings in one block */
typedef struct {
  char *dir;
  long long mtime_ns;
  CTUI_WM_FILES_IX_NOTE note;
  char *block; /* the entries, the gone names' pointers, every string */
} SEEN;

/* a file's attributes as set since the rebuild */
typedef struct {
  char *path;
  CTUI_WM_FILES_XATTRS x;
} FILEX;

struct CTUI_WM_FILES_IX_CHANGES {
  char path[PATH_MAX], lock[PATH_MAX];
  SEEN *seen;
  unsigned mask;
  int n;    /* pairs */
  int dirs; /* folders, each once */
  FILEX *files;
  int nfiles, capfiles;
};

static unsigned hash(const char *s) {
  uint32_t h = 2166136261u;
  for (; *s; s++) {
    h = (h ^ (unsigned char)*s) * 16777619u;
  }
  return h;
}

static SEEN *find(const CTUI_WM_FILES_IX_CHANGES *c, const char *dir,
                  long long mtime, int *dir_known) {
  *dir_known = 0;
  if (!c->seen) {
    return NULL;
  }
  for (unsigned h = hash(dir) & c->mask; c->seen[h].dir;
       h = (h + 1) & c->mask) {
    if (!strcmp(c->seen[h].dir, dir)) {
      *dir_known = 1;
      if (c->seen[h].mtime_ns == mtime) {
        return &c->seen[h];
      }
    }
  }
  return NULL;
}

/* n copied in as (dir, mtime)'s note: 0, or -1 (no memory) */
static int add(CTUI_WM_FILES_IX_CHANGES *c, const char *dir, long long mtime,
               const CTUI_WM_FILES_IX_NOTE *n) {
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
  /* one block: the entries, the gone pointers, then the strings */
  size_t text = strlen(dir) + 1;
  for (int i = 0; i < n->nadd; i++) {
    text += strlen(n->add[i].name) + 1;
  }
  for (int i = 0; i < n->ngone; i++) {
    text += strlen(n->gone[i]) + 1;
  }
  size_t ents = sizeof(CTUI_WM_FILES_IX_ENTRY) * (size_t)n->nadd;
  size_t ptrs = sizeof(char *) * (size_t)n->ngone;
  char *block = malloc(ents + ptrs + text);
  if (!block) {
    return -1;
  }
  CTUI_WM_FILES_IX_ENTRY *e = (CTUI_WM_FILES_IX_ENTRY *)(void *)block;
  const char **g = (const char **)(void *)(block + ents);
  char *t = block + ents + ptrs;
  size_t l = strlen(dir) + 1;
  memcpy(t, dir, l);
  char *d = t;
  t += l;
  for (int i = 0; i < n->nadd; i++) {
    e[i] = n->add[i];
    l = strlen(n->add[i].name) + 1;
    memcpy(t, n->add[i].name, l);
    e[i].name = t;
    t += l;
  }
  for (int i = 0; i < n->ngone; i++) {
    l = strlen(n->gone[i]) + 1;
    memcpy(t, n->gone[i], l);
    g[i] = t;
    t += l;
  }
  int dir_known;
  find(c, dir, mtime, &dir_known);
  unsigned h = hash(dir) & c->mask;
  while (c->seen[h].dir) {
    h = (h + 1) & c->mask;
  }
  c->seen[h] = (SEEN){d, mtime,
                      (CTUI_WM_FILES_IX_NOTE){n->whole, n->nadd, n->ngone, e,
                                              (const char *const *)g},
                      block};
  c->n++;
  c->dirs += !dir_known;
  return 0;
}

/* path's attributes kept (over an earlier line's): 0, or -1 */
static int keep_file(CTUI_WM_FILES_IX_CHANGES *c, const char *path,
                     const CTUI_WM_FILES_XATTRS *x) {
  for (int i = 0; i < c->nfiles; i++) {
    if (!strcmp(c->files[i].path, path)) {
      c->files[i].x = *x;
      return 0;
    }
  }
  if (c->nfiles == c->capfiles) {
    int cap = c->capfiles ? c->capfiles * 2 : 8;
    FILEX *g = realloc(c->files, sizeof *g * (size_t)cap);
    if (!g) {
      return -1;
    }
    c->files = g;
    c->capfiles = cap;
  }
  char *p = strdup(path);
  if (!p) {
    return -1;
  }
  c->files[c->nfiles++] = (FILEX){p, *x};
  return 0;
}

/* --- the lines --- */

static int key(IXJ *c, const char *name) {
  size_t n = strlen(name);
  ixj_ws(c);
  if ((size_t)(c->end - c->p) < n + 2 || c->p[0] != '"' ||
      memcmp(c->p + 1, name, n) || c->p[n + 1] != '"') {
    return 0;
  }
  c->p += n + 2;
  return ixj_expect(c, ':');
}

/* a file's line ({"file":...}, ours: its keys in our order) into path
 * (buf) and x: 0, or -1 */
static int parse_file_line(const char *p, size_t len, char *buf,
                           CTUI_WM_FILES_XATTRS *x) {
  IXJ c = {p, p + len};
  long long rating;
  char *text = buf + len + 1; /* the rest of buf: the line's length again */
  long t;
  if (!ixj_expect(&c, '{') || !key(&c, "file") || ixj_str(&c, buf) <= 0 ||
      buf[0] != '/' || !ixj_expect(&c, ',') || !key(&c, "tags") ||
      (t = ixj_str(&c, text)) < 0 || (size_t)t >= sizeof x->tags ||
      !ixj_expect(&c, ',') || !key(&c, "rating") || ixj_num(&c, &rating) != 0 ||
      rating < -1 || rating > 10 || !ixj_expect(&c, ',')) {
    return -1;
  }
  memcpy(x->tags, text, (size_t)t + 1);
  x->rating = (int)rating;
  if (!key(&c, "comment") || (t = ixj_str(&c, text)) < 0 ||
      (size_t)t >= sizeof x->comment || !ixj_expect(&c, '}') ||
      !ixj_at_end(&c)) {
    return -1;
  }
  memcpy(x->comment, text, (size_t)t + 1);
  return 0;
}

/* growable arrays for a line's entries and gone names */
typedef struct {
  CTUI_WM_FILES_IX_ENTRY *add;
  const char **gone;
  int nadd, capadd, ngone, capgone;
} LISTS;

/* a line (ours: its keys in our order) into n, its strings into buf (the
 * line's length): 0, or -1 */
static int parse_line(const char *p, size_t len, char *buf, char **dir,
                      long long *mtime, CTUI_WM_FILES_IX_NOTE *n, LISTS *l) {
  IXJ c = {p, p + len};
  size_t o = 0;
  long k;
  long long whole_n = 0;
  if (!ixj_expect(&c, '{') || !key(&c, "dir") || (k = ixj_str(&c, buf)) <= 0 ||
      buf[0] != '/' || !ixj_expect(&c, ',') || !key(&c, "mtime_ns") ||
      ixj_num(&c, mtime) != 0 || !ixj_expect(&c, ',') || !key(&c, "whole") ||
      ixj_num(&c, &whole_n) != 0 || !ixj_expect(&c, ',') || !key(&c, "add") ||
      !ixj_expect(&c, '[')) {
    return -1;
  }
  *dir = buf;
  o = (size_t)k + 1;
  int more, i = 0;
  while ((more = ixj_next(&c, i == 0)) == 1) {
    long long size, mt, mode, flags;
    if (l->nadd == l->capadd) {
      int cap = l->capadd ? l->capadd * 2 : 16;
      void *g = realloc(l->add, sizeof *l->add * (size_t)cap);
      if (!g) {
        return -1;
      }
      l->add = g;
      l->capadd = cap;
    }
    if (!ixj_expect(&c, '[') || (k = ixj_str(&c, buf + o)) <= 0 ||
        !ixj_expect(&c, ',') || ixj_num(&c, &size) != 0 ||
        !ixj_expect(&c, ',') || ixj_num(&c, &mt) != 0 || !ixj_expect(&c, ',') ||
        ixj_num(&c, &mode) != 0 || !ixj_expect(&c, ',') ||
        ixj_num(&c, &flags) != 0 || !ixj_expect(&c, ']') ||
        strchr(buf + o, '/')) {
      return -1;
    }
    l->add[l->nadd++] =
        (CTUI_WM_FILES_IX_ENTRY){buf + o, size, mt, (unsigned)mode, (int)flags};
    o += (size_t)k + 1;
    i++;
  }
  if (more < 0 || !ixj_expect(&c, ',') || !key(&c, "gone") ||
      !ixj_expect(&c, '[')) {
    return -1;
  }
  i = 0;
  while ((more = ixj_next(&c, i == 0)) == 1) {
    if (l->ngone == l->capgone) {
      int cap = l->capgone ? l->capgone * 2 : 16;
      void *g = realloc(l->gone, sizeof *l->gone * (size_t)cap);
      if (!g) {
        return -1;
      }
      l->gone = g;
      l->capgone = cap;
    }
    if ((k = ixj_str(&c, buf + o)) <= 0) {
      return -1;
    }
    l->gone[l->ngone++] = buf + o;
    o += (size_t)k + 1;
    i++;
  }
  if (more < 0 || !ixj_expect(&c, '}') || !ixj_at_end(&c)) {
    return -1;
  }
  *n = (CTUI_WM_FILES_IX_NOTE){whole_n != 0, l->nadd, l->ngone, l->add,
                               (const char *const *)l->gone};
  return 0;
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
  /* a line's strings, and a file line's texts after them */
  char *buf = text ? malloc(2 * len + 2) : NULL;
  LISTS l = {0};
  for (char *p = text; buf && p < text + len;) {
    char *nl = memchr(p, '\n', (size_t)(text + len - p));
    if (!nl) {
      break; /* a line cut short (a write under way) */
    }
    char *dir;
    long long mtime;
    CTUI_WM_FILES_IX_NOTE n;
    int known;
    CTUI_WM_FILES_XATTRS fx;
    l.nadd = l.ngone = 0;
    if (parse_file_line(p, (size_t)(nl - p), buf, &fx) == 0) {
      if (keep_file(c, buf, &fx) != 0) {
        break;
      }
    } else if (parse_line(p, (size_t)(nl - p), buf, &dir, &mtime, &n, &l) ==
                   0 &&
               !find(c, dir, mtime, &known) && add(c, dir, mtime, &n) != 0) {
      break;
    }
    p = nl + 1;
  }
  free(l.add);
  free(l.gone);
  free(buf);
  free(text);
  return c;
}

const CTUI_WM_FILES_IX_NOTE *
ctui_wm_files_index_changes_get(const CTUI_WM_FILES_IX_CHANGES *c,
                                const char *dir, long long mtime_ns) {
  int known;
  const SEEN *s = c ? find(c, dir, mtime_ns, &known) : NULL;
  return s ? &s->note : NULL;
}

/* line (complete) appended under the lock (not waited for) */
static void append(const CTUI_WM_FILES_IX_CHANGES *c, const CTUI_BUF *b) {
  /* not while a rebuild runs (it holds the lock for seconds, and sees
   * all this itself) */
  int lfd = open(c->lock, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
  if (b->s && lfd >= 0 && flock(lfd, LOCK_EX | LOCK_NB) == 0) {
    int fd = open(c->path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd >= 0) {
      /* one write: a line whole against another search's (a short one
       * is a line cut short, which readers pass over) */
      ssize_t put = write(fd, b->s, b->len);
      (void)put;
      close(fd);
    }
  }
  if (lfd >= 0) {
    close(lfd); /* the lock with it */
  }
}

static void put_buf(void *ctx, const char *p, size_t n) {
  ctui_buf_add(ctx, p, n);
}

void ctui_wm_files_index_changes_note(CTUI_WM_FILES_IX_CHANGES *c,
                                      const char *dir, long long mtime_ns,
                                      const CTUI_WM_FILES_IX_NOTE *n) {
  int known;
  if (!c || find(c, dir, mtime_ns, &known) || add(c, dir, mtime_ns, n) != 0) {
    return;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"dir\":");
  ixj_put_str(put_buf, &b, dir);
  ctui_buf_printf(&b, ",\"mtime_ns\":%lld,\"whole\":%d,\"add\":[", mtime_ns,
                  n->whole);
  for (int i = 0; i < n->nadd; i++) {
    const CTUI_WM_FILES_IX_ENTRY *e = &n->add[i];
    ctui_buf_printf(&b, "%s[", i ? "," : "");
    ixj_put_str(put_buf, &b, e->name);
    ctui_buf_printf(&b, ",%lld,%lld,%u,%d]", e->size, e->mtime_ns, e->mode,
                    e->flags);
  }
  ctui_buf_printf(&b, "],\"gone\":[");
  for (int i = 0; i < n->ngone; i++) {
    if (i) {
      ctui_buf_add(&b, ",", 1);
    }
    ixj_put_str(put_buf, &b, n->gone[i]);
  }
  ctui_buf_printf(&b, "]}\n");
  append(c, &b);
  free(b.s);
}

void ctui_wm_files_index_changes_xattrs(CTUI_WM_FILES_IX_CHANGES *c,
                                        const char *path,
                                        const CTUI_WM_FILES_XATTRS *x) {
  if (!c || keep_file(c, path, x) != 0) {
    return;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"file\":");
  ixj_put_str(put_buf, &b, path);
  ctui_buf_printf(&b, ",\"tags\":");
  ixj_put_str(put_buf, &b, x->tags);
  ctui_buf_printf(&b, ",\"rating\":%d,\"comment\":", x->rating);
  ixj_put_str(put_buf, &b, x->comment);
  ctui_buf_printf(&b, "}\n");
  append(c, &b);
  free(b.s);
}

const char *ctui_wm_files_index_changes_file(const CTUI_WM_FILES_IX_CHANGES *c,
                                             int i,
                                             const CTUI_WM_FILES_XATTRS **x) {
  if (!c || i < 0 || i >= c->nfiles) {
    return NULL;
  }
  *x = &c->files[i].x;
  return c->files[i].path;
}

int ctui_wm_files_index_changes_count(const CTUI_WM_FILES_IX_CHANGES *c) {
  return c ? c->dirs : 0;
}

void ctui_wm_files_index_changes_close(CTUI_WM_FILES_IX_CHANGES *c) {
  if (!c) {
    return;
  }
  for (unsigned i = 0; c->seen && i <= c->mask; i++) {
    free(c->seen[i].block);
  }
  for (int i = 0; i < c->nfiles; i++) {
    free(c->files[i].path);
  }
  free(c->files);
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
