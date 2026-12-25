#ifndef CTUI_WM_FILES_FIELDS_H
#define CTUI_WM_FILES_FIELDS_H

#include "dir.h"
#include "xtags.h"

#include "base/plugin.h"
#include "query/query.h"

#include <limits.h>
#include <stddef.h>

/* What a query (ctui's query/query.h) can ask of a file: its name and
 * type, size, date and flags. ctrl+f's folder filter matches the loaded
 * folder's entries against them; the search (notes/files-search.md f1)
 * walks with the same fields. The kinds' fields (audio tags, a photo's
 * camera) come from plugins/meta: CTUI_WM_FILES_FIELDS below appends them,
 * read from the file itself when a query asks. */

enum {
  CTUI_WM_FILES_F_NAME,
  CTUI_WM_FILES_F_EXT,  /* the suffix after the last '.', none for a dir */
  CTUI_WM_FILES_F_TYPE, /* its categories: "audio", "code text", "dir" */
  CTUI_WM_FILES_F_MIME, /* by name (globs2), "inode/directory" */
  CTUI_WM_FILES_F_SIZE,
  CTUI_WM_FILES_F_MODIFIED,
  CTUI_WM_FILES_F_AGE,
  CTUI_WM_FILES_F_DIR,
  CTUI_WM_FILES_F_LINK,
  CTUI_WM_FILES_F_EXEC,
  CTUI_WM_FILES_F_BROKEN,
  CTUI_WM_FILES_F_EMPTY, /* a file of 0 bytes */
  CTUI_WM_FILES_F_HIDDEN,
  /* where it is: a search's entries are named by their path from where
   * it started ("a/b.flac"), a folder's by their own name */
  CTUI_WM_FILES_F_PATH,  /* the entry's name as it stands: "a/b.flac" */
  CTUI_WM_FILES_F_IN,    /* the folder part: "a" ("" in the start folder) */
  CTUI_WM_FILES_F_DEPTH, /* 1 in the start folder itself */
  /* its extended attributes (xtags.h): read only through a
   * CTUI_WM_FILES_FIELDS (they need the file's path) */
  CTUI_WM_FILES_F_TAGGED,  /* tags of its own (user.xdg.tags) */
  CTUI_WM_FILES_F_RATING,  /* stars 0-5 (user.baloo.rating) */
  CTUI_WM_FILES_F_COMMENT, /* user.xdg.comment */
  CTUI_WM_FILES_F_COUNT
};

/* records CTUI_WM_FILE: name, ext, type, hidden are the last part of
 * its name */
extern const CTUI_QUERY_SCHEMA ctui_wm_files_schema;

/* field i's line of help (what --fields prints) */
const char *ctui_wm_files_field_help(int field);

/* a type's categories, space-separated, into out: audio image video text
 * code doc archive dir (code is text too); "" for none */
void ctui_wm_files_categories(const char *mime, char *out, size_t cap);

/* fields.h's fields and meta's after them (none without the plugin): a
 * schema over CTUI_WM_FILE records named from a folder (root, or root_of's
 * for a record). A meta field opens the file only when meta's kind() takes
 * its name, and a record's file is read once while it's the one asked
 * about. A query compiled against .schema keeps it by pointer. */
#define CTUI_WM_FILES_FIELDS_MAX 64

typedef struct CTUI_WM_FILES_FIELDS CTUI_WM_FILES_FIELDS;
struct CTUI_WM_FILES_FIELDS {
  CTUI_QUERY_SCHEMA schema;
  CTUI_QUERY_FIELD fields[CTUI_WM_FILES_FIELDS_MAX];
  const CTUI_WM_META_OPS *meta;
  char root[PATH_MAX];
  /* the folder a record's name starts from, when records come from
   * several (NULL: root) */
  const char *(*root_of)(void *ctx, const CTUI_WM_FILE *file);
  void *root_ctx;
  /* the record read last */
  const CTUI_WM_FILE *last;
  char last_path[PATH_MAX];
  int last_flags;
  CTUI_WM_META_REC *rec;       /* meta's, or NULL */
  const CTUI_WM_META_REC *hit; /* the cache's, or NULL */
  long long reads;             /* files opened */
  /* records kept between searches (metacache.h; NULL: none) */
  struct CTUI_WM_FILES_CACHE *cache;
  /* meta's `tag` (-1: none): a note's front matter, and the file's own
   * tags with it */
  int tag_field;
  /* the attributes of the record read last */
  const CTUI_WM_FILE *xlast;
  char xlast_path[PATH_MAX];
  CTUI_WM_FILES_XATTRS x;
};

/* f's tags, rating and comment (kept until another record's are read) */
const CTUI_WM_FILES_XATTRS *
ctui_wm_files_fields_xattrs(CTUI_WM_FILES_FIELDS *fields,
                            const CTUI_WM_FILE *file);
/* a field's value from x: one of the attribute fields, or the tag field
 * (base: meta's own value of it, NULL for none) -- what an index's
 * columns answer with too */
void ctui_wm_files_xattr_value(const CTUI_WM_FILES_FIELDS *fields, int field,
                               const CTUI_WM_FILES_XATTRS *x,
                               const CTUI_QUERY_VALUE *base,
                               CTUI_QUERY_VALUE *value, char *buf, size_t cap);
/* field is one read from the attributes (the tag field included) */
int ctui_wm_files_xattr_field(const CTUI_WM_FILES_FIELDS *fields, int field);

/* `files_fields` over meta's fields too (NULL: fields.h's only), names from
 * root */
void ctui_wm_files_fields_init(CTUI_WM_FILES_FIELDS *files_fields,
                               const CTUI_WM_META_OPS *meta, const char *root);
void ctui_wm_files_fields_fini(CTUI_WM_FILES_FIELDS *fields);
/* field i's line of help, its kind's name */
const char *ctui_wm_files_fields_help(const CTUI_WM_FILES_FIELDS *fields,
                                      int i);
/* f's file read by meta (flags: CTUI_WM_META_COVER), or found in `fields`'s
 * cache (not with a cover asked for): NULL when no provider takes it, it
 * can't be read or there's no meta. Kept in `fields`
 * until another record is asked about (or flags ask for more) */
const CTUI_WM_META_REC *ctui_wm_files_fields_read(CTUI_WM_FILES_FIELDS *fields,
                                                  const CTUI_WM_FILE *file,
                                                  int flags);
/* r's value of the meta field called name: NULL when it has none (or an
 * empty text) */
const CTUI_QUERY_VALUE *
ctui_wm_files_meta_value(const CTUI_WM_FILES_FIELDS *files_fields,
                         const CTUI_WM_META_REC *rec, const char *name);

/* r's fields as the preview's lines ('\n' between) into out: a song's
 * "Artist – Title", "Album (1998) · track 3 · disc 2", genre and composer,
 * "3:25 · FLAC 24-bit 48 kHz stereo · 2304 kbit/s"; a picture's
 * "4000 × 3000". "" when it says nothing */
void ctui_wm_files_meta_card(const CTUI_WM_FILES_FIELDS *fields,
                             const CTUI_WM_META_REC *rec, char *out,
                             size_t cap);

/* the meta plugin, loaded the first time (NULL: not there, logged) */
const CTUI_WM_META_OPS *ctui_wm_files_meta(void);

/* filter as a query over d's entries (CTUI_WM_FILE records): 0, or -1
 * with the error in err (filter is then plain text: a name substring).
 * `fields` NULL: fields.h's fields only */
int ctui_wm_files_filter_compile(const char *filter,
                                 const CTUI_WM_FILES_FIELDS *fields,
                                 CTUI_QUERY **out, char *err, size_t cap);

#endif
