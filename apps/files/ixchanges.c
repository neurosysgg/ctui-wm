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
  int written = snprintf(out, cap, "%.*sindex.%s",
                         slash ? (int)(slash - index + 1) : 0, index, name);
  return written > 0 && (size_t)written < cap ? 0 : -1;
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

static unsigned hash(const char *text) {
  uint32_t h = 2166136261u;
  for (; *text; text++) {
    h = (h ^ (unsigned char)*text) * 16777619u;
  }

  return h;
}

static SEEN *find(const CTUI_WM_FILES_IX_CHANGES *changes, const char *dir,
                  long long mtime, int *dir_known) {
  *dir_known = 0;
  if (!changes->seen) {
    return NULL;
  }

  for (unsigned h = hash(dir) & changes->mask; changes->seen[h].dir;
       h = (h + 1) & changes->mask) {
    if (!strcmp(changes->seen[h].dir, dir)) {
      *dir_known = 1;
      if (changes->seen[h].mtime_ns == mtime) {
        return &changes->seen[h];
      }
    }
  }

  return NULL;
}

/* `note` copied in as (dir, mtime)'s note: 0, or -1 (no memory) */
static int add(CTUI_WM_FILES_IX_CHANGES *changes, const char *dir,
               long long mtime, const CTUI_WM_FILES_IX_NOTE *note) {
  if ((unsigned)(changes->n + 1) * 2 > changes->mask + 1) {
    unsigned slots = changes->mask ? (changes->mask + 1) * 2 : 256;
    SEEN *grown = calloc(slots, sizeof *grown);

    if (!grown) {
      return -1;
    }

    for (unsigned i = 0; changes->seen && i <= changes->mask; i++) {
      if (changes->seen[i].dir) {
        unsigned h = hash(changes->seen[i].dir) & (slots - 1);
        while (grown[h].dir) {
          h = (h + 1) & (slots - 1);
        }

        grown[h] = changes->seen[i];
      }
    }

    free(changes->seen);
    changes->seen = grown;
    changes->mask = slots - 1;
  }

  /* one block: the entries, the gone pointers, then the strings */
  size_t text = strlen(dir) + 1;
  for (int i = 0; i < note->nadd; i++) {
    text += strlen(note->add[i].name) + 1;
  }

  for (int i = 0; i < note->ngone; i++) {
    text += strlen(note->gone[i]) + 1;
  }

  size_t ents = sizeof(CTUI_WM_FILES_IX_ENTRY) * (size_t)note->nadd;
  size_t ptrs = sizeof(char *) * (size_t)note->ngone;
  char *block = malloc(ents + ptrs + text);

  if (!block) {
    return -1;
  }

  CTUI_WM_FILES_IX_ENTRY *entry = (CTUI_WM_FILES_IX_ENTRY *)(void *)block;
  const char **groups = (const char **)(void *)(block + ents);
  char *title = block + ents + ptrs;
  size_t len = strlen(dir) + 1;
  memcpy(title, dir, len);
  char *dir_copy = title;

  title += len;
  for (int i = 0; i < note->nadd; i++) {
    entry[i] = note->add[i];
    len = strlen(note->add[i].name) + 1;
    memcpy(title, note->add[i].name, len);
    entry[i].name = title;
    title += len;
  }

  for (int i = 0; i < note->ngone; i++) {
    len = strlen(note->gone[i]) + 1;
    memcpy(title, note->gone[i], len);
    groups[i] = title;
    title += len;
  }

  int dir_known;
  find(changes, dir, mtime, &dir_known);

  unsigned h = hash(dir) & changes->mask;
  while (changes->seen[h].dir) {
    h = (h + 1) & changes->mask;
  }

  changes->seen[h] =
      (SEEN){dir_copy, mtime,
             (CTUI_WM_FILES_IX_NOTE){note->whole, note->nadd, note->ngone,
                                     entry, (const char *const *)groups},
             block};
  changes->n++;
  changes->dirs += !dir_known;

  return 0;
}

/* path's attributes kept (over an earlier line's): 0, or -1 */
static int keep_file(CTUI_WM_FILES_IX_CHANGES *changes, const char *path,
                     const CTUI_WM_FILES_XATTRS *x) {
  for (int i = 0; i < changes->nfiles; i++) {
    if (!strcmp(changes->files[i].path, path)) {
      changes->files[i].x = *x;
      return 0;
    }
  }

  if (changes->nfiles == changes->capfiles) {
    int cap = changes->capfiles ? changes->capfiles * 2 : 8;
    FILEX *filex = realloc(changes->files, sizeof *filex * (size_t)cap);

    if (!filex) {
      return -1;
    }

    changes->files = filex;
    changes->capfiles = cap;
  }

  char *copy = strdup(path);
  if (!copy) {
    return -1;
  }

  changes->files[changes->nfiles++] = (FILEX){copy, *x};
  return 0;
}

/* --- the lines --- */

static int key(IXJ *job, const char *name) {
  size_t len = strlen(name);
  ixj_ws(job);

  if ((size_t)(job->end - job->p) < len + 2 || job->p[0] != '"' ||
      memcmp(job->p + 1, name, len) || job->p[len + 1] != '"') {
    return 0;
  }

  job->p += len + 2;
  return ixj_expect(job, ':');
}

/* a file's line ({"file":...}, ours: its keys in our order) into path
 * (buf) and x: 0, or -1 */
static int parse_file_line(const char *cur, size_t len, char *buf,
                           CTUI_WM_FILES_XATTRS *x) {
  IXJ job = {cur, cur + len};
  long long rating;
  char *text = buf + len + 1; /* the rest of buf: the line's length again */
  long when;

  if (!ixj_expect(&job, '{') || !key(&job, "file") || ixj_str(&job, buf) <= 0 ||
      buf[0] != '/' || !ixj_expect(&job, ',') || !key(&job, "tags") ||
      (when = ixj_str(&job, text)) < 0 || (size_t)when >= sizeof x->tags ||
      !ixj_expect(&job, ',') || !key(&job, "rating") ||
      ixj_num(&job, &rating) != 0 || rating < -1 || rating > 10 ||
      !ixj_expect(&job, ',')) {
    return -1;
  }

  memcpy(x->tags, text, (size_t)when + 1);
  x->rating = (int)rating;

  if (!key(&job, "comment") || (when = ixj_str(&job, text)) < 0 ||
      (size_t)when >= sizeof x->comment || !ixj_expect(&job, '}') ||
      !ixj_at_end(&job)) {
    return -1;
  }

  memcpy(x->comment, text, (size_t)when + 1);
  return 0;
}

/* growable arrays for a line's entries and gone names */
typedef struct {
  CTUI_WM_FILES_IX_ENTRY *add;
  const char **gone;
  int nadd, capadd, ngone, capgone;
} LISTS;

/* a line (ours: its keys in our order) into `note`, its strings into buf (the
 * line's length): 0, or -1 */
static int parse_line(const char *cur, size_t len, char *buf, char **dir,
                      long long *mtime, CTUI_WM_FILES_IX_NOTE *note,
                      LISTS *lists) {
  IXJ job = {cur, cur + len};
  size_t off = 0;
  long path_len;
  long long whole_n = 0;

  if (!ixj_expect(&job, '{') || !key(&job, "dir") ||
      (path_len = ixj_str(&job, buf)) <= 0 || buf[0] != '/' ||
      !ixj_expect(&job, ',') || !key(&job, "mtime_ns") ||
      ixj_num(&job, mtime) != 0 || !ixj_expect(&job, ',') ||
      !key(&job, "whole") || ixj_num(&job, &whole_n) != 0 ||
      !ixj_expect(&job, ',') || !key(&job, "add") || !ixj_expect(&job, '[')) {
    return -1;
  }

  *dir = buf;
  off = (size_t)path_len + 1;
  int more;
  int i = 0;

  while ((more = ixj_next(&job, i == 0)) == 1) {
    long long size;
    long long mtime_ns;
    long long mode;
    long long flags;

    if (lists->nadd == lists->capadd) {
      int cap = lists->capadd ? lists->capadd * 2 : 16;
      void *glyphs = realloc(lists->add, sizeof *lists->add * (size_t)cap);

      if (!glyphs) {
        return -1;
      }

      lists->add = glyphs;
      lists->capadd = cap;
    }

    if (!ixj_expect(&job, '[') || (path_len = ixj_str(&job, buf + off)) <= 0 ||
        !ixj_expect(&job, ',') || ixj_num(&job, &size) != 0 ||
        !ixj_expect(&job, ',') || ixj_num(&job, &mtime_ns) != 0 ||
        !ixj_expect(&job, ',') || ixj_num(&job, &mode) != 0 ||
        !ixj_expect(&job, ',') || ixj_num(&job, &flags) != 0 ||
        !ixj_expect(&job, ']') || strchr(buf + off, '/')) {
      return -1;
    }

    lists->add[lists->nadd++] = (CTUI_WM_FILES_IX_ENTRY){
        buf + off, size, mtime_ns, (unsigned)mode, (int)flags};
    off += (size_t)path_len + 1;
    i++;
  }

  if (more < 0 || !ixj_expect(&job, ',') || !key(&job, "gone") ||
      !ixj_expect(&job, '[')) {
    return -1;
  }

  i = 0;
  while ((more = ixj_next(&job, i == 0)) == 1) {
    if (lists->ngone == lists->capgone) {
      int cap = lists->capgone ? lists->capgone * 2 : 16;
      void *glyphs = realloc(lists->gone, sizeof *lists->gone * (size_t)cap);

      if (!glyphs) {
        return -1;
      }

      lists->gone = glyphs;
      lists->capgone = cap;
    }

    if ((path_len = ixj_str(&job, buf + off)) <= 0) {
      return -1;
    }

    lists->gone[lists->ngone++] = buf + off;
    off += (size_t)path_len + 1;
    i++;
  }

  if (more < 0 || !ixj_expect(&job, '}') || !ixj_at_end(&job)) {
    return -1;
  }

  *note = (CTUI_WM_FILES_IX_NOTE){whole_n != 0, lists->nadd, lists->ngone,
                                  lists->add, (const char *const *)lists->gone};
  return 0;
}

CTUI_WM_FILES_IX_CHANGES *ctui_wm_files_index_changes_open(const char *index) {
  CTUI_WM_FILES_IX_CHANGES *changes = calloc(1, sizeof *changes);
  if (!changes ||
      ctui_wm_files_index_changes_path(index, changes->path,
                                       sizeof changes->path) ||
      ctui_wm_files_index_lock_path(index, changes->lock,
                                    sizeof changes->lock)) {
    free(changes);
    return NULL;
  }

  size_t len = 0;
  char *text = ctui_wm_file_read(changes->path, &len);
  /* a line's strings, and a file line's texts after them */
  char *buf = text ? malloc(2 * len + 2) : NULL;
  LISTS lists = {0};

  for (char *cur = text; buf && cur < text + len;) {
    char *newline = memchr(cur, '\n', (size_t)(text + len - cur));
    if (!newline) {
      break; /* a line cut short (a write under way) */
    }

    char *dir;
    long long mtime;
    CTUI_WM_FILES_IX_NOTE note;
    int known;
    CTUI_WM_FILES_XATTRS xattrs;

    lists.nadd = lists.ngone = 0;
    if (parse_file_line(cur, (size_t)(newline - cur), buf, &xattrs) == 0) {
      if (keep_file(changes, buf, &xattrs) != 0) {
        break;
      }
    }

    else if (parse_line(cur, (size_t)(newline - cur), buf, &dir, &mtime, &note,
                        &lists) == 0 &&
             !find(changes, dir, mtime, &known) &&
             add(changes, dir, mtime, &note) != 0) {
      break;
    }

    cur = newline + 1;
  }

  free(lists.add);
  free(lists.gone);
  free(buf);
  free(text);

  return changes;
}

const CTUI_WM_FILES_IX_NOTE *
ctui_wm_files_index_changes_get(const CTUI_WM_FILES_IX_CHANGES *changes,
                                const char *dir, long long mtime_ns) {
  int known;
  const SEEN *seen = changes ? find(changes, dir, mtime_ns, &known) : NULL;
  return seen ? &seen->note : NULL;
}

/* line (complete) appended under the lock (not waited for) */
static void append(const CTUI_WM_FILES_IX_CHANGES *changes,
                   const CTUI_BUF *buf) {
  /* not while a rebuild runs (it holds the lock for seconds, and sees
   * all this itself) */
  int listen_fd = open(changes->lock, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
  if (buf->s && listen_fd >= 0 && flock(listen_fd, LOCK_EX | LOCK_NB) == 0) {
    int fd =
        open(changes->path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd >= 0) {
      /* one write: a line whole against another search's (a short one
       * is a line cut short, which readers pass over) */
      ssize_t put = write(fd, buf->s, buf->len);
      (void)put;
      close(fd);
    }
  }

  if (listen_fd >= 0) {
    close(listen_fd); /* the lock with it */
  }
}

static void put_buf(void *ctx, const char *cur, size_t len) {
  ctui_buf_add(ctx, cur, len);
}

void ctui_wm_files_index_changes_note(CTUI_WM_FILES_IX_CHANGES *changes,
                                      const char *dir, long long mtime_ns,
                                      const CTUI_WM_FILES_IX_NOTE *note) {
  int known;
  if (!changes || find(changes, dir, mtime_ns, &known) ||
      add(changes, dir, mtime_ns, note) != 0) {
    return;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"dir\":");
  ixj_put_str(put_buf, &buf, dir);
  ctui_buf_printf(&buf, ",\"mtime_ns\":%lld,\"whole\":%d,\"add\":[", mtime_ns,
                  note->whole);

  for (int i = 0; i < note->nadd; i++) {
    const CTUI_WM_FILES_IX_ENTRY *entry = &note->add[i];
    ctui_buf_printf(&buf, "%s[", i ? "," : "");
    ixj_put_str(put_buf, &buf, entry->name);
    ctui_buf_printf(&buf, ",%lld,%lld,%u,%d]", entry->size, entry->mtime_ns,
                    entry->mode, entry->flags);
  }

  ctui_buf_printf(&buf, "],\"gone\":[");
  for (int i = 0; i < note->ngone; i++) {
    if (i) {
      ctui_buf_add(&buf, ",", 1);
    }

    ixj_put_str(put_buf, &buf, note->gone[i]);
  }

  ctui_buf_printf(&buf, "]}\n");
  append(changes, &buf);
  free(buf.s);
}

void ctui_wm_files_index_changes_xattrs(CTUI_WM_FILES_IX_CHANGES *changes,
                                        const char *path,
                                        const CTUI_WM_FILES_XATTRS *x) {
  if (!changes || keep_file(changes, path, x) != 0) {
    return;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"file\":");
  ixj_put_str(put_buf, &buf, path);
  ctui_buf_printf(&buf, ",\"tags\":");
  ixj_put_str(put_buf, &buf, x->tags);
  ctui_buf_printf(&buf, ",\"rating\":%d,\"comment\":", x->rating);
  ixj_put_str(put_buf, &buf, x->comment);
  ctui_buf_printf(&buf, "}\n");
  append(changes, &buf);
  free(buf.s);
}

const char *
ctui_wm_files_index_changes_file(const CTUI_WM_FILES_IX_CHANGES *changes, int i,
                                 const CTUI_WM_FILES_XATTRS **x) {
  if (!changes || i < 0 || i >= changes->nfiles) {
    return NULL;
  }

  *x = &changes->files[i].x;
  return changes->files[i].path;
}

int ctui_wm_files_index_changes_count(const CTUI_WM_FILES_IX_CHANGES *changes) {
  return changes ? changes->dirs : 0;
}

void ctui_wm_files_index_changes_close(CTUI_WM_FILES_IX_CHANGES *changes) {
  if (!changes) {
    return;
  }

  for (unsigned i = 0; changes->seen && i <= changes->mask; i++) {
    free(changes->seen[i].block);
  }

  for (int i = 0; i < changes->nfiles; i++) {
    free(changes->files[i].path);
  }

  free(changes->files);
  free(changes->seen);
  free(changes);
}

int ctui_wm_files_index_stale(const char *index) {
  char default_path[PATH_MAX];
  char err[256];

  if (!index) {
    if (ctui_wm_files_index_path(default_path, sizeof default_path) != 0) {
      return -1;
    }

    index = default_path;
  }

  CTUI_WM_FILES_INDEX *files_index =
      ctui_wm_files_index_open(index, err, sizeof err);
  if (!files_index) {
    return -1;
  }

  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(files_index, &in);
  ctui_wm_files_index_close(files_index);
  CTUI_WM_FILES_IX_CHANGES *changes = ctui_wm_files_index_changes_open(index);
  int count = ctui_wm_files_index_changes_count(changes);
  ctui_wm_files_index_changes_close(changes);
  int over = in.dirs / CTUI_WM_FILES_IX_STALE_SHARE;

  return count > (over > 256 ? over : 256);
}
