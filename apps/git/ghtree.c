/* ctui-git's browsing of a GitHub repo: see ghtree.h */
#define _GNU_SOURCE

#include "ghtree.h"

#include "json/json.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* "owner/name": GitHub's characters, one slash */
static int repo_ok(const char *repo) {
  const char *slash = repo ? strchr(repo, '/') : NULL;
  if (!slash || slash == repo || !slash[1] || strlen(repo) > 200) {
    return 0;
  }

  for (const char *cur = repo; *cur; cur++) {
    if (cur != slash && !isalnum((unsigned char)*cur) && !strchr("._-", *cur)) {
      return 0;
    }
  }

  return 1;
}

static int sha_ok(const char *sha) {
  size_t len = sha ? strspn(sha, "0123456789abcdef") : 0;
  return len >= 40 && !sha[len];
}

int ctui_wm_gh_tree_args(const char *repo, const char *sha, int recursive,
                         char *buf, size_t cap, const char **argv) {
  if (!repo_ok(repo) || (sha && !sha_ok(sha)) ||
      (size_t)snprintf(buf, cap, "repos/%s/git/trees/%s%s", repo,
                       sha ? sha : "HEAD",
                       recursive ? "?recursive=1" : "") >= cap) {
    return -1;
  }

  argv[0] = "api";
  argv[1] = buf;
  argv[2] = NULL;

  return 0;
}

int ctui_wm_gh_blob_args(const char *repo, const char *sha, char *buf,
                         size_t cap, const char **argv) {
  if (!repo_ok(repo) || !sha_ok(sha) ||
      (size_t)snprintf(buf, cap, "repos/%s/git/blobs/%s", repo, sha) >= cap) {
    return -1;
  }

  argv[0] = "api";
  argv[1] = "-H";
  argv[2] = "Accept: application/vnd.github.raw+json"; /* the bytes as is */
  argv[3] = buf;
  argv[4] = NULL;

  return 0;
}

/* --- the tree --- */

void ctui_wm_gh_tree_free(CTUI_WM_GH_TREE *tree) {
  for (int i = 0; i < tree->count; i++) {
    free(tree->e[i].path);
  }

  free(tree->e);
  free(tree->by_path);
  *tree = (CTUI_WM_GH_TREE){0};
}

static int by_path_cmp(const void *a, const void *b) {
  return strcmp(((const CTUI_WM_GH_ENTRY *)a)->path,
                ((const CTUI_WM_GH_ENTRY *)b)->path);
}

/* an entry's place among its directory's: directories first, by name */
typedef struct {
  int i, parent, dir;
  const char *name;
} KEY;

static int key_cmp(const void *a, const void *b) {
  const KEY *x = a;
  const KEY *y = b;

  if (x->parent != y->parent) {
    return x->parent < y->parent ? -1 : 1;
  }

  if (x->dir != y->dir) {
    return y->dir - x->dir;
  }

  int order = strcasecmp(x->name, y->name);
  return order ? order : strcmp(x->name, y->name);
}

/* a directory being walked: its index (-1 the top), how many of its
 * entries were placed, where it was placed */
typedef struct {
  int parent, next, at;
} FRAME;

/* index of path's first len bytes among `entry` (sorted by path), -1 = none */
static int path_find(const CTUI_WM_GH_ENTRY *entry, int count, const char *path,
                     size_t len) {
  int lo = 0;
  int hi = count - 1;

  while (lo <= hi) {
    int mid = lo + (hi - lo) / 2;
    int order = strncmp(path, entry[mid].path, len);

    if (order == 0) {
      order = entry[mid].path[len] ? -1 : 0;
    }

    if (order == 0) {
      return mid;
    }

    if (order < 0) {
      hi = mid - 1;
    }

    else {
      lo = mid + 1;
    }
  }

  return -1;
}

/* `entry` (sorted by path, parents set) into display order: `tree`'s */
static int display_order(CTUI_WM_GH_ENTRY *entry, int total,
                         CTUI_WM_GH_TREE *tree) {
  KEY *keyed = malloc((total ? total : 1) * sizeof *keyed);
  int *first = calloc(total + 2, sizeof *first); /* by parent + 1 */
  int *order = calloc(total ? total : 1, sizeof *order);
  int *newi = calloc(total ? total : 1, sizeof *newi);
  FRAME *st = malloc((total + 1) * sizeof *st);
  CTUI_WM_GH_ENTRY *grown = malloc((total ? total : 1) * sizeof *grown);

  if (!keyed || !first || !order || !newi || !st || !grown) {
    free(keyed);
    free(first);
    free(order);
    free(newi);
    free(st);
    free(grown);

    return -1;
  }

  for (int i = 0; i < total; i++) {
    keyed[i] = (KEY){i, entry[i].parent, entry[i].type == CTUI_WM_GH_DIR,
                     entry[i].path + entry[i].name};
  }

  qsort(keyed, total, sizeof *keyed, key_cmp);
  /* first[parent + 1] .. first[parent + 2]: `parent`'s children in `keyed` */
  for (int i = 0; i < total; i++) {
    first[keyed[i].parent + 2]++;
  }

  for (int parent = 1; parent < total + 2; parent++) {
    first[parent] += first[parent - 1];
  }

  int pos = 0;
  int stack_len = 0;

  st[stack_len++] = (FRAME){-1, 0, -1};
  while (stack_len) {
    int parent = st[stack_len - 1].parent;
    int at = first[parent + 1] + st[stack_len - 1].next;

    if (at < first[parent + 2]) {
      st[stack_len - 1].next++;
      int i = keyed[at].i;

      newi[i] = pos;
      order[pos++] = i;

      if (keyed[at].dir) {
        st[stack_len++] = (FRAME){i, 0, pos - 1};
      }
    }

    else {
      if (st[stack_len - 1].at >= 0) {
        entry[st[stack_len - 1].parent].span = pos - st[stack_len - 1].at - 1;
      }

      stack_len--;
    }
  }

  for (int i = 0; i < total; i++) {
    grown[i] = entry[order[i]];
    grown[i].parent = grown[i].parent >= 0 ? newi[grown[i].parent] : -1;
    order[i] = newi[i]; /* now by_path: sorted index -> display index */
  }

  tree->e = grown;
  tree->by_path = order;
  tree->count = total;
  free(keyed);
  free(first);
  free(newi);
  free(st);

  return 0;
}

/* a path git would take: no empty, "." or ".." parts */
static int path_ok(const char *path) {
  size_t len = path ? strlen(path) : 0;
  return len && path[0] != '/' && path[len - 1] != '/' && !strstr(path, "//") &&
         strcmp(path, ".") && strcmp(path, "..") && strncmp(path, "./", 2) &&
         strncmp(path, "../", 3) && !strstr(path, "/./") &&
         !strstr(path, "/../") &&
         !(len >= 2 && !strcmp(path + len - 2, "/.")) &&
         !(len >= 3 && !strcmp(path + len - 3, "/.."));
}

typedef struct {
  CTUI_WM_GH_ENTRY *e;
  int n, cap;
} LIST;

static void list_free(LIST *list) {
  for (int i = 0; i < list->n; i++) {
    free(list->e[i].path);
  }

  free(list->e);
}

/* tree's items (a git/trees "tree" array) appended to `list`, their paths under
 * dir ("" = the top); one old already has is left out, a new directory is
 * unread if unread. -1 without memory. */
static int items_add(LIST *list, const CTUI_JSON *tree, const char *dir,
                     const CTUI_WM_GH_TREE *old, int unread) {
  for (int i = 0; i < tree->count; i++) {
    const CTUI_JSON *object = &tree->items[i];
    const char *path = ctui_json_str(ctui_json_get(object, "path"), NULL);
    const char *type = ctui_json_str(ctui_json_get(object, "type"), "");
    const char *mode = ctui_json_str(ctui_json_get(object, "mode"), "");
    const char *sha = ctui_json_str(ctui_json_get(object, "sha"), "");

    if (!path_ok(path) || (strcmp(type, "tree") && strcmp(type, "commit") &&
                           strcmp(type, "blob"))) {
      continue;
    }

    char *full = NULL;
    if (asprintf(&full, "%s%s%s", dir, dir[0] ? "/" : "", path) < 0) {
      return -1;
    }

    if (old && ctui_wm_gh_tree_find(old, full) >= 0) {
      free(full);
      continue;
    }

    if (list->n == list->cap) {
      int col_count = list->cap ? 2 * list->cap : 256;
      CTUI_WM_GH_ENTRY *grown = realloc(list->e, col_count * sizeof *grown);

      if (!grown) {
        free(full);
        return -1;
      }

      list->e = grown;
      list->cap = col_count;
    }

    CTUI_WM_GH_ENTRY *x = &list->e[list->n++];
    *x = (CTUI_WM_GH_ENTRY){.path = full, .size = -1};
    x->type = !strcmp(type, "tree")     ? CTUI_WM_GH_DIR
              : !strcmp(type, "commit") ? CTUI_WM_GH_SUB
              : !strcmp(mode, "120000") ? CTUI_WM_GH_LINK
                                        : CTUI_WM_GH_FILE;
    x->unread = x->type == CTUI_WM_GH_DIR && unread;

    if (sha_ok(sha)) {
      memcpy(x->sha, sha, 40);
    }

    if (x->type != CTUI_WM_GH_DIR && x->type != CTUI_WM_GH_SUB) {
      x->size = ctui_json_llong(ctui_json_get(object, "size"), -1);
    }
  }

  return 0;
}

/* `list`'s entries (taken) into `tree`: sorted, each one's directory found, in
 * display order. -1 without memory (`list` freed, `tree` untouched). */
static int finish(LIST *list, CTUI_WM_GH_TREE *tree) {
  CTUI_WM_GH_ENTRY *entry = list->e;
  int count = list->n;

  if (count) {
    qsort(entry, count, sizeof *entry, by_path_cmp);
  }

  /* the same path twice: one kept */
  int kept_count = 0;
  for (int i = 0; i < count; i++) {
    if (kept_count && !strcmp(entry[kept_count - 1].path, entry[i].path)) {
      free(entry[i].path);
    }

    else {
      entry[kept_count++] = entry[i];
    }
  }

  list->n = count = kept_count;
  CTUI_WM_GH_TREE new_tree = {0};

  /* a parent sorts before its children ("a" < "a/b") */
  for (int i = 0; i < count; i++) {
    const char *slash = strrchr(entry[i].path, '/');
    entry[i].name = slash ? (int)(slash - entry[i].path) + 1 : 0;
    entry[i].parent = -1;
    entry[i].depth = 0;

    if (entry[i].name) {
      int found = path_find(entry, i, entry[i].path, (size_t)entry[i].name - 1);
      if (found >= 0 && entry[found].type == CTUI_WM_GH_DIR) {
        entry[i].parent = found;
        entry[i].depth = entry[found].depth + 1;
      }

      else {
        entry[i].name = 0; /* its directory wasn't sent: the whole path shown */
      }
    }

    if (entry[i].type != CTUI_WM_GH_DIR) {
      new_tree.files++;
      new_tree.bytes += entry[i].size > 0 ? entry[i].size : 0;
    }
  }

  if (display_order(entry, count, &new_tree) != 0) {
    list_free(list);
    return -1;
  }

  free(entry); /* the paths are `new_tree`'s now */
  new_tree.truncated = tree->truncated;
  *tree = new_tree;

  return 0;
}

/* `value`'s "tree" array, else NULL with err set */
static const CTUI_JSON *tree_items(const CTUI_JSON *value, char *err,
                                   size_t cap) {
  const CTUI_JSON *tree = ctui_json_get(value, "tree");
  if (value->type != CTUI_JSON_OBJECT || !tree ||
      tree->type != CTUI_JSON_ARRAY) {
    snprintf(err, cap, "not a tree (no \"tree\")");
    return NULL;
  }

  return tree;
}

int ctui_wm_gh_tree_parse(const char *json, CTUI_WM_GH_TREE *gh_tree, char *err,
                          size_t cap) {
  ctui_wm_gh_tree_free(gh_tree);
  CTUI_JSON *value = ctui_json_parse(json, err, cap);

  if (!value) {
    return -1;
  }

  const CTUI_JSON *tree = tree_items(value, err, cap);
  LIST list = {0};

  if (!tree || items_add(&list, tree, "", NULL, 0) != 0) {
    if (tree) {
      snprintf(err, cap, "out of memory");
    }

    list_free(&list);
    ctui_json_free(value);
    return -1;
  }

  gh_tree->truncated = ctui_json_bool(ctui_json_get(value, "truncated"), 0);
  ctui_json_free(value);
  /* cut: git's order walks a directory's entries right after it, so only
   * the directories the last one is in can be missing some */
  char *last =
      gh_tree->truncated && list.n ? strdup(list.e[list.n - 1].path) : NULL;
  int last_dir = list.n && list.e[list.n - 1].type == CTUI_WM_GH_DIR;

  if (finish(&list, gh_tree) != 0) {
    free(last);
    snprintf(err, cap, "out of memory");
    return -1;
  }

  /* the last one itself (a directory: none of it came), then those above */
  for (char *cur = last && last_dir ? last + strlen(last) : NULL; last;
       cur = NULL) {
    if (!cur && !(cur = strrchr(last, '/'))) {
      break;
    }

    *cur = '\0';
    int found = ctui_wm_gh_tree_find(gh_tree, last);

    if (found >= 0) {
      gh_tree->e[found].unread = 1;
    }
  }

  free(last);
  return 0;
}

int ctui_wm_gh_tree_merge(CTUI_WM_GH_TREE *gh_tree, const char *json,
                          const char *dir, char *err, size_t cap) {
  CTUI_JSON *value = ctui_json_parse(json, err, cap);
  if (!value) {
    return -1;
  }

  const CTUI_JSON *tree = tree_items(value, err, cap);
  LIST list = {0};
  int rc = tree ? 0 : -1;

  /* a copy of `gh_tree`'s entries, so a failure leaves `gh_tree` as it was */
  if (tree && gh_tree->count) {
    list.e = malloc(gh_tree->count * sizeof *list.e);
    rc = list.e ? 0 : -1;

    for (int i = 0; rc == 0 && i < gh_tree->count; i++) {
      list.e[i] = gh_tree->e[i];
      if (!(list.e[i].path = strdup(gh_tree->e[i].path))) {
        rc = -1;
      }

      list.n = list.cap = i + 1;
    }
  }

  if (rc == 0 && items_add(&list, tree, dir ? dir : "", gh_tree, 1) != 0) {
    rc = -1;
  }

  ctui_json_free(value);
  CTUI_WM_GH_TREE new_tree = {.truncated = gh_tree->truncated};

  if (rc != 0 || finish(&list, &new_tree) != 0) {
    if (rc != 0) {
      list_free(&list);
    }

    if (tree) {
      snprintf(err, cap, "out of memory");
    }

    return -1;
  }

  ctui_wm_gh_tree_free(gh_tree);
  *gh_tree = new_tree;
  int found = dir && dir[0] ? ctui_wm_gh_tree_find(gh_tree, dir) : -1;

  if (found >= 0) {
    gh_tree->e[found].unread = 0;
  }

  return 0;
}

int ctui_wm_gh_tree_find(const CTUI_WM_GH_TREE *tree, const char *path) {
  size_t len = path ? strlen(path) : 0;
  while (len && path[len - 1] == '/') {
    len--;
  }

  int lo = 0;
  int hi = tree->count - 1;

  while (len && lo <= hi) {
    int mid = lo + (hi - lo) / 2;
    const char *cur = tree->e[tree->by_path[mid]].path;
    int order = strncmp(path, cur, len);

    if (order == 0) {
      order = cur[len] ? -1 : 0;
    }

    if (order == 0) {
      return tree->by_path[mid];
    }

    if (order < 0) {
      hi = mid - 1;
    }

    else {
      lo = mid + 1;
    }
  }

  return -1;
}

/* every word of filter in `text`, any case */
static int words_in(const char *text, const char *filter) {
  for (const char *cur = filter;;) {
    cur += strspn(cur, " ");
    size_t len = strcspn(cur, " ");

    if (!len) {
      return 1;
    }

    char w[256];
    snprintf(w, sizeof w, "%.*s", (int)len, cur);

    if (!strcasestr(text, w)) {
      return 0;
    }

    cur += len;
  }
}

int ctui_wm_gh_tree_rows(const CTUI_WM_GH_TREE *tree, const char *filter,
                         int *rows) {
  int total = 0;
  if (filter && filter[strspn(filter, " ")]) {
    for (int i = 0; i < tree->count; i++) {
      if (tree->e[i].type != CTUI_WM_GH_DIR &&
          words_in(tree->e[i].path, filter)) {
        rows[total++] = i;
      }
    }

    return total;
  }

  for (int i = 0; i < tree->count;) {
    rows[total++] = i;
    i += tree->e[i].type == CTUI_WM_GH_DIR && !tree->e[i].open
             ? 1 + tree->e[i].span
             : 1;
  }

  return total;
}

void ctui_wm_gh_tree_reveal(CTUI_WM_GH_TREE *tree, int i) {
  for (int parent = i >= 0 && i < tree->count ? tree->e[i].parent : -1;
       parent >= 0; parent = tree->e[parent].parent) {
    tree->e[parent].open = 1;
  }
}

static int is_md(const char *name) {
  const char *dot = strrchr(name, '.');
  return dot && (!strcasecmp(dot, ".md") || !strcasecmp(dot, ".markdown") ||
                 !strcasecmp(dot, ".mdown") || !strcasecmp(dot, ".mkd"));
}

int ctui_wm_gh_tree_front(const CTUI_WM_GH_TREE *tree) {
  static const char *const dirs[] = {".github", "", "docs"};
  for (int depth = 0; depth < 3; depth++) {
    int dir = dirs[depth][0] ? ctui_wm_gh_tree_find(tree, dirs[depth]) : -1;
    if (dirs[depth][0] && dir < 0) {
      continue;
    }

    int best = -1;
    int best_rank = 3;

    for (int i = 0; i < tree->count; i++) {
      const CTUI_WM_GH_ENTRY *x = &tree->e[i];
      const char *name = x->path + x->name;

      if (x->parent != dir || x->type == CTUI_WM_GH_DIR ||
          x->type == CTUI_WM_GH_SUB || strncasecmp(name, "readme", 6) ||
          (name[6] && name[6] != '.')) {
        continue;
      }

      int rank = is_md(name) ? 0 : 1;
      if (rank < best_rank) {
        best = i;
        best_rank = rank;
      }
    }

    if (best >= 0) {
      return best;
    }
  }

  int i = ctui_wm_gh_tree_find(tree, "index.md");
  return i >= 0 ? i : ctui_wm_gh_tree_find(tree, "docs/index.md");
}

/* --- links --- */

/* `text` starts with prefix, any case: what follows, else NULL */
static const char *after(const char *text, const char *prefix) {
  size_t len = strlen(prefix);
  return strncasecmp(text, prefix, len) ? NULL : text + len;
}

static int hexval(int ch) {
  return ch >= '0' && ch <= '9'   ? ch - '0'
         : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
         : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                  : -1;
}

/* dir + "/" + rel (up to '?' or '#', %XX decoded) with "." and ".."
 * resolved into out */
static void join(const char *dir, size_t dir_len, const char *rel, char *out,
                 size_t cap) {
  char raw[4096];
  size_t count = 0;

  for (size_t i = 0; i < dir_len && count + 1 < sizeof raw; i++) {
    raw[count++] = dir[i];
  }

  if (count && count + 1 < sizeof raw) {
    raw[count++] = '/';
  }

  for (const char *cur = rel;
       *cur && *cur != '?' && *cur != '#' && count + 1 < sizeof raw; cur++) {
    int hi;
    int lo;

    if (*cur == '%' && (hi = hexval(cur[1])) >= 0 &&
        (lo = hexval(cur[2])) >= 0 && (hi || lo)) {
      raw[count++] = (char)(hi * 16 + lo);
      cur += 2;
    }

    else {
      raw[count++] = *cur;
    }
  }

  raw[count] = '\0';
  size_t off = 0;
  out[0] = '\0';
  char *save = NULL;

  for (char *part = strtok_r(raw, "/", &save); part;
       part = strtok_r(NULL, "/", &save)) {
    size_t len = strlen(part);
    if (!strcmp(part, "..")) {
      while (off && out[off - 1] != '/') {
        off--;
      }

      off = off ? off - 1 : 0; /* the slash before it too */
      out[off] = '\0';
    }

    else if (strcmp(part, ".") && off + len + 2 < cap) {
      if (off) {
        out[off++] = '/';
      }

      memcpy(out + off, part, len);
      off += len;
      out[off] = '\0';
    }
  }
}

/* rest (after "OWNER/REPO") of a github.com URL: 1 with out set if it's a
 * page of the repo's files */
static int github_rest(const char *repo, const char *rest, int raw, char *out,
                       size_t cap) {
  const char *cur = after(rest, repo);
  if (!cur || (*cur && !strchr("/?#", *cur))) {
    return 0;
  }

  if (*cur != '/' || !cur[1] || cur[1] == '?' || cur[1] == '#') {
    out[0] = '\0'; /* the repo's front page */
    return 1;
  }

  cur++;
  if (!raw) {
    const char *query = after(cur, "blob/");
    query = query ? query : after(cur, "tree/");
    query = query ? query : after(cur, "raw/");

    if (!query) {
      return 0; /* issues, pulls, actions, ... */
    }

    cur = query;
  }

  cur += strcspn(cur, "/?#"); /* the ref: one part */
  if (*cur != '/') {
    out[0] = '\0';
    return 1;
  }

  join("", 0, cur + 1, out, cap);
  return 1;
}

int ctui_wm_gh_link(const char *repo, const char *from, const char *url,
                    char *out, size_t cap) {
  out[0] = '\0';
  url += strspn(url, " \t\n");

  if (!url[0] || url[0] == '#') {
    return -1;
  }

  static const char *const hosts[] = {
      "https://github.com/", "http://github.com/", "https://www.github.com/",
      "http://www.github.com/"};
  for (int i = 0; i < 4; i++) {
    const char *rest = after(url, hosts[i]);
    if (rest) {
      return github_rest(repo, rest, 0, out, cap);
    }
  }

  const char *rest = after(url, "https://raw.githubusercontent.com/");
  if (rest) {
    return github_rest(repo, rest, 1, out, cap);
  }

  /* a scheme ("mailto:", "ftp:") or "//host": elsewhere */
  size_t len =
      strspn(url, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
                  "0123456789+.-");
  if ((len && url[len] == ':' && isalpha((unsigned char)url[0])) ||
      !strncmp(url, "//", 2)) {
    return 0;
  }

  if (url[0] == '/') {
    join("", 0, url + 1, out, cap);
    return 1;
  }

  const char *slash = from ? strrchr(from, '/') : NULL;
  if (url[0] == '?') {
    /* the file itself ("?plain=1") */
    snprintf(out, cap, "%s", from ? from : "");
    return 1;
  }

  join(from ? from : "", slash ? (size_t)(slash - from) : 0, url, out, cap);
  return 1;
}

/* `text`'s bytes that a URL's path can't carry as they are, %XX */
static void escape_path(const char *text, char *out, size_t cap,
                        size_t *out_at) {
  for (const unsigned char *bytes = (const unsigned char *)text; *bytes;
       bytes++) {
    if (*out_at + 4 >= cap) {
      break;
    }

    if (isalnum(*bytes) || strchr("-._~/!$&'()*+,;=:@", *bytes)) {
      out[(*out_at)++] = (char)*bytes;
    }

    else {
      *out_at +=
          (size_t)snprintf(out + *out_at, cap - *out_at, "%%%02X", *bytes);
    }
  }

  out[*out_at] = '\0';
}

void ctui_wm_gh_web_url(const char *repo, const char *branch, const char *path,
                        int dir, char *out, size_t cap) {
  size_t written = (size_t)snprintf(out, cap, "https://github.com/%s", repo);
  if (written >= cap || !path || !path[0]) {
    return;
  }

  written += (size_t)snprintf(out + written, cap - written, "/%s/",
                              dir ? "tree" : "blob");
  if (written >= cap) {
    return;
  }

  escape_path(branch && branch[0] ? branch : "HEAD", out, cap, &written);
  if (written + 1 < cap) {
    out[written++] = '/';
    out[written] = '\0';
  }

  escape_path(path, out, cap, &written);
}

int ctui_wm_gh_show_kind(const char *path, const char *data, size_t len) {
  if (memchr(data, '\0', len < 8000 ? len : 8000)) {
    return CTUI_WM_GH_SHOW_BINARY;
  }

  const char *slash = strrchr(path, '/');
  const char *name = slash ? slash + 1 : path;
  const char *dot = strrchr(name, '.');

  if (is_md(name)) {
    return CTUI_WM_GH_SHOW_MD;
  }

  if (!dot || dot == name) {
    /* README, LICENSE, COPYING, NEWS: prose; Makefile, .gitignore: not */
    size_t up = strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZ_-");
    return up >= 4 && !name[up] ? CTUI_WM_GH_SHOW_PROSE : CTUI_WM_GH_SHOW_TEXT;
  }

  static const char *const html[] = {".html", ".htm", ".xhtml"};
  static const char *const prose[] = {".txt",      ".rst", ".adoc",
                                      ".asciidoc", ".org", ".text"};

  for (size_t i = 0; i < sizeof html / sizeof *html; i++) {
    if (!strcasecmp(dot, html[i])) {
      return CTUI_WM_GH_SHOW_HTML;
    }
  }

  for (size_t i = 0; i < sizeof prose / sizeof *prose; i++) {
    if (!strcasecmp(dot, prose[i])) {
      return CTUI_WM_GH_SHOW_PROSE;
    }
  }

  return CTUI_WM_GH_SHOW_TEXT;
}
