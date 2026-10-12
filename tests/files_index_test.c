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

static int ends_with(const char *s, const char *end) {
  size_t n = strlen(s), e = strlen(end);
  return n >= e && !strcmp(s + n - e, end);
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
  ssize_t n = pread(fd, buf, sizeof buf - 1, 0);
  buf[n > 0 ? n : 0] = '\0';
  FAKE_REC *r = calloc(1, sizeof *r);
  char *bar = strchr(buf, '|');
  if (!r || !bar) {
    free(r);
    snprintf(err, cap, "no bar");
    return -1;
  }
  *bar = '\0';
  snprintf(r->title, sizeof r->title, "%s", buf);
  r->rec.kind = "audio";
  r->rec.v = r->v;
  r->v[0] = (CTUI_QUERY_VALUE){.has = 1, .s = r->title};
  r->v[1] = (CTUI_QUERY_VALUE){.has = 1, .n = atoll(bar + 1)};
  r->v[2] = (CTUI_QUERY_VALUE){.has = 1, .n = 1};
  *out = &r->rec;
  return 0;
}

static void fake_free(CTUI_WM_META_REC *r) { free(r); }

static const CTUI_WM_META_OPS FAKE_META = {.fields = FAKE_FIELDS,
                                           .nfields = 3,
                                           .kind = fake_kind,
                                           .read = fake_read,
                                           .free = fake_free,
                                           .version = 3};

/* --- the tree --- */

static void put(const char *rel, const char *text) {
  char p[PATH_MAX];
  snprintf(p, sizeof p, "%s/tree/%s", g_root, rel);
  FILE *f = fopen(p, "w");
  if (f) {
    fputs(text, f);
    fclose(f);
  }
}

static void dir(const char *rel) {
  char p[PATH_MAX];
  snprintf(p, sizeof p, "%s/tree/%s", g_root, rel);
  mkdir(p, 0755);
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
  char p[PATH_MAX];
  snprintf(p, sizeof p, "%s/tree/link", g_root);
  symlink("a", p);
  snprintf(p, sizeof p, "%s/tree/dangling", g_root);
  symlink("nowhere", p);
}

/* the id of the file at path (absolute), -1 none */
static int find(const CTUI_WM_FILES_INDEX *ix, int files, const char *path) {
  char p[PATH_MAX];
  for (int i = 0; i < files; i++) {
    if (ctui_wm_files_index_path_of(ix, -1, i, p, sizeof p) &&
        !strcmp(p, path)) {
      return i;
    }
  }
  return -1;
}

static int build(const char *index, const char *root,
                 const CTUI_WM_META_OPS *meta, CTUI_WM_FILES_IX_STATS *st,
                 char *err, size_t cap) {
  const char *roots[] = {root};
  CTUI_WM_FILES_IX_BUILD b = {
      .roots = roots, .nroots = 1, .meta = meta, .no_cache = 1};
  return ctui_wm_files_index_build(index, &b, st, err, cap);
}

static void test_round_trip(void) {
  char tree[PATH_MAX], index[PATH_MAX], err[512], p[PATH_MAX];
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

  CTUI_WM_FILES_INDEX *ix = ctui_wm_files_index_open(index, err, sizeof err);
  CTUI_TEST_ASSERT(ix != NULL, "opens (%s)", err);
  if (!ix) {
    return;
  }
  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(ix, &in);
  CTUI_TEST_ASSERT(in.dirs == 4 && in.files == (int)st.files &&
                       in.meta_version == 3 && in.meta_fields == 3,
                   "the header's counts and meta");
  CTUI_TEST_ASSERT(ctui_wm_files_index_tables(ix) == 0, "tables read");
  const CTUI_WM_FILES_IX_DIR *d0 = ctui_wm_files_index_dir(ix, 0);
  CTUI_TEST_ASSERT(d0 && d0->parent < 0 && d0->file < 0 &&
                       !strcmp(d0->name, tree),
                   "folder 0 is the root, named by its path");

  int odd_found = 1;
  for (int i = 0; ODD[i]; i++) {
    snprintf(p, sizeof p, "%s/%s", tree, ODD[i]);
    if (find(ix, in.files, p) < 0) {
      printf("  (missing: %s)\n", ODD[i]);
      odd_found = 0;
    }
  }
  CTUI_TEST_ASSERT(odd_found, "odd names come back byte for byte");
  snprintf(p, sizeof p, "%s/node_modules/skipped.txt", tree);
  CTUI_TEST_ASSERT(find(ix, in.files, p) < 0, "node_modules left out");
  snprintf(p, sizeof p, "%s/node_modules", tree);
  CTUI_TEST_ASSERT(find(ix, in.files, p) >= 0, "but its entry is there");

  snprintf(p, sizeof p, "%s/a/b/deep.txt", tree);
  int deep = find(ix, in.files, p);
  CTUI_TEST_ASSERT(deep >= 0, "a deep file's path");
  const long long *size = ctui_wm_files_index_dense(ix, "col.size");
  const long long *mtime = ctui_wm_files_index_dense(ix, "col.mtime");
  const long long *flags = ctui_wm_files_index_dense(ix, "col.flags");
  const long long *mode = ctui_wm_files_index_dense(ix, "col.mode");
  CTUI_TEST_ASSERT(size && mtime && flags && mode, "the dense columns read");
  struct stat s;
  if (deep >= 0 && size && mtime && mode && stat(p, &s) == 0) {
    CTUI_TEST_ASSERT(size[deep] == 4 &&
                         mtime[deep] ==
                             (long long)s.st_mtim.tv_sec * 1000000000LL +
                                 s.st_mtim.tv_nsec &&
                         mode[deep] == (long long)s.st_mode,
                     "size, mtime in ns and mode as stat says");
  }
  snprintf(p, sizeof p, "%s/link", tree);
  int link = find(ix, in.files, p);
  snprintf(p, sizeof p, "%s/dangling", tree);
  int dangling = find(ix, in.files, p);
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
    const CTUI_WM_FILES_IX_DIR *d = ctui_wm_files_index_dir(ix, i);
    if (d->file >= 0 && !strcmp(d->name, "b")) {
      found_b = flags && (flags[d->file] & CTUI_WM_FILES_IXF_DIR) &&
                ctui_wm_files_index_file_dir(ix, deep) == i &&
                ctui_wm_files_index_path_of(ix, i, -1, p, sizeof p) &&
                ends_with(p, "/tree/a/b");
    }
  }
  CTUI_TEST_ASSERT(found_b, "folder b: its entry, its files, its path");

  CTUI_WM_FILES_IX_SPARSE title, year, kind, cover;
  CTUI_TEST_ASSERT(ctui_wm_files_index_sparse(ix, "col.title", &title) == 0 &&
                       ctui_wm_files_index_sparse(ix, "col.year", &year) == 0 &&
                       ctui_wm_files_index_sparse(ix, "col.kind", &kind) == 0 &&
                       ctui_wm_files_index_sparse(ix, "col.cover", &cover) == 0,
                   "the sparse columns read");
  snprintf(p, sizeof p, "%s/a/one.song", tree);
  int one = find(ix, in.files, p);
  CTUI_TEST_ASSERT(title.n == 1 && title.ids[0] == one && title.str &&
                       !strcmp(title.str[0], "One") && year.n == 1 &&
                       year.num && year.num[0] == 1999 && kind.n == 1 &&
                       !strcmp(kind.str[0], "audio") && cover.n == 1 &&
                       cover.num[0] == 1,
                   "one.song's fields (the hidden one's not read)");
  const int *none;
  snprintf(p, sizeof p, "%s/a/two.bad.song", tree);
  int two = find(ix, in.files, p);
  CTUI_TEST_ASSERT(ctui_wm_files_index_ids(ix, "meta.none", &none) == 1 &&
                       none[0] == two,
                   "the song meta couldn't read in meta.none");
  CTUI_TEST_ASSERT(ctui_wm_files_index_sparse(ix, "col.nothing", &title) == -1,
                   "a missing column");
  ctui_wm_files_index_close(ix);

  /* without meta: no meta sections */
  rc = build(index, tree, NULL, &st, err, sizeof err);
  ix = ctui_wm_files_index_open(index, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && ix &&
                       !ctui_wm_files_index_section(ix, "col.kind", NULL),
                   "built without meta: no col.kind");
  ctui_wm_files_index_close(ix);
}

static void test_root_slash(void) {
  /* a root of "/" joins without doubling its slash: an index by hand, its
   * header line W wide */
  enum { W = 160 };
  char index[PATH_MAX], err[256], p[PATH_MAX], h[W];
  snprintf(index, sizeof index, "%s/slash.json", g_root);
  const char *dirs = "[[-1,\"/\",0,-1,2],[0,\"etc\",0,0,1]]";
  const char *files = "[[0,\"etc\"],[1,\"hosts\"]]";
  int doff = W + (int)strlen(",\"dirs\":");
  int foff = doff + (int)strlen(dirs) + 1 + (int)strlen(",\"files\":");
  snprintf(h, sizeof h,
           "{\"ctui-files-index\":1,\"count\":{\"dirs\":2,\"files\":2},"
           "\"at\":{\"dirs\":[%d,%d],\"files\":[%d,%d]}",
           doff, (int)strlen(dirs), foff, (int)strlen(files));
  FILE *f = fopen(index, "w");
  if (f) {
    fprintf(f, "%-*s\n,\"dirs\":%s\n,\"files\":%s}\n", W - 1, h, dirs, files);
    fclose(f);
  }
  CTUI_WM_FILES_INDEX *ix = ctui_wm_files_index_open(index, err, sizeof err);
  CTUI_TEST_ASSERT(ix && ctui_wm_files_index_tables(ix) == 0, "opens (%s)",
                   err);
  CTUI_TEST_ASSERT(ix && ctui_wm_files_index_path_of(ix, -1, 1, p, sizeof p) &&
                       !strcmp(p, "/etc/hosts"),
                   "/etc/hosts (%s)", ix ? p : "");
  CTUI_TEST_ASSERT(ix && ctui_wm_files_index_path_of(ix, -1, 0, p, sizeof p) &&
                       !strcmp(p, "/etc"),
                   "/etc");
  CTUI_TEST_ASSERT(ix && ctui_wm_files_index_path_of(ix, 0, -1, p, sizeof p) &&
                       !strcmp(p, "/"),
                   "the root folder: /");
  CTUI_TEST_ASSERT(ix && ctui_wm_files_index_path_of(ix, -1, 1, p, 5) == 0,
                   "too long for out: 0");
  ctui_wm_files_index_close(ix);
}

static void test_lock_and_failure(void) {
  char tree[PATH_MAX], index[PATH_MAX], lock[PATH_MAX], err[512];
  snprintf(tree, sizeof tree, "%s/tree", g_root);
  snprintf(index, sizeof index, "%s/cache/index.json", g_root);
  snprintf(lock, sizeof lock, "%s/cache/index.lock", g_root);
  CTUI_WM_FILES_IX_STATS st;
  struct stat before, after;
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
  CTUI_WM_FILES_INDEX *ix = ctui_wm_files_index_open(path, err, sizeof err);
  if (!ix) {
    return -1;
  }
  int rc = ctui_wm_files_index_tables(ix);
  char p[PATH_MAX];
  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(ix, &in);
  for (int i = 0; rc == 0 && i < in.files; i++) {
    ctui_wm_files_index_path_of(ix, -1, i, p, sizeof p);
  }
  for (int i = 0; ctui_wm_files_index_section_name(ix, i); i++) {
    const char *name = ctui_wm_files_index_section_name(ix, i);
    CTUI_WM_FILES_IX_SPARSE sp;
    const int *ids;
    if (!strcmp(name, "col.size") || !strcmp(name, "col.mtime") ||
        !strcmp(name, "col.mode") || !strcmp(name, "col.flags")) {
      rc |= ctui_wm_files_index_dense(ix, name) ? 0 : -1;
    } else if (!strcmp(name, "meta.none")) {
      rc |= ctui_wm_files_index_ids(ix, name, &ids) >= 0 ? 0 : -1;
    } else if (!strncmp(name, "col.", 4)) {
      rc |= ctui_wm_files_index_sparse(ix, name, &sp);
    }
  }
  ctui_wm_files_index_close(ix);
  return rc;
}

static int write_file(const char *path, const char *text, size_t n) {
  FILE *f = fopen(path, "w");
  if (!f) {
    return -1;
  }
  size_t put = fwrite(text, 1, n, f);
  return fclose(f) == 0 && put == n ? 0 : -1;
}

static void test_broken(void) {
  char tree[PATH_MAX], index[PATH_MAX], bad[PATH_MAX], err[512];
  snprintf(tree, sizeof tree, "%s/tree", g_root);
  snprintf(index, sizeof index, "%s/cache/index.json", g_root);
  snprintf(bad, sizeof bad, "%s/bad.json", g_root);
  CTUI_WM_FILES_IX_STATS st;
  build(index, tree, &FAKE_META, &st, err, sizeof err);
  size_t len = 0;
  char *text = ctui_wm_file_read(index, &len);
  long n = (long)len;
  CTUI_TEST_ASSERT(text && n > 0 && read_all(index) == 0,
                   "the whole index reads");
  if (!text) {
    return;
  }
  /* cut short anywhere: never read as whole */
  int cut_ok = 1;
  for (long at = 0; at < n - 2; at += 7) {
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
  const char *nl = memchr(text, '\n', (size_t)n);
  long body = nl ? nl - text + 1 : 0;
  for (long at = body; at < n; at += 3) {
    char was = text[at];
    text[at] = SUBST[at % (long)sizeof SUBST];
    if (write_file(bad, text, (size_t)n) == 0) {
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
  char src[PATH_MAX * 2], dst[PATH_MAX];
  snprintf(src, sizeof src, "%s/tests/data/meta/%s", g_repo, from);
  snprintf(dst, sizeof dst, "%s/s/%s", g_root, to);
  size_t n = 0;
  char *text = ctui_wm_file_read(src, &n);
  if (text) {
    write_file(dst, text, n);
  }
  free(text);
}

/* `ctui-files --search ARGS... DIR` (DIR the scratch tree): its output,
 * malloc'd */
static char *search(int index, const char *const *args) {
  char dir[PATH_MAX];
  snprintf(dir, sizeof dir, "%s/s", g_root);
  const char *argv[32];
  int n = 0;
  argv[n++] = "--search";
  argv[n++] = index ? "--index" : "--no-index";
  for (int i = 0; args[i] && n < 30; i++) {
    argv[n++] = args[i];
  }
  argv[n++] = dir;
  argv[n] = NULL;
  char *out = NULL;
  size_t len = 0;
  FILE *f = open_memstream(&out, &len);
  FILE *err = fopen("/dev/null", "w");
  if (f && err) {
    ctui_wm_files_search_main(n, (char **)argv, f, err);
  }
  if (f) {
    fclose(f);
  }
  if (err) {
    fclose(err);
  }
  return out;
}

/* the index's answer is the walk's */
static int same_answer(const char *const *args) {
  char *a = search(0, args), *b = search(1, args);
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
  int n[2] = {0, 0};
  for (int k = 0; k < 2; k++) {
    size_t cap = 1;
    for (const char *c = out[k]; c && *c; c++) {
      cap += *c == '\n';
    }
    lines[k] = malloc(sizeof *lines[k] * cap);
    for (char *t = out[k] && lines[k] ? strtok(out[k], "\n") : NULL; t;
         t = strtok(NULL, "\n")) {
      lines[k][n[k]++] = t;
    }
    if (lines[k]) {
      qsort(lines[k], (size_t)n[k], sizeof *lines[k], line_cmp);
    }
  }
  int ok = n[0] == n[1] && n[0] > 0;
  for (int i = 0; ok && i < n[0]; i++) {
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
  char p[PATH_MAX], err[512];
  snprintf(p, sizeof p, "%s/s", g_root);
  mkdir(p, 0755);
  snprintf(p, sizeof p, "%s/s/sub", g_root);
  mkdir(p, 0755);
  snprintf(p, sizeof p, "%s/s/.hid", g_root);
  mkdir(p, 0755);
  copy("tagged.flac", "tagged.flac");
  copy("id3.mp3", "sub/id3.mp3");
  copy("tagged.flac", ".hid/hidden.flac");
  copy("small.png", "sub/small.png");
  snprintf(p, sizeof p, "%s/s/sub/notes.txt", g_root);
  write_file(p, "notes", 5);
  snprintf(p, sizeof p, "%s/s/.dotfile", g_root);
  write_file(p, "d", 1);

  /* enough folders that the freshness pass stats them on its threads */
  snprintf(p, sizeof p, "%s/s/many", g_root);
  mkdir(p, 0755);
  for (int i = 0; i < 4100; i++) {
    snprintf(p, sizeof p, "%s/s/many/%d", g_root, i);
    mkdir(p, 0755);
  }
  const CTUI_WM_META_OPS *meta = ctui_wm_files_meta();
  CTUI_TEST_ASSERT(meta != NULL, "plugins/meta loaded");
  char root[PATH_MAX];
  snprintf(root, sizeof root, "%s/s", g_root);
  const char *roots[] = {root};
  CTUI_WM_FILES_IX_BUILD b = {.roots = roots, .nroots = 1, .meta = meta};
  CTUI_WM_FILES_IX_STATS st;
  CTUI_TEST_ASSERT(ctui_wm_files_index_build(NULL, &b, &st, err, sizeof err) ==
                       0,
                   "the default index built (%s)", err);

  static const char *const Q[][6] = {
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
  for (size_t i = 0; i < sizeof Q / sizeof *Q; i++) {
    all &= same_answer(Q[i]);
  }
  CTUI_TEST_ASSERT(all, "nine searches: the index answers as the walk");
  char sub[PATH_MAX];
  snprintf(sub, sizeof sub, "%s/s/sub", g_root);
  const char *argv[] = {"--search", "--index", "--format=json", "", sub, NULL};
  char *out = NULL;
  size_t len = 0;
  FILE *f = open_memstream(&out, &len);
  ctui_wm_files_search_main(5, (char **)argv, f, stderr);
  fclose(f);
  CTUI_TEST_ASSERT(out && strstr(out, "\"path\":\"") &&
                       strstr(out, "/s/sub/notes.txt") &&
                       !strstr(out, "tagged.flac"),
                   "a folder below a root: only what's in it");
  free(out);

  /* the files after the index: gone ones dropped, changed ones matched
   * as they are now; a new one isn't seen until a rebuild (step 3) */
  snprintf(p, sizeof p, "%s/s/sub/notes.txt", g_root);
  unlink(p);
  snprintf(p, sizeof p, "%s/s/sub/id3.mp3", g_root);
  write_file(p, "no longer a song", 16);
  snprintf(p, sizeof p, "%s/s/new.txt", g_root);
  write_file(p, "new", 3);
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
  snprintf(p, sizeof p, "%s/s/many/4077/late.txt", g_root);
  write_file(p, "late", 4);
  CTUI_TEST_ASSERT(has(1, ALL, "many/4077/late.txt"),
                   "one of 4100 folders changed: found (threads)");
  snprintf(p, sizeof p, "%s/s/sub/newdir", g_root);
  mkdir(p, 0755);
  snprintf(p, sizeof p, "%s/s/sub/newdir/deep", g_root);
  mkdir(p, 0755);
  snprintf(p, sizeof p, "%s/s/sub/newdir/deep/inside.txt", g_root);
  write_file(p, "in", 2);
  char from[PATH_MAX], to[PATH_MAX];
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
  snprintf(p, sizeof p, "%s/s/.hid/later.txt", g_root);
  write_file(p, "l", 1);
  CTUI_TEST_ASSERT(!has(1, ALL, "later.txt") && has(1, HID, "later.txt"),
                   "in a dot-folder: only with --hidden");

  /* the change file: each changed folder once */
  char changes[PATH_MAX], index[PATH_MAX];
  snprintf(index, sizeof index, "%s/xdg/ctui-files/index.json", g_root);
  ctui_wm_files_index_changes_path(index, changes, sizeof changes);
  CTUI_WM_FILES_IX_CHANGES *c = ctui_wm_files_index_changes_open(index);
  int noted = ctui_wm_files_index_changes_count(c);
  ctui_wm_files_index_changes_close(c);
  /* s (new.txt), many/4077, sub (a file gone, renamed, newdir), .hid
   * (later.txt), and the new newdir and newdir/deep, all of each */
  CTUI_TEST_ASSERT(noted == 6, "six folders noted (%d)", noted);
  struct stat ds;
  snprintf(p, sizeof p, "%s/s/sub/newdir", g_root);
  c = ctui_wm_files_index_changes_open(index);
  const CTUI_WM_FILES_IX_NOTE *nd =
      stat(p, &ds) == 0 ? ctui_wm_files_index_changes_get(
                              c, p,
                              (long long)ds.st_mtim.tv_sec * 1000000000LL +
                                  ds.st_mtim.tv_nsec)
                        : NULL;
  CTUI_TEST_ASSERT(nd && nd->whole && nd->nadd == 1 &&
                       !strcmp(nd->add[0].name, "deep") &&
                       (nd->add[0].flags & CTUI_WM_FILES_IXF_DIR),
                   "a new folder's note: all of it (deep, a folder)");
  snprintf(p, sizeof p, "%s/s/sub", g_root);
  nd = stat(p, &ds) == 0 ? ctui_wm_files_index_changes_get(
                               c, p,
                               (long long)ds.st_mtim.tv_sec * 1000000000LL +
                                   ds.st_mtim.tv_nsec)
                         : NULL;
  int has_renamed = 0, gone_small = 0, gone_notes = 0;
  for (int i = 0; nd && i < nd->nadd; i++) {
    has_renamed |= !strcmp(nd->add[i].name, "renamed.png");
  }
  for (int i = 0; nd && i < nd->ngone; i++) {
    gone_small |= !strcmp(nd->gone[i], "small.png");
    gone_notes |= !strcmp(nd->gone[i], "notes.txt");
  }
  CTUI_TEST_ASSERT(nd && !nd->whole && has_renamed && gone_small && gone_notes,
                   "sub's note: renamed.png added, small.png and notes.txt "
                   "gone");
  ctui_wm_files_index_changes_close(c);

  /* a note's names as the index writes them, read back */
  char other[PATH_MAX];
  snprintf(other, sizeof other, "%s/notes/index.json", g_root);
  snprintf(p, sizeof p, "%s/notes", g_root);
  mkdir(p, 0755);
  CTUI_WM_FILES_IX_ENTRY odd[8];
  int nodd = 0;
  for (int i = 0; ODD[i] && nodd < 8; i++) {
    odd[nodd++] = (CTUI_WM_FILES_IX_ENTRY){ODD[i], i, -5 + i, 0100644, 0};
  }
  const char *gone_odd[] = {"we\"ird\\name", "\xff"};
  CTUI_WM_FILES_IX_NOTE on = {0, nodd, 2, odd, gone_odd};
  c = ctui_wm_files_index_changes_open(other);
  ctui_wm_files_index_changes_note(c, "/odd \xfe dir", 7, &on);
  ctui_wm_files_index_changes_close(c);
  c = ctui_wm_files_index_changes_open(other);
  const CTUI_WM_FILES_IX_NOTE *back =
      ctui_wm_files_index_changes_get(c, "/odd \xfe dir", 7);
  int same_odd = back && back->nadd == nodd && back->ngone == 2 &&
                 !strcmp(back->gone[0], gone_odd[0]) &&
                 !strcmp(back->gone[1], gone_odd[1]);
  for (int i = 0; same_odd && i < nodd; i++) {
    same_odd = !strcmp(back->add[i].name, odd[i].name) &&
               back->add[i].size == i && back->add[i].mtime_ns == -5 + i &&
               back->add[i].mode == 0100644;
  }
  CTUI_TEST_ASSERT(same_odd, "a note's odd names and values read back");
  CTUI_TEST_ASSERT(!ctui_wm_files_index_changes_get(c, "/odd \xfe dir", 8),
                   "another mtime: not that note");
  ctui_wm_files_index_changes_close(c);
  size_t before = 0, after = 0;
  free(ctui_wm_file_read(changes, &before));
  free(search(1, ALL));
  free(ctui_wm_file_read(changes, &after));
  CTUI_TEST_ASSERT(before > 0 && after == before,
                   "searching again notes nothing twice");
  CTUI_TEST_ASSERT(ctui_wm_files_index_stale(index) == 0,
                   "four changed folders: not stale yet");
  CTUI_TEST_ASSERT(ctui_wm_files_index_build(NULL, &b, &st, err, sizeof err) ==
                           0 &&
                       access(changes, F_OK) != 0,
                   "a rebuild removes the change file");
  CTUI_TEST_ASSERT(same_answer(ALL), "after it: the walk's answer again");
}

/* a broken index: its roots still read off its first line, a search
 * walks meanwhile, a bare rebuild makes the same index again */
static void test_recover(void) {
  char index[PATH_MAX], err[256], r1[PATH_MAX], r2[PATH_MAX];
  snprintf(index, sizeof index, "%s/xdg/ctui-files/index.json", g_root);
  snprintf(r1, sizeof r1, "%s/s", g_root);
  snprintf(r2, sizeof r2, "%s/tree", g_root);
  const char *roots[] = {r1, r2};
  CTUI_WM_FILES_IX_BUILD b = {.roots = roots, .nroots = 2};
  CTUI_WM_FILES_IX_STATS st;
  CTUI_TEST_ASSERT(ctui_wm_files_index_build(NULL, &b, &st, err, sizeof err) ==
                       0,
                   "two roots indexed (%s)", err);
  static char found[4][PATH_MAX];
  CTUI_TEST_ASSERT(ctui_wm_files_index_roots(index, found, 4) == 2 &&
                       !strcmp(found[0], r1) && !strcmp(found[1], r2),
                   "the roots off the first line");
  struct stat sb;
  stat(index, &sb);
  CTUI_TEST_ASSERT(truncate(index, sb.st_size / 2) == 0 &&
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
  CTUI_WM_FILES_INDEX *ix = ctui_wm_files_index_open(index, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && ix &&
                       ctui_wm_files_index_roots(index, found, 4) == 2 &&
                       !strcmp(found[1], r2),
                   "a bare rebuild: the same two roots again (%s)", err);
  ctui_wm_files_index_close(ix);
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
  char rm[PATH_MAX + 16];
  snprintf(rm, sizeof rm, "rm -rf %s", g_root);
  if (system(rm) != 0) {
    perror("rm");
  }
  return ctui_test_summary();
}
