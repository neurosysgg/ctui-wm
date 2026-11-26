/* strdup/strcasecmp/dirent/faccessat are POSIX, not C11; strcasestr GNU */
#define _GNU_SOURCE

#include "launcher/launcher.h"

#include "base/fileread.h"
#include "ctui.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/* score tiers (x1000), the history's weight fits below one step */
enum {
  TIER_APP_PREFIX = 60,
  TIER_EXEC_EXACT = 55,
  TIER_LINE = 50,
  TIER_APP_WORD = 45,
  TIER_DIR = 40, /* a recent folder's last part starting with it */
  TIER_EXEC = 30,
  TIER_APP_SUBSTR = 20,
  TIER_DIR_SUBSTR = 15, /* ... containing it */
  TIER_APP_OTHER = 10,
};
#define CTUI_WM_LAUNCHER_EXECS 50
#define CTUI_WM_LAUNCHER_DIRS 20 /* the best recent folders looked at */

void ctui_wm_launcher_init(CTUI_WM_LAUNCHER *l) {
  *l = (CTUI_WM_LAUNCHER){.hist_max = 200, .presel = -1};
  l->home = getenv("HOME");
  if (!l->home) {
    l->home = "/";
  }
}

static void cands_clear(CTUI_WM_LAUNCHER *l) {
  for (int i = 0; i < l->cand_count; i++) {
    free(l->cands[i].label);
    free(l->cands[i].detail);
    free(l->cands[i].insert);
  }
  l->cand_count = 0;
}

static void hist_clear(CTUI_WM_LAUNCHER *l) {
  for (int i = 0; i < l->hist_count; i++) {
    free(l->hist[i].key);
  }
  l->hist_count = 0;
}

void ctui_wm_launcher_free(CTUI_WM_LAUNCHER *l) {
  cands_clear(l);
  free(l->cands);
  hist_clear(l);
  free(l->hist);
  for (int i = 0; i < l->exec_count; i++) {
    free(l->execs[i]);
  }
  free(l->execs);
  ctui_wm_apps_free(&l->apps);
  ctui_wm_sites_free(&l->sites);
  ctui_wm_dirs_free(&l->dirs);
  *l = (CTUI_WM_LAUNCHER){0};
}

/* --- $PATH --- */

static int by_str(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

void ctui_wm_launcher_scan_path(CTUI_WM_LAUNCHER *l, const char *path_env) {
  for (int i = 0; i < l->exec_count; i++) {
    free(l->execs[i]);
  }
  l->exec_count = 0;
  int cap = 0;
  if (!path_env) {
    path_env = getenv("PATH");
  }
  char dir[4096];
  for (const char *p = path_env ? path_env : ""; *p;) {
    size_t len = strcspn(p, ":");
    snprintf(dir, sizeof dir, "%.*s", (int)len, p);
    p += len;
    p += *p == ':';
    DIR *d = len ? opendir(dir) : NULL;
    if (!d) {
      continue;
    }
    int fd = dirfd(d);
    struct dirent *e;
    while (fd >= 0 && (e = readdir(d))) {
      if (e->d_name[0] == '.' || e->d_type == DT_DIR) {
        continue;
      }
      struct stat st;
      if (faccessat(fd, e->d_name, X_OK, 0) != 0 ||
          (e->d_type != DT_REG &&
           (fstatat(fd, e->d_name, &st, 0) != 0 || !S_ISREG(st.st_mode)))) {
        continue;
      }
      if (l->exec_count == cap) {
        cap = cap ? cap * 2 : 1024;
        l->execs = realloc(l->execs, (size_t)cap * sizeof *l->execs);
      }
      l->execs[l->exec_count++] = strdup(e->d_name);
    }
    closedir(d);
  }
  if (l->exec_count) {
    qsort(l->execs, (size_t)l->exec_count, sizeof *l->execs, by_str);
  }
  int k = 0;
  for (int i = 0; i < l->exec_count; i++) {
    if (k && strcmp(l->execs[k - 1], l->execs[i]) == 0) {
      free(l->execs[i]);
    } else {
      l->execs[k++] = l->execs[i];
    }
  }
  l->exec_count = k;
  ctui_logf(E_INF, "[CTUI_WM:LAUNCHER] - %d executables on $PATH @ tick %d\n",
            k, ctui_tick_advance());
}

/* --- escaping --- */

/* whether s has a control byte: no escaping keeps one from reaching the
 * completion zsh's line editor as a keystroke (\r accepts the line, ^B
 * moves back over the escapes, \t completes), so a candidate with one --
 * a file name, say -- isn't offered at all */
static int has_control(const char *s) {
  for (; *s; s++) {
    if ((unsigned char)*s < 0x20 || *s == 0x7f) {
      return 1;
    }
  }
  return 0;
}

void ctui_wm_launcher_escape(const char *s, char *out, size_t cap) {
  size_t n = 0;
  for (const char *p = s; *p && n + 2 < cap; p++) {
    if (strchr(" \t\n\\'\"`$&;|<>()*?[]#!{}", *p) || (*p == '~' && p != s)) {
      out[n++] = '\\';
    }
    out[n++] = *p;
  }
  out[n] = '\0';
}

void ctui_wm_launcher_unescape(const char *s, char *out, size_t cap) {
  size_t n = 0;
  for (const char *p = s; *p && n + 1 < cap; p++) {
    if (*p == '\\' && p[1]) {
      p++;
    }
    out[n++] = *p;
  }
  out[n] = '\0';
}

/* --- the history --- */

static int hist_find(const CTUI_WM_LAUNCHER *l, int app, const char *key) {
  for (int i = 0; i < l->hist_count; i++) {
    if (l->hist[i].app == app && strcmp(l->hist[i].key, key) == 0) {
      return i;
    }
  }
  return -1;
}

/* launches, weighted by how recent the last one was: 0..999 */
static int hist_weight(const CTUI_WM_HIST *h, long now) {
  long age = now - h->last;
  int w = age < 86400 ? 8 : age < 7 * 86400 ? 4 : age < 30 * 86400 ? 2 : 1;
  long s = (long)h->count * w * 5;
  return s > 999 ? 999 : (int)s;
}

static int frecency(const CTUI_WM_LAUNCHER *l, int app, const char *key) {
  int i = hist_find(l, app, key);
  return i >= 0 ? hist_weight(&l->hist[i], l->now) : 0;
}

void ctui_wm_launcher_hist_add(CTUI_WM_LAUNCHER *l, int app, const char *key,
                               long now) {
  int i = hist_find(l, app, key);
  if (i < 0) {
    if (l->hist_count >= l->hist_max && l->hist_count > 0) {
      /* evict the weakest (then the oldest) */
      int worst = 0;
      for (int k = 1; k < l->hist_count; k++) {
        int a = hist_weight(&l->hist[k], now);
        int b = hist_weight(&l->hist[worst], now);
        if (a < b || (a == b && l->hist[k].last < l->hist[worst].last)) {
          worst = k;
        }
      }
      free(l->hist[worst].key);
      l->hist[worst] = l->hist[--l->hist_count];
    }
    if (l->hist_count == l->hist_cap) {
      l->hist_cap = l->hist_cap ? l->hist_cap * 2 : 32;
      l->hist = realloc(l->hist, (size_t)l->hist_cap * sizeof *l->hist);
    }
    i = l->hist_count++;
    l->hist[i] = (CTUI_WM_HIST){.key = strdup(key), .app = app};
  }
  l->hist[i].count++;
  l->hist[i].last = now;
}

void ctui_wm_launcher_hist_json(const CTUI_WM_LAUNCHER *l, CTUI_BUF *out) {
  ctui_buf_add(out, "{\"history\":[", 12);
  for (int i = 0; i < l->hist_count; i++) {
    const CTUI_WM_HIST *h = &l->hist[i];
    ctui_buf_add(out, i ? ",{\"key\":" : "{\"key\":", i ? 8 : 7);
    ctui_json_quote(out, h->key);
    ctui_buf_printf(out, ",\"app\":%s,\"count\":%d,\"last\":%ld}",
                    h->app ? "true" : "false", h->count, h->last);
  }
  ctui_buf_add(out, "]}", 2);
}

int ctui_wm_launcher_hist_load(CTUI_WM_LAUNCHER *l, const CTUI_JSON *obj) {
  const CTUI_JSON *arr = ctui_json_get(obj, "history");
  if (!arr || arr->type != CTUI_JSON_ARRAY) {
    return 0;
  }
  hist_clear(l);
  for (int i = 0; i < arr->count && l->hist_count < l->hist_max; i++) {
    const CTUI_JSON *h = &arr->items[i];
    const char *key = ctui_json_str(ctui_json_get(h, "key"), NULL);
    int count = ctui_json_int(ctui_json_get(h, "count"), 0);
    if (!key || !*key || count < 1) {
      continue;
    }
    if (l->hist_count == l->hist_cap) {
      l->hist_cap = l->hist_cap ? l->hist_cap * 2 : 32;
      l->hist = realloc(l->hist, (size_t)l->hist_cap * sizeof *l->hist);
    }
    l->hist[l->hist_count++] = (CTUI_WM_HIST){
        .key = strdup(key),
        .app = ctui_json_bool(ctui_json_get(h, "app"), 0),
        .count = count,
        .last = (long)ctui_json_llong(ctui_json_get(h, "last"), 0)};
  }
  return 1;
}

int ctui_wm_launcher_hist_read(CTUI_WM_LAUNCHER *l, const char *path) {
  char *text = ctui_wm_file_read(path, NULL);
  if (!text) {
    return 0;
  }
  char err[128];
  CTUI_JSON *doc = text[0] ? ctui_json_parse(text, err, sizeof err) : NULL;
  free(text);
  int ok = doc && ctui_wm_launcher_hist_load(l, doc);
  ctui_json_free(doc);
  if (!ok) {
    ctui_logf(E_WRN,
              "[CTUI_WM:LAUNCHER] - %s unreadable, history starts "
              "empty\n",
              path);
    return -1;
  }
  return 0;
}

int ctui_wm_launcher_hist_write(const CTUI_WM_LAUNCHER *l, const char *path) {
  char tmp[4096 + 8];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  FILE *f = fopen(tmp, "wb");
  if (!f) {
    return -1;
  }
  CTUI_BUF b = {0};
  ctui_wm_launcher_hist_json(l, &b);
  int ok = fwrite(b.s, 1, b.len, f) == b.len && fputc('\n', f) != EOF;
  free(b.s);
  ok = fclose(f) == 0 && ok;
  if (!ok || rename(tmp, path) != 0) {
    unlink(tmp);
    return -1;
  }
  return 0;
}

/* --- searches (sites.h) --- */

static int by_name(const void *key, const void *elem) {
  return strcmp(key, *(char *const *)elem);
}

/* name[0..len) is a $PATH executable */
static int is_exec(const CTUI_WM_LAUNCHER *l, const char *name, size_t len) {
  char n[256];
  if (len >= sizeof n || !l->exec_count) {
    return 0;
  }
  memcpy(n, name, len);
  n[len] = '\0';
  return bsearch(n, l->execs, (size_t)l->exec_count, sizeof *l->execs,
                 by_name) != NULL;
}

int ctui_wm_launcher_search(const CTUI_WM_LAUNCHER *l, const char *line,
                            const CTUI_WM_SITE **site, char *url,
                            size_t url_cap, char *canon, size_t canon_cap) {
  while (*line == ' ' || *line == '\t') {
    line++;
  }
  const CTUI_WM_SITE *e;
  const char *q;
  int strength = 2;
  if (line[0] == '?' && (!line[1] || line[1] == ' ' || line[1] == '\t')) {
    e = ctui_wm_sites_default(&l->sites);
    q = line + 1;
  } else {
    int bang = line[0] == '!';
    const char *k = line + bang;
    size_t klen = strcspn(k, " \t");
    if (!klen || (!bang && !k[klen])) {
      return 0; /* still the first word: a command's name, maybe */
    }
    e = ctui_wm_sites_find(&l->sites, k, klen);
    q = k + klen;
    if (!bang && e && is_exec(l, k, klen)) {
      strength = 1;
    }
  }
  if (!e) {
    return 0;
  }
  while (*q == ' ' || *q == '\t') {
    q++;
  }
  size_t qlen = strlen(q);
  while (qlen > 0 && (q[qlen - 1] == ' ' || q[qlen - 1] == '\t')) {
    qlen--;
  }
  char query[2048];
  snprintf(query, sizeof query, "%.*s", (int)qlen, q);
  if (ctui_wm_sites_url(e, query, url, url_cap) != 0) {
    return 0;
  }
  int def = e == ctui_wm_sites_default(&l->sites) && line[0] == '?';
  snprintf(canon, canon_cap, "%s%s%s%s", def ? "?" : "!", def ? "" : e->key,
           *query ? " " : "", query);
  if (site) {
    *site = e;
  }
  return strength;
}

/* --- completion --- */

static void cand_add(CTUI_WM_LAUNCHER *l, CTUI_WM_CAND c, const char *label,
                     const char *detail, const char *insert) {
  if (l->cand_count >= CTUI_WM_LAUNCHER_MAX) {
    return;
  }
  if (!l->cands) {
    l->cands = malloc(CTUI_WM_LAUNCHER_MAX * sizeof *l->cands);
  }
  c.label = strdup(label);
  c.detail = strdup(detail);
  c.insert = strdup(insert);
  l->cands[l->cand_count++] = c;
}

static int by_score(const void *pa, const void *pb) {
  const CTUI_WM_CAND *a = pa, *b = pb;
  if (a->score != b->score) {
    return b->score - a->score;
  }
  int c = strcasecmp(a->label, b->label);
  c = c ? c : strcmp(a->label, b->label);
  /* two apps of one name: a total order (qsort isn't stable) */
  c = c ? c : (a->kind > b->kind) - (a->kind < b->kind);
  c = c ? c : strcmp(a->insert ? a->insert : "", b->insert ? b->insert : "");
  return c ? c : (a->app > b->app) - (a->app < b->app);
}

static int has_prefix_ci(const char *s, const char *prefix) {
  return strncasecmp(s, prefix, strlen(prefix)) == 0;
}

/* ASCII-case-insensitive substring */
static int contains_ci(const char *s, const char *needle) {
  size_t n = strlen(needle);
  for (; *s; s++) {
    if (strncasecmp(s, needle, n) == 0) {
      return 1;
    }
  }
  return n == 0;
}

/* a word of s (after a space, - _ . or /) starts with q */
static int word_prefix_ci(const char *s, const char *q) {
  for (const char *p = s; *p; p++) {
    if ((p == s || strchr(" -_./", p[-1])) && has_prefix_ci(p, q)) {
      return 1;
    }
  }
  return 0;
}

/* the recent folders whose last part starts with q (or has it), as paths
 * home-relative like the paths typed after ~ */
static void add_dirs(CTUI_WM_LAUNCHER *l, const char *q) {
  size_t n = strlen(q), hn = strlen(l->home);
  for (int i = 0; i < l->dirs.count && i < CTUI_WM_LAUNCHER_DIRS; i++) {
    const char *path = l->dirs.d[i].path;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    int tier = strncasecmp(base, q, n) == 0 ? TIER_DIR
               : strcasestr(base, q)        ? TIER_DIR_SUBSTR
                                            : 0;
    if (!tier) {
      continue;
    }
    char shown[4096], insert[4200];
    if (hn > 1 && strncmp(path, l->home, hn) == 0 && path[hn] == '/') {
      snprintf(shown, sizeof shown, "~%s", path + hn);
    } else {
      snprintf(shown, sizeof shown, "%s", path);
    }
    ctui_wm_launcher_escape(shown, insert, sizeof insert - 1);
    strcat(insert, "/");
    cand_add(l,
             (CTUI_WM_CAND){.kind = CTUI_WM_CAND_PATH,
                            .is_dir = 1,
                            .score = tier * 1000 + ctui_wm_dirs_weight(
                                                       &l->dirs.d[i], l->now)},
             shown, "recent folder", insert);
  }
}

static int app_tier(const CTUI_WM_APP *a, const char *q) {
  char base[256];
  size_t n = strcspn(a->exec, " \t");
  snprintf(base, sizeof base, "%.*s", (int)n, a->exec);
  const char *slash = strrchr(base, '/');
  const char *prog = slash ? slash + 1 : base;
  if (has_prefix_ci(a->name, q)) {
    return TIER_APP_PREFIX;
  }
  if (word_prefix_ci(a->name, q) || has_prefix_ci(prog, q)) {
    return TIER_APP_WORD;
  }
  if (contains_ci(a->name, q)) {
    return TIER_APP_SUBSTR;
  }
  if (contains_ci(a->generic, q) || contains_ci(a->keywords, q) ||
      contains_ci(a->id, q)) {
    return TIER_APP_OTHER;
  }
  return 0;
}

static void add_app(CTUI_WM_LAUNCHER *l, int i, int score) {
  const CTUI_WM_APP *a = &l->apps.apps[i];
  const char *detail = *a->generic   ? a->generic
                       : a->terminal ? "terminal app"
                                     : "app";
  cand_add(l,
           (CTUI_WM_CAND){.kind = CTUI_WM_CAND_APP, .app = i, .score = score},
           a->name, detail, a->name);
}

/* completes word (as typed, escapes and all) as a path; line_before is the
 * input in front of it */
static void complete_path(CTUI_WM_LAUNCHER *l, const char *line_before,
                          const char *word, int arg_mode) {
  const char *slash = strrchr(word, '/');
  size_t dir_len = slash ? (size_t)(slash - word) + 1 : 0;
  char typed_dir[4096], dir_raw[4096], dir[4096 * 2], name[1024];
  snprintf(typed_dir, sizeof typed_dir, "%.*s", (int)dir_len, word);
  ctui_wm_launcher_unescape(typed_dir, dir_raw, sizeof dir_raw);
  ctui_wm_launcher_unescape(word + dir_len, name, sizeof name);
  if (strcmp(word, "~") == 0) {
    /* "~" alone completes to the home dir itself */
    char insert[4096];
    snprintf(insert, sizeof insert, "%s~/", line_before);
    cand_add(l, (CTUI_WM_CAND){.kind = CTUI_WM_CAND_PATH, .is_dir = 1}, "~/",
             "dir", insert);
    return;
  }
  if (dir_raw[0] == '~' && (dir_raw[1] == '/' || !dir_raw[1])) {
    snprintf(dir, sizeof dir, "%s%s", l->home, dir_raw + 1);
  } else if (dir_raw[0] == '/') {
    snprintf(dir, sizeof dir, "%s", dir_raw);
  } else {
    snprintf(dir, sizeof dir, "%s/%s", l->home, dir_raw);
  }
  DIR *d = opendir(dir);
  if (!d) {
    return;
  }
  int first = l->cand_count, exact_case = 0;
  size_t nlen = strlen(name);
  int fd = dirfd(d);
  struct dirent *e;
  while (fd >= 0 && (e = readdir(d))) {
    const char *n = e->d_name;
    if (strcmp(n, ".") == 0 || strcmp(n, "..") == 0 ||
        (n[0] == '.' && name[0] != '.') || strncasecmp(n, name, nlen) != 0 ||
        has_control(n)) {
      continue;
    }
    struct stat st;
    if (fstatat(fd, n, &st, 0) != 0) {
      continue;
    }
    int is_dir = S_ISDIR(st.st_mode);
    int is_exec = !is_dir && faccessat(fd, n, X_OK, 0) == 0;
    int exact = strncmp(n, name, nlen) == 0;
    exact_case |= exact;
    char esc[2048], insert[8192], label[1100];
    ctui_wm_launcher_escape(n, esc, sizeof esc);
    snprintf(insert, sizeof insert, "%s%s%s%s", line_before, typed_dir, esc,
             is_dir     ? "/"
             : arg_mode ? " "
                        : "");
    snprintf(label, sizeof label, "%s%s", n, is_dir ? "/" : "");
    cand_add(l,
             (CTUI_WM_CAND){.kind = CTUI_WM_CAND_PATH,
                            .is_dir = is_dir,
                            .is_exec = is_exec,
                            .score = exact},
             label,
             is_dir    ? "dir"
             : is_exec ? "executable"
                       : "file",
             insert);
  }
  closedir(d);
  /* the exact-case matches, if any; the others only when there are none */
  if (exact_case) {
    int k = first;
    for (int i = first; i < l->cand_count; i++) {
      if (l->cands[i].score) {
        l->cands[k++] = l->cands[i];
      } else {
        free(l->cands[i].label);
        free(l->cands[i].detail);
        free(l->cands[i].insert);
      }
    }
    l->cand_count = k;
  }
  for (int i = first; i < l->cand_count; i++) {
    l->cands[i].score = 0;
  }
}

/* the start of the last word: after the last unescaped space/tab, -1 if
 * there's none (after leading blanks) */
static int last_word(const char *s) {
  int at = -1, seen = 0;
  for (int i = 0; s[i]; i++) {
    if (s[i] == '\\' && s[i + 1]) {
      i++;
      seen = 1;
    } else if (s[i] == ' ' || s[i] == '\t') {
      if (seen) {
        at = i + 1;
      }
    } else {
      seen = 1;
    }
  }
  return at;
}

int ctui_wm_launcher_arg_start(const char *input) {
  while (*input == ' ' || *input == '\t') {
    input++;
  }
  return last_word(input);
}

/* input as a search, the candidate in front (preselected when it's
 * surely one): its strength (ctui_wm_launcher_search()) */
static int add_search(CTUI_WM_LAUNCHER *l, const char *input) {
  const CTUI_WM_SITE *e;
  char url[4096], canon[2200];
  int strength = ctui_wm_launcher_search(l, input, &e, url, sizeof url, canon,
                                         sizeof canon);
  if (!strength) {
    return 0;
  }
  const char *q = strchr(canon, ' ');
  char label[2400];
  snprintf(label, sizeof label, "%s%s%s", e->name, q ? ":" : "", q ? q : "");
  cand_add(l, (CTUI_WM_CAND){.kind = CTUI_WM_CAND_SITE}, label,
           strength == 2 ? "search"
                         : "search (\xe2\x8f\x8e alone runs the command)",
           input);
  if (strength == 2) {
    l->presel = l->cand_count - 1;
  }
  return strength;
}

/* the first word, `!` + a key's start: the sites it may be */
static void add_bangs(CTUI_WM_LAUNCHER *l, const char *k) {
  size_t n = strlen(k);
  for (int i = 0; i < l->sites.n; i++) {
    const CTUI_WM_SITE *e = &l->sites.sites[i];
    int match = strncasecmp(e->key, k, n) == 0;
    for (int a = 0; !match && a < e->naliases; a++) {
      match = strncasecmp(e->aliases[a], k, n) == 0;
    }
    if (!match || ctui_wm_sites_find(&l->sites, e->key, strlen(e->key)) != e) {
      continue;
    }
    char label[300], detail[300], insert[300];
    snprintf(label, sizeof label, "!%s", e->key);
    snprintf(detail, sizeof detail, "search %s", e->name);
    snprintf(insert, sizeof insert, "!%s ", e->key);
    cand_add(l,
             (CTUI_WM_CAND){.kind = CTUI_WM_CAND_SITE,
                            .score = strcasecmp(e->key, k) == 0},
             label, detail, insert);
  }
}

/* a bare word that is a site's key: its search, offered */
static void add_key(CTUI_WM_LAUNCHER *l, const char *k) {
  const CTUI_WM_SITE *e = ctui_wm_sites_find(&l->sites, k, strlen(k));
  if (!e) {
    return;
  }
  char detail[300], insert[300];
  snprintf(detail, sizeof detail, "search %s", e->name);
  snprintf(insert, sizeof insert, "%s%s ", is_exec(l, k, strlen(k)) ? "!" : "",
           k);
  cand_add(l,
           (CTUI_WM_CAND){.kind = CTUI_WM_CAND_SITE, .score = TIER_EXEC * 1000},
           k, detail, insert);
}

/* the history line key for input: as it is, or a search kept as `!KEY
 * ...` typed without the `!` */
static int hist_match(const char *key, const char *input) {
  size_t n = strlen(input);
  if (strcmp(key, input) == 0) {
    return 0;
  }
  return strncmp(key, input, n) == 0 ||
         (key[0] == '!' && strncmp(key + 1, input, n) == 0 &&
          strcmp(key + 1, input) != 0);
}

void ctui_wm_launcher_complete(CTUI_WM_LAUNCHER *l, const char *input) {
  cands_clear(l);
  l->presel = -1;
  while (*input == ' ' || *input == '\t') {
    input++;
  }
  int word = last_word(input);
  l->arg_mode = word >= 0;
  int first = l->cand_count;

  if (l->arg_mode) {
    char before[4096];
    snprintf(before, sizeof before, "%.*s", word, input);
    int search = add_search(l, input);
    first = l->cand_count;
    if (input[word] && !l->zsh && search != 2) {
      complete_path(l, before, input + word, 1);
      if (l->cand_count > first) { /* cands may still be NULL */
        qsort(l->cands + first, (size_t)(l->cand_count - first),
              sizeof *l->cands, by_score);
      }
    }
    first = l->cand_count;
    for (int i = 0; i < l->hist_count; i++) {
      const CTUI_WM_HIST *h = &l->hist[i];
      if (!h->app && hist_match(h->key, input)) {
        cand_add(l,
                 (CTUI_WM_CAND){.kind = CTUI_WM_CAND_LINE,
                                .score = hist_weight(h, l->now)},
                 h->key, "history", h->key);
      }
    }
  } else if (!*input) {
    for (int i = 0; i < l->hist_count; i++) {
      const CTUI_WM_HIST *h = &l->hist[i];
      int score = 1000 + hist_weight(h, l->now);
      if (!h->app) {
        cand_add(l, (CTUI_WM_CAND){.kind = CTUI_WM_CAND_LINE, .score = score},
                 h->key, "history", h->key);
        continue;
      }
      const CTUI_WM_APP *a = ctui_wm_apps_find(&l->apps, h->key);
      if (a) {
        add_app(l, (int)(a - l->apps.apps), score);
      }
    }
  } else if (strchr("/~.", input[0])) {
    complete_path(l, "", input, 0);
  } else if (input[0] == '!') {
    add_bangs(l, input + 1);
  } else if (strcmp(input, "?") == 0) {
    const CTUI_WM_SITE *e = ctui_wm_sites_default(&l->sites);
    if (e) {
      char detail[300];
      snprintf(detail, sizeof detail, "search %s", e->name);
      cand_add(l, (CTUI_WM_CAND){.kind = CTUI_WM_CAND_SITE}, "?", detail, "? ");
    }
  } else {
    for (int i = 0; i < l->apps.count; i++) {
      const CTUI_WM_APP *a = &l->apps.apps[i];
      int tier = a->hidden ? 0 : app_tier(a, input);
      if (tier) {
        add_app(l, i, tier * 1000 + frecency(l, 1, a->id));
      }
    }
    add_dirs(l, input);
    int lines = l->cand_count;
    for (int i = 0; i < l->hist_count; i++) {
      const CTUI_WM_HIST *h = &l->hist[i];
      if (!h->app && strncmp(h->key, input, strlen(input)) == 0) {
        cand_add(
            l,
            (CTUI_WM_CAND){.kind = CTUI_WM_CAND_LINE,
                           .score = TIER_LINE * 1000 + hist_weight(h, l->now)},
            h->key, "history", h->key);
      }
    }
    int execs = 0;
    size_t n = strlen(input);
    for (int i = 0; i < l->exec_count && execs < CTUI_WM_LAUNCHER_EXECS; i++) {
      const char *x = l->execs[i];
      if (strncmp(x, input, n) != 0) {
        continue;
      }
      int dup = 0;
      for (int k = lines; k < l->cand_count && !dup; k++) {
        dup = strcmp(l->cands[k].insert, x) == 0;
      }
      if (!dup) {
        char insert[1024];
        snprintf(insert, sizeof insert, "%s ", x);
        cand_add(l,
                 (CTUI_WM_CAND){.kind = CTUI_WM_CAND_EXEC,
                                .score = (x[n] ? TIER_EXEC : TIER_EXEC_EXACT) *
                                         1000},
                 x, "command", insert);
        execs++;
      }
    }
    add_key(l, input);
  }
  if (l->cand_count > first) { /* cands may still be NULL */
    qsort(l->cands + first, (size_t)(l->cand_count - first), sizeof *l->cands,
          by_score);
  }
}

/* --- Tier 2: zsh's matches --- */

/* splits s at tabs into at most n fields (in place); returns how many */
static int split_tabs(char *s, char **f, int n) {
  int k = 0;
  while (k < n) {
    f[k++] = s;
    char *t = strchr(s, '\t');
    if (!t) {
      break;
    }
    *t = '\0';
    s = t + 1;
  }
  return k;
}

typedef struct {
  CTUI_WM_CAND c;
  int group, seq, sorted;
  int has_desc; /* detail is zsh's description */
} ZSH_CAND;

static int by_insert(const void *pa, const void *pb) {
  const ZSH_CAND *a = pa, *b = pb;
  int c = strcmp(a->c.insert, b->c.insert);
  return c ? c : a->seq - b->seq;
}

static int by_group(const void *pa, const void *pb) {
  const ZSH_CAND *a = pa, *b = pb;
  if (a->group != b->group) {
    return a->group - b->group;
  }
  if (a->sorted) {
    int c = strcasecmp(a->c.label, b->c.label);
    if (c || (c = strcmp(a->c.label, b->c.label))) {
      return c;
    }
  }
  return a->seq - b->seq;
}

void ctui_wm_launcher_add_zsh(CTUI_WM_LAUNCHER *l, const char *input,
                              const char *rows) {
  while (*input == ' ' || *input == '\t') {
    input++;
  }
  int word = last_word(input);
  if (word < 0 || !rows) {
    return;
  }
  char *copy = strdup(rows);
  char groups[32][128];
  int group_count = 0, count = 0, cap = 64;
  ZSH_CAND *zc = malloc((size_t)cap * sizeof *zc);
  for (char *row = copy, *next; row && *row; row = next) {
    next = strchr(row, '\n');
    if (next) {
      *next++ = '\0';
    }
    /* group sorted iprefix prefix match suffix flags description */
    char *f[8];
    if (split_tabs(row, f, 8) < 8 || !f[4][0]) {
      continue;
    }
    const char *flags = f[6], *S = strstr(flags, "S=");
    int quoted = strchr(flags, 'Q') && (!S || strchr(flags, 'Q') < S);
    int is_dir = strchr(flags, 'd') && (!S || strchr(flags, 'd') < S);
    int is_exec = strchr(flags, 'x') && (!S || strchr(flags, 'x') < S);
    int is_file = strchr(flags, 'f') && (!S || strchr(flags, 'f') < S);

    char esc[3][2048], raw[2048], insert[8192], label[2200];
    if (quoted) {
      snprintf(esc[0], sizeof esc[0], "%s", f[3]);
      snprintf(esc[1], sizeof esc[1], "%s", f[4]);
      snprintf(esc[2], sizeof esc[2], "%s", f[5]);
      ctui_wm_launcher_unescape(f[4], raw, sizeof raw);
    } else {
      ctui_wm_launcher_escape(f[3], esc[0], sizeof esc[0]);
      ctui_wm_launcher_escape(f[4], esc[1], sizeof esc[1]);
      ctui_wm_launcher_escape(f[5], esc[2], sizeof esc[2]);
      snprintf(raw, sizeof raw, "%s", f[4]);
    }
    if (has_control(f[2]) || has_control(esc[0]) || has_control(esc[1]) ||
        has_control(esc[2])) {
      continue;
    }
    size_t hl = strlen(esc[1]);
    const char *tail = S                                       ? S + 2
                       : is_dir && hl && esc[1][hl - 1] == '/' ? ""
                       : is_dir                                ? "/"
                                                               : " ";
    snprintf(insert, sizeof insert, "%.*s%s%s%s%s%s", word, input, f[2], esc[0],
             esc[1], esc[2], tail);
    snprintf(label, sizeof label, "%s%s%s", raw, f[5],
             is_dir && !*esc[2] && raw[0] && raw[strlen(raw) - 1] != '/' ? "/"
                                                                         : "");
    const char *detail = f[7][0]   ? f[7]
                         : is_dir  ? "dir"
                         : is_exec ? "executable"
                         : is_file ? "file"
                                   : "";
    int g = 0;
    while (g < group_count && strcmp(groups[g], f[0]) != 0) {
      g++;
    }
    if (g == group_count && group_count < 32) {
      snprintf(groups[group_count++], sizeof groups[0], "%s", f[0]);
    }
    if (count == cap) {
      cap *= 2;
      zc = realloc(zc, (size_t)cap * sizeof *zc);
    }
    zc[count] = (ZSH_CAND){.c = {.kind = CTUI_WM_CAND_ARG,
                                 .label = strdup(label),
                                 .detail = strdup(detail),
                                 .insert = strdup(insert),
                                 .is_dir = is_dir,
                                 .is_exec = is_exec},
                           .group = g,
                           .seq = count,
                           .sorted = strcmp(f[1], "0") != 0,
                           .has_desc = f[7][0] != '\0'};
    count++;
  }
  free(copy);

  /* a match often comes twice, the second time with its description
   * (git's options): the first stays, with the description. Sorted to
   * find them: `man ` has 60000 matches. */
  qsort(zc, (size_t)count, sizeof *zc, by_insert);
  int k = 0;
  for (int i = 0; i < count; i++) {
    ZSH_CAND *kept = k ? &zc[k - 1] : NULL;
    if (kept && strcmp(kept->c.insert, zc[i].c.insert) == 0) {
      if (zc[i].has_desc && !kept->has_desc) {
        char *d = kept->c.detail;
        kept->c.detail = zc[i].c.detail;
        zc[i].c.detail = d;
        kept->has_desc = 1;
      }
      free(zc[i].c.label);
      free(zc[i].c.detail);
      free(zc[i].c.insert);
      continue;
    }
    zc[k++] = zc[i];
  }
  count = k;
  qsort(zc, (size_t)count, sizeof *zc, by_group);

  /* a search offered stays in front, then zsh's, then what's there (the
   * history lines) */
  int keep = l->cand_count;
  CTUI_WM_CAND *old = keep ? malloc((size_t)keep * sizeof *old) : NULL;
  if (keep) {
    memcpy(old, l->cands, (size_t)keep * sizeof *old);
  }
  l->cand_count = 0;
  for (int i = 0; i < keep; i++) {
    if (old[i].kind == CTUI_WM_CAND_SITE) {
      l->cands[l->cand_count++] = old[i];
    }
  }
  for (int i = 0; i < count; i++) {
    if (l->cand_count < CTUI_WM_LAUNCHER_MAX) {
      if (!l->cands) {
        l->cands = malloc(CTUI_WM_LAUNCHER_MAX * sizeof *l->cands);
      }
      l->cands[l->cand_count++] = zc[i].c;
    } else {
      free(zc[i].c.label);
      free(zc[i].c.detail);
      free(zc[i].c.insert);
    }
  }
  for (int i = 0; i < keep; i++) {
    if (old[i].kind == CTUI_WM_CAND_SITE) {
      continue;
    }
    if (l->cand_count < CTUI_WM_LAUNCHER_MAX) {
      l->cands[l->cand_count++] = old[i];
    } else {
      free(old[i].label);
      free(old[i].detail);
      free(old[i].insert);
    }
  }
  free(old);
  free(zc);
}

int ctui_wm_launcher_tab(const CTUI_WM_LAUNCHER *l, const char *input, int sel,
                         char *out, size_t cap) {
  snprintf(out, cap, "%s", input);
  if (sel >= 0 && sel < l->cand_count) {
    snprintf(out, cap, "%s", l->cands[sel].insert);
  } else if (l->cand_count == 1) {
    snprintf(out, cap, "%s", l->cands[0].insert);
  } else if (l->cand_count > 1) {
    const char *a = l->cands[0].insert;
    size_t n = strlen(a);
    for (int i = 1; i < l->cand_count; i++) {
      size_t k = 0;
      while (k < n && a[k] == l->cands[i].insert[k]) {
        k++;
      }
      n = k;
    }
    /* never end inside a UTF-8 sequence */
    while (n > 0 && ((unsigned char)a[n] & 0xc0) == 0x80) {
      n--;
    }
    if (n > strlen(input) && n < cap) {
      memcpy(out, a, n);
      out[n] = '\0';
    }
  }
  return strcmp(out, input) != 0;
}

CTUI_WM_RUN_KIND ctui_wm_launcher_accept(const CTUI_WM_LAUNCHER *l,
                                         const char *input, int sel, char *arg,
                                         size_t cap) {
  arg[0] = '\0';
  if (sel >= 0 && sel < l->cand_count) {
    const CTUI_WM_CAND *c = &l->cands[sel];
    switch (c->kind) {
    case CTUI_WM_CAND_APP:
      snprintf(arg, cap, "%s", l->apps.apps[c->app].id);
      return CTUI_WM_RUN_APP;
    case CTUI_WM_CAND_ARG:
      input = c->insert;
      break;
    case CTUI_WM_CAND_SITE: {
      char url[4096];
      return ctui_wm_launcher_search(l, c->insert, NULL, url, sizeof url, arg,
                                     cap)
                 ? CTUI_WM_RUN_SEARCH
                 : CTUI_WM_RUN_NONE;
    }
    case CTUI_WM_CAND_LINE:
    case CTUI_WM_CAND_EXEC:
      input = c->kind == CTUI_WM_CAND_EXEC ? c->label : c->insert;
      break;
    case CTUI_WM_CAND_PATH:
      if (!l->arg_mode && (c->is_dir || !c->is_exec)) {
        char raw[4096];
        ctui_wm_launcher_unescape(c->insert, raw, sizeof raw);
        size_t n = strlen(raw);
        if (n > 1 && raw[n - 1] == '/') {
          raw[n - 1] = '\0';
        }
        if (raw[0] == '~') {
          snprintf(arg, cap, "%s%s", l->home, raw + 1);
        } else if (raw[0] == '/') {
          snprintf(arg, cap, "%s", raw);
        } else {
          snprintf(arg, cap, "%s/%s", l->home, raw);
        }
        return CTUI_WM_RUN_OPEN;
      }
      input = c->insert;
      break;
    }
  }
  while (*input == ' ' || *input == '\t') {
    input++;
  }
  size_t n = strlen(input);
  while (n > 0 && (input[n - 1] == ' ' || input[n - 1] == '\t') &&
         !(n > 1 && input[n - 2] == '\\')) {
    n--;
  }
  if (n == 0) {
    return CTUI_WM_RUN_NONE;
  }
  char url[4096];
  if (ctui_wm_launcher_search(l, input, NULL, url, sizeof url, arg, cap) == 2) {
    return CTUI_WM_RUN_SEARCH;
  }
  snprintf(arg, cap, "%.*s", (int)n, input);
  return CTUI_WM_RUN_LINE;
}
