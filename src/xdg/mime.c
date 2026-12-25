/* strdup/strncasecmp are POSIX, FNM_CASEFOLD is GNU */
#define _GNU_SOURCE

#include "xdg/mime.h"

#include "base/fileread.h"
#include "json/buf.h"

#include "ctui.h"

#include <ctype.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* --- the XDG directories --- */

#define MAX_DIRS 32

typedef struct {
  char *v[MAX_DIRS];
  int n;
} DIRS;

static void dirs_add(DIRS *dirs, const char *dir, size_t len, const char *sub) {
  if (dirs->n < MAX_DIRS && len) {
    char buf[4096];
    if ((size_t)snprintf(buf, sizeof buf, "%.*s%s", (int)len, dir, sub) <
        sizeof buf) {
      dirs->v[dirs->n++] = strdup(buf);
    }
  }
}

/* $home_var (else ~/home_default), then each of $list_var (else
 * list_default), each with sub appended */
static void dirs_xdg(DIRS *dirs, const char *home_var, const char *home_default,
                     const char *list_var, const char *list_default,
                     const char *sub) {
  const char *home = getenv(home_var);
  if (home && *home) {
    dirs_add(dirs, home, strlen(home), sub);
  }

  else {
    char buf[4096];
    snprintf(buf, sizeof buf, "%s/%s", getenv("HOME") ? getenv("HOME") : "",
             home_default);
    dirs_add(dirs, buf, strlen(buf), sub);
  }

  const char *list = getenv(list_var);
  if (!list || !*list) {
    list = list_default;
  }

  for (const char *cur = list; *cur;) {
    size_t len = strcspn(cur, ":");
    dirs_add(dirs, cur, len, sub);
    cur += len;
    cur += *cur == ':';
  }
}

static void dirs_free(DIRS *dirs) {
  for (int i = 0; i < dirs->n; i++) {
    free(dirs->v[i]);
  }

  dirs->n = 0;
}

static void data_dirs(DIRS *dirs, const char *sub) {
  dirs_xdg(dirs, "XDG_DATA_HOME", ".local/share", "XDG_DATA_DIRS",
           "/usr/local/share:/usr/share", sub);
}

static char *slurp(const char *path) { return ctui_wm_file_read(path, NULL); }

/* --- the type --- */

/* "https:..." -> "https"; 0 for a path (or "C:"-less plain words) */
static size_t url_scheme(const char *text) {
  if (!isalpha((unsigned char)text[0])) {
    return 0;
  }

  size_t i = 1;
  while (isalnum((unsigned char)text[i]) || text[i] == '+' || text[i] == '-' ||
         text[i] == '.') {
    i++;
  }

  return text[i] == ':' ? i : 0;
}

int ctui_wm_mime_is_url(const char *target) { return url_scheme(target) > 0; }

static int hexval(char ch) {
  if (ch >= '0' && ch <= '9') {
    return ch - '0';
  }

  ch = (char)tolower((unsigned char)ch);
  return ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1;
}

/* a file: URL's path, percent-decoded (malloc'd); NULL if it isn't one on
 * this host */
static char *file_url_path(const char *text) {
  if (strncasecmp(text, "file:", 5) != 0) {
    return NULL;
  }

  const char *cur = text + 5;
  if (strncmp(cur, "//", 2) == 0) {
    cur += 2;
    const char *slash = strchr(cur, '/');
    size_t host = slash ? (size_t)(slash - cur) : strlen(cur);

    if (host && !(host == 9 && strncmp(cur, "localhost", 9) == 0)) {
      return NULL;
    }

    cur += host;
  }

  char *out = malloc(strlen(cur) + 1);
  char *out_at = out;

  for (; *cur && *cur != '?' && *cur != '#'; cur++) {
    int hi;
    int lo;

    if (*cur == '%' && (hi = hexval(cur[1])) >= 0 &&
        (lo = hexval(cur[2])) >= 0) {
      *out_at++ = (char)(hi * 16 + lo);
      cur += 2;
    }

    else {
      *out_at++ = *cur;
    }
  }

  *out_at = '\0';
  if (!*out) {
    free(out);
    return NULL;
  }

  return out;
}

static int parents_of(const char *type, char parents[][256], int cap);

/* whether parent is one of type's parents */
static int is_parent(const char *type, const char *parent) {
  char parents[8][256];
  int count = parents_of(type, parents, 8);

  for (int i = 0; i < count; i++) {
    if (strcmp(parents[i], parent) == 0) {
      return 1;
    }
  }

  return 0;
}

/* --- shared-mime-info's files, read once --- */

/* globs2 ("weight:type:glob[:flags]") and subclasses ("child parent"),
 * every data dir's, parsed once and kept: a lookup by name was 134 us
 * when each one read globs2 again (ctui-files' search types every file it
 * walks). Read again when the data dirs change ($XDG_DATA_*: the tests
 * switch them) or, checked at most every 2 s, a file's mtime does
 * (a package installed). Process-wide by nature: one copy of
 * the files for whoever asks; only ever used from one thread. */

typedef struct {
  const char *type, *glob;
  int weight, cs; /* cs: matched with its case only */
  size_t len;
  int seq; /* the order the files give: the first wins a full tie */
} GLOB;

/* a glob by a lowercased key: "EXT" of "*.EXT", or a name with no
 * wildcard at all */
typedef struct {
  const char *key;
  int glob;
} KEYED;

typedef struct {
  long long mtime_ns, size, ino;
} STAMP;

typedef struct {
  char *env; /* the variables the dirs came from, what it was read for */
  long long checked_ms;
  DIRS globs2, subclasses;
  STAMP stamps[2 * MAX_DIRS];
  char *texts[MAX_DIRS]; /* globs2's, cut up in place */
  char *keys;            /* the lowercased keys, one after the other */
  GLOB *v;
  int n;
  KEYED *suffix, *literal;
  int nsuffix, nliteral;
  int *rest; /* the globs neither table holds, fnmatch()ed every time */
  int nrest;
  char *subclasses_text; /* every subclasses file, one after the other */
  int busy;              /* inside glob_type(): never read again under it */
} GLOBS;

static GLOBS g_globs;

static long long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static STAMP stamp_of(const char *path) {
  struct stat file_info;
  if (stat(path, &file_info) != 0) {
    return (STAMP){-1, -1, -1};
  }

  return (STAMP){(long long)file_info.st_mtim.tv_sec * 1000000000LL +
                     file_info.st_mtim.tv_nsec,
                 (long long)file_info.st_size, (long long)file_info.st_ino};
}

static int stamps_changed(const GLOBS *globs) {
  for (int i = 0; i < globs->globs2.n + globs->subclasses.n; i++) {
    const char *path = i < globs->globs2.n
                           ? globs->globs2.v[i]
                           : globs->subclasses.v[i - globs->globs2.n];
    STAMP stamp = stamp_of(path);

    if (memcmp(&stamp, &globs->stamps[i], sizeof stamp) != 0) {
      return 1;
    }
  }

  return 0;
}

static void globs_free(GLOBS *globs) {
  free(globs->env);
  for (int i = 0; i < globs->globs2.n; i++) {
    free(globs->texts[i]);
  }

  dirs_free(&globs->globs2);
  dirs_free(&globs->subclasses);
  free(globs->keys);
  free(globs->v);
  free(globs->suffix);
  free(globs->literal);
  free(globs->rest);
  free(globs->subclasses_text);
  *globs = (GLOBS){0};
}

static int keyed_cmp(const void *a, const void *b) {
  const KEYED *x = a;
  const KEYED *y = b;
  int order = strcmp(x->key, y->key);

  return order ? order : x->glob - y->glob;
}

/* `text` lowercased (ASCII) into the arena at *at: the key's start */
static const char *key_add(char *arena, size_t *at, const char *text,
                           size_t len) {
  char *key = arena + *at;
  for (size_t i = 0; i < len; i++) {
    key[i] = (char)tolower((unsigned char)text[i]);
  }

  key[len] = '\0';
  *at += len + 1;
  return key;
}

/* which table g->v[i] goes in: 's' ("*.EXT", EXT plain ASCII), 'l' (no
 * wildcard, plain ASCII), else 'r' */
static int glob_kind(const char *glob) {
  const char *plain = glob[0] == '*' && glob[1] == '.' ? glob + 2 : glob;
  if (!*plain) {
    return 'r';
  }

  for (const char *c = plain; *c; c++) {
    if (strchr("*?[\\", *c) || (unsigned char)*c >= 0x80) {
      return 'r';
    }
  }

  return plain == glob ? 'l' : 's';
}

static void globs_load(GLOBS *globs, const char *env) {
  globs_free(globs);
  globs->env = strdup(env);
  data_dirs(&globs->globs2, "/mime/globs2");
  data_dirs(&globs->subclasses, "/mime/subclasses");

  for (int i = 0; i < globs->globs2.n + globs->subclasses.n; i++) {
    globs->stamps[i] = stamp_of(i < globs->globs2.n
                                    ? globs->globs2.v[i]
                                    : globs->subclasses.v[i - globs->globs2.n]);
  }

  size_t lines = 0;
  size_t bytes = 0;

  for (int i = 0; i < globs->globs2.n; i++) {
    globs->texts[i] = slurp(globs->globs2.v[i]);
    for (const char *c = globs->texts[i]; c && *c; c++) {
      lines += *c == '\n';
      bytes++;
    }

    lines++;
  }

  globs->v = calloc(lines + 1, sizeof *globs->v);
  globs->keys = malloc(bytes + lines + 1);
  globs->suffix = malloc((lines + 1) * sizeof *globs->suffix);
  globs->literal = malloc((lines + 1) * sizeof *globs->literal);
  globs->rest = malloc((lines + 1) * sizeof *globs->rest);
  int ok =
      globs->v && globs->keys && globs->suffix && globs->literal && globs->rest;
  size_t at = 0;

  for (int i = 0; ok && i < globs->globs2.n; i++) {
    for (char *line = globs->texts[i]; line && *line;) {
      char *next = line + strcspn(line, "\n");
      if (*next) {
        *next++ = '\0';
      }

      char *type = strchr(line, ':');
      char *glob = type ? strchr(type + 1, ':') : NULL;

      if (line[0] != '#' && glob) {
        *type++ = '\0';
        *glob++ = '\0';
        char *flags = strchr(glob, ':');

        if (flags) {
          *flags++ = '\0';
        }

        if (strcmp(glob, "__NOGLOBS__") != 0) {
          int at_n = globs->n++;
          globs->v[at_n] = (GLOB){.type = type,
                                  .glob = glob,
                                  .weight = atoi(line),
                                  .cs = flags && strstr(flags, "cs"),
                                  .len = strlen(glob),
                                  .seq = at_n};
          int kind = glob_kind(glob);

          if (kind == 's') {
            globs->suffix[globs->nsuffix++] = (KEYED){
                key_add(globs->keys, &at, glob + 2, strlen(glob + 2)), at_n};
          }

          else if (kind == 'l') {
            globs->literal[globs->nliteral++] =
                (KEYED){key_add(globs->keys, &at, glob, strlen(glob)), at_n};
          }

          else {
            globs->rest[globs->nrest++] = at_n;
          }
        }
      }

      line = next;
    }
  }

  if (ok) {
    qsort(globs->suffix, (size_t)globs->nsuffix, sizeof *globs->suffix,
          keyed_cmp);
    qsort(globs->literal, (size_t)globs->nliteral, sizeof *globs->literal,
          keyed_cmp);
  }

  CTUI_BUF sub = {0};
  for (int i = 0; i < globs->subclasses.n; i++) {
    size_t size;
    char *text = ctui_wm_file_read(globs->subclasses.v[i], &size);

    if (text) {
      ctui_buf_add(&sub, text, size);
      ctui_buf_add(&sub, "\n", 1);
      free(text);
    }
  }

  ctui_buf_add(&sub, "", 0);
  globs->subclasses_text = sub.s;
}

/* the globs, read (again) if the dirs or the files changed */
static GLOBS *globs(void) {
  char env[8192];
  const char *home = getenv("HOME");
  const char *dh = getenv("XDG_DATA_HOME");
  const char *value = getenv("XDG_DATA_DIRS");
  snprintf(env, sizeof env, "%s\n%s\n%s", home ? home : "", dh ? dh : "",
           value ? value : "");
  GLOBS *globs = &g_globs;

  if (globs->busy) {
    return globs;
  }

  long long now = now_ms();
  if (!globs->env || strcmp(globs->env, env) != 0 ||
      (now - globs->checked_ms >= 2000 && stamps_changed(globs))) {
    globs_load(globs, env);
  }

  if (now - globs->checked_ms >= 2000) {
    globs->checked_ms = now;
  }

  return globs;
}

/* the globs in `keyed` filed under key (sorted: a range), appended to out */
static int keyed_find(const KEYED *keyed, int total, const char *key, int *out,
                      int count, int cap) {
  int lo = 0;
  int hi = total;

  while (lo < hi) {
    int mid = lo + (hi - lo) / 2;
    if (strcmp(keyed[mid].key, key) < 0) {
      lo = mid + 1;
    }

    else {
      hi = mid;
    }
  }

  for (; lo < total && count < cap && strcmp(keyed[lo].key, key) == 0; lo++) {
    out[count++] = keyed[lo].glob;
  }

  return count;
}

static int int_cmp(const void *a, const void *b) {
  return *(const int *)a - *(const int *)b;
}

/* the heaviest glob matching name, then one that matches with its case
 * too ("*.C" is C++, "*.c" C), then the longest glob; on a tie still
 * (without magic to tell them apart), a parent over its subclass
 * (image/png over image/apng), else the first. Only the globs the tables
 * file under name's suffixes and name itself are tried, then the rest, in
 * the files' order. 0 if one matched. */
static int glob_type(const char *name, char *out, size_t cap) {
  GLOBS *glob_list = globs();
  enum { CANDS = 64 };
  int cand[CANDS] = {0};
  int count = 0;
  char key[1024];
  size_t nlen = strlen(name);

  if (nlen < sizeof key) {
    size_t at = 0;
    key_add(key, &at, name, nlen);
    count = keyed_find(glob_list->literal, glob_list->nliteral, key, cand,
                       count, CANDS);

    for (const char *dot = strchr(key, '.'); dot; dot = strchr(dot + 1, '.')) {
      count = keyed_find(glob_list->suffix, glob_list->nsuffix, dot + 1, cand,
                         count, CANDS);
    }
  }

  qsort(cand, (size_t)count, sizeof *cand, int_cmp);
  glob_list->busy = 1; /* is_parent() below reads the subclasses */
  int best_w = -1;
  int best_case = 0;
  size_t best_len = 0;

  for (int c = 0, r = 0; c < count || r < glob_list->nrest;) {
    int i = r >= glob_list->nrest || (c < count && cand[c] < glob_list->rest[r])
                ? cand[c++]
                : glob_list->rest[r++];
    const GLOB *glob_entry = &glob_list->v[i];
    int exact = fnmatch(glob_entry->glob, name, 0) == 0;

    if (strcmp(glob_entry->type, out) != 0 &&
        (exact || (!glob_entry->cs &&
                   fnmatch(glob_entry->glob, name, FNM_CASEFOLD) == 0))) {
      int better = glob_entry->weight != best_w ? glob_entry->weight - best_w
                   : exact != best_case         ? exact - best_case
                   : glob_entry->len != best_len
                       ? (glob_entry->len > best_len ? 1 : -1)
                       : is_parent(out, glob_entry->type);
      if (best_w < 0 || better > 0) {
        best_w = glob_entry->weight;
        best_case = exact;
        best_len = glob_entry->len;
        snprintf(out, cap, "%s", glob_entry->type);
      }
    }
  }

  glob_list->busy = 0;
  return best_w >= 0 ? 0 : -1;
}

void ctui_wm_mime_globs_of(const char *type_glob,
                           void (*fn)(const char *glob, void *user_data),
                           void *ctx) {
  const GLOBS *glob_list = globs();
  for (int i = 0; i < glob_list->n; i++) {
    if (fnmatch(type_glob, glob_list->v[i].type, 0) == 0) {
      fn(glob_list->v[i].glob, ctx);
    }
  }
}

/* no NUL in the first bytes, and nothing but UTF-8 */
static int looks_text(const char *path) {
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    return 0;
  }

  unsigned char buf[1024];
  ssize_t got = read(fd, buf, sizeof buf);

  close(fd);
  if (got < 0) {
    return 0;
  }

  for (ssize_t i = 0; i < got;) {
    unsigned char ch = buf[i];
    int more = ch < 0x80             ? 0
               : (ch & 0xe0) == 0xc0 ? 1
               : (ch & 0xf0) == 0xe0 ? 2
               : (ch & 0xf8) == 0xf0 ? 3
                                     : -1;

    if (ch == 0 || more < 0) {
      return 0;
    }

    for (int k = 1; k <= more; k++) {
      /* a sequence cut off by the buffer's end is fine */
      if (i + k < got && (buf[i + k] & 0xc0) != 0x80) {
        return 0;
      }
    }

    i += more + 1;
  }

  return 1;
}

int ctui_wm_mime_type(const char *target, char *out, size_t cap) {
  size_t scheme = url_scheme(target);
  char *path = NULL;

  if (scheme) {
    path = file_url_path(target);
    if (!path) {
      if ((size_t)snprintf(out, cap, "x-scheme-handler/%.*s", (int)scheme,
                           target) >= cap) {
        return -1;
      }

      for (char *cur = out + 17; *cur; cur++) {
        *cur = (char)tolower((unsigned char)*cur);
      }

      return 0;
    }

    target = path;
  }

  struct stat file_info;
  int rc = stat(target, &file_info) == 0 ? 0 : -1;

  if (rc == 0) {
    const char *base = strrchr(target, '/');
    base = base && base[1] ? base + 1 : target;
    out[0] = '\0';

    if (S_ISDIR(file_info.st_mode)) {
      snprintf(out, cap, "inode/directory");
    }

    else if (glob_type(base, out, cap) != 0) {
      snprintf(out, cap, "%s",
               looks_text(target) ? "text/plain" : "application/octet-stream");
    }
  }

  free(path);
  return rc;
}

int ctui_wm_mime_type_of_name(const char *name, char *out, size_t cap) {
  if (cap == 0) {
    return -1;
  }

  out[0] = '\0';
  return glob_type(name, out, cap);
}

/* type's entry in every data dir's mime/FILE ("type:icon" lines), the
 * first found, into out */
static int icon_entry(const char *file, const char *type, char *out,
                      size_t cap) {
  DIRS dirs = {0};
  char sub[64];

  snprintf(sub, sizeof sub, "/mime/%s", file);
  data_dirs(&dirs, sub);
  size_t len = strlen(type);
  int found = -1;

  for (int i = 0; found < 0 && i < dirs.n; i++) {
    char *text = slurp(dirs.v[i]);
    for (char *line = text; line && *line && found < 0;) {
      char *next = line + strcspn(line, "\n");
      if (strncmp(line, type, len) == 0 && line[len] == ':' &&
          next > line + len + 1) {
        snprintf(out, cap, "%.*s", (int)(next - line - len - 1),
                 line + len + 1);
        found = 0;
      }

      line = *next ? next + 1 : next;
    }

    free(text);
  }

  dirs_free(&dirs);
  return found;
}

static int add_icon(char out[][64], int count, int cap, const char *name) {
  if (count >= cap || !name[0]) {
    return count;
  }

  for (int i = 0; i < count; i++) {
    if (strcmp(out[i], name) == 0) {
      return count;
    }
  }

  snprintf(out[count], 64, "%s", name);
  return count + 1;
}

int ctui_wm_mime_icons(const char *type, char out[][64], int cap) {
  char name[64];
  int count = 0;

  if (icon_entry("icons", type, name, sizeof name) == 0) {
    count = add_icon(out, count, cap, name);
  }

  snprintf(name, sizeof name, "%s", type);
  char *slash = strchr(name, '/');

  if (slash) {
    *slash = '-';
  }

  count = add_icon(out, count, cap, name);
  if (icon_entry("generic-icons", type, name, sizeof name) == 0) {
    count = add_icon(out, count, cap, name);
  }

  else if (slash) {
    char generic[64];
    snprintf(generic, sizeof generic, "%.*s-x-generic",
             (int)(strchr(type, '/') - type), type);
    count = add_icon(out, count, cap, generic);
  }

  return count;
}

/* --- the app --- */

/* id is in list (';'-separated desktop ids) */
static int in_list(const char *list, const char *id) {
  size_t text_len = strlen(id);
  for (const char *cur = list; *cur;) {
    size_t len = strcspn(cur, ";");
    if (len == text_len && strncmp(cur, id, text_len) == 0) {
      return 1;
    }

    cur += len;
    cur += *cur == ';';
  }

  return 0;
}

/* the value of key in [group] of an ini-style text, or NULL (malloc'd) */
static char *ini_get(const char *text, const char *group, const char *key) {
  size_t glen = strlen(group);
  size_t klen = strlen(key);
  int in = 0;

  for (const char *line = text; *line;) {
    size_t len = strcspn(line, "\n");
    if (line[0] == '[') {
      in = len >= glen + 2 && line[glen + 1] == ']' &&
           strncmp(line + 1, group, glen) == 0;
    }

    else if (in && len > klen && line[klen] == '=' &&
             strncmp(line, key, klen) == 0) {
      return strndup(line + klen + 1, len - klen - 1);
    }

    line += len;
    line += *line == '\n';
  }

  return NULL;
}

/* the first installed app of list that isn't in removed; NULL if none */
static const CTUI_WM_APP *first_of(const CTUI_WM_APPS *apps, const char *list,
                                   const char *removed) {
  char id[512];
  for (const char *cur = list; cur && *cur;) {
    size_t len = strcspn(cur, ";");
    if (len && len < sizeof id) {
      memcpy(id, cur, len);
      id[len] = '\0';
      const CTUI_WM_APP *app = ctui_wm_apps_find(apps, id);

      if (app && !(removed && in_list(removed, id))) {
        return app;
      }
    }

    cur += len;
    cur += *cur == ';';
  }

  return NULL;
}

/* the mimeapps.list files, in the spec's order: per directory
 * ($XDG_CONFIG_HOME, $XDG_CONFIG_DIRS, then the data dirs' applications/),
 * $desktop-mimeapps.list for each of $XDG_CURRENT_DESKTOP, then
 * mimeapps.list */
static void mimeapps_files(DIRS *files) {
  DIRS dirs = {0};
  dirs_xdg(&dirs, "XDG_CONFIG_HOME", ".config", "XDG_CONFIG_DIRS", "/etc/xdg",
           "");
  data_dirs(&dirs, "/applications");
  const char *desktops = getenv("XDG_CURRENT_DESKTOP");

  for (int i = 0; i < dirs.n; i++) {
    for (const char *cur = desktops ? desktops : ""; *cur;) {
      size_t len = strcspn(cur, ":");
      char name[256];

      if (len && len < 200) {
        snprintf(name, sizeof name, "/%.*s-mimeapps.list", (int)len, cur);
        for (char *c = name; *c; c++) {
          *c = (char)tolower((unsigned char)*c);
        }

        char path[4400];
        snprintf(path, sizeof path, "%s%s", dirs.v[i], name);
        dirs_add(files, path, strlen(path), "");
      }

      cur += len;
      cur += *cur == ':';
    }

    dirs_add(files, dirs.v[i], strlen(dirs.v[i]), "/mimeapps.list");
  }

  dirs_free(&dirs);
}

/* type's app, not looking at its parents */
static const CTUI_WM_APP *default_of(const CTUI_WM_APPS *apps,
                                     const char *type) {
  DIRS files = {0};
  mimeapps_files(&files);
  char *texts[MAX_DIRS] = {0};

  for (int i = 0; i < files.n; i++) {
    texts[i] = slurp(files.v[i]);
  }

  const CTUI_WM_APP *app = NULL;
  /* a default, in the first file that names an installed one */
  for (int i = 0; !app && i < files.n; i++) {
    char *list =
        texts[i] ? ini_get(texts[i], "Default Applications", type) : NULL;
    app = first_of(apps, list, NULL);
    free(list);
  }

  /* an association: each file's removals hide it in the files after it */
  CTUI_BUF removed = {0};
  ctui_buf_add(&removed, "", 0);

  for (int i = 0; !app && i < files.n; i++) {
    if (!texts[i]) {
      continue;
    }

    char *list = ini_get(texts[i], "Added Associations", type);
    app = first_of(apps, list, removed.s);
    free(list);
    list = ini_get(texts[i], "Removed Associations", type);

    if (list) {
      ctui_buf_add(&removed, ";", 1);
      ctui_buf_add(&removed, list, strlen(list));
      free(list);
    }
  }

  for (int i = 0; i < files.n; i++) {
    free(texts[i]);
  }

  dirs_free(&files);
  /* update-desktop-database's cache, then the entries themselves */
  DIRS caches = {0};

  data_dirs(&caches, "/applications/mimeinfo.cache");
  for (int i = 0; !app && i < caches.n; i++) {
    char *text = slurp(caches.v[i]);
    char *list = text ? ini_get(text, "MIME Cache", type) : NULL;

    app = first_of(apps, list, removed.s);
    free(list);
    free(text);
  }

  dirs_free(&caches);
  for (int i = 0; !app && i < apps->count; i++) {
    const CTUI_WM_APP *candidate = &apps->apps[i];
    if (candidate->mimetypes && in_list(candidate->mimetypes, type) &&
        !in_list(removed.s, candidate->id)) {
      app = candidate;
    }
  }

  free(removed.s);
  return app;
}

/* type's parents from the subclasses files ("child parent" lines), at
 * most cap, and text/plain for any other text/ type */
static int parents_of(const char *type, char parents[][256], int cap) {
  int count = 0;
  size_t tlen = strlen(type);

  for (const char *line = globs()->subclasses_text;
       line && *line && count < cap;) {
    size_t len = strcspn(line, "\n");
    if (len > tlen + 1 && line[tlen] == ' ' && strncmp(line, type, tlen) == 0 &&
        len - tlen - 1 < 256) {
      snprintf(parents[count++], 256, "%.*s", (int)(len - tlen - 1),
               line + tlen + 1);
    }

    line += len;
    line += *line == '\n';
  }

  if (count < cap && strncmp(type, "text/", 5) == 0 &&
      strcmp(type, "text/plain") != 0) {
    snprintf(parents[count++], 256, "text/plain");
  }

  return count;
}

const CTUI_WM_APP *ctui_wm_mime_default(const CTUI_WM_APPS *apps,
                                        const char *type) {
  /* breadth first over the type and its ancestors, a few deep */
  char queue[16][256];
  int head = 0;
  int tail = 0;

  snprintf(queue[tail++], 256, "%s", type);
  while (head < tail) {
    const char *text = queue[head++];
    const CTUI_WM_APP *app = default_of(apps, text);

    if (app) {
      return app;
    }

    tail += parents_of(text, queue + tail, 16 - tail);
  }

  return NULL;
}

char **ctui_wm_mime_open_argv(const CTUI_WM_APPS *apps, const char *target,
                              const CTUI_WM_APP **app) {
  *app = NULL;
  char type[256];

  if (ctui_wm_mime_type(target, type, sizeof type) != 0) {
    return NULL;
  }

  char *path = file_url_path(target);
  const char *arg = path ? path : target;
  const CTUI_WM_APP *found = ctui_wm_mime_default(apps, type);
  char **argv = found ? ctui_wm_apps_argv_for(found, arg) : NULL;

  if (argv) {
    *app = found;
  }

  else {
    argv = calloc(3, sizeof *argv);
    argv[0] = strdup("xdg-open");
    argv[1] = strdup(arg);
  }

  ctui_logf(E_INF, "[CTUI_WM:MIME] - %s is %s: %s\n", arg, type,
            *app ? (*app)->id : "xdg-open");
  free(path);
  return argv;
}

/* --- ctui-wm open --- */

int ctui_wm_mime_main(int argc, char **argv) {
  int print = argc > 0 && strcmp(argv[0], "--print") == 0;
  if (argc != 1 + print || argv[print][0] == '-') {
    fprintf(stderr, "usage: ctui-wm open [--print] FILE|DIRECTORY|URL\n");
    return 2;
  }

  const char *target = argv[print];
  CTUI_WM_APPS apps = {0};
  ctui_wm_apps_scan(&apps, NULL);
  const CTUI_WM_APP *app = NULL;
  char **cmd = ctui_wm_mime_open_argv(&apps, target, &app);

  if (!cmd) {
    fprintf(stderr, "ctui-wm open: no such file: %s\n", target);
    ctui_wm_apps_free(&apps);
    return 1;
  }

  if (print) {
    char type[256];
    ctui_wm_mime_type(target, type, sizeof type);
    printf("%s\n%s\n", type, app ? app->id : "(none: xdg-open)");

    for (int i = 0; cmd[i]; i++) {
      printf("%s%s", i ? " " : "", cmd[i]);
    }

    printf("\n");
    ctui_wm_apps_argv_free(cmd);
    ctui_wm_apps_free(&apps);

    return 0;
  }

  ctui_wm_apps_free(&apps);
  execvp(cmd[0], cmd);
  fprintf(stderr, "ctui-wm open: can't run %s\n", cmd[0]);
  ctui_wm_apps_argv_free(cmd);

  return 127;
}
