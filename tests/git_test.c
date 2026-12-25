/* ctui-git (apps/git/): the graph's lanes on crafted histories (merges, a
 * crossing, a tee), the log's records, ref names, a status summary, a
 * commit's view (files, counts, the changed words of a -/+ pair), the
 * repo scan, ages, the config's "git", and against a scratch repo made
 * here: git run and waited for, and a job on ctui's loop; GitHub: gh's
 * argv, a search's pages, its errors, a card, and a stand-in gh run as a
 * job. */
#define _GNU_SOURCE

#include "git/gh.h"
#include "git/ghclone.h"
#include "git/ghtree.h"
#include "git/gitrun.h"
#include "git/graph.h"
#include "git/parse.h"

#include "base/config.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <unistd.h>

/* --- the graph --- */

/* a row as ASCII: glyphs and fills, trailing blanks cut */
static void row_ascii(const CTUI_WM_GIT_GCELL *cell, int count, char *out) {
  static const char GLYPHS[] = " |*JL7F{}+-";
  int slot = 0;

  for (int i = 0; i < count; i++) {
    out[slot++] = GLYPHS[cell[i].glyph];
    out[slot++] = cell[i].fill ? '-' : ' ';
  }

  while (slot > 0 && out[slot - 1] == ' ') {
    slot--;
  }

  out[slot] = '\0';
}

typedef struct {
  const char *hash, *p1, *p2;
  const char *want;
} GROW;

static void graph_check(const char *name, const GROW *rows, int total) {
  CTUI_WM_GIT_GRAPH graph = {0};
  for (int i = 0; i < total; i++) {
    const char *parents[2] = {rows[i].p1, rows[i].p2};
    int parent_count = rows[i].p2 ? 2 : rows[i].p1 ? 1 : 0;
    CTUI_WM_GIT_GCELL *cell;
    int cell_count;
    int col;
    char got[128];
    int ok = ctui_wm_git_graph_add(&graph, rows[i].hash, parents, parent_count,
                                   &cell, &cell_count, &col);

    row_ascii(cell, cell_count, got);
    CTUI_TEST_ASSERT(ok == 0 && !strcmp(got, rows[i].want),
                     "graph %s: %s is \"%s\" (got \"%s\")", name, rows[i].hash,
                     rows[i].want, got);
    free(cell);
  }

  CTUI_TEST_ASSERT(graph.count == 0, "graph %s: every lane ended", name);
  ctui_wm_git_graph_free(&graph);
}

static void test_graph(void) {
  const GROW linear[] = {
      {"c", "b", NULL, "*"}, {"b", "a", NULL, "*"}, {"a", NULL, NULL, "*"}};
  graph_check("linear", linear, 3);
  /* git log --graph --date-order --all of: main a1-a2-a3-(merge feat
   * f1-f2)-(merge fix x1-x2)-a4, side off merge feat */
  const GROW branchy[] = {
      {"s1", "mfeat", NULL, "*"},       {"a4", "mfix", NULL, "| *"},
      {"mfix", "mfeat", "x2", "| *-7"}, {"x2", "x1", NULL, "| | *"},
      {"mfeat", "a3", "f2", "*-J-+-7"}, {"a3", "a2", NULL, "*   | |"},
      {"x1", "a1", NULL, "|   * |"},    {"f2", "f1", NULL, "|   | *"},
      {"f1", "a1", NULL, "|   | *"},    {"a2", "a1", NULL, "*   | |"},
      {"a1", "root", NULL, "*---J-J"},  {"root", NULL, NULL, "*"},
  };
  graph_check("branchy", branchy, 12);
  /* a merge whose second parent a lane waits for already: a tee */
  const GROW tee[] = {
      {"t1", "q", NULL, "*"},
      {"m", "p", "q", "}-*"},
      {"p", "q", NULL, "| *"},
      {"q", NULL, NULL, "*-J"},
  };
  graph_check("tee", tee, 4);
  /* the colours: the commit keeps its lane's, a new lane its own */
  CTUI_WM_GIT_GRAPH graph = {0};
  const char *parents[2] = {"p", "q"};
  CTUI_WM_GIT_GCELL *cell;
  int count;
  int col;
  ctui_wm_git_graph_add(&graph, "m", parents, 2, &cell, &count, &col);
  CTUI_TEST_ASSERT(count == 2 && col == 0 && cell[0].color && cell[1].color &&
                       cell[0].color != cell[1].color &&
                       cell[0].fill_color == cell[1].color,
                   "graph: a merge's new lane has its own colour, and so "
                   "has the line to it");
  free(cell);
  ctui_wm_git_graph_free(&graph);
}

/* --- parsers --- */

static void test_log_parse(void) {
  const char buf[] = "aaa\x1f"
                     "p1 p2\x1f"
                     "Ann\x1f"
                     "1700000000\x1f"
                     "HEAD -> refs/heads/main\x1f"
                     "subject one\x1e\n"
                     "bbb\x1f\x1f"
                     "Bob\x1f"
                     "5\x1f\x1f"
                     "root\x1e\n"
                     "ccc\x1f"
                     "half";
  CTUI_WM_GIT_COMMIT commit;
  size_t at = 0;
  size_t used = ctui_wm_git_log_parse(buf, sizeof buf - 1, &commit);

  CTUI_TEST_ASSERT(
      used > 0 && commit.rec && !strcmp(commit.hash, "aaa") &&
          commit.parent_count == 2 && !strcmp(commit.parents[1], "p2") &&
          !strcmp(commit.author, "Ann") && commit.time == 1700000000 &&
          !strcmp(commit.subject, "subject one"),
      "log: a record's fields, two parents");
  ctui_wm_git_commit_free(&commit);
  at += used;
  used = ctui_wm_git_log_parse(buf + at, sizeof buf - 1 - at, &commit);
  CTUI_TEST_ASSERT(used > 0 && commit.rec && commit.parent_count == 0 &&
                       !strcmp(commit.hash, "bbb") && !commit.refs[0],
                   "log: a root commit, git's newline before it skipped");
  ctui_wm_git_commit_free(&commit);
  at += used;
  CTUI_TEST_ASSERT(
      ctui_wm_git_log_parse(buf + at, sizeof buf - 1 - at, &commit) == 0 &&
          !commit.rec,
      "log: half a record waits for the rest");
  const char bad[] = "only\x1ftwo\x1e";

  CTUI_TEST_ASSERT(ctui_wm_git_log_parse(bad, sizeof bad - 1, &commit) ==
                           sizeof bad - 1 &&
                       !commit.rec,
                   "log: a record short of fields is used up, skipped");
}

static void test_refs(void) {
  const char *text = "HEAD -> refs/heads/main, tag: refs/tags/v1, "
                     "refs/remotes/origin/main, refs/remotes/origin/HEAD, "
                     "refs/stash, refs/heads/feat/x";
  char name[64];
  int kind1 = ctui_wm_git_ref_next(&text, name, sizeof name);
  CTUI_TEST_ASSERT(kind1 == CTUI_WM_GIT_REF_CURRENT && !strcmp(name, "main"),
                   "refs: HEAD's branch (%s)", name);
  int kind2 = ctui_wm_git_ref_next(&text, name, sizeof name);
  CTUI_TEST_ASSERT(kind2 == CTUI_WM_GIT_REF_TAG && !strcmp(name, "v1"),
                   "refs: a tag (%s)", name);
  int kind3 = ctui_wm_git_ref_next(&text, name, sizeof name);
  CTUI_TEST_ASSERT(kind3 == CTUI_WM_GIT_REF_REMOTE &&
                       !strcmp(name, "origin/main"),
                   "refs: a remote branch (%s)", name);
  int kind4 = ctui_wm_git_ref_next(&text, name, sizeof name);
  CTUI_TEST_ASSERT(kind4 == CTUI_WM_GIT_REF_OTHER && !strcmp(name, "stash"),
                   "refs: origin/HEAD skipped, the stash (%s)", name);
  int kind5 = ctui_wm_git_ref_next(&text, name, sizeof name);

  CTUI_TEST_ASSERT(kind5 == CTUI_WM_GIT_REF_BRANCH && !strcmp(name, "feat/x"),
                   "refs: a branch with a slash (%s)", name);
  CTUI_TEST_ASSERT(!ctui_wm_git_ref_next(&text, name, sizeof name),
                   "refs: the end");
  text = "HEAD, refs/heads/x";
  CTUI_TEST_ASSERT(ctui_wm_git_ref_next(&text, name, sizeof name) ==
                           CTUI_WM_GIT_REF_HEAD &&
                       ctui_wm_git_ref_next(&text, name, sizeof name) ==
                           CTUI_WM_GIT_REF_BRANCH,
                   "refs: a detached HEAD");
}

static void test_status(void) {
  const char buf[] = "# branch.oid 0123\0# branch.head main\0"
                     "# branch.upstream origin/main\0# branch.ab +2 -1\0"
                     "1 M. N... 100644 100644 100644 a b staged.c\0"
                     "1 .M N... 100644 100644 100644 a b changed.c\0"
                     "2 R. N... 100644 100644 100644 a b R100 new.c\0old.c\0"
                     "u UU N... 100644 100644 100644 100644 a b c both.c\0"
                     "? new.txt\0! ignored.o\0";
  CTUI_WM_GIT_SUMMARY summary;
  ctui_wm_git_status_sum(buf, sizeof buf - 1, &summary);
  CTUI_TEST_ASSERT(!strcmp(summary.branch, "main") && summary.upstream &&
                       summary.ahead == 2 && summary.behind == 1,
                   "status: branch, upstream, ahead/behind");
  CTUI_TEST_ASSERT(summary.staged == 2 && summary.unstaged == 1 &&
                       summary.conflicts == 1 && summary.untracked == 1,
                   "status: staged %d unstaged %d conflicts %d untracked %d "
                   "(a rename's old path isn't an entry)",
                   summary.staged, summary.unstaged, summary.conflicts,
                   summary.untracked);
  const char none[] = "# branch.oid (initial)\0# branch.head main\0";

  ctui_wm_git_status_sum(none, sizeof none - 1, &summary);
  CTUI_TEST_ASSERT(!summary.upstream && !summary.staged && !summary.untracked,
                   "status: a new repo, no upstream");

  CTUI_WM_GIT_ENTRY *entry;
  int count = ctui_wm_git_status_parse(buf, sizeof buf - 1, &summary, &entry);

  CTUI_TEST_ASSERT(count == 5 && summary.staged == 2 && summary.conflicts == 1,
                   "status entries: 5 paths (the ignored one left out: %d), "
                   "the summary too",
                   count);
  if (count == 5) {
    CTUI_TEST_ASSERT(entry[0].kind == CTUI_WM_GIT_ST_CHANGED &&
                         entry[0].x == 'M' && entry[0].y == '.' &&
                         !strcmp(entry[0].path, "staged.c") && !entry[0].orig,
                     "status entries: a staged change");
    CTUI_TEST_ASSERT(entry[2].kind == CTUI_WM_GIT_ST_RENAMED &&
                         entry[2].x == 'R' && !strcmp(entry[2].path, "new.c") &&
                         entry[2].orig && !strcmp(entry[2].orig, "old.c"),
                     "status entries: a rename, both paths");
    CTUI_TEST_ASSERT(entry[3].kind == CTUI_WM_GIT_ST_CONFLICT &&
                         !strcmp(entry[3].path, "both.c") &&
                         entry[4].kind == CTUI_WM_GIT_ST_UNTRACKED &&
                         entry[4].x == '?' && !strcmp(entry[4].path, "new.txt"),
                     "status entries: a conflict, an untracked file");
  }

  ctui_wm_git_entries_free(entry, count);
  const char spaced[] =
      "1 .M N... 100644 100644 100644 a b a dir/with space.c\0"
      "? odd name \n.txt\0";

  count = ctui_wm_git_status_parse(spaced, sizeof spaced - 1, &summary, &entry);
  CTUI_TEST_ASSERT(count == 2 && !strcmp(entry[0].path, "a dir/with space.c") &&
                       !strcmp(entry[1].path, "odd name \n.txt"),
                   "status entries: spaces and a newline in a path");
  ctui_wm_git_entries_free(entry, count);
}

static void test_refs_parse(void) {
  const char refs[] = "refs/heads/main\x1f"
                      "aaa\x1f*\x1forigin/main\x1f"
                      "ahead 2, behind 1\x1f"
                      "100\x1f\x1fsubject one\x1e\n"
                      "refs/remotes/origin/HEAD\x1f"
                      "aaa\x1f \x1f\x1f\x1f"
                      "100\x1f"
                      "refs/remotes/origin/main\x1f"
                      "sym\x1e\n"
                      "refs/remotes/origin/main\x1f"
                      "bbb\x1f \x1f\x1f\x1f"
                      "90\x1f\x1fsub\x1e\n"
                      "refs/tags/v1.0\x1f"
                      "ccc\x1f \x1f\x1f\x1f"
                      "80\x1f\x1ftag msg\x1e\n";
  const char stash[] = "stash@{0}\x1f"
                       "ddd\x1f"
                       "70\x1fWIP on main: x\x1e\n";
  CTUI_WM_GIT_REF *ref = NULL;
  int count = 0;

  ctui_wm_git_refs_parse(refs, sizeof refs - 1, 0, &ref, &count);
  ctui_wm_git_refs_parse(stash, sizeof stash - 1, 1, &ref, &count);
  CTUI_TEST_ASSERT(count == 4,
                   "refs: 4 refs, the symbolic origin/HEAD left out "
                   "(%d)",
                   count);

  if (count == 4) {
    CTUI_TEST_ASSERT(ref[0].kind == CTUI_WM_GIT_R_LOCAL && ref[0].head &&
                         !strcmp(ref[0].name, "main") &&
                         !strcmp(ref[0].upstream, "origin/main") &&
                         !strcmp(ref[0].track, "ahead 2, behind 1") &&
                         ref[0].time == 100 &&
                         !strcmp(ref[0].subject, "subject one"),
                     "refs: the current branch, its upstream and track");
    CTUI_TEST_ASSERT(ref[1].kind == CTUI_WM_GIT_R_REMOTE && !ref[1].head &&
                         !strcmp(ref[1].name, "origin/main") &&
                         !strcmp(ref[1].full, "refs/remotes/origin/main"),
                     "refs: a remote branch, short and full");
    CTUI_TEST_ASSERT(ref[2].kind == CTUI_WM_GIT_R_TAG &&
                         !strcmp(ref[2].name, "v1.0"),
                     "refs: a tag");
    CTUI_TEST_ASSERT(ref[3].kind == CTUI_WM_GIT_R_STASH &&
                         !strcmp(ref[3].name, "stash@{0}") &&
                         !strcmp(ref[3].hash, "ddd") && ref[3].time == 70 &&
                         !strcmp(ref[3].subject, "WIP on main: x"),
                     "refs: a stash from git stash list");
  }

  ctui_wm_git_refs_free(ref, count);
}

static void test_hunks(void) {
  const char patch[] = "diff --git a/f b/f\n"
                       "index 1..2 100644\n"
                       "--- a/f\n"
                       "+++ b/f\n"
                       "@@ -1,3 +1,3 @@\n"
                       " 1\n"
                       "-2\n"
                       "+two\n"
                       "@@ -9,2 +9,2 @@\n"
                       " 9\n"
                       "-10\n"
                       "+ten\n"
                       "\\ No newline at end of file\n"
                       "diff --git a/g b/g\n"
                       "Binary files a/g and b/g differ\n";
  CTUI_WM_GIT_VIEW view = {0};

  ctui_wm_git_view_patch(&view, patch, sizeof patch - 1);
  CTUI_TEST_ASSERT(view.file_count == 2 && view.line_count == 15 &&
                       view.files[1].status == 'B' && view.files[0].adds == 2,
                   "hunks: a bare patch into a view (%d files, %d lines)",
                   view.file_count, view.line_count);
  int hunk_from;
  int hunk_to;
  CTUI_TEST_ASSERT(ctui_wm_git_hunk_at(&view, 6, &hunk_from, &hunk_to) == 0 &&
                       hunk_from == 4 && hunk_to == 8,
                   "hunks: line 6 is in the first hunk, 4..8");
  CTUI_TEST_ASSERT(ctui_wm_git_hunk_at(&view, 12, &hunk_from, &hunk_to) == 0 &&
                       hunk_from == 8 && hunk_to == 13,
                   "hunks: the \"no newline\" note belongs to its hunk");
  CTUI_TEST_ASSERT(ctui_wm_git_hunk_at(&view, 2, &hunk_from, &hunk_to) == -1 &&
                       ctui_wm_git_hunk_at(&view, 14, &hunk_from, &hunk_to) ==
                           -1,
                   "hunks: a file's header and a binary note are in none");
  CTUI_BUF out = {0};

  CTUI_TEST_ASSERT(ctui_wm_git_hunk_patch(&view, 10, &out) == 0 && out.s &&
                       !strcmp(out.s, "diff --git a/f b/f\nindex 1..2 100644\n"
                                      "--- a/f\n+++ b/f\n@@ -9,2 +9,2 @@\n"
                                      " 9\n-10\n+ten\n"
                                      "\\ No newline at end of file\n"),
                   "hunks: the second hunk's patch, its file's header first");
  free(out.s);
  ctui_wm_git_view_free(&view);
}

static int line_is(const CTUI_WM_GIT_VIEW *view, int i, const char *text) {
  const CTUI_WM_GIT_LINE *line = &view->lines[i];
  return line->len == (int)strlen(text) &&
         !strncmp(view->text.s + line->start, text, line->len);
}

static void test_view(void) {
  const char buf[] = "abc123\x1f"
                     "p1\x1f"
                     "Ann\x1f"
                     "a@x\x1f"
                     "100\x1f"
                     "Ann\x1f"
                     "a@x\x1f"
                     "100\x1f"
                     "HEAD -> refs/heads/main\x1f"
                     "Subject\n\nBody line\n\n\x1e\n"
                     "diff --git a/src/x.c b/src/x.c\n"
                     "index 1..2 100644\n"
                     "--- a/src/x.c\n"
                     "+++ b/src/x.c\n"
                     "@@ -1,3 +1,3 @@\n"
                     " ctx\n"
                     "-int x = 1;\n"
                     "+int x = 2;\n"
                     "-gone\n"
                     "\\ No newline at end of file\n"
                     "diff --git a/img.png b/img.png\n"
                     "new file mode 100644\n"
                     "Binary files /dev/null and b/img.png differ\n";
  CTUI_WM_GIT_VIEW view = {0};

  CTUI_TEST_ASSERT(ctui_wm_git_view_build(&view, buf, sizeof buf - 1) == 0,
                   "view: built");
  CTUI_TEST_ASSERT(!strcmp(view.hash, "abc123") &&
                       line_is(&view, 0, "commit abc123"),
                   "view: the commit line first");
  CTUI_TEST_ASSERT(view.file_count == 2 &&
                       !strcmp(view.files[0].path, "src/x.c") &&
                       view.files[0].status == 'M' && view.files[0].adds == 1 &&
                       view.files[0].dels == 2,
                   "view: a modified file, +1 -2 (%s %c +%d -%d)",
                   view.file_count ? view.files[0].path : "",
                   view.file_count ? view.files[0].status : '?',
                   view.file_count ? view.files[0].adds : 0,
                   view.file_count ? view.files[0].dels : 0);
  CTUI_TEST_ASSERT(view.file_count == 2 &&
                       !strcmp(view.files[1].path, "img.png") &&
                       view.files[1].status == 'A',
                   "view: a new binary file (%s %c)",
                   view.file_count > 1 ? view.files[1].path : "",
                   view.file_count > 1 ? view.files[1].status : '?');
  int first_line = view.file_count ? view.files[0].line : 0;
  CTUI_TEST_ASSERT(
      line_is(&view, first_line, "diff --git a/src/x.c b/src/x.c") &&
          view.lines[first_line].kind == CTUI_WM_GIT_L_FILE,
      "view: a file's line is its diff --git");
  int stats = 0;
  int committer = 0;
  int subject = -1;

  for (int i = 0; i < view.line_count; i++) {
    stats += view.lines[i].kind == CTUI_WM_GIT_L_STAT;
    committer += !strncmp(view.text.s + view.lines[i].start, "Commit:", 7);

    if (line_is(&view, i, "    Subject")) {
      subject = i;
    }
  }

  CTUI_TEST_ASSERT(stats == 2 && !committer,
                   "view: two files listed; the committer only when not "
                   "the author");
  CTUI_TEST_ASSERT(subject > 0 &&
                       view.lines[subject].kind == CTUI_WM_GIT_L_TITLE,
                   "view: the message indented, its subject a title");
  const CTUI_WM_GIT_LINE *del = &view.lines[first_line + 6];
  const CTUI_WM_GIT_LINE *add = &view.lines[first_line + 7];

  CTUI_TEST_ASSERT(del->kind == CTUI_WM_GIT_L_DEL &&
                       add->kind == CTUI_WM_GIT_L_ADD &&
                       view.lines[first_line + 5].kind == CTUI_WM_GIT_L_CTX &&
                       view.lines[first_line + 4].kind == CTUI_WM_GIT_L_HUNK &&
                       view.lines[first_line + 3].kind == CTUI_WM_GIT_L_FILE,
                   "view: the patch's kinds (+++ is a file line, not an add)");
  CTUI_TEST_ASSERT(del->hl_from == 9 && del->hl_to == 10 && add->hl_from == 9 &&
                       add->hl_to == 10,
                   "view: -int x = 1; / +int x = 2; mark the digit only "
                   "(%d-%d, %d-%d)",
                   del->hl_from, del->hl_to, add->hl_from, add->hl_to);
  CTUI_TEST_ASSERT(view.lines[first_line + 8].kind == CTUI_WM_GIT_L_DEL &&
                       view.lines[first_line + 8].hl_from == -1 &&
                       view.lines[first_line + 9].kind == CTUI_WM_GIT_L_NOTE,
                   "view: an unpaired - line unmarked; the no-newline note");
  ctui_wm_git_view_free(&view);

  /* the changed middle never splits a glyph */
  const char utf[] = "h\x1f\x1f"
                     "A\x1fm\x1f"
                     "1\x1f"
                     "A\x1fm\x1f"
                     "1\x1f\x1fs\x1e\n"
                     "diff --git a/t b/t\n"
                     "@@ -1 +1 @@\n"
                     "-x\xc3\xa4y\n"
                     "+x\xc3\xb6y\n";
  ctui_wm_git_view_build(&view, utf, sizeof utf - 1);
  int del_line = view.files ? view.files[0].line + 2 : 0;

  CTUI_TEST_ASSERT(
      view.line_count > del_line + 1 && view.lines[del_line].hl_from == 2 &&
          view.lines[del_line].hl_to == 4 &&
          view.lines[del_line + 1].hl_to == 4,
      "view: ä -> ö marks both bytes (%d-%d)",
      view.line_count > del_line ? view.lines[del_line].hl_from : -9,
      view.line_count > del_line ? view.lines[del_line].hl_to : -9);
  ctui_wm_git_view_free(&view);
  CTUI_TEST_ASSERT(ctui_wm_git_view_build(&view, "no header", 9) == -1,
                   "view: no header, no view");
  ctui_wm_git_view_free(&view);
}

static void test_age(void) {
  char text[16];
  ctui_wm_git_age(1000, 1030, text, sizeof text);
  CTUI_TEST_ASSERT(!strcmp(text, "now"), "age: now");
  ctui_wm_git_age(0, 3 * 3600, text, sizeof text);
  CTUI_TEST_ASSERT(!strcmp(text, "3 h"), "age: hours (%s)", text);
  ctui_wm_git_age(0, 20 * 86400, text, sizeof text);
  CTUI_TEST_ASSERT(!strcmp(text, "2 w"), "age: weeks (%s)", text);
  ctui_wm_git_age(0, 800LL * 86400, text, sizeof text);
  CTUI_TEST_ASSERT(!strcmp(text, "2 y"), "age: years (%s)", text);
}

static void test_config(void) {
  char err[256] = "";
  CTUI_WM_CONFIG *config = ctui_wm_config_parse(
      "{ \"screens\": {}, \"git\": { \"scan\": [\"~/src\"], \"depth\": 3, "
      "\"repos\": [\"/x\"] } }",
      "t", err, sizeof err);

  CTUI_TEST_ASSERT(
      config && ctui_json_llong(ctui_json_get(config->git, "depth"), 0) == 3,
      "config: \"git\" read (%s)", err);
  ctui_wm_config_free(config);
  const char *bad[] = {
      "{ \"screens\": {}, \"git\": [] }",
      "{ \"screens\": {}, \"git\": { \"scan\": \"~/src\" } }",
      "{ \"screens\": {}, \"git\": { \"scan\": [1] } }",
      "{ \"screens\": {}, \"git\": { \"depth\": 0 } }",
  };

  for (int i = 0; i < 4; i++) {
    config = ctui_wm_config_parse(bad[i], "t", err, sizeof err);
    CTUI_TEST_ASSERT(!config && strstr(err, "\"git\" must be"),
                     "config: a bad \"git\" refused: %s", err);
  }
}

/* --- against real git --- */

static char g_dir[256];

static int sh(const char *fmt, const char *arg) {
  char cmd[1024];
  snprintf(cmd, sizeof cmd, fmt, arg);
  return system(cmd);
}

static void test_scan(void) {
  char scan_dir[512];
  snprintf(scan_dir, sizeof scan_dir, "%s/scan", g_dir);
  char cmd[4096];

  snprintf(cmd, sizeof cmd,
           "mkdir -p %s/a/.git %s/b/c %s/.hid/r/.git %s/a/sub/.git && "
           "touch %s/b/c/.git",
           scan_dir, scan_dir, scan_dir, scan_dir, scan_dir);
  CTUI_TEST_ASSERT(system(cmd) == 0, "scan: dirs made");
  char **paths = NULL;
  int count = 0;
  int cap = 0;

  ctui_wm_git_scan(scan_dir, 1, &paths, &count, &cap);
  CTUI_TEST_ASSERT(count == 1 && strstr(paths[0], "/scan/a"),
                   "scan: one level finds a (%d)", count);
  ctui_wm_git_scan(scan_dir, 2, &paths, &count, &cap);
  int bare_at = 0;

  for (int i = 1; i < count; i++) {
    bare_at += !!strstr(paths[i], "/scan/b/c");
  }

  CTUI_TEST_ASSERT(count == 3 && bare_at == 1,
                   "scan: two levels find b/c too (a .git file: a worktree "
                   "or submodule); hidden dirs and a repo's insides are "
                   "skipped (%d)",
                   count);
  for (int i = 0; i < count; i++) {
    free(paths[i]);
  }

  free(paths);
}

static void test_submodules(void) {
  char subs_dir[512];
  snprintf(subs_dir, sizeof subs_dir, "%s/subs", g_dir);
  char cmd[4096];

  snprintf(cmd, sizeof cmd,
           "mkdir -p %s/lib/one/.git %s/'two words'/.git %s/deep/x/.git && "
           "printf '[submodule \"one\"]\\n\\tpath = lib/one\\n"
           "[submodule \"two\"]\\n  Path=\"two words\"  \\n"
           "[submodule \"gone\"]\\n\\tpath = not/there\\n"
           "[submodule \"out\"]\\n\\tpath = ../outside\\n"
           "\\tpathx = deep/x\\n' > %s/.gitmodules",
           subs_dir, subs_dir, subs_dir, subs_dir);
  CTUI_TEST_ASSERT(system(cmd) == 0, "submodules: a .gitmodules made");
  char **paths = NULL;
  int count = 0;
  int cap = 0;
  int total = ctui_wm_git_submodules(subs_dir, &paths, &count, &cap);
  char want1[600];
  char want2[600];

  snprintf(want1, sizeof want1, "%s/lib/one", subs_dir);
  snprintf(want2, sizeof want2, "%s/two words", subs_dir);
  CTUI_TEST_ASSERT(total == 2 && count == 2 && !strcmp(paths[0], want1) &&
                       !strcmp(paths[1], want2),
                   "submodules: the checked-out ones in order (any case, a "
                   "quoted path); a missing one, one outside and a key "
                   "that's only like path left out (%d)",
                   total);

  for (int i = 0; i < count; i++) {
    free(paths[i]);
  }

  free(paths);
  snprintf(subs_dir, sizeof subs_dir, "%s/scan", g_dir);
  CTUI_TEST_ASSERT(ctui_wm_git_submodules(subs_dir, &paths, &count, &cap) == 0,
                   "submodules: none without a .gitmodules");
}

static int g_done;

static void job_done(CTUI_WM_GIT_JOB *job) {
  (void)job;
  g_done = 1;
}

/* ctui's loop, its fd watches only, until g_done (or it gives up) */
static void pump(void) {
  for (int i = 0; i < 500 && !g_done; i++) {
    fd_set read_fds;
    fd_set w;

    FD_ZERO(&read_fds);
    FD_ZERO(&w);
    int maxfd = -1;
    ctui_io_fill(&read_fds, &w, &maxfd);
    struct timeval timeout = {0, 10000};

    if (maxfd < 0 || select(maxfd + 1, &read_fds, &w, NULL, &timeout) <= 0) {
      continue;
    }

    CTUI_IO_EVENT_DATA data;
    if (ctui_io_ready(&read_fds, &w, &data)) {
      CTUI_EVENT event = {
          .type = CTUI_IO_EVENT, .ev_source = "io", .event_data = &data};
      ctui_io_dispatch(&event);
    }
  }
}

static void test_repo(void) {
  char repo[512];
  snprintf(repo, sizeof repo, "%s/repo", g_dir);
  int rc = sh("cd %s 2>/dev/null || exit 1; git init -q -b main . && "
              "git -c user.name=T -c user.email=t@t commit -q --allow-empty "
              "-m first && echo x > f && git add f && "
              "git -c user.name=T -c user.email=t@t commit -q -m 'second one' "
              "&& echo y >> f && echo z > new",
              (mkdir(repo, 0755), repo));
  CTUI_TEST_ASSERT(rc == 0, "repo: a scratch repo made");

  CTUI_BUF out = {0};
  const char *log[] = {"log", CTUI_WM_GIT_LOG_FORMAT, "--decorate=full", NULL};
  int st = ctui_wm_git_run(repo, log, &out);
  CTUI_WM_GIT_COMMIT commit1;
  CTUI_WM_GIT_COMMIT commit2;
  size_t used1 = out.s ? ctui_wm_git_log_parse(out.s, out.len, &commit1) : 0;
  size_t used2 =
      used1 ? ctui_wm_git_log_parse(out.s + used1, out.len - used1, &commit2)
            : 0;

  CTUI_TEST_ASSERT(
      st == 0 && used1 && used2 && commit1.rec && commit2.rec &&
          !strcmp(commit1.subject, "second one") && commit1.parent_count == 1 &&
          !strcmp(commit1.parents[0], commit2.hash) &&
          commit2.parent_count == 0 && strstr(commit1.refs, "refs/heads/main"),
      "repo: git log, run and waited for: two commits, "
      "parent linked, the branch named");
  if (used1) {
    ctui_wm_git_commit_free(&commit1);
  }

  if (used2) {
    ctui_wm_git_commit_free(&commit2);
  }

  free(out.s);

  CTUI_WIDGET widget = {0};
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, 10, 40);

  CTUI_WM_GIT_JOB job = {.pid = 0};
  job.on_done = job_done;
  const char *status[] = {"status", "--porcelain=v2", "--branch", "-z", NULL};

  g_done = 0;
  CTUI_TEST_ASSERT(ctui_wm_git_start(&job, repo, status) == 0,
                   "repo: a status job started");
  pump();
  CTUI_WM_GIT_SUMMARY summary;
  ctui_wm_git_status_sum(job.out.s ? job.out.s : "", job.out.len, &summary);
  CTUI_TEST_ASSERT(g_done && job.status == 0 && job.pid == 0 &&
                       !strcmp(summary.branch, "main") &&
                       summary.unstaged == 1 && summary.untracked == 1 &&
                       !summary.upstream,
                   "repo: the job ran on ctui's loop: main, 1 changed, 1 "
                   "untracked (%s %d %d)",
                   summary.branch, summary.unstaged, summary.untracked);
  ctui_wm_git_clear(&job);

  const char *show[] = {
      "show", "--patch", "--decorate=full", CTUI_WM_GIT_SHOW_FORMAT,
      "HEAD", NULL};
  g_done = 0;
  ctui_wm_git_start(&job, repo, show);
  pump();
  CTUI_WM_GIT_VIEW view = {0};
  int built =
      ctui_wm_git_view_build(&view, job.out.s ? job.out.s : "", job.out.len);

  CTUI_TEST_ASSERT(
      built == 0 && view.file_count == 1 && view.files[0].status == 'A' &&
          !strcmp(view.files[0].path, "f") && view.files[0].adds == 1,
      "repo: git show HEAD into a view: f added, +1");
  ctui_wm_git_view_free(&view);
  ctui_wm_git_clear(&job);

  const char *bad[] = {"log", "no-such-ref", NULL};
  g_done = 0;
  ctui_wm_git_start(&job, repo, bad);
  pump();
  CTUI_TEST_ASSERT(g_done && job.status != 0 && strstr(job.err, "no-such-ref"),
                   "repo: a failing git: its status and complaint (%s)",
                   job.err);
  ctui_wm_git_clear(&job);

  /* a cut: out_max stops the reading, the job still ends */
  const char *big[] = {"log", "--format=%H%n%H%n%H%n%H", NULL};
  job.out_max = 64;
  g_done = 0;
  ctui_wm_git_start(&job, repo, big);
  pump();
  CTUI_TEST_ASSERT(g_done && job.cut && job.out.len == 64,
                   "repo: output past out_max is cut (%zu bytes)", job.out.len);
  ctui_wm_git_clear(&job);

  /* a killed job: no on_done, nothing left running */
  const char *slow[] = {"log", NULL};
  job.out_max = 0;
  g_done = 0;
  ctui_wm_git_start(&job, repo, slow);
  ctui_wm_git_kill(&job);
  CTUI_TEST_ASSERT(!g_done && job.pid == 0 && job.fd < 0,
                   "repo: a killed job is reaped, its fds closed");
  ctui_wm_git_clear(&job);

  /* staging one hunk of two, the way the status page does */
  sh("cd %s && seq 1 30 > h && git add h && "
     "git -c user.name=T -c user.email=t@t commit -q -m h && "
     "sed -i 's/^3$/three/; s/^25$/xxv/' h",
     repo);
  const char *diff[] = {"diff",
                        "--no-ext-diff",
                        "--no-textconv",
                        "--src-prefix=a/",
                        "--dst-prefix=b/",
                        "--",
                        "h",
                        NULL};

  out = (CTUI_BUF){0};
  ctui_wm_git_run(repo, diff, &out);
  ctui_wm_git_view_patch(&view, out.s ? out.s : "", out.len);
  free(out.s);
  int second = -1;

  for (int i = view.line_count - 1; i >= 0 && second < 0; i--) {
    second = view.lines[i].kind == CTUI_WM_GIT_L_HUNK ? i + 1 : -1;
  }

  CTUI_BUF hunk_patch = {0};
  int made = ctui_wm_git_hunk_patch(&view, second, &hunk_patch);
  char file_path[600];
  snprintf(file_path, sizeof file_path, "%s/hunk.patch", g_dir);
  FILE *file = fopen(file_path, "w");

  if (file) {
    fwrite(hunk_patch.s, 1, hunk_patch.len, file);
    fclose(file);
  }

  free(hunk_patch.s);
  ctui_wm_git_view_free(&view);
  const char *apply[] = {"apply", "--cached", file_path, NULL};
  out = (CTUI_BUF){0};
  int applied = ctui_wm_git_run(repo, apply, &out);
  free(out.s);
  const char *cached[] = {"diff", "--cached", "-U0", "--", "h", NULL};

  out = (CTUI_BUF){0};
  ctui_wm_git_run(repo, cached, &out);
  CTUI_TEST_ASSERT(made == 0 && applied == 0 && out.s &&
                       strstr(out.s, "+xxv") && !strstr(out.s, "+three"),
                   "repo: one hunk of two staged through git apply --cached");
  free(out.s);

  /* the branches page's reads, against the repo */
  sh("cd %s && git branch feat && git tag v1 && git stash -q", repo);
  const char *fer[] = {"for-each-ref", CTUI_WM_GIT_REFS_FORMAT,
                       "refs/heads",   "refs/remotes",
                       "refs/tags",    NULL};
  const char *stash_args[] = {"stash", "list", CTUI_WM_GIT_STASH_FORMAT, NULL};
  CTUI_WM_GIT_REF *refs = NULL;
  int nrefs = 0;
  int heads = 0;
  int tags = 0;
  int stashes = 0;
  int on_main = 0;

  out = (CTUI_BUF){0};
  ctui_wm_git_run(repo, fer, &out);
  ctui_wm_git_refs_parse(out.s ? out.s : "", out.len, 0, &refs, &nrefs);
  free(out.s);
  out = (CTUI_BUF){0};
  ctui_wm_git_run(repo, stash_args, &out);
  ctui_wm_git_refs_parse(out.s ? out.s : "", out.len, 1, &refs, &nrefs);
  free(out.s);

  for (int i = 0; i < nrefs; i++) {
    heads += refs[i].kind == CTUI_WM_GIT_R_LOCAL;
    tags += refs[i].kind == CTUI_WM_GIT_R_TAG;
    stashes += refs[i].kind == CTUI_WM_GIT_R_STASH;
    on_main |= refs[i].head && !strcmp(refs[i].name, "main");
  }

  CTUI_TEST_ASSERT(heads == 2 && tags == 1 && stashes == 1 && on_main,
                   "repo: for-each-ref + stash list read: 2 branches (HEAD "
                   "on main), 1 tag, 1 stash");
  ctui_wm_git_refs_free(refs, nrefs);

  CTUI_BUF top = {0};
  const char *rev_args[] = {"rev-parse", "--show-toplevel", NULL};
  char sub[600];

  snprintf(sub, sizeof sub, "%s/scan", g_dir);
  CTUI_TEST_ASSERT(ctui_wm_git_run(sub, rev_args, &top) != 0,
                   "repo: rev-parse outside a repo fails");
  free(top.s);
  ctui_app_free(&app);
}

/* --- GitHub (gh.h) --- */

static const char g_page1[] =
    "{\"total_count\": 3, \"incomplete_results\": false, \"items\": ["
    "{\"full_name\": \"jonas/tig\", \"description\": \"Text-mode interface "
    "for git\", \"language\": \"C\", \"stargazers_count\": 13352, "
    "\"forks_count\": 668, \"open_issues_count\": 232, \"size\": 7254, "
    "\"created_at\": \"2009-03-01T20:39:25Z\", \"pushed_at\": "
    "\"2026-09-19T15:33:02Z\", \"homepage\": \"jonas.github.io/tig/\", "
    "\"html_url\": \"https://github.com/jonas/tig\", \"default_branch\": "
    "\"master\", \"topics\": [\"c\", \"git\", \"tui\"], \"license\": "
    "{\"name\": \"GNU General Public License v2.0\", \"spdx_id\": "
    "\"GPL-2.0\"}, \"archived\": false, \"fork\": false},"
    "{\"full_name\": \"a/b\", \"description\": null, \"language\": null, "
    "\"topics\": [], \"license\": {\"name\": \"Other\", \"spdx_id\": "
    "\"NOASSERTION\"}, \"archived\": true, \"pushed_at\": \"garbage\"}]}";
/* the next page repeats a/b (the ranking moved) */
static const char g_page2[] =
    "{\"total_count\": 3, \"items\": [{\"full_name\": \"a/b\"}, "
    "{\"full_name\": \"c/d\", \"description\": \"*bold* [x](y) <b>\\n2\"}]}";

static void test_gh(void) {
  CTUI_WM_GH_ARGS bufs;
  const char *argv[16];
  int rc = ctui_wm_gh_search_args("tig language:c", CTUI_WM_GH_SORT_STARS, 2,
                                  50, &bufs, argv);
  char joined[512] = "";

  for (int i = 0; rc == 0 && argv[i]; i++) {
    size_t len = strlen(joined);
    snprintf(joined + len, sizeof joined - len, "%s%s", i ? " " : "", argv[i]);
  }

  CTUI_TEST_ASSERT(rc == 0 && !strcmp(joined,
                                      "api -X GET search/repositories -f q=tig "
                                      "language:c -f per_page=50 -f page=2 -f "
                                      "sort=stars"),
                   "gh: a search's argv (%s)", joined);
  rc = ctui_wm_gh_search_args("x", CTUI_WM_GH_SORT_BEST, 1, 50, &bufs, argv);
  int sorted = 0;

  for (int i = 0; rc == 0 && argv[i]; i++) {
    sorted |= !strncmp(argv[i], "sort=", 5);
  }

  CTUI_TEST_ASSERT(rc == 0 && !sorted, "gh: best match sends no sort");
  CTUI_TEST_ASSERT(ctui_wm_gh_search_args("  ", 0, 1, 50, &bufs, argv) != 0 &&
                       ctui_wm_gh_search_args(NULL, 0, 1, 50, &bufs, argv) != 0,
                   "gh: an empty query isn't sent");

  CTUI_WM_GH_SEARCH search = {0};
  char err[256] = "";
  int count1 = ctui_wm_gh_search_parse(g_page1, &search, err, sizeof err);
  const CTUI_WM_GH_REPO *item = &search.items[0];
  const CTUI_WM_GH_REPO *second_repo = &search.items[1];

  CTUI_TEST_ASSERT(
      count1 == 2 && search.total == 3 &&
          !strcmp(item->full_name, "jonas/tig") && item->stars == 13352 &&
          item->size_kb == 7254 && !strcmp(item->topics, "c, git, tui") &&
          !strcmp(item->spdx, "GPL-2.0") && item->created == 1235939965 &&
          item->pushed > item->created,
      "gh: a page parsed: counts, topics joined, license, times (%d, %s)",
      count1, err);
  CTUI_TEST_ASSERT(!second_repo->description && !second_repo->language &&
                       !second_repo->topics && second_repo->license &&
                       !second_repo->spdx && second_repo->archived &&
                       !second_repo->pushed,
                   "gh: nulls, [] and NOASSERTION read as none; a bad time 0");
  CTUI_TEST_ASSERT(ctui_wm_gh_search_more(&search),
                   "gh: 2 of 3: more to ask for");
  int count2 = ctui_wm_gh_search_parse(g_page2, &search, err, sizeof err);

  CTUI_TEST_ASSERT(count2 == 1 && search.count == 3 &&
                       !strcmp(search.items[2].full_name, "c/d") &&
                       !ctui_wm_gh_search_more(&search),
                   "gh: the next page appended, a repeat skipped, done");
  CTUI_TEST_ASSERT(
      ctui_wm_gh_search_parse("{\"message\": \"x\"}", &search, err,
                              sizeof err) == -1 &&
          strstr(err, "items") &&
          ctui_wm_gh_search_parse("{\"items\": [", &search, err, sizeof err) ==
              -1 &&
          search.count == 3,
      "gh: an answer without items, or cut, fails and keeps the rest");
  search.total = 5000;
  search.count = CTUI_WM_GH_SEARCH_MAX;
  CTUI_TEST_ASSERT(!ctui_wm_gh_search_more(&search),
                   "gh: nothing past GitHub's 1000 results");
  search.count = 3;

  CTUI_BUF markdown = {0};
  ctui_wm_gh_card_md(item, item->pushed + 9 * 86400, &markdown);
  CTUI_TEST_ASSERT(
      markdown.s && !strncmp(markdown.s, "# jonas\\/tig\n", 13) &&
          strstr(markdown.s, "**13.4k** stars") &&
          strstr(markdown.s, "7.1 MB") &&
          strstr(markdown.s, "\\(GPL\\-2\\.0\\)") &&
          strstr(markdown.s, "2026-09-19 (9 d ago)") &&
          strstr(markdown.s, "<https://jonas.github.io/tig/>") &&
          strstr(markdown.s, "<https://github.com/jonas/tig>"),
      "gh: a card: counts, license, ages, links (a homepage gets https://)");
  free(markdown.s);
  markdown = (CTUI_BUF){0};
  ctui_wm_gh_card_md(&search.items[2], 0, &markdown);
  CTUI_TEST_ASSERT(
      markdown.s && strstr(markdown.s, "\\*bold\\* \\[x\\]\\(y\\) \\<b\\> 2") &&
          strstr(markdown.s, "none given"),
      "gh: a card's text escaped for markdown (%s)",
      markdown.s ? markdown.s : "");
  free(markdown.s);
  markdown = (CTUI_BUF){0};
  ctui_wm_gh_card_md(second_repo, 0, &markdown);
  CTUI_TEST_ASSERT(markdown.s && strstr(markdown.s, "[!NOTE]") &&
                       strstr(markdown.s, "Archived"),
                   "gh: an archived repo says so");
  free(markdown.s);
  ctui_wm_gh_search_free(&search);

  char msg[256];
  ctui_wm_gh_error(
      "gh: Validation Failed (HTTP 422)\n",
      "{\"message\":\"Validation Failed\",\"errors\":[{\"message\":\"The "
      "listed users cannot be searched\",\"code\":\"invalid\"}]}",
      msg, sizeof msg);
  CTUI_TEST_ASSERT(
      !strcmp(msg, "Validation Failed: The listed users cannot be searched"),
      "gh: an error: stderr's line, HTTP code dropped, the body's reason (%s)",
      msg);
  ctui_wm_gh_error("To get started with GitHub CLI, please run:  gh auth "
                   "login\nAlternatively ...",
                   "", msg, sizeof msg);
  CTUI_TEST_ASSERT(!strncmp(msg, "To get started", 14) && !strchr(msg, '\n'),
                   "gh: not logged in: its first line");
  ctui_wm_gh_error("a\tb\rc\x1b[2Jd",
                   "{\"errors\": [{\"message\": \"e\\nf\"}]}", msg, sizeof msg);
  CTUI_TEST_ASSERT(!strcmp(msg, "a b c [2Jd: e f"),
                   "gh: control bytes in an error become spaces (%s)", msg);

  char cur[32];
  long long ns[] = {950, 13352, 99990, 211000, 999999, 1234567};
  const char *want[] = {"950", "13.4k", "100k", "211k", "1.0M", "1.2M"};
  int ok = 1;

  for (int i = 0; i < 6; i++) {
    ctui_wm_gh_count(ns[i], cur, sizeof cur);
    ok &= !strcmp(cur, want[i]);
  }

  CTUI_TEST_ASSERT(ok, "gh: counts shortened");
  CTUI_TEST_ASSERT(ctui_wm_gh_time("2009-03-01T20:39:25Z") == 1235939965 &&
                       !ctui_wm_gh_time("2009-03-01") &&
                       !ctui_wm_gh_time("2009-03-01T20:39:25+02:00") &&
                       !ctui_wm_gh_time(NULL),
                   "gh: times: UTC ISO 8601 only");

  /* a stand-in gh on $PATH: the argv and environment it's run with */
  char bin[600];
  char path[4200];
  snprintf(bin, sizeof bin, "%s/bin", g_dir);
  char gh[700];

  snprintf(gh, sizeof gh, "%s/gh", bin);
  mkdir(bin, 0700);
  FILE *file = fopen(gh, "w");

  if (file) {
    fputs("#!/bin/sh\n"
          "echo \"$GH_PROMPT_DISABLED $NO_COLOR $*\"\n"
          "[ \"$1\" = fail ] && { echo 'gh: nope (HTTP 403)' >&2; exit 1; }\n"
          "exit 0\n",
          file);
    fclose(file);
  }

  chmod(gh, 0700);
  const char *old = getenv("PATH");
  char *saved = strdup(old ? old : "");

  snprintf(path, sizeof path, "%s:%s", bin, saved);
  setenv("PATH", path, 1);
  CTUI_WIDGET widget = {0};
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, 10, 40);

  CTUI_WM_GIT_JOB job = {.pid = 0};
  job.on_done = job_done;
  const char *args[] = {"api", "x y", NULL};

  g_done = 0;
  rc = ctui_wm_gh_start(&job, args);
  pump();
  CTUI_TEST_ASSERT(rc == 0 && g_done && job.status == 0 && job.out.s &&
                       !strcmp(job.out.s, "1 1 api x y\n"),
                   "gh: run as a job, no prompts or colours (%s)",
                   job.out.s ? job.out.s : "");
  ctui_wm_git_clear(&job);
  const char *fail[] = {"fail", NULL};

  g_done = 0;
  ctui_wm_gh_start(&job, fail);
  pump();
  ctui_wm_gh_error(job.err, job.out.s, msg, sizeof msg);
  CTUI_TEST_ASSERT(g_done && job.status == 1 && !strcmp(msg, "nope"),
                   "gh: its failure read (%s)", msg);
  ctui_wm_git_clear(&job);
  setenv("PATH", g_dir, 1); /* no gh there */
  CTUI_TEST_ASSERT(ctui_wm_gh_start(&job, args) == -1 &&
                       !strcmp(job.err, "gh isn't installed"),
                   "gh: not installed says so (%s)", job.err);
  setenv("PATH", saved, 1);
  free(saved);
  ctui_app_free(&app);
}

/* --- browsing a GitHub repo (ghtree.h) --- */

#define SHA_A "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define SHA_B "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"

static const char g_tree_json[] =
    "{\"sha\": \"x\", \"truncated\": false, \"tree\": ["
    "{\"path\": \"README.md\", \"mode\": \"100644\", \"type\": \"blob\", "
    "\"sha\": \"" SHA_A "\", \"size\": 10},"
    "{\"path\": \"docs\", \"mode\": \"040000\", \"type\": \"tree\", "
    "\"sha\": \"" SHA_B "\"},"
    "{\"path\": \"docs/index.md\", \"type\": \"blob\", \"size\": 2048},"
    "{\"path\": \"docs/Guide.md\", \"type\": \"blob\", \"size\": 3},"
    "{\"path\": \"docs/img\", \"type\": \"tree\"},"
    "{\"path\": \"docs/img/a.png\", \"type\": \"blob\", \"size\": 5000},"
    "{\"path\": \"b.c\", \"type\": \"blob\", \"size\": 1},"
    "{\"path\": \"Zeta\", \"type\": \"tree\"},"
    "{\"path\": \"Zeta/x\", \"type\": \"blob\"},"
    "{\"path\": \"link\", \"mode\": \"120000\", \"type\": \"blob\"},"
    "{\"path\": \"vendor\", \"type\": \"commit\", \"sha\": \"" SHA_A "\"},"
    "{\"path\": \"../evil\", \"type\": \"blob\"},"
    "{\"path\": \"a//b\", \"type\": \"blob\"},"
    "{\"path\": \"docs/..\", \"type\": \"blob\"},"
    "{\"path\": \"odd\", \"type\": \"thing\"},"
    "{\"path\": \"docs\", \"type\": \"tree\"}]}";

/* the tree's paths, in order, ","-joined */
static void tree_paths(const CTUI_WM_GH_TREE *tree, const int *rows, int count,
                       char *out, size_t cap) {
  size_t off = 0;
  out[0] = '\0';

  for (int i = 0; i < count && off < cap; i++) {
    off += (size_t)snprintf(out + off, cap - off, "%s%s", i ? "," : "",
                            tree->e[rows ? rows[i] : i].path);
  }
}

static void test_ghtree(void) {
  char buf[512];
  char got[1024];
  const char *argv[8];
  int rc = ctui_wm_gh_tree_args("o/r", NULL, 1, buf, sizeof buf, argv);

  CTUI_TEST_ASSERT(
      rc == 0 && !strcmp(argv[0], "api") &&
          !strcmp(argv[1], "repos/o/r/git/trees/HEAD?recursive=1") && !argv[2],
      "ghtree: the whole tree's argv (%s)", buf);
  rc = ctui_wm_gh_tree_args("o/r", SHA_A, 0, buf, sizeof buf, argv);
  CTUI_TEST_ASSERT(rc == 0 && !strcmp(buf, "repos/o/r/git/trees/" SHA_A),
                   "ghtree: one directory's level by its hash (%s)", buf);
  rc = ctui_wm_gh_blob_args("o/r", SHA_B, buf, sizeof buf, argv);
  CTUI_TEST_ASSERT(rc == 0 && !strcmp(argv[3], "repos/o/r/git/blobs/" SHA_B) &&
                       strstr(argv[2], "raw") && !argv[4],
                   "ghtree: a blob fetched raw");
  CTUI_TEST_ASSERT(
      ctui_wm_gh_tree_args("o/r/x", NULL, 1, buf, sizeof buf, argv) != 0 &&
          ctui_wm_gh_tree_args("o", NULL, 1, buf, sizeof buf, argv) != 0 &&
          ctui_wm_gh_tree_args("o/r?x=1", NULL, 1, buf, sizeof buf, argv) !=
              0 &&
          ctui_wm_gh_tree_args("o/r", "abc", 0, buf, sizeof buf, argv) != 0 &&
          ctui_wm_gh_blob_args("o/r", "../../x", buf, sizeof buf, argv) != 0,
      "ghtree: a name or hash that isn't one isn't sent");

  CTUI_WM_GH_TREE tree = {0};
  char err[256];

  rc = ctui_wm_gh_tree_parse(g_tree_json, &tree, err, sizeof err);
  tree_paths(&tree, NULL, tree.count, got, sizeof got);
  CTUI_TEST_ASSERT(rc == 0 && !strcmp(got, "docs,docs/img,docs/img/a.png,"
                                           "docs/Guide.md,docs/index.md,Zeta,"
                                           "Zeta/x,b.c,link,README.md,vendor"),
                   "ghtree: directories first, by name in any case; bad "
                   "paths, odd types and repeats left out (%s)",
                   got);
  int docs = ctui_wm_gh_tree_find(&tree, "docs/");
  int img = ctui_wm_gh_tree_find(&tree, "docs/img");
  int png = ctui_wm_gh_tree_find(&tree, "docs/img/a.png");
  int link = ctui_wm_gh_tree_find(&tree, "link");
  int vendor = ctui_wm_gh_tree_find(&tree, "vendor");
  CTUI_TEST_ASSERT(
      docs == 0 && img == 1 && png == 2 && tree.e[docs].span == 4 &&
          tree.e[img].span == 1 && tree.e[png].parent == img &&
          tree.e[png].depth == 2 &&
          !strcmp(tree.e[png].path + tree.e[png].name, "a.png") &&
          tree.e[link].type == CTUI_WM_GH_LINK &&
          tree.e[vendor].type == CTUI_WM_GH_SUB &&
          !strcmp(tree.e[ctui_wm_gh_tree_find(&tree, "README.md")].sha,
                  SHA_A) &&
          tree.files == 8 && tree.bytes == 10 + 2048 + 3 + 5000 + 1 &&
          ctui_wm_gh_tree_find(&tree, "nope") < 0 &&
          ctui_wm_gh_tree_find(&tree, "") < 0 && !tree.truncated,
      "ghtree: parents, depths, spans, types, sizes, lookups");

  int rows[32];
  int total = ctui_wm_gh_tree_rows(&tree, NULL, rows);

  tree_paths(&tree, rows, total, got, sizeof got);
  CTUI_TEST_ASSERT(!strcmp(got, "docs,Zeta,b.c,link,README.md,vendor"),
                   "ghtree: closed directories hide what's in them (%s)", got);
  ctui_wm_gh_tree_reveal(&tree, png);
  total = ctui_wm_gh_tree_rows(&tree, NULL, rows);
  CTUI_TEST_ASSERT(total == 10 && tree.e[docs].open && tree.e[img].open,
                   "ghtree: revealing a file opens the directories above it");
  total = ctui_wm_gh_tree_rows(&tree, " MD ", rows);
  tree_paths(&tree, rows, total, got, sizeof got);
  CTUI_TEST_ASSERT(!strcmp(got, "docs/Guide.md,docs/index.md,README.md"),
                   "ghtree: a filter finds files by path, any case (%s)", got);
  total = ctui_wm_gh_tree_rows(&tree, "docs png", rows);
  CTUI_TEST_ASSERT(total == 1 && rows[0] == png,
                   "ghtree: every word of a filter must match");
  CTUI_TEST_ASSERT(ctui_wm_gh_tree_front(&tree) ==
                       ctui_wm_gh_tree_find(&tree, "README.md"),
                   "ghtree: the front page is the README");
  ctui_wm_gh_tree_free(&tree);

  /* the front page: .github's README first, markdown before the others,
   * then index.md, docs/index.md */
  static const char *const fronts[][2] = {
      {"{\"tree\": [{\"path\": \"README.rst\", \"type\": \"blob\"}, "
       "{\"path\": \".github\", \"type\": \"tree\"}, {\"path\": "
       "\".github/README.md\", \"type\": \"blob\"}]}",
       ".github/README.md"},
      {"{\"tree\": [{\"path\": \"README.rst\", \"type\": \"blob\"}, "
       "{\"path\": \"readme.md\", \"type\": \"blob\"}, {\"path\": "
       "\"READMEX\", \"type\": \"blob\"}]}",
       "readme.md"},
      {"{\"tree\": [{\"path\": \"docs\", \"type\": \"tree\"}, {\"path\": "
       "\"docs/index.md\", \"type\": \"blob\"}]}",
       "docs/index.md"},
      {"{\"tree\": [{\"path\": \"README\", \"type\": \"tree\"}]}", NULL},
  };
  for (size_t i = 0; i < sizeof fronts / sizeof *fronts; i++) {
    ctui_wm_gh_tree_parse(fronts[i][0], &tree, err, sizeof err);
    int front_at = ctui_wm_gh_tree_front(&tree);
    const char *front_path = front_at >= 0 ? tree.e[front_at].path : NULL;

    CTUI_TEST_ASSERT(
        fronts[i][1] ? front_path && !strcmp(front_path, fronts[i][1])
                     : !front_path,
        "ghtree: front page %zu is %s (%s)", i,
        fronts[i][1] ? fronts[i][1] : "none", front_path ? front_path : "none");
    ctui_wm_gh_tree_free(&tree);
  }

  CTUI_TEST_ASSERT(
      ctui_wm_gh_tree_parse("{\"sha\": 1}", &tree, err, sizeof err) == -1 &&
          ctui_wm_gh_tree_parse("{\"tree\": [", &tree, err, sizeof err) == -1 &&
          tree.count == 0,
      "ghtree: an answer without a tree, or cut, fails");

  /* a cut tree: the directories the last entry is in are unread; the top's
   * listing adds what the cut left out, a directory's its entries */
  rc = ctui_wm_gh_tree_parse(
      "{\"truncated\": true, \"tree\": [{\"path\": \"a.txt\", \"type\": "
      "\"blob\"}, {\"path\": \"d\", \"type\": \"tree\"}, {\"path\": \"d/e\", "
      "\"type\": \"tree\"}, {\"path\": \"d/e/f.c\", \"type\": \"blob\"}, "
      "{\"path\": \"d/g\", \"type\": \"tree\"}, {\"path\": \"d/g/h\", "
      "\"type\": \"blob\"}, {\"path\": \"d/g/i\", \"type\": \"tree\"}]}",
      &tree, err, sizeof err);
  int found = ctui_wm_gh_tree_find(&tree, "d");

  CTUI_TEST_ASSERT(rc == 0 && tree.truncated && tree.e[found].unread &&
                       tree.e[ctui_wm_gh_tree_find(&tree, "d/g")].unread &&
                       tree.e[ctui_wm_gh_tree_find(&tree, "d/g/i")].unread &&
                       !tree.e[ctui_wm_gh_tree_find(&tree, "d/e")].unread,
                   "ghtree: a cut tree's last directories are unread");
  tree.e[found].open = 1;
  rc = ctui_wm_gh_tree_merge(
      &tree,
      "{\"tree\": [{\"path\": \"a.txt\", \"type\": \"blob\"}, {\"path\": "
      "\"d\", \"type\": \"tree\"}, {\"path\": \"m\", \"type\": \"tree\", "
      "\"sha\": \"" SHA_B "\"}, {\"path\": \"z\", \"type\": \"blob\"}]}",
      "", err, sizeof err);
  found = ctui_wm_gh_tree_find(&tree, "d");
  int found_at = ctui_wm_gh_tree_find(&tree, "m");

  tree_paths(&tree, NULL, tree.count, got, sizeof got);
  CTUI_TEST_ASSERT(rc == 0 &&
                       !strcmp(got, "d,d/e,d/e/f.c,d/g,d/g/i,d/g/h,m,"
                                    "a.txt,z") &&
                       tree.e[found].open && tree.e[found].unread &&
                       tree.e[found_at].unread &&
                       !strcmp(tree.e[found_at].sha, SHA_B) && tree.truncated &&
                       tree.e[found].span == 5,
                   "ghtree: the top's listing merged: new directories "
                   "unread, the rest kept as it was (%s)",
                   got);
  rc = ctui_wm_gh_tree_merge(
      &tree,
      "{\"tree\": [{\"path\": \"n.c\", \"type\": \"blob\", \"size\": 7}, "
      "{\"path\": \"o\", \"type\": \"tree\"}]}",
      "m", err, sizeof err);
  found_at = ctui_wm_gh_tree_find(&tree, "m");
  int col_count = ctui_wm_gh_tree_find(&tree, "m/n.c");
  CTUI_TEST_ASSERT(rc == 0 && !tree.e[found_at].unread && col_count >= 0 &&
                       tree.e[col_count].parent == found_at &&
                       tree.e[col_count].depth == 1 &&
                       tree.e[ctui_wm_gh_tree_find(&tree, "m/o")].unread &&
                       tree.bytes == 7,
                   "ghtree: a directory's listing merged under it, it's read");
  int count = tree.count;

  CTUI_TEST_ASSERT(ctui_wm_gh_tree_merge(&tree, "[1", "m", err, sizeof err) ==
                           -1 &&
                       tree.count == count,
                   "ghtree: a bad listing leaves the tree as it was");
  ctui_wm_gh_tree_free(&tree);

  /* links in docs/guide/x.md of o/r */
  static const struct {
    const char *url;
    int rc;
    const char *path;
  } links[] = {
      {"../y.md", 1, "docs/y.md"},
      {"./img/a%20b.png?raw=true", 1, "docs/guide/img/a b.png"},
      {"/LICENSE", 1, "LICENSE"},
      {"../../../../etc/passwd", 1, "etc/passwd"},
      {"#usage", -1, ""},
      {"?plain=1", 1, "docs/guide/x.md"},
      {"https://github.com/O/R/blob/main/src/a.c#L10", 1, "src/a.c"},
      {"https://github.com/o/r/tree/main/docs/", 1, "docs"},
      {"https://github.com/o/r", 1, ""},
      {"https://raw.githubusercontent.com/o/r/main/a/b.txt", 1, "a/b.txt"},
      {"https://github.com/o/r/issues/3", 0, ""},
      {"https://github.com/o/r2/blob/x/y", 0, ""},
      {"https://example.com/a", 0, ""},
      {"mailto:x@y.z", 0, ""},
      {"//cdn.example.com/x.js", 0, ""},
  };
  for (size_t i = 0; i < sizeof links / sizeof *links; i++) {
    char out[256];
    rc = ctui_wm_gh_link("o/r", "docs/guide/x.md", links[i].url, out,
                         sizeof out);
    CTUI_TEST_ASSERT(rc == links[i].rc &&
                         (rc != 1 || !strcmp(out, links[i].path)),
                     "ghtree: link %s -> %d %s (got %d %s)", links[i].url,
                     links[i].rc, links[i].path, rc, out);
  }

  char url[256];
  ctui_wm_gh_web_url("o/r", "main", "docs/a b#.md", 0, url, sizeof url);
  CTUI_TEST_ASSERT(
      !strcmp(url, "https://github.com/o/r/blob/main/docs/a%20b%23.md"),
      "ghtree: a file's page, its path escaped (%s)", url);
  ctui_wm_gh_web_url("o/r", "main", "docs", 1, url, sizeof url);
  CTUI_TEST_ASSERT(!strcmp(url, "https://github.com/o/r/tree/main/docs"),
                   "ghtree: a directory's page (%s)", url);
  ctui_wm_gh_web_url("o/r", NULL, "", 1, url, sizeof url);
  CTUI_TEST_ASSERT(!strcmp(url, "https://github.com/o/r"),
                   "ghtree: the top's page is the repo's (%s)", url);

  CTUI_TEST_ASSERT(
      ctui_wm_gh_show_kind("x.md", "hi", 2) == CTUI_WM_GH_SHOW_MD &&
          ctui_wm_gh_show_kind("a/b.HTML", "", 0) == CTUI_WM_GH_SHOW_HTML &&
          ctui_wm_gh_show_kind("README", "", 0) == CTUI_WM_GH_SHOW_PROSE &&
          ctui_wm_gh_show_kind("n.txt", "", 0) == CTUI_WM_GH_SHOW_PROSE &&
          ctui_wm_gh_show_kind("Makefile", "", 0) == CTUI_WM_GH_SHOW_TEXT &&
          ctui_wm_gh_show_kind(".gitignore", "", 0) == CTUI_WM_GH_SHOW_TEXT &&
          ctui_wm_gh_show_kind("a.c", "a\0b", 3) == CTUI_WM_GH_SHOW_BINARY &&
          ctui_wm_gh_show_kind("a.md", "a\0b", 3) == CTUI_WM_GH_SHOW_BINARY,
      "ghtree: how a file shows: markdown, HTML, prose, code, binary");
}

static int g_live_pid; /* ghclone's sweep: the one pid "alive" */
static int fake_alive(long pid) { return pid == g_live_pid; }

static void test_ghclone(void) {
  char clone_dir[4096];
  CTUI_TEST_ASSERT(ctui_wm_gh_clone_dir("/run/user/1/ctui-git", 42, "o-1/r.s_t",
                                        clone_dir, sizeof clone_dir) == 0 &&
                       !strcmp(clone_dir, "/run/user/1/ctui-git/42/o-1/r.s_t"),
                   "ghclone: a repo's dir is ROOT/PID/OWNER/NAME");
  CTUI_TEST_ASSERT(
      ctui_wm_gh_clone_dir("/r", 1, "o/..", clone_dir, sizeof clone_dir) != 0 &&
          ctui_wm_gh_clone_dir("/r", 1, "../r", clone_dir, sizeof clone_dir) !=
              0 &&
          ctui_wm_gh_clone_dir("/r", 1, "o/r/x", clone_dir, sizeof clone_dir) !=
              0 &&
          ctui_wm_gh_clone_dir("/r", 1, "o", clone_dir, sizeof clone_dir) !=
              0 &&
          ctui_wm_gh_clone_dir("/r", 1, "/r", clone_dir, sizeof clone_dir) !=
              0 &&
          ctui_wm_gh_clone_dir("/r", 1, "o/", clone_dir, sizeof clone_dir) !=
              0 &&
          ctui_wm_gh_clone_dir("/r", 1, "o/r s", clone_dir, sizeof clone_dir) !=
              0 &&
          ctui_wm_gh_clone_dir("/r", 1, NULL, clone_dir, sizeof clone_dir) !=
              0 &&
          ctui_wm_gh_clone_dir("/r", 1, "o/r", clone_dir, 6) != 0,
      "ghclone: a name that isn't owner/name is refused");

  const char *argv[12];
  CTUI_TEST_ASSERT(
      ctui_wm_gh_clone_args("https://github.com/o/r", "/m/o/r", argv) == 0 &&
          !strcmp(argv[0], "clone") && !strcmp(argv[1], "--filter=blob:none") &&
          !strcmp(argv[2], "--no-checkout") && !strcmp(argv[4], "--") &&
          !strcmp(argv[5], "https://github.com/o/r") &&
          !strcmp(argv[6], "/m/o/r") && !argv[7],
      "ghclone: the clone is blobless, not checked out, the URL after --");
  CTUI_TEST_ASSERT(ctui_wm_gh_keep_args("https://github.com/o/r", "/m/o/r",
                                        "/h/P/r", argv) == 0 &&
                       !strcmp(argv[2], "--reference-if-able") &&
                       !strcmp(argv[3], "/m/o/r") &&
                       !strcmp(argv[4], "--dissociate") &&
                       !strcmp(argv[7], "https://github.com/o/r") &&
                       !strcmp(argv[8], "/h/P/r") && !argv[9],
                   "ghclone: keeping clones again from the one in memory");
  CTUI_TEST_ASSERT(ctui_wm_gh_clone_args("-uhttp://x", "/m", argv) != 0 &&
                       ctui_wm_gh_clone_args("file:///etc", "/m", argv) != 0 &&
                       ctui_wm_gh_clone_args("https://x", "", argv) != 0 &&
                       ctui_wm_gh_keep_args("https://x", "/m", "", argv) != 0,
                   "ghclone: only https:// URLs, never an empty path");

  CTUI_TEST_ASSERT(!ctui_wm_gh_clone_big(812, 3ull << 30) &&
                       ctui_wm_gh_clone_big(300ll << 10, 3ull << 30) &&
                       ctui_wm_gh_clone_big(100ll << 10, 150ull << 20) &&
                       !ctui_wm_gh_clone_big(0, 0) &&
                       !ctui_wm_gh_clone_big(-1, 0),
                   "ghclone: asked first past 256 MB or half the room free");

  char line[128];
  ctui_wm_git_last_line("Cloning into 'x'...\nremote: Counting objects:  "
                        "4% (1/25)\rReceiving objects:  45% (9/20)\r",
                        line, sizeof line);
  CTUI_TEST_ASSERT(!strcmp(line, "Receiving objects:  45% (9/20)"),
                   "ghclone: the progress is stderr's last line (\\r or \\n)");
  ctui_wm_git_last_line("", line, sizeof line);
  CTUI_TEST_ASSERT(!line[0], "ghclone: no stderr, no line");
  ctui_wm_git_fail_line("Cloning into 'x'...\nfatal: repository "
                        "'https://github.com/o/r/' not found\n\n",
                        line, sizeof line);
  CTUI_TEST_ASSERT(
      !strcmp(line, "repository 'https://github.com/o/r/' not found"),
      "ghclone: a failure is its fatal: line");
  ctui_wm_git_fail_line("error: RPC failed\nfatal: early EOF\nlast\x1b[K", line,
                        sizeof line);
  CTUI_TEST_ASSERT(!strcmp(line, "early EOF"),
                   "ghclone: the last fatal:/error: line, not what follows");
  ctui_wm_git_fail_line("Killed\tby\x01signal\n", line, sizeof line);
  CTUI_TEST_ASSERT(!strcmp(line, "Killed by signal"),
                   "ghclone: else the last line, control bytes as spaces");

  /* the sweep: dead pids' dirs go, a live one's and odd names stay */
  char root[4200];
  snprintf(root, sizeof root, "%s/clones", g_dir);
  char cmd[4096];

  snprintf(cmd, sizeof cmd,
           "mkdir -p %s/11/o/r/.git/objects %s/12/o/r %s/notapid %s/13x && "
           "echo x > %s/11/o/r/.git/objects/f && ln -s / %s/11/o/link",
           root, root, root, root, root, root);
  sh("%s", cmd);
  g_live_pid = 12;
  int removed = ctui_wm_gh_clone_sweep(root, fake_alive);
  char path[4300];
  char file_path[4300];
  char not_pid_dir[4300];

  snprintf(path, sizeof path, "%s/11", root);
  snprintf(file_path, sizeof file_path, "%s/12/o/r", root);
  snprintf(not_pid_dir, sizeof not_pid_dir, "%s/notapid", root);
  CTUI_TEST_ASSERT(removed == 1 && access(path, F_OK) != 0 &&
                       access(file_path, F_OK) == 0 &&
                       access(not_pid_dir, F_OK) == 0 && access("/", F_OK) == 0,
                   "ghclone: the sweep removes a dead ctui-git's dir only");
  CTUI_TEST_ASSERT(ctui_wm_gh_rmtree(root) == 0 && access(root, F_OK) != 0 &&
                       ctui_wm_gh_rmtree(root) == 0,
                   "ghclone: rmtree removes it all; one not there is fine");
  CTUI_TEST_ASSERT(ctui_wm_gh_clone_sweep(root, fake_alive) == 0,
                   "ghclone: no root, nothing swept");
}

int main(void) {
  ctui_log_init(E_ALL);
  snprintf(g_dir, sizeof g_dir, "/tmp/ctui-git-test.XXXXXX");

  if (!mkdtemp(g_dir)) {
    perror("mkdtemp");
    return 1;
  }

  test_graph();
  test_log_parse();
  test_refs();
  test_status();
  test_hunks();
  test_refs_parse();
  test_view();
  test_age();
  test_config();
  test_scan();
  test_submodules();
  test_repo();
  test_gh();
  test_ghtree();
  test_ghclone();
  sh("rm -rf %s", g_dir);

  return ctui_test_summary();
}
