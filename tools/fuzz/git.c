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

static void gh(const char *text) {
  CTUI_WM_GH_SEARCH search = {0};
  char err[256];
  /* twice: the second page repeats the first, all of it skipped */
  int total = ctui_wm_gh_search_parse(text, &search, err, sizeof err);
  int again =
      total >= 0 ? ctui_wm_gh_search_parse(text, &search, err, sizeof err) : 0;

  FUZZ_CHECK(total < 0 || (again == 0 && search.count == total),
             "a repeated page added %d (first %d)", again, total);
  for (int i = 0; i < search.count; i++) {
    CTUI_BUF markdown = {0};
    ctui_wm_gh_card_md(&search.items[i], 1790000000, &markdown);
    CMARKUP_MARKUP *markup =
        cmarkup_md(markdown.s ? markdown.s : "", markdown.len);
    CMARKUP_LINES lines = {0};

    cmarkup_layout(markup, 40, &lines);
    cmarkup_lines_free(&lines);
    cmarkup_free(markup);
    free(markdown.s);
  }

  ctui_wm_gh_search_free(&search);
  char msg[512];

  ctui_wm_gh_error(text, text, msg, sizeof msg);
  for (const char *cur = msg; *cur; cur++) {
    FUZZ_CHECK((unsigned char)*cur >= 0x20 && *cur != 0x7f,
               "an error's line has a control byte: %s", msg);
  }

  ctui_wm_gh_time(text);
}

/* a tree's order holds: each entry after its directory, inside its span,
 * found by its path */
static void tree_check(const CTUI_WM_GH_TREE *gh_tree) {
  for (int i = 0; i < gh_tree->count; i++) {
    const CTUI_WM_GH_ENTRY *entry = &gh_tree->e[i];
    FUZZ_CHECK(ctui_wm_gh_tree_find(gh_tree, entry->path) == i,
               "%s not found at %d", entry->path, i);

    if (entry->parent >= 0) {
      const CTUI_WM_GH_ENTRY *gh_entry = &gh_tree->e[entry->parent];
      FUZZ_CHECK(entry->parent < i && i <= entry->parent + gh_entry->span &&
                     gh_entry->type == CTUI_WM_GH_DIR &&
                     entry->depth == gh_entry->depth + 1,
                 "%s outside its directory %s", entry->path, gh_entry->path);
    }

    FUZZ_CHECK(i + entry->span < gh_tree->count, "%s's span runs past the end",
               entry->path);
  }
}

static void tree(const char *text) {
  CTUI_WM_GH_TREE gh_tree = {0};
  char err[256];

  if (ctui_wm_gh_tree_parse(text, &gh_tree, err, sizeof err) == 0) {
    tree_check(&gh_tree);
    int *rows = malloc((gh_tree.count ? gh_tree.count : 1) * sizeof *rows);

    for (int i = 0; i < gh_tree.count; i++) {
      ctui_wm_gh_tree_reveal(&gh_tree, i);
    }

    int total = ctui_wm_gh_tree_rows(&gh_tree, NULL, rows);
    FUZZ_CHECK(total == gh_tree.count, "all open, %d rows of %d", total,
               gh_tree.count);
    ctui_wm_gh_tree_rows(&gh_tree, "a b", rows);
    free(rows);
    ctui_wm_gh_tree_front(&gh_tree);
    /* the same answer as a listing of the first directory, and the top */
    const char *dir = "";

    for (int i = 0; i < gh_tree.count && !dir[0]; i++) {
      dir = gh_tree.e[i].type == CTUI_WM_GH_DIR ? gh_tree.e[i].path : "";
    }

    char *copy = strdup(dir);
    int before = gh_tree.count;

    if (ctui_wm_gh_tree_merge(&gh_tree, text, copy, err, sizeof err) == 0) {
      FUZZ_CHECK(gh_tree.count >= before, "a merge lost entries");
      tree_check(&gh_tree);
    }

    ctui_wm_gh_tree_merge(&gh_tree, text, "", err, sizeof err);
    tree_check(&gh_tree);
    free(copy);
  }

  ctui_wm_gh_tree_free(&gh_tree);
  char out[4096];

  if (ctui_wm_gh_link("o/r", "docs/a/x.md", text, out, sizeof out) == 1) {
    FUZZ_CHECK(out[0] != '/' && !strstr(out, "//") && strcmp(out, "..") &&
                   strncmp(out, "../", 3) && !strstr(out, "/../") &&
                   strcmp(out, ".") && strncmp(out, "./", 2) &&
                   !strstr(out, "/./"),
               "a link resolved to %s", out);
  }

  ctui_wm_gh_web_url("o/r", text, text, 0, out, sizeof out);
  ctui_wm_gh_show_kind(text, text, strlen(text));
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
    size_t at = 0;
    size_t used;
    CTUI_WM_GIT_COMMIT commit = {0};

    while (at < len &&
           (used = ctui_wm_git_log_parse(buf + at, len - at, &commit))) {
      FUZZ_CHECK(used <= len - at, "log_parse used %zu of %zu", used, len - at);
      at += used;
      ctui_wm_git_commit_free(&commit);
      commit = (CTUI_WM_GIT_COMMIT){0};
    }

    ctui_wm_git_commit_free(&commit);
  }

  else if (which == 1) {
    CTUI_WM_GIT_SUMMARY summary;
    CTUI_WM_GIT_ENTRY *entry = NULL;
    int total = ctui_wm_git_status_parse(buf, len, &summary, &entry);

    ctui_wm_git_entries_free(entry, total);
    ctui_wm_git_status_sum(buf, len, &summary);
  }

  else if (which == 2 || which == 3) {
    CTUI_WM_GIT_REF *refs = NULL;
    int count = 0;

    ctui_wm_git_refs_parse(buf, len, which == 3, &refs, &count);
    ctui_wm_git_refs_free(refs, count);
  }

  else if (which == 5) {
    char *text = fuzz_str(data + 1, size - 1);
    gh(text);
    free(text);
  }

  else if (which == 6) {
    char *text = fuzz_str(data + 1, size - 1);
    tree(text);
    free(text);
  }

  else {
    CTUI_WM_GIT_VIEW view = {0};
    if (ctui_wm_git_view_build(&view, buf, len) == 0) {
      ctui_wm_git_view_patch(&view, buf, len);
    }

    ctui_wm_git_view_free(&view);
    char *text = fuzz_str(data + 1, size - 1);
    const char *cur = text;
    char name[256];

    while (ctui_wm_git_ref_next(&cur, name, sizeof name)) {
    }

    free(text);
  }

  free(buf);
  return 0;
}
