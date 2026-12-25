/* ctui-feeds' lists (lists.h): lists.json, a sync's result applied, the
 * feeds' "no longer followed" marks */
#define _POSIX_C_SOURCE 200809L

#include "lists.h"

#include "store_internal.h"
#include "svc.h"

#include "json/json.h"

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

static char *dup0(const char *text) { return strdup(text ? text : ""); }

static void list_free(CTUI_WM_FEEDS_LIST *list) {
  free(list->service);
  free(list->kind);
  free(list->account);
  free(list->folder);
  free(list->err);

  for (int k = 0; k < list->nm; k++) {
    free(list->m[k].url);
    free(list->m[k].title);
  }

  free(list->m);
  memset(list, 0, sizeof *list);
}

static void lists_free(LISTS *lists) {
  for (int i = 0; i < lists->n; i++) {
    list_free(&lists->v[i]);
  }

  free(lists->v);
  memset(lists, 0, sizeof *lists);
}

static CTUI_WM_FEEDS_LIST *list_new(LISTS *lists) {
  if (lists->n == lists->cap) {
    int cap = lists->cap ? lists->cap * 2 : 8;
    CTUI_WM_FEEDS_LIST *feeds_list =
        realloc(lists->v, (size_t)cap * sizeof *feeds_list);

    if (!feeds_list) {
      return NULL;
    }

    lists->v = feeds_list;
    lists->cap = cap;
  }

  CTUI_WM_FEEDS_LIST *list = &lists->v[lists->n];
  memset(list, 0, sizeof *list);
  return list;
}

static int member_find(const CTUI_WM_FEEDS_LIST *list, const char *url) {
  for (int k = 0; k < list->nm; k++) {
    if (!strcmp(list->m[k].url, url)) {
      return k;
    }
  }

  return -1;
}

static int member_add(CTUI_WM_FEEDS_LIST *list, const char *url,
                      const char *title, int state) {
  if (list->nm == list->capm) {
    int cap = list->capm ? list->capm * 2 : 32;
    CTUI_WM_FEEDS_MEMBER *member =
        realloc(list->m, (size_t)cap * sizeof *member);

    if (!member) {
      return -1;
    }

    list->m = member;
    list->capm = cap;
  }

  CTUI_WM_FEEDS_MEMBER *feeds_member = &list->m[list->nm];
  feeds_member->url = dup0(url);
  feeds_member->title = dup0(title);
  feeds_member->state = state;

  if (!feeds_member->url || !feeds_member->title) {
    free(feeds_member->url);
    free(feeds_member->title);
    return -1;
  }

  list->nm++;
  return 0;
}

static int key_is(const CTUI_WM_FEEDS_LIST *list, const char *service,
                  const char *kind, const char *account) {
  return !strcmp(list->service, service) && !strcmp(list->kind, kind) &&
         !strcmp(list->account, account);
}

static int find_in(const LISTS *lists, const char *service, const char *kind,
                   const char *account) {
  for (int i = 0; i < lists->n; i++) {
    if (key_is(&lists->v[i], service, kind, account)) {
      return i;
    }
  }

  return -1;
}

/* --- the file --- */

static const char *jstr(const CTUI_JSON *object, const char *key) {
  return ctui_json_str(ctui_json_get(object, key), NULL);
}

static int state_of(const char *text) {
  for (int i = 0; text && i < 3; i++) {
    if (!strcmp(text, STATES[i])) {
      return i;
    }
  }

  return CTUI_WM_FEEDS_FOLLOWED;
}

/* dir's lists.json into a (none: empty), its inode into *ino: 0, or -1 */
static int lists_parse(const char *dir, LISTS *lists, unsigned long long *ino,
                       char *err, size_t err_cap) {
  memset(lists, 0, sizeof *lists);
  char path[4200];
  snprintf(path, sizeof path, "%s/lists.json", dir);
  struct stat file_info;
  *ino = stat(path, &file_info) == 0 ? (unsigned long long)file_info.st_ino : 0;

  char *text = ctui_wm_feeds_slurp(path, NULL);
  if (!text) {
    if (errno == ENOENT) {
      return 0;
    }

    snprintf(err, err_cap, "%s: %s", path, strerror(errno));
    return -1;
  }

  char perr[128];
  CTUI_JSON *value = ctui_json_parse(text, perr, sizeof perr);

  free(text);
  if (!value) {
    snprintf(err, err_cap, "%s: %s", path, perr);
    return -1;
  }

  const CTUI_JSON *arr = ctui_json_get(value, "lists");
  int result = 0;

  for (int i = 0; arr && arr->type == CTUI_JSON_ARRAY && i < arr->count; i++) {
    const CTUI_JSON *object = &arr->items[i];
    const char *svc = jstr(object, "service");
    const char *kind = jstr(object, "kind");
    const char *acc = jstr(object, "account");

    if (!svc || !kind || !acc || find_in(lists, svc, kind, acc) >= 0) {
      continue;
    }

    CTUI_WM_FEEDS_LIST *list = list_new(lists);
    if (!list) {
      result = -1;
      break;
    }

    lists->n++;
    list->service = dup0(svc);
    list->kind = dup0(kind);
    list->account = dup0(acc);
    list->folder = dup0(jstr(object, "folder"));
    list->err = dup0(jstr(object, "err"));
    list->synced = ctui_json_llong(ctui_json_get(object, "synced"), 0);
    list->next = ctui_json_llong(ctui_json_get(object, "next"), 0);
    list->fails = ctui_json_int(ctui_json_get(object, "fails"), 0);

    if (!list->service || !list->kind || !list->account || !list->folder ||
        !list->err) {
      result = -1;
      break;
    }

    const CTUI_JSON *member = ctui_json_get(object, "members");
    for (int k = 0;
         member && member->type == CTUI_JSON_ARRAY && k < member->count; k++) {
      const char *url = jstr(&member->items[k], "url");
      if (!url || !url[0] || member_find(list, url) >= 0) {
        continue;
      }

      if (member_add(list, url, jstr(&member->items[k], "title"),
                     state_of(jstr(&member->items[k], "state"))) != 0) {
        result = -1;
        break;
      }
    }
  }

  ctui_json_free(value);
  if (result != 0) {
    lists_free(lists);
    snprintf(err, err_cap, "out of memory");
  }

  return result;
}

static int lists_write(const char *dir, const LISTS *lists,
                       unsigned long long *ino) {
  CTUI_BUF buf = {0};
  ctui_wm_feeds_put(&buf, "{\"lists\": [\n");

  for (int i = 0; i < lists->n; i++) {
    const CTUI_WM_FEEDS_LIST *list = &lists->v[i];
    ctui_wm_feeds_put(&buf, "  {\"service\": ");
    ctui_json_quote(&buf, list->service);
    ctui_wm_feeds_put(&buf, ", \"kind\": ");
    ctui_json_quote(&buf, list->kind);
    ctui_wm_feeds_put(&buf, ", \"account\": ");
    ctui_json_quote(&buf, list->account);
    ctui_wm_feeds_put(&buf, ", \"folder\": ");
    ctui_json_quote(&buf, list->folder);
    ctui_buf_printf(&buf, ",\n   \"synced\": %lld, \"next\": %lld",
                    list->synced, list->next);

    if (list->fails) {
      ctui_buf_printf(&buf, ", \"fails\": %d", list->fails);
    }

    if (list->err[0]) {
      ctui_wm_feeds_put(&buf, ", \"err\": ");
      ctui_json_quote(&buf, list->err);
    }

    ctui_wm_feeds_put(&buf, ",\n   \"members\": [");
    for (int k = 0; k < list->nm; k++) {
      ctui_wm_feeds_put(&buf, k ? ",\n    {\"url\": " : "\n    {\"url\": ");
      ctui_json_quote(&buf, list->m[k].url);

      if (list->m[k].title[0]) {
        ctui_wm_feeds_put(&buf, ", \"title\": ");
        ctui_json_quote(&buf, list->m[k].title);
      }

      ctui_buf_printf(&buf, ", \"state\": \"%s\"}", STATES[list->m[k].state]);
    }

    ctui_wm_feeds_put(&buf, i + 1 < lists->n ? "]},\n" : "]}\n");
  }

  ctui_wm_feeds_put(&buf, "]}\n");
  if (!buf.s) {
    return -1;
  }

  char path[4200];
  snprintf(path, sizeof path, "%s/lists.json", dir);
  int rc = ctui_wm_feeds_write_file(path, buf.s, buf.len, ino);

  free(buf.s);
  if (rc != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FEEDS] - can't write %s: %s\n", path,
              strerror(errno));
  }

  return rc;
}

/* `feeds`'s lists made a's (a emptied) */
static void take(CTUI_WM_FEEDS *feeds, LISTS *lists) {
  ctui_wm_feeds_lists_free(feeds);
  feeds->lists = lists->v;
  feeds->nlists = lists->n;
  memset(lists, 0, sizeof *lists);
  ctui_wm_feeds_lists_mark(feeds);
}

/* the lists edited: lists.json reread under the lock, edit run on it (0 =
 * write it; -1 = leave it, err set), written, s made to follow */
typedef int (*LEDIT)(LISTS *lists, void *ctx, char *err, size_t err_cap);
static int edit(CTUI_WM_FEEDS *feeds, LEDIT fn, void *ctx, char *err,
                size_t err_cap) {
  int fd = ctui_wm_feeds_lock(feeds->dir);
  if (fd < 0) {
    snprintf(err, err_cap, "can't lock %s: %s", feeds->dir, strerror(errno));
    return -1;
  }

  LISTS lists;
  int rc = lists_parse(feeds->dir, &lists, &feeds->lists_ino, err, err_cap);

  if (rc == 0) {
    rc = fn(&lists, ctx, err, err_cap);
  }

  if (rc == 0 && lists_write(feeds->dir, &lists, &feeds->lists_ino) != 0) {
    snprintf(err, err_cap, "can't write %s/lists.json: %s", feeds->dir,
             strerror(errno));
    rc = -1;
  }

  if (rc == 0) {
    take(feeds, &lists);
  }

  lists_free(&lists);
  ctui_wm_feeds_unlock(fd);
  return rc;
}

/* --- store.c's part --- */

int ctui_wm_feeds_lists_read(CTUI_WM_FEEDS *feeds, char *err, size_t err_cap) {
  LISTS lists;
  if (lists_parse(feeds->dir, &lists, &feeds->lists_ino, err, err_cap) != 0) {
    return -1;
  }

  take(feeds, &lists);
  return 0;
}

void ctui_wm_feeds_lists_free(CTUI_WM_FEEDS *feeds) {
  for (int i = 0; i < feeds->nlists; i++) {
    list_free(&feeds->lists[i]);
  }

  free(feeds->lists);
  feeds->lists = NULL;
  feeds->nlists = 0;
}

void ctui_wm_feeds_lists_mark(CTUI_WM_FEEDS *feeds) {
  for (int i = 0; i < feeds->n; i++) {
    feeds->feeds[i].gone = 0;
  }

  for (int line = 0; line < feeds->nlists; line++) {
    const CTUI_WM_FEEDS_LIST *list = &feeds->lists[line];
    for (int k = 0; k < list->nm; k++) {
      if (list->m[k].state != CTUI_WM_FEEDS_GONE) {
        continue;
      }

      int found = ctui_wm_feeds_find(feeds, list->m[k].url);
      if (found >= 0 && !feeds->feeds[found].gone) {
        feeds->feeds[found].gone = line + 1;
      }
    }
  }
}

static int edit_dismiss(LISTS *lists, void *ctx, char *err, size_t err_cap) {
  (void)err;
  (void)err_cap;
  const char *url = ctx;
  int any = 0;

  for (int i = 0; i < lists->n; i++) {
    int found = member_find(&lists->v[i], url);
    if (found >= 0 && lists->v[i].m[found].state != CTUI_WM_FEEDS_DISMISSED) {
      lists->v[i].m[found].state = CTUI_WM_FEEDS_DISMISSED;
      any = 1;
    }
  }

  return any ? 0 : -1; /* nothing to write */
}

void ctui_wm_feeds_lists_dismiss(CTUI_WM_FEEDS *feeds, const char *url) {
  int any = 0;
  for (int i = 0; i < feeds->nlists && !any; i++) {
    any = member_find(&feeds->lists[i], url) >= 0;
  }

  char err[256];
  if (any) {
    edit(feeds, edit_dismiss, (void *)url, err, sizeof err);
  }
}

/* --- lists.h --- */

int ctui_wm_feeds_lists_reload(CTUI_WM_FEEDS *feeds, char *err,
                               size_t err_cap) {
  int fd = ctui_wm_feeds_lock(feeds->dir);
  int rc = ctui_wm_feeds_lists_read(feeds, err, err_cap);

  ctui_wm_feeds_unlock(fd);
  return rc;
}

int ctui_wm_feeds_list_find(const CTUI_WM_FEEDS *feeds, const char *service,
                            const char *kind, const char *account) {
  for (int i = 0; i < feeds->nlists; i++) {
    if (key_is(&feeds->lists[i], service, kind, account)) {
      return i;
    }
  }

  return -1;
}

void ctui_wm_feeds_list_label(const CTUI_WM_FEEDS_LIST *list, char *out,
                              size_t cap) {
  const CTUI_WM_FEEDS_SVC *service = ctui_wm_feeds_svc_find(list->service);
  /* a file's (YouTube's Takeout) under $HOME: ~/... */
  const char *home = getenv("HOME");
  const char *acc = list->account;
  size_t len = home ? strlen(home) : 0;
  int tilde = len > 1 && !strncmp(acc, home, len) && acc[len] == '/';

  snprintf(out, cap, "%s %s: %s%s", service ? service->title : list->service,
           list->kind, tilde ? "~" : "", tilde ? acc + len : acc);
}

int ctui_wm_feeds_list_count(const CTUI_WM_FEEDS_LIST *list, int state) {
  int count = 0;
  for (int k = 0; k < list->nm; k++) {
    count += list->m[k].state == state;
  }

  return count;
}

long long ctui_wm_feeds_list_due_in(const CTUI_WM_FEEDS_LIST *list,
                                    long long now) {
  return (list->next ? list->next : list->synced + CTUI_WM_FEEDS_LIST_EVERY) -
         now;
}

static void schedule(CTUI_WM_FEEDS_LIST *list, int failed, long long now) {
  long long wait = CTUI_WM_FEEDS_LIST_EVERY;
  if (!failed) {
    list->fails = 0;
  }

  else {
    if (list->fails < 1000) {
      list->fails++;
    }

    wait = 30 * 60;
    for (int k = 1; k < list->fails && wait < CTUI_WM_FEEDS_LIST_EVERY; k++) {
      wait *= 2;
    }

    if (wait > CTUI_WM_FEEDS_LIST_EVERY) {
      wait = CTUI_WM_FEEDS_LIST_EVERY;
    }
  }

  list->next = now + wait;
}

/* a sync's follows applied to `list`: new ones followed, gone ones back,
 * missing ones gone (dismissed ones stay so) */
static int apply(CTUI_WM_FEEDS_LIST *list, const CTUI_WM_FEEDS_FOLLOW *follow,
                 int count, const unsigned char *pick) {
  unsigned char *seen = calloc((size_t)list->nm + count + 1, 1);
  if (!seen) {
    return -1;
  }

  for (int i = 0; i < count; i++) {
    int found = member_find(list, follow[i].url);
    if (found < 0) {
      if (member_add(list, follow[i].url, follow[i].title,
                     !pick || pick[i] ? CTUI_WM_FEEDS_FOLLOWED
                                      : CTUI_WM_FEEDS_DISMISSED) != 0) {
        free(seen);
        return -1;
      }

      found = list->nm - 1;
    }

    else {
      if (list->m[found].state == CTUI_WM_FEEDS_GONE) {
        list->m[found].state = CTUI_WM_FEEDS_FOLLOWED;
      }

      if (follow[i].title && follow[i].title[0] &&
          strcmp(list->m[found].title, follow[i].title)) {
        char *copy = strdup(follow[i].title);
        if (copy) {
          free(list->m[found].title);
          list->m[found].title = copy;
        }
      }
    }

    seen[found] = 1;
  }

  for (int k = 0; k < list->nm; k++) {
    if (!seen[k] && list->m[k].state == CTUI_WM_FEEDS_FOLLOWED) {
      list->m[k].state = CTUI_WM_FEEDS_GONE;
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

static int edit_sync(LISTS *lists, void *ctx, char *err, size_t err_cap) {
  SYNC *y = ctx;
  int i = find_in(lists, y->service, y->kind, y->account);
  CTUI_WM_FEEDS_LIST *list;

  if (y->adding) {
    if (i >= 0) {
      snprintf(err, err_cap, "that list is kept already");
      return -1;
    }

    list = list_new(lists);
    if (!list) {
      snprintf(err, err_cap, "out of memory");
      return -1;
    }

    lists->n++;
    list->service = dup0(y->service);
    list->kind = dup0(y->kind);
    list->account = dup0(y->account);
    list->folder = dup0(y->folder);
    list->err = dup0(NULL);

    if (!list->service || !list->kind || !list->account || !list->folder ||
        !list->err) {
      snprintf(err, err_cap, "out of memory");
      return -1;
    }
  }

  else if (i < 0) {
    snprintf(err, err_cap, "the list is gone");
    return -1;
  }

  else {
    list = &lists->v[i];
  }

  if (y->fail) {
    char *copy = dup0(y->fail);
    if (copy) {
      free(list->err);
      list->err = copy;
    }

    schedule(list, 1, y->now);
    return 0;
  }

  if (apply(list, y->f, y->n, y->pick) != 0) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  free(list->err);
  list->err = dup0(NULL);
  list->synced = y->now;
  schedule(list, 0, y->now);
  snprintf(y->out_folder, sizeof y->out_folder, "%s", list->folder);
  y->want = calloc((size_t)list->nm + 1, sizeof *y->want);

  if (!y->want) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  for (int k = 0; k < list->nm; k++) {
    if (list->m[k].state == CTUI_WM_FEEDS_FOLLOWED) {
      /* pointers into the list: copied before the edit lets it go */
      y->want[y->nwant].url = strdup(list->m[k].url);
      y->want[y->nwant].title = strdup(list->m[k].title);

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
static int subscribe(CTUI_WM_FEEDS *feeds, SYNC *y, CTUI_BUF *names, char *err,
                     size_t err_cap) {
  if (!y->want) {
    return 0; /* a failed sync's: nothing to want */
  }

  int count = 0;
  for (int i = 0; i < y->nwant; i++) {
    if (ctui_wm_feeds_find(feeds, y->want[i].url) < 0) {
      y->want[count++] = y->want[i];
    }

    else {
      free(y->want[i].url);
      free(y->want[i].title);
    }
  }

  y->nwant = count;
  int added = ctui_wm_feeds_add_many(feeds, y->want, y->nwant,
                                     y->out_folder[0] ? y->out_folder : NULL,
                                     err, err_cap);

  for (int i = 0; names && added > 0 && i < y->nwant; i++) {
    ctui_buf_printf(names, "%s%s", names->len ? ", " : "",
                    y->want[i].title && y->want[i].title[0] ? y->want[i].title
                                                            : y->want[i].url);
  }

  return added;
}

int ctui_wm_feeds_list_add(CTUI_WM_FEEDS *feeds, const char *service,
                           const char *kind, const char *account,
                           const char *folder,
                           const CTUI_WM_FEEDS_FOLLOW *follow, int count,
                           const unsigned char *pick, long long now, char *err,
                           size_t err_cap) {
  SYNC y = {.service = service,
            .kind = kind,
            .account = account,
            .folder = folder,
            .f = follow,
            .n = count,
            .pick = pick,
            .now = now,
            .adding = 1};
  int rc = edit(feeds, edit_sync, &y, err, err_cap);

  if (rc == 0) {
    rc = subscribe(feeds, &y, NULL, err, err_cap);
  }

  want_free(&y);
  return rc;
}

int ctui_wm_feeds_list_synced(CTUI_WM_FEEDS *feeds, int i,
                              const CTUI_WM_FEEDS_FOLLOW *follow, int count,
                              const char *fail, long long now, CTUI_BUF *names,
                              char *err, size_t err_cap) {
  if (i < 0 || i >= feeds->nlists) {
    snprintf(err, err_cap, "no such list");
    return -1;
  }

  /* the key copied: the edit replaces `feeds`'s lists */
  char service[64];
  char kind[64];
  char account[256];

  snprintf(service, sizeof service, "%s", feeds->lists[i].service);
  snprintf(kind, sizeof kind, "%s", feeds->lists[i].kind);
  snprintf(account, sizeof account, "%s", feeds->lists[i].account);
  SYNC y = {.service = service,
            .kind = kind,
            .account = account,
            .f = follow,
            .n = count,
            .fail = fail,
            .now = now};
  int rc = edit(feeds, edit_sync, &y, err, err_cap);

  if (rc == 0 && fail) {
    snprintf(err, err_cap, "%s", fail);
    rc = -1;
  }

  else if (rc == 0) {
    rc = subscribe(feeds, &y, names, err, err_cap);
  }

  want_free(&y);
  return rc;
}

typedef struct {
  const char *service, *kind, *account;
} KEY;

static int edit_remove(LISTS *lists, void *ctx, char *err, size_t err_cap) {
  KEY *key = ctx;
  int i = find_in(lists, key->service, key->kind, key->account);

  if (i < 0) {
    snprintf(err, err_cap, "the list is gone");
    return -1;
  }

  list_free(&lists->v[i]);
  memmove(&lists->v[i], &lists->v[i + 1],
          (size_t)(lists->n - i - 1) * sizeof *lists->v);
  lists->n--;

  return 0;
}

int ctui_wm_feeds_list_remove(CTUI_WM_FEEDS *feeds, int i, char *err,
                              size_t err_cap) {
  if (i < 0 || i >= feeds->nlists) {
    snprintf(err, err_cap, "no such list");
    return -1;
  }

  char service[64];
  char kind[64];
  char account[256];

  snprintf(service, sizeof service, "%s", feeds->lists[i].service);
  snprintf(kind, sizeof kind, "%s", feeds->lists[i].kind);
  snprintf(account, sizeof account, "%s", feeds->lists[i].account);
  KEY key = {service, kind, account};

  return edit(feeds, edit_remove, &key, err, err_cap);
}
