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
  size_t len = strlen(out);
  snprintf(out + len, cap - len, "%s%s", len ? " " : "", word);
}

void ctui_wm_files_categories(const char *mime, char *out, size_t cap) {
  out[0] = '\0';
  static const char *const MAJOR[] = {"audio", "image", "video", "text"};

  for (size_t i = 0; i < sizeof MAJOR / sizeof *MAJOR; i++) {
    size_t len = strlen(MAJOR[i]);
    if (!strncmp(mime, MAJOR[i], len) && mime[len] == '/') {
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

static void mime_of(const CTUI_WM_FILE *file, char *out, size_t cap) {
  if (file->is_dir) {
    snprintf(out, cap, "inode/directory");
  }

  else if (ctui_wm_mime_type_of_name(base_of(file->name), out, cap) != 0) {
    snprintf(out, cap, "application/octet-stream");
  }
}

static void get(const void *record, int field, CTUI_QUERY_VALUE *value,
                char *buf, size_t cap, void *ctx) {
  (void)ctx;
  const CTUI_WM_FILE *file = record;
  const char *base = base_of(file->name);

  value->has = 1;
  switch (field) {
  case CTUI_WM_FILES_F_NAME:
    value->s = base;
    break;
  case CTUI_WM_FILES_F_EXT: {
    const char *dot = file->is_dir ? NULL : strrchr(base, '.');
    value->s = dot && dot != base ? dot + 1 : "";
    break;
  }

  case CTUI_WM_FILES_F_TYPE: {
    char mime[256];
    mime_of(file, mime, sizeof mime);
    ctui_wm_files_categories(mime, buf, cap);
    value->s = buf;
    break;
  }

  case CTUI_WM_FILES_F_MIME:
    mime_of(file, buf, cap);
    value->s = buf;
    break;
  case CTUI_WM_FILES_F_SIZE:
    value->n = file->size;
    value->has = !file->is_dir;
    break;
  case CTUI_WM_FILES_F_MODIFIED:
    value->n = (long long)file->mtime;
    break;
  case CTUI_WM_FILES_F_DIR:
    value->n = file->is_dir;
    break;
  case CTUI_WM_FILES_F_LINK:
    value->n = file->is_link;
    break;
  case CTUI_WM_FILES_F_EXEC:
    value->n = file->exec;
    break;
  case CTUI_WM_FILES_F_BROKEN:
    value->n = file->broken;
    break;
  case CTUI_WM_FILES_F_EMPTY:
    value->n = !file->is_dir && !file->broken && file->size == 0;
    break;
  case CTUI_WM_FILES_F_HIDDEN:
    value->n = base[0] == '.';
    break;
  case CTUI_WM_FILES_F_PATH:
    value->s = file->name;
    break;
  case CTUI_WM_FILES_F_IN:
    snprintf(buf, cap, "%.*s",
             (int)(base > file->name ? base - file->name - 1 : 0), file->name);
    value->s = buf;
    break;
  case CTUI_WM_FILES_F_DEPTH:
    value->n = 1;
    for (const char *c = file->name; *c; c++) {
      value->n += *c == '/';
    }

    break;
  default:
    value->has = 0;
  }
}

const CTUI_QUERY_SCHEMA ctui_wm_files_schema = {FIELDS, CTUI_WM_FILES_F_COUNT,
                                                get, NULL};

const CTUI_WM_META_REC *ctui_wm_files_fields_read(CTUI_WM_FILES_FIELDS *fields,
                                                  const CTUI_WM_FILE *file,
                                                  int flags) {
  if (!fields->meta || file->is_dir || file->broken) {
    return NULL;
  }

  const char *root =
      fields->root_of ? fields->root_of(fields->root_ctx, file) : fields->root;
  char path[PATH_MAX];
  int written =
      snprintf(path, sizeof path, "%s%s%s", root,
               root[0] && file->name[0] != '/' ? "/" : "", file->name);

  if (written < 0 || (size_t)written >= sizeof path) {
    return NULL;
  }

  if (fields->last == file && !strcmp(fields->last_path, path) &&
      (fields->last_flags & flags) == flags) {
    return fields->rec ? fields->rec : fields->hit;
  }

  if (fields->rec) {
    fields->meta->free(fields->rec);
    fields->rec = NULL;
  }

  fields->hit = NULL;
  fields->last = file;
  fields->last_flags = flags;
  memcpy(fields->last_path, path, (size_t)written + 1);
  char mime[256];
  mime_of(file, mime, sizeof mime);
  const char *base = base_of(file->name);

  if (!fields->meta->kind(base, mime)) {
    return NULL;
  }

  struct stat file_info;
  int cached = fields->cache && !(flags & CTUI_WM_META_COVER) &&
               stat(path, &file_info) == 0 && S_ISREG(file_info.st_mode);

  if (cached &&
      ctui_wm_files_cache_get(fields->cache, path, &file_info, &fields->hit)) {
    return fields->hit;
  }

  /* not blocking on a FIFO named like a song; only files are read */
  int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
  if (fd < 0) {
    return NULL;
  }

  char err[256];
  if (fstat(fd, &file_info) == 0 && S_ISREG(file_info.st_mode)) {
    fields->reads++;
    if (fields->meta->read(fd, base, mime, flags, &fields->rec, err,
                           sizeof err) < 0) {
      ctui_logf(E_DBG, "[CTUI_WM:FILES] - meta: %s: %s @ tick %d\n", path, err,
                ctui_tick_advance());
    }

    if (fields->cache) {
      ctui_wm_files_cache_put(fields->cache, path, &file_info, fields->rec);
    }
  }

  close(fd);
  return fields->rec;
}

/* `file`'s path from `fields`'s root (or root_of's) into out: 0, or -1 too
 * long */
static int path_of(const CTUI_WM_FILES_FIELDS *fields, const CTUI_WM_FILE *file,
                   char *out, size_t cap) {
  const char *root =
      fields->root_of ? fields->root_of(fields->root_ctx, file) : fields->root;
  int written =
      snprintf(out, cap, "%s%s%s", root,
               root[0] && file->name[0] != '/' ? "/" : "", file->name);
  return written >= 0 && (size_t)written < cap ? 0 : -1;
}

const CTUI_WM_FILES_XATTRS *
ctui_wm_files_fields_xattrs(CTUI_WM_FILES_FIELDS *fields,
                            const CTUI_WM_FILE *file) {
  char path[PATH_MAX];
  if (path_of(fields, file, path, sizeof path) != 0) {
    fields->x = (CTUI_WM_FILES_XATTRS){.rating = -1};
    return &fields->x;
  }

  if (fields->xlast != file || strcmp(fields->xlast_path, path)) {
    fields->xlast = file;
    snprintf(fields->xlast_path, sizeof fields->xlast_path, "%s", path);

    if (file->broken) {
      fields->x = (CTUI_WM_FILES_XATTRS){.rating = -1};
    }

    else {
      ctui_wm_files_xattrs_read(path, &fields->x);
    }
  }

  return &fields->x;
}

int ctui_wm_files_xattr_field(const CTUI_WM_FILES_FIELDS *fields, int field) {
  return field == CTUI_WM_FILES_F_TAGGED || field == CTUI_WM_FILES_F_RATING ||
         field == CTUI_WM_FILES_F_COMMENT ||
         (field >= 0 && field == fields->tag_field);
}

void ctui_wm_files_xattr_value(const CTUI_WM_FILES_FIELDS *fields, int field,
                               const CTUI_WM_FILES_XATTRS *x,
                               const CTUI_QUERY_VALUE *base,
                               CTUI_QUERY_VALUE *value, char *buf, size_t cap) {
  if (field == CTUI_WM_FILES_F_TAGGED) {
    value->has = 1;
    value->n = x->tags[0] != '\0';
  }

  else if (field == CTUI_WM_FILES_F_RATING) {
    value->has = x->rating >= 0;
    value->n = ctui_wm_files_stars(x->rating);
  }

  else if (field == CTUI_WM_FILES_F_COMMENT) {
    value->has = x->comment[0] != '\0';
    value->s = x->comment;
  }

  else if (field == fields->tag_field) {
    /* a note's own and the file's, one list */
    const char *note = base && base->has && base->s ? base->s : "";
    snprintf(buf, cap, "%s%s%s", note, *note && x->tags[0] ? "," : "", x->tags);
    value->has = buf[0] != '\0';
    value->s = buf;
  }
}

static void get_ff(const void *record, int field, CTUI_QUERY_VALUE *value,
                   char *buf, size_t cap, void *ctx) {
  CTUI_WM_FILES_FIELDS *fields = ctx;
  if (ctui_wm_files_xattr_field(fields, field)) {
    CTUI_QUERY_VALUE base = {0};
    if (field == fields->tag_field) {
      const CTUI_WM_META_REC *rec =
          ctui_wm_files_fields_read(fields, record, 0);
      if (rec) {
        base = rec->v[field - CTUI_WM_FILES_F_COUNT];
      }
    }

    ctui_wm_files_xattr_value(fields, field,
                              ctui_wm_files_fields_xattrs(fields, record),
                              &base, value, buf, cap);
    return;
  }

  if (field < CTUI_WM_FILES_F_COUNT) {
    get(record, field, value, buf, cap, NULL);
    return;
  }

  const CTUI_WM_META_REC *meta_rec =
      ctui_wm_files_fields_read(fields, record, 0);
  if (meta_rec) {
    *value = meta_rec->v[field - CTUI_WM_FILES_F_COUNT];
  }
}

void ctui_wm_files_fields_init(CTUI_WM_FILES_FIELDS *files_fields,
                               const CTUI_WM_META_OPS *meta, const char *root) {
  memset(files_fields, 0, sizeof *files_fields);
  memcpy(files_fields->fields, FIELDS, sizeof FIELDS);
  int count = CTUI_WM_FILES_F_COUNT;

  for (int i = 0; meta && i < meta->nfields && count < CTUI_WM_FILES_FIELDS_MAX;
       i++) {
    files_fields->fields[count] = meta->fields[i];
    if (files_fields->fields[count].kind == CTUI_QUERY_AGE) {
      files_fields->fields[count].of += CTUI_WM_FILES_F_COUNT;
    }

    count++;
  }

  files_fields->meta = meta;
  files_fields->tag_field = -1;

  for (int i = CTUI_WM_FILES_F_COUNT; i < count; i++) {
    files_fields->tag_field = !strcmp(files_fields->fields[i].name, "tag")
                                  ? i
                                  : files_fields->tag_field;
  }

  files_fields->schema =
      (CTUI_QUERY_SCHEMA){files_fields->fields, count, get_ff, files_fields};
  snprintf(files_fields->root, sizeof files_fields->root, "%s",
           root ? root : "");
}

void ctui_wm_files_fields_fini(CTUI_WM_FILES_FIELDS *fields) {
  if (fields->rec) {
    fields->meta->free(fields->rec);
  }

  fields->rec = NULL;
  fields->hit = NULL;
  fields->last = NULL;
  fields->xlast = NULL;
}

const char *ctui_wm_files_fields_help(const CTUI_WM_FILES_FIELDS *fields,
                                      int i) {
  if (i < CTUI_WM_FILES_F_COUNT) {
    return ctui_wm_files_field_help(i);
  }

  if (i == fields->tag_field) {
    return "its tags (t sets them; Dolphin's too), a note's front matter's";
  }

  return fields->meta && i < fields->schema.nfields
             ? fields->meta->help[i - CTUI_WM_FILES_F_COUNT]
             : "";
}

const CTUI_QUERY_VALUE *
ctui_wm_files_meta_value(const CTUI_WM_FILES_FIELDS *files_fields,
                         const CTUI_WM_META_REC *rec, const char *name) {
  for (int i = CTUI_WM_FILES_F_COUNT; i < files_fields->schema.nfields; i++) {
    if (!strcmp(files_fields->fields[i].name, name)) {
      const CTUI_QUERY_VALUE *value = &rec->v[i - CTUI_WM_FILES_F_COUNT];
      return value->has && (files_fields->fields[i].kind != CTUI_QUERY_TEXT ||
                            (value->s && *value->s))
                 ? value
                 : NULL;
    }
  }

  return NULL;
}

/* a piece of a card's line: sep before it unless it starts one */
static void piece(char *out, size_t cap, int *line_start, const char *sep,
                  const char *fmt, ...) {
  size_t len = strlen(out);
  if (len + 1 >= cap) {
    return;
  }

  if (!*line_start) {
    snprintf(out + len, cap - len, "%s", sep);
    len = strlen(out);
  }

  va_list ap;
  va_start(ap, fmt);
  vsnprintf(out + len, cap - len, fmt, ap);
  va_end(ap);
  *line_start = 0;
}

static void newline(char *out, size_t cap, int *line_start) {
  size_t len = strlen(out);
  if (!*line_start && len + 1 < cap) {
    snprintf(out + len, cap - len, "\n");
  }

  *line_start = 1;
}

static void duration(char *out, size_t cap, int *secs_shown,
                     long long seconds) {
  if (seconds >= 3600) {
    piece(out, cap, secs_shown, "", "%lld:%02lld:%02lld", seconds / 3600,
          seconds / 60 % 60, seconds % 60);
  }

  else {
    piece(out, cap, secs_shown, "", "%lld:%02lld", seconds / 60, seconds % 60);
  }
}

/* no empty line at the end */
static void trim_card(char *out) {
  size_t len = strlen(out);
  while (len && out[len - 1] == '\n') {
    out[--len] = '\0';
  }
}

void ctui_wm_files_meta_card(const CTUI_WM_FILES_FIELDS *fields,
                             const CTUI_WM_META_REC *rec, char *out,
                             size_t cap) {
  out[0] = '\0';
  if (!rec || !fields->meta) {
    return;
  }

  int last = 1;
  const CTUI_QUERY_VALUE *value;
  const CTUI_QUERY_VALUE *w;
#define V(name) ctui_wm_files_meta_value(fields, rec, (name))
  if (!strcmp(rec->kind, "image")) {
    if ((value = V("width")) && (w = V("height"))) {
      piece(out, cap, &last, "", "%lld \xc3\x97 %lld", value->n, w->n);
    }

    return;
  }

  if (!strcmp(rec->kind, "font")) {
    if ((value = V("family"))) {
      piece(out, cap, &last, "", "%s", value->s);
    }

    if ((value = V("style"))) {
      piece(out, cap, &last, " ", "%s", value->s);
    }

    newline(out, cap, &last);
    if ((value = V("weight"))) {
      piece(out, cap, &last, "", "weight %lld", value->n);
    }

    if ((value = V("glyphs"))) {
      piece(out, cap, &last, " \xc2\xb7 ", "%lld glyphs", value->n);
    }

    if ((value = V("variable")) && value->n) {
      piece(out, cap, &last, " \xc2\xb7 ", "variable");
    }

    trim_card(out);
    return;
  }

  if (!strcmp(rec->kind, "torrent")) {
    if ((value = V("title"))) {
      piece(out, cap, &last, "", "%s", value->s);
    }

    newline(out, cap, &last);
    if ((value = V("files"))) {
      piece(out, cap, &last, "", "%lld file%s", value->n,
            value->n == 1 ? "" : "s");
    }

    if ((value = V("total"))) {
      char size_text[32];
      ctui_wm_files_size(value->n, size_text, sizeof size_text);
      piece(out, cap, &last, " \xc2\xb7 ", "%s", size_text);
    }

    if ((value = V("tracker"))) {
      piece(out, cap, &last, " \xc2\xb7 ", "%s", value->s);
    }

    trim_card(out);
    return;
  }

  if (!strcmp(rec->kind, "markdown") || !strcmp(rec->kind, "pdf") ||
      !strcmp(rec->kind, "document")) {
    if ((value = V("title"))) {
      piece(out, cap, &last, "", "%s", value->s);
    }

    newline(out, cap, &last);
    if ((value = V("author"))) {
      piece(out, cap, &last, "", "by %s", value->s);
    }

    if ((value = V("date"))) {
      piece(out, cap, &last, " \xc2\xb7 ", "%s", value->s);
    }

    if ((value = V("pages"))) {
      piece(out, cap, &last, " \xc2\xb7 ", "%lld page%s", value->n,
            value->n == 1 ? "" : "s");
    }

    newline(out, cap, &last);
    if ((value = V("tag"))) {
      piece(out, cap, &last, "", "%s: %s",
            !strcmp(rec->kind, "markdown") ? "tags" : "keywords", value->s);
    }

    trim_card(out);
    return;
  }

  int video = !strcmp(rec->kind, "video");
  if (video) {
    if ((value = V("title"))) {
      piece(out, cap, &last, "", "%s", value->s);
    }

    if ((value = V("year"))) {
      piece(out, cap, &last, " ", "(%lld)", value->n);
    }

    newline(out, cap, &last);
    if ((value = V("length"))) {
      duration(out, cap, &last, value->n);
    }

    if ((value = V("width")) && (w = V("height"))) {
      piece(out, cap, &last, " \xc2\xb7 ", "%lld \xc3\x97 %lld", value->n,
            w->n);
    }

    if ((value = V("vcodec"))) {
      piece(out, cap, &last, " \xc2\xb7 ", "%s", value->s);
    }

    if ((value = V("fps"))) {
      piece(out, cap, &last, " ", "%lld fps", value->n);
    }

    newline(out, cap, &last);
  }

  if ((value = V("artist"))) {
    piece(out, cap, &last, "", "%s", value->s);
  }

  if (!video && (value = V("title"))) {
    piece(out, cap, &last, " \xe2\x80\x93 ", "%s", value->s);
  }

  newline(out, cap, &last);
  if ((value = V("album"))) {
    piece(out, cap, &last, "", "%s", value->s);
  }

  if (!video && (value = V("year"))) {
    piece(out, cap, &last, " ", "(%lld)", value->n);
  }

  if ((value = V("track"))) {
    piece(out, cap, &last, " \xc2\xb7 ", "track %lld", value->n);
  }

  if ((value = V("disc"))) {
    piece(out, cap, &last, " \xc2\xb7 ", "disc %lld", value->n);
  }

  newline(out, cap, &last);
  if ((value = V("genre"))) {
    piece(out, cap, &last, "", "%s", value->s);
  }

  if ((value = V("composer"))) {
    piece(out, cap, &last, " \xc2\xb7 ", "by %s", value->s);
  }

  newline(out, cap, &last);
  if (!video && (value = V("length"))) {
    duration(out, cap, &last, value->n);
  }

  if ((value = V("codec"))) {
    piece(out, cap, &last, video ? "" : " \xc2\xb7 ", "%s%s",
          video ? "sound: " : "", value->s);
  }

  if ((value = V("bits"))) {
    piece(out, cap, &last, " ", "%lld-bit", value->n);
  }

  if ((value = V("samplerate"))) {
    if (value->n % 1000) {
      piece(out, cap, &last, " ", "%.1f kHz", value->n / 1000.0);
    }

    else {
      piece(out, cap, &last, " ", "%lld kHz", value->n / 1000);
    }
  }

  if ((value = V("channels"))) {
    if (value->n == 1 || value->n == 2) {
      piece(out, cap, &last, " ", "%s", value->n == 1 ? "mono" : "stereo");
    }

    else {
      piece(out, cap, &last, " ", "%lld ch", value->n);
    }
  }

  if ((value = V("bitrate"))) {
    piece(out, cap, &last, " \xc2\xb7 ", "%lld kbit/s", value->n);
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
    const CTUI_WM_PLUGIN *plugin =
        ctui_wm_plugin_load("meta", NULL, err, sizeof err);

    meta = plugin ? plugin->meta : NULL;
    if (!meta) {
      ctui_logf(E_WRN, "[CTUI_WM:FILES] - no file fields: %s @ tick %d\n",
                plugin ? "no meta slot" : err, ctui_tick_advance());
    }
  }

  return meta;
}

int ctui_wm_files_filter_compile(const char *filter,
                                 const CTUI_WM_FILES_FIELDS *fields,
                                 CTUI_QUERY **out, char *err, size_t cap) {
  return ctui_query_compile(fields ? &fields->schema : &ctui_wm_files_schema,
                            filter, (long long)time(NULL), out, err, cap);
}
