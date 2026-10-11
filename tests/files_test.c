/* ctui-files' model (apps/files/): tidy paths, reading a directory, the
 * view (dotfiles, filter, sorts, directories first), sizes and times,
 * the places sidebar, and the preview. On a scratch tree. */
#define _GNU_SOURCE

#include "files/arcview.h"
#include "files/dir.h"
#include "files/fields.h"
#include "files/goto.h"
#include "files/ops.h"
#include "files/places.h"
#include "files/preview.h"

#include "xdg/mime.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

static char g_root[] = "/tmp/ctui-wm-files-XXXXXX";

static void put(const char *name, const char *text, size_t len) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/%s", g_root, name);
  FILE *f = fopen(path, "w");
  if (f) {
    fwrite(text, 1, len, f);
    fclose(f);
  } else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }
}

static void age(const char *name, time_t when) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/%s", g_root, name);
  struct timeval tv[2] = {{when, 0}, {when, 0}};
  utimes(path, tv);
}

/* the view's names, '|'-joined */
static const char *names(const CTUI_WM_FILES_DIR *d) {
  static char out[512];
  out[0] = '\0';
  for (int i = 0; i < d->shown_count; i++) {
    if (i) {
      strcat(out, "|");
    }
    strcat(out, ctui_wm_files_at(d, i)->name);
  }
  return out;
}

int main(void) {
  ctui_log_init(E_ALL);
  CTUI_TEST_ASSERT(mkdtemp(g_root) != NULL, "a scratch tree");

  /* --- tidy --- */
  char out[PATH_MAX];
  ctui_wm_files_tidy("/a/./b/../c//d/", out, sizeof out);
  CTUI_TEST_ASSERT(!strcmp(out, "/a/c/d"), "tidy: %s", out);
  ctui_wm_files_tidy("/../..", out, sizeof out);
  CTUI_TEST_ASSERT(!strcmp(out, "/"), "tidy: nothing above the root");
  char cwd[PATH_MAX];
  CTUI_TEST_ASSERT(getcwd(cwd, sizeof cwd) != NULL, "the cwd");
  ctui_wm_files_tidy("x/..", out, sizeof out);
  CTUI_TEST_ASSERT(!strcmp(out, cwd), "tidy: relative to the cwd");

  /* --- a directory --- */
  put("b.txt", "hello\nworld\n", 12);
  put("a10", "0123456789", 10);
  put("a2", "", 0);
  put(".hidden", "x", 1);
  put("run.sh", "#!/bin/sh\n", 10);
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/run.sh", g_root);
  chmod(path, 0755);
  snprintf(path, sizeof path, "%s/Dir", g_root);
  mkdir(path, 0755);
  snprintf(path, sizeof path, "%s/Dir/inner", g_root);
  mkdir(path, 0755);
  snprintf(path, sizeof path, "%s/ln", g_root);
  CTUI_TEST_ASSERT(symlink("Dir", path) == 0, "a link to a directory");
  snprintf(path, sizeof path, "%s/gone", g_root);
  CTUI_TEST_ASSERT(symlink("nowhere", path) == 0, "a broken link");
  time_t now = time(NULL);
  age("a10", now - 3600);
  age("a2", now - 7200);
  age("b.txt", now - 60);

  CTUI_WM_FILES_DIR d = {0};
  char messy[600];
  snprintf(messy, sizeof messy, "%s/Dir/../", g_root);
  CTUI_TEST_ASSERT(ctui_wm_files_load(&d, messy) == 0 &&
                       !strcmp(d.path, g_root),
                   "load tidies its path (%s)", d.path);
  CTUI_TEST_ASSERT(d.all_count == 8, "every entry read (%d)", d.all_count);
  CTUI_TEST_ASSERT(!strcmp(names(&d), "Dir|ln|a2|a10|b.txt|gone|run.sh"),
                   "directories first, natural order, no dotfiles: %s",
                   names(&d));
  CTUI_WM_FILE *ln = ctui_wm_files_at(&d, ctui_wm_files_find(&d, "ln"));
  CTUI_WM_FILE *gone = ctui_wm_files_at(&d, ctui_wm_files_find(&d, "gone"));
  CTUI_WM_FILE *run = ctui_wm_files_at(&d, ctui_wm_files_find(&d, "run.sh"));
  CTUI_TEST_ASSERT(ln->is_dir && ln->is_link && !ln->broken,
                   "a link to a directory is one");
  CTUI_TEST_ASSERT(gone->is_link && gone->broken && !gone->is_dir,
                   "a broken link says so");
  CTUI_TEST_ASSERT(run->exec, "an executable file");

  d.hidden = 1;
  ctui_wm_files_view(&d);
  CTUI_TEST_ASSERT(d.shown_count == 8 && ctui_wm_files_find(&d, ".hidden") >= 0,
                   "dotfiles on");
  d.hidden = 0;
  snprintf(d.filter, sizeof d.filter, "A1");
  ctui_wm_files_view(&d);
  CTUI_TEST_ASSERT(!strcmp(names(&d), "a10"), "filter, any case: %s",
                   names(&d));
  /* the filter is a query (fields.h) */
  static const char *const QUERIES[][2] = {
      {"size>=10 -is:exec", "a10|b.txt"},
      {"age>30m", "a2|a10"},
      {"is:dir", "Dir|ln"},
      {"is:empty", "a2"},
      {"is:broken OR is:link", "ln|gone"},
      {"ext:txt,SH", "b.txt|run.sh"},
      {"name:a?", "a2"},
      {"a OR run", "a2|a10|run.sh"},
      {"-a -dir", "ln|b.txt|gone|run.sh"},
      {"size>1G", ""},
  };
  for (size_t i = 0; i < sizeof QUERIES / sizeof *QUERIES; i++) {
    snprintf(d.filter, sizeof d.filter, "%s", QUERIES[i][0]);
    ctui_wm_files_view(&d);
    CTUI_TEST_ASSERT(!strcmp(names(&d), QUERIES[i][1]), "filter \"%s\": %s",
                     QUERIES[i][0], names(&d));
  }
  d.filter[0] = '\0';
  d.sort = CTUI_WM_FILES_BY_SIZE;
  d.desc = 1;
  ctui_wm_files_view(&d);
  CTUI_TEST_ASSERT(!strcmp(names(&d), "Dir|ln|b.txt|a10|run.sh|gone|a2"),
                   "by size, largest first (directories still first, ties "
                   "by name): %s",
                   names(&d));
  d.sort = CTUI_WM_FILES_BY_NAME;
  ctui_wm_files_view(&d);
  CTUI_TEST_ASSERT(!strcmp(names(&d), "ln|Dir|run.sh|gone|b.txt|a10|a2"),
                   "by name, Z to A: %s", names(&d));
  d.sort = CTUI_WM_FILES_BY_TIME;
  d.desc = 0;
  ctui_wm_files_view(&d);
  CTUI_TEST_ASSERT(!strncmp(names(&d) + strlen("Dir|ln|"), "a2|a10|b.txt", 12),
                   "by time, oldest first: %s", names(&d));
  CTUI_TEST_ASSERT(ctui_wm_files_find(&d, "nope") == -1, "find: not there");
  ctui_wm_files_at(&d, ctui_wm_files_find(&d, "a2"))->marked = 1;
  ctui_wm_files_at(&d, ctui_wm_files_find(&d, "run.sh"))->marked = 1;
  CTUI_WM_FILES_DIR again = {0};
  snprintf(path, sizeof path, "%s/run.sh", g_root);
  unlink(path);
  ctui_wm_files_load(&again, g_root);
  CTUI_TEST_ASSERT(
      ctui_wm_files_marks_carry(&again, &d) == 1 &&
          ctui_wm_files_marked(&again) == 1 &&
          ctui_wm_files_at(&again, ctui_wm_files_find(&again, "a2"))->marked,
      "marks carried over a reload, by name (a gone one: not)");
  ctui_wm_files_free(&again);
  put("run.sh", "#!/bin/sh\n", 10);
  chmod(path, 0755);

  CTUI_WM_FILES_DIR root = {0};
  snprintf(root.path, sizeof root.path, "/");
  ctui_wm_files_join(&root, "etc", out, sizeof out);
  CTUI_TEST_ASSERT(!strcmp(out, "/etc"), "join at the root: %s", out);

  CTUI_WM_FILES_DIR missing = {.hidden = 1};
  snprintf(path, sizeof path, "%s/none", g_root);
  CTUI_TEST_ASSERT(ctui_wm_files_load(&missing, path) == -1 && missing.error &&
                       missing.hidden && missing.shown_count == 0,
                   "a missing directory: an error, settings kept");

  /* --- sizes, times, names --- */
  char s[64];
  ctui_wm_files_size(12, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "12 B"), "size %s", s);
  ctui_wm_files_size(4300, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "4.2 K"), "size %s", s);
  ctui_wm_files_size(1610612736LL, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "1.5 G"), "size %s", s);
  ctui_wm_files_size(52428800LL, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "50 M"), "size %s", s);
  struct tm tm = {.tm_year = 126,
                  .tm_mon = 8,
                  .tm_mday = 26,
                  .tm_hour = 18,
                  .tm_min = 40,
                  .tm_isdst = -1};
  time_t t = mktime(&tm);
  ctui_wm_files_time(t, t + 60, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "18:40"), "today: %s", s);
  ctui_wm_files_time(t - 2 * 86400, t, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "Sep 24 18:40"), "this year: %s", s);
  ctui_wm_files_time(t - 400 * 86400, t, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "2025-08-22"), "before: %s", s);
  CTUI_TEST_ASSERT(ctui_wm_files_natcmp("file2", "file10") < 0 &&
                       ctui_wm_files_natcmp("B", "a") > 0 &&
                       ctui_wm_files_natcmp("x007", "x7") == 0 &&
                       ctui_wm_files_natcmp("ab", "abc") < 0,
                   "natural order");

  /* --- preview --- */
  CTUI_WM_FILES_PREVIEW p;
  snprintf(path, sizeof path, "%s/b.txt", g_root);
  CTUI_WM_FILE *bt = ctui_wm_files_at(&d, ctui_wm_files_find(&d, "b.txt"));
  ctui_wm_files_preview(&p, path, bt, now);
  CTUI_TEST_ASSERT(!strcmp(p.type, "text/plain") && p.body &&
                       !strcmp(p.body, "hello\nworld\n") &&
                       strstr(p.info, "text/plain, 12 B") &&
                       strstr(p.info, "-rw"),
                   "a text file: its head (%s | %s)", p.type, p.info);
  ctui_wm_files_preview_free(&p);
  snprintf(path, sizeof path, "%s/run.sh", g_root);
  ctui_wm_files_preview(&p, path, run, now);
  CTUI_TEST_ASSERT(p.body && !strcmp(p.body, "#!/bin/sh\n"),
                   "a script (%s) shows as text too", p.type);
  ctui_wm_files_preview_free(&p);
  put("blob.bin", "ab\0cd", 5);
  CTUI_WM_FILE blob = {.name = "blob.bin", .size = 5, .mode = S_IFREG | 0644};
  snprintf(path, sizeof path, "%s/blob.bin", g_root);
  ctui_wm_files_preview(&p, path, &blob, now);
  CTUI_TEST_ASSERT(!p.body && strstr(p.info, "5 B"), "a binary: no body (%s)",
                   p.type);
  ctui_wm_files_preview_free(&p);
  CTUI_WM_FILE *dir = ctui_wm_files_at(&d, ctui_wm_files_find(&d, "Dir"));
  snprintf(path, sizeof path, "%s/Dir", g_root);
  ctui_wm_files_preview(&p, path, dir, now);
  CTUI_TEST_ASSERT(p.body && !strcmp(p.body, "inner/\n") &&
                       strstr(p.info, "folder, 1 item") &&
                       strstr(p.info, "drwx"),
                   "a directory: its names (%s)", p.info);
  ctui_wm_files_preview_free(&p);
  snprintf(path, sizeof path, "%s/gone", g_root);
  ctui_wm_files_preview(&p, path, gone, now);
  CTUI_TEST_ASSERT(!p.body && strstr(p.info, "-> nowhere"),
                   "a broken link: where it points (%s)", p.info);
  ctui_wm_files_preview_free(&p);
  /* a big text file: cut at its last whole line */
  size_t big = CTUI_WM_FILES_PREVIEW_MAX + 100;
  char *text = malloc(big);
  for (size_t i = 0; i < big; i++) {
    text[i] = i % 10 == 9 ? '\n' : 'x';
  }
  text[CTUI_WM_FILES_PREVIEW_MAX - 3] = 'Y'; /* inside the cut line */
  put("big.txt", text, big);
  free(text);
  CTUI_WM_FILE bigf = {
      .name = "big.txt", .size = (long long)big, .mode = S_IFREG | 0644};
  snprintf(path, sizeof path, "%s/big.txt", g_root);
  ctui_wm_files_preview(&p, path, &bigf, now);
  CTUI_TEST_ASSERT(p.body && p.len < CTUI_WM_FILES_PREVIEW_MAX &&
                       p.body[p.len - 1] == '\n' && !strchr(p.body, 'Y'),
                   "a big file's head ends at a whole line (%zu)", p.len);
  ctui_wm_files_preview_free(&p);
  char perms[11];
  ctui_wm_files_perms(S_IFDIR | 0750, perms);
  CTUI_TEST_ASSERT(!strcmp(perms, "drwxr-x---"), "perms %s", perms);

  /* --- places --- */
  char home[600], config[700], mounts[700];
  snprintf(home, sizeof home, "%s/home", g_root);
  snprintf(config, sizeof config, "%s/.config", home);
  mkdir(home, 0755);
  mkdir(config, 0755);
  snprintf(path, sizeof path, "%s/Music", home);
  mkdir(path, 0755);
  snprintf(path, sizeof path, "%s/gtk-3.0", config);
  mkdir(path, 0755);
  snprintf(path, sizeof path, "%s/user-dirs.dirs", config);
  FILE *f = fopen(path, "w");
  fprintf(f, "# comment\nXDG_MUSIC_DIR=\"$HOME/Music\"\n"
             "XDG_VIDEOS_DIR=\"$HOME/Videos\"\n" /* not there */
             "XDG_DESKTOP_DIR=\"$HOME/\"\n"
             "XDG_TEMPLATES_DIR=\"$HOME/Music\"\n");
  fclose(f);
  snprintf(path, sizeof path, "%s/gtk-3.0/bookmarks", config);
  f = fopen(path, "w");
  fprintf(f, "file:///srv/obs%%20recs obs recs\nfile:///opt\n"
             "sftp://host/x remote\n");
  fclose(f);
  snprintf(mounts, sizeof mounts, "%s/mounts", g_root);
  f = fopen(mounts, "w");
  fprintf(f, "proc /proc proc rw 0 0\n"
             "/dev/sdb1 /run/media/me/USB\\040STICK vfat rw 0 0\n"
             "/dev/sdc1 /mnt/backup ext4 rw 0 0\n");
  fclose(f);
  CTUI_WM_FILES_PLACES pl;
  ctui_wm_files_places_load(&pl, home, config, mounts, NULL);
  CTUI_TEST_ASSERT(pl.count == 10, "places: %d", pl.count);
  CTUI_TEST_ASSERT(
      !strcmp(pl.items[0].label, "Places") && !pl.items[0].path[0] &&
          !strcmp(pl.items[1].path, home) &&
          !strcmp(pl.items[2].label, "Music") && !strcmp(pl.items[3].path, "/"),
      "home, the user dirs that exist (not $HOME itself, not "
      "templates), the root");
  CTUI_TEST_ASSERT(!strcmp(pl.items[4].label, "Bookmarks") &&
                       !strcmp(pl.items[5].path, "/srv/obs recs") &&
                       !strcmp(pl.items[5].label, "obs recs") &&
                       !strcmp(pl.items[6].label, "opt"),
                   "bookmarks: decoded, labelled, only file:// ones");
  CTUI_TEST_ASSERT(!strcmp(pl.items[7].label, "Devices") &&
                       !strcmp(pl.items[8].path, "/run/media/me/USB STICK") &&
                       !strcmp(pl.items[8].label, "USB STICK") &&
                       !strcmp(pl.items[9].path, "/mnt/backup"),
                   "devices: removable mounts, blanks decoded");
  ctui_wm_files_places_load(&pl, home, config, mounts, "/t/Trash/files");
  CTUI_TEST_ASSERT(pl.count == 11 && !strcmp(pl.items[4].label, "Trash") &&
                       !strcmp(pl.items[4].path, "/t/Trash/files"),
                   "the trash, last under Places");
  /* a drive with something in its trash, another with an empty one */
  char drive[700], drive2[700];
  unsigned uid = (unsigned)getuid();
  snprintf(drive, sizeof drive, "%s/drive", g_root);
  snprintf(drive2, sizeof drive2, "%s/drive2", g_root);
  snprintf(path, sizeof path,
           "mkdir -p '%s/.Trash-%u/files' '%s/.Trash/%u/files' && "
           "touch '%s/.Trash-%u/files/old.txt'",
           drive, uid, drive2, uid, drive, uid);
  CTUI_TEST_ASSERT(system(path) == 0, "drive trashes made");
  f = fopen(mounts, "a");
  fprintf(f, "/dev/sdd1 %s ext4 rw 0 0\n/dev/sde1 %s ext4 rw 0 0\n", drive,
          drive2);
  fclose(f);
  ctui_wm_files_places_load(&pl, home, config, mounts, "/t/Trash/files");
  char want[800];
  snprintf(want, sizeof want, "%s/.Trash-%u/files", drive, uid);
  CTUI_TEST_ASSERT(pl.count == 12 &&
                       !strcmp(pl.items[5].label, "Trash on drive") &&
                       !strcmp(pl.items[5].path, want) &&
                       !strcmp(pl.items[6].label, "Bookmarks"),
                   "a drive's trash with something in it follows the home "
                   "trash; an empty one doesn't show (%d)",
                   pl.count);

  /* an archive's folders, from its listing */
  CTUI_WM_ARCHIVE_ENTRY ents[] = {
      {.path = "docs", .is_dir = 1},
      {.path = "docs/readme.txt",
       .size = 14,
       .mtime = 1700000000,
       .mode = 0644},
      {.path = "src/deep/main.c", .size = 10, .mode = 0755},
      {.path = "top.txt", .size = 3, .mode = 0644},
  };
  CTUI_WM_FILES_DIR ad = {0};
  CTUI_TEST_ASSERT(ctui_wm_files_arc_dir(&ad, "/d/a.zip", ents, 4, "") == 0 &&
                       !strcmp(ad.path, "/d/a.zip") && ad.all_count == 3 &&
                       ad.shown_count == 3 &&
                       ctui_wm_files_at(&ad, 0)->is_dir &&
                       !strcmp(ctui_wm_files_at(&ad, 1)->name, "src") &&
                       ctui_wm_files_at(&ad, 1)->is_dir &&
                       !strcmp(ctui_wm_files_at(&ad, 2)->name, "top.txt") &&
                       ctui_wm_files_at(&ad, 2)->size == 3,
                   "the top: a listed folder, one only implied (src), a "
                   "file; folders first");
  ctui_wm_files_free(&ad);
  ad = (CTUI_WM_FILES_DIR){0};
  CTUI_TEST_ASSERT(ctui_wm_files_arc_dir(&ad, "/d/a.zip", ents, 4, "src") ==
                           0 &&
                       !strcmp(ad.path, "/d/a.zip/src") && ad.all_count == 1 &&
                       !strcmp(ad.all[0].name, "deep") && ad.all[0].is_dir,
                   "an implied folder opens too");
  ctui_wm_files_free(&ad);
  ad = (CTUI_WM_FILES_DIR){0};
  CTUI_TEST_ASSERT(
      ctui_wm_files_arc_dir(&ad, "/d/a.zip", ents, 4, "src/deep") == 0 &&
          ad.all_count == 1 && ad.all[0].exec && !ad.all[0].is_dir,
      "a file inside, executable by its mode");
  ctui_wm_files_free(&ad);
  ad = (CTUI_WM_FILES_DIR){0};
  CTUI_TEST_ASSERT(
      ctui_wm_files_arc_dir(&ad, "/d/a.zip", ents, 4, "top.txt") == -1 &&
          ctui_wm_files_arc_dir(&ad, "/d/a.zip", ents, 4, "nope") == -1,
      "a file or nothing isn't a folder");
  ctui_wm_files_free(&ad);
  CTUI_TEST_ASSERT(
      ctui_wm_files_arc_name("x.ZIP") && ctui_wm_files_arc_name("a.tar.gz") &&
          ctui_wm_files_arc_name("b.tgz") && ctui_wm_files_arc_name("c.7z") &&
          !ctui_wm_files_arc_name("notes.gz") &&
          !ctui_wm_files_arc_name("zip") && !ctui_wm_files_arc_name("a.txt"),
      "archives by name, a plain .gz isn't one");

  /* "Go to": the box's text as zsh's line and back, and resolved */
  char gl[512], gt[512], gp[PATH_MAX];
  ctui_wm_files_goto_line("My Docs/x", "/home/me", gl, sizeof gl);
  CTUI_TEST_ASSERT(!strcmp(gl, "cd /home/me/My\\ Docs/x"),
                   "relative: made absolute, quoted for zsh (%s)", gl);
  ctui_wm_files_goto_line("~/a b", "/x", gl, sizeof gl);
  CTUI_TEST_ASSERT(!strcmp(gl, "cd ~/a\\ b"), "~ kept bare for zsh (%s)", gl);
  ctui_wm_files_goto_line("x", "/", gl, sizeof gl);
  CTUI_TEST_ASSERT(!strcmp(gl, "cd /x"), "from the root: one slash");
  ctui_wm_files_goto_text("cd ~/My\\ Docs/", gt, sizeof gt);
  CTUI_TEST_ASSERT(!strcmp(gt, "~/My Docs/"), "a completion back as text (%s)",
                   gt);
  CTUI_TEST_ASSERT(
      ctui_wm_files_goto_resolve("~/a/../b/", "/x", "/home/me", gp,
                                 sizeof gp) == 0 &&
          !strcmp(gp, "/home/me/b") &&
          ctui_wm_files_goto_resolve("c", "/x/y", "/home/me", gp, sizeof gp) ==
              0 &&
          !strcmp(gp, "/x/y/c") &&
          ctui_wm_files_goto_resolve("  ", "/x", "/h", gp, sizeof gp) == -1,
      "resolved: ~ and .., relative to the folder; empty: no");

  /* which folders are a trash's files/ */
  char tr[PATH_MAX];
  CTUI_TEST_ASSERT(ctui_wm_files_view_trash("/h/.local/share/Trash/files",
                                            "/h/.local/share/Trash", 1000, tr,
                                            sizeof tr) &&
                       !strcmp(tr, "/h/.local/share/Trash"),
                   "the home trash");
  CTUI_TEST_ASSERT(ctui_wm_files_view_trash("/mnt/d/.Trash-1000/files", "/h/T",
                                            1000, tr, sizeof tr) &&
                       !strcmp(tr, "/mnt/d/.Trash-1000") &&
                       ctui_wm_files_view_trash("/mnt/d/.Trash/1000/files",
                                                "/h/T", 1000, tr, sizeof tr) &&
                       !strcmp(tr, "/mnt/d/.Trash/1000") &&
                       ctui_wm_files_view_trash("/.Trash-1000/files", "/h/T",
                                                1000, tr, sizeof tr) &&
                       !strcmp(tr, "/.Trash-1000"),
                   "drives' trashes, both kinds, the root's too");
  CTUI_TEST_ASSERT(
      !ctui_wm_files_view_trash("/mnt/d/.Trash-1001/files", "/h/T", 1000, tr,
                                sizeof tr) &&
          !ctui_wm_files_view_trash("/mnt/d/x/1000/files", "/h/T", 1000, tr,
                                    sizeof tr) &&
          !ctui_wm_files_view_trash("/mnt/d/.Trash-1000/info", "/h/T", 1000, tr,
                                    sizeof tr) &&
          !ctui_wm_files_view_trash("/files", "", 1000, tr, sizeof tr),
      "someone else's, a plain folder, info/: no trash view");

  ctui_wm_files_free(&d);

  /* a filter that isn't a query is the name's text; types by name */
  snprintf(path, sizeof path, "%s/q", g_root);
  mkdir(path, 0755);
  put("q/re: x", "", 0);
  put("q/song.FLAC", "", 0);
  put("q/x.tar.gz", "", 0);
  put("q/main.c", "", 0);
  CTUI_WM_FILES_DIR q = {0};
  ctui_wm_files_load(&q, path);
  snprintf(q.filter, sizeof q.filter, "RE: X");
  ctui_wm_files_view(&q);
  CTUI_TEST_ASSERT(!strcmp(names(&q), "re: x"),
                   "no field \"re\": the text, any case (%s)", names(&q));
  char cat[64];
  ctui_wm_files_categories("text/x-csrc", cat, sizeof cat);
  CTUI_TEST_ASSERT(!strcmp(cat, "text code"), "C: text and code (%s)", cat);
  ctui_wm_files_categories("application/x-shellscript", cat, sizeof cat);
  CTUI_TEST_ASSERT(!strcmp(cat, "code text"), "a script: code, so text (%s)",
                   cat);
  ctui_wm_files_categories("application/x-compressed-tar", cat, sizeof cat);
  CTUI_TEST_ASSERT(!strcmp(cat, "archive"), "a tarball (%s)", cat);
  ctui_wm_files_categories("application/pdf", cat, sizeof cat);
  CTUI_TEST_ASSERT(!strcmp(cat, "doc"), "a PDF (%s)", cat);
  ctui_wm_files_categories("application/octet-stream", cat, sizeof cat);
  CTUI_TEST_ASSERT(!cat[0], "bytes: none");
  char mt[64];
  if (ctui_wm_mime_type_of_name("x.flac", mt, sizeof mt) == 0) {
    snprintf(q.filter, sizeof q.filter, "type:audio OR type:archive");
    ctui_wm_files_view(&q);
    CTUI_TEST_ASSERT(!strcmp(names(&q), "song.FLAC|x.tar.gz"),
                     "type: by the installed globs2 (%s)", names(&q));
    snprintf(q.filter, sizeof q.filter, "mime:text/*");
    ctui_wm_files_view(&q);
    CTUI_TEST_ASSERT(!strcmp(names(&q), "main.c"), "mime: a glob (%s)",
                     names(&q));
  }
  ctui_wm_files_free(&q);
  char rm[600];
  snprintf(rm, sizeof rm, "rm -rf '%s'", g_root);
  CTUI_TEST_ASSERT(system(rm) == 0, "cleaned up");
  return ctui_test_summary();
}
