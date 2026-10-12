/* ctui-files' index of chosen folders: reading it (fileindex.h) */
/* O_CLOEXEC is POSIX */
#define _GNU_SOURCE

#include "fileindex.h"

#include "json/json.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* an index bigger than this isn't read (the drive's: ~90 MB) */
#define INDEX_MAX (2LL << 30)
/* a name or a meta text: what a section's string may decode to */
#define TEXT_MAX 65536

static long long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int ctui_wm_files_index_path(char *out, size_t cap) {
  const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
  int n = xdg && *xdg ? snprintf(out, cap, "%s/ctui-files/index.json", xdg)
          : home && *home
              ? snprintf(out, cap, "%s/.cache/ctui-files/index.json", home)
              : -1;
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

static int grow(void *pp, int *cap, int need, size_t size) {
  if (need <= *cap) {
    return 0;
  }
  int c = *cap ? *cap : 256;
  while (c < need) {
    c *= 2;
  }
  void *g = realloc(*(void **)pp, (size_t)c * size);
  if (!g) {
    return -1;
  }
  *(void **)pp = g;
  *cap = c;
  return 0;
}

/* --- reading --- */

typedef struct {
  char *name;
  size_t off, len;
  int state; /* 0 unread, 1 read, -1 broken */
  long long *dense;
  int *ids;
  int n;
  long long *num;
  char **str;
  char *strbuf;
} SECTION;

struct CTUI_WM_FILES_INDEX {
  char path[PATH_MAX];
  const char *map;
  size_t len;
  CTUI_WM_FILES_IX_INFO info;
  SECTION *sec;
  int nsec;
  int dirstate, tables; /* the folders, all the tables: 0 unread, 1 read,
                         * -1 broken */
  CTUI_WM_FILES_IX_DIR *dirs;
  char *dirnames;
  int *fdir;
  /* a file's name: into the map where it has no escape, else into names
   * (decoded); not NUL-terminated */
  const char **fname;
  uint32_t *flen;
  char *names;
};

/* a cursor over a section's text */
typedef struct {
  const char *p, *end;
} CUR;

static void ws(CUR *c) {
  while (c->p < c->end &&
         (*c->p == ' ' || *c->p == '\n' || *c->p == '\t' || *c->p == '\r')) {
    c->p++;
  }
}

static int expect(CUR *c, char ch) {
  ws(c);
  if (c->p < c->end && *c->p == ch) {
    c->p++;
    return 1;
  }
  return 0;
}

/* an integer: 0, or -1 */
static int num(CUR *c, long long *out) {
  const char *p = c->p, *end = c->end;
  while (p < end && (*p == ' ' || *p == '\n' || *p == '\t' || *p == '\r')) {
    p++;
  }
  int neg = p < end && *p == '-';
  p += neg;
  const char *digits = p;
  unsigned long long v = 0;
  /* 19 digits always fit in an unsigned long long */
  while (p < end && (unsigned)(*p - '0') <= 9 && p - digits < 19) {
    v = v * 10 + (unsigned)(*p - '0');
    p++;
  }
  if (p == digits || (p < end && (unsigned)(*p - '0') <= 9) ||
      v > (unsigned long long)LLONG_MAX) {
    return -1;
  }
  c->p = p;
  *out = neg ? -(long long)v : (long long)v;
  return 0;
}

static int hex4(const char *p, const char *end, unsigned *out) {
  if (end - p < 4) {
    return -1;
  }
  unsigned v = 0;
  for (int i = 0; i < 4; i++) {
    char h = p[i];
    int d = h >= '0' && h <= '9'   ? h - '0'
            : h >= 'a' && h <= 'f' ? h - 'a' + 10
            : h >= 'A' && h <= 'F' ? h - 'A' + 10
                                   : -1;
    if (d < 0) {
      return -1;
    }
    v = v * 16 + (unsigned)d;
  }
  *out = v;
  return 0;
}

static size_t put_utf8(char *o, unsigned cp) {
  if (cp < 0x80) {
    o[0] = (char)cp;
    return 1;
  }
  if (cp < 0x800) {
    o[0] = (char)(0xc0 | cp >> 6);
    o[1] = (char)(0x80 | (cp & 0x3f));
    return 2;
  }
  if (cp < 0x10000) {
    o[0] = (char)(0xe0 | cp >> 12);
    o[1] = (char)(0x80 | (cp >> 6 & 0x3f));
    o[2] = (char)(0x80 | (cp & 0x3f));
    return 3;
  }
  o[0] = (char)(0xf0 | cp >> 18);
  o[1] = (char)(0x80 | (cp >> 12 & 0x3f));
  o[2] = (char)(0x80 | (cp >> 6 & 0x3f));
  o[3] = (char)(0x80 | (cp & 0x3f));
  return 4;
}

/* a string decoded into o (room: as long as its text, which it never
 * outgrows), NUL-terminated: its length, or -1 (a NUL in it, broken) */
static long str(CUR *c, char *o) {
  ws(c);
  if (c->p >= c->end || *c->p != '"') {
    return -1;
  }
  const char *p = c->p + 1;
  size_t n = 0;
  while (p < c->end && *p != '"') {
    unsigned char ch = (unsigned char)*p;
    if (ch < 0x20) {
      return -1;
    }
    if (ch != '\\') {
      /* the run up to the next quote, escape or control byte at once */
      const char *run = p;
      while (p < c->end && *p != '"' && *p != '\\' &&
             (unsigned char)*p >= 0x20) {
        p++;
      }
      memcpy(o + n, run, (size_t)(p - run));
      n += (size_t)(p - run);
      continue;
    }
    if (++p >= c->end) {
      return -1;
    }
    char e = *p++;
    unsigned cp;
    switch (e) {
    case '"':
    case '\\':
    case '/':
      o[n++] = e;
      break;
    case 'b':
      o[n++] = '\b';
      break;
    case 'f':
      o[n++] = '\f';
      break;
    case 'n':
      o[n++] = '\n';
      break;
    case 'r':
      o[n++] = '\r';
      break;
    case 't':
      o[n++] = '\t';
      break;
    case 'u':
      if (hex4(p, c->end, &cp) != 0 || cp == 0) {
        return -1;
      }
      p += 4;
      if (cp >= 0xd800 && cp <= 0xdbff) {
        unsigned lo;
        if (c->end - p < 6 || p[0] != '\\' || p[1] != 'u' ||
            hex4(p + 2, c->end, &lo) != 0 || lo < 0xdc00 || lo > 0xdfff) {
          return -1;
        }
        p += 6;
        cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
      } else if (cp >= 0xdc80 && cp <= 0xdcff) {
        o[n++] = (char)(cp & 0xff); /* a byte that wasn't UTF-8 */
        break;
      } else if (cp >= 0xdc00 && cp <= 0xdfff) {
        return -1;
      }
      n += put_utf8(o + n, cp);
      break;
    default:
      return -1;
    }
  }
  if (p >= c->end || n >= TEXT_MAX) {
    return -1;
  }
  c->p = p + 1;
  o[n] = '\0';
  return (long)n;
}

/* a string as it stands in the map when it has no escape (*at into the
 * map), else decoded into o (*at = o, NUL-terminated): its length, or -1 */
static long raw_str(CUR *c, char *o, const char **at) {
  ws(c);
  if (c->p >= c->end || *c->p != '"') {
    return -1;
  }
  const char *p = c->p + 1;
  while (p < c->end && *p != '"' && *p != '\\' && (unsigned char)*p >= 0x20) {
    p++;
  }
  if (p < c->end && *p == '"' && p - (c->p + 1) < TEXT_MAX) {
    *at = c->p + 1;
    long n = (long)(p - *at);
    c->p = p + 1;
    return n;
  }
  *at = o;
  return str(c, o);
}

/* the next element of an array: 1 there's one, 0 the array ended, -1
 * broken. first: none read yet */
static int next(CUR *c, int first) {
  ws(c);
  if (c->p < c->end && *c->p == ']') {
    c->p++;
    return 0;
  }
  return first || expect(c, ',') ? 1 : -1;
}

static int at_end(CUR *c) {
  ws(c);
  return c->p == c->end;
}

CTUI_WM_FILES_INDEX *ctui_wm_files_index_open(const char *path, char *err,
                                              size_t cap) {
  char def[PATH_MAX];
  if (!path) {
    if (ctui_wm_files_index_path(def, sizeof def) != 0) {
      snprintf(err, cap, "no $XDG_CACHE_HOME or $HOME");
      return NULL;
    }
    path = def;
  }
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  struct stat st;
  if (fd < 0 || fstat(fd, &st) != 0) {
    snprintf(err, cap, "%s: %s", path, strerror(errno));
    if (fd >= 0) {
      close(fd);
    }
    return NULL;
  }
  if (st.st_size < 2 || st.st_size > INDEX_MAX) {
    snprintf(err, cap, "%s: not an index", path);
    close(fd);
    return NULL;
  }
  const char *map =
      mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);
  if (map == MAP_FAILED) {
    snprintf(err, cap, "%s: %s", path, strerror(errno));
    return NULL;
  }
  CTUI_WM_FILES_INDEX *ix = calloc(1, sizeof *ix);
  if (!ix) {
    munmap((void *)map, (size_t)st.st_size);
    snprintf(err, cap, "out of memory");
    return NULL;
  }
  ix->map = map;
  ix->len = (size_t)st.st_size;
  snprintf(ix->path, sizeof ix->path, "%s", path);
  ix->info.bytes = (long long)st.st_size;
  /* the header: the first line, its object left open (the sections
   * follow it), closed here to be parsed */
  const char *nl = memchr(map, '\n', ix->len);
  char *head = NULL;
  CTUI_JSON *j = NULL;
  if (nl && (size_t)(nl - map) < (1u << 20)) {
    size_t n = (size_t)(nl - map);
    head = malloc(n + 2);
    if (head) {
      memcpy(head, map, n);
      head[n] = '}';
      head[n + 1] = '\0';
      char jerr[64];
      j = ctui_json_parse(head, jerr, sizeof jerr);
    }
  }
  free(head);
  const CTUI_JSON *at = ctui_json_get(j, "at");
  const CTUI_JSON *count = ctui_json_get(j, "count");
  const CTUI_JSON *meta = ctui_json_get(j, "meta");
  int ok = j &&
           ctui_json_llong(ctui_json_get(j, CTUI_WM_FILES_IX_MAGIC), 0) == 1 &&
           at && at->type == CTUI_JSON_OBJECT && count;
  if (ok) {
    ix->info.built = ctui_json_llong(ctui_json_get(j, "built"), 0);
    long long d = ctui_json_llong(ctui_json_get(count, "dirs"), -1);
    long long f = ctui_json_llong(ctui_json_get(count, "files"), -1);
    ok = d >= 0 && f >= 0 && d <= INT_MAX && f <= INT_MAX &&
         (size_t)f <= ix->len;
    ix->info.dirs = (int)d;
    ix->info.files = (int)f;
    ix->info.meta_version =
        (int)ctui_json_llong(ctui_json_get(meta, "version"), 0);
    ix->info.meta_fields =
        (int)ctui_json_llong(ctui_json_get(meta, "fields"), 0);
  }
  if (ok) {
    ix->sec = calloc((size_t)at->count + 1, sizeof *ix->sec);
    ok = ix->sec != NULL;
  }
  for (int i = 0; ok && i < at->count; i++) {
    const CTUI_JSON *v = &at->items[i];
    int pair = v->type == CTUI_JSON_ARRAY && v->count == 2;
    long long off = pair ? ctui_json_llong(&v->items[0], -1) : -1;
    long long len = pair ? ctui_json_llong(&v->items[1], -1) : -1;
    if (off < (long long)(nl - map) || len < 0 ||
        (unsigned long long)off + (unsigned long long)len > ix->len) {
      ok = 0;
      break;
    }
    SECTION *s = &ix->sec[ix->nsec];
    s->name = strdup(at->keys[i]);
    s->off = (size_t)off;
    s->len = (size_t)len;
    ok = s->name != NULL;
    ix->nsec += ok;
  }
  ctui_json_free(j);
  /* written whole: the object's closing brace after the last section (a
   * file cut short could hold every section yet) */
  size_t last = 0;
  for (int i = 0; ix->sec && i < ix->nsec; i++) {
    size_t e = ix->sec[i].off + ix->sec[i].len;
    last = e > last ? e : last;
  }
  CUR tail = {map + last, map + ix->len};
  ok = ok && expect(&tail, '}') && at_end(&tail);
  if (!ok || !ctui_wm_files_index_section(ix, "dirs", NULL) ||
      !ctui_wm_files_index_section(ix, "files", NULL)) {
    snprintf(err, cap, "%s: not an index of this version", path);
    ctui_wm_files_index_close(ix);
    return NULL;
  }
  return ix;
}

static void section_free(SECTION *s) {
  free(s->name);
  free(s->dense);
  free(s->ids);
  free(s->num);
  free(s->str);
  free(s->strbuf);
}

void ctui_wm_files_index_close(CTUI_WM_FILES_INDEX *ix) {
  if (!ix) {
    return;
  }
  for (int i = 0; ix->sec && i < ix->nsec; i++) {
    section_free(&ix->sec[i]);
  }
  free(ix->sec);
  free(ix->dirs);
  free(ix->dirnames);
  free(ix->fdir);
  free(ix->fname);
  free(ix->flen);
  free(ix->names);
  if (ix->map) {
    munmap((void *)ix->map, ix->len);
  }
  free(ix);
}

const char *ctui_wm_files_index_file(const CTUI_WM_FILES_INDEX *ix) {
  return ix->path;
}

void ctui_wm_files_index_info(const CTUI_WM_FILES_INDEX *ix,
                              CTUI_WM_FILES_IX_INFO *out) {
  *out = ix->info;
}

static SECTION *find_section(const CTUI_WM_FILES_INDEX *ix, const char *name) {
  for (int i = 0; ix->sec && i < ix->nsec; i++) {
    if (ix->sec[i].name && !strcmp(ix->sec[i].name, name)) {
      return &ix->sec[i];
    }
  }
  return NULL;
}

const char *ctui_wm_files_index_section(const CTUI_WM_FILES_INDEX *ix,
                                        const char *name, size_t *len) {
  const SECTION *s = find_section(ix, name);
  if (s && len) {
    *len = s->len;
  }
  return s ? ix->map + s->off : NULL;
}

const char *ctui_wm_files_index_section_name(const CTUI_WM_FILES_INDEX *ix,
                                             int i) {
  return i >= 0 && i < ix->nsec ? ix->sec[i].name : NULL;
}

static CUR cur_of(const CTUI_WM_FILES_INDEX *ix, const SECTION *s) {
  return (CUR){ix->map + s->off, ix->map + s->off + s->len};
}

/* the folders: their rows on their own (a search finds its start among
 * them before it decides the names are worth reading) */
static int read_dirs(CTUI_WM_FILES_INDEX *ix) {
  SECTION *sd = find_section(ix, "dirs");
  int nd = ix->info.dirs, nf = ix->info.files;
  ix->dirs = calloc((size_t)nd + 1, sizeof *ix->dirs);
  ix->dirnames = malloc(sd->len + 1);
  if (!ix->dirs || !ix->dirnames) {
    return -1;
  }
  CUR c = cur_of(ix, sd);
  size_t o = 0;
  int i = 0, more;
  if (!expect(&c, '[')) {
    return -1;
  }
  while ((more = next(&c, i == 0)) == 1) {
    long long parent, mtime, file, count;
    long n;
    if (i >= nd || !expect(&c, '[') || num(&c, &parent) != 0 || parent < -1 ||
        parent >= i || !expect(&c, ',') ||
        (n = str(&c, ix->dirnames + o)) <= 0 || !expect(&c, ',') ||
        num(&c, &mtime) != 0 || !expect(&c, ',') || num(&c, &file) != 0 ||
        file < -1 || file >= nf || (parent < 0) != (file < 0) ||
        !expect(&c, ',') || num(&c, &count) != 0 || count < 0 || count > nf ||
        !expect(&c, ']')) {
      return -1;
    }
    /* a root's name is its path */
    if (parent < 0 && ix->dirnames[o] != '/') {
      return -1;
    }
    ix->dirs[i] = (CTUI_WM_FILES_IX_DIR){(int)parent, (int)file, mtime,
                                         ix->dirnames + o, count};
    i++;
    o += (size_t)n + 1;
  }
  return more < 0 || i != nd || !at_end(&c) ? -1 : 0;
}

/* the files, then checked against the folders */
static int read_files(CTUI_WM_FILES_INDEX *ix) {
  SECTION *sf = find_section(ix, "files");
  int nd = ix->info.dirs, nf = ix->info.files;
  ix->fdir = malloc(sizeof *ix->fdir * ((size_t)nf + 1));
  ix->fname = malloc(sizeof *ix->fname * ((size_t)nf + 1));
  ix->flen = malloc(sizeof *ix->flen * ((size_t)nf + 1));
  /* only escaped names land here: what isn't written isn't touched */
  ix->names = malloc(sf->len + 1);
  if (!ix->fdir || !ix->fname || !ix->flen || !ix->names) {
    return -1;
  }
  CUR c = cur_of(ix, sf);
  size_t o = 0;
  int i = 0, more;
  if (!expect(&c, '[')) {
    return -1;
  }
  while ((more = next(&c, i == 0)) == 1) {
    long long dir;
    long n;
    const char *at;
    if (i >= nf || !expect(&c, '[') || num(&c, &dir) != 0 || dir < 0 ||
        dir >= nd || !expect(&c, ',') ||
        (n = raw_str(&c, ix->names + o, &at)) <= 0 || !expect(&c, ']')) {
      return -1;
    }
    ix->fdir[i] = (int)dir;
    ix->fname[i] = at;
    ix->flen[i++] = (uint32_t)n;
    if (at == ix->names + o) {
      o += (size_t)n + 1;
    }
  }
  if (more < 0 || i != nf || !at_end(&c)) {
    return -1;
  }
  /* a folder's name is its entry's, the entry sits in its parent, and
   * that comes before it (the walk's order: no folder holds itself) */
  for (int k = 0; k < nd; k++) {
    const CTUI_WM_FILES_IX_DIR *d = &ix->dirs[k];
    size_t n = strlen(d->name);
    if (d->file >= 0 &&
        (ix->fdir[d->file] != d->parent || ix->flen[d->file] != n ||
         memcmp(ix->fname[d->file], d->name, n))) {
      return -1;
    }
  }
  return 0;
}

int ctui_wm_files_index_dirs(CTUI_WM_FILES_INDEX *ix) {
  if (!ix->dirstate) {
    ix->dirstate = read_dirs(ix) == 0 ? 1 : -1;
  }
  return ix->dirstate == 1 ? 0 : -1;
}

int ctui_wm_files_index_tables(CTUI_WM_FILES_INDEX *ix) {
  if (!ix->tables) {
    ix->tables =
        ctui_wm_files_index_dirs(ix) == 0 && read_files(ix) == 0 ? 1 : -1;
  }
  return ix->tables == 1 ? 0 : -1;
}

const CTUI_WM_FILES_IX_DIR *
ctui_wm_files_index_dir(const CTUI_WM_FILES_INDEX *ix, int i) {
  return ix->dirstate == 1 && i >= 0 && i < ix->info.dirs ? &ix->dirs[i] : NULL;
}

int ctui_wm_files_index_find_dir(const CTUI_WM_FILES_INDEX *ix,
                                 const char *abs) {
  if (ix->dirstate != 1) {
    return -1;
  }
  /* the root it's under (the longest, should one hold another) */
  int cur = -1;
  size_t at = 0;
  for (int d = 0; d < ix->info.dirs; d++) {
    const char *r = ix->dirs[d].name;
    size_t n = strlen(r);
    if (ix->dirs[d].parent < 0 && n >= at && !strncmp(abs, r, n) &&
        (abs[n] == '/' || !abs[n] || (n == 1 && r[0] == '/'))) {
      cur = d;
      at = n;
    }
  }
  /* then a part at a time: a folder's children come after it */
  while (cur >= 0 && abs[at]) {
    at += abs[at] == '/';
    size_t n = strcspn(abs + at, "/");
    int next = -1;
    for (int d = cur + 1; d < ix->info.dirs && next < 0; d++) {
      if (ix->dirs[d].parent == cur && strlen(ix->dirs[d].name) == n &&
          !memcmp(ix->dirs[d].name, abs + at, n)) {
        next = d;
      }
    }
    cur = next;
    at += n;
  }
  return cur;
}

int ctui_wm_files_index_file_dir(const CTUI_WM_FILES_INDEX *ix, int id) {
  return ix->tables == 1 && id >= 0 && id < ix->info.files ? ix->fdir[id] : -1;
}

const char *ctui_wm_files_index_name(const CTUI_WM_FILES_INDEX *ix, int id,
                                     size_t *len) {
  if (ix->tables != 1 || id < 0 || id >= ix->info.files) {
    return NULL;
  }
  *len = ix->flen[id];
  return ix->fname[id];
}

/* a folder's depth past which a path can't fit anyway */
#define DEPTH_MAX (PATH_MAX / 2)

size_t ctui_wm_files_index_path_of(const CTUI_WM_FILES_INDEX *ix, int dir,
                                   int id, char *out, size_t cap) {
  if (ix->tables != 1 || cap == 0) {
    return 0;
  }
  if (id >= 0) {
    if (id >= ix->info.files) {
      return 0;
    }
    dir = ix->fdir[id];
  }
  if (dir < 0 || dir >= ix->info.dirs) {
    return 0;
  }
  /* the folders from the root down (parents come first: the walk's
   * order, checked when the tables were read) */
  int chain[DEPTH_MAX], n = 0;
  for (int d = dir; d >= 0; d = ix->dirs[d].parent) {
    if (n == DEPTH_MAX) {
      return 0;
    }
    chain[n++] = d;
  }
  size_t at = 0;
  for (int i = n - 1; i >= -1; i--) {
    const char *part = i >= 0    ? ix->dirs[chain[i]].name
                       : id >= 0 ? ix->fname[id]
                                 : NULL;
    if (!part) {
      break;
    }
    size_t pl = i >= 0 ? strlen(part) : ix->flen[id];
    int slash = at > 0 && out[at - 1] != '/';
    if (at + (size_t)slash + pl >= cap) {
      return 0;
    }
    if (slash) {
      out[at++] = '/';
    }
    memcpy(out + at, part, pl);
    at += pl;
  }
  out[at] = '\0';
  return at;
}

const long long *ctui_wm_files_index_dense(CTUI_WM_FILES_INDEX *ix,
                                           const char *name) {
  SECTION *s = find_section(ix, name);
  if (!s || s->state < 0) {
    return NULL;
  }
  if (s->state == 0) {
    int nf = ix->info.files, i = 0, more;
    s->state = -1;
    s->dense = malloc(sizeof *s->dense * ((size_t)nf + 1));
    CUR c = cur_of(ix, s);
    if (!s->dense || !expect(&c, '[')) {
      return NULL;
    }
    while ((more = next(&c, i == 0)) == 1) {
      if (i >= nf || num(&c, &s->dense[i++]) != 0) {
        return NULL;
      }
    }
    if (more < 0 || i != nf || !at_end(&c)) {
      return NULL;
    }
    s->n = nf;
    s->state = 1;
  }
  return s->dense;
}

/* an array of ascending ids below the file count into *ids: how many, or
 * -1 */
static int read_ids(CUR *c, int nf, int **ids) {
  int n = 0, cap = 0, more;
  long long prev = -1;
  if (!expect(c, '[')) {
    return -1;
  }
  while ((more = next(c, n == 0)) == 1) {
    long long id;
    if (num(c, &id) != 0 || id <= prev || id >= nf ||
        grow(ids, &cap, n + 1, sizeof **ids) != 0) {
      return -1;
    }
    (*ids)[n++] = (int)(prev = id);
  }
  return more < 0 ? -1 : n;
}

int ctui_wm_files_index_ids(CTUI_WM_FILES_INDEX *ix, const char *name,
                            const int **ids) {
  SECTION *s = find_section(ix, name);
  if (!s || s->state < 0) {
    return -1;
  }
  if (s->state == 0) {
    CUR c = cur_of(ix, s);
    s->state = -1;
    s->n = read_ids(&c, ix->info.files, &s->ids);
    if (s->n < 0 || !at_end(&c)) {
      return -1;
    }
    s->state = 1;
  }
  *ids = s->ids;
  return s->n;
}

static int read_sparse(CTUI_WM_FILES_INDEX *ix, SECTION *s) {
  /* {"ids":[...],"vals":[...]}: the keys in that order (ours) */
  CUR c = cur_of(ix, s);
  if (!expect(&c, '{')) {
    return -1;
  }
  ws(&c);
  if ((size_t)(c.end - c.p) < 6 || memcmp(c.p, "\"ids\"", 5)) {
    return -1;
  }
  c.p += 5;
  if (!expect(&c, ':') || (s->n = read_ids(&c, ix->info.files, &s->ids)) < 0 ||
      !expect(&c, ',')) {
    return -1;
  }
  ws(&c);
  if ((size_t)(c.end - c.p) < 7 || memcmp(c.p, "\"vals\"", 6)) {
    return -1;
  }
  c.p += 6;
  if (!expect(&c, ':') || !expect(&c, '[')) {
    return -1;
  }
  ws(&c);
  int text = c.p < c.end && *c.p == '"';
  if (text) {
    s->str = malloc(sizeof *s->str * ((size_t)s->n + 1));
    s->strbuf = malloc(s->len + 1);
  } else {
    s->num = malloc(sizeof *s->num * ((size_t)s->n + 1));
  }
  if (text ? !s->str || !s->strbuf : !s->num) {
    return -1;
  }
  size_t o = 0;
  int i = 0, more;
  while ((more = next(&c, i == 0)) == 1) {
    if (i >= s->n) {
      return -1;
    }
    if (text) {
      long n = str(&c, s->strbuf + o);
      if (n < 0) {
        return -1;
      }
      s->str[i++] = s->strbuf + o;
      o += (size_t)n + 1;
    } else if (num(&c, &s->num[i++]) != 0) {
      return -1;
    }
  }
  return more < 0 || i != s->n || !expect(&c, '}') || !at_end(&c) ? -1 : 0;
}

int ctui_wm_files_index_sparse(CTUI_WM_FILES_INDEX *ix, const char *name,
                               CTUI_WM_FILES_IX_SPARSE *out) {
  SECTION *s = find_section(ix, name);
  if (!s || s->state < 0) {
    return -1;
  }
  if (s->state == 0) {
    s->state = read_sparse(ix, s) == 0 ? 1 : -1;
    if (s->state < 0) {
      return -1;
    }
  }
  *out = (CTUI_WM_FILES_IX_SPARSE){s->n, s->ids, s->num,
                                   (const char *const *)s->str};
  return 0;
}

/* --- the command --- */

int ctui_wm_files_index_info_main(FILE *out, FILE *err) {
  char e[512];
  CTUI_WM_FILES_INDEX *ix = ctui_wm_files_index_open(NULL, e, sizeof e);
  if (!ix) {
    fprintf(err, "ctui-files: %s\n", e);
    return 2;
  }
  long long t0 = now_ms();
  if (ctui_wm_files_index_tables(ix) != 0) {
    fprintf(err, "ctui-files: the index is broken: rebuild it\n");
    ctui_wm_files_index_close(ix);
    return 2;
  }
  long long tables = now_ms() - t0;
  time_t built = (time_t)ix->info.built;
  char when[64] = "";
  struct tm tm;
  if (localtime_r(&built, &tm)) {
    strftime(when, sizeof when, "%Y-%m-%d %H:%M", &tm);
  }
  fprintf(out, "built %s; %d folders, %d files; %.1f MB\n", when, ix->info.dirs,
          ix->info.files, (double)ix->info.bytes / (1 << 20));
  for (int d = 0; d < ix->info.dirs; d++) {
    if (ix->dirs[d].parent < 0) {
      fprintf(out, "root %s\n", ix->dirs[d].name);
    }
  }
  fprintf(out, "%-18s %10s %8s\n", "section", "bytes", "read ms");
  fprintf(out, "%-18s %10s %8lld\n", "dirs + files", "", tables);
  for (int i = 0; i < ix->nsec; i++) {
    SECTION *s = &ix->sec[i];
    t0 = now_ms();
    int ok = 1;
    CTUI_WM_FILES_IX_SPARSE sp;
    const int *ids;
    if (!strcmp(s->name, "dirs") || !strcmp(s->name, "files")) {
      t0 = -1;
    } else if (!strcmp(s->name, "meta.none")) {
      ok = ctui_wm_files_index_ids(ix, s->name, &ids) >= 0;
    } else if (!strcmp(s->name, "col.size") || !strcmp(s->name, "col.mtime") ||
               !strcmp(s->name, "col.mode") || !strcmp(s->name, "col.flags")) {
      ok = ctui_wm_files_index_dense(ix, s->name) != NULL;
    } else {
      ok = ctui_wm_files_index_sparse(ix, s->name, &sp) == 0;
    }
    if (t0 < 0) {
      fprintf(out, "%-18s %10zu\n", s->name, s->len);
    } else {
      fprintf(out, "%-18s %10zu %8lld%s\n", s->name, s->len, now_ms() - t0,
              ok ? "" : "  broken");
    }
  }
  ctui_wm_files_index_close(ix);
  return 0;
}
