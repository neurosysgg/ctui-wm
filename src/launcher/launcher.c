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

void ctui_wm_launcher_init(CTUI_WM_LAUNCHER *launcher) {
  *launcher = (CTUI_WM_LAUNCHER){.hist_max = 200, .presel = -1};
  launcher->home = getenv("HOME");

  if (!launcher->home) {
    launcher->home = "/";
  }
}

static void cands_clear(CTUI_WM_LAUNCHER *launcher) {
  for (int i = 0; i < launcher->cand_count; i++) {
    free(launcher->cands[i].label);
    free(launcher->cands[i].detail);
    free(launcher->cands[i].insert);
  }

  launcher->cand_count = 0;
}

static void hist_clear(CTUI_WM_LAUNCHER *launcher) {
  for (int i = 0; i < launcher->hist_count; i++) {
    free(launcher->hist[i].key);
  }

  launcher->hist_count = 0;
}

void ctui_wm_launcher_free(CTUI_WM_LAUNCHER *launcher) {
  cands_clear(launcher);
  free(launcher->cands);
  hist_clear(launcher);
  free(launcher->hist);

  for (int i = 0; i < launcher->exec_count; i++) {
    free(launcher->execs[i]);
  }

  free(launcher->execs);
  ctui_wm_apps_free(&launcher->apps);
  ctui_wm_sites_free(&launcher->sites);
  ctui_wm_dirs_free(&launcher->dirs);
  *launcher = (CTUI_WM_LAUNCHER){0};
}

/* --- $PATH --- */

static int by_str(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

void ctui_wm_launcher_scan_path(CTUI_WM_LAUNCHER *launcher,
                                const char *path_env) {
  for (int i = 0; i < launcher->exec_count; i++) {
    free(launcher->execs[i]);
  }

  launcher->exec_count = 0;
  int cap = 0;

  if (!path_env) {
    path_env = getenv("PATH");
  }

  char dir[4096];
  for (const char *cur = path_env ? path_env : ""; *cur;) {
    size_t len = strcspn(cur, ":");
    snprintf(dir, sizeof dir, "%.*s", (int)len, cur);
    cur += len;
    cur += *cur == ':';
    DIR *folder = len ? opendir(dir) : NULL;

    if (!folder) {
      continue;
    }

    int fd = dirfd(folder);
    struct dirent *entry;

    while (fd >= 0 && (entry = readdir(folder))) {
      if (entry->d_name[0] == '.' || entry->d_type == DT_DIR) {
        continue;
      }

      struct stat file_info;
      if (faccessat(fd, entry->d_name, X_OK, 0) != 0 ||
          (entry->d_type != DT_REG &&
           (fstatat(fd, entry->d_name, &file_info, 0) != 0 ||
            !S_ISREG(file_info.st_mode)))) {
        continue;
      }

      if (launcher->exec_count == cap) {
        cap = cap ? cap * 2 : 1024;
        launcher->execs =
            realloc(launcher->execs, (size_t)cap * sizeof *launcher->execs);
      }

      launcher->execs[launcher->exec_count++] = strdup(entry->d_name);
    }

    closedir(folder);
  }

  if (launcher->exec_count) {
    qsort(launcher->execs, (size_t)launcher->exec_count,
          sizeof *launcher->execs, by_str);
  }

  int count = 0;
  for (int i = 0; i < launcher->exec_count; i++) {
    if (count && strcmp(launcher->execs[count - 1], launcher->execs[i]) == 0) {
      free(launcher->execs[i]);
    }

    else {
      launcher->execs[count++] = launcher->execs[i];
    }
  }

  launcher->exec_count = count;
  ctui_logf(E_INF, "[CTUI_WM:LAUNCHER] - %d executables on $PATH @ tick %d\n",
            count, ctui_tick_advance());
}

/* --- escaping --- */

/* whether `text` has a control byte: no escaping keeps one from reaching the
 * completion zsh's line editor as a keystroke (\r accepts the line, ^B
 * moves back over the escapes, \t completes), so a candidate with one --
 * a file name, say -- isn't offered at all */
static int has_control(const char *text) {
  for (; *text; text++) {
    if ((unsigned char)*text < 0x20 || *text == 0x7f) {
      return 1;
    }
  }

  return 0;
}

void ctui_wm_launcher_escape(const char *text, char *out, size_t cap) {
  size_t count = 0;
  for (const char *cur = text; *cur && count + 2 < cap; cur++) {
    if (strchr(" \t\n\\'\"`$&;|<>()*?[]#!{}", *cur) ||
        (*cur == '~' && cur != text)) {
      out[count++] = '\\';
    }

    out[count++] = *cur;
  }

  out[count] = '\0';
}

void ctui_wm_launcher_unescape(const char *text, char *out, size_t cap) {
  size_t count = 0;
  for (const char *cur = text; *cur && count + 1 < cap; cur++) {
    if (*cur == '\\' && cur[1]) {
      cur++;
    }

    out[count++] = *cur;
  }

  out[count] = '\0';
}

/* --- the history --- */

static int hist_find(const CTUI_WM_LAUNCHER *launcher, int app,
                     const char *key) {
  for (int i = 0; i < launcher->hist_count; i++) {
    if (launcher->hist[i].app == app &&
        strcmp(launcher->hist[i].key, key) == 0) {
      return i;
    }
  }

  return -1;
}

/* launches, weighted by how recent the last one was: 0..999 */
static int hist_weight(const CTUI_WM_HIST *h, long now) {
  long age = now - h->last;
  int w = age < 86400 ? 8 : age < 7 * 86400 ? 4 : age < 30 * 86400 ? 2 : 1;
  long score = (long)h->count * w * 5;

  return score > 999 ? 999 : (int)score;
}

static int frecency(const CTUI_WM_LAUNCHER *launcher, int app,
                    const char *key) {
  int i = hist_find(launcher, app, key);
  return i >= 0 ? hist_weight(&launcher->hist[i], launcher->now) : 0;
}

void ctui_wm_launcher_hist_add(CTUI_WM_LAUNCHER *launcher, int app,
                               const char *key, long now) {
  int i = hist_find(launcher, app, key);
  if (i < 0) {
    if (launcher->hist_count >= launcher->hist_max &&
        launcher->hist_count > 0) {
      /* evict the weakest (then the oldest) */
      int worst = 0;
      for (int k = 1; k < launcher->hist_count; k++) {
        int weight = hist_weight(&launcher->hist[k], now);
        int worst_weight = hist_weight(&launcher->hist[worst], now);

        if (weight < worst_weight ||
            (weight == worst_weight &&
             launcher->hist[k].last < launcher->hist[worst].last)) {
          worst = k;
        }
      }

      free(launcher->hist[worst].key);
      launcher->hist[worst] = launcher->hist[--launcher->hist_count];
    }

    if (launcher->hist_count == launcher->hist_cap) {
      launcher->hist_cap = launcher->hist_cap ? launcher->hist_cap * 2 : 32;
      launcher->hist = realloc(launcher->hist, (size_t)launcher->hist_cap *
                                                   sizeof *launcher->hist);
    }

    i = launcher->hist_count++;
    launcher->hist[i] = (CTUI_WM_HIST){.key = strdup(key), .app = app};
  }

  launcher->hist[i].count++;
  launcher->hist[i].last = now;
}

void ctui_wm_launcher_hist_json(const CTUI_WM_LAUNCHER *launcher,
                                CTUI_BUF *out) {
  ctui_buf_add(out, "{\"history\":[", 12);
  for (int i = 0; i < launcher->hist_count; i++) {
    const CTUI_WM_HIST *h = &launcher->hist[i];
    ctui_buf_add(out, i ? ",{\"key\":" : "{\"key\":", i ? 8 : 7);
    ctui_json_quote(out, h->key);
    ctui_buf_printf(out, ",\"app\":%s,\"count\":%d,\"last\":%ld}",
                    h->app ? "true" : "false", h->count, h->last);
  }

  ctui_buf_add(out, "]}", 2);
}

int ctui_wm_launcher_hist_load(CTUI_WM_LAUNCHER *launcher,
                               const CTUI_JSON *obj) {
  const CTUI_JSON *arr = ctui_json_get(obj, "history");
  if (!arr || arr->type != CTUI_JSON_ARRAY) {
    return 0;
  }

  hist_clear(launcher);
  for (int i = 0; i < arr->count && launcher->hist_count < launcher->hist_max;
       i++) {
    const CTUI_JSON *h = &arr->items[i];
    const char *key = ctui_json_str(ctui_json_get(h, "key"), NULL);
    int count = ctui_json_int(ctui_json_get(h, "count"), 0);

    if (!key || !*key || count < 1) {
      continue;
    }

    if (launcher->hist_count == launcher->hist_cap) {
      launcher->hist_cap = launcher->hist_cap ? launcher->hist_cap * 2 : 32;
      launcher->hist = realloc(launcher->hist, (size_t)launcher->hist_cap *
                                                   sizeof *launcher->hist);
    }

    launcher->hist[launcher->hist_count++] = (CTUI_WM_HIST){
        .key = strdup(key),
        .app = ctui_json_bool(ctui_json_get(h, "app"), 0),
        .count = count,
        .last = (long)ctui_json_llong(ctui_json_get(h, "last"), 0)};
  }

  return 1;
}

int ctui_wm_launcher_hist_read(CTUI_WM_LAUNCHER *launcher, const char *path) {
  char *text = ctui_wm_file_read(path, NULL);
  if (!text) {
    return 0;
  }

  char err[128];
  CTUI_JSON *doc = text[0] ? ctui_json_parse(text, err, sizeof err) : NULL;
  free(text);
  int ok = doc && ctui_wm_launcher_hist_load(launcher, doc);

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

int ctui_wm_launcher_hist_write(const CTUI_WM_LAUNCHER *launcher,
                                const char *path) {
  char tmp[4096 + 8];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  FILE *file = fopen(tmp, "wb");

  if (!file) {
    return -1;
  }

  CTUI_BUF buf = {0};
  ctui_wm_launcher_hist_json(launcher, &buf);
  int ok =
      fwrite(buf.s, 1, buf.len, file) == buf.len && fputc('\n', file) != EOF;

  free(buf.s);
  ok = fclose(file) == 0 && ok;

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
static int is_exec(const CTUI_WM_LAUNCHER *launcher, const char *name,
                   size_t len) {
  char exec_name[256];
  if (len >= sizeof exec_name || !launcher->exec_count) {
    return 0;
  }

  memcpy(exec_name, name, len);
  exec_name[len] = '\0';
  return bsearch(exec_name, launcher->execs, (size_t)launcher->exec_count,
                 sizeof *launcher->execs, by_name) != NULL;
}

int ctui_wm_launcher_search(const CTUI_WM_LAUNCHER *launcher, const char *line,
                            const CTUI_WM_SITE **site, char *url,
                            size_t url_cap, char *canon, size_t canon_cap) {
  while (*line == ' ' || *line == '\t') {
    line++;
  }

  const CTUI_WM_SITE *found_site;
  const char *quote;
  int strength = 2;

  if (line[0] == '?' && (!line[1] || line[1] == ' ' || line[1] == '\t')) {
    found_site = ctui_wm_sites_default(&launcher->sites);
    quote = line + 1;
  }

  else {
    int bang = line[0] == '!';
    const char *bang_key = line + bang;
    size_t klen = strcspn(bang_key, " \t");

    if (!klen || (!bang && !bang_key[klen])) {
      return 0; /* still the first word: a command's name, maybe */
    }

    found_site = ctui_wm_sites_find(&launcher->sites, bang_key, klen);
    quote = bang_key + klen;

    if (!bang && found_site && is_exec(launcher, bang_key, klen)) {
      strength = 1;
    }
  }

  if (!found_site) {
    return 0;
  }

  while (*quote == ' ' || *quote == '\t') {
    quote++;
  }

  size_t qlen = strlen(quote);
  while (qlen > 0 && (quote[qlen - 1] == ' ' || quote[qlen - 1] == '\t')) {
    qlen--;
  }

  char query[2048];
  snprintf(query, sizeof query, "%.*s", (int)qlen, quote);

  if (ctui_wm_sites_url(found_site, query, url, url_cap) != 0) {
    return 0;
  }

  int def =
      found_site == ctui_wm_sites_default(&launcher->sites) && line[0] == '?';
  snprintf(canon, canon_cap, "%s%s%s%s", def ? "?" : "!",
           def ? "" : found_site->key, *query ? " " : "", query);

  if (site) {
    *site = found_site;
  }

  return strength;
}

/* --- completion --- */

static void cand_add(CTUI_WM_LAUNCHER *launcher, CTUI_WM_CAND cand,
                     const char *label, const char *detail,
                     const char *insert) {
  if (launcher->cand_count >= CTUI_WM_LAUNCHER_MAX) {
    return;
  }

  if (!launcher->cands) {
    launcher->cands = malloc(CTUI_WM_LAUNCHER_MAX * sizeof *launcher->cands);
  }

  cand.label = strdup(label);
  cand.detail = strdup(detail);
  cand.insert = strdup(insert);
  launcher->cands[launcher->cand_count++] = cand;
}

static int by_score(const void *pa, const void *pb) {
  const CTUI_WM_CAND *a = pa;
  const CTUI_WM_CAND *b = pb;

  if (a->score != b->score) {
    return b->score - a->score;
  }

  int order = strcasecmp(a->label, b->label);
  order = order ? order : strcmp(a->label, b->label);
  /* two apps of one name: a total order (qsort isn't stable) */
  order = order ? order : (a->kind > b->kind) - (a->kind < b->kind);
  order = order
              ? order
              : strcmp(a->insert ? a->insert : "", b->insert ? b->insert : "");

  return order ? order : (a->app > b->app) - (a->app < b->app);
}

static int has_prefix_ci(const char *text, const char *prefix) {
  return strncasecmp(text, prefix, strlen(prefix)) == 0;
}

/* ASCII-case-insensitive substring */
static int contains_ci(const char *text, const char *needle) {
  size_t len = strlen(needle);
  for (; *text; text++) {
    if (strncasecmp(text, needle, len) == 0) {
      return 1;
    }
  }

  return len == 0;
}

/* a word of `text` (after a space, - _ . or /) starts with `query` */
static int word_prefix_ci(const char *text, const char *query) {
  for (const char *cur = text; *cur; cur++) {
    if ((cur == text || strchr(" -_./", cur[-1])) &&
        has_prefix_ci(cur, query)) {
      return 1;
    }
  }

  return 0;
}

/* the recent folders whose last part starts with `query` (or has it), as paths
 * home-relative like the paths typed after ~ */
static void add_dirs(CTUI_WM_LAUNCHER *launcher, const char *query) {
  size_t len = strlen(query);
  size_t text_len = strlen(launcher->home);

  for (int i = 0; i < launcher->dirs.count && i < CTUI_WM_LAUNCHER_DIRS; i++) {
    const char *path = launcher->dirs.d[i].path;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    int tier = strncasecmp(base, query, len) == 0 ? TIER_DIR
               : strcasestr(base, query)          ? TIER_DIR_SUBSTR
                                                  : 0;

    if (!tier) {
      continue;
    }

    char shown[4096];
    char insert[4200];

    if (text_len > 1 && strncmp(path, launcher->home, text_len) == 0 &&
        path[text_len] == '/') {
      snprintf(shown, sizeof shown, "~%s", path + text_len);
    }

    else {
      snprintf(shown, sizeof shown, "%s", path);
    }

    ctui_wm_launcher_escape(shown, insert, sizeof insert - 1);
    strcat(insert, "/");
    cand_add(launcher,
             (CTUI_WM_CAND){.kind = CTUI_WM_CAND_PATH,
                            .is_dir = 1,
                            .score = tier * 1000 +
                                     ctui_wm_dirs_weight(&launcher->dirs.d[i],
                                                         launcher->now)},
             shown, "recent folder", insert);
  }
}

static int app_tier(const CTUI_WM_APP *app, const char *query) {
  char base[256];
  size_t len = strcspn(app->exec, " \t");
  snprintf(base, sizeof base, "%.*s", (int)len, app->exec);
  const char *slash = strrchr(base, '/');
  const char *prog = slash ? slash + 1 : base;

  if (has_prefix_ci(app->name, query)) {
    return TIER_APP_PREFIX;
  }

  if (word_prefix_ci(app->name, query) || has_prefix_ci(prog, query)) {
    return TIER_APP_WORD;
  }

  if (contains_ci(app->name, query)) {
    return TIER_APP_SUBSTR;
  }

  if (contains_ci(app->generic, query) || contains_ci(app->keywords, query) ||
      contains_ci(app->id, query)) {
    return TIER_APP_OTHER;
  }

  return 0;
}

static void add_app(CTUI_WM_LAUNCHER *launcher, int i, int score) {
  const CTUI_WM_APP *app = &launcher->apps.apps[i];
  const char *detail = *app->generic   ? app->generic
                       : app->terminal ? "terminal app"
                                       : "app";

  cand_add(launcher,
           (CTUI_WM_CAND){.kind = CTUI_WM_CAND_APP, .app = i, .score = score},
           app->name, detail, app->name);
}

/* completes word (as typed, escapes and all) as a path; line_before is the
 * input in front of it */
static void complete_path(CTUI_WM_LAUNCHER *launcher, const char *line_before,
                          const char *word, int arg_mode) {
  const char *slash = strrchr(word, '/');
  size_t dir_len = slash ? (size_t)(slash - word) + 1 : 0;
  char typed_dir[4096];
  char dir_raw[4096];
  char dir[4096 * 2];
  char name[1024];

  snprintf(typed_dir, sizeof typed_dir, "%.*s", (int)dir_len, word);
  ctui_wm_launcher_unescape(typed_dir, dir_raw, sizeof dir_raw);
  ctui_wm_launcher_unescape(word + dir_len, name, sizeof name);

  if (strcmp(word, "~") == 0) {
    /* "~" alone completes to the home dir itself */
    char insert[4096];
    snprintf(insert, sizeof insert, "%s~/", line_before);
    cand_add(launcher, (CTUI_WM_CAND){.kind = CTUI_WM_CAND_PATH, .is_dir = 1},
             "~/", "dir", insert);

    return;
  }

  if (dir_raw[0] == '~' && (dir_raw[1] == '/' || !dir_raw[1])) {
    snprintf(dir, sizeof dir, "%s%s", launcher->home, dir_raw + 1);
  }

  else if (dir_raw[0] == '/') {
    snprintf(dir, sizeof dir, "%s", dir_raw);
  }

  else {
    snprintf(dir, sizeof dir, "%s/%s", launcher->home, dir_raw);
  }

  DIR *folder = opendir(dir);
  if (!folder) {
    return;
  }

  int first = launcher->cand_count;
  int exact_case = 0;
  size_t nlen = strlen(name);
  int fd = dirfd(folder);
  struct dirent *entry;

  while (fd >= 0 && (entry = readdir(folder))) {
    const char *entry_name = entry->d_name;
    if (strcmp(entry_name, ".") == 0 || strcmp(entry_name, "..") == 0 ||
        (entry_name[0] == '.' && name[0] != '.') ||
        strncasecmp(entry_name, name, nlen) != 0 || has_control(entry_name)) {
      continue;
    }

    struct stat file_info;
    if (fstatat(fd, entry_name, &file_info, 0) != 0) {
      continue;
    }

    int is_dir = S_ISDIR(file_info.st_mode);
    int is_exec = !is_dir && faccessat(fd, entry_name, X_OK, 0) == 0;
    int exact = strncmp(entry_name, name, nlen) == 0;
    exact_case |= exact;
    char esc[2048];
    char insert[8192];
    char label[1100];

    ctui_wm_launcher_escape(entry_name, esc, sizeof esc);
    snprintf(insert, sizeof insert, "%s%s%s%s", line_before, typed_dir, esc,
             is_dir     ? "/"
             : arg_mode ? " "
                        : "");
    snprintf(label, sizeof label, "%s%s", entry_name, is_dir ? "/" : "");
    cand_add(launcher,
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

  closedir(folder);
  /* the exact-case matches, if any; the others only when there are none */
  if (exact_case) {
    int cand_at = first;
    for (int i = first; i < launcher->cand_count; i++) {
      if (launcher->cands[i].score) {
        launcher->cands[cand_at++] = launcher->cands[i];
      }

      else {
        free(launcher->cands[i].label);
        free(launcher->cands[i].detail);
        free(launcher->cands[i].insert);
      }
    }

    launcher->cand_count = cand_at;
  }

  for (int i = first; i < launcher->cand_count; i++) {
    launcher->cands[i].score = 0;
  }
}

/* the start of the last word: after the last unescaped space/tab, -1 if
 * there's none (after leading blanks) */
static int last_word(const char *text) {
  int at = -1;
  int seen = 0;

  for (int i = 0; text[i]; i++) {
    if (text[i] == '\\' && text[i + 1]) {
      i++;
      seen = 1;
    }

    else if (text[i] == ' ' || text[i] == '\t') {
      if (seen) {
        at = i + 1;
      }
    }

    else {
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
static int add_search(CTUI_WM_LAUNCHER *launcher, const char *input) {
  const CTUI_WM_SITE *site;
  char url[4096];
  char canon[2200];
  int strength = ctui_wm_launcher_search(launcher, input, &site, url,
                                         sizeof url, canon, sizeof canon);

  if (!strength) {
    return 0;
  }

  const char *query = strchr(canon, ' ');
  char label[2400];

  snprintf(label, sizeof label, "%s%s%s", site->name, query ? ":" : "",
           query ? query : "");
  cand_add(launcher, (CTUI_WM_CAND){.kind = CTUI_WM_CAND_SITE}, label,
           strength == 2 ? "search"
                         : "search (\xe2\x8f\x8e alone runs the command)",
           input);

  if (strength == 2) {
    launcher->presel = launcher->cand_count - 1;
  }

  return strength;
}

/* the first word, `!` + a key's start: the sites it may be */
static void add_bangs(CTUI_WM_LAUNCHER *launcher, const char *key_text) {
  size_t len = strlen(key_text);
  for (int i = 0; i < launcher->sites.n; i++) {
    const CTUI_WM_SITE *site = &launcher->sites.sites[i];
    int match = strncasecmp(site->key, key_text, len) == 0;

    for (int alias_at = 0; !match && alias_at < site->naliases; alias_at++) {
      match = strncasecmp(site->aliases[alias_at], key_text, len) == 0;
    }

    if (!match || ctui_wm_sites_find(&launcher->sites, site->key,
                                     strlen(site->key)) != site) {
      continue;
    }

    char label[300];
    char detail[300];
    char insert[300];

    snprintf(label, sizeof label, "!%s", site->key);
    snprintf(detail, sizeof detail, "search %s", site->name);
    snprintf(insert, sizeof insert, "!%s ", site->key);
    cand_add(launcher,
             (CTUI_WM_CAND){.kind = CTUI_WM_CAND_SITE,
                            .score = strcasecmp(site->key, key_text) == 0},
             label, detail, insert);
  }
}

/* a bare word that is a site's key: its search, offered */
static void add_key(CTUI_WM_LAUNCHER *launcher, const char *key) {
  const CTUI_WM_SITE *site =
      ctui_wm_sites_find(&launcher->sites, key, strlen(key));
  if (!site) {
    return;
  }

  char detail[300];
  char insert[300];

  snprintf(detail, sizeof detail, "search %s", site->name);
  snprintf(insert, sizeof insert, "%s%s ",
           is_exec(launcher, key, strlen(key)) ? "!" : "", key);
  cand_add(launcher,
           (CTUI_WM_CAND){.kind = CTUI_WM_CAND_SITE, .score = TIER_EXEC * 1000},
           key, detail, insert);
}

/* the history line key for input: as it is, or a search kept as `!KEY
 * ...` typed without the `!` */
static int hist_match(const char *key, const char *input) {
  size_t len = strlen(input);
  if (strcmp(key, input) == 0) {
    return 0;
  }

  return strncmp(key, input, len) == 0 ||
         (key[0] == '!' && strncmp(key + 1, input, len) == 0 &&
          strcmp(key + 1, input) != 0);
}

void ctui_wm_launcher_complete(CTUI_WM_LAUNCHER *launcher, const char *input) {
  cands_clear(launcher);
  launcher->presel = -1;

  while (*input == ' ' || *input == '\t') {
    input++;
  }

  int word = last_word(input);
  launcher->arg_mode = word >= 0;
  int first = launcher->cand_count;

  if (launcher->arg_mode) {
    char before[4096];
    snprintf(before, sizeof before, "%.*s", word, input);
    int search = add_search(launcher, input);

    first = launcher->cand_count;
    if (input[word] && !launcher->zsh && search != 2) {
      complete_path(launcher, before, input + word, 1);
      if (launcher->cand_count > first) {
        /* cands may still be NULL */
        qsort(launcher->cands + first, (size_t)(launcher->cand_count - first),
              sizeof *launcher->cands, by_score);
      }
    }

    first = launcher->cand_count;
    for (int i = 0; i < launcher->hist_count; i++) {
      const CTUI_WM_HIST *h = &launcher->hist[i];
      if (!h->app && hist_match(h->key, input)) {
        cand_add(launcher,
                 (CTUI_WM_CAND){.kind = CTUI_WM_CAND_LINE,
                                .score = hist_weight(h, launcher->now)},
                 h->key, "history", h->key);
      }
    }
  }

  else if (!*input) {
    for (int i = 0; i < launcher->hist_count; i++) {
      const CTUI_WM_HIST *h = &launcher->hist[i];
      int score = 1000 + hist_weight(h, launcher->now);

      if (!h->app) {
        cand_add(launcher,
                 (CTUI_WM_CAND){.kind = CTUI_WM_CAND_LINE, .score = score},
                 h->key, "history", h->key);
        continue;
      }

      const CTUI_WM_APP *app = ctui_wm_apps_find(&launcher->apps, h->key);
      if (app) {
        add_app(launcher, (int)(app - launcher->apps.apps), score);
      }
    }
  }

  else if (strchr("/~.", input[0])) {
    complete_path(launcher, "", input, 0);
  }

  else if (input[0] == '!') {
    add_bangs(launcher, input + 1);
  }

  else if (strcmp(input, "?") == 0) {
    const CTUI_WM_SITE *site = ctui_wm_sites_default(&launcher->sites);
    if (site) {
      char detail[300];
      snprintf(detail, sizeof detail, "search %s", site->name);
      cand_add(launcher, (CTUI_WM_CAND){.kind = CTUI_WM_CAND_SITE}, "?", detail,
               "? ");
    }
  }

  else {
    for (int i = 0; i < launcher->apps.count; i++) {
      const CTUI_WM_APP *app = &launcher->apps.apps[i];
      int tier = app->hidden ? 0 : app_tier(app, input);

      if (tier) {
        add_app(launcher, i, tier * 1000 + frecency(launcher, 1, app->id));
      }
    }

    add_dirs(launcher, input);
    int lines = launcher->cand_count;

    for (int i = 0; i < launcher->hist_count; i++) {
      const CTUI_WM_HIST *h = &launcher->hist[i];
      if (!h->app && strncmp(h->key, input, strlen(input)) == 0) {
        cand_add(launcher,
                 (CTUI_WM_CAND){.kind = CTUI_WM_CAND_LINE,
                                .score = TIER_LINE * 1000 +
                                         hist_weight(h, launcher->now)},
                 h->key, "history", h->key);
      }
    }

    int execs = 0;
    size_t len = strlen(input);

    for (int i = 0; i < launcher->exec_count && execs < CTUI_WM_LAUNCHER_EXECS;
         i++) {
      const char *x = launcher->execs[i];
      if (strncmp(x, input, len) != 0) {
        continue;
      }

      int dup = 0;
      for (int k = lines; k < launcher->cand_count && !dup; k++) {
        dup = strcmp(launcher->cands[k].insert, x) == 0;
      }

      if (!dup) {
        char insert[1024];
        snprintf(insert, sizeof insert, "%s ", x);
        cand_add(launcher,
                 (CTUI_WM_CAND){
                     .kind = CTUI_WM_CAND_EXEC,
                     .score = (x[len] ? TIER_EXEC : TIER_EXEC_EXACT) * 1000},
                 x, "command", insert);
        execs++;
      }
    }

    add_key(launcher, input);
  }

  if (launcher->cand_count > first) {
    /* cands may still be NULL */
    qsort(launcher->cands + first, (size_t)(launcher->cand_count - first),
          sizeof *launcher->cands, by_score);
  }
}

/* --- Tier 2: zsh's matches --- */

/* splits `text` at tabs into at most `count` fields (in place); returns how
 * many */
static int split_tabs(char *text, char **out_fields, int count) {
  int field_count = 0;
  while (field_count < count) {
    out_fields[field_count++] = text;
    char *title = strchr(text, '\t');

    if (!title) {
      break;
    }

    *title = '\0';
    text = title + 1;
  }

  return field_count;
}

typedef struct {
  CTUI_WM_CAND c;
  int group, seq, sorted;
  int has_desc; /* detail is zsh's description */
} ZSH_CAND;

static int by_insert(const void *pa, const void *pb) {
  const ZSH_CAND *a = pa;
  const ZSH_CAND *b = pb;
  int order = strcmp(a->c.insert, b->c.insert);

  return order ? order : a->seq - b->seq;
}

static int by_group(const void *pa, const void *pb) {
  const ZSH_CAND *a = pa;
  const ZSH_CAND *b = pb;

  if (a->group != b->group) {
    return a->group - b->group;
  }

  if (a->sorted) {
    int order = strcasecmp(a->c.label, b->c.label);
    if (order || (order = strcmp(a->c.label, b->c.label))) {
      return order;
    }
  }

  return a->seq - b->seq;
}

void ctui_wm_launcher_add_zsh(CTUI_WM_LAUNCHER *launcher, const char *input,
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
  int group_count = 0;
  int count = 0;
  int cap = 64;
  ZSH_CAND *cand = malloc((size_t)cap * sizeof *cand);

  for (char *row = copy, *next; row && *row; row = next) {
    next = strchr(row, '\n');
    if (next) {
      *next++ = '\0';
    }

    /* group sorted iprefix prefix match suffix flags description */
    char *row_fields[8];
    if (split_tabs(row, row_fields, 8) < 8 || !row_fields[4][0]) {
      continue;
    }

    const char *flags = row_fields[6];
    const char *suffix_at = strstr(flags, "S=");
    int quoted =
        strchr(flags, 'Q') && (!suffix_at || strchr(flags, 'Q') < suffix_at);
    int is_dir =
        strchr(flags, 'd') && (!suffix_at || strchr(flags, 'd') < suffix_at);
    int is_exec =
        strchr(flags, 'x') && (!suffix_at || strchr(flags, 'x') < suffix_at);
    int is_file =
        strchr(flags, 'f') && (!suffix_at || strchr(flags, 'f') < suffix_at);

    char esc[3][2048];
    char raw[2048];
    char insert[8192];
    char label[2200];

    if (quoted) {
      snprintf(esc[0], sizeof esc[0], "%s", row_fields[3]);
      snprintf(esc[1], sizeof esc[1], "%s", row_fields[4]);
      snprintf(esc[2], sizeof esc[2], "%s", row_fields[5]);
      ctui_wm_launcher_unescape(row_fields[4], raw, sizeof raw);
    }

    else {
      ctui_wm_launcher_escape(row_fields[3], esc[0], sizeof esc[0]);
      ctui_wm_launcher_escape(row_fields[4], esc[1], sizeof esc[1]);
      ctui_wm_launcher_escape(row_fields[5], esc[2], sizeof esc[2]);
      snprintf(raw, sizeof raw, "%s", row_fields[4]);
    }

    if (has_control(row_fields[2]) || has_control(esc[0]) ||
        has_control(esc[1]) || has_control(esc[2])) {
      continue;
    }

    size_t len = strlen(esc[1]);
    const char *tail = suffix_at                                 ? suffix_at + 2
                       : is_dir && len && esc[1][len - 1] == '/' ? ""
                       : is_dir                                  ? "/"
                                                                 : " ";

    snprintf(insert, sizeof insert, "%.*s%s%s%s%s%s", word, input,
             row_fields[2], esc[0], esc[1], esc[2], tail);
    snprintf(label, sizeof label, "%s%s%s", raw, row_fields[5],
             is_dir && !*esc[2] && raw[0] && raw[strlen(raw) - 1] != '/' ? "/"
                                                                         : "");
    const char *detail = row_fields[7][0] ? row_fields[7]
                         : is_dir         ? "dir"
                         : is_exec        ? "executable"
                         : is_file        ? "file"
                                          : "";
    int group_at = 0;

    while (group_at < group_count &&
           strcmp(groups[group_at], row_fields[0]) != 0) {
      group_at++;
    }

    if (group_at == group_count && group_count < 32) {
      snprintf(groups[group_count++], sizeof groups[0], "%s", row_fields[0]);
    }

    if (count == cap) {
      cap *= 2;
      cand = realloc(cand, (size_t)cap * sizeof *cand);
    }

    cand[count] = (ZSH_CAND){.c = {.kind = CTUI_WM_CAND_ARG,
                                   .label = strdup(label),
                                   .detail = strdup(detail),
                                   .insert = strdup(insert),
                                   .is_dir = is_dir,
                                   .is_exec = is_exec},
                             .group = group_at,
                             .seq = count,
                             .sorted = strcmp(row_fields[1], "0") != 0,
                             .has_desc = row_fields[7][0] != '\0'};
    count++;
  }

  free(copy);

  /* a match often comes twice, the second time with its description
   * (git's options): the first stays, with the description. Sorted to
   * find them: `man ` has 60000 matches. */
  qsort(cand, (size_t)count, sizeof *cand, by_insert);
  int cand_at = 0;

  for (int i = 0; i < count; i++) {
    ZSH_CAND *kept = cand_at ? &cand[cand_at - 1] : NULL;
    if (kept && strcmp(kept->c.insert, cand[i].c.insert) == 0) {
      if (cand[i].has_desc && !kept->has_desc) {
        char *detail = kept->c.detail;
        kept->c.detail = cand[i].c.detail;
        cand[i].c.detail = detail;
        kept->has_desc = 1;
      }

      free(cand[i].c.label);
      free(cand[i].c.detail);
      free(cand[i].c.insert);
      continue;
    }

    cand[cand_at++] = cand[i];
  }

  count = cand_at;
  qsort(cand, (size_t)count, sizeof *cand, by_group);

  /* a search offered stays in front, then zsh's, then what's there (the
   * history lines) */
  int keep = launcher->cand_count;
  CTUI_WM_CAND *old = keep ? malloc((size_t)keep * sizeof *old) : NULL;

  if (keep) {
    memcpy(old, launcher->cands, (size_t)keep * sizeof *old);
  }

  launcher->cand_count = 0;
  for (int i = 0; i < keep; i++) {
    if (old[i].kind == CTUI_WM_CAND_SITE) {
      launcher->cands[launcher->cand_count++] = old[i];
    }
  }

  for (int i = 0; i < count; i++) {
    if (launcher->cand_count < CTUI_WM_LAUNCHER_MAX) {
      if (!launcher->cands) {
        launcher->cands =
            malloc(CTUI_WM_LAUNCHER_MAX * sizeof *launcher->cands);
      }

      launcher->cands[launcher->cand_count++] = cand[i].c;
    }

    else {
      free(cand[i].c.label);
      free(cand[i].c.detail);
      free(cand[i].c.insert);
    }
  }

  for (int i = 0; i < keep; i++) {
    if (old[i].kind == CTUI_WM_CAND_SITE) {
      continue;
    }

    if (launcher->cand_count < CTUI_WM_LAUNCHER_MAX) {
      launcher->cands[launcher->cand_count++] = old[i];
    }

    else {
      free(old[i].label);
      free(old[i].detail);
      free(old[i].insert);
    }
  }

  free(old);
  free(cand);
}

int ctui_wm_launcher_tab(const CTUI_WM_LAUNCHER *launcher, const char *input,
                         int sel, char *out, size_t cap) {
  snprintf(out, cap, "%s", input);
  if (sel >= 0 && sel < launcher->cand_count) {
    snprintf(out, cap, "%s", launcher->cands[sel].insert);
  }

  else if (launcher->cand_count == 1) {
    snprintf(out, cap, "%s", launcher->cands[0].insert);
  }

  else if (launcher->cand_count > 1) {
    const char *first_insert = launcher->cands[0].insert;
    size_t len = strlen(first_insert);

    for (int i = 1; i < launcher->cand_count; i++) {
      size_t slot = 0;
      while (slot < len &&
             first_insert[slot] == launcher->cands[i].insert[slot]) {
        slot++;
      }

      len = slot;
    }

    /* never end inside a UTF-8 sequence */
    while (len > 0 && ((unsigned char)first_insert[len] & 0xc0) == 0x80) {
      len--;
    }

    if (len > strlen(input) && len < cap) {
      memcpy(out, first_insert, len);
      out[len] = '\0';
    }
  }

  return strcmp(out, input) != 0;
}

CTUI_WM_RUN_KIND ctui_wm_launcher_accept(const CTUI_WM_LAUNCHER *launcher,
                                         const char *input, int sel, char *arg,
                                         size_t cap) {
  arg[0] = '\0';
  if (sel >= 0 && sel < launcher->cand_count) {
    const CTUI_WM_CAND *cand = &launcher->cands[sel];
    switch (cand->kind) {
    case CTUI_WM_CAND_APP:
      snprintf(arg, cap, "%s", launcher->apps.apps[cand->app].id);
      return CTUI_WM_RUN_APP;
    case CTUI_WM_CAND_ARG:
      input = cand->insert;
      break;
    case CTUI_WM_CAND_SITE: {
      char url[4096];
      return ctui_wm_launcher_search(launcher, cand->insert, NULL, url,
                                     sizeof url, arg, cap)
                 ? CTUI_WM_RUN_SEARCH
                 : CTUI_WM_RUN_NONE;
    }

    case CTUI_WM_CAND_LINE:
    case CTUI_WM_CAND_EXEC:
      input = cand->kind == CTUI_WM_CAND_EXEC ? cand->label : cand->insert;
      break;
    case CTUI_WM_CAND_PATH:
      if (!launcher->arg_mode && (cand->is_dir || !cand->is_exec)) {
        char raw[4096];
        ctui_wm_launcher_unescape(cand->insert, raw, sizeof raw);
        size_t len = strlen(raw);

        if (len > 1 && raw[len - 1] == '/') {
          raw[len - 1] = '\0';
        }

        if (raw[0] == '~') {
          snprintf(arg, cap, "%s%s", launcher->home, raw + 1);
        }

        else if (raw[0] == '/') {
          snprintf(arg, cap, "%s", raw);
        }

        else {
          snprintf(arg, cap, "%s/%s", launcher->home, raw);
        }

        return CTUI_WM_RUN_OPEN;
      }

      input = cand->insert;
      break;
    }
  }

  while (*input == ' ' || *input == '\t') {
    input++;
  }

  size_t text_len = strlen(input);
  while (text_len > 0 &&
         (input[text_len - 1] == ' ' || input[text_len - 1] == '\t') &&
         !(text_len > 1 && input[text_len - 2] == '\\')) {
    text_len--;
  }

  if (text_len == 0) {
    return CTUI_WM_RUN_NONE;
  }

  char url[4096];
  if (ctui_wm_launcher_search(launcher, input, NULL, url, sizeof url, arg,
                              cap) == 2) {
    return CTUI_WM_RUN_SEARCH;
  }

  snprintf(arg, cap, "%.*s", (int)text_len, input);
  return CTUI_WM_RUN_LINE;
}
