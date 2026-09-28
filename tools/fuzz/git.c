/* ctui-git's readers of git's output, which carries a cloned repo's
 * contents: file names, messages, ref names, diffs; and of GitHub's
 * answers through gh (a search's page, its errors), each result's card
 * made and parsed as markdown; a repo's tree (parsed, merged, walked) and
 * a link in one of its files. The first byte picks the reader, the rest
 * is its input. */
#include "fuzz.h"

#include "git/gh.h"
#include "git/ghtree.h"
#include "git/parse.h"
#include "markup/markup.h"

static void gh(const char *s) {
  CTUI_WM_GH_SEARCH r = {0};
  char err[256];
  /* twice: the second page repeats the first, all of it skipped */
  int n = ctui_wm_gh_search_parse(s, &r, err, sizeof err);
  int again = n >= 0 ? ctui_wm_gh_search_parse(s, &r, err, sizeof err) : 0;
  FUZZ_CHECK(n < 0 || (again == 0 && r.count == n),
             "a repeated page added %d (first %d)", again, n);
  for (int i = 0; i < r.count; i++) {
    CTUI_WM_BUF md = {0};
    ctui_wm_gh_card_md(&r.items[i], 1790000000, &md);
    CTUI_WM_MARKUP *m = ctui_wm_markup_md(md.s ? md.s : "", md.len);
    CTUI_WM_MARKUP_LINES l = {0};
    ctui_wm_markup_layout(m, 40, &l);
    ctui_wm_markup_lines_free(&l);
    ctui_wm_markup_free(m);
    free(md.s);
  }
  ctui_wm_gh_search_free(&r);
  char msg[512];
  ctui_wm_gh_error(s, s, msg, sizeof msg);
  for (const char *p = msg; *p; p++) {
    FUZZ_CHECK((unsigned char)*p >= 0x20 && *p != 0x7f,
               "an error's line has a control byte: %s", msg);
  }
  ctui_wm_gh_time(s);
}

/* a tree's order holds: each entry after its directory, inside its span,
 * found by its path */
static void tree_check(const CTUI_WM_GH_TREE *t) {
  for (int i = 0; i < t->count; i++) {
    const CTUI_WM_GH_ENTRY *e = &t->e[i];
    FUZZ_CHECK(ctui_wm_gh_tree_find(t, e->path) == i, "%s not found at %d",
               e->path, i);
    if (e->parent >= 0) {
      const CTUI_WM_GH_ENTRY *p = &t->e[e->parent];
      FUZZ_CHECK(e->parent < i && i <= e->parent + p->span &&
                     p->type == CTUI_WM_GH_DIR && e->depth == p->depth + 1,
                 "%s outside its directory %s", e->path, p->path);
    }
    FUZZ_CHECK(i + e->span < t->count, "%s's span runs past the end", e->path);
  }
}

static void tree(const char *s) {
  CTUI_WM_GH_TREE t = {0};
  char err[256];
  if (ctui_wm_gh_tree_parse(s, &t, err, sizeof err) == 0) {
    tree_check(&t);
    int *rows = malloc((t.count ? t.count : 1) * sizeof *rows);
    for (int i = 0; i < t.count; i++) {
      ctui_wm_gh_tree_reveal(&t, i);
    }
    int n = ctui_wm_gh_tree_rows(&t, NULL, rows);
    FUZZ_CHECK(n == t.count, "all open, %d rows of %d", n, t.count);
    ctui_wm_gh_tree_rows(&t, "a b", rows);
    free(rows);
    ctui_wm_gh_tree_front(&t);
    /* the same answer as a listing of the first directory, and the top */
    const char *dir = "";
    for (int i = 0; i < t.count && !dir[0]; i++) {
      dir = t.e[i].type == CTUI_WM_GH_DIR ? t.e[i].path : "";
    }
    char *d = strdup(dir);
    int before = t.count;
    if (ctui_wm_gh_tree_merge(&t, s, d, err, sizeof err) == 0) {
      FUZZ_CHECK(t.count >= before, "a merge lost entries");
      tree_check(&t);
    }
    ctui_wm_gh_tree_merge(&t, s, "", err, sizeof err);
    tree_check(&t);
    free(d);
  }
  ctui_wm_gh_tree_free(&t);
  char out[4096];
  if (ctui_wm_gh_link("o/r", "docs/a/x.md", s, out, sizeof out) == 1) {
    FUZZ_CHECK(out[0] != '/' && !strstr(out, "//") && strcmp(out, "..") &&
                   strncmp(out, "../", 3) && !strstr(out, "/../") &&
                   strcmp(out, ".") && strncmp(out, "./", 2) &&
                   !strstr(out, "/./"),
               "a link resolved to %s", out);
  }
  ctui_wm_gh_web_url("o/r", s, s, 0, out, sizeof out);
  ctui_wm_gh_show_kind(s, s, strlen(s));
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size < 1) {
    return 0;
  }
  int which = data[0] % 7;
  char *buf = malloc(size); /* no NUL at the end: the readers take len */
  memcpy(buf, data + 1, size - 1);
  size_t len = size - 1;
  if (which == 0) {
    size_t at = 0, used;
    CTUI_WM_GIT_COMMIT c = {0};
    while (at < len && (used = ctui_wm_git_log_parse(buf + at, len - at, &c))) {
      FUZZ_CHECK(used <= len - at, "log_parse used %zu of %zu", used, len - at);
      at += used;
      ctui_wm_git_commit_free(&c);
      c = (CTUI_WM_GIT_COMMIT){0};
    }
    ctui_wm_git_commit_free(&c);
  } else if (which == 1) {
    CTUI_WM_GIT_SUMMARY s;
    CTUI_WM_GIT_ENTRY *e = NULL;
    int n = ctui_wm_git_status_parse(buf, len, &s, &e);
    ctui_wm_git_entries_free(e, n);
    ctui_wm_git_status_sum(buf, len, &s);
  } else if (which == 2 || which == 3) {
    CTUI_WM_GIT_REF *refs = NULL;
    int count = 0;
    ctui_wm_git_refs_parse(buf, len, which == 3, &refs, &count);
    ctui_wm_git_refs_free(refs, count);
  } else if (which == 5) {
    char *s = fuzz_str(data + 1, size - 1);
    gh(s);
    free(s);
  } else if (which == 6) {
    char *s = fuzz_str(data + 1, size - 1);
    tree(s);
    free(s);
  } else {
    CTUI_WM_GIT_VIEW v = {0};
    if (ctui_wm_git_view_build(&v, buf, len) == 0) {
      ctui_wm_git_view_patch(&v, buf, len);
    }
    ctui_wm_git_view_free(&v);
    char *s = fuzz_str(data + 1, size - 1);
    const char *p = s;
    char name[256];
    while (ctui_wm_git_ref_next(&p, name, sizeof name)) {
    }
    free(s);
  }
  free(buf);
  return 0;
}
