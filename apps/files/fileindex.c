/* ctui-files' index of chosen folders: reading it (fileindex.h) */
/* O_CLOEXEC is POSIX */
#define _GNU_SOURCE

#include "fileindex.h"
#include "ixjson.h"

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

static long long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

int ctui_wm_files_index_path(char *out, size_t cap) {
  const char *xdg = getenv("XDG_CACHE_HOME");
  const char *home = getenv("HOME");
  int written =
      xdg && *xdg ? snprintf(out, cap, "%s/ctui-files/index.json", xdg)
      : home && *home
          ? snprintf(out, cap, "%s/.cache/ctui-files/index.json", home)
          : -1;

  return written > 0 && (size_t)written < cap ? 0 : -1;
}

static int grow(void *array_at, int *cap, int need, size_t size) {
  if (need <= *cap) {
    return 0;
  }

  int new_cap = *cap ? *cap : 256;
  while (new_cap < need) {
    new_cap *= 2;
  }

  void *glyphs = realloc(*(void **)array_at, (size_t)new_cap * size);
  if (!glyphs) {
    return -1;
  }

  *(void **)array_at = glyphs;
  *cap = new_cap;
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

CTUI_WM_FILES_INDEX *ctui_wm_files_index_open(const char *path, char *err,
                                              size_t cap) {
  char default_path[PATH_MAX];
  if (!path) {
    if (ctui_wm_files_index_path(default_path, sizeof default_path) != 0) {
      snprintf(err, cap, "no $XDG_CACHE_HOME or $HOME");
      return NULL;
    }

    path = default_path;
  }

  int fd = open(path, O_RDONLY | O_CLOEXEC);
  struct stat file_info;

  if (fd < 0 || fstat(fd, &file_info) != 0) {
    snprintf(err, cap, "%s: %s", path, strerror(errno));
    if (fd >= 0) {
      close(fd);
    }

    return NULL;
  }

  if (file_info.st_size < 2 || file_info.st_size > INDEX_MAX) {
    snprintf(err, cap, "%s: not an index", path);
    close(fd);
    return NULL;
  }

  const char *map =
      mmap(NULL, (size_t)file_info.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);

  if (map == MAP_FAILED) {
    snprintf(err, cap, "%s: %s", path, strerror(errno));
    return NULL;
  }

  CTUI_WM_FILES_INDEX *index = calloc(1, sizeof *index);
  if (!index) {
    munmap((void *)map, (size_t)file_info.st_size);
    snprintf(err, cap, "out of memory");
    return NULL;
  }

  index->map = map;
  index->len = (size_t)file_info.st_size;
  snprintf(index->path, sizeof index->path, "%s", path);
  index->info.bytes = (long long)file_info.st_size;
  /* the header: the first line, its object left open (the sections
   * follow it), closed here to be parsed */
  const char *newline = memchr(map, '\n', index->len);
  char *head = NULL;
  CTUI_JSON *json = NULL;

  if (newline && (size_t)(newline - map) < (1u << 20)) {
    size_t size = (size_t)(newline - map);
    head = malloc(size + 2);

    if (head) {
      memcpy(head, map, size);
      head[size] = '}';
      head[size + 1] = '\0';
      char jerr[64];

      json = ctui_json_parse(head, jerr, sizeof jerr);
    }
  }

  free(head);
  const CTUI_JSON *at = ctui_json_get(json, "at");
  const CTUI_JSON *count = ctui_json_get(json, "count");
  const CTUI_JSON *meta = ctui_json_get(json, "meta");
  int ok =
      json &&
      ctui_json_llong(ctui_json_get(json, CTUI_WM_FILES_IX_MAGIC), 0) == 1 &&
      at && at->type == CTUI_JSON_OBJECT && count;

  if (ok) {
    index->info.built = ctui_json_llong(ctui_json_get(json, "built"), 0);
    long long number = ctui_json_llong(ctui_json_get(count, "dirs"), -1);
    long long file_count = ctui_json_llong(ctui_json_get(count, "files"), -1);

    ok = number >= 0 && file_count >= 0 && number <= INT_MAX &&
         file_count <= INT_MAX && (size_t)file_count <= index->len;
    index->info.dirs = (int)number;
    index->info.files = (int)file_count;
    index->info.meta_version =
        (int)ctui_json_llong(ctui_json_get(meta, "version"), 0);
    index->info.meta_fields =
        (int)ctui_json_llong(ctui_json_get(meta, "fields"), 0);
  }

  if (ok) {
    index->sec = calloc((size_t)at->count + 1, sizeof *index->sec);
    ok = index->sec != NULL;
  }

  for (int i = 0; ok && i < at->count; i++) {
    const CTUI_JSON *value = &at->items[i];
    int pair = value->type == CTUI_JSON_ARRAY && value->count == 2;
    long long off = pair ? ctui_json_llong(&value->items[0], -1) : -1;
    long long len = pair ? ctui_json_llong(&value->items[1], -1) : -1;

    if (off < (long long)(newline - map) || len < 0 ||
        (unsigned long long)off + (unsigned long long)len > index->len) {
      ok = 0;
      break;
    }

    SECTION *section = &index->sec[index->nsec];
    section->name = strdup(at->keys[i]);
    section->off = (size_t)off;
    section->len = (size_t)len;
    ok = section->name != NULL;
    index->nsec += ok;
  }

  ctui_json_free(json);
  /* written whole: the object's closing brace after the last section (a
   * file cut short could hold every section yet) */
  size_t last = 0;

  for (int i = 0; index->sec && i < index->nsec; i++) {
    size_t end = index->sec[i].off + index->sec[i].len;
    last = end > last ? end : last;
  }

  IXJ tail = {map + last, map + index->len};
  ok = ok && ixj_expect(&tail, '}') && ixj_at_end(&tail);

  if (!ok || !ctui_wm_files_index_section(index, "dirs", NULL) ||
      !ctui_wm_files_index_section(index, "files", NULL)) {
    snprintf(err, cap, "%s: not an index of this version", path);
    ctui_wm_files_index_close(index);
    return NULL;
  }

  return index;
}

static void section_free(SECTION *section) {
  free(section->name);
  free(section->dense);
  free(section->ids);
  free(section->num);
  free(section->str);
  free(section->strbuf);
}

void ctui_wm_files_index_close(CTUI_WM_FILES_INDEX *index) {
  if (!index) {
    return;
  }

  for (int i = 0; index->sec && i < index->nsec; i++) {
    section_free(&index->sec[i]);
  }

  free(index->sec);
  free(index->dirs);
  free(index->dirnames);
  free(index->fdir);
  free(index->fname);
  free(index->flen);
  free(index->names);

  if (index->map) {
    munmap((void *)index->map, index->len);
  }

  free(index);
}

int ctui_wm_files_index_roots(const char *path, char (*out)[PATH_MAX],
                              int max) {
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    return 0;
  }

  /* the first line: the header, within its first MB */
  size_t cap = 1 << 20;
  size_t got = 0;
  char *head = malloc(cap);
  ssize_t str_len = 0;

  while (head && got < cap && (str_len = read(fd, head + got, cap - got)) > 0 &&
         !memchr(head + got, '\n', (size_t)str_len)) {
    got += (size_t)str_len;
  }

  if (head && got < cap && str_len > 0) {
    got += (size_t)str_len;
  }

  close(fd);
  const char *key = "\"roots\":[";
  char *at = head ? memmem(head, got, key, strlen(key)) : NULL;
  char *newline = head ? memchr(head, '\n', got) : NULL;
  int count = 0;

  if (at && newline && at < newline) {
    IXJ job = {at + strlen(key) - 1, newline};
    /* a string decodes to no more than its text: the line's room */
    char *name = malloc((size_t)(newline - at) + 1);
    int first = 1;

    ixj_expect(&job, '[');
    while (name && count < max && ixj_next(&job, first) == 1) {
      first = 0;
      long name_len = ixj_str(&job, name);

      if (name_len <= 0 || name_len >= PATH_MAX || name[0] != '/') {
        break;
      }

      memcpy(out[count++], name, (size_t)name_len + 1);
    }

    free(name);
  }

  free(head);
  return count;
}

const char *ctui_wm_files_index_file(const CTUI_WM_FILES_INDEX *index) {
  return index->path;
}

void ctui_wm_files_index_info(const CTUI_WM_FILES_INDEX *index,
                              CTUI_WM_FILES_IX_INFO *out) {
  *out = index->info;
}

static SECTION *find_section(const CTUI_WM_FILES_INDEX *index,
                             const char *name) {
  for (int i = 0; index->sec && i < index->nsec; i++) {
    if (index->sec[i].name && !strcmp(index->sec[i].name, name)) {
      return &index->sec[i];
    }
  }

  return NULL;
}

const char *ctui_wm_files_index_section(const CTUI_WM_FILES_INDEX *index,
                                        const char *name, size_t *len) {
  const SECTION *section = find_section(index, name);
  if (section && len) {
    *len = section->len;
  }

  return section ? index->map + section->off : NULL;
}

const char *ctui_wm_files_index_section_name(const CTUI_WM_FILES_INDEX *index,
                                             int i) {
  return i >= 0 && i < index->nsec ? index->sec[i].name : NULL;
}

static IXJ cur_of(const CTUI_WM_FILES_INDEX *index, const SECTION *section) {
  return (IXJ){index->map + section->off,
               index->map + section->off + section->len};
}

/* the folders: their rows on their own (a search finds its start among
 * them before it decides the names are worth reading) */
static int read_dirs(CTUI_WM_FILES_INDEX *index) {
  SECTION *section = find_section(index, "dirs");
  int depth_at = index->info.dirs;
  int field_count = index->info.files;

  index->dirs = calloc((size_t)depth_at + 1, sizeof *index->dirs);
  index->dirnames = malloc(section->len + 1);

  if (!index->dirs || !index->dirnames) {
    return -1;
  }

  IXJ job = cur_of(index, section);
  size_t off = 0;
  int i = 0;
  int more;

  if (!ixj_expect(&job, '[')) {
    return -1;
  }

  while ((more = ixj_next(&job, i == 0)) == 1) {
    long long parent;
    long long mtime;
    long long file;
    long long count;
    long number;

    if (i >= depth_at || !ixj_expect(&job, '[') ||
        ixj_num(&job, &parent) != 0 || parent < -1 || parent >= i ||
        !ixj_expect(&job, ',') ||
        (number = ixj_str(&job, index->dirnames + off)) <= 0 ||
        !ixj_expect(&job, ',') || ixj_num(&job, &mtime) != 0 ||
        !ixj_expect(&job, ',') || ixj_num(&job, &file) != 0 || file < -1 ||
        file >= field_count || (parent < 0) != (file < 0) ||
        !ixj_expect(&job, ',') || ixj_num(&job, &count) != 0 || count < 0 ||
        count > field_count || !ixj_expect(&job, ']')) {
      return -1;
    }

    /* a root's name is its path */
    if (parent < 0 && index->dirnames[off] != '/') {
      return -1;
    }

    index->dirs[i] = (CTUI_WM_FILES_IX_DIR){(int)parent, (int)file, mtime,
                                            index->dirnames + off, count};
    i++;
    off += (size_t)number + 1;
  }

  return more < 0 || i != depth_at || !ixj_at_end(&job) ? -1 : 0;
}

/* the files, then checked against the folders */
static int read_files(CTUI_WM_FILES_INDEX *index) {
  SECTION *section = find_section(index, "files");
  int depth_at = index->info.dirs;
  int field_count = index->info.files;

  index->fdir = malloc(sizeof *index->fdir * ((size_t)field_count + 1));
  index->fname = malloc(sizeof *index->fname * ((size_t)field_count + 1));
  index->flen = malloc(sizeof *index->flen * ((size_t)field_count + 1));
  /* only escaped names land here: what isn't written isn't touched */
  index->names = malloc(section->len + 1);

  if (!index->fdir || !index->fname || !index->flen || !index->names) {
    return -1;
  }

  IXJ job = cur_of(index, section);
  size_t off = 0;
  int i = 0;
  int more;

  if (!ixj_expect(&job, '[')) {
    return -1;
  }

  while ((more = ixj_next(&job, i == 0)) == 1) {
    long long dir;
    long number;
    const char *at;

    if (i >= field_count || !ixj_expect(&job, '[') ||
        ixj_num(&job, &dir) != 0 || dir < 0 || dir >= depth_at ||
        !ixj_expect(&job, ',') ||
        (number = ixj_raw_str(&job, index->names + off, &at)) <= 0 ||
        !ixj_expect(&job, ']')) {
      return -1;
    }

    index->fdir[i] = (int)dir;
    index->fname[i] = at;
    index->flen[i++] = (uint32_t)number;

    if (at == index->names + off) {
      off += (size_t)number + 1;
    }
  }

  if (more < 0 || i != field_count || !ixj_at_end(&job)) {
    return -1;
  }

  /* a folder's name is its entry's, the entry sits in its parent, and
   * that comes before it (the walk's order: no folder holds itself) */
  for (int k = 0; k < depth_at; k++) {
    const CTUI_WM_FILES_IX_DIR *ix_dir = &index->dirs[k];
    size_t text_len = strlen(ix_dir->name);

    if (ix_dir->file >= 0 &&
        (index->fdir[ix_dir->file] != ix_dir->parent ||
         index->flen[ix_dir->file] != text_len ||
         memcmp(index->fname[ix_dir->file], ix_dir->name, text_len))) {
      return -1;
    }
  }

  return 0;
}

int ctui_wm_files_index_dirs(CTUI_WM_FILES_INDEX *index) {
  if (!index->dirstate) {
    index->dirstate = read_dirs(index) == 0 ? 1 : -1;
  }

  return index->dirstate == 1 ? 0 : -1;
}

int ctui_wm_files_index_tables(CTUI_WM_FILES_INDEX *index) {
  if (!index->tables) {
    index->tables =
        ctui_wm_files_index_dirs(index) == 0 && read_files(index) == 0 ? 1 : -1;
  }

  return index->tables == 1 ? 0 : -1;
}

const CTUI_WM_FILES_IX_DIR *
ctui_wm_files_index_dir(const CTUI_WM_FILES_INDEX *index, int i) {
  return index->dirstate == 1 && i >= 0 && i < index->info.dirs
             ? &index->dirs[i]
             : NULL;
}

int ctui_wm_files_index_find_dir(const CTUI_WM_FILES_INDEX *index,
                                 const char *abs) {
  if (index->dirstate != 1) {
    return -1;
  }

  /* the root it's under (the longest, should one hold another) */
  int cur = -1;
  size_t at = 0;

  for (int dir_at = 0; dir_at < index->info.dirs; dir_at++) {
    const char *rest = index->dirs[dir_at].name;
    size_t len = strlen(rest);

    if (index->dirs[dir_at].parent < 0 && len >= at &&
        !strncmp(abs, rest, len) &&
        (abs[len] == '/' || !abs[len] || (len == 1 && rest[0] == '/'))) {
      cur = dir_at;
      at = len;
    }
  }

  /* then a part at a time: a folder's children come after it */
  while (cur >= 0 && abs[at]) {
    at += abs[at] == '/';
    size_t text_len = strcspn(abs + at, "/");
    int next = -1;

    for (int dir_at = cur + 1; dir_at < index->info.dirs && next < 0;
         dir_at++) {
      if (index->dirs[dir_at].parent == cur &&
          strlen(index->dirs[dir_at].name) == text_len &&
          !memcmp(index->dirs[dir_at].name, abs + at, text_len)) {
        next = dir_at;
      }
    }

    cur = next;
    at += text_len;
  }

  return cur;
}

int ctui_wm_files_index_file_dir(const CTUI_WM_FILES_INDEX *index, int id) {
  return index->tables == 1 && id >= 0 && id < index->info.files
             ? index->fdir[id]
             : -1;
}

const char *ctui_wm_files_index_name(const CTUI_WM_FILES_INDEX *index, int id,
                                     size_t *len) {
  if (index->tables != 1 || id < 0 || id >= index->info.files) {
    return NULL;
  }

  *len = index->flen[id];
  return index->fname[id];
}

/* a folder's depth past which a path can't fit anyway */
#define DEPTH_MAX (PATH_MAX / 2)

size_t ctui_wm_files_index_path_of(const CTUI_WM_FILES_INDEX *index, int dir,
                                   int id, char *out, size_t cap) {
  if (index->tables != 1 || cap == 0) {
    return 0;
  }

  if (id >= 0) {
    if (id >= index->info.files) {
      return 0;
    }

    dir = index->fdir[id];
  }

  if (dir < 0 || dir >= index->info.dirs) {
    return 0;
  }

  /* the folders from the root down (parents come first: the walk's
   * order, checked when the tables were read) */
  int chain[DEPTH_MAX];
  int count = 0;

  for (int dir_at = dir; dir_at >= 0; dir_at = index->dirs[dir_at].parent) {
    if (count == DEPTH_MAX) {
      return 0;
    }

    chain[count++] = dir_at;
  }

  size_t at = 0;
  for (int i = count - 1; i >= -1; i--) {
    const char *part = i >= 0    ? index->dirs[chain[i]].name
                       : id >= 0 ? index->fname[id]
                                 : NULL;
    if (!part) {
      break;
    }

    size_t len = i >= 0 ? strlen(part) : index->flen[id];
    int slash = at > 0 && out[at - 1] != '/';

    if (at + (size_t)slash + len >= cap) {
      return 0;
    }

    if (slash) {
      out[at++] = '/';
    }

    memcpy(out + at, part, len);
    at += len;
  }

  out[at] = '\0';
  return at;
}

const long long *ctui_wm_files_index_dense(CTUI_WM_FILES_INDEX *index,
                                           const char *name) {
  SECTION *section = find_section(index, name);
  if (!section || section->state < 0) {
    return NULL;
  }

  if (section->state == 0) {
    int field_count = index->info.files;
    int i = 0;
    int more;

    section->state = -1;
    section->dense = malloc(sizeof *section->dense * ((size_t)field_count + 1));
    IXJ job = cur_of(index, section);

    if (!section->dense || !ixj_expect(&job, '[')) {
      return NULL;
    }

    while ((more = ixj_next(&job, i == 0)) == 1) {
      if (i >= field_count || ixj_num(&job, &section->dense[i++]) != 0) {
        return NULL;
      }
    }

    if (more < 0 || i != field_count || !ixj_at_end(&job)) {
      return NULL;
    }

    section->n = field_count;
    section->state = 1;
  }

  return section->dense;
}

/* an array of ascending ids below the file count into *ids: how many, or
 * -1 */
static int read_ids(IXJ *job, int field_count, int **ids) {
  int count = 0;
  int cap = 0;
  int more;
  long long prev = -1;

  if (!ixj_expect(job, '[')) {
    return -1;
  }

  while ((more = ixj_next(job, count == 0)) == 1) {
    long long id;
    if (ixj_num(job, &id) != 0 || id <= prev || id >= field_count ||
        grow(ids, &cap, count + 1, sizeof **ids) != 0) {
      return -1;
    }

    (*ids)[count++] = (int)(prev = id);
  }

  return more < 0 ? -1 : count;
}

int ctui_wm_files_index_ids(CTUI_WM_FILES_INDEX *index, const char *name,
                            const int **ids) {
  SECTION *section = find_section(index, name);
  if (!section || section->state < 0) {
    return -1;
  }

  if (section->state == 0) {
    IXJ job = cur_of(index, section);
    section->state = -1;
    section->n = read_ids(&job, index->info.files, &section->ids);

    if (section->n < 0 || !ixj_at_end(&job)) {
      return -1;
    }

    section->state = 1;
  }

  *ids = section->ids;
  return section->n;
}

static int read_sparse(CTUI_WM_FILES_INDEX *index, SECTION *section) {
  /* {"ids":[...],"vals":[...]}: the keys in that order (ours) */
  IXJ job = cur_of(index, section);
  if (!ixj_expect(&job, '{')) {
    return -1;
  }

  ixj_ws(&job);
  if ((size_t)(job.end - job.p) < 6 || memcmp(job.p, "\"ids\"", 5)) {
    return -1;
  }

  job.p += 5;
  if (!ixj_expect(&job, ':') ||
      (section->n = read_ids(&job, index->info.files, &section->ids)) < 0 ||
      !ixj_expect(&job, ',')) {
    return -1;
  }

  ixj_ws(&job);
  if ((size_t)(job.end - job.p) < 7 || memcmp(job.p, "\"vals\"", 6)) {
    return -1;
  }

  job.p += 6;
  if (!ixj_expect(&job, ':') || !ixj_expect(&job, '[')) {
    return -1;
  }

  ixj_ws(&job);
  int text = job.p < job.end && *job.p == '"';

  if (text) {
    section->str = malloc(sizeof *section->str * ((size_t)section->n + 1));
    section->strbuf = malloc(section->len + 1);
  }

  else {
    section->num = malloc(sizeof *section->num * ((size_t)section->n + 1));
  }

  if (text ? !section->str || !section->strbuf : !section->num) {
    return -1;
  }

  size_t off = 0;
  int i = 0;
  int more;

  while ((more = ixj_next(&job, i == 0)) == 1) {
    if (i >= section->n) {
      return -1;
    }

    if (text) {
      long number = ixj_str(&job, section->strbuf + off);
      if (number < 0) {
        return -1;
      }

      section->str[i++] = section->strbuf + off;
      off += (size_t)number + 1;
    }

    else if (ixj_num(&job, &section->num[i++]) != 0) {
      return -1;
    }
  }

  return more < 0 || i != section->n || !ixj_expect(&job, '}') ||
                 !ixj_at_end(&job)
             ? -1
             : 0;
}

int ctui_wm_files_index_sparse(CTUI_WM_FILES_INDEX *index, const char *name,
                               CTUI_WM_FILES_IX_SPARSE *out) {
  SECTION *section = find_section(index, name);
  if (!section || section->state < 0) {
    return -1;
  }

  if (section->state == 0) {
    section->state = read_sparse(index, section) == 0 ? 1 : -1;
    if (section->state < 0) {
      return -1;
    }
  }

  *out = (CTUI_WM_FILES_IX_SPARSE){section->n, section->ids, section->num,
                                   (const char *const *)section->str};
  return 0;
}

/* --- the command --- */

int ctui_wm_files_index_info_main(FILE *out, FILE *err) {
  char end[512];
  CTUI_WM_FILES_INDEX *index = ctui_wm_files_index_open(NULL, end, sizeof end);

  if (!index) {
    fprintf(err, "ctui-files: %s\n", end);
    return 2;
  }

  long long started = now_ms();
  if (ctui_wm_files_index_tables(index) != 0) {
    fprintf(err, "ctui-files: the index is broken: rebuild it\n");
    ctui_wm_files_index_close(index);
    return 2;
  }

  long long tables = now_ms() - started;
  time_t built = (time_t)index->info.built;
  char when[64] = "";
  struct tm tm;

  if (localtime_r(&built, &tm)) {
    strftime(when, sizeof when, "%Y-%m-%d %H:%M", &tm);
  }

  fprintf(out, "built %s; %d folders, %d files; %.1f MB\n", when,
          index->info.dirs, index->info.files,
          (double)index->info.bytes / (1 << 20));
  for (int dir_at = 0; dir_at < index->info.dirs; dir_at++) {
    if (index->dirs[dir_at].parent < 0) {
      fprintf(out, "root %s\n", index->dirs[dir_at].name);
    }
  }

  fprintf(out, "%-18s %10s %8s\n", "section", "bytes", "read ms");
  fprintf(out, "%-18s %10s %8lld\n", "dirs + files", "", tables);

  for (int i = 0; i < index->nsec; i++) {
    SECTION *section = &index->sec[i];
    started = now_ms();
    int ok = 1;
    CTUI_WM_FILES_IX_SPARSE sparse;
    const int *ids;

    if (!strcmp(section->name, "dirs") || !strcmp(section->name, "files")) {
      started = -1;
    }

    else if (!strcmp(section->name, "meta.none")) {
      ok = ctui_wm_files_index_ids(index, section->name, &ids) >= 0;
    }

    else if (!strcmp(section->name, "col.size") ||
             !strcmp(section->name, "col.mtime") ||
             !strcmp(section->name, "col.mode") ||
             !strcmp(section->name, "col.flags")) {
      ok = ctui_wm_files_index_dense(index, section->name) != NULL;
    }

    else {
      ok = ctui_wm_files_index_sparse(index, section->name, &sparse) == 0;
    }

    if (started < 0) {
      fprintf(out, "%-18s %10zu\n", section->name, section->len);
    }

    else {
      fprintf(out, "%-18s %10zu %8lld%s\n", section->name, section->len,
              now_ms() - started, ok ? "" : "  broken");
    }
  }

  ctui_wm_files_index_close(index);
  return 0;
}
