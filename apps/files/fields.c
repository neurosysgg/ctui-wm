/* ctui-files' query fields (fields.h) */
#define _GNU_SOURCE

#include "fields.h"

#include "xdg/mime.h"

#include <fnmatch.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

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
};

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

static void mime_of(const CTUI_WM_FILE *f, char *out, size_t cap) {
  if (f->is_dir) {
    snprintf(out, cap, "inode/directory");
  } else if (ctui_wm_mime_type_of_name(f->name, out, cap) != 0) {
    snprintf(out, cap, "application/octet-stream");
  }
}

static void get(const void *record, int field, CTUI_QUERY_VALUE *v, char *buf,
                size_t cap, void *ud) {
  (void)ud;
  const CTUI_WM_FILE *f = record;
  v->has = 1;
  switch (field) {
  case CTUI_WM_FILES_F_NAME:
    v->s = f->name;
    break;
  case CTUI_WM_FILES_F_EXT: {
    const char *dot = f->is_dir ? NULL : strrchr(f->name, '.');
    v->s = dot && dot != f->name ? dot + 1 : "";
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
    v->n = f->name[0] == '.';
    break;
  default:
    v->has = 0;
  }
}

const CTUI_QUERY_SCHEMA ctui_wm_files_schema = {FIELDS, CTUI_WM_FILES_F_COUNT,
                                                get, NULL};

int ctui_wm_files_filter_compile(const char *filter, CTUI_QUERY **out,
                                 char *err, size_t cap) {
  return ctui_query_compile(&ctui_wm_files_schema, filter,
                            (long long)time(NULL), out, err, cap);
}
