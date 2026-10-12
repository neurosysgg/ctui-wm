/* ctui-files' query fields (fields.h) */
#define _GNU_SOURCE

#include "fields.h"

#include "metacache.h"

#include "xdg/mime.h"

#include "ctui.h"

#include <fcntl.h>
#include <fnmatch.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* name and flags cost nothing, a type a globs2 lookup */
static const CTUI_QUERY_FIELD FIELDS[CTUI_WM_FILES_F_COUNT] = {
    [CTUI_WM_FILES_F_NAME] = {"name", CTUI_QUERY_TEXT, CTUI_QUERY_BARE, 0, 0},
    [CTUI_WM_FILES_F_EXT] = {"ext", CTUI_QUERY_TEXT, CTUI_QUERY_EXACT, 0, 0},
    [CTUI_WM_FILES_F_TYPE] = {"type", CTUI_QUERY_TEXT, 0, 2, 0},
    [CTUI_WM_FILES_F_MIME] = {"mime", CTUI_QUERY_TEXT, CTUI_QUERY_EXACT, 2, 0},
    [CTUI_WM_FILES_F_SIZE] = {"size", CTUI_QUERY_SIZE, 0, 0, 0},
    [CTUI_WM_FILES_F_MODIFIED] = {"modified", CTUI_QUERY_DATE, 0, 0, 0},
    [CTUI_WM_FILES_F_AGE] = {"age", CTUI_QUERY_AGE, 0, 0,
                             CTUI_WM_FILES_F_MODIFIED},
    [CTUI_WM_FILES_F_DIR] = {"dir", CTUI_QUERY_FLAG, 0, 0, 0},
    [CTUI_WM_FILES_F_LINK] = {"link", CTUI_QUERY_FLAG, 0, 0, 0},
    [CTUI_WM_FILES_F_EXEC] = {"exec", CTUI_QUERY_FLAG, 0, 0, 0},
    [CTUI_WM_FILES_F_BROKEN] = {"broken", CTUI_QUERY_FLAG, 0, 0, 0},
    [CTUI_WM_FILES_F_EMPTY] = {"empty", CTUI_QUERY_FLAG, 0, 0, 0},
    [CTUI_WM_FILES_F_HIDDEN] = {"hidden", CTUI_QUERY_FLAG, 0, 0, 0},
    [CTUI_WM_FILES_F_PATH] = {"path", CTUI_QUERY_TEXT, 0, 0, 0},
    [CTUI_WM_FILES_F_IN] = {"in", CTUI_QUERY_TEXT, 0, 0, 0},
    [CTUI_WM_FILES_F_DEPTH] = {"depth", CTUI_QUERY_NUMBER, 0, 0, 0},
    /* a system call each (most files: one listxattr saying none) */
    [CTUI_WM_FILES_F_TAGGED] = {"tagged", CTUI_QUERY_FLAG, 0, 3, 0},
    [CTUI_WM_FILES_F_RATING] = {"rating", CTUI_QUERY_NUMBER, 0, 3, 0},
    [CTUI_WM_FILES_F_COMMENT] = {"comment", CTUI_QUERY_TEXT, 0, 3, 0},
};

static const char *const HELP[CTUI_WM_FILES_F_COUNT] = {
    [CTUI_WM_FILES_F_NAME] = "the name (bare words look here)",
    [CTUI_WM_FILES_F_EXT] = "the suffix after the last dot: ext:flac,mp3",
    [CTUI_WM_FILES_F_TYPE] =
        "audio image video text code doc archive dir, by the name",
    [CTUI_WM_FILES_F_MIME] = "the MIME type by the name: mime:image/*",
    [CTUI_WM_FILES_F_SIZE] = "bytes: size>10M, size:1M..50M (K M G T, 1024s)",
    [CTUI_WM_FILES_F_MODIFIED] = "a date: modified>2026-01, modified:2025",
    [CTUI_WM_FILES_F_AGE] = "since modified: age<7d (s m h d w mo y)",
    [CTUI_WM_FILES_F_DIR] = "a folder (or a link to one): is:dir",
    [CTUI_WM_FILES_F_LINK] = "a symbolic link: is:link",
    [CTUI_WM_FILES_F_EXEC] = "a file someone may run: is:exec",
    [CTUI_WM_FILES_F_BROKEN] = "a link to nothing: is:broken",
    [CTUI_WM_FILES_F_EMPTY] = "a file of 0 bytes: is:empty",
    [CTUI_WM_FILES_F_HIDDEN] = "a name starting with a dot: is:hidden",
    [CTUI_WM_FILES_F_PATH] = "the path from where the search starts",
    [CTUI_WM_FILES_F_IN] = "the folder it's in, from there: in:music",
    [CTUI_WM_FILES_F_DEPTH] = "folders below the start: depth<3 (1 = in it)",
    [CTUI_WM_FILES_F_TAGGED] = "tags of its own (t sets them): is:tagged",
    [CTUI_WM_FILES_F_RATING] = "stars, 0-5 (t; Dolphin's too): rating>=4",
    [CTUI_WM_FILES_F_COMMENT] = "its comment (t; Dolphin's too)",
};

const char *ctui_wm_files_field_help(int field) {
  return field >= 0 && field < CTUI_WM_FILES_F_COUNT ? HELP[field] : "";
}

/* the types that are code (text too), documents and archives, as globs
 * over the MIME type; audio, image, video and text are its major type */
static const char *const CODE[] = {"text/x-*src",
                                   "text/x-*hdr",
                                   "text/x-python*",
                                   "text/x-script*",
                                   "text/x-rust",
                                   "text/x-go",
                                   "text/x-java",
                                   "text/x-makefile",
                                   "text/x-cmake",
                                   "text/css",
                                   "text/javascript",
                                   "application/javascript",
                                   "application/x-shellscript",
                                   "application/x-perl",
                                   "application/x-php",
                                   "application/x-ruby",
                                   "text/x-lua",
                                   "application/json",
                                   "application/xml",
                                   "text/x-patch",
                                   "text/x-diff",
                                   "application/x-yaml",
                                   "application/toml",
                                   "text/x-meson",
                                   NULL};
static const char *const DOC[] = {
    "application/pdf",
    "application/epub+zip",
    "application/msword",
    "application/rtf",
    "application/vnd.oasis.opendocument.*",
    "application/vnd.openxmlformats-officedocument.*",
    "application/vnd.ms-*",
    "application/postscript",
    "image/vnd.djvu",
    NULL};
static const char *const ARCHIVE[] = {"application/zip",
                                      "application/x-*tar*",
                                      "application/gzip",
                                      "application/x-7z-compressed",
                                      "application/vnd.rar",
                                      "application/x-rar*",
                                      "application/x-xz",
                                      "application/zstd",
                                      "application/x-bzip*",
                                      "application/x-lz*",
                                      "application/x-cpio",
                                      "application/x-archive",
                                      "application/x-iso9660-image",
                                      "application/vnd.debian.binary-package",
                                      "application/x-rpm",
                                      "application/x-zstd-compressed-tar",
                                      NULL};

static int any(const char *const *globs, const char *mime) {
  for (; *globs; globs++) {
    if (fnmatch(*globs, mime, 0) == 0) {
      return 1;
    }
  }
  return 0;
}

static void add(char *out, size_t cap, const char *word) {
  size_t n = strlen(out);
  snprintf(out + n, cap - n, "%s%s", n ? " " : "", word);
}

void ctui_wm_files_categories(const char *mime, char *out, size_t cap) {
  out[0] = '\0';
  static const char *const MAJOR[] = {"audio", "image", "video", "text"};
  for (size_t i = 0; i < sizeof MAJOR / sizeof *MAJOR; i++) {
    size_t n = strlen(MAJOR[i]);
    if (!strncmp(mime, MAJOR[i], n) && mime[n] == '/') {
      add(out, cap, MAJOR[i]);
    }
  }
  if (any(CODE, mime)) {
    add(out, cap, "code");
    if (strncmp(mime, "text/", 5) != 0) {
      add(out, cap, "text");
    }
  }
  if (any(DOC, mime)) {
    add(out, cap, "doc");
  }
  if (any(ARCHIVE, mime)) {
    add(out, cap, "archive");
  }
  if (!strcmp(mime, "inode/directory")) {
    add(out, cap, "dir");
  }
}

/* the last part of a name ("a/b.flac" -> "b.flac") */
static const char *base_of(const char *name) {
  const char *slash = strrchr(name, '/');
  return slash ? slash + 1 : name;
}

static void mime_of(const CTUI_WM_FILE *f, char *out, size_t cap) {
  if (f->is_dir) {
    snprintf(out, cap, "inode/directory");
  } else if (ctui_wm_mime_type_of_name(base_of(f->name), out, cap) != 0) {
    snprintf(out, cap, "application/octet-stream");
  }
}

static void get(const void *record, int field, CTUI_QUERY_VALUE *v, char *buf,
                size_t cap, void *ud) {
  (void)ud;
  const CTUI_WM_FILE *f = record;
  const char *base = base_of(f->name);
  v->has = 1;
  switch (field) {
  case CTUI_WM_FILES_F_NAME:
    v->s = base;
    break;
  case CTUI_WM_FILES_F_EXT: {
    const char *dot = f->is_dir ? NULL : strrchr(base, '.');
    v->s = dot && dot != base ? dot + 1 : "";
    break;
  }
  case CTUI_WM_FILES_F_TYPE: {
    char mime[256];
    mime_of(f, mime, sizeof mime);
    ctui_wm_files_categories(mime, buf, cap);
    v->s = buf;
    break;
  }
  case CTUI_WM_FILES_F_MIME:
    mime_of(f, buf, cap);
    v->s = buf;
    break;
  case CTUI_WM_FILES_F_SIZE:
    v->n = f->size;
    v->has = !f->is_dir;
    break;
  case CTUI_WM_FILES_F_MODIFIED:
    v->n = (long long)f->mtime;
    break;
  case CTUI_WM_FILES_F_DIR:
    v->n = f->is_dir;
    break;
  case CTUI_WM_FILES_F_LINK:
    v->n = f->is_link;
    break;
  case CTUI_WM_FILES_F_EXEC:
    v->n = f->exec;
    break;
  case CTUI_WM_FILES_F_BROKEN:
    v->n = f->broken;
    break;
  case CTUI_WM_FILES_F_EMPTY:
    v->n = !f->is_dir && !f->broken && f->size == 0;
    break;
  case CTUI_WM_FILES_F_HIDDEN:
    v->n = base[0] == '.';
    break;
  case CTUI_WM_FILES_F_PATH:
    v->s = f->name;
    break;
  case CTUI_WM_FILES_F_IN:
    snprintf(buf, cap, "%.*s", (int)(base > f->name ? base - f->name - 1 : 0),
             f->name);
    v->s = buf;
    break;
  case CTUI_WM_FILES_F_DEPTH:
    v->n = 1;
    for (const char *c = f->name; *c; c++) {
      v->n += *c == '/';
    }
    break;
  default:
    v->has = 0;
  }
}

const CTUI_QUERY_SCHEMA ctui_wm_files_schema = {FIELDS, CTUI_WM_FILES_F_COUNT,
                                                get, NULL};

const CTUI_WM_META_REC *ctui_wm_files_fields_read(CTUI_WM_FILES_FIELDS *ff,
                                                  const CTUI_WM_FILE *f,
                                                  int flags) {
  if (!ff->meta || f->is_dir || f->broken) {
    return NULL;
  }
  const char *root = ff->root_of ? ff->root_of(ff->root_ctx, f) : ff->root;
  char path[PATH_MAX];
  int n = snprintf(path, sizeof path, "%s%s%s", root,
                   root[0] && f->name[0] != '/' ? "/" : "", f->name);
  if (n < 0 || (size_t)n >= sizeof path) {
    return NULL;
  }
  if (ff->last == f && !strcmp(ff->last_path, path) &&
      (ff->last_flags & flags) == flags) {
    return ff->rec ? ff->rec : ff->hit;
  }
  if (ff->rec) {
    ff->meta->free(ff->rec);
    ff->rec = NULL;
  }
  ff->hit = NULL;
  ff->last = f;
  ff->last_flags = flags;
  memcpy(ff->last_path, path, (size_t)n + 1);
  char mime[256];
  mime_of(f, mime, sizeof mime);
  const char *base = base_of(f->name);
  if (!ff->meta->kind(base, mime)) {
    return NULL;
  }
  struct stat st;
  int cached = ff->cache && !(flags & CTUI_WM_META_COVER) &&
               stat(path, &st) == 0 && S_ISREG(st.st_mode);
  if (cached && ctui_wm_files_cache_get(ff->cache, path, &st, &ff->hit)) {
    return ff->hit;
  }
  /* not blocking on a FIFO named like a song; only files are read */
  int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
  if (fd < 0) {
    return NULL;
  }
  char err[256];
  if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
    ff->reads++;
    if (ff->meta->read(fd, base, mime, flags, &ff->rec, err, sizeof err) < 0) {
      ctui_logf(E_DBG, "[CTUI_WM:FILES] - meta: %s: %s @ tick %d\n", path, err,
                ctui_tick_advance());
    }
    if (ff->cache) {
      ctui_wm_files_cache_put(ff->cache, path, &st, ff->rec);
    }
  }
  close(fd);
  return ff->rec;
}

/* f's path from ff's root (or root_of's) into out: 0, or -1 too long */
static int path_of(const CTUI_WM_FILES_FIELDS *ff, const CTUI_WM_FILE *f,
                   char *out, size_t cap) {
  const char *root = ff->root_of ? ff->root_of(ff->root_ctx, f) : ff->root;
  int n = snprintf(out, cap, "%s%s%s", root,
                   root[0] && f->name[0] != '/' ? "/" : "", f->name);
  return n >= 0 && (size_t)n < cap ? 0 : -1;
}

const CTUI_WM_FILES_XATTRS *
ctui_wm_files_fields_xattrs(CTUI_WM_FILES_FIELDS *ff, const CTUI_WM_FILE *f) {
  char path[PATH_MAX];
  if (path_of(ff, f, path, sizeof path) != 0) {
    ff->x = (CTUI_WM_FILES_XATTRS){.rating = -1};
    return &ff->x;
  }
  if (ff->xlast != f || strcmp(ff->xlast_path, path)) {
    ff->xlast = f;
    snprintf(ff->xlast_path, sizeof ff->xlast_path, "%s", path);
    if (f->broken) {
      ff->x = (CTUI_WM_FILES_XATTRS){.rating = -1};
    } else {
      ctui_wm_files_xattrs_read(path, &ff->x);
    }
  }
  return &ff->x;
}

int ctui_wm_files_xattr_field(const CTUI_WM_FILES_FIELDS *ff, int field) {
  return field == CTUI_WM_FILES_F_TAGGED || field == CTUI_WM_FILES_F_RATING ||
         field == CTUI_WM_FILES_F_COMMENT ||
         (field >= 0 && field == ff->tag_field);
}

void ctui_wm_files_xattr_value(const CTUI_WM_FILES_FIELDS *ff, int field,
                               const CTUI_WM_FILES_XATTRS *x,
                               const CTUI_QUERY_VALUE *base,
                               CTUI_QUERY_VALUE *v, char *buf, size_t cap) {
  if (field == CTUI_WM_FILES_F_TAGGED) {
    v->has = 1;
    v->n = x->tags[0] != '\0';
  } else if (field == CTUI_WM_FILES_F_RATING) {
    v->has = x->rating >= 0;
    v->n = ctui_wm_files_stars(x->rating);
  } else if (field == CTUI_WM_FILES_F_COMMENT) {
    v->has = x->comment[0] != '\0';
    v->s = x->comment;
  } else if (field == ff->tag_field) {
    /* a note's own and the file's, one list */
    const char *note = base && base->has && base->s ? base->s : "";
    snprintf(buf, cap, "%s%s%s", note, *note && x->tags[0] ? "," : "", x->tags);
    v->has = buf[0] != '\0';
    v->s = buf;
  }
}

static void get_ff(const void *record, int field, CTUI_QUERY_VALUE *v,
                   char *buf, size_t cap, void *ud) {
  CTUI_WM_FILES_FIELDS *ff = ud;
  if (ctui_wm_files_xattr_field(ff, field)) {
    CTUI_QUERY_VALUE base = {0};
    if (field == ff->tag_field) {
      const CTUI_WM_META_REC *r = ctui_wm_files_fields_read(ff, record, 0);
      if (r) {
        base = r->v[field - CTUI_WM_FILES_F_COUNT];
      }
    }
    ctui_wm_files_xattr_value(
        ff, field, ctui_wm_files_fields_xattrs(ff, record), &base, v, buf, cap);
    return;
  }
  if (field < CTUI_WM_FILES_F_COUNT) {
    get(record, field, v, buf, cap, NULL);
    return;
  }
  const CTUI_WM_META_REC *r = ctui_wm_files_fields_read(ff, record, 0);
  if (r) {
    *v = r->v[field - CTUI_WM_FILES_F_COUNT];
  }
}

void ctui_wm_files_fields_init(CTUI_WM_FILES_FIELDS *ff,
                               const CTUI_WM_META_OPS *meta, const char *root) {
  memset(ff, 0, sizeof *ff);
  memcpy(ff->fields, FIELDS, sizeof FIELDS);
  int n = CTUI_WM_FILES_F_COUNT;
  for (int i = 0; meta && i < meta->nfields && n < CTUI_WM_FILES_FIELDS_MAX;
       i++) {
    ff->fields[n] = meta->fields[i];
    if (ff->fields[n].kind == CTUI_QUERY_AGE) {
      ff->fields[n].of += CTUI_WM_FILES_F_COUNT;
    }
    n++;
  }
  ff->meta = meta;
  ff->tag_field = -1;
  for (int i = CTUI_WM_FILES_F_COUNT; i < n; i++) {
    ff->tag_field = !strcmp(ff->fields[i].name, "tag") ? i : ff->tag_field;
  }
  ff->schema = (CTUI_QUERY_SCHEMA){ff->fields, n, get_ff, ff};
  snprintf(ff->root, sizeof ff->root, "%s", root ? root : "");
}

void ctui_wm_files_fields_fini(CTUI_WM_FILES_FIELDS *ff) {
  if (ff->rec) {
    ff->meta->free(ff->rec);
  }
  ff->rec = NULL;
  ff->hit = NULL;
  ff->last = NULL;
  ff->xlast = NULL;
}

const char *ctui_wm_files_fields_help(const CTUI_WM_FILES_FIELDS *ff, int i) {
  if (i < CTUI_WM_FILES_F_COUNT) {
    return ctui_wm_files_field_help(i);
  }
  if (i == ff->tag_field) {
    return "its tags (t sets them; Dolphin's too), a note's front matter's";
  }
  return ff->meta && i < ff->schema.nfields
             ? ff->meta->help[i - CTUI_WM_FILES_F_COUNT]
             : "";
}

const CTUI_QUERY_VALUE *ctui_wm_files_meta_value(const CTUI_WM_FILES_FIELDS *ff,
                                                 const CTUI_WM_META_REC *r,
                                                 const char *name) {
  for (int i = CTUI_WM_FILES_F_COUNT; i < ff->schema.nfields; i++) {
    if (!strcmp(ff->fields[i].name, name)) {
      const CTUI_QUERY_VALUE *v = &r->v[i - CTUI_WM_FILES_F_COUNT];
      return v->has &&
                     (ff->fields[i].kind != CTUI_QUERY_TEXT || (v->s && *v->s))
                 ? v
                 : NULL;
    }
  }
  return NULL;
}

/* a piece of a card's line: sep before it unless it starts one */
static void piece(char *out, size_t cap, int *line_start, const char *sep,
                  const char *fmt, ...) {
  size_t n = strlen(out);
  if (n + 1 >= cap) {
    return;
  }
  if (!*line_start) {
    snprintf(out + n, cap - n, "%s", sep);
    n = strlen(out);
  }
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(out + n, cap - n, fmt, ap);
  va_end(ap);
  *line_start = 0;
}

static void newline(char *out, size_t cap, int *line_start) {
  size_t n = strlen(out);
  if (!*line_start && n + 1 < cap) {
    snprintf(out + n, cap - n, "\n");
  }
  *line_start = 1;
}

static void duration(char *out, size_t cap, int *ls, long long s) {
  if (s >= 3600) {
    piece(out, cap, ls, "", "%lld:%02lld:%02lld", s / 3600, s / 60 % 60,
          s % 60);
  } else {
    piece(out, cap, ls, "", "%lld:%02lld", s / 60, s % 60);
  }
}

/* no empty line at the end */
static void trim_card(char *out) {
  size_t n = strlen(out);
  while (n && out[n - 1] == '\n') {
    out[--n] = '\0';
  }
}

void ctui_wm_files_meta_card(const CTUI_WM_FILES_FIELDS *ff,
                             const CTUI_WM_META_REC *r, char *out, size_t cap) {
  out[0] = '\0';
  if (!r || !ff->meta) {
    return;
  }
  int ls = 1;
  const CTUI_QUERY_VALUE *v, *w;
#define V(name) ctui_wm_files_meta_value(ff, r, (name))
  if (!strcmp(r->kind, "image")) {
    if ((v = V("width")) && (w = V("height"))) {
      piece(out, cap, &ls, "", "%lld \xc3\x97 %lld", v->n, w->n);
    }
    return;
  }
  if (!strcmp(r->kind, "font")) {
    if ((v = V("family"))) {
      piece(out, cap, &ls, "", "%s", v->s);
    }
    if ((v = V("style"))) {
      piece(out, cap, &ls, " ", "%s", v->s);
    }
    newline(out, cap, &ls);
    if ((v = V("weight"))) {
      piece(out, cap, &ls, "", "weight %lld", v->n);
    }
    if ((v = V("glyphs"))) {
      piece(out, cap, &ls, " \xc2\xb7 ", "%lld glyphs", v->n);
    }
    if ((v = V("variable")) && v->n) {
      piece(out, cap, &ls, " \xc2\xb7 ", "variable");
    }
    trim_card(out);
    return;
  }
  if (!strcmp(r->kind, "torrent")) {
    if ((v = V("title"))) {
      piece(out, cap, &ls, "", "%s", v->s);
    }
    newline(out, cap, &ls);
    if ((v = V("files"))) {
      piece(out, cap, &ls, "", "%lld file%s", v->n, v->n == 1 ? "" : "s");
    }
    if ((v = V("total"))) {
      char sz[32];
      ctui_wm_files_size(v->n, sz, sizeof sz);
      piece(out, cap, &ls, " \xc2\xb7 ", "%s", sz);
    }
    if ((v = V("tracker"))) {
      piece(out, cap, &ls, " \xc2\xb7 ", "%s", v->s);
    }
    trim_card(out);
    return;
  }
  if (!strcmp(r->kind, "markdown") || !strcmp(r->kind, "pdf") ||
      !strcmp(r->kind, "document")) {
    if ((v = V("title"))) {
      piece(out, cap, &ls, "", "%s", v->s);
    }
    newline(out, cap, &ls);
    if ((v = V("author"))) {
      piece(out, cap, &ls, "", "by %s", v->s);
    }
    if ((v = V("date"))) {
      piece(out, cap, &ls, " \xc2\xb7 ", "%s", v->s);
    }
    if ((v = V("pages"))) {
      piece(out, cap, &ls, " \xc2\xb7 ", "%lld page%s", v->n,
            v->n == 1 ? "" : "s");
    }
    newline(out, cap, &ls);
    if ((v = V("tag"))) {
      piece(out, cap, &ls, "", "%s: %s",
            !strcmp(r->kind, "markdown") ? "tags" : "keywords", v->s);
    }
    trim_card(out);
    return;
  }
  int video = !strcmp(r->kind, "video");
  if (video) {
    if ((v = V("title"))) {
      piece(out, cap, &ls, "", "%s", v->s);
    }
    if ((v = V("year"))) {
      piece(out, cap, &ls, " ", "(%lld)", v->n);
    }
    newline(out, cap, &ls);
    if ((v = V("length"))) {
      duration(out, cap, &ls, v->n);
    }
    if ((v = V("width")) && (w = V("height"))) {
      piece(out, cap, &ls, " \xc2\xb7 ", "%lld \xc3\x97 %lld", v->n, w->n);
    }
    if ((v = V("vcodec"))) {
      piece(out, cap, &ls, " \xc2\xb7 ", "%s", v->s);
    }
    if ((v = V("fps"))) {
      piece(out, cap, &ls, " ", "%lld fps", v->n);
    }
    newline(out, cap, &ls);
  }
  if ((v = V("artist"))) {
    piece(out, cap, &ls, "", "%s", v->s);
  }
  if (!video && (v = V("title"))) {
    piece(out, cap, &ls, " \xe2\x80\x93 ", "%s", v->s);
  }
  newline(out, cap, &ls);
  if ((v = V("album"))) {
    piece(out, cap, &ls, "", "%s", v->s);
  }
  if (!video && (v = V("year"))) {
    piece(out, cap, &ls, " ", "(%lld)", v->n);
  }
  if ((v = V("track"))) {
    piece(out, cap, &ls, " \xc2\xb7 ", "track %lld", v->n);
  }
  if ((v = V("disc"))) {
    piece(out, cap, &ls, " \xc2\xb7 ", "disc %lld", v->n);
  }
  newline(out, cap, &ls);
  if ((v = V("genre"))) {
    piece(out, cap, &ls, "", "%s", v->s);
  }
  if ((v = V("composer"))) {
    piece(out, cap, &ls, " \xc2\xb7 ", "by %s", v->s);
  }
  newline(out, cap, &ls);
  if (!video && (v = V("length"))) {
    duration(out, cap, &ls, v->n);
  }
  if ((v = V("codec"))) {
    piece(out, cap, &ls, video ? "" : " \xc2\xb7 ", "%s%s",
          video ? "sound: " : "", v->s);
  }
  if ((v = V("bits"))) {
    piece(out, cap, &ls, " ", "%lld-bit", v->n);
  }
  if ((v = V("samplerate"))) {
    if (v->n % 1000) {
      piece(out, cap, &ls, " ", "%.1f kHz", v->n / 1000.0);
    } else {
      piece(out, cap, &ls, " ", "%lld kHz", v->n / 1000);
    }
  }
  if ((v = V("channels"))) {
    if (v->n == 1 || v->n == 2) {
      piece(out, cap, &ls, " ", "%s", v->n == 1 ? "mono" : "stereo");
    } else {
      piece(out, cap, &ls, " ", "%lld ch", v->n);
    }
  }
  if ((v = V("bitrate"))) {
    piece(out, cap, &ls, " \xc2\xb7 ", "%lld kbit/s", v->n);
  }
#undef V
  trim_card(out);
}

const CTUI_WM_META_OPS *ctui_wm_files_meta(void) {
  /* once per process, like the loader's own list: a failed load isn't
   * tried (and logged) again on every keypress */
  static int tried;
  static const CTUI_WM_META_OPS *meta;
  if (!tried) {
    tried = 1;
    char err[512];
    const CTUI_WM_PLUGIN *p =
        ctui_wm_plugin_load("meta", NULL, err, sizeof err);
    meta = p ? p->meta : NULL;
    if (!meta) {
      ctui_logf(E_WRN, "[CTUI_WM:FILES] - no file fields: %s @ tick %d\n",
                p ? "no meta slot" : err, ctui_tick_advance());
    }
  }
  return meta;
}

int ctui_wm_files_filter_compile(const char *filter,
                                 const CTUI_WM_FILES_FIELDS *ff,
                                 CTUI_QUERY **out, char *err, size_t cap) {
  return ctui_query_compile(ff ? &ff->schema : &ctui_wm_files_schema, filter,
                            (long long)time(NULL), out, err, cap);
}
