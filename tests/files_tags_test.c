/* ctui-files' tags, rating and comment (notes/files-search.md f6 step 4,
 * apps/files/xtags.c): tag lists tidied and edited, the attributes read
 * and written (Dolphin's names), several files edited at once, the
 * fields over them (tag merging a note's front matter), and searches
 * from the index: its columns, and what ctui-files set since the rebuild
 * through the change file. Skipped where the scratch folder's file system
 * keeps no user attributes. */
#define _GNU_SOURCE

#include "files/fileindex.h"
#include "files/search.h"
#include "files/xtags.h"

#include "ctui.h"
#include "ctui_test.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>

static char g_root[] = "/tmp/ctui-wm-files-tags-XXXXXX";
static char g_repo[PATH_MAX];

static const char *at(const char *rel) {
  static char buf[4][PATH_MAX];
  static int i;

  i = (i + 1) % 4;
  snprintf(buf[i], sizeof buf[i], "%s/%s", g_root, rel);
  return buf[i];
}

static void put(const char *rel, const char *text) {
  FILE *file = fopen(at(rel), "w");
  if (file) {
    fputs(text, file);
    fclose(file);
  }
}

static void test_lists(void) {
  char out[256];
  CTUI_TEST_ASSERT(
      ctui_wm_files_tags_tidy(" a, b,,a ,B, c d ", out, sizeof out) == 3 &&
          !strcmp(out, "a,b,c d"),
      "tidy: trimmed, empties and repeats (any case) gone (%s)", out);
  CTUI_TEST_ASSERT(ctui_wm_files_tags_has("a,Music,c d", "music") &&
                       ctui_wm_files_tags_has("a,Music,c d", "c d") &&
                       !ctui_wm_files_tags_has("a,Music", "mus"),
                   "has: whole tags, any case");
  ctui_wm_files_tags_edit("a,b,c", "d, a", "b", out, sizeof out);
  CTUI_TEST_ASSERT(!strcmp(out, "a,c,d"), "edit: b off, d on, a kept (%s)",
                   out);
  CTUI_TEST_ASSERT(
      ctui_wm_files_stars(-1) == -1 && ctui_wm_files_stars(0) == 0 &&
          ctui_wm_files_stars(7) == 4 && ctui_wm_files_stars(10) == 5,
      "stars: half up from Dolphin's 0-10");
}

/* --- searches --- */

static char *search(const char *mode, const char *query) {
  const char *argv[] = {"--search", mode, query, at("t"), NULL};
  char *out = NULL;
  size_t len = 0;
  FILE *file = open_memstream(&out, &len);
  FILE *err = fopen("/dev/null", "w");

  if (file && err) {
    ctui_wm_files_search_main(4, (char **)argv, file, err);
  }

  if (file) {
    fclose(file);
  }

  if (err) {
    fclose(err);
  }

  return out;
}

/* the walk and the index find the same (and name found in it) */
static int finds(const char *query, const char *name) {
  char *w = search("--no-index", query);
  char *i = search("--index", query);
  int ok = w && i && !strcmp(w, i) && (!name || strstr(w, name));

  if (!ok) {
    printf("  (%s: walk [%s] index [%s])\n", query, w ? w : "", i ? i : "");
  }

  free(w);
  free(i);
  return ok;
}

static int index_finds(const char *query, const char *name) {
  char *i = search("--index", query);
  int ok = i && strstr(i, name);

  free(i);
  return ok;
}

static void done_note(void *ctx, const char *path,
                      const CTUI_WM_FILES_XATTRS *x) {
  ctui_wm_files_index_changes_xattrs(ctx, path, x);
}

static void test_files(void) {
  mkdir(at("t"), 0755);
  mkdir(at("t/sub"), 0755);
  put("t/one.txt", "1");
  put("t/two.txt", "2");
  put("t/sub/three.txt", "3");
  put("t/note.md", "---\ntags: [recipe, soup]\n---\nhi\n");
  CTUI_WM_FILES_XATTRS x = {"music, to do", 7, "first line\nsecond"};

  if (ctui_wm_files_xattrs_write(at("t/one.txt"), &x) != 0) {
    CTUI_TEST_ASSERT(errno == ENOTSUP, "no user attributes here: ENOTSUP (%s)",
                     strerror(errno));
    printf("  (skipped: %s keeps no user attributes)\n", g_root);
    return;
  }

  char raw[64] = "";
  ssize_t got = getxattr(at("t/one.txt"), "user.xdg.tags", raw, sizeof raw - 1);
  CTUI_TEST_ASSERT(got > 0 && !strcmp(raw, "music, to do"),
                   "written under Dolphin's names (%s)", raw);
  CTUI_WM_FILES_XATTRS xattrs;
  CTUI_TEST_ASSERT(ctui_wm_files_xattrs_read(at("t/one.txt"), &xattrs) == 1 &&
                       !strcmp(xattrs.tags, "music,to do") &&
                       xattrs.rating == 7 &&
                       !strcmp(xattrs.comment, "first line"),
                   "read back: tags tidied, the rating, the comment's first "
                   "line");
  CTUI_TEST_ASSERT(ctui_wm_files_xattrs_read(at("t/two.txt"), &xattrs) == 0 &&
                       xattrs.rating == -1 && !xattrs.tags[0],
                   "a file with none: 0");
  CTUI_WM_FILES_XATTRS none = {"", -1, ""};

  ctui_wm_files_xattrs_write(at("t/two.txt"), &none);
  CTUI_TEST_ASSERT(listxattr(at("t/two.txt"), raw, sizeof raw) == 0,
                   "nothing written for nothing");

  /* two files edited at once: what they share, the edit onto each */
  ctui_wm_files_xattrs_write(at("t/two.txt"),
                             &(CTUI_WM_FILES_XATTRS){"to do,soup", 4, ""});
  char *both[] = {(char *)at("t/one.txt"), (char *)at("t/two.txt")};
  char path0[PATH_MAX];
  char path1[PATH_MAX];

  snprintf(path0, sizeof path0, "%s", both[0]);
  snprintf(path1, sizeof path1, "%s", both[1]);
  char *paths[] = {path0, path1};
  CTUI_WM_FILES_XATTRS shared;
  int mixed;
  ctui_wm_files_xattrs_shared(paths, 2, &shared, &mixed);
  CTUI_TEST_ASSERT(
      !strcmp(shared.tags, "to do") &&
          mixed == (CTUI_WM_FILES_MIXED_RATING | CTUI_WM_FILES_MIXED_COMMENT),
      "shared: the tag both have, rating and comment mixed");
  CTUI_WM_FILES_XATTRS after = shared;
  snprintf(after.tags, sizeof after.tags, "done");

  /* the index first, so the edit after it has to come through the
   * change file */
  CTUI_WM_FILES_IX_BUILD build = {.roots = (const char *[]){at("t")},
                                  .nroots = 1,
                                  .meta = ctui_wm_files_meta()};
  char rootbuf[PATH_MAX];
  snprintf(rootbuf, sizeof rootbuf, "%s", at("t"));
  const char *roots[] = {rootbuf};
  build.roots = roots;
  CTUI_WM_FILES_IX_STATS st;
  char err[256];

  CTUI_TEST_ASSERT(
      ctui_wm_files_index_build(NULL, &build, &st, err, sizeof err) == 0 &&
          st.tagged == 2,
      "indexed: two entries with attributes (%lld; %s)", st.tagged, err);
  CTUI_TEST_ASSERT(
      finds("tag:music", "one.txt") && finds("is:tagged", "two.txt") &&
          finds("rating>=4", "one.txt") && finds("comment:first", "one.txt") &&
          finds("tag:recipe", "note.md") && finds("-is:tagged", "three.txt"),
      "the walk and the index alike: tags, flags, stars, "
      "comments, a note's front matter in tag");

  char index[PATH_MAX];
  ctui_wm_files_index_path(index, sizeof index);
  CTUI_WM_FILES_IX_CHANGES *changes = ctui_wm_files_index_changes_open(index);
  int w =
      ctui_wm_files_xattrs_apply(paths, 2, &shared, &after, done_note, changes);
  ctui_wm_files_index_changes_close(changes);
  CTUI_WM_FILES_XATTRS a0;
  CTUI_WM_FILES_XATTRS a1;

  ctui_wm_files_xattrs_read(path0, &a0);
  ctui_wm_files_xattrs_read(path1, &a1);
  CTUI_TEST_ASSERT(w == 2 && !strcmp(a0.tags, "music,done") &&
                       !strcmp(a1.tags, "soup,done") && a0.rating == 7 &&
                       a1.rating == 4,
                   "applied: to do off both, done on both, the rest kept "
                   "(%s / %s)",
                   a0.tags, a1.tags);
  CTUI_TEST_ASSERT(index_finds("tag:done", "one.txt") &&
                       index_finds("tag:done", "two.txt") &&
                       finds("tag:done", "two.txt"),
                   "the index sees the edit through the change file");
  char *still = search("--index", "tag:\"to do\"");

  CTUI_TEST_ASSERT(still && !still[0], "and not the tag taken off");
  free(still);
  /* set by another program: the index knows only after a rebuild */
  setxattr(at("t/sub/three.txt"), "user.xdg.tags", "elsewhere", 9, 0);
  CTUI_TEST_ASSERT(!index_finds("tag:elsewhere", "three.txt"),
                   "a tag set elsewhere: not until a rebuild");
  ctui_wm_files_index_build(NULL, &build, &st, err, sizeof err);
  CTUI_TEST_ASSERT(finds("tag:elsewhere", "three.txt"), "after it: found");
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
  test_lists();
  test_files();
  char remove_cmd[PATH_MAX + 16];

  snprintf(remove_cmd, sizeof remove_cmd, "rm -rf %s", g_root);
  if (system(remove_cmd) != 0) {
    perror("rm");
  }

  return ctui_test_summary();
}
