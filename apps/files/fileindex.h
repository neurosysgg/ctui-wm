#ifndef CTUI_WM_FILES_FILEINDEX_H
#define CTUI_WM_FILES_FILEINDEX_H

#include "fields.h"
#include "xtags.h"

#include <stddef.h>

/* ctui-files' index of chosen folders (notes/files-search.md f6): every
 * entry below them in one file, $XDG_CACHE_HOME/ctui-files/index.json,
 * which a search reads instead of walking. Still JSON (jq reads it, a
 * broken one is rebuilt), cut into sections a reader can jump to:
 *
 *   {"ctui-files-index":1,"built":T,"meta":{"version":V,"fields":N},
 *    "count":{"dirs":D,"files":F},"at":{"dirs":[OFF,LEN],...}   (padding)
 *   ,"dirs":[[parent,"name",mtime_ns,file,count],...]
 *                                                 file: its own entry (-1
 *                                                 for a root, whose name
 *                                                 is its path); count: the
 *                                                 entries below it
 *   ,"files":[[dir,"name"],...]                   a file's id: its place
 *   ,"col.size":[...],"col.mtime":[ns,...],"col.mode":[...],
 *    "col.flags":[...]                            dense: a value per file
 *   ,"col.xtags":{"ids":[...],"vals":["a,b",...]},"col.rating":{...},
 *    "col.comment":{...}                          the attributes (xtags.h):
 *                                                 every entry's
 *   ,"meta.none":[ids]                            meta took it, read nothing
 *   ,"col.kind":{"ids":[...],"vals":[...]}        sparse: meta's kind, then
 *   ,"col.artist":{"ids":[...],"vals":[...]},...  a section per meta field
 *   }
 *
 * The header is the first line; "at" gives every section's value as a
 * byte offset and length. Names are written as they are (UTF-8 raw, so a
 * name search can scan the section's bytes), a byte that isn't UTF-8 as
 * \udcXX (Python's surrogateescape: names are bytes, JSON is text).
 * Hidden entries are in; node_modules and .git aren't (the walk's rule).
 *
 * The file is never changed in place: a build writes a new one next to
 * it (same folder, so the same file system), reads it back whole, checks
 * its counts, then renames it over the old one -- under an flock on
 * index.lock beside it, so two builds don't race; a reader keeps the copy
 * it mapped. */

/* the header's first key */
#define CTUI_WM_FILES_IX_MAGIC "ctui-files-index"

/* --- building (ixbuild.c) --- */

/* the entry's kind bits in col.flags */
enum {
  CTUI_WM_FILES_IXF_DIR = 1,
  CTUI_WM_FILES_IXF_LINK = 2,
  CTUI_WM_FILES_IXF_BROKEN = 4,
  CTUI_WM_FILES_IXF_EXEC = 8,
};

typedef struct {
  long long dirs, files;
  long long denied;    /* folders that couldn't be read */
  long long meta_read; /* files meta took (read, or found in its cache) */
  long long tagged;    /* entries with tags, a rating or a comment */
  long long bytes;     /* the file written */
  long long walk_ms, write_ms, check_ms;
} CTUI_WM_FILES_IX_STATS;

typedef struct {
  const char *const *roots; /* absolute folders */
  int nroots;
  /* meta's fields too (NULL: names, sizes, dates only); with its fields
   * cache (metacache.h) unless no_cache */
  const CTUI_WM_META_OPS *meta;
  int no_cache;
  /* now and then during the walk (every 256 folders) */
  void (*progress)(void *userdata, const CTUI_WM_FILES_IX_STATS *stats);
  void *ud;
} CTUI_WM_FILES_IX_BUILD;

/* the index of b's roots written to path (NULL: the default) as above:
 * 0, 1 when another build holds the lock (nothing done), -1 with why in
 * err (the old index left as it was) */
int ctui_wm_files_index_build(const char *path,
                              const CTUI_WM_FILES_IX_BUILD *build,
                              CTUI_WM_FILES_IX_STATS *st, char *err,
                              size_t cap);

/* the default file: $XDG_CACHE_HOME/ctui-files/index.json */
int ctui_wm_files_index_path(char *out, size_t cap);

/* --- reading (fileindex.c) --- */

typedef struct CTUI_WM_FILES_INDEX CTUI_WM_FILES_INDEX;

/* path (NULL: the default) mapped and its header read: NULL with why in
 * err (none, or not an index of this version). Sections are parsed only
 * when asked for, and kept until close */
CTUI_WM_FILES_INDEX *ctui_wm_files_index_open(const char *path, char *err,
                                              size_t cap);
void ctui_wm_files_index_close(CTUI_WM_FILES_INDEX *index);

typedef struct {
  long long built; /* when (unix time) */
  int dirs, files;
  int meta_version, meta_fields; /* 0 0: built without meta */
  long long bytes;
} CTUI_WM_FILES_IX_INFO;
void ctui_wm_files_index_info(const CTUI_WM_FILES_INDEX *index,
                              CTUI_WM_FILES_IX_INFO *out);

/* section name's value as it stands in the file (not NUL-terminated):
 * NULL when there's none */
const char *ctui_wm_files_index_section(const CTUI_WM_FILES_INDEX *index,
                                        const char *name, size_t *len);
/* the i-th section's name (NULL past the last) */
const char *ctui_wm_files_index_section_name(const CTUI_WM_FILES_INDEX *index,
                                             int i);

/* the folders and files read (once; every call below needs them): 0, or
 * -1 when they're broken (the index wants rebuilding) */
int ctui_wm_files_index_tables(CTUI_WM_FILES_INDEX *index);

typedef struct {
  int parent; /* -1 for a root */
  int file;   /* its own entry (-1 for a root) */
  long long mtime_ns;
  const char *name; /* a root's: its path */
  long long count;  /* the entries below it, at any depth */
} CTUI_WM_FILES_IX_DIR;
/* the folders alone read (once; dir() and find_dir() need only them): 0,
 * or -1 when they're broken */
int ctui_wm_files_index_dirs(CTUI_WM_FILES_INDEX *index);
/* folder i (0 .. dirs-1) */
const CTUI_WM_FILES_IX_DIR *
ctui_wm_files_index_dir(const CTUI_WM_FILES_INDEX *index, int i);
/* the folder at abs (an absolute path, no "." / ".." / trailing '/'):
 * its id, -1 when the index doesn't hold it */
int ctui_wm_files_index_find_dir(const CTUI_WM_FILES_INDEX *index,
                                 const char *abs);
/* file id's folder and name */
int ctui_wm_files_index_file_dir(const CTUI_WM_FILES_INDEX *index, int id);
/* (its bytes, not NUL-terminated, and *len) */
const char *ctui_wm_files_index_name(const CTUI_WM_FILES_INDEX *index, int id,
                                     size_t *len);
/* the absolute path of file id (or of folder dir with id -1) into out:
 * its length, 0 when it doesn't fit */
size_t ctui_wm_files_index_path_of(const CTUI_WM_FILES_INDEX *index, int dir,
                                   int id, char *out, size_t cap);

/* a dense column (col.size, col.mtime, col.mode, col.flags): a value per
 * file, NULL when it's missing or broken */
const long long *ctui_wm_files_index_dense(CTUI_WM_FILES_INDEX *index,
                                           const char *name);

/* a sparse column (col.kind, col.<meta field>): n ids, ascending, and a
 * value each -- a number in num, or a text in str (the other NULL) */
typedef struct {
  int n;
  const int *ids;
  const long long *num;
  const char *const *str;
} CTUI_WM_FILES_IX_SPARSE;
/* 0, or -1 when it's missing or broken */
int ctui_wm_files_index_sparse(CTUI_WM_FILES_INDEX *index, const char *name,
                               CTUI_WM_FILES_IX_SPARSE *out);

/* a list of ids (meta.none; later the tags'): how many, -1 when it's
 * missing or broken */
int ctui_wm_files_index_ids(CTUI_WM_FILES_INDEX *index, const char *name,
                            const int **ids);

/* the folders the index at path was built from (its first line's, read
 * even when the rest is broken) into out: how many, 0 none (or no
 * index) */
int ctui_wm_files_index_roots(const char *path, char (*out)[PATH_MAX], int max);

/* the file it was opened from */
const char *ctui_wm_files_index_file(const CTUI_WM_FILES_INDEX *index);

/* --- the change file (ixchanges.c) ---
 *
 * index.changes beside the index: what searches found changed since the
 * rebuild, a JSON line per folder whose mtime isn't the index's (or that
 * isn't in it at all), with what's new in it and what's gone:
 *
 *   {"dir":ABS,"mtime_ns":N,"whole":false,
 *    "add":[["name",size,mtime_ns,mode,flags],...],"gone":["name",...]}
 *
 * whole: a folder new since the index, its entries all of it (gone
 * empty). Names as the index writes them. Appended once per folder and
 * mtime (O_APPEND, one write a line, under an flock on index.lock not
 * waited for: while a rebuild holds it nothing's noted, the rebuild sees
 * it all), read back by the next search -- a folder still at a noted
 * mtime isn't read again. A rebuild removes it; how many folders it names
 * decides when the index wants rebuilding. */

/* an entry as noted */
typedef struct {
  const char *name;
  long long size, mtime_ns;
  unsigned mode;
  int flags; /* CTUI_WM_FILES_IXF_* */
} CTUI_WM_FILES_IX_ENTRY;

/* a folder as noted */
typedef struct {
  int whole;
  int nadd, ngone;
  const CTUI_WM_FILES_IX_ENTRY *add;
  const char *const *gone;
} CTUI_WM_FILES_IX_NOTE;

typedef struct CTUI_WM_FILES_IX_CHANGES CTUI_WM_FILES_IX_CHANGES;

/* the change file beside index (the index's path) read: NULL on no
 * memory (a missing file is an empty one; a broken line is passed over) */
CTUI_WM_FILES_IX_CHANGES *ctui_wm_files_index_changes_open(const char *index);
/* folder dir (absolute) as noted at mtime_ns: NULL when it isn't (valid
 * until close) */
const CTUI_WM_FILES_IX_NOTE *
ctui_wm_files_index_changes_get(const CTUI_WM_FILES_IX_CHANGES *changes,
                                const char *dir, long long mtime_ns);
/* folder dir seen at mtime_ns as `note` says: appended unless it's there */
void ctui_wm_files_index_changes_note(CTUI_WM_FILES_IX_CHANGES *changes,
                                      const char *dir, long long mtime_ns,
                                      const CTUI_WM_FILES_IX_NOTE *note);
/* the folders it names (each once) */
int ctui_wm_files_index_changes_count(const CTUI_WM_FILES_IX_CHANGES *changes);

/* a file's tags, rating and comment as ctui-files set them since the
 * rebuild (an attribute change touches no folder's mtime): a line
 * {"file":ABS,"tags":"a,b","rating":N,"comment":"..."} each, the last for
 * a file standing */
void ctui_wm_files_index_changes_xattrs(CTUI_WM_FILES_IX_CHANGES *changes,
                                        const char *path,
                                        const CTUI_WM_FILES_XATTRS *x);
/* the i-th file noted so (NULL past the last), its attributes in *x */
const char *
ctui_wm_files_index_changes_file(const CTUI_WM_FILES_IX_CHANGES *changes, int i,
                                 const CTUI_WM_FILES_XATTRS **x);
void ctui_wm_files_index_changes_close(CTUI_WM_FILES_IX_CHANGES *changes);
/* index's change file's path into out */
int ctui_wm_files_index_changes_path(const char *index, char *out, size_t cap);
/* the lock beside index (index.lock): held by a rebuild throughout */
int ctui_wm_files_index_lock_path(const char *index, char *out, size_t cap);

/* the index wants rebuilding: its change file names more than a 20th of
 * its folders (or 256, for a small one). 1 yes, 0 no, -1 no index */
#define CTUI_WM_FILES_IX_STALE_SHARE 20
int ctui_wm_files_index_stale(const char *index);

/* `ctui-files --index-rebuild [DIR...]` (argv[0] the option): the folders
 * given, else the index's own roots, else $HOME */
int ctui_wm_files_index_rebuild_main(int argc, char **argv, FILE *out,
                                     FILE *err);
/* `ctui-files --index-info`: its roots, counts, sections and how long
 * reading them takes */
int ctui_wm_files_index_info_main(FILE *out, FILE *err);

#endif
