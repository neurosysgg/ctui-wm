/* ctui-git's browsing of a GitHub repo: see ghtree.h */
#define _GNU_SOURCE

#include "ghtree.h"

#include "base/json.h"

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
  for (const char *p = repo; *p; p++) {
    if (p != slash && !isalnum((unsigned char)*p) && !strchr("._-", *p)) {
      return 0;
    }
  }
  return 1;
}

static int sha_ok(const char *sha) {
  size_t n = sha ? strspn(sha, "0123456789abcdef") : 0;
  return n >= 40 && !sha[n];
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

void ctui_wm_gh_tree_free(CTUI_WM_GH_TREE *t) {
  for (int i = 0; i < t->count; i++) {
    free(t->e[i].path);
  }
  free(t->e);
  free(t->by_path);
  *t = (CTUI_WM_GH_TREE){0};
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
  const KEY *x = a, *y = b;
  if (x->parent != y->parent) {
    return x->parent < y->parent ? -1 : 1;
  }
  if (x->dir != y->dir) {
    return y->dir - x->dir;
  }
  int c = strcasecmp(x->name, y->name);
  return c ? c : strcmp(x->name, y->name);
}

/* a directory being walked: its index (-1 the top), how many of its
 * entries were placed, where it was placed */
typedef struct {
  int parent, next, at;
} FRAME;

/* index of path's first len bytes among e (sorted by path), -1 = none */
static int path_find(const CTUI_WM_GH_ENTRY *e, int n, const char *path,
                     size_t len) {
  int lo = 0, hi = n - 1;
  while (lo <= hi) {
    int mid = lo + (hi - lo) / 2;
    int c = strncmp(path, e[mid].path, len);
    if (c == 0) {
      c = e[mid].path[len] ? -1 : 0;
    }
    if (c == 0) {
      return mid;
    }
    if (c < 0) {
      hi = mid - 1;
    } else {
      lo = mid + 1;
    }
  }
  return -1;
}

/* e (sorted by path, parents set) into display order: t's */
static int display_order(CTUI_WM_GH_ENTRY *e, int n, CTUI_WM_GH_TREE *t) {
  KEY *k = malloc((n ? n : 1) * sizeof *k);
  int *first = calloc(n + 2, sizeof *first); /* by parent + 1 */
  int *order = calloc(n ? n : 1, sizeof *order);
  int *newi = calloc(n ? n : 1, sizeof *newi);
  FRAME *st = malloc((n + 1) * sizeof *st);
  CTUI_WM_GH_ENTRY *ne = malloc((n ? n : 1) * sizeof *ne);
  if (!k || !first || !order || !newi || !st || !ne) {
    free(k), free(first), free(order), free(newi), free(st), free(ne);
    return -1;
  }
  for (int i = 0; i < n; i++) {
    k[i] = (KEY){i, e[i].parent, e[i].type == CTUI_WM_GH_DIR,
                 e[i].path + e[i].name};
  }
  qsort(k, n, sizeof *k, key_cmp);
  /* first[p + 1] .. first[p + 2]: p's children in k */
  for (int i = 0; i < n; i++) {
    first[k[i].parent + 2]++;
  }
  for (int p = 1; p < n + 2; p++) {
    first[p] += first[p - 1];
  }
  int pos = 0, sp = 0;
  st[sp++] = (FRAME){-1, 0, -1};
  while (sp) {
    int p = st[sp - 1].parent;
    int at = first[p + 1] + st[sp - 1].next;
    if (at < first[p + 2]) {
      st[sp - 1].next++;
      int i = k[at].i;
      newi[i] = pos;
      order[pos++] = i;
      if (k[at].dir) {
        st[sp++] = (FRAME){i, 0, pos - 1};
      }
    } else {
      if (st[sp - 1].at >= 0) {
        e[st[sp - 1].parent].span = pos - st[sp - 1].at - 1;
      }
      sp--;
    }
  }
  for (int i = 0; i < n; i++) {
    ne[i] = e[order[i]];
    ne[i].parent = ne[i].parent >= 0 ? newi[ne[i].parent] : -1;
    order[i] = newi[i]; /* now by_path: sorted index -> display index */
  }
  t->e = ne;
  t->by_path = order;
  t->count = n;
  free(k), free(first), free(newi), free(st);
  return 0;
}

/* a path git would take: no empty, "." or ".." parts */
static int path_ok(const char *path) {
  size_t n = path ? strlen(path) : 0;
  return n && path[0] != '/' && path[n - 1] != '/' && !strstr(path, "//") &&
         strcmp(path, ".") && strcmp(path, "..") && strncmp(path, "./", 2) &&
         strncmp(path, "../", 3) && !strstr(path, "/./") &&
         !strstr(path, "/../") && !(n >= 2 && !strcmp(path + n - 2, "/.")) &&
         !(n >= 3 && !strcmp(path + n - 3, "/.."));
}

typedef struct {
  CTUI_WM_GH_ENTRY *e;
  int n, cap;
} LIST;

static void list_free(LIST *l) {
  for (int i = 0; i < l->n; i++) {
    free(l->e[i].path);
  }
  free(l->e);
}

/* tree's items (a git/trees "tree" array) appended to l, their paths under
 * dir ("" = the top); one old already has is left out, a new directory is
 * unread if unread. -1 without memory. */
static int items_add(LIST *l, const CTUI_WM_JSON *tree, const char *dir,
                     const CTUI_WM_GH_TREE *old, int unread) {
  for (int i = 0; i < tree->count; i++) {
    const CTUI_WM_JSON *o = &tree->items[i];
    const char *path = ctui_wm_json_str(ctui_wm_json_get(o, "path"), NULL);
    const char *type = ctui_wm_json_str(ctui_wm_json_get(o, "type"), "");
    const char *mode = ctui_wm_json_str(ctui_wm_json_get(o, "mode"), "");
    const char *sha = ctui_wm_json_str(ctui_wm_json_get(o, "sha"), "");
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
    if (l->n == l->cap) {
      int nc = l->cap ? 2 * l->cap : 256;
      CTUI_WM_GH_ENTRY *ne = realloc(l->e, nc * sizeof *ne);
      if (!ne) {
        free(full);
        return -1;
      }
      l->e = ne;
      l->cap = nc;
    }
    CTUI_WM_GH_ENTRY *x = &l->e[l->n++];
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
      x->size = ctui_wm_json_llong(ctui_wm_json_get(o, "size"), -1);
    }
  }
  return 0;
}

/* l's entries (taken) into t: sorted, each one's directory found, in
 * display order. -1 without memory (l freed, t untouched). */
static int finish(LIST *l, CTUI_WM_GH_TREE *t) {
  CTUI_WM_GH_ENTRY *e = l->e;
  int n = l->n;
  if (n) {
    qsort(e, n, sizeof *e, by_path_cmp);
  }
  /* the same path twice: one kept */
  int m = 0;
  for (int i = 0; i < n; i++) {
    if (m && !strcmp(e[m - 1].path, e[i].path)) {
      free(e[i].path);
    } else {
      e[m++] = e[i];
    }
  }
  l->n = n = m;
  CTUI_WM_GH_TREE nt = {0};
  /* a parent sorts before its children ("a" < "a/b") */
  for (int i = 0; i < n; i++) {
    const char *slash = strrchr(e[i].path, '/');
    e[i].name = slash ? (int)(slash - e[i].path) + 1 : 0;
    e[i].parent = -1;
    e[i].depth = 0;
    if (e[i].name) {
      int p = path_find(e, i, e[i].path, (size_t)e[i].name - 1);
      if (p >= 0 && e[p].type == CTUI_WM_GH_DIR) {
        e[i].parent = p;
        e[i].depth = e[p].depth + 1;
      } else {
        e[i].name = 0; /* its directory wasn't sent: the whole path shown */
      }
    }
    if (e[i].type != CTUI_WM_GH_DIR) {
      nt.files++;
      nt.bytes += e[i].size > 0 ? e[i].size : 0;
    }
  }
  if (display_order(e, n, &nt) != 0) {
    list_free(l);
    return -1;
  }
  free(e); /* the paths are nt's now */
  nt.truncated = t->truncated;
  *t = nt;
  return 0;
}

/* v's "tree" array, else NULL with err set */
static const CTUI_WM_JSON *tree_items(const CTUI_WM_JSON *v, char *err,
                                      size_t cap) {
  const CTUI_WM_JSON *tree = ctui_wm_json_get(v, "tree");
  if (v->type != CTUI_WM_JSON_OBJECT || !tree ||
      tree->type != CTUI_WM_JSON_ARRAY) {
    snprintf(err, cap, "not a tree (no \"tree\")");
    return NULL;
  }
  return tree;
}

int ctui_wm_gh_tree_parse(const char *json, CTUI_WM_GH_TREE *t, char *err,
                          size_t cap) {
  ctui_wm_gh_tree_free(t);
  CTUI_WM_JSON *v = ctui_wm_json_parse(json, err, cap);
  if (!v) {
    return -1;
  }
  const CTUI_WM_JSON *tree = tree_items(v, err, cap);
  LIST l = {0};
  if (!tree || items_add(&l, tree, "", NULL, 0) != 0) {
    if (tree) {
      snprintf(err, cap, "out of memory");
    }
    list_free(&l);
    ctui_wm_json_free(v);
    return -1;
  }
  t->truncated = ctui_wm_json_bool(ctui_wm_json_get(v, "truncated"), 0);
  ctui_wm_json_free(v);
  /* cut: git's order walks a directory's entries right after it, so only
   * the directories the last one is in can be missing some */
  char *last = t->truncated && l.n ? strdup(l.e[l.n - 1].path) : NULL;
  int last_dir = l.n && l.e[l.n - 1].type == CTUI_WM_GH_DIR;
  if (finish(&l, t) != 0) {
    free(last);
    snprintf(err, cap, "out of memory");
    return -1;
  }
  /* the last one itself (a directory: none of it came), then those above */
  for (char *p = last && last_dir ? last + strlen(last) : NULL; last;
       p = NULL) {
    if (!p && !(p = strrchr(last, '/'))) {
      break;
    }
    *p = '\0';
    int d = ctui_wm_gh_tree_find(t, last);
    if (d >= 0) {
      t->e[d].unread = 1;
    }
  }
  free(last);
  return 0;
}

int ctui_wm_gh_tree_merge(CTUI_WM_GH_TREE *t, const char *json,
                          const char *dir, char *err, size_t cap) {
  CTUI_WM_JSON *v = ctui_wm_json_parse(json, err, cap);
  if (!v) {
    return -1;
  }
  const CTUI_WM_JSON *tree = tree_items(v, err, cap);
  LIST l = {0};
  int rc = tree ? 0 : -1;
  /* a copy of t's entries, so a failure leaves t as it was */
  if (tree && t->count) {
    l.e = malloc(t->count * sizeof *l.e);
    rc = l.e ? 0 : -1;
    for (int i = 0; rc == 0 && i < t->count; i++) {
      l.e[i] = t->e[i];
      if (!(l.e[i].path = strdup(t->e[i].path))) {
        rc = -1;
      }
      l.n = l.cap = i + 1;
    }
  }
  if (rc == 0 && items_add(&l, tree, dir ? dir : "", t, 1) != 0) {
    rc = -1;
  }
  ctui_wm_json_free(v);
  CTUI_WM_GH_TREE nt = {.truncated = t->truncated};
  if (rc != 0 || finish(&l, &nt) != 0) {
    if (rc != 0) {
      list_free(&l);
    }
    if (tree) {
      snprintf(err, cap, "out of memory");
    }
    return -1;
  }
  ctui_wm_gh_tree_free(t);
  *t = nt;
  int d = dir && dir[0] ? ctui_wm_gh_tree_find(t, dir) : -1;
  if (d >= 0) {
    t->e[d].unread = 0;
  }
  return 0;
}

int ctui_wm_gh_tree_find(const CTUI_WM_GH_TREE *t, const char *path) {
  size_t len = path ? strlen(path) : 0;
  while (len && path[len - 1] == '/') {
    len--;
  }
  int lo = 0, hi = t->count - 1;
  while (len && lo <= hi) {
    int mid = lo + (hi - lo) / 2;
    const char *p = t->e[t->by_path[mid]].path;
    int c = strncmp(path, p, len);
    if (c == 0) {
      c = p[len] ? -1 : 0;
    }
    if (c == 0) {
      return t->by_path[mid];
    }
    if (c < 0) {
      hi = mid - 1;
    } else {
      lo = mid + 1;
    }
  }
  return -1;
}

/* every word of filter in s, any case */
static int words_in(const char *s, const char *filter) {
  for (const char *p = filter;;) {
    p += strspn(p, " ");
    size_t n = strcspn(p, " ");
    if (!n) {
      return 1;
    }
    char w[256];
    snprintf(w, sizeof w, "%.*s", (int)n, p);
    if (!strcasestr(s, w)) {
      return 0;
    }
    p += n;
  }
}

int ctui_wm_gh_tree_rows(const CTUI_WM_GH_TREE *t, const char *filter,
                         int *rows) {
  int n = 0;
  if (filter && filter[strspn(filter, " ")]) {
    for (int i = 0; i < t->count; i++) {
      if (t->e[i].type != CTUI_WM_GH_DIR && words_in(t->e[i].path, filter)) {
        rows[n++] = i;
      }
    }
    return n;
  }
  for (int i = 0; i < t->count;) {
    rows[n++] = i;
    i += t->e[i].type == CTUI_WM_GH_DIR && !t->e[i].open ? 1 + t->e[i].span
                                                          : 1;
  }
  return n;
}

void ctui_wm_gh_tree_reveal(CTUI_WM_GH_TREE *t, int i) {
  for (int p = i >= 0 && i < t->count ? t->e[i].parent : -1; p >= 0;
       p = t->e[p].parent) {
    t->e[p].open = 1;
  }
}

static int is_md(const char *name) {
  const char *dot = strrchr(name, '.');
  return dot && (!strcasecmp(dot, ".md") || !strcasecmp(dot, ".markdown") ||
                 !strcasecmp(dot, ".mdown") || !strcasecmp(dot, ".mkd"));
}

int ctui_wm_gh_tree_front(const CTUI_WM_GH_TREE *t) {
  static const char *const dirs[] = {".github", "", "docs"};
  for (int d = 0; d < 3; d++) {
    int dir = dirs[d][0] ? ctui_wm_gh_tree_find(t, dirs[d]) : -1;
    if (dirs[d][0] && dir < 0) {
      continue;
    }
    int best = -1, best_rank = 3;
    for (int i = 0; i < t->count; i++) {
      const CTUI_WM_GH_ENTRY *x = &t->e[i];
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
  int i = ctui_wm_gh_tree_find(t, "index.md");
  return i >= 0 ? i : ctui_wm_gh_tree_find(t, "docs/index.md");
}

/* --- links --- */

/* s starts with prefix, any case: what follows, else NULL */
static const char *after(const char *s, const char *prefix) {
  size_t n = strlen(prefix);
  return strncasecmp(s, prefix, n) ? NULL : s + n;
}

static int hexval(int c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}

/* dir + "/" + rel (up to '?' or '#', %XX decoded) with "." and ".."
 * resolved into out */
static void join(const char *dir, size_t dir_len, const char *rel, char *out,
                 size_t cap) {
  char raw[4096];
  size_t n = 0;
  for (size_t i = 0; i < dir_len && n + 1 < sizeof raw; i++) {
    raw[n++] = dir[i];
  }
  if (n && n + 1 < sizeof raw) {
    raw[n++] = '/';
  }
  for (const char *p = rel; *p && *p != '?' && *p != '#' && n + 1 < sizeof raw;
       p++) {
    int hi, lo;
    if (*p == '%' && (hi = hexval(p[1])) >= 0 && (lo = hexval(p[2])) >= 0 &&
        (hi || lo)) {
      raw[n++] = (char)(hi * 16 + lo);
      p += 2;
    } else {
      raw[n++] = *p;
    }
  }
  raw[n] = '\0';
  size_t o = 0;
  out[0] = '\0';
  char *save = NULL;
  for (char *p = strtok_r(raw, "/", &save); p; p = strtok_r(NULL, "/", &save)) {
    size_t len = strlen(p);
    if (!strcmp(p, "..")) {
      while (o && out[o - 1] != '/') {
        o--;
      }
      o = o ? o - 1 : 0; /* the slash before it too */
      out[o] = '\0';
    } else if (strcmp(p, ".") && o + len + 2 < cap) {
      if (o) {
        out[o++] = '/';
      }
      memcpy(out + o, p, len);
      o += len;
      out[o] = '\0';
    }
  }
}

/* rest (after "OWNER/REPO") of a github.com URL: 1 with out set if it's a
 * page of the repo's files */
static int github_rest(const char *repo, const char *rest, int raw, char *out,
                       size_t cap) {
  const char *p = after(rest, repo);
  if (!p || (*p && !strchr("/?#", *p))) {
    return 0;
  }
  if (*p != '/' || !p[1] || p[1] == '?' || p[1] == '#') {
    out[0] = '\0'; /* the repo's front page */
    return 1;
  }
  p++;
  if (!raw) {
    const char *q = after(p, "blob/");
    q = q ? q : after(p, "tree/");
    q = q ? q : after(p, "raw/");
    if (!q) {
      return 0; /* issues, pulls, actions, ... */
    }
    p = q;
  }
  p += strcspn(p, "/?#"); /* the ref: one part */
  if (*p != '/') {
    out[0] = '\0';
    return 1;
  }
  join("", 0, p + 1, out, cap);
  return 1;
}

int ctui_wm_gh_link(const char *repo, const char *from, const char *url,
                    char *out, size_t cap) {
  out[0] = '\0';
  url += strspn(url, " \t\n");
  if (!url[0] || url[0] == '#') {
    return -1;
  }
  static const char *const hosts[] = {"https://github.com/",
                                      "http://github.com/",
                                      "https://www.github.com/",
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
  size_t s = strspn(url, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
                         "0123456789+.-");
  if ((s && url[s] == ':' && isalpha((unsigned char)url[0])) ||
      !strncmp(url, "//", 2)) {
    return 0;
  }
  if (url[0] == '/') {
    join("", 0, url + 1, out, cap);
    return 1;
  }
  const char *slash = from ? strrchr(from, '/') : NULL;
  if (url[0] == '?') { /* the file itself ("?plain=1") */
    snprintf(out, cap, "%s", from ? from : "");
    return 1;
  }
  join(from ? from : "", slash ? (size_t)(slash - from) : 0, url, out, cap);
  return 1;
}

/* s's bytes that a URL's path can't carry as they are, %XX */
static void escape_path(const char *s, char *out, size_t cap, size_t *o) {
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    if (*o + 4 >= cap) {
      break;
    }
    if (isalnum(*p) || strchr("-._~/!$&'()*+,;=:@", *p)) {
      out[(*o)++] = (char)*p;
    } else {
      *o += (size_t)snprintf(out + *o, cap - *o, "%%%02X", *p);
    }
  }
  out[*o] = '\0';
}

void ctui_wm_gh_web_url(const char *repo, const char *branch, const char *path,
                        int dir, char *out, size_t cap) {
  size_t o = (size_t)snprintf(out, cap, "https://github.com/%s", repo);
  if (o >= cap || !path || !path[0]) {
    return;
  }
  o += (size_t)snprintf(out + o, cap - o, "/%s/", dir ? "tree" : "blob");
  if (o >= cap) {
    return;
  }
  escape_path(branch && branch[0] ? branch : "HEAD", out, cap, &o);
  if (o + 1 < cap) {
    out[o++] = '/';
    out[o] = '\0';
  }
  escape_path(path, out, cap, &o);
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
  static const char *const prose[] = {".txt", ".rst", ".adoc", ".asciidoc",
                                      ".org", ".text"};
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
