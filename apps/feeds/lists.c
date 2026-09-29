/* ctui-feeds' lists (lists.h): lists.json, a sync's result applied, the
 * feeds' "no longer followed" marks */
#define _POSIX_C_SOURCE 200809L

#include "lists.h"

#include "store_internal.h"
#include "svc.h"

#include "base/json.h"

#include "ctui.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const char *const STATES[] = {"followed", "gone", "dismissed"};

typedef struct {
  CTUI_WM_FEEDS_LIST *v;
  int n, cap;
} LISTS;

static char *dup0(const char *s) { return strdup(s ? s : ""); }

static void list_free(CTUI_WM_FEEDS_LIST *l) {
  free(l->service);
  free(l->kind);
  free(l->account);
  free(l->folder);
  free(l->err);
  for (int k = 0; k < l->nm; k++) {
    free(l->m[k].url);
    free(l->m[k].title);
  }
  free(l->m);
  memset(l, 0, sizeof *l);
}

static void lists_free(LISTS *a) {
  for (int i = 0; i < a->n; i++) {
    list_free(&a->v[i]);
  }
  free(a->v);
  memset(a, 0, sizeof *a);
}

static CTUI_WM_FEEDS_LIST *list_new(LISTS *a) {
  if (a->n == a->cap) {
    int cap = a->cap ? a->cap * 2 : 8;
    CTUI_WM_FEEDS_LIST *n = realloc(a->v, (size_t)cap * sizeof *n);
    if (!n) {
      return NULL;
    }
    a->v = n;
    a->cap = cap;
  }
  CTUI_WM_FEEDS_LIST *l = &a->v[a->n];
  memset(l, 0, sizeof *l);
  return l;
}

static int member_find(const CTUI_WM_FEEDS_LIST *l, const char *url) {
  for (int k = 0; k < l->nm; k++) {
    if (!strcmp(l->m[k].url, url)) {
      return k;
    }
  }
  return -1;
}

static int member_add(CTUI_WM_FEEDS_LIST *l, const char *url, const char *title,
                      int state) {
  if (l->nm == l->capm) {
    int cap = l->capm ? l->capm * 2 : 32;
    CTUI_WM_FEEDS_MEMBER *n = realloc(l->m, (size_t)cap * sizeof *n);
    if (!n) {
      return -1;
    }
    l->m = n;
    l->capm = cap;
  }
  CTUI_WM_FEEDS_MEMBER *m = &l->m[l->nm];
  m->url = dup0(url);
  m->title = dup0(title);
  m->state = state;
  if (!m->url || !m->title) {
    free(m->url);
    free(m->title);
    return -1;
  }
  l->nm++;
  return 0;
}

static int key_is(const CTUI_WM_FEEDS_LIST *l, const char *service,
                  const char *kind, const char *account) {
  return !strcmp(l->service, service) && !strcmp(l->kind, kind) &&
         !strcmp(l->account, account);
}

static int find_in(const LISTS *a, const char *service, const char *kind,
                   const char *account) {
  for (int i = 0; i < a->n; i++) {
    if (key_is(&a->v[i], service, kind, account)) {
      return i;
    }
  }
  return -1;
}

/* --- the file --- */

static const char *jstr(const CTUI_WM_JSON *o, const char *key) {
  return ctui_wm_json_str(ctui_wm_json_get(o, key), NULL);
}

static int state_of(const char *s) {
  for (int i = 0; s && i < 3; i++) {
    if (!strcmp(s, STATES[i])) {
      return i;
    }
  }
  return CTUI_WM_FEEDS_FOLLOWED;
}

/* dir's lists.json into a (none: empty), its inode into *ino: 0, or -1 */
static int lists_parse(const char *dir, LISTS *a, unsigned long long *ino,
                       char *err, size_t err_cap) {
  memset(a, 0, sizeof *a);
  char path[4200];
  snprintf(path, sizeof path, "%s/lists.json", dir);
  struct stat st;
  *ino = stat(path, &st) == 0 ? (unsigned long long)st.st_ino : 0;
  char *text = ctui_wm_feeds_slurp(path, NULL);
  if (!text) {
    if (errno == ENOENT) {
      return 0;
    }
    snprintf(err, err_cap, "%s: %s", path, strerror(errno));
    return -1;
  }
  char perr[128];
  CTUI_WM_JSON *v = ctui_wm_json_parse(text, perr, sizeof perr);
  free(text);
  if (!v) {
    snprintf(err, err_cap, "%s: %s", path, perr);
    return -1;
  }
  const CTUI_WM_JSON *arr = ctui_wm_json_get(v, "lists");
  int r = 0;
  for (int i = 0; arr && arr->type == CTUI_WM_JSON_ARRAY && i < arr->count;
       i++) {
    const CTUI_WM_JSON *o = &arr->items[i];
    const char *svc = jstr(o, "service"), *kind = jstr(o, "kind"),
               *acc = jstr(o, "account");
    if (!svc || !kind || !acc || find_in(a, svc, kind, acc) >= 0) {
      continue;
    }
    CTUI_WM_FEEDS_LIST *l = list_new(a);
    if (!l) {
      r = -1;
      break;
    }
    a->n++;
    l->service = dup0(svc);
    l->kind = dup0(kind);
    l->account = dup0(acc);
    l->folder = dup0(jstr(o, "folder"));
    l->err = dup0(jstr(o, "err"));
    l->synced = ctui_wm_json_llong(ctui_wm_json_get(o, "synced"), 0);
    l->next = ctui_wm_json_llong(ctui_wm_json_get(o, "next"), 0);
    l->fails = ctui_wm_json_int(ctui_wm_json_get(o, "fails"), 0);
    if (!l->service || !l->kind || !l->account || !l->folder || !l->err) {
      r = -1;
      break;
    }
    const CTUI_WM_JSON *m = ctui_wm_json_get(o, "members");
    for (int k = 0; m && m->type == CTUI_WM_JSON_ARRAY && k < m->count; k++) {
      const char *url = jstr(&m->items[k], "url");
      if (!url || !url[0] || member_find(l, url) >= 0) {
        continue;
      }
      if (member_add(l, url, jstr(&m->items[k], "title"),
                     state_of(jstr(&m->items[k], "state"))) != 0) {
        r = -1;
        break;
      }
    }
  }
  ctui_wm_json_free(v);
  if (r != 0) {
    lists_free(a);
    snprintf(err, err_cap, "out of memory");
  }
  return r;
}

static int lists_write(const char *dir, const LISTS *a,
                       unsigned long long *ino) {
  CTUI_WM_BUF b = {0};
  ctui_wm_feeds_put(&b, "{\"lists\": [\n");
  for (int i = 0; i < a->n; i++) {
    const CTUI_WM_FEEDS_LIST *l = &a->v[i];
    ctui_wm_feeds_put(&b, "  {\"service\": ");
    ctui_wm_json_quote(&b, l->service);
    ctui_wm_feeds_put(&b, ", \"kind\": ");
    ctui_wm_json_quote(&b, l->kind);
    ctui_wm_feeds_put(&b, ", \"account\": ");
    ctui_wm_json_quote(&b, l->account);
    ctui_wm_feeds_put(&b, ", \"folder\": ");
    ctui_wm_json_quote(&b, l->folder);
    ctui_wm_buf_printf(&b, ",\n   \"synced\": %lld, \"next\": %lld", l->synced,
                       l->next);
    if (l->fails) {
      ctui_wm_buf_printf(&b, ", \"fails\": %d", l->fails);
    }
    if (l->err[0]) {
      ctui_wm_feeds_put(&b, ", \"err\": ");
      ctui_wm_json_quote(&b, l->err);
    }
    ctui_wm_feeds_put(&b, ",\n   \"members\": [");
    for (int k = 0; k < l->nm; k++) {
      ctui_wm_feeds_put(&b, k ? ",\n    {\"url\": " : "\n    {\"url\": ");
      ctui_wm_json_quote(&b, l->m[k].url);
      if (l->m[k].title[0]) {
        ctui_wm_feeds_put(&b, ", \"title\": ");
        ctui_wm_json_quote(&b, l->m[k].title);
      }
      ctui_wm_buf_printf(&b, ", \"state\": \"%s\"}", STATES[l->m[k].state]);
    }
    ctui_wm_feeds_put(&b, i + 1 < a->n ? "]},\n" : "]}\n");
  }
  ctui_wm_feeds_put(&b, "]}\n");
  if (!b.s) {
    return -1;
  }
  char path[4200];
  snprintf(path, sizeof path, "%s/lists.json", dir);
  int r = ctui_wm_feeds_write_file(path, b.s, b.len, ino);
  free(b.s);
  if (r != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FEEDS] - can't write %s: %s\n", path,
              strerror(errno));
  }
  return r;
}

/* s's lists made a's (a emptied) */
static void take(CTUI_WM_FEEDS *s, LISTS *a) {
  ctui_wm_feeds_lists_free(s);
  s->lists = a->v;
  s->nlists = a->n;
  memset(a, 0, sizeof *a);
  ctui_wm_feeds_lists_mark(s);
}

/* the lists edited: lists.json reread under the lock, edit run on it (0 =
 * write it; -1 = leave it, err set), written, s made to follow */
typedef int (*LEDIT)(LISTS *a, void *ctx, char *err, size_t err_cap);
static int edit(CTUI_WM_FEEDS *s, LEDIT fn, void *ctx, char *err,
                size_t err_cap) {
  int fd = ctui_wm_feeds_lock(s->dir);
  if (fd < 0) {
    snprintf(err, err_cap, "can't lock %s: %s", s->dir, strerror(errno));
    return -1;
  }
  LISTS a;
  int r = lists_parse(s->dir, &a, &s->lists_ino, err, err_cap);
  if (r == 0) {
    r = fn(&a, ctx, err, err_cap);
  }
  if (r == 0 && lists_write(s->dir, &a, &s->lists_ino) != 0) {
    snprintf(err, err_cap, "can't write %s/lists.json: %s", s->dir,
             strerror(errno));
    r = -1;
  }
  if (r == 0) {
    take(s, &a);
  }
  lists_free(&a);
  ctui_wm_feeds_unlock(fd);
  return r;
}

/* --- store.c's part --- */

int ctui_wm_feeds_lists_read(CTUI_WM_FEEDS *s, char *err, size_t err_cap) {
  LISTS a;
  if (lists_parse(s->dir, &a, &s->lists_ino, err, err_cap) != 0) {
    return -1;
  }
  take(s, &a);
  return 0;
}

void ctui_wm_feeds_lists_free(CTUI_WM_FEEDS *s) {
  for (int i = 0; i < s->nlists; i++) {
    list_free(&s->lists[i]);
  }
  free(s->lists);
  s->lists = NULL;
  s->nlists = 0;
}

void ctui_wm_feeds_lists_mark(CTUI_WM_FEEDS *s) {
  for (int i = 0; i < s->n; i++) {
    s->feeds[i].gone = 0;
  }
  for (int li = 0; li < s->nlists; li++) {
    const CTUI_WM_FEEDS_LIST *l = &s->lists[li];
    for (int k = 0; k < l->nm; k++) {
      if (l->m[k].state != CTUI_WM_FEEDS_GONE) {
        continue;
      }
      int f = ctui_wm_feeds_find(s, l->m[k].url);
      if (f >= 0 && !s->feeds[f].gone) {
        s->feeds[f].gone = li + 1;
      }
    }
  }
}

static int edit_dismiss(LISTS *a, void *ctx, char *err, size_t err_cap) {
  (void)err;
  (void)err_cap;
  const char *url = ctx;
  int any = 0;
  for (int i = 0; i < a->n; i++) {
    int k = member_find(&a->v[i], url);
    if (k >= 0 && a->v[i].m[k].state != CTUI_WM_FEEDS_DISMISSED) {
      a->v[i].m[k].state = CTUI_WM_FEEDS_DISMISSED;
      any = 1;
    }
  }
  return any ? 0 : -1; /* nothing to write */
}

void ctui_wm_feeds_lists_dismiss(CTUI_WM_FEEDS *s, const char *url) {
  int any = 0;
  for (int i = 0; i < s->nlists && !any; i++) {
    any = member_find(&s->lists[i], url) >= 0;
  }
  char err[256];
  if (any) {
    edit(s, edit_dismiss, (void *)url, err, sizeof err);
  }
}

/* --- lists.h --- */

int ctui_wm_feeds_lists_reload(CTUI_WM_FEEDS *s, char *err, size_t err_cap) {
  int fd = ctui_wm_feeds_lock(s->dir);
  int r = ctui_wm_feeds_lists_read(s, err, err_cap);
  ctui_wm_feeds_unlock(fd);
  return r;
}

int ctui_wm_feeds_list_find(const CTUI_WM_FEEDS *s, const char *service,
                            const char *kind, const char *account) {
  for (int i = 0; i < s->nlists; i++) {
    if (key_is(&s->lists[i], service, kind, account)) {
      return i;
    }
  }
  return -1;
}

void ctui_wm_feeds_list_label(const CTUI_WM_FEEDS_LIST *l, char *out,
                              size_t cap) {
  const CTUI_WM_FEEDS_SVC *svc = ctui_wm_feeds_svc_find(l->service);
  /* a file's (YouTube's Takeout) under $HOME: ~/... */
  const char *home = getenv("HOME"), *acc = l->account;
  size_t hn = home ? strlen(home) : 0;
  int tilde = hn > 1 && !strncmp(acc, home, hn) && acc[hn] == '/';
  snprintf(out, cap, "%s %s: %s%s", svc ? svc->title : l->service, l->kind,
           tilde ? "~" : "", tilde ? acc + hn : acc);
}

int ctui_wm_feeds_list_count(const CTUI_WM_FEEDS_LIST *l, int state) {
  int n = 0;
  for (int k = 0; k < l->nm; k++) {
    n += l->m[k].state == state;
  }
  return n;
}

long long ctui_wm_feeds_list_due_in(const CTUI_WM_FEEDS_LIST *l,
                                    long long now) {
  return (l->next ? l->next : l->synced + CTUI_WM_FEEDS_LIST_EVERY) - now;
}

static void schedule(CTUI_WM_FEEDS_LIST *l, int failed, long long now) {
  long long wait = CTUI_WM_FEEDS_LIST_EVERY;
  if (!failed) {
    l->fails = 0;
  } else {
    if (l->fails < 1000) {
      l->fails++;
    }
    wait = 30 * 60;
    for (int k = 1; k < l->fails && wait < CTUI_WM_FEEDS_LIST_EVERY; k++) {
      wait *= 2;
    }
    if (wait > CTUI_WM_FEEDS_LIST_EVERY) {
      wait = CTUI_WM_FEEDS_LIST_EVERY;
    }
  }
  l->next = now + wait;
}

/* a sync's follows applied to l: new ones followed, gone ones back,
 * missing ones gone (dismissed ones stay so) */
static int apply(CTUI_WM_FEEDS_LIST *l, const CTUI_WM_FEEDS_FOLLOW *f, int n,
                 const unsigned char *pick) {
  unsigned char *seen = calloc((size_t)(l->nm + n + 1), 1);
  if (!seen) {
    return -1;
  }
  for (int i = 0; i < n; i++) {
    int k = member_find(l, f[i].url);
    if (k < 0) {
      if (member_add(l, f[i].url, f[i].title,
                     !pick || pick[i] ? CTUI_WM_FEEDS_FOLLOWED
                                      : CTUI_WM_FEEDS_DISMISSED) != 0) {
        free(seen);
        return -1;
      }
      k = l->nm - 1;
    } else {
      if (l->m[k].state == CTUI_WM_FEEDS_GONE) {
        l->m[k].state = CTUI_WM_FEEDS_FOLLOWED;
      }
      if (f[i].title && f[i].title[0] && strcmp(l->m[k].title, f[i].title)) {
        char *t = strdup(f[i].title);
        if (t) {
          free(l->m[k].title);
          l->m[k].title = t;
        }
      }
    }
    seen[k] = 1;
  }
  for (int k = 0; k < l->nm; k++) {
    if (!seen[k] && l->m[k].state == CTUI_WM_FEEDS_FOLLOWED) {
      l->m[k].state = CTUI_WM_FEEDS_GONE;
    }
  }
  free(seen);
  return 0;
}

typedef struct {
  const char *service, *kind, *account, *folder;
  const CTUI_WM_FEEDS_FOLLOW *f;
  int n;
  const unsigned char *pick;
  const char *fail;
  long long now;
  int adding;
  /* out: the list's folder and its followed members, copied */
  char out_folder[256];
  CTUI_WM_FEEDS_FOLLOW *want;
  int nwant;
} SYNC;

static int edit_sync(LISTS *a, void *ctx, char *err, size_t err_cap) {
  SYNC *y = ctx;
  int i = find_in(a, y->service, y->kind, y->account);
  CTUI_WM_FEEDS_LIST *l;
  if (y->adding) {
    if (i >= 0) {
      snprintf(err, err_cap, "that list is kept already");
      return -1;
    }
    l = list_new(a);
    if (!l) {
      snprintf(err, err_cap, "out of memory");
      return -1;
    }
    a->n++;
    l->service = dup0(y->service);
    l->kind = dup0(y->kind);
    l->account = dup0(y->account);
    l->folder = dup0(y->folder);
    l->err = dup0(NULL);
    if (!l->service || !l->kind || !l->account || !l->folder || !l->err) {
      snprintf(err, err_cap, "out of memory");
      return -1;
    }
  } else if (i < 0) {
    snprintf(err, err_cap, "the list is gone");
    return -1;
  } else {
    l = &a->v[i];
  }
  if (y->fail) {
    char *e = dup0(y->fail);
    if (e) {
      free(l->err);
      l->err = e;
    }
    schedule(l, 1, y->now);
    return 0;
  }
  if (apply(l, y->f, y->n, y->pick) != 0) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  free(l->err);
  l->err = dup0(NULL);
  l->synced = y->now;
  schedule(l, 0, y->now);
  snprintf(y->out_folder, sizeof y->out_folder, "%s", l->folder);
  y->want = calloc((size_t)(l->nm + 1), sizeof *y->want);
  if (!y->want) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  for (int k = 0; k < l->nm; k++) {
    if (l->m[k].state == CTUI_WM_FEEDS_FOLLOWED) {
      /* pointers into the list: copied before the edit lets it go */
      y->want[y->nwant].url = strdup(l->m[k].url);
      y->want[y->nwant].title = strdup(l->m[k].title);
      if (!y->want[y->nwant].url || !y->want[y->nwant].title) {
        free(y->want[y->nwant].url);
        free(y->want[y->nwant].title);
        continue;
      }
      y->nwant++;
    }
  }
  return 0;
}

static void want_free(SYNC *y) {
  for (int k = 0; k < y->nwant; k++) {
    free(y->want[k].url);
    free(y->want[k].title);
  }
  free(y->want);
}

/* the followed members not subscribed yet, subscribed (their names into
 * names): how many, or -1 */
static int subscribe(CTUI_WM_FEEDS *s, SYNC *y, CTUI_WM_BUF *names, char *err,
                     size_t err_cap) {
  if (!y->want) {
    return 0; /* a failed sync's: nothing to want */
  }
  int k = 0;
  for (int i = 0; i < y->nwant; i++) {
    if (ctui_wm_feeds_find(s, y->want[i].url) < 0) {
      y->want[k++] = y->want[i];
    } else {
      free(y->want[i].url);
      free(y->want[i].title);
    }
  }
  y->nwant = k;
  int added = ctui_wm_feeds_add_many(s, y->want, y->nwant,
                                     y->out_folder[0] ? y->out_folder : NULL,
                                     err, err_cap);
  for (int i = 0; names && added > 0 && i < y->nwant; i++) {
    ctui_wm_buf_printf(names, "%s%s", names->len ? ", " : "",
                       y->want[i].title && y->want[i].title[0]
                           ? y->want[i].title
                           : y->want[i].url);
  }
  return added;
}

int ctui_wm_feeds_list_add(CTUI_WM_FEEDS *s, const char *service,
                           const char *kind, const char *account,
                           const char *folder, const CTUI_WM_FEEDS_FOLLOW *f,
                           int n, const unsigned char *pick, long long now,
                           char *err, size_t err_cap) {
  SYNC y = {.service = service,
            .kind = kind,
            .account = account,
            .folder = folder,
            .f = f,
            .n = n,
            .pick = pick,
            .now = now,
            .adding = 1};
  int r = edit(s, edit_sync, &y, err, err_cap);
  if (r == 0) {
    r = subscribe(s, &y, NULL, err, err_cap);
  }
  want_free(&y);
  return r;
}

int ctui_wm_feeds_list_synced(CTUI_WM_FEEDS *s, int i,
                              const CTUI_WM_FEEDS_FOLLOW *f, int n,
                              const char *fail, long long now,
                              CTUI_WM_BUF *names, char *err, size_t err_cap) {
  if (i < 0 || i >= s->nlists) {
    snprintf(err, err_cap, "no such list");
    return -1;
  }
  /* the key copied: the edit replaces s's lists */
  char service[64], kind[64], account[256];
  snprintf(service, sizeof service, "%s", s->lists[i].service);
  snprintf(kind, sizeof kind, "%s", s->lists[i].kind);
  snprintf(account, sizeof account, "%s", s->lists[i].account);
  SYNC y = {.service = service,
            .kind = kind,
            .account = account,
            .f = f,
            .n = n,
            .fail = fail,
            .now = now};
  int r = edit(s, edit_sync, &y, err, err_cap);
  if (r == 0 && fail) {
    snprintf(err, err_cap, "%s", fail);
    r = -1;
  } else if (r == 0) {
    r = subscribe(s, &y, names, err, err_cap);
  }
  want_free(&y);
  return r;
}

typedef struct {
  const char *service, *kind, *account;
} KEY;

static int edit_remove(LISTS *a, void *ctx, char *err, size_t err_cap) {
  KEY *k = ctx;
  int i = find_in(a, k->service, k->kind, k->account);
  if (i < 0) {
    snprintf(err, err_cap, "the list is gone");
    return -1;
  }
  list_free(&a->v[i]);
  memmove(&a->v[i], &a->v[i + 1], (size_t)(a->n - i - 1) * sizeof *a->v);
  a->n--;
  return 0;
}

int ctui_wm_feeds_list_remove(CTUI_WM_FEEDS *s, int i, char *err,
                              size_t err_cap) {
  if (i < 0 || i >= s->nlists) {
    snprintf(err, err_cap, "no such list");
    return -1;
  }
  char service[64], kind[64], account[256];
  snprintf(service, sizeof service, "%s", s->lists[i].service);
  snprintf(kind, sizeof kind, "%s", s->lists[i].kind);
  snprintf(account, sizeof account, "%s", s->lists[i].account);
  KEY k = {service, kind, account};
  return edit(s, edit_remove, &k, err, err_cap);
}
