/* ctui-files' search (apps/files/search.h): the walk's defaults (dot
 * entries, node_modules / .git, symlinked folders, unreadable folders,
 * breadth first) and the command's formats, limit, sort, fields and exit
 * status. On a scratch tree. */
#define _GNU_SOURCE

#include "files/search.h"

#include "json/json.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_root[] = "/tmp/ctui-wm-search-XXXXXX";

static void put(const char *rel, size_t size) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/%s", g_root, rel);
  for (char *p = path + strlen(g_root) + 1; *p; p++) {
    if (*p == '/') {
      *p = '\0';
      mkdir(path, 0755);
      *p = '/';
    }
  }
  FILE *f = fopen(path, "w");
  for (size_t i = 0; f && i < size; i++) {
    fputc('x', f);
  }
  if (f) {
    fclose(f);
  }
}

/* the command's output (NULs as '|') and its status */
static char g_out[8192], g_err[1024];
static int run(const char *const *args) {
  char *argv[32] = {"--search"};
  int argc = 1;
  for (; args[argc - 1]; argc++) {
    argv[argc] = (char *)args[argc - 1];
  }
  FILE *out = tmpfile(), *err = tmpfile();
  if (!out || !err) {
    perror("tmpfile");
    exit(1);
  }
  int rc = ctui_wm_files_search_main(argc, argv, out, err);
  size_t n = 0;
  fseek(out, 0, SEEK_SET);
  n = fread(g_out, 1, sizeof g_out - 1, out);
  g_out[n] = '\0';
  for (size_t i = 0; i < n; i++) {
    g_out[i] = g_out[i] ? g_out[i] : '|';
  }
  fseek(err, 0, SEEK_SET);
  n = fread(g_err, 1, sizeof g_err - 1, err);
  g_err[n] = '\0';
  fclose(out);
  fclose(err);
  return rc;
}

/* the output's lines sorted, joined by ' ' (the walk's order within a
 * folder is the filesystem's) */
static const char *sorted(void) {
  static char out[8192];
  char *lines[256];
  int n = 0;
  char copy[8192];
  snprintf(copy, sizeof copy, "%s", g_out);
  for (char *l = strtok(copy, "\n"); l && n < 256; l = strtok(NULL, "\n")) {
    lines[n++] = l;
  }
  for (int i = 1; i < n; i++) {
    for (int k = i; k > 0 && strcmp(lines[k], lines[k - 1]) < 0; k--) {
      char *t = lines[k];
      lines[k] = lines[k - 1];
      lines[k - 1] = t;
    }
  }
  out[0] = '\0';
  for (int i = 0; i < n; i++) {
    snprintf(out + strlen(out), sizeof out - strlen(out), "%s%s", i ? " " : "",
             lines[i]);
  }
  return out;
}

static int found(void *ud, const CTUI_WM_FILE *f) {
  char *order = ud;
  snprintf(order + strlen(order), 512 - strlen(order), "%s ", f->name);
  return 0;
}

int main(void) {
  ctui_log_init(E_ALL);
  if (!mkdtemp(g_root) || chdir(g_root) != 0) {
    perror("mkdtemp");
    return 1;
  }
  put("top.flac", 2000);
  put("a/song.flac", 50);
  put("a/b/deep.FLAC", 0);
  put("a/b/c/deeper.flac", 10);
  put("a/notes.md", 5);
  put(".hidden/x.flac", 1);
  put("a/.dot.flac", 1);
  put("node_modules/pkg/y.flac", 1);
  put(".git/objects/z.flac", 1);
  put("locked/secret.flac", 1);
  put("re: odd \"name\".txt", 1);
  CTUI_TEST_ASSERT(symlink("a", "link-to-a") == 0, "a link to a folder");
  chmod("locked", 0);

  /* the walk */
  char order[512] = "";
  CTUI_WM_FILES_WALK w = {.found = found, .ud = order};
  CTUI_WM_FILES_WALK_STATS st;
  CTUI_TEST_ASSERT(ctui_wm_files_walk(".", NULL, &w, &st) == 0, "walked");
  CTUI_TEST_ASSERT(
      strstr(order, "a/b/c/deeper.flac") > strstr(order, "a/b/deep.FLAC") &&
          strstr(order, "a/b/deep.FLAC") > strstr(order, "top.flac"),
      "breadth first: nearer before deeper (%s)", order);
  CTUI_TEST_ASSERT(!strstr(order, "x.flac") && !strstr(order, "dot.flac") &&
                       !strstr(order, "y.flac") && !strstr(order, "z.flac"),
                   "no dot entries, node_modules or .git (%s)", order);
  CTUI_TEST_ASSERT(strstr(order, "link-to-a ") && !strstr(order, "link-to-a/"),
                   "a symlinked folder: found, not followed");
  if (geteuid() != 0) {
    CTUI_TEST_ASSERT(st.denied == 1 && strstr(order, "locked "),
                     "an unreadable folder: counted (%lld), not an error",
                     st.denied);
  }

  /* the command */
  CTUI_TEST_ASSERT(run((const char *[]){"ext:flac", NULL}) == 0 &&
                       !strcmp(sorted(), "a/b/c/deeper.flac a/b/deep.FLAC "
                                         "a/song.flac top.flac"),
                   "paths from the start, a line each (%s)", sorted());
  CTUI_TEST_ASSERT(run((const char *[]){"--hidden", "ext:flac", NULL}) == 0 &&
                       strstr(g_out, ".hidden/x.flac") &&
                       strstr(g_out, "a/.dot.flac") && !strstr(g_out, "y.flac"),
                   "--hidden: dot entries too, still no node_modules");
  CTUI_TEST_ASSERT(run((const char *[]){"y", "node_modules", NULL}) == 0 &&
                       !strcmp(g_out, "node_modules/pkg/y.flac\n"),
                   "inside node_modules: searched, the DIR as given (%s)",
                   g_out);
  CTUI_TEST_ASSERT(
      run((const char *[]){"--format=paths0", "deep", "a/", NULL}) == 0 &&
          !strcmp(g_out, "a/b/deep.FLAC|a/b/c/deeper.flac|"),
      "paths0, a DIR with its slash (%s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"--sort=-size", "ext:flac", NULL}) ==
                           0 &&
                       !strcmp(g_out, "top.flac\na/song.flac\na/b/c/deeper."
                                      "flac\na/b/deep.FLAC\n"),
                   "--sort: largest first (%s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"--sort=depth,name", "--limit=2",
                                        "ext:flac", NULL}) == 0 &&
                       !strcmp(g_out, "top.flac\na/song.flac\n"),
                   "sorted, then the limit (%s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"--limit=1", "ext:flac", NULL}) == 0 &&
                       strchr(g_out, '\n') == g_out + strlen(g_out) - 1,
                   "--limit=1: one");
  CTUI_TEST_ASSERT(run((const char *[]){"in:b depth:3", NULL}) == 0 &&
                       !strcmp(sorted(), "a/b/c a/b/deep.FLAC") &&
                       run((const char *[]){"in:b", NULL}) == 0 &&
                       !strcmp(sorted(), "a/b/c a/b/c/deeper.flac "
                                         "a/b/deep.FLAC"),
                   "in: and depth: (%s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"re: odd", NULL}) == 2 &&
                       strstr(g_err, "col 1: no field \"re\""),
                   "a bad query: 2, the column (%s)", g_err);
  CTUI_TEST_ASSERT(run((const char *[]){"\"re: odd\"", NULL}) == 0,
                   "quoted, it's the name");
  CTUI_TEST_ASSERT(run((const char *[]){"--format=json", "--fields=type,depth",
                                        "\"re: odd\"", NULL}) == 0,
                   "json");
  char *nl = strchr(g_out, '\n');
  if (nl) {
    *nl = '\0';
  }
  char jerr[128];
  CTUI_JSON *j = ctui_json_parse(g_out, jerr, sizeof jerr);
  CTUI_TEST_ASSERT(
      j &&
          !strcmp(ctui_json_str(ctui_json_get(j, "path"), ""),
                  "re: odd \"name\".txt") &&
          ctui_json_llong(ctui_json_get(j, "size"), -1) == 1 &&
          !strcmp(ctui_json_str(ctui_json_get(j, "mime"), ""), "text/plain") &&
          !strcmp(ctui_json_str(ctui_json_get(j, "type"), "?"), "text") &&
          ctui_json_int(ctui_json_get(j, "depth"), 0) == 1 &&
          !ctui_json_get(j, "dir"),
      "a JSON line: escaped path, size, mime, --fields (%s)", g_out);
  ctui_json_free(j);
  CTUI_TEST_ASSERT(run((const char *[]){"--format=json", "--progress", "is:dir",
                                        "a", NULL}) == 0 &&
                       strstr(g_out, "\"path\":\"a/b\"") &&
                       strstr(g_out, "\"dir\":true") &&
                       strstr(g_out, "{\"progress\":{\"folders\":3,\"found\":2,"
                                     "\"denied\":0}}"),
                   "--progress: the counts, last (%s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"", "a/b/c", NULL}) == 0 &&
                       !strcmp(g_out, "a/b/c/deeper.flac\n"),
                   "an empty query: everything (it crashed: %s)", g_out);
  CTUI_TEST_ASSERT(run((const char *[]){"nothing-like-it", NULL}) == 1 &&
                       !g_out[0],
                   "nothing: 1");
  CTUI_TEST_ASSERT(run((const char *[]){"x", "/nonexistent-dir", NULL}) == 2 &&
                       strstr(g_err, "/nonexistent-dir"),
                   "a missing folder: 2 (%s)", g_err);
  CTUI_TEST_ASSERT(run((const char *[]){"--fields=nope", "x", NULL}) == 2 &&
                       run((const char *[]){"--sort=-", "x", NULL}) == 2 &&
                       run((const char *[]){"--bogus", "x", NULL}) == 2 &&
                       run((const char *[]){NULL}) == 2,
                   "bad options: 2");

  /* the results pane's side: its child's argv and lines, the listing */
  const char *argv[12];
  char limit[32];
  ctui_wm_files_search_argv("/bin/ctui-files", "ext:flac", "/m", 1, 500, limit,
                            sizeof limit, argv);
  char joined[256] = "";
  for (int i = 0; argv[i]; i++) {
    snprintf(joined + strlen(joined), sizeof joined - strlen(joined), "%s ",
             argv[i]);
  }
  CTUI_TEST_ASSERT(!strcmp(joined, "/bin/ctui-files --search --format=json "
                                   "--progress --limit=500 --hidden -- "
                                   "ext:flac /m "),
                   "the child's argv (%s)", joined);
  CTUI_WM_FILE f;
  char name[64];
  CTUI_WM_FILES_WALK_STATS ps = {0};
  CTUI_TEST_ASSERT(
      ctui_wm_files_search_line("{\"path\":\"/m/a b/x.flac\",\"size\":7,"
                                "\"mtime\":9,\"mode\":33188,\"link\":true}",
                                "/m", &f, name, sizeof name, &ps) == 1 &&
          !strcmp(f.name, "a b/x.flac") && f.size == 7 && f.mtime == 9 &&
          f.is_link && !f.is_dir,
      "a result: its path from the root, the flags");
  CTUI_TEST_ASSERT(ctui_wm_files_search_line("{\"path\":\"/x\",\"dir\":true}",
                                             "/", &f, name, sizeof name,
                                             &ps) == 1 &&
                       !strcmp(f.name, "x") && f.is_dir,
                   "from the root folder");
  CTUI_TEST_ASSERT(
      ctui_wm_files_search_line("{\"progress\":{\"folders\":4,\"found\":2,"
                                "\"denied\":1}}",
                                "/m", &f, name, sizeof name, &ps) == 2 &&
          ps.folders == 4 && ps.found == 2 && ps.denied == 1,
      "a progress line");
  CTUI_TEST_ASSERT(
      !ctui_wm_files_search_line("{\"path\":\"/mm/x\"}", "/m", &f, name,
                                 sizeof name, &ps) &&
          !ctui_wm_files_search_line("{\"path\":\"/m\"}", "/m", &f, name,
                                     sizeof name, &ps) &&
          !ctui_wm_files_search_line("ctui-files: col 1: oops", "/m", &f, name,
                                     sizeof name, &ps) &&
          !ctui_wm_files_search_line(
              "{\"path\":\"/m/a-long-long-name-past-"
              "the-buffer-of-sixty-four-bytes-and-then-some-more-x.flac\"}",
              "/m", &f, name, sizeof name, &ps),
      "outside the root, the root itself, not JSON, too long: none");
  CTUI_WM_FILES_DIR r = {.results = 1};
  static const char *const NAMES[] = {"b/z.flac", "a/z.flac", "c/a.flac",
                                      "a10/m.flac", "a2/m.flac"};
  for (int i = 0; i < 5; i++) {
    CTUI_TEST_ASSERT(
        ctui_wm_files_add(
            &r, &(CTUI_WM_FILE){.name = (char *)NAMES[i], .size = i}) == 0,
        "added");
  }
  ctui_wm_files_view(&r);
  char seen[256] = "";
  for (int i = 0; i < r.shown_count; i++) {
    snprintf(seen + strlen(seen), sizeof seen - strlen(seen), "%s ",
             ctui_wm_files_at(&r, i)->name);
  }
  CTUI_TEST_ASSERT(!strcmp(seen, "c/a.flac a2/m.flac a10/m.flac a/z.flac "
                                 "b/z.flac "),
                   "results by name: the last part, then the folder (%s)",
                   seen);
  r.sort = CTUI_WM_FILES_BY_FOLDER;
  ctui_wm_files_view(&r);
  seen[0] = '\0';
  for (int i = 0; i < r.shown_count; i++) {
    snprintf(seen + strlen(seen), sizeof seen - strlen(seen), "%s ",
             ctui_wm_files_at(&r, i)->name);
  }
  CTUI_TEST_ASSERT(!strcmp(seen, "a/z.flac a2/m.flac a10/m.flac b/z.flac "
                                 "c/a.flac "),
                   "by folder, naturally (%s)", seen);
  ctui_wm_files_free(&r);

  chmod("locked", 0755);
  char rm[600];
  snprintf(rm, sizeof rm, "rm -rf '%s'", g_root);
  CTUI_TEST_ASSERT(system(rm) == 0, "cleaned up");
  ctui_log_shutdown();
  return ctui_test_summary();
}
