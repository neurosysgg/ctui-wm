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
  const char *xdg = getenv("XDG_CACHE_HOME");
  const char *home = getenv("HOME");
  int written =
      xdg && *xdg ? snprintf(out, cap, "%s/ctui-files/meta.ndjson", xdg)
      : home && *home
          ? snprintf(out, cap, "%s/.cache/ctui-files/meta.ndjson", home)
          : -1;

  return written > 0 && (size_t)written < cap ? 0 : -1;
}

static unsigned hash(const char *text, size_t len) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < len; i++) {
    h = (h ^ (unsigned char)text[i]) * 16777619u;
  }

  return h;
}

static int find(const CTUI_WM_FILES_CACHE *cache, const char *cur, size_t len) {
  if (!cache->slot) {
    return -1;
  }

  for (unsigned h = hash(cur, len) & cache->mask; cache->slot[h];
       h = (h + 1) & cache->mask) {
    const ENTRY *entry = &cache->e[cache->slot[h] - 1];
    if (entry->plen == len && !memcmp(entry->path, cur, len)) {
      return cache->slot[h] - 1;
    }
  }

  return -1;
}

static int rehash(CTUI_WM_FILES_CACHE *cache, unsigned slots) {
  int *slot_table = calloc(slots, sizeof *slot_table);
  if (!slot_table) {
    return -1;
  }

  free(cache->slot);
  cache->slot = slot_table;
  cache->mask = slots - 1;

  for (int i = 0; i < cache->n; i++) {
    unsigned h = hash(cache->e[i].path, cache->e[i].plen) & cache->mask;
    while (slot_table[h]) {
      h = (h + 1) & cache->mask;
    }

    slot_table[h] = i + 1;
  }

  return 0;
}

/* a line's entry: a new one, or the older one of its path replaced */
static void index_line(CTUI_WM_FILES_CACHE *cache, size_t off, size_t len) {
  KEY key = {0};
  ctui_json_arena_reset(&cache->scratch);

  if (ctui_json_rec_read(cache->keyrec, cache->text + off, len, &key,
                         &cache->scratch) != 0 ||
      !key.path || !key.has_size || !key.has_mtime) {
    return;
  }

  cache->lines++;
  size_t text_len = strlen(key.path);
  int i = find(cache, key.path, text_len);

  if (i < 0) {
    if (cache->n == cache->cap) {
      int cap = cache->cap ? cache->cap * 2 : 1024;
      ENTRY *entry = realloc(cache->e, sizeof *entry * (size_t)cap);

      if (!entry) {
        return;
      }

      cache->e = entry;
      cache->cap = cap;
    }

    char *cur = ctui_json_arena_alloc(&cache->keys, text_len + 1);
    if (!cur) {
      return;
    }

    memcpy(cur, key.path, text_len + 1);
    i = cache->n++;
    cache->e[i].path = cur;
    cache->e[i].plen = text_len;

    if ((unsigned)cache->n * 2 > cache->mask + 1 || !cache->slot) {
      unsigned slots = cache->slot ? (cache->mask + 1) * 2 : 2048;
      if (rehash(cache, slots) != 0) {
        cache->n--;
        return;
      }
    }

    else {
      unsigned h = hash(cur, text_len) & cache->mask;
      while (cache->slot[h]) {
        h = (h + 1) & cache->mask;
      }

      cache->slot[h] = i + 1;
    }
  }

  cache->e[i].size = key.size;
  cache->e[i].mtime_ns = key.mtime_ns;
  cache->e[i].off = off;
  cache->e[i].len = len;
}

/* the file read (from fd's start) and indexed: 0, or -1 when it isn't
 * this meta's (another version, broken, too big) */
static int load(CTUI_WM_FILES_CACHE *cache) {
  struct stat file_info;
  if (fstat(cache->fd, &file_info) != 0 || file_info.st_size > CACHE_MAX) {
    return -1;
  }

  free(cache->text);
  cache->text = malloc((size_t)file_info.st_size + 1);

  if (!cache->text) {
    return -1;
  }

  size_t got = 0;
  while (got < (size_t)file_info.st_size) {
    ssize_t got_len = pread(cache->fd, cache->text + got,
                            (size_t)file_info.st_size - got, (off_t)got);
    if (got_len <= 0) {
      break;
    }

    got += (size_t)got_len;
  }

  cache->text_n = got;
  cache->text[got] = '\0';
  cache->n = 0;
  cache->lines = 0;

  if (cache->slot) {
    memset(cache->slot, 0, sizeof *cache->slot * (cache->mask + 1));
  }

  ctui_json_arena_reset(&cache->keys);
  const char *newline = memchr(cache->text, '\n', got);
  HEAD h = {0};

  if (!newline ||
      ctui_json_rec_read(cache->headrec, cache->text,
                         (size_t)(newline - cache->text), &h,
                         &cache->scratch) != 0 ||
      !h.has_magic || h.magic != 1 || !h.has_version ||
      h.version != cache->meta->version || !h.has_nfields ||
      h.nfields != cache->meta->nfields) {
    return -1;
  }

  for (size_t at = (size_t)(newline - cache->text) + 1; at < got;) {
    const char *end = memchr(cache->text + at, '\n', got - at);
    if (!end) {
      break; /* a line cut short (a write under way): left */
    }

    size_t len = (size_t)(end - cache->text) - at;
    if (len) {
      index_line(cache, at, len);
    }

    at += len + 1;
  }

  return 0;
}

/* the file emptied down to its header */
static int restart(CTUI_WM_FILES_CACHE *cache) {
  char h[128];
  int written =
      snprintf(h, sizeof h, "{\"%s\":1,\"version\":%d,\"fields\":%d}\n", MAGIC,
               cache->meta->version, cache->meta->nfields);

  if (ftruncate(cache->fd, 0) != 0 ||
      write(cache->fd, h, (size_t)written) != written) {
    return -1;
  }

  cache->n = 0;
  cache->lines = 0;
  cache->text_n = 0;

  if (cache->slot) {
    memset(cache->slot, 0, sizeof *cache->slot * (cache->mask + 1));
  }

  return 0;
}

static int mkdirs(const char *file) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s", file);

  for (char *cur = path + 1; *cur; cur++) {
    if (*cur == '/') {
      *cur = '\0';
      if (mkdir(path, 0755) != 0 && errno != EEXIST) {
        return -1;
      }

      *cur = '/';
    }
  }

  return 0;
}

CTUI_WM_FILES_CACHE *ctui_wm_files_cache_open(const CTUI_WM_META_OPS *meta,
                                              const char *path) {
  if (!meta || meta->nfields > CTUI_WM_FILES_FIELDS_MAX) {
    return NULL;
  }

  CTUI_WM_FILES_CACHE *cache = calloc(1, sizeof *cache);
  if (!cache) {
    return NULL;
  }

  cache->meta = meta;
  cache->fd = -1;

  if (path) {
    snprintf(cache->path, sizeof cache->path, "%s", path);
  }

  else if (ctui_wm_files_cache_path(cache->path, sizeof cache->path) != 0) {
    free(cache);
    return NULL;
  }

  if (!getcwd(cache->cwd, sizeof cache->cwd)) {
    cache->cwd[0] = '\0';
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
    size_t value_off = offsetof(FULL, v) + sizeof(CTUI_QUERY_VALUE) * (size_t)i;
    long has = (long)(value_off + offsetof(CTUI_QUERY_VALUE, has));
    CTUI_QUERY_KIND query_kind = meta->fields[i].kind;

    full[i + 1] =
        query_kind == CTUI_QUERY_TEXT
            ? (CTUI_JSON_REC_FIELD){meta->fields[i].name, CTUI_JSON_REC_STR,
                                    value_off + offsetof(CTUI_QUERY_VALUE, s),
                                    has}
        : query_kind == CTUI_QUERY_FLAG
            ? (CTUI_JSON_REC_FIELD){meta->fields[i].name, CTUI_JSON_REC_BOOL,
                                    offsetof(FULL, flag) +
                                        sizeof(int) * (size_t)i,
                                    has}
            : (CTUI_JSON_REC_FIELD){meta->fields[i].name, CTUI_JSON_REC_LLONG,
                                    value_off + offsetof(CTUI_QUERY_VALUE, n),
                                    has};
  }

  cache->keyrec = ctui_json_rec_new(KEYS, 3);
  cache->headrec = ctui_json_rec_new(HEADS, 3);
  cache->fullrec = ctui_json_rec_new(full, meta->nfields + 1);

  if (!cache->keyrec || !cache->headrec || !cache->fullrec ||
      mkdirs(cache->path) != 0 ||
      (cache->fd = open(cache->path, O_RDWR | O_CREAT | O_APPEND | O_CLOEXEC,
                        0644)) < 0 ||
      (load(cache) != 0 && restart(cache) != 0)) {
    ctui_logf(E_WRN, "[CTUI_WM:FILES] - no fields cache at %s: %s @ tick %d\n",
              cache->path, strerror(errno), ctui_tick_advance());
    ctui_wm_files_cache_close(cache);
    return NULL;
  }

  /* a line cut short by a writer that died: ended, so the next line
   * isn't glued to it */
  if (cache->text_n && cache->text[cache->text_n - 1] != '\n' &&
      write(cache->fd, "\n", 1) != 1) {
    ctui_logf(E_DBG, "[CTUI_WM:FILES] - fields cache: %s @ tick %d\n",
              strerror(errno), ctui_tick_advance());
  }

  return cache;
}

/* `cur` made absolute (from the cwd) into out: its length, 0 if too long */
static size_t absolute(const CTUI_WM_FILES_CACHE *cache, const char *cur,
                       char *out, size_t cap) {
  int written = cur[0] == '/'
                    ? snprintf(out, cap, "%s", cur)
                    : snprintf(out, cap, "%s/%s", cache->cwd,
                               cur[0] == '.' && cur[1] == '/' ? cur + 2 : cur);
  return written > 0 && (size_t)written < cap ? (size_t)written : 0;
}

static long long mtime_ns(const struct stat *file_info) {
  return (long long)file_info->st_mtim.tv_sec * 1000000000LL +
         file_info->st_mtim.tv_nsec;
}

int ctui_wm_files_cache_get(CTUI_WM_FILES_CACHE *cache, const char *path,
                            const struct stat *file_info,
                            const CTUI_WM_META_REC **out) {
  char abs[PATH_MAX];
  size_t abs_len = absolute(cache, path, abs, sizeof abs);
  int i = abs_len ? find(cache, abs, abs_len) : -1;

  *out = NULL;
  if (i < 0 || cache->e[i].size != (long long)file_info->st_size ||
      cache->e[i].mtime_ns != mtime_ns(file_info)) {
    cache->st.misses++;
    return 0;
  }

  ctui_json_arena_reset(&cache->scratch);
  memset(&cache->full, 0, sizeof cache->full);

  if (ctui_json_rec_read(cache->fullrec, cache->text + cache->e[i].off,
                         cache->e[i].len, &cache->full, &cache->scratch) != 0) {
    cache->st.misses++;
    return 0;
  }

  cache->st.hits++;
  if (!cache->full.kind) {
    return 1; /* meta couldn't read it */
  }

  for (int field = 0; field < cache->meta->nfields; field++) {
    if (cache->meta->fields[field].kind == CTUI_QUERY_FLAG &&
        cache->full.v[field].has) {
      cache->full.v[field].n = cache->full.flag[field];
    }
  }

  memset(&cache->rec, 0, sizeof cache->rec);
  cache->rec.kind = cache->full.kind;
  cache->rec.v = cache->full.v;
  *out = &cache->rec;

  return 1;
}

void ctui_wm_files_cache_put(CTUI_WM_FILES_CACHE *cache, const char *path,
                             const struct stat *file_info,
                             const CTUI_WM_META_REC *rec) {
  char abs[PATH_MAX];
  size_t size = absolute(cache, path, abs, sizeof abs);

  if (!size) {
    return;
  }

  cache->replaced += find(cache, abs, size) >= 0;
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf, "{\"path\":");
  ctui_json_quote(&buf, abs);
  ctui_buf_printf(&buf, ",\"size\":%lld,\"mtime_ns\":%lld",
                  (long long)file_info->st_size, mtime_ns(file_info));

  if (rec && rec->kind) {
    ctui_buf_printf(&buf, ",\"kind\":");
    ctui_json_quote(&buf, rec->kind);

    for (int field = 0; field < cache->meta->nfields; field++) {
      const CTUI_QUERY_VALUE *value = &rec->v[field];
      CTUI_QUERY_KIND query_kind = cache->meta->fields[field].kind;

      if (!value->has ||
          (query_kind == CTUI_QUERY_TEXT && (!value->s || !*value->s))) {
        continue;
      }

      ctui_buf_printf(&buf, ",\"%s\":", cache->meta->fields[field].name);
      if (query_kind == CTUI_QUERY_TEXT) {
        ctui_json_quote(&buf, value->s);
      }

      else if (query_kind == CTUI_QUERY_FLAG) {
        ctui_buf_printf(&buf, "%s", value->n ? "true" : "false");
      }

      else {
        ctui_buf_printf(&buf, "%lld", value->n);
      }
    }
  }

  ctui_buf_printf(&buf, "}\n");
  /* one write: O_APPEND keeps a line whole against another search's */
  if (buf.s && write(cache->fd, buf.s, buf.len) == (ssize_t)buf.len) {
    cache->st.written++;
  }

  free(buf.s);
}

void ctui_wm_files_cache_stats(const CTUI_WM_FILES_CACHE *cache,
                               CTUI_WM_FILES_CACHE_STATS *st) {
  *st = cache->st;
  st->lines = cache->lines;
}

/* the file rewritten with only its newest lines for files still there,
 * under an exclusive lock (another compacting one: left to it) */
static void compact(CTUI_WM_FILES_CACHE *cache) {
  if (flock(cache->fd, LOCK_EX | LOCK_NB) != 0) {
    return;
  }

  /* what's there now, other searches' lines included */
  if (load(cache) != 0) {
    flock(cache->fd, LOCK_UN);
    return;
  }

  char tmp[PATH_MAX + 32];
  snprintf(tmp, sizeof tmp, "%s.%ld.tmp", cache->path, (long)getpid());
  FILE *file = fopen(tmp, "we");

  if (!file) {
    flock(cache->fd, LOCK_UN);
    return;
  }

  fprintf(file, "{\"%s\":1,\"version\":%d,\"fields\":%d}\n", MAGIC,
          cache->meta->version, cache->meta->nfields);
  long long kept = 0;

  for (int i = 0; i < cache->n; i++) {
    struct stat file_info;
    if (stat(cache->e[i].path, &file_info) != 0) {
      continue; /* gone */
    }

    fwrite(cache->text + cache->e[i].off, 1, cache->e[i].len, file);
    fputc('\n', file);
    kept++;
  }

  if (fclose(file) == 0 && rename(tmp, cache->path) == 0) {
    ctui_logf(E_INF,
              "[CTUI_WM:FILES] - fields cache compacted: %lld lines -> %lld "
              "@ tick %d\n",
              cache->lines, kept, ctui_tick_advance());
  }

  else {
    unlink(tmp);
  }

  flock(cache->fd, LOCK_UN);
}

void ctui_wm_files_cache_close(CTUI_WM_FILES_CACHE *cache) {
  if (!cache) {
    return;
  }

  /* superseded lines: what updates left behind (this search's lines
   * replacing old ones count too) */
  long long dead = cache->lines - cache->n + cache->replaced;
  if (cache->fd >= 0 && cache->keyrec && dead > 1024 &&
      dead > (cache->n + 3) / 4) {
    compact(cache);
  }

  if (cache->fd >= 0) {
    close(cache->fd);
  }

  free(cache->text);
  free(cache->e);
  free(cache->slot);
  ctui_json_arena_free(&cache->keys);
  ctui_json_arena_free(&cache->scratch);
  ctui_json_rec_free(cache->keyrec);
  ctui_json_rec_free(cache->fullrec);
  ctui_json_rec_free(cache->headrec);
  free(cache);
}
