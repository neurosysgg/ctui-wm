/* Filter lists (filter.h): the subscribed ones -- which (the lists file,
 * else uBlock Origin's defaults), their kept copies (lists.d/, each with
 * its !#include files put in), when each is due, and fetching those due
 * on the caller's fetcher. */
#define _POSIX_C_SOURCE 200809L

#include "web/filter_internal.h"

#include "json/buf.h"

#include "ctui.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

const char *const CTUI_WM_FILTER_LISTS_DEFAULT[] = {
    "https://ublockorigin.github.io/uAssets/filters/filters.txt",
    "https://ublockorigin.github.io/uAssets/filters/privacy.txt",
    "https://easylist.to/easylist/easylist.txt",
    "https://easylist.to/easylist/easyprivacy.txt",
    "https://pgl.yoyo.org/adservers/serverlist.php?hostformat=hosts&"
    "showintro=1&mimetype=plaintext",
    NULL};

/* a kept copy waits this long when it doesn't say (! Expires:), and
 * at least / at most this long whatever it says */
#define EXPIRES_DEFAULT (4 * 86400LL)
#define EXPIRES_MIN 3600LL
#define EXPIRES_MAX (14 * 86400LL)
/* a list (with its includes) at most */
#define LIST_MAX (32u << 20)
#define LIST_TIMEOUT_MS 60000
#define INCLUDES_MAX 32

/* path's bytes (malloc'd, NUL-ended), NULL none */
static char *slurp(const char *path, size_t *size) {
  FILE *file = fopen(path, "rb");
  if (!file) {
    return NULL;
  }

  CTUI_BUF buf = {0};
  char chunk[65536];

  for (;;) {
    size_t got = fread(chunk, 1, sizeof chunk, file);
    ctui_buf_add(&buf, chunk, got);

    if (got < sizeof chunk || buf.len >= LIST_MAX) {
      break; /* its end (or an error: what came is kept) */
    }
  }

  fclose(file);
  if (!buf.s) {
    buf.s = strdup("");
  }

  *size = buf.len;
  return buf.s;
}

void ctui_wm_filter_list_path(const char *dir, const char *url, char *out,
                              size_t cap) {
  snprintf(out, cap, "%s/lists.d/%016llx.txt", dir,
           (unsigned long long)ctui_wm_filter_hash(url, strlen(url)));
}

/* "! Name: value" in a list's head (its first 64 lines) into out */
static int header(const char *text, size_t text_len, const char *name,
                  char *out, size_t cap) {
  size_t nl = strlen(name);
  for (size_t i = 0, line = 0; i < text_len && line < 64; line++) {
    size_t end = i;
    while (end < text_len && text[end] != '\n') {
      end++;
    }

    const char *str = text + i;
    size_t len = end - i;

    i = end + 1;
    while (len && (*str == '!' || *str == '#' || *str == ' ')) {
      str++;
      len--;
    }

    if (len > nl && !strncasecmp(str, name, nl) && str[nl] == ':') {
      str += nl + 1;
      len -= nl + 1;

      while (len && isspace((unsigned char)*str)) {
        str++;
        len--;
      }

      while (len && isspace((unsigned char)str[len - 1])) {
        len--;
      }

      snprintf(out, cap, "%.*s", (int)len, str);
      return 1;
    }
  }

  return 0;
}

long long ctui_wm_filter_list_expires(const char *text, size_t len) {
  char value[64];
  long long seconds = EXPIRES_DEFAULT;

  if (header(text, len, "Expires", value, sizeof value)) {
    char unit[16] = "";
    long long number = 0;

    if (sscanf(value, "%lld %15s", &number, unit) >= 1 && number > 0) {
      seconds = !strncasecmp(unit, "hour", 4) ? number * 3600 : number * 86400;
    }
  }

  return seconds < EXPIRES_MIN   ? EXPIRES_MIN
         : seconds > EXPIRES_MAX ? EXPIRES_MAX
                                 : seconds;
}

/* the list at url's name: its kept copy's title, else its address's last
 * part */
static void title_of(const char *url, const char *text, size_t len, char *out,
                     size_t cap) {
  if (text && header(text, len, "Title", out, cap) && out[0]) {
    return;
  }

  if (strstr(url, "pgl.yoyo.org/adservers/")) {
    snprintf(out, cap, "Peter Lowe's Ad and tracking server list");
    return;
  }

  const char *found = strchr(url, '?');
  size_t text_len = found ? (size_t)(found - url) : strlen(url);
  const char *str = url;

  for (size_t i = 0; i < text_len; i++) {
    if (url[i] == '/' && i + 1 < text_len) {
      str = url + i + 1;
    }
  }

  snprintf(out, cap, "%.*s", (int)(url + text_len - str), str);
}

/* the lists file's addresses (NULL-terminated, malloc'd), or the
 * defaults' when there's none: their count, -1 without memory */
static int urls(const char *dir, char ***out) {
  char path[4096];
  snprintf(path, sizeof path, "%s/lists", dir);
  size_t size = 0;
  char *text = slurp(path, &size);
  char **values = NULL;
  int slot = 0;

  for (size_t i = 0;
       text ? i < size : CTUI_WM_FILTER_LISTS_DEFAULT[slot] != NULL;) {
    const char *url;
    size_t len;

    if (text) {
      size_t end = i;
      while (end < size && text[end] != '\n') {
        end++;
      }

      url = text + i;
      len = end - i;
      i = end + 1;

      while (len && isspace((unsigned char)*url)) {
        url++;
        len--;
      }

      while (len && isspace((unsigned char)url[len - 1])) {
        len--;
      }

      if (!len || *url == '!' || *url == '#') {
        continue;
      }
    }

    else {
      url = CTUI_WM_FILTER_LISTS_DEFAULT[slot];
      len = strlen(url);
    }

    char **x = realloc(values, sizeof *x * (size_t)(slot + 2));
    if (!x || !(x[slot] = strndup(url, len))) {
      free(x ? x : values);
      free(text);
      return -1;
    }

    values = x;
    values[++slot] = NULL;
  }

  free(text);
  *out = values;
  return slot;
}

static void urls_free(char **values) {
  for (int i = 0; values && values[i]; i++) {
    free(values[i]);
  }

  free(values);
}

int ctui_wm_filter_lists_read(const char *dir, CTUI_WM_FILTER_LIST **out) {
  char **values = NULL;
  int count = urls(dir, &values);

  *out = NULL;
  if (count <= 0) {
    return count;
  }

  CTUI_WM_FILTER_LIST *list = calloc((size_t)count, sizeof *list);
  if (!list) {
    urls_free(values);
    return -1;
  }

  for (int i = 0; i < count; i++) {
    list[i].url = values[i];
    char path[4096];
    ctui_wm_filter_list_path(dir, values[i], path, sizeof path);
    struct stat file_info;
    size_t len = 0;
    char *text = stat(path, &file_info) == 0 ? slurp(path, &len) : NULL;

    list[i].fetched = text ? (long long)file_info.st_mtime : 0;
    list[i].bytes = text ? (long long)len : 0;
    list[i].expires =
        text ? ctui_wm_filter_list_expires(text, len) : EXPIRES_DEFAULT;
    title_of(values[i], text, len, list[i].title, sizeof list[i].title);
    free(text);
  }

  free(values); /* the strings are the lists' now */
  *out = list;
  return count;
}

void ctui_wm_filter_lists_free(CTUI_WM_FILTER_LIST *list, int count) {
  for (int i = 0; list && i < count; i++) {
    free(list[i].url);
  }

  free(list);
}

int ctui_wm_filter_list_due(const CTUI_WM_FILTER_LIST *list, long long now) {
  return !list->fetched || now - list->fetched >= list->expires ||
         now < list->fetched;
}

/* path's folder made */
static int folder(const char *path) {
  return mkdir(path, 0700) == 0 || errno == EEXIST ? 0 : -1;
}

/* text (`len` bytes) written to path whole, or not at all: 0, or -1 */
static int write_whole(const char *path, const char *text, size_t len) {
  char tmp[4200];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  FILE *file = fopen(tmp, "w");

  if (!file) {
    return -1;
  }

  int bad = fwrite(text, 1, len, file) != len;
  bad |= fclose(file) != 0;

  if (bad || rename(tmp, path) != 0) {
    remove(tmp);
    return -1;
  }

  return 0;
}

int ctui_wm_filter_lists_set(const char *dir, const char *url, int on) {
  char **values = NULL;
  int count = urls(dir, &values);

  if (count < 0) {
    return -1;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "%s",
                  "! ctui-web's subscribed filter lists, one address a line "
                  "(`ctui-web filters\n! subscribe URL` / `unsubscribe "
                  "URL`); without this file, uBlock Origin's\n! defaults\n");
  int had = 0;

  for (int i = 0; i < count; i++) {
    if (!strcmp(values[i], url)) {
      had = 1;
      if (!on) {
        continue;
      }
    }

    ctui_buf_printf(&buf, "%s\n", values[i]);
  }

  if (on && !had) {
    ctui_buf_printf(&buf, "%s\n", url);
  }

  urls_free(values);
  char path[4096];
  snprintf(path, sizeof path, "%s/lists", dir);
  int rc = !on && !had                 ? 1
           : folder(dir) == 0 && buf.s ? write_whole(path, buf.s, buf.len)
                                       : -1;

  free(buf.s);
  return rc;
}

/* --- the !#include lines --- */

/* name (`len` bytes) one a list may include: a file beside it (uBlock
 * Origin's rule: no other folder, no other site) */
static int includable(const char *name, size_t len) {
  if (!len || len >= 128 || name[0] == '.') {
    return 0;
  }

  for (size_t i = 0; i < len; i++) {
    if (!isalnum((unsigned char)name[i]) && !strchr("-_.", name[i])) {
      return 0;
    }
  }

  return 1;
}

/* each !#include line of text (outside a false !#if) to fn: its name, `len`
 * bytes; the line's start and end in text */
static void each_include(const char *text, size_t len,
                         void (*fn)(void *ctx, const char *name,
                                    size_t name_len, size_t start, size_t end),
                         void *ctx) {
  FILTER_IFS ifs = {0};
  for (size_t i = 0; i < len;) {
    size_t stop = i;
    while (stop < len && text[stop] != '\n') {
      stop++;
    }

    size_t line_from = i;
    size_t line_to = stop;

    while (line_from < line_to && isspace((unsigned char)text[line_from])) {
      line_from++;
    }

    while (line_to > line_from && isspace((unsigned char)text[line_to - 1])) {
      line_to--;
    }

    if (line_to - line_from > 11 &&
        !strncmp(text + line_from, "!#include ", 10)) {
      const char *name_at = text + line_from + 10;
      while (name_at < text + line_to && *name_at == ' ') {
        name_at++;
      }

      if (ctui_wm_filter_ifs_on(&ifs) &&
          includable(name_at, (size_t)(text + line_to - name_at))) {
        fn(ctx, name_at, (size_t)(text + line_to - name_at), i, stop);
      }
    }

    else {
      ctui_wm_filter_ifs_line(&ifs, text + line_from, line_to - line_from);
    }

    i = stop + 1;
  }
}

/* --- fetching those due --- */

typedef struct {
  char name[128];
  unsigned job;
  char *body; /* what came (NULL: failed, or still coming) */
  size_t len;
  int came;
} INCLUDE;

typedef struct {
  char *url;
  unsigned job; /* the list's, while it comes */
  char *body;
  size_t len;
  INCLUDE inc[INCLUDES_MAX];
  int ninc;
  int state; /* 0 coming, 1 its includes coming, 2 kept, 3 failed */
  char said[256];
} ONE;

struct CTUI_WM_FILTER_UPDATE {
  CTUI_WM_FETCH *fx;
  char dir[4096];
  ONE *lists;
  int n;
};

static unsigned ask(CTUI_WM_FILTER_UPDATE *update, const char *url) {
  CSERVE_HTTP_REQ req = {
      .url = url, .timeout_ms = LIST_TIMEOUT_MS, .max = LIST_MAX};
  return ctui_wm_fetch_get(update->fx, &req, 0, update);
}

CTUI_WM_FILTER_UPDATE *ctui_wm_filter_update_start(CTUI_WM_FETCH *fetch,
                                                   const char *dir, int force,
                                                   long long now) {
  CTUI_WM_FILTER_LIST *list;
  int count = ctui_wm_filter_lists_read(dir, &list);
  CTUI_WM_FILTER_UPDATE *update = count > 0 ? calloc(1, sizeof *update) : NULL;

  if (update) {
    update->lists = calloc((size_t)count, sizeof *update->lists);
  }

  if (!update || !update->lists) {
    free(update);
    ctui_wm_filter_lists_free(list, count);
    return NULL;
  }

  update->fx = fetch;
  snprintf(update->dir, sizeof update->dir, "%s", dir);

  for (int i = 0; i < count; i++) {
    if (!force && !ctui_wm_filter_list_due(&list[i], now)) {
      continue;
    }

    ONE *one = &update->lists[update->n];
    one->url = list[i].url;
    list[i].url = NULL;

    if (!(one->job = ask(update, one->url))) {
      free(one->url);
      continue;
    }

    update->n++;
  }

  ctui_wm_filter_lists_free(list, count);
  if (!update->n) {
    ctui_wm_filter_update_free(update);
    return NULL;
  }

  ctui_logf(E_INF, "[CTUI_WM:FILTER] - %d filter list(s) due: fetching\n",
            update->n);
  return update;
}

/* the address of name beside the list at url into out: 0, or -1 */
static int beside(const char *url, const char *name, size_t name_len, char *out,
                  size_t cap) {
  const char *found = strchr(url, '?');
  size_t len = found ? (size_t)(found - url) : strlen(url);

  while (len && url[len - 1] != '/') {
    len--;
  }

  return len && snprintf(out, cap, "%.*s%.*s", (int)len, url, (int)name_len,
                         name) < (int)cap
             ? 0
             : -1;
}

static void add_include(void *ctx, const char *name, size_t name_len,
                        size_t line_from, size_t end) {
  (void)line_from;
  (void)end;
  ONE *one = ctx;

  if (one->ninc < INCLUDES_MAX) {
    snprintf(one->inc[one->ninc++].name, sizeof one->inc->name, "%.*s",
             (int)name_len, name);
  }
}

typedef struct {
  ONE *o;
  CTUI_BUF *b;
  size_t at; /* text kept up to here */
  const char *text;
  size_t n;
} ASSEMBLY;

static void put_include(void *ctx, const char *name, size_t name_len,
                        size_t line_from, size_t end) {
  ASSEMBLY *x = ctx;
  ctui_buf_add(x->b, x->text + x->at, line_from - x->at);
  x->at = end < x->n ? end + 1 : end;

  for (int i = 0; i < x->o->ninc; i++) {
    INCLUDE *in = &x->o->inc[i];
    if (strlen(in->name) == name_len && !strncmp(in->name, name, name_len)) {
      ctui_buf_printf(x->b, "! included: %s%s\n", in->name,
                      in->body ? "" : " (it couldn't be fetched)");
      if (in->body) {
        ctui_buf_add(x->b, in->body, in->len);
        ctui_buf_add(x->b, "\n", 1);
      }

      return;
    }
  }
}

/* `one`'s list with its includes put in, kept */
static void keep(CTUI_WM_FILTER_UPDATE *update, ONE *one) {
  CTUI_BUF buf = {0};
  ASSEMBLY x = {.o = one, .b = &buf, .text = one->body, .n = one->len};

  each_include(one->body, one->len, put_include, &x);
  ctui_buf_add(&buf, one->body + x.at, one->len - x.at);
  char path[4096];
  char lists_dir[4096];

  snprintf(lists_dir, sizeof lists_dir, "%s/lists.d", update->dir);
  ctui_wm_filter_list_path(update->dir, one->url, path, sizeof path);
  char title[96];

  title_of(one->url, buf.s, buf.len, title, sizeof title);
  if (buf.s && folder(update->dir) == 0 && folder(lists_dir) == 0 &&
      write_whole(path, buf.s, buf.len) == 0) {
    one->state = 2;
    snprintf(one->said, sizeof one->said, "%s: kept (%zu KB%s)", title,
             buf.len >> 10, one->ninc ? ", its includes in" : "");
  }

  else {
    one->state = 3;
    snprintf(one->said, sizeof one->said, "%s: can't be written to %s", title,
             path);
  }

  ctui_logf(E_INF, "[CTUI_WM:FILTER] - %s\n", one->said);
  free(buf.s);
}

/* a list's text, not a web page or an error's: its first line isn't
 * markup */
static int list_like(const char *text, size_t len) {
  size_t i = 0;
  while (i < len && isspace((unsigned char)text[i])) {
    i++;
  }

  return i < len && text[i] != '<';
}

int ctui_wm_filter_update_take(CTUI_WM_FILTER_UPDATE *update,
                               CTUI_WM_FETCHED *fetched) {
  if (!update || fetched->ctx != update) {
    return 0;
  }

  for (int i = 0; i < update->n; i++) {
    ONE *list = &update->lists[i];
    if (list->state == 0 && list->job == fetched->id) {
      list->job = 0;
      if (fetched->status != 200 || !fetched->body ||
          !list_like(fetched->body, fetched->len)) {
        list->state = 3;
        if (fetched->status && fetched->status != 200) {
          snprintf(list->said, sizeof list->said, "%s: HTTP %d", list->url,
                   fetched->status);
        }

        else {
          snprintf(list->said, sizeof list->said, "%s: %s", list->url,
                   fetched->err[0] ? fetched->err : "not a filter list");
        }

        ctui_logf(E_WRN, "[CTUI_WM:FILTER] - %s\n", list->said);
        break;
      }

      list->body = fetched->body;
      list->len = fetched->len;
      fetched->body = NULL;
      each_include(list->body, list->len, add_include, list);
      list->state = 1;

      for (int k = 0; k < list->ninc; k++) {
        char url[4096];
        if (beside(list->url, list->inc[k].name, strlen(list->inc[k].name), url,
                   sizeof url) != 0 ||
            !(list->inc[k].job = ask(update, url))) {
          list->inc[k].came = 1;
        }
      }
    }

    else if (list->state == 1) {
      for (int k = 0; k < list->ninc; k++) {
        INCLUDE *in = &list->inc[k];
        if (!in->came && in->job == fetched->id) {
          in->came = 1;
          in->job = 0;

          if (fetched->status == 200 && fetched->body &&
              list_like(fetched->body, fetched->len)) {
            in->body = fetched->body;
            in->len = fetched->len;
            fetched->body = NULL;
          }
        }
      }
    }

    else {
      continue;
    }

    if (list->state == 1) {
      int all = 1;
      for (int k = 0; k < list->ninc; k++) {
        all &= list->inc[k].came;
      }

      if (all) {
        keep(update, list);
      }
    }
  }

  ctui_wm_fetched_free(fetched);
  return 1;
}

int ctui_wm_filter_update_done(const CTUI_WM_FILTER_UPDATE *update, int *kept,
                               int *failed) {
  int kept_count = 0;
  int failed_count = 0;
  int left = 0;

  for (int i = 0; update && i < update->n; i++) {
    kept_count += update->lists[i].state == 2;
    failed_count += update->lists[i].state == 3;
    left += update->lists[i].state < 2;
  }

  if (kept) {
    *kept = kept_count;
  }

  if (failed) {
    *failed = failed_count;
  }

  return !left;
}

const char *ctui_wm_filter_update_said(const CTUI_WM_FILTER_UPDATE *update,
                                       int i) {
  return update && i >= 0 && i < update->n ? update->lists[i].said : NULL;
}

void ctui_wm_filter_update_free(CTUI_WM_FILTER_UPDATE *update) {
  if (!update) {
    return;
  }

  for (int i = 0; i < update->n; i++) {
    ONE *list = &update->lists[i];
    if (list->job) {
      ctui_wm_fetch_cancel(update->fx, list->job);
    }

    for (int k = 0; k < list->ninc; k++) {
      if (list->inc[k].job) {
        ctui_wm_fetch_cancel(update->fx, list->inc[k].job);
      }

      free(list->inc[k].body);
    }

    free(list->url);
    free(list->body);
  }

  free(update->lists);
  free(update);
}
