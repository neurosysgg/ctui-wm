/* plugins/meta's records kept between searches (metacache.h) */
/* st_mtim, flock(), O_CLOEXEC are POSIX / BSD */
#define _GNU_SOURCE

#include "metacache.h"

#include "fields.h"

#include "json/buf.h"
#include "json/json.h"
#include "json/record.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

#define MAGIC "ctui-files-meta"
/* a cache bigger than this is started afresh (the drive's: ~20 MB) */
#define CACHE_MAX (512LL << 20)

/* a line's key: what a lookup compares */
typedef struct {
  const char *path;
  long long size, mtime_ns;
  int has_size, has_mtime;
} KEY;

typedef struct {
  const char *path; /* in keys */
  size_t plen;
  long long size, mtime_ns;
  size_t off, len; /* its line in text */
} ENTRY;

/* a line read whole: its kind and meta's values (a flag as JSON's bool,
 * moved into its value after) */
typedef struct {
  const char *kind;
  CTUI_QUERY_VALUE v[CTUI_WM_FILES_FIELDS_MAX];
  int flag[CTUI_WM_FILES_FIELDS_MAX];
} FULL;

typedef struct {
  long long magic, version, nfields;
  int has_magic, has_version, has_nfields;
} HEAD;

struct CTUI_WM_FILES_CACHE {
  const CTUI_WM_META_OPS *meta;
  char path[PATH_MAX], cwd[PATH_MAX];
  int fd;
  char *text; /* the file as read */
  size_t text_n;
  ENTRY *e;
  int n, cap;
  int *slot; /* an entry's index + 1, 0 empty */
  unsigned mask;
  long long lines;    /* data lines in text */
  long long replaced; /* lines written over an entry there */
  CTUI_JSON_ARENA keys, scratch;
  CTUI_JSON_REC *keyrec, *fullrec, *headrec;
  FULL full;
  CTUI_WM_META_REC rec;
  CTUI_WM_FILES_CACHE_STATS st;
};

int ctui_wm_files_cache_path(char *out, size_t cap) {
  const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
  int n = xdg && *xdg ? snprintf(out, cap, "%s/ctui-files/meta.ndjson", xdg)
          : home && *home
              ? snprintf(out, cap, "%s/.cache/ctui-files/meta.ndjson", home)
              : -1;
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

static unsigned hash(const char *s, size_t n) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ (unsigned char)s[i]) * 16777619u;
  }
  return h;
}

static int find(const CTUI_WM_FILES_CACHE *c, const char *p, size_t n) {
  if (!c->slot) {
    return -1;
  }
  for (unsigned h = hash(p, n) & c->mask; c->slot[h]; h = (h + 1) & c->mask) {
    const ENTRY *e = &c->e[c->slot[h] - 1];
    if (e->plen == n && !memcmp(e->path, p, n)) {
      return c->slot[h] - 1;
    }
  }
  return -1;
}

static int rehash(CTUI_WM_FILES_CACHE *c, unsigned slots) {
  int *s = calloc(slots, sizeof *s);
  if (!s) {
    return -1;
  }
  free(c->slot);
  c->slot = s;
  c->mask = slots - 1;
  for (int i = 0; i < c->n; i++) {
    unsigned h = hash(c->e[i].path, c->e[i].plen) & c->mask;
    while (s[h]) {
      h = (h + 1) & c->mask;
    }
    s[h] = i + 1;
  }
  return 0;
}

/* a line's entry: a new one, or the older one of its path replaced */
static void index_line(CTUI_WM_FILES_CACHE *c, size_t off, size_t len) {
  KEY k = {0};
  ctui_json_arena_reset(&c->scratch);
  if (ctui_json_rec_read(c->keyrec, c->text + off, len, &k, &c->scratch) != 0 ||
      !k.path || !k.has_size || !k.has_mtime) {
    return;
  }
  c->lines++;
  size_t pl = strlen(k.path);
  int i = find(c, k.path, pl);
  if (i < 0) {
    if (c->n == c->cap) {
      int cap = c->cap ? c->cap * 2 : 1024;
      ENTRY *g = realloc(c->e, sizeof *g * (size_t)cap);
      if (!g) {
        return;
      }
      c->e = g;
      c->cap = cap;
    }
    char *p = ctui_json_arena_alloc(&c->keys, pl + 1);
    if (!p) {
      return;
    }
    memcpy(p, k.path, pl + 1);
    i = c->n++;
    c->e[i].path = p;
    c->e[i].plen = pl;
    if ((unsigned)c->n * 2 > c->mask + 1 || !c->slot) {
      unsigned slots = c->slot ? (c->mask + 1) * 2 : 2048;
      if (rehash(c, slots) != 0) {
        c->n--;
        return;
      }
    } else {
      unsigned h = hash(p, pl) & c->mask;
      while (c->slot[h]) {
        h = (h + 1) & c->mask;
      }
      c->slot[h] = i + 1;
    }
  }
  c->e[i].size = k.size;
  c->e[i].mtime_ns = k.mtime_ns;
  c->e[i].off = off;
  c->e[i].len = len;
}

/* the file read (from fd's start) and indexed: 0, or -1 when it isn't
 * this meta's (another version, broken, too big) */
static int load(CTUI_WM_FILES_CACHE *c) {
  struct stat st;
  if (fstat(c->fd, &st) != 0 || st.st_size > CACHE_MAX) {
    return -1;
  }
  free(c->text);
  c->text = malloc((size_t)st.st_size + 1);
  if (!c->text) {
    return -1;
  }
  size_t got = 0;
  while (got < (size_t)st.st_size) {
    ssize_t k =
        pread(c->fd, c->text + got, (size_t)st.st_size - got, (off_t)got);
    if (k <= 0) {
      break;
    }
    got += (size_t)k;
  }
  c->text_n = got;
  c->text[got] = '\0';
  c->n = 0;
  c->lines = 0;
  if (c->slot) {
    memset(c->slot, 0, sizeof *c->slot * (c->mask + 1));
  }
  ctui_json_arena_reset(&c->keys);
  const char *nl = memchr(c->text, '\n', got);
  HEAD h = {0};
  if (!nl ||
      ctui_json_rec_read(c->headrec, c->text, (size_t)(nl - c->text), &h,
                         &c->scratch) != 0 ||
      !h.has_magic || h.magic != 1 || !h.has_version ||
      h.version != c->meta->version || !h.has_nfields ||
      h.nfields != c->meta->nfields) {
    return -1;
  }
  for (size_t at = (size_t)(nl - c->text) + 1; at < got;) {
    const char *e = memchr(c->text + at, '\n', got - at);
    if (!e) {
      break; /* a line cut short (a write under way): left */
    }
    size_t len = (size_t)(e - c->text) - at;
    if (len) {
      index_line(c, at, len);
    }
    at += len + 1;
  }
  return 0;
}

/* the file emptied down to its header */
static int restart(CTUI_WM_FILES_CACHE *c) {
  char h[128];
  int n = snprintf(h, sizeof h, "{\"%s\":1,\"version\":%d,\"fields\":%d}\n",
                   MAGIC, c->meta->version, c->meta->nfields);
  if (ftruncate(c->fd, 0) != 0 || write(c->fd, h, (size_t)n) != n) {
    return -1;
  }
  c->n = 0;
  c->lines = 0;
  c->text_n = 0;
  if (c->slot) {
    memset(c->slot, 0, sizeof *c->slot * (c->mask + 1));
  }
  return 0;
}

static int mkdirs(const char *file) {
  char d[PATH_MAX];
  snprintf(d, sizeof d, "%s", file);
  for (char *p = d + 1; *p; p++) {
    if (*p == '/') {
      *p = '\0';
      if (mkdir(d, 0755) != 0 && errno != EEXIST) {
        return -1;
      }
      *p = '/';
    }
  }
  return 0;
}

CTUI_WM_FILES_CACHE *ctui_wm_files_cache_open(const CTUI_WM_META_OPS *meta,
                                              const char *path) {
  if (!meta || meta->nfields > CTUI_WM_FILES_FIELDS_MAX) {
    return NULL;
  }
  CTUI_WM_FILES_CACHE *c = calloc(1, sizeof *c);
  if (!c) {
    return NULL;
  }
  c->meta = meta;
  c->fd = -1;
  if (path) {
    snprintf(c->path, sizeof c->path, "%s", path);
  } else if (ctui_wm_files_cache_path(c->path, sizeof c->path) != 0) {
    free(c);
    return NULL;
  }
  if (!getcwd(c->cwd, sizeof c->cwd)) {
    c->cwd[0] = '\0';
  }
  static const CTUI_JSON_REC_FIELD KEYS[] = {
      {"path", CTUI_JSON_REC_STR, offsetof(KEY, path), -1},
      {"size", CTUI_JSON_REC_LLONG, offsetof(KEY, size),
       offsetof(KEY, has_size)},
      {"mtime_ns", CTUI_JSON_REC_LLONG, offsetof(KEY, mtime_ns),
       offsetof(KEY, has_mtime)},
  };
  static const CTUI_JSON_REC_FIELD HEADS[] = {
      {MAGIC, CTUI_JSON_REC_LLONG, offsetof(HEAD, magic),
       offsetof(HEAD, has_magic)},
      {"version", CTUI_JSON_REC_LLONG, offsetof(HEAD, version),
       offsetof(HEAD, has_version)},
      {"fields", CTUI_JSON_REC_LLONG, offsetof(HEAD, nfields),
       offsetof(HEAD, has_nfields)},
  };
  CTUI_JSON_REC_FIELD full[CTUI_WM_FILES_FIELDS_MAX + 1];
  full[0] = (CTUI_JSON_REC_FIELD){"kind", CTUI_JSON_REC_STR,
                                  offsetof(FULL, kind), -1};
  for (int i = 0; i < meta->nfields; i++) {
    size_t v = offsetof(FULL, v) + sizeof(CTUI_QUERY_VALUE) * (size_t)i;
    long has = (long)(v + offsetof(CTUI_QUERY_VALUE, has));
    CTUI_QUERY_KIND k = meta->fields[i].kind;
    full[i + 1] =
        k == CTUI_QUERY_TEXT
            ? (CTUI_JSON_REC_FIELD){meta->fields[i].name, CTUI_JSON_REC_STR,
                                    v + offsetof(CTUI_QUERY_VALUE, s), has}
        : k == CTUI_QUERY_FLAG
            ? (CTUI_JSON_REC_FIELD){meta->fields[i].name, CTUI_JSON_REC_BOOL,
                                    offsetof(FULL, flag) +
                                        sizeof(int) * (size_t)i,
                                    has}
            : (CTUI_JSON_REC_FIELD){meta->fields[i].name, CTUI_JSON_REC_LLONG,
                                    v + offsetof(CTUI_QUERY_VALUE, n), has};
  }
  c->keyrec = ctui_json_rec_new(KEYS, 3);
  c->headrec = ctui_json_rec_new(HEADS, 3);
  c->fullrec = ctui_json_rec_new(full, meta->nfields + 1);
  if (!c->keyrec || !c->headrec || !c->fullrec || mkdirs(c->path) != 0 ||
      (c->fd = open(c->path, O_RDWR | O_CREAT | O_APPEND | O_CLOEXEC, 0644)) <
          0 ||
      (load(c) != 0 && restart(c) != 0)) {
    ctui_logf(E_WRN, "[CTUI_WM:FILES] - no fields cache at %s: %s @ tick %d\n",
              c->path, strerror(errno), ctui_tick_advance());
    ctui_wm_files_cache_close(c);
    return NULL;
  }
  /* a line cut short by a writer that died: ended, so the next line
   * isn't glued to it */
  if (c->text_n && c->text[c->text_n - 1] != '\n' &&
      write(c->fd, "\n", 1) != 1) {
    ctui_logf(E_DBG, "[CTUI_WM:FILES] - fields cache: %s @ tick %d\n",
              strerror(errno), ctui_tick_advance());
  }
  return c;
}

/* p made absolute (from the cwd) into out: its length, 0 if too long */
static size_t absolute(const CTUI_WM_FILES_CACHE *c, const char *p, char *out,
                       size_t cap) {
  int n = p[0] == '/' ? snprintf(out, cap, "%s", p)
                      : snprintf(out, cap, "%s/%s", c->cwd,
                                 p[0] == '.' && p[1] == '/' ? p + 2 : p);
  return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

static long long mtime_ns(const struct stat *st) {
  return (long long)st->st_mtim.tv_sec * 1000000000LL + st->st_mtim.tv_nsec;
}

int ctui_wm_files_cache_get(CTUI_WM_FILES_CACHE *c, const char *path,
                            const struct stat *st,
                            const CTUI_WM_META_REC **out) {
  char abs[PATH_MAX];
  size_t n = absolute(c, path, abs, sizeof abs);
  int i = n ? find(c, abs, n) : -1;
  *out = NULL;
  if (i < 0 || c->e[i].size != (long long)st->st_size ||
      c->e[i].mtime_ns != mtime_ns(st)) {
    c->st.misses++;
    return 0;
  }
  ctui_json_arena_reset(&c->scratch);
  memset(&c->full, 0, sizeof c->full);
  if (ctui_json_rec_read(c->fullrec, c->text + c->e[i].off, c->e[i].len,
                         &c->full, &c->scratch) != 0) {
    c->st.misses++;
    return 0;
  }
  c->st.hits++;
  if (!c->full.kind) {
    return 1; /* meta couldn't read it */
  }
  for (int f = 0; f < c->meta->nfields; f++) {
    if (c->meta->fields[f].kind == CTUI_QUERY_FLAG && c->full.v[f].has) {
      c->full.v[f].n = c->full.flag[f];
    }
  }
  memset(&c->rec, 0, sizeof c->rec);
  c->rec.kind = c->full.kind;
  c->rec.v = c->full.v;
  *out = &c->rec;
  return 1;
}

void ctui_wm_files_cache_put(CTUI_WM_FILES_CACHE *c, const char *path,
                             const struct stat *st, const CTUI_WM_META_REC *r) {
  char abs[PATH_MAX];
  size_t n = absolute(c, path, abs, sizeof abs);
  if (!n) {
    return;
  }
  c->replaced += find(c, abs, n) >= 0;
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"path\":");
  ctui_json_quote(&b, abs);
  ctui_buf_printf(&b, ",\"size\":%lld,\"mtime_ns\":%lld",
                  (long long)st->st_size, mtime_ns(st));
  if (r && r->kind) {
    ctui_buf_printf(&b, ",\"kind\":");
    ctui_json_quote(&b, r->kind);
    for (int f = 0; f < c->meta->nfields; f++) {
      const CTUI_QUERY_VALUE *v = &r->v[f];
      CTUI_QUERY_KIND k = c->meta->fields[f].kind;
      if (!v->has || (k == CTUI_QUERY_TEXT && (!v->s || !*v->s))) {
        continue;
      }
      ctui_buf_printf(&b, ",\"%s\":", c->meta->fields[f].name);
      if (k == CTUI_QUERY_TEXT) {
        ctui_json_quote(&b, v->s);
      } else if (k == CTUI_QUERY_FLAG) {
        ctui_buf_printf(&b, "%s", v->n ? "true" : "false");
      } else {
        ctui_buf_printf(&b, "%lld", v->n);
      }
    }
  }
  ctui_buf_printf(&b, "}\n");
  /* one write: O_APPEND keeps a line whole against another search's */
  if (b.s && write(c->fd, b.s, b.len) == (ssize_t)b.len) {
    c->st.written++;
  }
  free(b.s);
}

void ctui_wm_files_cache_stats(const CTUI_WM_FILES_CACHE *c,
                               CTUI_WM_FILES_CACHE_STATS *st) {
  *st = c->st;
  st->lines = c->lines;
}

/* the file rewritten with only its newest lines for files still there,
 * under an exclusive lock (another compacting one: left to it) */
static void compact(CTUI_WM_FILES_CACHE *c) {
  if (flock(c->fd, LOCK_EX | LOCK_NB) != 0) {
    return;
  }
  /* what's there now, other searches' lines included */
  if (load(c) != 0) {
    flock(c->fd, LOCK_UN);
    return;
  }
  char tmp[PATH_MAX + 32];
  snprintf(tmp, sizeof tmp, "%s.%ld.tmp", c->path, (long)getpid());
  FILE *f = fopen(tmp, "we");
  if (!f) {
    flock(c->fd, LOCK_UN);
    return;
  }
  fprintf(f, "{\"%s\":1,\"version\":%d,\"fields\":%d}\n", MAGIC,
          c->meta->version, c->meta->nfields);
  long long kept = 0;
  for (int i = 0; i < c->n; i++) {
    struct stat st;
    if (stat(c->e[i].path, &st) != 0) {
      continue; /* gone */
    }
    fwrite(c->text + c->e[i].off, 1, c->e[i].len, f);
    fputc('\n', f);
    kept++;
  }
  if (fclose(f) == 0 && rename(tmp, c->path) == 0) {
    ctui_logf(E_INF,
              "[CTUI_WM:FILES] - fields cache compacted: %lld lines -> %lld "
              "@ tick %d\n",
              c->lines, kept, ctui_tick_advance());
  } else {
    unlink(tmp);
  }
  flock(c->fd, LOCK_UN);
}

void ctui_wm_files_cache_close(CTUI_WM_FILES_CACHE *c) {
  if (!c) {
    return;
  }
  /* superseded lines: what updates left behind (this search's lines
   * replacing old ones count too) */
  long long dead = c->lines - c->n + c->replaced;
  if (c->fd >= 0 && c->keyrec && dead > 1024 && dead > (c->n + 3) / 4) {
    compact(c);
  }
  if (c->fd >= 0) {
    close(c->fd);
  }
  free(c->text);
  free(c->e);
  free(c->slot);
  ctui_json_arena_free(&c->keys);
  ctui_json_arena_free(&c->scratch);
  ctui_json_rec_free(c->keyrec);
  ctui_json_rec_free(c->fullrec);
  ctui_json_rec_free(c->headrec);
  free(c);
}
