/* ctui-feeds' reader: the services' lists (PLAN.md "Feed sources") -- the
 * Services page (the lists kept, the lists there are to add), a list's
 * page (its members: followed, no longer followed, dismissed), adding a
 * list (its account asked, the list previewed with every entry ticked, a
 * folder asked, subscribed), syncing one, a service's URL resolved for
 * `a`. The fetches go through reader.c's (ctui_wm_feeds_rd_svc_ask()). */
#define _GNU_SOURCE

#include "ui/feeds_internal.h"

#include "lists.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int g_preview;

/* a job of the services' on its way (or the preview's, kept once in) */
typedef struct {
  CTUI_WM_FEEDS_SVC_JOB j;
  int purpose;   /* SVC_* */
  char key[600]; /* SVC_SYNC: the list's */
} LIVE;

static LIVE **g_live;
static int g_nlive;

static CTUI_TABLE g_tab; /* the page's table: lists, members or preview */
static CTUI_WIDGET g_tab_area;
static int g_page = -1; /* what g_tab shows: SRC_SERVICES, SRC_LIST, or
                         * SRC_ALL for the preview */

/* the preview */
static LIVE *g_pv;
static unsigned char *g_pick;
static int g_pv_loading;
static char g_pv_label[512];

static int g_dlg_list = -1; /* the list an unlist is about */
static int g_offer = -1;    /* the kind of list an account is asked for */

void ctui_wm_feeds_rd_list_key(const CTUI_WM_FEEDS_LIST *l, char *out,
                               size_t cap) {
  snprintf(out, cap, "%s %s %s", l->service, l->kind, l->account);
}

int ctui_wm_feeds_rd_list_by_key(const char *key) {
  char k[600];
  for (int i = 0; i < g_st.nlists; i++) {
    ctui_wm_feeds_rd_list_key(&g_st.lists[i], k, sizeof k);
    if (!strcmp(k, key)) {
      return i;
    }
  }
  return -1;
}

/* --- what there is to add: per service its singles (a repository's
 * commits), then its lists, flattened --- */

static int offers(void) {
  int n, k = 0;
  const CTUI_WM_FEEDS_SVC *const *svcs = ctui_wm_feeds_svcs(&n);
  for (int i = 0; i < n; i++) {
    k += svcs[i]->nsingles + svcs[i]->nkinds;
  }
  return k;
}

/* offer o: its service, the kind in *k, whether it's a single */
static const CTUI_WM_FEEDS_SVC *offer(int o, const CTUI_WM_FEEDS_SVC_KIND **k,
                                      int *single) {
  int n, one;
  const CTUI_WM_FEEDS_SVC *const *svcs = ctui_wm_feeds_svcs(&n);
  single = single ? single : &one;
  for (int i = 0; i < n; i++) {
    if (o < svcs[i]->nsingles) {
      *k = &svcs[i]->singles[o];
      *single = 1;
      return svcs[i];
    }
    o -= svcs[i]->nsingles;
    if (o < svcs[i]->nkinds) {
      *k = &svcs[i]->kinds[o];
      *single = 0;
      return svcs[i];
    }
    o -= svcs[i]->nkinds;
  }
  return NULL;
}

/* a single resolved, waiting for its folder */
static char g_one_feed[4096], g_one_title[256];
static void one_folder_ask(const CTUI_WM_FEEDS_SVC *svc);

/* --- jobs --- */

static LIVE *live_new(int purpose) {
  LIVE **n = realloc(g_live, (size_t)(g_nlive + 1) * sizeof *n);
  if (!n) {
    return NULL;
  }
  g_live = n;
  LIVE *l = calloc(1, sizeof *l);
  if (!l) {
    return NULL;
  }
  l->purpose = purpose;
  g_live[g_nlive++] = l;
  return l;
}

static void live_free(LIVE *l) {
  for (int i = 0; i < g_nlive; i++) {
    if (g_live[i] == l) {
      g_live[i] = g_live[--g_nlive];
      break;
    }
  }
  ctui_wm_feeds_svc_job_free(&l->j);
  free(l);
}

static LIVE *live_of(const CTUI_WM_FEEDS_SVC_JOB *j) {
  for (int i = 0; i < g_nlive; i++) {
    if (&g_live[i]->j == j) {
      return g_live[i];
    }
  }
  return NULL;
}

static void preview_close(void) {
  /* one still fetching is left to its result (finish() lets it go): the
   * reader's job points at it */
  if (g_pv && !g_pv_loading) {
    live_free(g_pv);
  }
  g_pv = NULL;
  free(g_pick);
  g_pick = NULL;
  g_preview = g_pv_loading = 0;
  g_page = -1;
}

/* the lists changed here: the sidebar follows, the page stays on its list
 * (or goes back to the Services page) */
static void lists_changed(void) {
  if (g_src_kind == SRC_LIST && ctui_wm_feeds_rd_list_by_key(g_src_key) < 0) {
    g_src_kind = SRC_SERVICES;
  }
  ctui_wm_feeds_rd_side_build();
}

static void finish(LIVE *l, int rc) {
  CTUI_WM_FEEDS_SVC_JOB *j = &l->j;
  if (l->purpose == SVC_RESOLVE) {
    if (rc == CTUI_WM_FEEDS_SVC_DONE) {
      ctui_wm_feeds_rd_add_url(j->feed, j->title, NULL);
    } else {
      ctui_wm_feeds_rd_status(1, "%s", j->err);
    }
    live_free(l);
    return;
  }
  if (l->purpose == SVC_ONE) {
    if (rc == CTUI_WM_FEEDS_SVC_DONE) {
      snprintf(g_one_feed, sizeof g_one_feed, "%s", j->feed);
      snprintf(g_one_title, sizeof g_one_title, "%s", j->title);
      one_folder_ask(j->svc);
    } else {
      ctui_wm_feeds_rd_status(1, "%s", j->err);
    }
    live_free(l);
    return;
  }
  if (l->purpose == SVC_PREVIEW) {
    if (l != g_pv) {
      live_free(l); /* cancelled meanwhile */
      return;
    }
    g_pv_loading = 0;
    if (rc != CTUI_WM_FEEDS_SVC_DONE) {
      ctui_wm_feeds_rd_status(1, "%s", j->err);
      preview_close();
      return;
    }
    g_pick = malloc((size_t)(j->nfollows ? j->nfollows : 1));
    if (!g_pick) {
      preview_close();
      return;
    }
    memset(g_pick, 1, (size_t)(j->nfollows ? j->nfollows : 1));
    ctui_table_select(&g_tab, 0);
    ctui_wm_feeds_rd_status(0,
                            "%d in the list: Space unticks, Enter "
                            "subscribes the ticked ones",
                            j->nfollows);
    return;
  }
  /* SVC_SYNC */
  int i = ctui_wm_feeds_rd_list_by_key(l->key);
  if (i >= 0) {
    char label[512], err[512];
    ctui_wm_feeds_list_label(&g_st.lists[i], label, sizeof label);
    CTUI_WM_BUF names = {0};
    ctui_wm_feeds_rd_subs_changing();
    int added = ctui_wm_feeds_list_synced(
        &g_st, i, j->follows, j->nfollows,
        rc == CTUI_WM_FEEDS_SVC_DONE ? NULL : j->err, (long long)time(NULL),
        &names, err, sizeof err);
    ctui_wm_feeds_rd_subs_changed();
    lists_changed();
    i = ctui_wm_feeds_rd_list_by_key(l->key);
    if (added < 0) {
      ctui_wm_feeds_rd_status(1, "%s: %s", label, err);
    } else {
      int gone =
          i >= 0 ? ctui_wm_feeds_list_count(&g_st.lists[i], CTUI_WM_FEEDS_GONE)
                 : 0;
      ctui_wm_feeds_rd_status(0, "%s: %d new%s%s \xc2\xb7 %d no longer in it",
                              label, added, added ? ": " : "",
                              added ? names.s : "", gone);
      ctui_wm_feeds_rd_refresh_due();
    }
    free(names.s);
  }
  live_free(l);
}

/* l stepped with r (NULL: its first step): its next fetch asked, or done */
static void advance(LIVE *l, const CTUI_WM_FETCHED *r) {
  int rc = ctui_wm_feeds_svc_step(&l->j, r);
  if (rc == CTUI_WM_FEEDS_SVC_FETCH) {
    if (ctui_wm_feeds_rd_svc_ask(&l->j, l->purpose) == 0) {
      return;
    }
    snprintf(l->j.err, sizeof l->j.err, "can't fetch: out of memory");
    rc = CTUI_WM_FEEDS_SVC_FAIL;
  }
  finish(l, rc);
}

void ctui_wm_feeds_rd_svc_took(CTUI_WM_FEEDS_SVC_JOB *j, int purpose,
                               const CTUI_WM_FETCHED *r) {
  (void)purpose;
  LIVE *l = live_of(j);
  if (l) {
    advance(l, r);
  }
}

int ctui_wm_feeds_rd_svc_add(const char *typed) {
  const CTUI_WM_FEEDS_SVC *svc = ctui_wm_feeds_svc_match(typed);
  if (!svc) {
    return 0;
  }
  LIVE *l = live_new(SVC_RESOLVE);
  if (!l) {
    ctui_wm_feeds_rd_status(1, "out of memory");
    return 1;
  }
  if (ctui_wm_feeds_svc_begin(&l->j, svc, NULL, typed) != 0) {
    finish(l, CTUI_WM_FEEDS_SVC_FAIL);
    return 1;
  }
  ctui_wm_feeds_rd_status(0, "looking %s up…", typed);
  advance(l, NULL);
  return 1;
}

void ctui_wm_feeds_rd_sync(int list) {
  if (list < 0 || list >= g_st.nlists) {
    return;
  }
  const CTUI_WM_FEEDS_LIST *fl = &g_st.lists[list];
  char key[600], label[512];
  ctui_wm_feeds_rd_list_key(fl, key, sizeof key);
  ctui_wm_feeds_list_label(fl, label, sizeof label);
  for (int i = 0; i < g_nlive; i++) {
    if (g_live[i]->purpose == SVC_SYNC && !strcmp(g_live[i]->key, key)) {
      ctui_wm_feeds_rd_status(0, "%s: syncing already", label);
      return;
    }
  }
  const CTUI_WM_FEEDS_SVC *svc = ctui_wm_feeds_svc_find(fl->service);
  LIVE *l = svc ? live_new(SVC_SYNC) : NULL;
  if (!l) {
    ctui_wm_feeds_rd_status(1, "%s: %s", label,
                            svc ? "out of memory" : "no such service here");
    return;
  }
  snprintf(l->key, sizeof l->key, "%s", key);
  if (ctui_wm_feeds_svc_begin(&l->j, svc, fl->kind, fl->account) != 0) {
    finish(l, CTUI_WM_FEEDS_SVC_FAIL);
    return;
  }
  ctui_wm_feeds_rd_status(0, "%s: syncing…", label);
  advance(l, NULL);
}

void ctui_wm_feeds_rd_unlist(int list) {
  if (list < 0 || list >= g_st.nlists) {
    return;
  }
  char label[512], err[512];
  ctui_wm_feeds_list_label(&g_st.lists[list], label, sizeof label);
  if (ctui_wm_feeds_list_remove(&g_st, list, err, sizeof err) != 0) {
    ctui_wm_feeds_rd_status(1, "%s", err);
  } else {
    ctui_wm_feeds_rd_status(0, "%s no longer kept; its feeds stay", label);
  }
  lists_changed();
}

/* the account (a list's) or the name (a single's) for offer o asked for;
 * the preview or the folder comes on the answer */
static void account_ask(int o) {
  const CTUI_WM_FEEDS_SVC_KIND *k;
  int single;
  const CTUI_WM_FEEDS_SVC *svc = offer(o, &k, &single);
  if (!svc) {
    return;
  }
  static char text[600];
  const char *ask = single && k->ask ? k->ask : svc->account;
  snprintf(text, sizeof text, "%s \xc2\xb7 %s. %s %s.", svc->title, k->title,
           single ? "Which? The" : "Whose? The", ask);
  g_offer = o;
  ctui_wm_feeds_rd_dlg_open(DLG_ACCOUNT, single ? "Add a feed" : "Add a list",
                            text, "", single ? "Next" : "Look",
                            single ? "owner/repo" : "account");
}

/* the folder the single's feed goes into: the one the service's last
 * feed went into, else the service's name */
static void one_folder_ask(const CTUI_WM_FEEDS_SVC *svc) {
  static char text[600], fill[256];
  snprintf(fill, sizeof fill, "%s", svc->title);
  for (int i = g_st.n - 1; svc->site && i >= 0; i--) {
    char host[256];
    if (ctui_wm_fetch_host(g_st.feeds[i].url, host, sizeof host) == 0 &&
        !strcmp(host, svc->site)) {
      snprintf(fill, sizeof fill, "%s", g_st.feeds[i].folder);
      break;
    }
  }
  snprintf(text, sizeof text,
           "%s: the folder it goes into (a new name makes one; empty: "
           "none).",
           g_one_title);
  ctui_wm_feeds_rd_dlg_open(DLG_ONE_FOLDER, "Add a feed", text, fill, "Add",
                            "no folder");
}

/* a single's name resolved to its feed (the folder asked next) */
static void one_start(const CTUI_WM_FEEDS_SVC *svc,
                      const CTUI_WM_FEEDS_SVC_KIND *k, const char *in) {
  LIVE *l = live_new(SVC_ONE);
  if (!l) {
    return;
  }
  if (ctui_wm_feeds_svc_begin(&l->j, svc, k->name, in) != 0) {
    finish(l, CTUI_WM_FEEDS_SVC_FAIL);
    return;
  }
  advance(l, NULL);
}

static void preview_start(const char *account) {
  const CTUI_WM_FEEDS_SVC_KIND *k;
  int single;
  const CTUI_WM_FEEDS_SVC *svc = offer(g_offer, &k, &single);
  if (!svc) {
    return;
  }
  if (single) {
    one_start(svc, k, account);
    return;
  }
  preview_close();
  LIVE *l = live_new(SVC_PREVIEW);
  if (!l) {
    return;
  }
  if (ctui_wm_feeds_svc_begin(&l->j, svc, k->name, account) != 0) {
    ctui_wm_feeds_rd_status(1, "%s", l->j.err);
    live_free(l);
    return;
  }
  g_pv = l;
  g_preview = g_pv_loading = 1;
  snprintf(g_pv_label, sizeof g_pv_label, "%s %s: %s", svc->title, k->name,
           l->j.in);
  g_tab.selected = g_tab.scroll = 0;
  advance(l, NULL);
}

static int ticked(void) {
  int n = 0;
  for (int i = 0; g_pv && g_pick && i < g_pv->j.nfollows; i++) {
    n += g_pick[i] && ctui_wm_feeds_find(&g_st, g_pv->j.follows[i].url) < 0;
  }
  return n;
}

static void folder_ask(void) {
  if (!g_pv || g_pv_loading) {
    return;
  }
  static char text[600], fill[256];
  snprintf(text, sizeof text,
           "The folder %d feed%s of %s go%s into (a new name makes one; "
           "empty: none). Ones it gains later go there too.",
           ticked(), ticked() == 1 ? "" : "s", g_pv_label,
           ticked() == 1 ? "es" : "");
  snprintf(fill, sizeof fill, "%s %s", g_pv->j.svc->title, g_pv->j.kind);
  ctui_wm_feeds_rd_dlg_open(DLG_LIST_FOLDER, "Subscribe", text, fill,
                            "Subscribe", "no folder");
}

static void subscribe(const char *folder) {
  if (!g_pv || !g_pick) {
    return;
  }
  CTUI_WM_FEEDS_SVC_JOB *j = &g_pv->j;
  const char *acc = j->account[0] ? j->account : j->in;
  char err[512], key[600];
  snprintf(key, sizeof key, "%s %s %s", j->svc->name, j->kind, acc);
  ctui_wm_feeds_rd_subs_changing();
  int added = ctui_wm_feeds_list_add(
      &g_st, j->svc->name, j->kind, acc, folder[0] ? folder : NULL, j->follows,
      j->nfollows, g_pick, (long long)time(NULL), err, sizeof err);
  ctui_wm_feeds_rd_subs_changed();
  if (added < 0) {
    ctui_wm_feeds_rd_status(1, "%s", err);
    return;
  }
  char label[512];
  snprintf(label, sizeof label, "%s", g_pv_label);
  preview_close();
  lists_changed();
  ctui_wm_feeds_rd_show(SRC_LIST, key);
  ctui_wm_feeds_rd_status(0, "%s: %d subscribed%s%s%s", label, added,
                          folder[0] ? " into \"" : "", folder,
                          folder[0] ? "\"" : "");
  ctui_wm_feeds_rd_refresh_due();
}

void ctui_wm_feeds_rd_svc_dialog(int kind, const char *text) {
  if (kind == DLG_ACCOUNT) {
    preview_start(text);
  } else if (kind == DLG_LIST_FOLDER) {
    subscribe(text);
  } else if (kind == DLG_ONE_FOLDER && g_one_feed[0]) {
    ctui_wm_feeds_rd_add_url(g_one_feed, g_one_title, text);
    g_one_feed[0] = '\0';
  } else if (kind == DLG_UNLIST) {
    ctui_wm_feeds_rd_unlist(g_dlg_list);
    g_dlg_list = -1;
  }
}

static void unlist_ask(int list) {
  if (list < 0 || list >= g_st.nlists) {
    return;
  }
  static char text[700];
  char label[512];
  ctui_wm_feeds_list_label(&g_st.lists[list], label, sizeof label);
  snprintf(text, sizeof text,
           "Stop keeping %s? Its feeds stay subscribed; ones it gains later "
           "aren't added.",
           label);
  g_dlg_list = list;
  ctui_wm_feeds_rd_dlg_open(DLG_UNLIST, "Stop keeping", text, NULL, "Stop",
                            NULL);
  g_dlg.focus = 1;
}

/* --- the pages' tables --- */

static const CTUI_WM_FEEDS_LIST *shown_list(void) {
  int i = ctui_wm_feeds_rd_list_by_key(g_src_key);
  return g_src_kind == SRC_LIST && i >= 0 ? &g_st.lists[i] : NULL;
}

static void ago(long long t, char *out, size_t cap) {
  if (!t) {
    snprintf(out, cap, "never");
    return;
  }
  long long d = (long long)time(NULL) - t;
  snprintf(out, cap, "%s ago", ctui_wm_feeds_rd_span(d > 0 ? d : 0));
}

static const char *cell(void *ctx, int row, int col, char *scratch,
                        size_t cap) {
  (void)ctx;
  if (g_page == SRC_ALL) {
    /* the preview */
    if (!g_pv || row >= g_pv->j.nfollows) {
      return "";
    }
    const CTUI_WM_FEEDS_FOLLOW *f = &g_pv->j.follows[row];
    int sub = ctui_wm_feeds_find(&g_st, f->url) >= 0;
    switch (col) {
    case 0:
      return sub ? " \xe2\x9c\x93" : g_pick && g_pick[row] ? "[x]" : "[ ]";
    case 1:
      return f->title[0] ? f->title : f->url;
    default:
      return sub ? "subscribed" : f->url;
    }
  }
  if (g_page == SRC_SERVICES) {
    if (row < g_st.nlists) {
      const CTUI_WM_FEEDS_LIST *l = &g_st.lists[row];
      switch (col) {
      case 0:
        return l->err[0] ? "!" : "";
      case 1:
        ctui_wm_feeds_list_label(l, scratch, cap);
        return scratch;
      case 2:
        return l->folder[0] ? l->folder : "(none)";
      case 3:
        snprintf(scratch, cap, "%d",
                 ctui_wm_feeds_list_count(l, CTUI_WM_FEEDS_FOLLOWED));
        return scratch;
      default:
        ago(l->synced, scratch, cap);
        return scratch;
      }
    }
    const CTUI_WM_FEEDS_SVC_KIND *k;
    const CTUI_WM_FEEDS_SVC *svc = offer(row - g_st.nlists, &k, NULL);
    if (!svc || col != 1) {
      return col == 0 ? "+" : "";
    }
    snprintf(scratch, cap, "Add: %s \xc2\xb7 %s", svc->title, k->title);
    return scratch;
  }
  const CTUI_WM_FEEDS_LIST *l = shown_list();
  if (!l || row >= l->nm) {
    return "";
  }
  const CTUI_WM_FEEDS_MEMBER *m = &l->m[row];
  int f = ctui_wm_feeds_find(&g_st, m->url);
  switch (col) {
  case 0:
    return m->state == CTUI_WM_FEEDS_GONE        ? "\xc3\x97"
           : m->state == CTUI_WM_FEEDS_DISMISSED ? "\xe2\x80\x93"
           : f >= 0                              ? "\xe2\x97\x8f"
                                                 : "\xe2\x97\x8b";
  case 1:
    return m->title[0] ? m->title : m->url;
  case 2:
    return m->state == CTUI_WM_FEEDS_GONE        ? "no longer in it"
           : m->state == CTUI_WM_FEEDS_DISMISSED ? "dismissed"
           : f >= 0                              ? "followed"
                                                 : "followed, not subscribed";
  default:
    if (f < 0 || !g_st.feeds[f].unread) {
      return "";
    }
    snprintf(scratch, cap, "%d", g_st.feeds[f].unread);
    return scratch;
  }
}

static unsigned char row_fg(void *ctx, int row) {
  (void)ctx;
  const CTUI_STYLE *st = &g_sh.style;
  if (g_page == SRC_ALL) {
    return g_pick && g_pv && row < g_pv->j.nfollows && g_pick[row] &&
                   ctui_wm_feeds_find(&g_st, g_pv->j.follows[row].url) < 0
               ? st->fg
               : st->dim_fg;
  }
  if (g_page == SRC_SERVICES) {
    return row < g_st.nlists ? (g_st.lists[row].err[0] ? st->error_fg : st->fg)
                             : st->dim_fg;
  }
  const CTUI_WM_FEEDS_LIST *l = shown_list();
  if (!l || row >= l->nm) {
    return st->dim_fg;
  }
  return l->m[row].state == CTUI_WM_FEEDS_GONE        ? st->mark_fg
         : l->m[row].state == CTUI_WM_FEEDS_DISMISSED ? st->dim_fg
                                                      : st->fg;
}

static void line(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                 const char *text, unsigned char fg, int bold) {
  if (row >= self->h) {
    return;
  }
  CTUI_CELL c = {
      .fg = fg, .bg = g_sh.style.bg, .attr = bold ? CTUI_ATTR_BOLD : 0};
  if (ctui_utf8_width(text) > self->w - 2 || !bold) {
    ctui_widget_puts_cut(self, comp, row, 1, text, self->w - 2, fg,
                         g_sh.style.bg);
  } else {
    ctui_widget_puts_cell(self, comp, row, 1, text, (size_t)-1, &c);
  }
}

void ctui_wm_feeds_rd_svc_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  static CTUI_TABLE_COLUMN pv_cols[3] = {
      {"", 4, 0}, {"Name", 0, 0}, {"Feed", 30, 0}};
  static CTUI_TABLE_COLUMN svc_cols[5] = {{"", 2, 0},
                                          {"List", 0, 0},
                                          {"Folder", 18, 0},
                                          {"Feeds", 6, 0},
                                          {"Synced", 14, 0}};
  static CTUI_TABLE_COLUMN list_cols[4] = {
      {"", 2, 0}, {"Name", 0, 0}, {"", 24, 0}, {"Unread", 7, 0}};
  char text[1200];
  int top = 0, page = g_preview ? SRC_ALL : g_src_kind;
  if (page != g_page) {
    g_tab.selected = g_tab.scroll = 0;
    g_page = page;
  }
  g_tab_area = (CTUI_WIDGET){0};
  if (page == SRC_ALL) {
    snprintf(text, sizeof text, "Adding %s", g_pv_label);
    line(self, comp, 0, text, st->title_fg, 1);
    if (g_pv_loading) {
      line(self, comp, 2, "fetching the list…", st->dim_fg, 0);
      return;
    }
    snprintf(text, sizeof text,
             "%d in the list, %d ticked \xc2\xb7 Space ticks \xc2\xb7 * all "
             "or none \xc2\xb7 Enter subscribes the ticked \xc2\xb7 Esc "
             "cancels",
             g_pv ? g_pv->j.nfollows : 0, ticked());
    line(self, comp, 1, text, st->dim_fg, 0);
    int fw = self->w * 2 / 5;
    pv_cols[2].width = fw < 20 ? 20 : fw;
    g_tab.columns = pv_cols;
    g_tab.column_count = 3;
    g_tab.count = g_pv ? g_pv->j.nfollows : 0;
    top = 3;
  } else if (page == SRC_SERVICES) {
    line(self, comp, 0,
         "Services \xc2\xb7 their feeds, and lists kept subscribed",
         st->title_fg, 1);
    line(self, comp, 1,
         g_st.nlists ? "A list's new entries are subscribed daily (by the "
                       "watcher); ones it loses are marked, not removed."
                     : "Enter on an Add row: one feed (a repository's "
                       "commits, ...) or a whole list kept subscribed.",
         st->dim_fg, 0);
    g_tab.columns = svc_cols;
    /* without lists, the Add rows get the width */
    g_tab.column_count = g_st.nlists ? 5 : 2;
    g_tab.count = g_st.nlists + offers();
    top = 3;
  } else {
    const CTUI_WM_FEEDS_LIST *l = shown_list();
    if (!l) {
      return;
    }
    ctui_wm_feeds_list_label(l, text, sizeof text);
    line(self, comp, 0, text, st->title_fg, 1);
    char when[64], next[64];
    ago(l->synced, when, sizeof when);
    long long in = ctui_wm_feeds_list_due_in(l, (long long)time(NULL));
    snprintf(next, sizeof next, "%s", ctui_wm_feeds_rd_span(in > 0 ? in : 0));
    snprintf(text, sizeof text,
             "into %s%s%s \xc2\xb7 synced %s \xc2\xb7 next in %s \xc2\xb7 %d "
             "followed, %d no longer, %d dismissed",
             l->folder[0] ? "\"" : "", l->folder[0] ? l->folder : "no folder",
             l->folder[0] ? "\"" : "", when, next,
             ctui_wm_feeds_list_count(l, CTUI_WM_FEEDS_FOLLOWED),
             ctui_wm_feeds_list_count(l, CTUI_WM_FEEDS_GONE),
             ctui_wm_feeds_list_count(l, CTUI_WM_FEEDS_DISMISSED));
    line(self, comp, 1, text, st->dim_fg, 0);
    top = 2;
    if (l->err[0]) {
      snprintf(text, sizeof text, "the last sync failed: %s", l->err);
      line(self, comp, 2, text, st->error_fg, 0);
      top = 3;
    }
    top++;
    g_tab.columns = list_cols;
    g_tab.column_count = 4;
    g_tab.count = l->nm;
  }
  if (top >= self->h) {
    return;
  }
  g_tab.style = st;
  g_tab.header = 1;
  g_tab.sort_col = -1;
  g_tab.cell = cell;
  g_tab.row_fg = row_fg;
  ctui_table_select(&g_tab, g_tab.selected);
  CTUI_WIDGET tw = *self;
  tw.y += top;
  tw.h -= top;
  if (tw.buf) {
    tw.buf += (size_t)top * (size_t)comp->cols;
  }
  tw.widget_data = &g_tab;
  g_tab_area = tw;
  ctui_table_render(&tw, comp);
}

/* --- keys --- */

static int is_char(const CTUI_KEYPRESS_EVENT_DATA *kp, uint32_t ch) {
  return kp->type == CTUI_KEY_CHAR && kp->ch == ch &&
         !(kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

/* Enter on row */
static void activate(int row) {
  if (g_preview) {
    folder_ask();
  } else if (g_src_kind == SRC_SERVICES) {
    if (row < g_st.nlists) {
      char key[600];
      ctui_wm_feeds_rd_list_key(&g_st.lists[row], key, sizeof key);
      ctui_wm_feeds_rd_show(SRC_LIST, key);
    } else if (row < g_st.nlists + offers()) {
      account_ask(row - g_st.nlists);
    }
  } else {
    const CTUI_WM_FEEDS_LIST *l = shown_list();
    if (!l || row < 0 || row >= l->nm) {
      return;
    }
    if (!ctui_wm_feeds_rd_show(SRC_FEED, l->m[row].url)) {
      /* folded away: the feed's own row isn't there, its folder is */
      int f = ctui_wm_feeds_find(&g_st, l->m[row].url);
      if (f < 0) {
        ctui_wm_feeds_rd_status(0, "not subscribed: %s", l->m[row].url);
      } else if (!ctui_wm_feeds_rd_show(SRC_FOLDER, g_st.feeds[f].folder)) {
        ctui_wm_feeds_rd_status(0, "%s is folded away", l->m[row].title);
      }
    }
  }
}

int ctui_wm_feeds_rd_svc_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (g_preview) {
    if (kp->type == CTUI_KEY_ESC || is_char(kp, 'q')) {
      preview_close();
      ctui_wm_feeds_rd_status(0, "not added");
      return 1;
    }
    if (g_pv_loading) {
      return 1;
    }
    if (is_char(kp, ' ') && g_pick && g_tab.selected < g_pv->j.nfollows) {
      g_pick[g_tab.selected] = !g_pick[g_tab.selected];
      ctui_table_select(&g_tab, g_tab.selected + 1);
      return 1;
    }
    if (is_char(kp, '*') && g_pick) {
      int all = ticked() < g_pv->j.nfollows;
      memset(g_pick, all, (size_t)(g_pv->j.nfollows ? g_pv->j.nfollows : 1));
      return 1;
    }
  } else {
    /* g_src_kind, not g_page: the sidebar hands keys over before the
     * page is drawn */
    int list = g_src_kind == SRC_LIST ? ctui_wm_feeds_rd_list_by_key(g_src_key)
               : g_src_kind == SRC_SERVICES && g_page == SRC_SERVICES
                   ? g_tab.selected
                   : -1;
    int is_list = list >= 0 && list < g_st.nlists;
    if (kp->type == CTUI_KEY_LEFT || is_char(kp, 'h')) {
      g_focus = FOCUS_SIDE;
      return 1;
    }
    if (is_char(kp, 's')) {
      if (is_list) {
        ctui_wm_feeds_rd_sync(list);
      }
      return 1;
    }
    if (is_char(kp, 'x') || (is_char(kp, 'd') && g_src_kind == SRC_SERVICES)) {
      if (is_list) {
        unlist_ask(list);
      }
      return 1;
    }
    if (is_char(kp, 'd') && g_src_kind == SRC_LIST) {
      const CTUI_WM_FEEDS_LIST *l = shown_list();
      int f = l && g_tab.selected < l->nm
                  ? ctui_wm_feeds_find(&g_st, l->m[g_tab.selected].url)
                  : -1;
      if (f >= 0) {
        ctui_wm_feeds_rd_ask_remove(f);
      } else {
        ctui_wm_feeds_rd_status(0, "not subscribed");
      }
      return 1;
    }
  }
  if (is_char(kp, 'j') || is_char(kp, 'k')) {
    ctui_table_select(&g_tab, g_tab.selected + (kp->ch == 'j' ? 1 : -1));
    return 1;
  }
  if (kp->type == CTUI_KEY_RIGHT || is_char(kp, 'l')) {
    activate(g_tab.selected);
    return 1;
  }
  int what = ctui_table_key(&g_tab, kp);
  if (what == CTUI_TABLE_ACTIVATE) {
    activate(g_tab.selected);
  }
  return what != CTUI_TABLE_NONE || g_preview;
}

int ctui_wm_feeds_rd_svc_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  if (g_tab_area.w <= 0 || g_pv_loading) {
    return 0;
  }
  int what = ctui_table_mouse(&g_tab, &g_tab_area, m);
  if (what == CTUI_TABLE_ACTIVATE) {
    activate(g_tab.selected);
  } else if (what == CTUI_TABLE_SORT) {
    g_tab.sort_col = -1;
  }
  return what != CTUI_TABLE_NONE;
}

const char *ctui_wm_feeds_rd_svc_hint(void) {
  if (g_preview) {
    return "Space ticks \xc2\xb7 * all/none \xc2\xb7 Enter subscribes "
           "\xc2\xb7 Esc cancels";
  }
  if (g_focus != FOCUS_LIST) {
    return NULL;
  }
  if (g_src_kind == SRC_SERVICES) {
    return "Enter opens a list / adds one \xc2\xb7 s sync now \xc2\xb7 x stop "
           "keeping \xc2\xb7 a add a feed \xc2\xb7 q quits";
  }
  if (g_src_kind == SRC_LIST) {
    return "Enter shows the feed \xc2\xb7 d removes it \xc2\xb7 s sync now "
           "\xc2\xb7 x stop keeping the list \xc2\xb7 h back";
  }
  return NULL;
}

void ctui_wm_feeds_rd_svc_free(void) {
  preview_close();
  while (g_nlive) {
    live_free(g_live[0]);
  }
  free(g_live);
  g_live = NULL;
}
