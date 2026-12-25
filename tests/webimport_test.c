/* ctui-web's import from Firefox / Zen: the moz plugin's places reader
 * (plugins/moz/places.c) on a places.sqlite made here -- its roots in the
 * browser's order, folders nested, separators, queries and empty roots
 * left out, what's still only in the -wal read, the history since a time
 * newest first (hidden ones out), the profile untouched -- and the merge
 * (apps/web/import.c): a "From NAME" folder refreshed in place, visited
 * links added once, the recent pages merged by time. */
#define _GNU_SOURCE

#include "placesdb.h"
#include "web/bookmarks.h"
#include "web/import.h"
#include "web/recent.h"

#include "ctui.h"
#include "ctui_test.h"

#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define NOW 1800000000LL

static char g_dir[] = "/tmp/ctui-import-test-XXXXXX";

static int run(sqlite3 *db, const char *sql) {
  char *end = NULL;
  int rc = sqlite3_exec(db, sql, NULL, NULL, &end);

  if (rc != SQLITE_OK) {
    fprintf(stderr, "sql: %s\n", end ? end : "?");
  }

  sqlite3_free(end);
  return rc;
}

/* a profile's places.sqlite in WAL mode, its last rows only in the log
 * (db kept open: closing would move them into the file) */
static sqlite3 *profile(void) {
  char path[128];
  snprintf(path, sizeof path, "%s/places.sqlite", g_dir);
  sqlite3 *db = NULL;

  if (sqlite3_open(path, &db) != SQLITE_OK) {
    return NULL;
  }

  char sql[4096];
  snprintf(
      sql, sizeof sql,
      "PRAGMA journal_mode=WAL; PRAGMA wal_autocheckpoint=0;"
      "CREATE TABLE moz_places(id INTEGER PRIMARY KEY, url TEXT, title TEXT,"
      " last_visit_date INTEGER, hidden INTEGER DEFAULT 0);"
      "CREATE TABLE moz_bookmarks(id INTEGER PRIMARY KEY, type INTEGER,"
      " fk INTEGER, parent INTEGER, position INTEGER, title TEXT, guid TEXT);"
      "INSERT INTO moz_places VALUES"
      " (1, 'https://lwn.net/', 'LWN.net', %lld, 0),"
      " (2, 'https://kitty.test/', NULL, %lld, 0),"
      " (3, 'place:sort=8', 'Most visited', %lld, 0),"
      " (4, 'https://old.test/', 'Old', %lld, 0),"
      " (5, 'https://frame.test/', 'a frame', %lld, 1);"
      "INSERT INTO moz_bookmarks VALUES"
      " (1, 2, NULL, 0, 0, '', 'root________'),"
      " (2, 2, NULL, 1, 0, 'menu', 'menu________'),"
      " (3, 2, NULL, 1, 1, 'toolbar', 'toolbar_____'),"
      " (5, 2, NULL, 1, 3, 'unfiled', 'unfiled_____'),"
      " (6, 2, NULL, 1, 4, 'mobile', 'mobile______'),"
      " (11, 2, NULL, 3, 1, 'Terminals', 'b'),"
      " (10, 1, 1, 3, 0, 'LWN', 'a'),"
      " (12, 1, 2, 11, 0, '', 'c'),"
      " (13, 3, NULL, 3, 2, '', 'd'),"
      " (14, 1, 3, 3, 3, 'Most visited', 'e'),"
      " (20, 1, 4, 2, 0, 'Old one', 'f');",
      (NOW - 3600) * 1000000, (NOW - 86400) * 1000000, NOW * 1000000,
      (NOW - 200 * 86400LL) * 1000000, NOW * 1000000);

  if (run(db, sql) != SQLITE_OK) {
    sqlite3_close(db);
    return NULL;
  }

  snprintf(sql, sizeof sql,
           "INSERT INTO moz_places VALUES (6, 'https://news.test/', 'News', "
           "%lld, 0); INSERT INTO moz_bookmarks VALUES "
           "(21, 1, 6, 5, 0, 'News in the log', 'g');",
           (NOW - 60) * 1000000);
  run(db, sql);
  return db;
}

static void test_reader(void) {
  sqlite3 *db = profile();
  CTUI_TEST_ASSERT(db != NULL, "a profile made");

  if (!db) {
    return;
  }

  char err[256] = "";
  CTUI_WM_PLACES_MARK *mark = NULL;
  int count = 0;
  int rc = ctui_wm_moz_places_bookmarks(g_dir, &mark, &count, err, sizeof err);

  CTUI_TEST_ASSERT(rc == 0 && count == 8, "the bookmarks read (%d, %s)", count,
                   err);
  if (rc == 0 && count == 8) {
    CTUI_TEST_ASSERT(
        !mark[0].url && !strcmp(mark[0].title, "Bookmarks Toolbar") &&
            mark[0].depth == 0 && !strcmp(mark[1].url, "https://lwn.net/") &&
            mark[1].depth == 1 && !mark[2].url &&
            !strcmp(mark[2].title, "Terminals") &&
            !strcmp(mark[3].url, "https://kitty.test/") &&
            !strcmp(mark[3].title, "https://kitty.test/") && mark[3].depth == 2,
        "the toolbar first: its link, a folder in it, a link without a "
        "title named by its URL");
    CTUI_TEST_ASSERT(!strcmp(mark[4].title, "Bookmarks Menu") &&
                         !strcmp(mark[5].title, "Old one") &&
                         !strcmp(mark[6].title, "Other Bookmarks") &&
                         !strcmp(mark[7].title, "News in the log"),
                     "then the menu, the other ones (one only in the -wal); "
                     "no separator, no query, no empty mobile folder");
  }

  ctui_wm_moz_places_marks_free(mark, count);
  CTUI_WM_PLACES_VISIT *visit = NULL;

  rc = ctui_wm_moz_places_history(g_dir, NOW - 90 * 86400LL, 100, &visit,
                                  &count, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && count == 3 &&
                       !strcmp(visit[0].url, "https://news.test/") &&
                       visit[0].when == NOW - 60 &&
                       !strcmp(visit[1].url, "https://lwn.net/") &&
                       !strcmp(visit[2].title, ""),
                   "the history since: newest first, no query, no hidden, "
                   "none older (%d, %s)",
                   count, err);
  ctui_wm_moz_places_visits_free(visit, count);
  rc = ctui_wm_moz_places_history(g_dir, 0, 1, &visit, &count, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && count == 1, "at most max");
  ctui_wm_moz_places_visits_free(visit, count);
  sqlite3_close(db);
  rc = ctui_wm_moz_places_bookmarks("/nonexistent", &mark, &count, err,
                                    sizeof err);
  CTUI_TEST_ASSERT(rc == -1 && strstr(err, "not there"),
                   "no profile there: said (%s)", err);
}

static void test_merge(void) {
  char path[160];
  snprintf(path, sizeof path, "%s/bookmarks.html", g_dir);
  CTUI_WM_BOOKMARKS bookmarks = {0};

  ctui_wm_bookmarks_load(&bookmarks, path);
  ctui_wm_bookmarks_add(&bookmarks, "https://mine.test/", "Mine");
  CTUI_WM_PLACES_MARK one[] = {{NULL, "Bookmarks Toolbar", 0},
                               {"https://a.test/", "A", 1},
                               {"https://b.test/", "B", 0}};
  int links = ctui_wm_web_import_marks(&bookmarks, "Zen", one, 3);

  ctui_wm_bookmarks_add(&bookmarks, "https://later.test/", "Later");
  CTUI_TEST_ASSERT(links == 2 && bookmarks.n == 6 &&
                       !strcmp(bookmarks.b[1].title, "From Zen") &&
                       bookmarks.b[2].depth == 1 && bookmarks.b[3].depth == 2 &&
                       bookmarks.b[4].depth == 1 &&
                       !strcmp(bookmarks.b[5].title, "Later"),
                   "into a folder of its own, one deeper (%d links, %d)", links,
                   bookmarks.n);
  CTUI_WM_PLACES_MARK two[] = {{"https://c.test/", "C", 0}};
  links = ctui_wm_web_import_marks(&bookmarks, "Zen", two, 1);
  CTUI_WM_BOOKMARKS back = {0};

  ctui_wm_bookmarks_load(&back, path);
  CTUI_TEST_ASSERT(
      links == 1 && back.n == 4 && !strcmp(back.b[0].title, "Mine") &&
          !strcmp(back.b[1].title, "From Zen") &&
          !strcmp(back.b[2].url, "https://c.test/") && back.b[2].depth == 1 &&
          !strcmp(back.b[3].title, "Later"),
      "again: the folder refreshed where it was, the rest kept, "
      "written (%d)",
      back.n);
  ctui_wm_bookmarks_free(&back);
  ctui_wm_bookmarks_free(&bookmarks);

  char vpath[160];
  char rpath[160];

  snprintf(vpath, sizeof vpath, "%s/visited", g_dir);
  snprintf(rpath, sizeof rpath, "%s/recent", g_dir);
  CTUI_WM_VISITED visited = {0};

  ctui_wm_visited_open(&visited, vpath);
  ctui_wm_visited_add(&visited, "https://lwn.net/", NOW - 10);
  CTUI_WM_WEB_RECENT recent;
  ctui_wm_web_recent_open(&recent, rpath);
  ctui_wm_web_recent_add(&recent, "https://mine.test/", "Mine", NOW - 30);
  CTUI_WM_PLACES_VISIT visits[] = {{"https://news.test/", "News", NOW - 20},
                                   {"https://lwn.net/", "LWN", NOW - 3600},
                                   {"https://old.test/", "", NOW - 7200}};
  int fresh = ctui_wm_web_import_visits(&visited, &recent, visits, 3);
  CTUI_TEST_ASSERT(fresh == 2 &&
                       ctui_wm_visited_has(&visited, "https://news.test/") &&
                       ctui_wm_visited_has(&visited, "https://old.test/"),
                   "visited: the two it hadn't (%d)", fresh);
  CTUI_WM_WEB_RECENT again;
  ctui_wm_web_recent_open(&again, rpath);
  CTUI_TEST_ASSERT(again.n == 4 &&
                       !strcmp(again.p[0].url, "https://news.test/") &&
                       !strcmp(again.p[1].url, "https://mine.test/") &&
                       !strcmp(again.p[2].url, "https://lwn.net/") &&
                       !strcmp(again.p[3].title, "https://old.test/"),
                   "recent: merged by time, written (%d)", again.n);
  ctui_wm_web_recent_free(&again);
  ctui_wm_web_recent_free(&recent);
  ctui_wm_visited_free(&visited);
}

int main(void) {
  ctui_log_init(E_ALL);
  if (!mkdtemp(g_dir)) {
    CTUI_TEST_ASSERT(0, "a scratch folder");
    return ctui_test_summary();
  }

  test_reader();
  test_merge();
  char cmd[128];

  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);
  CTUI_TEST_ASSERT(system(cmd) == 0, "scratch folder removed");
  return ctui_test_summary();
}
