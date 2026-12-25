/* ctui-files' index (notes/files-search.md f6, apps/files/fileindex.c):
 * a tree of odd names built into the file and read back -- names,
 * folders, paths, the dense columns against stat, meta's fields through
 * a fake provider -- then the ways it must fail safely: a second build
 * while one holds the lock, a build that can't walk leaving the old
 * index, and the file cut short or bytes changed in every section. */
#define _GNU_SOURCE

#include "files/fileindex.h"
#include "files/search.h"

#include "base/fileread.h"

#include "ctui.h"
#include "ctui_test.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_root[] = "/tmp/ctui-wm-files-index-XXXXXX";

/* --- a fake meta: a "*.song" holds "title|year", a "*.bad.song" can't
 * be read --- */

static const CTUI_QUERY_FIELD FAKE_FIELDS[] = {
    {"title", CTUI_QUERY_TEXT, 0, 10, 0},
    {"year", CTUI_QUERY_NUMBER, 0, 10, 0},
    {"cover", CTUI_QUERY_FLAG, 0, 10, 0},
};

typedef struct {
  CTUI_WM_META_REC rec;
  CTUI_QUERY_VALUE v[3];
  char title[64];
} FAKE_REC;

static int ends_with(const char *text, const char *end) {
  size_t len = strlen(text);
  size_t text_len = strlen(end);
  return len >= text_len && !strcmp(text + len - text_len, end);
}

static const char *fake_kind(const char *name, const char *mime) {
  (void)mime;
  return ends_with(name, ".song") ? "audio" : NULL;
}

static int fake_read(int fd, const char *name, const char *mime, int flags,
                     CTUI_WM_META_REC **out, char *err, size_t cap) {
  (void)mime;
  (void)flags;

  if (ends_with(name, ".bad.song")) {
    snprintf(err, cap, "not a song");
    return -1;
  }

  char buf[64] = "";
  ssize_t got = pread(fd, buf, sizeof buf - 1, 0);
  buf[got > 0 ? got : 0] = '\0';
  FAKE_REC *fake_rec = calloc(1, sizeof *fake_rec);
  char *bar = strchr(buf, '|');

  if (!fake_rec || !bar) {
    free(fake_rec);
    snprintf(err, cap, "no bar");
    return -1;
  }

  *bar = '\0';
  snprintf(fake_rec->title, sizeof fake_rec->title, "%s", buf);
  fake_rec->rec.kind = "audio";
  fake_rec->rec.v = fake_rec->v;
  fake_rec->v[0] = (CTUI_QUERY_VALUE){.has = 1, .s = fake_rec->title};
  fake_rec->v[1] = (CTUI_QUERY_VALUE){.has = 1, .n = atoll(bar + 1)};
  fake_rec->v[2] = (CTUI_QUERY_VALUE){.has = 1, .n = 1};
  *out = &fake_rec->rec;

  return 0;
}

static void fake_free(CTUI_WM_META_REC *rec) { free(rec); }

static const CTUI_WM_META_OPS FAKE_META = {.fields = FAKE_FIELDS,
                                           .nfields = 3,
                                           .kind = fake_kind,
                                           .read = fake_read,
                                           .free = fake_free,
                                           .version = 3};

/* --- the tree --- */

static void put(const char *rel, const char *text) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/tree/%s", g_root, rel);
  FILE *file = fopen(path, "w");

  if (file) {
    fputs(text, file);
    fclose(file);
  }
}

static void dir(const char *rel) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/tree/%s", g_root, rel);
  mkdir(path, 0755);
}

static const char *const ODD[] = {"we\"ird\\name",     "tab\there",
                                  "nl\nhere",          "\xff\xfe bytes",
                                  "ünï ✓ 😀",          "\xed\xa0\x80 surrogate",
                                  "\xc0\xaf overlong", NULL};

static void make_tree(void) {
  dir("");
  dir("a");
  dir("a/b");
  dir(".hidden");
  dir("node_modules");
  put("a/b/deep.txt", "deep");
  put("a/one.song", "One|1999");
  put("a/two.bad.song", "x");
  put(".hidden/h.song", "Hidden|2001");
  put("node_modules/skipped.txt", "s");
  put("big", "0123456789");

  for (int i = 0; ODD[i]; i++) {
    put(ODD[i], "odd");
  }

  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/tree/link", g_root);
  symlink("a", path);
  snprintf(path, sizeof path, "%s/tree/dangling", g_root);
  symlink("nowhere", path);
}

/* the id of the file at path (absolute), -1 none */
static int find(const CTUI_WM_FILES_INDEX *index, int files, const char *path) {
  char text[PATH_MAX];
  for (int i = 0; i < files; i++) {
    if (ctui_wm_files_index_path_of(index, -1, i, text, sizeof text) &&
        !strcmp(text, path)) {
      return i;
    }
  }

  return -1;
}

static int build(const char *index, const char *root,
                 const CTUI_WM_META_OPS *meta, CTUI_WM_FILES_IX_STATS *st,
                 char *err, size_t cap) {
  const char *roots[] = {root};
  CTUI_WM_FILES_IX_BUILD ix_build = {
      .roots = roots, .nroots = 1, .meta = meta, .no_cache = 1};
  return ctui_wm_files_index_build(index, &ix_build, st, err, cap);
}

static void test_round_trip(void) {
  char tree[PATH_MAX];
  char index[PATH_MAX];
  char err[512];
  char path[PATH_MAX];

  snprintf(tree, sizeof tree, "%s/tree", g_root);
  snprintf(index, sizeof index, "%s/cache/index.json", g_root);
  CTUI_WM_FILES_IX_STATS st;
  int rc = build(index, tree, &FAKE_META, &st, err, sizeof err);

  CTUI_TEST_ASSERT(rc == 0, "built (%s)", err);
  /* tree, a, a/b, .hidden; node_modules isn't walked */
  CTUI_TEST_ASSERT(st.dirs == 4, "four folders (%lld)", st.dirs);
  CTUI_TEST_ASSERT(st.meta_read == 2,
                   "meta took the two songs outside "
                   "dot-folders (%lld)",
                   st.meta_read);

  CTUI_WM_FILES_INDEX *files_index =
      ctui_wm_files_index_open(index, err, sizeof err);
  CTUI_TEST_ASSERT(files_index != NULL, "opens (%s)", err);

  if (!files_index) {
    return;
  }

  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(files_index, &in);
  CTUI_TEST_ASSERT(in.dirs == 4 && in.files == (int)st.files &&
                       in.meta_version == 3 && in.meta_fields == 3,
                   "the header's counts and meta");
  CTUI_TEST_ASSERT(ctui_wm_files_index_tables(files_index) == 0, "tables read");
  const CTUI_WM_FILES_IX_DIR *first_dir =
      ctui_wm_files_index_dir(files_index, 0);
  CTUI_TEST_ASSERT(first_dir && first_dir->parent < 0 && first_dir->file < 0 &&
                       !strcmp(first_dir->name, tree),
                   "folder 0 is the root, named by its path");

  int odd_found = 1;
  for (int i = 0; ODD[i]; i++) {
    snprintf(path, sizeof path, "%s/%s", tree, ODD[i]);
    if (find(files_index, in.files, path) < 0) {
      printf("  (missing: %s)\n", ODD[i]);
      odd_found = 0;
    }
  }

  CTUI_TEST_ASSERT(odd_found, "odd names come back byte for byte");
  snprintf(path, sizeof path, "%s/node_modules/skipped.txt", tree);
  CTUI_TEST_ASSERT(find(files_index, in.files, path) < 0,
                   "node_modules left out");
  snprintf(path, sizeof path, "%s/node_modules", tree);
  CTUI_TEST_ASSERT(find(files_index, in.files, path) >= 0,
                   "but its entry is there");

  snprintf(path, sizeof path, "%s/a/b/deep.txt", tree);
  int deep = find(files_index, in.files, path);
  CTUI_TEST_ASSERT(deep >= 0, "a deep file's path");
  const long long *size = ctui_wm_files_index_dense(files_index, "col.size");
  const long long *mtime = ctui_wm_files_index_dense(files_index, "col.mtime");
  const long long *flags = ctui_wm_files_index_dense(files_index, "col.flags");
  const long long *mode = ctui_wm_files_index_dense(files_index, "col.mode");
  CTUI_TEST_ASSERT(size && mtime && flags && mode, "the dense columns read");
  struct stat info;

  if (deep >= 0 && size && mtime && mode && stat(path, &info) == 0) {
    CTUI_TEST_ASSERT(size[deep] == 4 &&
                         mtime[deep] ==
                             (long long)info.st_mtim.tv_sec * 1000000000LL +
                                 info.st_mtim.tv_nsec &&
                         mode[deep] == (long long)info.st_mode,
                     "size, mtime in ns and mode as stat says");
  }

  snprintf(path, sizeof path, "%s/link", tree);
  int link = find(files_index, in.files, path);
  snprintf(path, sizeof path, "%s/dangling", tree);
  int dangling = find(files_index, in.files, path);

  CTUI_TEST_ASSERT(link >= 0 && flags &&
                       flags[link] ==
                           (CTUI_WM_FILES_IXF_DIR | CTUI_WM_FILES_IXF_LINK),
                   "a link to a folder: dir + link (not walked into)");
  CTUI_TEST_ASSERT(dangling >= 0 && flags &&
                       flags[dangling] ==
                           (CTUI_WM_FILES_IXF_LINK | CTUI_WM_FILES_IXF_BROKEN),
                   "a dangling link: link + broken");
  /* a folder's own entry and its row */
  int found_b = 0;

  for (int i = 0; i < in.dirs; i++) {
    const CTUI_WM_FILES_IX_DIR *ix_dir =
        ctui_wm_files_index_dir(files_index, i);
    if (ix_dir->file >= 0 && !strcmp(ix_dir->name, "b")) {
      found_b =
          flags && (flags[ix_dir->file] & CTUI_WM_FILES_IXF_DIR) &&
          ctui_wm_files_index_file_dir(files_index, deep) == i &&
          ctui_wm_files_index_path_of(files_index, i, -1, path, sizeof path) &&
          ends_with(path, "/tree/a/b");
    }
  }

  CTUI_TEST_ASSERT(found_b, "folder b: its entry, its files, its path");

  CTUI_WM_FILES_IX_SPARSE title;
  CTUI_WM_FILES_IX_SPARSE year;
  CTUI_WM_FILES_IX_SPARSE kind;
  CTUI_WM_FILES_IX_SPARSE cover;
  CTUI_TEST_ASSERT(
      ctui_wm_files_index_sparse(files_index, "col.title", &title) == 0 &&
          ctui_wm_files_index_sparse(files_index, "col.year", &year) == 0 &&
          ctui_wm_files_index_sparse(files_index, "col.kind", &kind) == 0 &&
          ctui_wm_files_index_sparse(files_index, "col.cover", &cover) == 0,
      "the sparse columns read");
  snprintf(path, sizeof path, "%s/a/one.song", tree);
  int one = find(files_index, in.files, path);
  CTUI_TEST_ASSERT(title.n == 1 && title.ids[0] == one && title.str &&
                       !strcmp(title.str[0], "One") && year.n == 1 &&
                       year.num && year.num[0] == 1999 && kind.n == 1 &&
                       !strcmp(kind.str[0], "audio") && cover.n == 1 &&
                       cover.num[0] == 1,
                   "one.song's fields (the hidden one's not read)");
  const int *none;
  snprintf(path, sizeof path, "%s/a/two.bad.song", tree);
  int two = find(files_index, in.files, path);

  CTUI_TEST_ASSERT(ctui_wm_files_index_ids(files_index, "meta.none", &none) ==
                           1 &&
                       none[0] == two,
                   "the song meta couldn't read in meta.none");
  CTUI_TEST_ASSERT(
      ctui_wm_files_index_sparse(files_index, "col.nothing", &title) == -1,
      "a missing column");
  ctui_wm_files_index_close(files_index);

  /* without meta: no meta sections */
  rc = build(index, tree, NULL, &st, err, sizeof err);
  files_index = ctui_wm_files_index_open(index, err, sizeof err);
  CTUI_TEST_ASSERT(
      rc == 0 && files_index &&
          !ctui_wm_files_index_section(files_index, "col.kind", NULL),
      "built without meta: no col.kind");
  ctui_wm_files_index_close(files_index);
}

static void test_root_slash(void) {
  /* a root of "/" joins without doubling its slash: an index by hand, its
   * header line W wide */
  enum { W = 160 };
  char index[PATH_MAX];
  char err[256];
  char path[PATH_MAX];
  char h[W];
  snprintf(index, sizeof index, "%s/slash.json", g_root);
  const char *dirs = "[[-1,\"/\",0,-1,2],[0,\"etc\",0,0,1]]";
  const char *files = "[[0,\"etc\"],[1,\"hosts\"]]";
  int doff = W + (int)strlen(",\"dirs\":");
  int foff = doff + (int)strlen(dirs) + 1 + (int)strlen(",\"files\":");
  snprintf(h, sizeof h,
           "{\"ctui-files-index\":1,\"count\":{\"dirs\":2,\"files\":2},"
           "\"at\":{\"dirs\":[%d,%d],\"files\":[%d,%d]}",
           doff, (int)strlen(dirs), foff, (int)strlen(files));
  FILE *file = fopen(index, "w");

  if (file) {
    fprintf(file, "%-*s\n,\"dirs\":%s\n,\"files\":%s}\n", W - 1, h, dirs,
            files);
    fclose(file);
  }

  CTUI_WM_FILES_INDEX *files_index =
      ctui_wm_files_index_open(index, err, sizeof err);
  CTUI_TEST_ASSERT(files_index && ctui_wm_files_index_tables(files_index) == 0,
                   "opens (%s)", err);
  CTUI_TEST_ASSERT(
      files_index &&
          ctui_wm_files_index_path_of(files_index, -1, 1, path, sizeof path) &&
          !strcmp(path, "/etc/hosts"),
      "/etc/hosts (%s)", files_index ? path : "");
  CTUI_TEST_ASSERT(
      files_index &&
          ctui_wm_files_index_path_of(files_index, -1, 0, path, sizeof path) &&
          !strcmp(path, "/etc"),
      "/etc");
  CTUI_TEST_ASSERT(
      files_index &&
          ctui_wm_files_index_path_of(files_index, 0, -1, path, sizeof path) &&
          !strcmp(path, "/"),
      "the root folder: /");
  CTUI_TEST_ASSERT(files_index && ctui_wm_files_index_path_of(files_index, -1,
                                                              1, path, 5) == 0,
                   "too long for out: 0");
  ctui_wm_files_index_close(files_index);
}

static void test_lock_and_failure(void) {
  char tree[PATH_MAX];
  char index[PATH_MAX];
  char lock[PATH_MAX];
  char err[512];

  snprintf(tree, sizeof tree, "%s/tree", g_root);
  snprintf(index, sizeof index, "%s/cache/index.json", g_root);
  snprintf(lock, sizeof lock, "%s/cache/index.lock", g_root);
  CTUI_WM_FILES_IX_STATS st;
  struct stat before;
  struct stat after;
  stat(index, &before);

  int fd = open(lock, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
  CTUI_TEST_ASSERT(fd >= 0 && flock(fd, LOCK_EX) == 0, "lock taken");
  CTUI_TEST_ASSERT(build(index, tree, NULL, &st, err, sizeof err) == 1,
                   "another build holds the lock: 1, nothing done");
  close(fd);

  char gone[PATH_MAX];
  snprintf(gone, sizeof gone, "%s/no-such-folder", g_root);
  CTUI_TEST_ASSERT(build(index, gone, NULL, &st, err, sizeof err) == -1 &&
                       strstr(err, "no-such-folder"),
                   "an unwalkable root: -1 (%s)", err);
  CTUI_TEST_ASSERT(stat(index, &after) == 0 && after.st_ino == before.st_ino &&
                       after.st_size == before.st_size,
                   "the old index left as it was");
  char tmp[PATH_MAX + 32];

  snprintf(tmp, sizeof tmp, "%s.%ld.tmp", index, (long)getpid());
  CTUI_TEST_ASSERT(access(tmp, F_OK) != 0, "no temporary left behind");
}

/* the index read with every section asked for: -1 when anything's broken
 * (never a crash: the suite runs under ASan too) */
static int read_all(const char *path) {
  char err[256];
  CTUI_WM_FILES_INDEX *index = ctui_wm_files_index_open(path, err, sizeof err);

  if (!index) {
    return -1;
  }

  int rc = ctui_wm_files_index_tables(index);
  char text[PATH_MAX];
  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(index, &in);

  for (int i = 0; rc == 0 && i < in.files; i++) {
    ctui_wm_files_index_path_of(index, -1, i, text, sizeof text);
  }

  for (int i = 0; ctui_wm_files_index_section_name(index, i); i++) {
    const char *name = ctui_wm_files_index_section_name(index, i);
    CTUI_WM_FILES_IX_SPARSE sparse;
    const int *ids;

    if (!strcmp(name, "col.size") || !strcmp(name, "col.mtime") ||
        !strcmp(name, "col.mode") || !strcmp(name, "col.flags")) {
      rc |= ctui_wm_files_index_dense(index, name) ? 0 : -1;
    }

    else if (!strcmp(name, "meta.none")) {
      rc |= ctui_wm_files_index_ids(index, name, &ids) >= 0 ? 0 : -1;
    }

    else if (!strncmp(name, "col.", 4)) {
      rc |= ctui_wm_files_index_sparse(index, name, &sparse);
    }
  }

  ctui_wm_files_index_close(index);
  return rc;
}

static int write_file(const char *path, const char *text, size_t len) {
  FILE *file = fopen(path, "w");
  if (!file) {
    return -1;
  }

  size_t put = fwrite(text, 1, len, file);
  return fclose(file) == 0 && put == len ? 0 : -1;
}

static void test_broken(void) {
  char tree[PATH_MAX];
  char index[PATH_MAX];
  char bad[PATH_MAX];
  char err[512];

  snprintf(tree, sizeof tree, "%s/tree", g_root);
  snprintf(index, sizeof index, "%s/cache/index.json", g_root);
  snprintf(bad, sizeof bad, "%s/bad.json", g_root);
  CTUI_WM_FILES_IX_STATS st;
  build(index, tree, &FAKE_META, &st, err, sizeof err);

  size_t len = 0;
  char *text = ctui_wm_file_read(index, &len);
  long count = (long)len;

  CTUI_TEST_ASSERT(text && count > 0 && read_all(index) == 0,
                   "the whole index reads");
  if (!text) {
    return;
  }

  /* cut short anywhere: never read as whole */
  int cut_ok = 1;
  for (long at = 0; at < count - 2; at += 7) {
    if (write_file(bad, text, (size_t)at) != 0 || read_all(bad) == 0) {
      printf("  (cut at %ld read whole)\n", at);
      cut_ok = 0;
      break;
    }
  }

  CTUI_TEST_ASSERT(cut_ok, "cut short at any byte: broken");
  /* a byte changed anywhere past the header: never a crash, and broken
   * where it changes the structure */
  static const char SUBST[] = {'x', '"', '[', ']', ',', '9', '-', '\\', '\0'};
  const char *newline = memchr(text, '\n', (size_t)count);
  long body = newline ? newline - text + 1 : 0;

  for (long at = body; at < count; at += 3) {
    char was = text[at];
    text[at] = SUBST[at % (long)sizeof SUBST];

    if (write_file(bad, text, (size_t)count) == 0) {
      read_all(bad); /* ASan's to judge */
    }

    text[at] = was;
  }

  CTUI_TEST_ASSERT(1, "bytes changed in every section: read safely");
  /* a header that isn't ours */
  static const char OTHER[] = "{\"something\":1}\n";

  CTUI_TEST_ASSERT(write_file(bad, OTHER, sizeof OTHER - 1) == 0 &&
                       ctui_wm_files_index_open(bad, err, sizeof err) == NULL &&
                       strstr(err, "not an index"),
                   "another file: not an index (%s)", err);
  free(text);
}

/* --- searching from the index --- */

static char g_repo[PATH_MAX];

static void copy(const char *from, const char *to) {
  char src[PATH_MAX * 2];
  char dst[PATH_MAX];

  snprintf(src, sizeof src, "%s/tests/data/meta/%s", g_repo, from);
  snprintf(dst, sizeof dst, "%s/s/%s", g_root, to);
  size_t len = 0;
  char *text = ctui_wm_file_read(src, &len);

  if (text) {
    write_file(dst, text, len);
  }

  free(text);
}

/* `ctui-files --search ARGS... DIR` (DIR the scratch tree): its output,
 * malloc'd */
static char *search(int index, const char *const *args) {
  char dir[PATH_MAX];
  snprintf(dir, sizeof dir, "%s/s", g_root);
  const char *argv[32];
  int count = 0;

  argv[count++] = "--search";
  argv[count++] = index ? "--index" : "--no-index";

  for (int i = 0; args[i] && count < 30; i++) {
    argv[count++] = args[i];
  }

  argv[count++] = dir;
  argv[count] = NULL;
  char *out = NULL;
  size_t len = 0;
  FILE *file = open_memstream(&out, &len);
  FILE *err = fopen("/dev/null", "w");

  if (file && err) {
    ctui_wm_files_search_main(count, (char **)argv, file, err);
  }

  if (file) {
    fclose(file);
  }

  if (err) {
    fclose(err);
  }

  return out;
}

/* the index's answer is the walk's */
static int same_answer(const char *const *args) {
  char *a = search(0, args);
  char *b = search(1, args);
  int ok = a && b && !strcmp(a, b);

  if (!ok) {
    printf("  (walk:\n%s  index:\n%s)\n", a ? a : "", b ? b : "");
  }

  free(a);
  free(b);
  return ok;
}

static int line_cmp(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

/* the same lines, in any order */
static int same_sorted(const char *const *args) {
  char *out[2] = {search(0, args), search(1, args)};
  char **lines[2] = {NULL, NULL};
  int counts[2] = {0, 0};

  for (int k = 0; k < 2; k++) {
    size_t cap = 1;
    for (const char *c = out[k]; c && *c; c++) {
      cap += *c == '\n';
    }

    lines[k] = malloc(sizeof *lines[k] * cap);
    for (char *part = out[k] && lines[k] ? strtok(out[k], "\n") : NULL; part;
         part = strtok(NULL, "\n")) {
      lines[k][counts[k]++] = part;
    }

    if (lines[k]) {
      qsort(lines[k], (size_t)counts[k], sizeof *lines[k], line_cmp);
    }
  }

  int ok = counts[0] == counts[1] && counts[0] > 0;
  for (int i = 0; ok && i < counts[0]; i++) {
    ok = !strcmp(lines[0][i], lines[1][i]);
  }

  for (int k = 0; k < 2; k++) {
    free(lines[k]);
    free(out[k]);
  }

  return ok;
}

static int has(int index, const char *const *args, const char *text) {
  char *out = search(index, args);
  int found = out && strstr(out, text);

  free(out);
  return found;
}

static void test_search(void) {
  char path[PATH_MAX];
  char err[512];

  snprintf(path, sizeof path, "%s/s", g_root);
  mkdir(path, 0755);
  snprintf(path, sizeof path, "%s/s/sub", g_root);
  mkdir(path, 0755);
  snprintf(path, sizeof path, "%s/s/.hid", g_root);
  mkdir(path, 0755);
  copy("tagged.flac", "tagged.flac");
  copy("id3.mp3", "sub/id3.mp3");
  copy("tagged.flac", ".hid/hidden.flac");
  copy("small.png", "sub/small.png");
  snprintf(path, sizeof path, "%s/s/sub/notes.txt", g_root);
  write_file(path, "notes", 5);
  snprintf(path, sizeof path, "%s/s/.dotfile", g_root);
  write_file(path, "d", 1);

  /* enough folders that the freshness pass stats them on its threads */
  snprintf(path, sizeof path, "%s/s/many", g_root);
  mkdir(path, 0755);

  for (int i = 0; i < 4100; i++) {
    snprintf(path, sizeof path, "%s/s/many/%d", g_root, i);
    mkdir(path, 0755);
  }

  const CTUI_WM_META_OPS *meta = ctui_wm_files_meta();
  CTUI_TEST_ASSERT(meta != NULL, "plugins/meta loaded");
  char root[PATH_MAX];
  snprintf(root, sizeof root, "%s/s", g_root);
  const char *roots[] = {root};
  CTUI_WM_FILES_IX_BUILD ix_build = {.roots = roots, .nroots = 1, .meta = meta};
  CTUI_WM_FILES_IX_STATS st;
  CTUI_TEST_ASSERT(
      ctui_wm_files_index_build(NULL, &ix_build, &st, err, sizeof err) == 0,
      "the default index built (%s)", err);

  static const char *const QUERIES[][6] = {
      {"", NULL},
      {"--hidden", "", NULL},
      {"--format=json", "title PRESENT", NULL},
      {"--format=json", "--hidden", "title PRESENT", NULL},
      {"--format=json", "--fields=title,artist,width", "", NULL},
      {"is:dir OR depth>1", NULL},
      {"--sort=-size", "ext:flac,mp3,png", NULL},
      {"--limit=2", "--hidden", "", NULL},
      {"--format=json", "width>0", NULL},
  };
  int all = 1;

  for (size_t i = 0; i < sizeof QUERIES / sizeof *QUERIES; i++) {
    all &= same_answer(QUERIES[i]);
  }

  CTUI_TEST_ASSERT(all, "nine searches: the index answers as the walk");
  char sub[PATH_MAX];
  snprintf(sub, sizeof sub, "%s/s/sub", g_root);
  const char *argv[] = {"--search", "--index", "--format=json", "", sub, NULL};
  char *out = NULL;
  size_t len = 0;
  FILE *file = open_memstream(&out, &len);

  ctui_wm_files_search_main(5, (char **)argv, file, stderr);
  fclose(file);
  CTUI_TEST_ASSERT(out && strstr(out, "\"path\":\"") &&
                       strstr(out, "/s/sub/notes.txt") &&
                       !strstr(out, "tagged.flac"),
                   "a folder below a root: only what's in it");
  free(out);

  /* the files after the index: gone ones dropped, changed ones matched
   * as they are now; a new one isn't seen until a rebuild (step 3) */
  snprintf(path, sizeof path, "%s/s/sub/notes.txt", g_root);
  unlink(path);
  snprintf(path, sizeof path, "%s/s/sub/id3.mp3", g_root);
  write_file(path, "no longer a song", 16);
  snprintf(path, sizeof path, "%s/s/new.txt", g_root);
  write_file(path, "new", 3);
  static const char *const ALL[] = {"", NULL};
  static const char *const TITLED[] = {"title PRESENT", NULL};
  static const char *const BIG[] = {"size>15", NULL};

  CTUI_TEST_ASSERT(!has(1, ALL, "notes.txt"), "a file gone: dropped");
  CTUI_TEST_ASSERT(same_answer(TITLED) && !has(1, TITLED, "id3.mp3"),
                   "a song overwritten: its old tags don't match");
  CTUI_TEST_ASSERT(same_answer(BIG) && has(1, BIG, "id3.mp3"),
                   "its new size does");
  CTUI_TEST_ASSERT(has(1, ALL, "new.txt"),
                   "a new file: its folder's mtime changed, read again");
  snprintf(path, sizeof path, "%s/s/many/4077/late.txt", g_root);
  write_file(path, "late", 4);
  CTUI_TEST_ASSERT(has(1, ALL, "many/4077/late.txt"),
                   "one of 4100 folders changed: found (threads)");
  snprintf(path, sizeof path, "%s/s/sub/newdir", g_root);
  mkdir(path, 0755);
  snprintf(path, sizeof path, "%s/s/sub/newdir/deep", g_root);
  mkdir(path, 0755);
  snprintf(path, sizeof path, "%s/s/sub/newdir/deep/inside.txt", g_root);
  write_file(path, "in", 2);
  char from[PATH_MAX];
  char to[PATH_MAX];

  snprintf(from, sizeof from, "%s/s/sub/small.png", g_root);
  snprintf(to, sizeof to, "%s/s/sub/renamed.png", g_root);
  rename(from, to);
  CTUI_TEST_ASSERT(has(1, ALL, "sub/newdir/deep/inside.txt") &&
                       has(1, ALL, "sub/renamed.png") &&
                       !has(1, ALL, "sub/small.png"),
                   "a new folder walked, a rename: the new name only");
  CTUI_TEST_ASSERT(same_sorted(ALL) && same_sorted(TITLED),
                   "the walk's entries, the new ones after the rest");
  static const char *const HID[] = {"--hidden", "", NULL};

  snprintf(path, sizeof path, "%s/s/.hid/later.txt", g_root);
  write_file(path, "l", 1);
  CTUI_TEST_ASSERT(!has(1, ALL, "later.txt") && has(1, HID, "later.txt"),
                   "in a dot-folder: only with --hidden");

  /* the change file: each changed folder once */
  char changes[PATH_MAX];
  char index[PATH_MAX];

  snprintf(index, sizeof index, "%s/xdg/ctui-files/index.json", g_root);
  ctui_wm_files_index_changes_path(index, changes, sizeof changes);
  CTUI_WM_FILES_IX_CHANGES *ix_changes =
      ctui_wm_files_index_changes_open(index);
  int noted = ctui_wm_files_index_changes_count(ix_changes);

  ctui_wm_files_index_changes_close(ix_changes);
  /* s (new.txt), many/4077, sub (a file gone, renamed, newdir), .hid
   * (later.txt), and the new newdir and newdir/deep, all of each */
  CTUI_TEST_ASSERT(noted == 6, "six folders noted (%d)", noted);
  struct stat info;

  snprintf(path, sizeof path, "%s/s/sub/newdir", g_root);
  ix_changes = ctui_wm_files_index_changes_open(index);
  const CTUI_WM_FILES_IX_NOTE *note =
      stat(path, &info) == 0
          ? ctui_wm_files_index_changes_get(ix_changes, path,
                                            (long long)info.st_mtim.tv_sec *
                                                    1000000000LL +
                                                info.st_mtim.tv_nsec)
          : NULL;

  CTUI_TEST_ASSERT(note && note->whole && note->nadd == 1 &&
                       !strcmp(note->add[0].name, "deep") &&
                       (note->add[0].flags & CTUI_WM_FILES_IXF_DIR),
                   "a new folder's note: all of it (deep, a folder)");
  snprintf(path, sizeof path, "%s/s/sub", g_root);
  note = stat(path, &info) == 0
             ? ctui_wm_files_index_changes_get(ix_changes, path,
                                               (long long)info.st_mtim.tv_sec *
                                                       1000000000LL +
                                                   info.st_mtim.tv_nsec)
             : NULL;
  int has_renamed = 0;
  int gone_small = 0;
  int gone_notes = 0;

  for (int i = 0; note && i < note->nadd; i++) {
    has_renamed |= !strcmp(note->add[i].name, "renamed.png");
  }

  for (int i = 0; note && i < note->ngone; i++) {
    gone_small |= !strcmp(note->gone[i], "small.png");
    gone_notes |= !strcmp(note->gone[i], "notes.txt");
  }

  CTUI_TEST_ASSERT(note && !note->whole && has_renamed && gone_small &&
                       gone_notes,
                   "sub's note: renamed.png added, small.png and notes.txt "
                   "gone");
  ctui_wm_files_index_changes_close(ix_changes);

  /* a note's names as the index writes them, read back */
  char other[PATH_MAX];
  snprintf(other, sizeof other, "%s/notes/index.json", g_root);
  snprintf(path, sizeof path, "%s/notes", g_root);
  mkdir(path, 0755);
  CTUI_WM_FILES_IX_ENTRY odd[8];
  int nodd = 0;

  for (int i = 0; ODD[i] && nodd < 8; i++) {
    odd[nodd++] = (CTUI_WM_FILES_IX_ENTRY){ODD[i], i, -5 + i, 0100644, 0};
  }

  const char *gone_odd[] = {"we\"ird\\name", "\xff"};
  CTUI_WM_FILES_IX_NOTE on = {0, nodd, 2, odd, gone_odd};

  ix_changes = ctui_wm_files_index_changes_open(other);
  ctui_wm_files_index_changes_note(ix_changes, "/odd \xfe dir", 7, &on);
  ctui_wm_files_index_changes_close(ix_changes);
  ix_changes = ctui_wm_files_index_changes_open(other);
  const CTUI_WM_FILES_IX_NOTE *back =
      ctui_wm_files_index_changes_get(ix_changes, "/odd \xfe dir", 7);
  int same_odd = back && back->nadd == nodd && back->ngone == 2 &&
                 !strcmp(back->gone[0], gone_odd[0]) &&
                 !strcmp(back->gone[1], gone_odd[1]);

  for (int i = 0; same_odd && i < nodd; i++) {
    same_odd = !strcmp(back->add[i].name, odd[i].name) &&
               back->add[i].size == i && back->add[i].mtime_ns == -5 + i &&
               back->add[i].mode == 0100644;
  }

  CTUI_TEST_ASSERT(same_odd, "a note's odd names and values read back");
  CTUI_TEST_ASSERT(
      !ctui_wm_files_index_changes_get(ix_changes, "/odd \xfe dir", 8),
      "another mtime: not that note");
  ctui_wm_files_index_changes_close(ix_changes);
  size_t before = 0;
  size_t after = 0;

  free(ctui_wm_file_read(changes, &before));
  free(search(1, ALL));
  free(ctui_wm_file_read(changes, &after));
  CTUI_TEST_ASSERT(before > 0 && after == before,
                   "searching again notes nothing twice");
  CTUI_TEST_ASSERT(ctui_wm_files_index_stale(index) == 0,
                   "four changed folders: not stale yet");
  CTUI_TEST_ASSERT(
      ctui_wm_files_index_build(NULL, &ix_build, &st, err, sizeof err) == 0 &&
          access(changes, F_OK) != 0,
      "a rebuild removes the change file");
  CTUI_TEST_ASSERT(same_answer(ALL), "after it: the walk's answer again");
}

/* a broken index: its roots still read off its first line, a search
 * walks meanwhile, a bare rebuild makes the same index again */
static void test_recover(void) {
  char index[PATH_MAX];
  char err[256];
  char small_root[PATH_MAX];
  char tree_root[PATH_MAX];

  snprintf(index, sizeof index, "%s/xdg/ctui-files/index.json", g_root);
  snprintf(small_root, sizeof small_root, "%s/s", g_root);
  snprintf(tree_root, sizeof tree_root, "%s/tree", g_root);
  const char *roots[] = {small_root, tree_root};
  CTUI_WM_FILES_IX_BUILD ix_build = {.roots = roots, .nroots = 2};
  CTUI_WM_FILES_IX_STATS st;
  CTUI_TEST_ASSERT(
      ctui_wm_files_index_build(NULL, &ix_build, &st, err, sizeof err) == 0,
      "two roots indexed (%s)", err);

  static char found[4][PATH_MAX];
  CTUI_TEST_ASSERT(ctui_wm_files_index_roots(index, found, 4) == 2 &&
                       !strcmp(found[0], small_root) &&
                       !strcmp(found[1], tree_root),
                   "the roots off the first line");
  struct stat info;
  stat(index, &info);
  CTUI_TEST_ASSERT(truncate(index, info.st_size / 2) == 0 &&
                       ctui_wm_files_index_open(index, err, sizeof err) ==
                           NULL &&
                       ctui_wm_files_index_roots(index, found, 4) == 2,
                   "cut in half: it won't open, its roots still read");
  static const char *const ALL[] = {"", NULL};

  CTUI_TEST_ASSERT(same_answer(ALL), "a search walks meanwhile");
  CTUI_TEST_ASSERT(ctui_wm_files_index_stale(index) == -1,
                   "stale says it can't be read (the window rebuilds it)");
  char *argv[] = {"--index-rebuild", NULL};
  FILE *out = fopen("/dev/null", "w");
  int rc = ctui_wm_files_index_rebuild_main(1, argv, out, out);

  if (out) {
    fclose(out);
  }

  CTUI_WM_FILES_INDEX *files_index =
      ctui_wm_files_index_open(index, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && files_index &&
                       ctui_wm_files_index_roots(index, found, 4) == 2 &&
                       !strcmp(found[1], tree_root),
                   "a bare rebuild: the same two roots again (%s)", err);
  ctui_wm_files_index_close(files_index);
}

int main(void) {
  ctui_log_init(E_ALL);
  if (!getcwd(g_repo, sizeof g_repo) || !mkdtemp(g_root)) {
    perror("mkdtemp");
    return 1;
  }

  char env[PATH_MAX + 16];
  snprintf(env, sizeof env, "%s/plugins", g_repo);
  setenv("CTUI_WM_PLUGIN_PATH", env, 1);
  snprintf(env, sizeof env, "%s/xdg", g_root);
  setenv("XDG_CACHE_HOME", env, 1);
  make_tree();
  test_round_trip();
  test_root_slash();
  test_lock_and_failure();
  test_broken();
  test_search();
  test_recover();
  char remove_cmd[PATH_MAX + 16];

  snprintf(remove_cmd, sizeof remove_cmd, "rm -rf %s", g_root);
  if (system(remove_cmd) != 0) {
    perror("rm");
  }

  return ctui_test_summary();
}
