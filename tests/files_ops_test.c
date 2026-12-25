/* ctui-files' operations (apps/files/ops.c): names, new folders and
 * renames, the clipboard's formats, the trash (freedesktop spec), and
 * the job (copy, move, trash, delete in a child, conflicts answered). On
 * a scratch tree. */
#define _GNU_SOURCE

#include "files/ops.h"

#include "ctui.h"
#include "ctui_test.h"

#include <errno.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>

static char g_root[] = "/tmp/ctui-wm-files-ops-XXXXXX";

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

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", rel);
  }
}

/* a file's text ("" if it's not there) */
static const char *text_of(const char *rel) {
  static char buf[256];
  buf[0] = '\0';
  FILE *file = fopen(at(rel), "r");

  if (file) {
    size_t got = fread(buf, 1, sizeof buf - 1, file);
    buf[got] = '\0';
    fclose(file);
  }

  return buf;
}

static int there(const char *rel) {
  struct stat file_info;
  return lstat(at(rel), &file_info) == 0;
}

/* runs a job to its end, answering conflicts from answers in turn */
static CTUI_WM_FILES_JOB *run(int kind, const char *dest, const char *answers,
                              int nsrc, ...) {
  static CTUI_WM_FILES_JOB j = {.from_child = -1, .to_child = -1};
  ctui_wm_files_job_free(&j);
  j.kind = kind;

  if (dest) {
    snprintf(j.dest, sizeof j.dest, "%s", at(dest));
  }

  snprintf(j.home_trash, sizeof j.home_trash, "%s", at("Trash"));
  j.srcs = calloc((size_t)nsrc, sizeof *j.srcs);
  va_list ap;

  va_start(ap, nsrc);
  for (int i = 0; i < nsrc; i++) {
    j.srcs[j.count++] = strdup(at(va_arg(ap, const char *)));
  }

  va_end(ap);
  if (ctui_wm_files_job_start(&j) != 0) {
    return &j;
  }

  for (int guard = 0; guard < 1000; guard++) {
    struct pollfd poll_fd = {.fd = j.from_child, .events = POLLIN};
    poll(&poll_fd, 1, 2000);
    int what = ctui_wm_files_job_read(&j);

    if (what == CTUI_WM_FILES_JOB_CONFLICT) {
      ctui_wm_files_job_answer(&j, *answers ? *answers++ : 'c');
    }

    else if (what == CTUI_WM_FILES_JOB_DONE) {
      break;
    }
  }

  return &j;
}

int main(void) {
  ctui_log_init(E_ALL);
  CTUI_TEST_ASSERT(mkdtemp(g_root) != NULL, "a scratch tree");

  /* --- names, folders, renames --- */
  CTUI_TEST_ASSERT(ctui_wm_files_name_check("a b") == 0 &&
                       ctui_wm_files_name_check("") == EINVAL &&
                       ctui_wm_files_name_check("..") == EINVAL &&
                       ctui_wm_files_name_check("a/b") == EINVAL,
                   "names: blanks fine; empty, .., a '/' not");
  CTUI_TEST_ASSERT(ctui_wm_files_mkdir(g_root, "New") == 0 && there("New"),
                   "a new folder");
  CTUI_TEST_ASSERT(ctui_wm_files_mkdir(g_root, "New") == -EEXIST,
                   "a folder that's there already: EEXIST");
  put("a.txt", "A");
  put("b.txt", "B");
  CTUI_TEST_ASSERT(ctui_wm_files_rename(g_root, "a.txt", "b.txt") == -EEXIST &&
                       !strcmp(text_of("b.txt"), "B"),
                   "a rename never lands on something");
  CTUI_TEST_ASSERT(ctui_wm_files_rename(g_root, "a.txt", "c.txt") == 0 &&
                       !there("a.txt") && !strcmp(text_of("c.txt"), "A"),
                   "a rename");
  char name[NAME_MAX + 1];

  ctui_wm_files_free_name(g_root, "b.txt", 0, 0, name, sizeof name);
  CTUI_TEST_ASSERT(!strcmp(name, "b (2).txt"), "a free name: %s", name);
  ctui_wm_files_free_name(g_root, "b.txt", 0, 1, name, sizeof name);
  CTUI_TEST_ASSERT(!strcmp(name, "b (copy).txt"), "a copy's name: %s", name);
  ctui_wm_files_free_name(g_root, ".rc", 0, 0, name, sizeof name);
  CTUI_TEST_ASSERT(!strcmp(name, ".rc (2)"), "a dotfile has no extension: %s",
                   name);
  ctui_wm_files_free_name(g_root, "New", 1, 1, name, sizeof name);
  CTUI_TEST_ASSERT(!strcmp(name, "New (copy)"), "a folder's copy: %s", name);

  /* --- the clipboard --- */
  char *paths[] = {"/home/me/obs recs", "/tmp/ü%.txt"};
  CTUI_WM_FILES_CLIP clip = {
      .op = CTUI_WM_FILES_CUT, .paths = paths, .count = 2};
  char *gnome_text = ctui_wm_files_clip_gnome(&clip);
  char *url = ctui_wm_files_clip_uris(&clip);
  char *text = ctui_wm_files_clip_text(&clip);

  CTUI_TEST_ASSERT(!strcmp(gnome_text, "cut\nfile:///home/me/obs%20recs\n"
                                       "file:///tmp/%C3%BC%25.txt"),
                   "gnome-copied-files: %s", gnome_text);
  CTUI_TEST_ASSERT(!strcmp(url, "file:///home/me/obs%20recs\r\n"
                                "file:///tmp/%C3%BC%25.txt\r\n"),
                   "uri-list");
  CTUI_TEST_ASSERT(!strcmp(text, "/home/me/obs recs\n/tmp/ü%.txt"), "text");
  CTUI_WM_FILES_CLIP back = {0};

  CTUI_TEST_ASSERT(ctui_wm_files_clip_parse(&back, gnome_text, 1) == 0 &&
                       back.op == CTUI_WM_FILES_CUT && back.count == 2 &&
                       !strcmp(back.paths[0], paths[0]) &&
                       !strcmp(back.paths[1], paths[1]),
                   "gnome-copied-files back: cut, both paths decoded");
  back.op = CTUI_WM_FILES_COPY;
  CTUI_TEST_ASSERT(ctui_wm_files_clip_parse(
                       &back,
                       "# comment\r\nfile://localhost/etc/x\r\n"
                       "sftp://host/y\r\nfile:///a%00b\r\nhttps://z\r\n",
                       0) == 0 &&
                       back.count == 1 && !strcmp(back.paths[0], "/etc/x") &&
                       back.op == CTUI_WM_FILES_COPY,
                   "a uri-list: local files only, no %%00, op kept");
  CTUI_TEST_ASSERT(ctui_wm_files_clip_parse(&back, "hello world", 0) == -1,
                   "plain text isn't files");
  ctui_wm_files_clip_free(&back);
  free(gnome_text);
  free(url);
  free(text);
  /* longer than the PATH_MAX * 3 buffer each URI once went through */
  char *longp = malloc(20001);

  longp[0] = '/';
  memset(longp + 1, ' ', 19999);
  longp[20000] = '\0';
  CTUI_WM_FILES_CLIP long_clip = {.paths = &longp, .count = 1};

  url = ctui_wm_files_clip_uris(&long_clip);
  CTUI_TEST_ASSERT(ctui_wm_files_clip_parse(&back, url, 0) == 0 &&
                       !strcmp(back.paths[0], longp),
                   "a long path's URI isn't cut short (fuzz)");
  ctui_wm_files_clip_free(&back);
  free(url);
  free(longp);

  /* --- the trash --- */
  put("gone.txt", "G");
  char trash[PATH_MAX];
  char top[PATH_MAX];
  CTUI_TEST_ASSERT(ctui_wm_files_trash_dir(at("gone.txt"), at("Trash"), trash,
                                           sizeof trash, top,
                                           sizeof top) == 0 &&
                       !strcmp(trash, at("Trash")) && there("Trash/files") &&
                       there("Trash/info"),
                   "the same file system: the home trash, made");
  time_t when = 1790000000;
  CTUI_TEST_ASSERT(
      ctui_wm_files_trash(at("gone.txt"), at("Trash"), when) == 0 &&
          !there("gone.txt") && !strcmp(text_of("Trash/files/gone.txt"), "G"),
      "trashed: moved into files/");
  char want[PATH_MAX * 2];
  struct tm tm;
  localtime_r(&when, &tm);

  char stamp[32];
  strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%S", &tm);
  snprintf(want, sizeof want, "[Trash Info]\nPath=%s\nDeletionDate=%s\n",
           at("gone.txt"), stamp);
  CTUI_TEST_ASSERT(!strcmp(text_of("Trash/info/gone.txt.trashinfo"), want),
                   "its .trashinfo: %s",
                   text_of("Trash/info/gone.txt.trashinfo"));
  put("gone.txt", "G2");
  CTUI_TEST_ASSERT(ctui_wm_files_trash(at("gone.txt"), at("Trash"), when) ==
                           0 &&
                       !strcmp(text_of("Trash/files/gone (2).txt"), "G2") &&
                       there("Trash/info/gone (2).txt.trashinfo"),
                   "the same name again: a free one");
  CTUI_TEST_ASSERT(ctui_wm_files_trash(at("nope"), at("Trash"), when) ==
                       -ENOENT,
                   "nothing to trash: ENOENT");

  /* the record, restoring, tidying */
  char orig[PATH_MAX];
  char back_to[PATH_MAX];
  time_t deleted;
  CTUI_TEST_ASSERT(ctui_wm_files_trash_info(at("Trash"), "gone (2).txt", orig,
                                            sizeof orig, &deleted) == 0 &&
                       !strcmp(orig, at("gone.txt")) && deleted == when,
                   "the record: where from, when");
  CTUI_TEST_ASSERT(ctui_wm_files_restore(at("Trash"), "gone.txt", back_to,
                                         sizeof back_to) == 0 &&
                       !strcmp(back_to, at("gone.txt")) &&
                       !strcmp(text_of("gone.txt"), "G") &&
                       !there("Trash/info/gone.txt.trashinfo"),
                   "restored, its record gone");
  CTUI_TEST_ASSERT(ctui_wm_files_restore(at("Trash"), "gone (2).txt", back_to,
                                         sizeof back_to) == 0 &&
                       !strcmp(back_to, at("gone (2).txt")) &&
                       !strcmp(text_of("gone (2).txt"), "G2"),
                   "the name taken: a free one (%s)", back_to);
  mkdir(at("away"), 0755);
  put("away/far.txt", "F");
  ctui_wm_files_trash(at("away/far.txt"), at("Trash"), when);
  rmdir(at("away"));
  CTUI_TEST_ASSERT(ctui_wm_files_restore(at("Trash"), "far.txt", back_to,
                                         sizeof back_to) == 0 &&
                       !strcmp(text_of("away/far.txt"), "F"),
                   "its folder gone: made again");
  put("Trash/info/stray.txt.trashinfo", "[Trash Info]\nPath=/x\n");
  put("tidy.txt", "T");
  ctui_wm_files_trash(at("tidy.txt"), at("Trash"), when);
  CTUI_TEST_ASSERT(ctui_wm_files_trash_tidy(at("Trash")) == 1 &&
                       !there("Trash/info/stray.txt.trashinfo") &&
                       there("Trash/info/tidy.txt.trashinfo"),
                   "tidy: records without a file only");
  CTUI_TEST_ASSERT(ctui_wm_files_restore(at("Trash"), "nothing", back_to,
                                         sizeof back_to) == -ENOENT,
                   "no record: ENOENT");

  /* --- the job --- */
  mkdir(at("src"), 0755);
  mkdir(at("src/sub"), 0750);
  put("src/one.txt", "one");
  put("src/sub/two.txt", "two");
  symlink("one.txt", at("src/ln"));
  chmod(at("src/one.txt"), 0640);
  mkdir(at("dst"), 0755);
  /* tags and a comment on a file and a folder (a file system without
   * user attributes: nothing to check) */
  int has_xattrs =
      setxattr(at("src/one.txt"), "user.xdg.tags", "a,b", 3, 0) == 0 &&
      setxattr(at("src/sub"), "user.xdg.comment", "c", 1, 0) == 0;

  CTUI_WM_FILES_JOB *j = run(CTUI_WM_FILES_JOB_COPY, "dst", "", 1, "src");
  struct stat file_info;
  char link[64] = "";
  ssize_t got = readlink(at("dst/src/ln"), link, sizeof link - 1);

  stat(at("dst/src/one.txt"), &file_info);
  CTUI_TEST_ASSERT(
      j->done && !j->errors && !strcmp(j->first, "src") &&
          !strcmp(text_of("dst/src/one.txt"), "one") &&
          !strcmp(text_of("dst/src/sub/two.txt"), "two") && got == 7 &&
          !strcmp(link, "one.txt") && (file_info.st_mode & 0777) == 0640,
      "a tree copied: files, a folder, a link, modes (%s)", j->error);
  CTUI_TEST_ASSERT(j->bytes_total == 6 && j->bytes_done == 6 &&
                       j->items_total == 5 &&
                       ctui_wm_files_job_permille(j) == 1000,
                   "totals: %lld/%lld bytes, %d items", j->bytes_done,
                   j->bytes_total, j->items_total);
  CTUI_TEST_ASSERT(!there("dst/src/.one.txt.ctui-part-0") && there("src/ln"),
                   "no temp files left, the source untouched");
  char tags[16] = "";
  char comment[8] = "";
  ssize_t got_len =
      getxattr(at("dst/src/one.txt"), "user.xdg.tags", tags, sizeof tags - 1);
  ssize_t comment_len = getxattr(at("dst/src/sub"), "user.xdg.comment", comment,
                                 sizeof comment - 1);

  CTUI_TEST_ASSERT(!has_xattrs || (got_len == 3 && !memcmp(tags, "a,b", 3) &&
                                   comment_len == 1 && comment[0] == 'c'),
                   "a file's tags and a folder's comment copied along%s",
                   has_xattrs ? "" : " (no user attributes here: skipped)");

  j = run(CTUI_WM_FILES_JOB_COPY, ".", "", 1, "c.txt");
  CTUI_TEST_ASSERT(!strcmp(text_of("c (copy).txt"), "A") &&
                       !strcmp(j->first, "c (copy).txt"),
                   "a copy into its own folder: \"(copy)\" (%s)", j->first);

  put("src/one.txt", "ONE");
  run(CTUI_WM_FILES_JOB_COPY, "dst", "k", 1, "src/one.txt");
  CTUI_TEST_ASSERT(!strcmp(text_of("dst/one.txt"), "ONE"),
                   "no conflict: copied");
  put("src/one.txt", "uno");
  run(CTUI_WM_FILES_JOB_COPY, "dst", "k", 1, "src/one.txt");
  CTUI_TEST_ASSERT(!strcmp(text_of("dst/one.txt"), "ONE") &&
                       !strcmp(text_of("dst/one (2).txt"), "uno"),
                   "keep both: a free name");
  j = run(CTUI_WM_FILES_JOB_COPY, "dst", "s", 1, "src/one.txt");
  CTUI_TEST_ASSERT(!strcmp(text_of("dst/one.txt"), "ONE") && !j->errors,
                   "skip: left alone");
  run(CTUI_WM_FILES_JOB_COPY, "dst", "r", 1, "src/one.txt");
  CTUI_TEST_ASSERT(!strcmp(text_of("dst/one.txt"), "uno"), "replace");

  /* a folder onto a folder merges; replace-all answers once */
  put("src/sub/two.txt", "TWO");
  put("src/sub/three.txt", "three");
  j = run(CTUI_WM_FILES_JOB_COPY, "dst", "R", 1, "src");
  CTUI_TEST_ASSERT(!strcmp(text_of("dst/src/sub/two.txt"), "TWO") &&
                       !strcmp(text_of("dst/src/sub/three.txt"), "three") &&
                       !strcmp(text_of("dst/src/one.txt"), "uno") && !j->errors,
                   "merged, replace-all answered once (%s)", j->error);

  /* a file against a folder: replace becomes keep both */
  mkdir(at("dst/c.txt"), 0755);
  j = run(CTUI_WM_FILES_JOB_COPY, "dst", "r", 1, "c.txt");
  CTUI_TEST_ASSERT(j->conflict_mixed == 1 &&
                       !strcmp(text_of("dst/c (2).txt"), "A"),
                   "a file against a folder: never replaced");

  j = run(CTUI_WM_FILES_JOB_COPY, "src/sub", "", 1, "src");
  CTUI_TEST_ASSERT(j->errors == 1 && strstr(j->error, "Invalid") &&
                       !there("src/sub/src"),
                   "a folder into itself: refused (%s)", j->error);

  j = run(CTUI_WM_FILES_JOB_COPY, "dst", "c", 1, "src");
  CTUI_TEST_ASSERT(j->done && j->cancelled, "cancel at a conflict");

  /* move, trash, delete */
  mkdir(at("moved"), 0755);
  j = run(CTUI_WM_FILES_JOB_MOVE, "moved", "", 2, "c.txt", "b.txt");
  CTUI_TEST_ASSERT(!there("c.txt") && !there("b.txt") &&
                       !strcmp(text_of("moved/c.txt"), "A") &&
                       j->items_done == 2 && !j->errors,
                   "moved (renames)");
  j = run(CTUI_WM_FILES_JOB_TRASH, NULL, "", 1, "moved");
  CTUI_TEST_ASSERT(!there("moved") && there("Trash/files/moved/c.txt") &&
                       there("Trash/info/moved.trashinfo") && !j->errors,
                   "a folder trashed");
  j = run(CTUI_WM_FILES_JOB_DELETE, NULL, "", 1, "dst");
  CTUI_TEST_ASSERT(!there("dst") && !j->errors &&
                       j->items_done == j->items_total,
                   "a tree deleted: %d/%d", j->items_done, j->items_total);
  ctui_wm_files_job_free(j);

  char remove_cmd[PATH_MAX];
  snprintf(remove_cmd, sizeof remove_cmd, "rm -rf '%s'", g_root);
  CTUI_TEST_ASSERT(system(remove_cmd) == 0, "cleaned up");

  return ctui_test_summary();
}
