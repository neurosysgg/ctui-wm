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

/* a job of the services' on its way (or the preview's, kept once in) */
typedef struct RD_LIVE {
  CTUI_WM_FEEDS_SVC_JOB j;
  int purpose;   /* SVC_* */
  char key[600]; /* SVC_SYNC: the list's */
} LIVE;

void ctui_wm_feeds_rd_list_key(const CTUI_WM_FEEDS_LIST *list, char *out,
                               size_t cap) {
  snprintf(out, cap, "%s %s %s", list->service, list->kind, list->account);
}

int ctui_wm_feeds_rd_list_by_key(FEEDS_UI *ui, const char *key) {
  char list_key[600];
  for (int i = 0; i < ui->st.nlists; i++) {
    ctui_wm_feeds_rd_list_key(&ui->st.lists[i], list_key, sizeof list_key);
    if (!strcmp(list_key, key)) {
      return i;
    }
  }

  return -1;
}

/* --- what there is to add: per service its singles (a repository's
 * commits), then its lists, flattened --- */

static int offers(void) {
  int count;
  int offer_count = 0;
  const CTUI_WM_FEEDS_SVC *const *svcs = ctui_wm_feeds_svcs(&count);

  for (int i = 0; i < count; i++) {
    offer_count += svcs[i]->nsingles + svcs[i]->nkinds;
  }

  return offer_count;
}

/* offer `offer_at`: its service, the kind in *kind, whether it's a single */
static const CTUI_WM_FEEDS_SVC *
offer(int offer_at, const CTUI_WM_FEEDS_SVC_KIND **kind, int *single) {
  int count;
  int one;
  const CTUI_WM_FEEDS_SVC *const *svcs = ctui_wm_feeds_svcs(&count);

  single = single ? single : &one;
  for (int i = 0; i < count; i++) {
    if (offer_at < svcs[i]->nsingles) {
      *kind = &svcs[i]->singles[offer_at];
      *single = 1;
      return svcs[i];
    }

    offer_at -= svcs[i]->nsingles;
    if (offer_at < svcs[i]->nkinds) {
      *kind = &svcs[i]->kinds[offer_at];
      *single = 0;
      return svcs[i];
    }

    offer_at -= svcs[i]->nkinds;
  }

  return NULL;
}

static void one_folder_ask(FEEDS_UI *ui, const CTUI_WM_FEEDS_SVC *service);

/* --- jobs --- */

static LIVE *live_new(FEEDS_UI *ui, int purpose) {
  LIVE **grown =
      realloc(ui->svc.live, (size_t)(ui->svc.nlive + 1) * sizeof *grown);
  if (!grown) {
    return NULL;
  }

  ui->svc.live = grown;
  LIVE *live = calloc(1, sizeof *live);

  if (!live) {
    return NULL;
  }

  live->purpose = purpose;
  ui->svc.live[ui->svc.nlive++] = live;
  return live;
}

static void live_free(FEEDS_UI *ui, LIVE *live) {
  for (int i = 0; i < ui->svc.nlive; i++) {
    if (ui->svc.live[i] == live) {
      ui->svc.live[i] = ui->svc.live[--ui->svc.nlive];
      break;
    }
  }

  ctui_wm_feeds_svc_job_free(&live->j);
  free(live);
}

static LIVE *live_of(FEEDS_UI *ui, const CTUI_WM_FEEDS_SVC_JOB *job) {
  for (int i = 0; i < ui->svc.nlive; i++) {
    if (&ui->svc.live[i]->j == job) {
      return ui->svc.live[i];
    }
  }

  return NULL;
}

static void preview_close(FEEDS_UI *ui) {
  /* one still fetching is left to its result (finish() lets it go): the
   * reader's job points at it */
  if (ui->svc.pv && !ui->svc.pv_loading) {
    live_free(ui, ui->svc.pv);
  }

  ui->svc.pv = NULL;
  free(ui->svc.pick);
  ui->svc.pick = NULL;
  ui->svc.preview = ui->svc.pv_loading = 0;
  ui->svc.page = -1;
}

/* the lists changed here: the sidebar follows, the page stays on its list
 * (or goes back to the Services page) */
static void lists_changed(FEEDS_UI *ui) {
  if (ui->src_kind == SRC_LIST &&
      ctui_wm_feeds_rd_list_by_key(ui, ui->src_key) < 0) {
    ui->src_kind = SRC_SERVICES;
  }

  ctui_wm_feeds_rd_side_build(ui);
}

static void finish(FEEDS_UI *ui, LIVE *live, int rc) {
  CTUI_WM_FEEDS_SVC_JOB *job = &live->j;
  if (live->purpose == SVC_RESOLVE) {
    if (rc == CTUI_WM_FEEDS_SVC_DONE) {
      ctui_wm_feeds_rd_add_url(ui, job->feed, job->title, NULL);
    }

    else {
      ctui_wm_feeds_rd_status(ui, 1, "%s", job->err);
    }

    live_free(ui, live);
    return;
  }

  if (live->purpose == SVC_ONE) {
    if (rc == CTUI_WM_FEEDS_SVC_DONE) {
      snprintf(ui->svc.one_feed, sizeof ui->svc.one_feed, "%s", job->feed);
      snprintf(ui->svc.one_title, sizeof ui->svc.one_title, "%s", job->title);
      one_folder_ask(ui, job->svc);
    }

    else {
      ctui_wm_feeds_rd_status(ui, 1, "%s", job->err);
    }

    live_free(ui, live);
    return;
  }

  if (live->purpose == SVC_PREVIEW) {
    if (live != ui->svc.pv) {
      live_free(ui, live); /* cancelled meanwhile */
      return;
    }

    ui->svc.pv_loading = 0;
    if (rc != CTUI_WM_FEEDS_SVC_DONE) {
      ctui_wm_feeds_rd_status(ui, 1, "%s", job->err);
      preview_close(ui);
      return;
    }

    ui->svc.pick = malloc((size_t)(job->nfollows ? job->nfollows : 1));
    if (!ui->svc.pick) {
      preview_close(ui);
      return;
    }

    memset(ui->svc.pick, 1, (size_t)(job->nfollows ? job->nfollows : 1));
    ctui_table_select(&ui->svc.tab, 0);
    ctui_wm_feeds_rd_status(ui, 0,
                            "%d in the list: Space unticks, Enter "
                            "subscribes the ticked ones",
                            job->nfollows);

    return;
  }

  /* SVC_SYNC */
  int i = ctui_wm_feeds_rd_list_by_key(ui, live->key);
  if (i >= 0) {
    char label[512];
    char err[512];
    ctui_wm_feeds_list_label(&ui->st.lists[i], label, sizeof label);
    CTUI_BUF names = {0};
    ctui_wm_feeds_rd_subs_changing(ui);
    int added = ctui_wm_feeds_list_synced(
        &ui->st, i, job->follows, job->nfollows,
        rc == CTUI_WM_FEEDS_SVC_DONE ? NULL : job->err, (long long)time(NULL),
        &names, err, sizeof err);

    ctui_wm_feeds_rd_subs_changed(ui);
    lists_changed(ui);
    i = ctui_wm_feeds_rd_list_by_key(ui, live->key);

    if (added < 0) {
      ctui_wm_feeds_rd_status(ui, 1, "%s: %s", label, err);
    }

    else {
      int gone = i >= 0 ? ctui_wm_feeds_list_count(&ui->st.lists[i],
                                                   CTUI_WM_FEEDS_GONE)
                        : 0;
      ctui_wm_feeds_rd_status(
          ui, 0, "%s: %d new%s%s \xc2\xb7 %d no longer in it", label, added,
          added ? ": " : "", added ? names.s : "", gone);
      ctui_wm_feeds_rd_refresh_due(ui);
    }

    free(names.s);
  }

  live_free(ui, live);
}

/* `live` stepped with `fetched` (NULL: its first step): its next fetch asked,
 * or done */
static void advance(FEEDS_UI *ui, LIVE *live, const CTUI_WM_FETCHED *fetched) {
  int rc = ctui_wm_feeds_svc_step(&live->j, fetched);
  if (rc == CTUI_WM_FEEDS_SVC_FETCH) {
    if (ctui_wm_feeds_rd_svc_ask(ui, &live->j, live->purpose) == 0) {
      return;
    }

    snprintf(live->j.err, sizeof live->j.err, "can't fetch: out of memory");
    rc = CTUI_WM_FEEDS_SVC_FAIL;
  }

  finish(ui, live, rc);
}

void ctui_wm_feeds_rd_svc_took(FEEDS_UI *ui, CTUI_WM_FEEDS_SVC_JOB *job,
                               int purpose, const CTUI_WM_FETCHED *fetched) {
  (void)purpose;
  LIVE *live = live_of(ui, job);

  if (live) {
    advance(ui, live, fetched);
  }
}

int ctui_wm_feeds_rd_svc_add(FEEDS_UI *ui, const char *typed) {
  const CTUI_WM_FEEDS_SVC *service = ctui_wm_feeds_svc_match(typed);
  if (!service) {
    return 0;
  }

  LIVE *live = live_new(ui, SVC_RESOLVE);
  if (!live) {
    ctui_wm_feeds_rd_status(ui, 1, "out of memory");
    return 1;
  }

  if (ctui_wm_feeds_svc_begin(&live->j, service, NULL, typed, &ui->st.memo) !=
      0) {
    finish(ui, live, CTUI_WM_FEEDS_SVC_FAIL);
    return 1;
  }

  ctui_wm_feeds_rd_status(ui, 0, "looking %s up…", typed);
  advance(ui, live, NULL);
  return 1;
}

void ctui_wm_feeds_rd_sync(FEEDS_UI *ui, int list) {
  if (list < 0 || list >= ui->st.nlists) {
    return;
  }

  const CTUI_WM_FEEDS_LIST *feeds_list = &ui->st.lists[list];
  char key[600];
  char label[512];

  ctui_wm_feeds_rd_list_key(feeds_list, key, sizeof key);
  ctui_wm_feeds_list_label(feeds_list, label, sizeof label);

  for (int i = 0; i < ui->svc.nlive; i++) {
    if (ui->svc.live[i]->purpose == SVC_SYNC &&
        !strcmp(ui->svc.live[i]->key, key)) {
      ctui_wm_feeds_rd_status(ui, 0, "%s: syncing already", label);
      return;
    }
  }

  const CTUI_WM_FEEDS_SVC *service =
      ctui_wm_feeds_svc_find(feeds_list->service);
  LIVE *live = service ? live_new(ui, SVC_SYNC) : NULL;

  if (!live) {
    ctui_wm_feeds_rd_status(ui, 1, "%s: %s", label,
                            service ? "out of memory" : "no such service here");
    return;
  }

  snprintf(live->key, sizeof live->key, "%s", key);
  if (ctui_wm_feeds_svc_begin(&live->j, service, feeds_list->kind,
                              feeds_list->account, &ui->st.memo) != 0) {
    finish(ui, live, CTUI_WM_FEEDS_SVC_FAIL);
    return;
  }

  ctui_wm_feeds_rd_status(ui, 0, "%s: syncing…", label);
  advance(ui, live, NULL);
}

void ctui_wm_feeds_rd_unlist(FEEDS_UI *ui, int list) {
  if (list < 0 || list >= ui->st.nlists) {
    return;
  }

  char label[512];
  char err[512];

  ctui_wm_feeds_list_label(&ui->st.lists[list], label, sizeof label);
  if (ctui_wm_feeds_list_remove(&ui->st, list, err, sizeof err) != 0) {
    ctui_wm_feeds_rd_status(ui, 1, "%s", err);
  }

  else {
    ctui_wm_feeds_rd_status(ui, 0, "%s no longer kept; its feeds stay", label);
  }

  lists_changed(ui);
}

/* the account (a list's) or the name (a single's) for offer `offer_at` asked
 * for; the preview or the folder comes on the answer */
static void account_ask(FEEDS_UI *ui, int offer_at) {
  const CTUI_WM_FEEDS_SVC_KIND *kind;
  int single;
  const CTUI_WM_FEEDS_SVC *service = offer(offer_at, &kind, &single);

  if (!service) {
    return;
  }

  char text[600];
  const char *ask = single && kind->ask ? kind->ask : service->account;

  snprintf(text, sizeof text, "%s \xc2\xb7 %s. %s %s.", service->title,
           kind->title, single ? "Which? The" : "Whose? The", ask);
  ui->svc.offer = offer_at;
  ctui_wm_feeds_rd_dlg_open(
      ui, DLG_ACCOUNT, single ? "Add a feed" : "Add a list", text, "",
      single ? "Next" : "Look", single ? "owner/repo" : "account");
}

/* the folder the single's feed goes into: the one the service's last
 * feed went into, else the service's name */
static void one_folder_ask(FEEDS_UI *ui, const CTUI_WM_FEEDS_SVC *service) {
  char text[600];
  char fill[256];

  snprintf(fill, sizeof fill, "%s", service->title);
  for (int i = ui->st.n - 1; service->site && i >= 0; i--) {
    char host[256];
    if (ctui_wm_fetch_host(ui->st.feeds[i].url, host, sizeof host) == 0 &&
        !strcmp(host, service->site)) {
      snprintf(fill, sizeof fill, "%s", ui->st.feeds[i].folder);
      break;
    }
  }

  snprintf(text, sizeof text,
           "%s: the folder it goes into (a new name makes one; empty: "
           "none).",
           ui->svc.one_title);
  ctui_wm_feeds_rd_dlg_open(ui, DLG_ONE_FOLDER, "Add a feed", text, fill, "Add",
                            "no folder");
}

/* a single's name resolved to its feed (the folder asked next) */
static void one_start(FEEDS_UI *ui, const CTUI_WM_FEEDS_SVC *service,
                      const CTUI_WM_FEEDS_SVC_KIND *kind, const char *in) {
  LIVE *live = live_new(ui, SVC_ONE);
  if (!live) {
    return;
  }

  if (ctui_wm_feeds_svc_begin(&live->j, service, kind->name, in,
                              &ui->st.memo) != 0) {
    finish(ui, live, CTUI_WM_FEEDS_SVC_FAIL);
    return;
  }

  advance(ui, live, NULL);
}

static void preview_start(FEEDS_UI *ui, const char *account) {
  const CTUI_WM_FEEDS_SVC_KIND *kind;
  int single;
  const CTUI_WM_FEEDS_SVC *service = offer(ui->svc.offer, &kind, &single);

  if (!service) {
    return;
  }

  if (single) {
    one_start(ui, service, kind, account);
    return;
  }

  preview_close(ui);
  LIVE *live = live_new(ui, SVC_PREVIEW);

  if (!live) {
    return;
  }

  if (ctui_wm_feeds_svc_begin(&live->j, service, kind->name, account,
                              &ui->st.memo) != 0) {
    ctui_wm_feeds_rd_status(ui, 1, "%s", live->j.err);
    live_free(ui, live);
    return;
  }

  ui->svc.pv = live;
  ui->svc.preview = ui->svc.pv_loading = 1;
  snprintf(ui->svc.pv_label, sizeof ui->svc.pv_label, "%s %s: %s",
           service->title, kind->name, live->j.in);
  ui->svc.tab.selected = ui->svc.tab.scroll = 0;
  advance(ui, live, NULL);
}

static int ticked(FEEDS_UI *ui) {
  int count = 0;
  for (int i = 0; ui->svc.pv && ui->svc.pick && i < ui->svc.pv->j.nfollows;
       i++) {
    count += ui->svc.pick[i] &&
             ctui_wm_feeds_find(&ui->st, ui->svc.pv->j.follows[i].url) < 0;
  }

  return count;
}

static void folder_ask(FEEDS_UI *ui) {
  if (!ui->svc.pv || ui->svc.pv_loading) {
    return;
  }

  char text[600];
  char fill[256];

  snprintf(text, sizeof text,
           "The folder %d feed%s of %s go%s into (a new name makes one; "
           "empty: none). Ones it gains later go there too.",
           ticked(ui), ticked(ui) == 1 ? "" : "s", ui->svc.pv_label,
           ticked(ui) == 1 ? "es" : "");
  snprintf(fill, sizeof fill, "%s %s", ui->svc.pv->j.svc->title,
           ui->svc.pv->j.kind);
  ctui_wm_feeds_rd_dlg_open(ui, DLG_LIST_FOLDER, "Subscribe", text, fill,
                            "Subscribe", "no folder");
}

static void subscribe(FEEDS_UI *ui, const char *folder) {
  if (!ui->svc.pv || !ui->svc.pick) {
    return;
  }

  CTUI_WM_FEEDS_SVC_JOB *job = &ui->svc.pv->j;
  const char *acc = job->account[0] ? job->account : job->in;
  char err[512];
  char key[600];

  snprintf(key, sizeof key, "%s %s %s", job->svc->name, job->kind, acc);
  ctui_wm_feeds_rd_subs_changing(ui);
  int added = ctui_wm_feeds_list_add(&ui->st, job->svc->name, job->kind, acc,
                                     folder[0] ? folder : NULL, job->follows,
                                     job->nfollows, ui->svc.pick,
                                     (long long)time(NULL), err, sizeof err);

  ctui_wm_feeds_rd_subs_changed(ui);
  if (added < 0) {
    ctui_wm_feeds_rd_status(ui, 1, "%s", err);
    return;
  }

  char label[512];
  snprintf(label, sizeof label, "%s", ui->svc.pv_label);
  preview_close(ui);
  lists_changed(ui);
  ctui_wm_feeds_rd_show(ui, SRC_LIST, key);
  ctui_wm_feeds_rd_status(ui, 0, "%s: %d subscribed%s%s%s", label, added,
                          folder[0] ? " into \"" : "", folder,
                          folder[0] ? "\"" : "");
  ctui_wm_feeds_rd_refresh_due(ui);
}

void ctui_wm_feeds_rd_svc_dialog(FEEDS_UI *ui, int kind, const char *text) {
  if (kind == DLG_ACCOUNT) {
    preview_start(ui, text);
  }

  else if (kind == DLG_LIST_FOLDER) {
    subscribe(ui, text);
  }

  else if (kind == DLG_ONE_FOLDER && ui->svc.one_feed[0]) {
    ctui_wm_feeds_rd_add_url(ui, ui->svc.one_feed, ui->svc.one_title, text);
    ui->svc.one_feed[0] = '\0';
  }

  else if (kind == DLG_UNLIST) {
    ctui_wm_feeds_rd_unlist(ui, ui->svc.dlg_list);
    ui->svc.dlg_list = -1;
  }
}

static void unlist_ask(FEEDS_UI *ui, int list) {
  if (list < 0 || list >= ui->st.nlists) {
    return;
  }

  char text[700];
  char label[512];

  ctui_wm_feeds_list_label(&ui->st.lists[list], label, sizeof label);
  snprintf(text, sizeof text,
           "Stop keeping %s? Its feeds stay subscribed; ones it gains later "
           "aren't added.",
           label);
  ui->svc.dlg_list = list;
  ctui_wm_feeds_rd_dlg_open(ui, DLG_UNLIST, "Stop keeping", text, NULL, "Stop",
                            NULL);
  ui->dlg.box.focus = 1;
}

/* --- the pages' tables --- */

static const CTUI_WM_FEEDS_LIST *shown_list(FEEDS_UI *ui) {
  int i = ctui_wm_feeds_rd_list_by_key(ui, ui->src_key);
  return ui->src_kind == SRC_LIST && i >= 0 ? &ui->st.lists[i] : NULL;
}

static void ago(long long when, char *out, size_t cap) {
  if (!when) {
    snprintf(out, cap, "never");
    return;
  }

  long long delta = (long long)time(NULL) - when;
  char span[32];

  snprintf(out, cap, "%s ago",
           ctui_wm_feeds_rd_span(delta > 0 ? delta : 0, span, sizeof span));
}

static const char *cell(void *ctx, int row, int col, char *scratch,
                        size_t cap) {
  FEEDS_UI *ui = ctx;
  if (ui->svc.page == SRC_ALL) {
    /* the preview */
    if (!ui->svc.pv || row >= ui->svc.pv->j.nfollows) {
      return "";
    }

    const CTUI_WM_FEEDS_FOLLOW *follow = &ui->svc.pv->j.follows[row];
    int sub = ctui_wm_feeds_find(&ui->st, follow->url) >= 0;

    switch (col) {
    case 0:
      return sub                                 ? " \xe2\x9c\x93"
             : ui->svc.pick && ui->svc.pick[row] ? "[x]"
                                                 : "[ ]";
    case 1:
      return follow->title[0] ? follow->title : follow->url;
    default:
      return sub ? "subscribed" : follow->url;
    }
  }

  if (ui->svc.page == SRC_SERVICES) {
    if (row < ui->st.nlists) {
      const CTUI_WM_FEEDS_LIST *list = &ui->st.lists[row];
      switch (col) {
      case 0:
        return list->err[0] ? "!" : "";
      case 1:
        ctui_wm_feeds_list_label(list, scratch, cap);
        return scratch;
      case 2:
        return list->folder[0] ? list->folder : "(none)";
      case 3:
        snprintf(scratch, cap, "%d",
                 ctui_wm_feeds_list_count(list, CTUI_WM_FEEDS_FOLLOWED));
        return scratch;
      default:
        ago(list->synced, scratch, cap);
        return scratch;
      }
    }

    const CTUI_WM_FEEDS_SVC_KIND *kind;
    const CTUI_WM_FEEDS_SVC *service = offer(row - ui->st.nlists, &kind, NULL);

    if (!service || col != 1) {
      return col == 0 ? "+" : "";
    }

    snprintf(scratch, cap, "Add: %s \xc2\xb7 %s", service->title, kind->title);
    return scratch;
  }

  const CTUI_WM_FEEDS_LIST *list = shown_list(ui);
  if (!list || row >= list->nm) {
    return "";
  }

  const CTUI_WM_FEEDS_MEMBER *member = &list->m[row];
  int found = ctui_wm_feeds_find(&ui->st, member->url);

  switch (col) {
  case 0:
    return member->state == CTUI_WM_FEEDS_GONE        ? "\xc3\x97"
           : member->state == CTUI_WM_FEEDS_DISMISSED ? "\xe2\x80\x93"
           : found >= 0                               ? "\xe2\x97\x8f"
                                                      : "\xe2\x97\x8b";
  case 1:
    return member->title[0] ? member->title : member->url;
  case 2:
    return member->state == CTUI_WM_FEEDS_GONE        ? "no longer in it"
           : member->state == CTUI_WM_FEEDS_DISMISSED ? "dismissed"
           : found >= 0 ? "followed"
                        : "followed, not subscribed";
  default:
    if (found < 0 || !ui->st.feeds[found].unread) {
      return "";
    }

    snprintf(scratch, cap, "%d", ui->st.feeds[found].unread);
    return scratch;
  }
}

static unsigned char row_fg(void *ctx, int row) {
  FEEDS_UI *ui = ctx;
  const CTUI_STYLE *style = &ui->sh->style;

  if (ui->svc.page == SRC_ALL) {
    return ui->svc.pick && ui->svc.pv && row < ui->svc.pv->j.nfollows &&
                   ui->svc.pick[row] &&
                   ctui_wm_feeds_find(&ui->st, ui->svc.pv->j.follows[row].url) <
                       0
               ? style->fg
               : style->dim_fg;
  }

  if (ui->svc.page == SRC_SERVICES) {
    return row < ui->st.nlists
               ? (ui->st.lists[row].err[0] ? style->error_fg : style->fg)
               : style->dim_fg;
  }

  const CTUI_WM_FEEDS_LIST *list = shown_list(ui);
  if (!list || row >= list->nm) {
    return style->dim_fg;
  }

  return list->m[row].state == CTUI_WM_FEEDS_GONE        ? style->mark_fg
         : list->m[row].state == CTUI_WM_FEEDS_DISMISSED ? style->dim_fg
                                                         : style->fg;
}

static void line(FEEDS_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                 int row, const char *text, unsigned char fg, int bold) {
  if (row >= self->h) {
    return;
  }

  CTUI_CELL cell = {
      .fg = fg, .bg = ui->sh->style.bg, .attr = bold ? CTUI_ATTR_BOLD : 0};
  if (ctui_utf8_width(text) > self->w - 2 || !bold) {
    ctui_widget_puts_cut(self, comp, row, 1, text, self->w - 2, fg,
                         ui->sh->style.bg);
  }

  else {
    ctui_widget_puts_cell(self, comp, row, 1, text, (size_t)-1, &cell);
  }
}

void ctui_wm_feeds_rd_svc_render(FEEDS_UI *ui, CTUI_WIDGET *self,
                                 CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh->style;
  static const CTUI_TABLE_COLUMN pv_cols[3] = {
      {"", 4, 0}, {"Name", 0, 0}, {"Feed", 30, 0}};
  static const CTUI_TABLE_COLUMN svc_cols[5] = {{"", 2, 0},
                                                {"List", 0, 0},
                                                {"Folder", 18, 0},
                                                {"Feeds", 6, 0},
                                                {"Synced", 14, 0}};
  static const CTUI_TABLE_COLUMN list_cols[4] = {
      {"", 2, 0}, {"Name", 0, 0}, {"", 24, 0}, {"Unread", 7, 0}};
  char text[1200];
  int top = 0;
  int page = ui->svc.preview ? SRC_ALL : ui->src_kind;

  if (page != ui->svc.page) {
    ui->svc.tab.selected = ui->svc.tab.scroll = 0;
    ui->svc.page = page;
  }

  ui->svc.tab_area = (CTUI_WIDGET){0};
  if (page == SRC_ALL) {
    snprintf(text, sizeof text, "Adding %s", ui->svc.pv_label);
    line(ui, self, comp, 0, text, style->title_fg, 1);

    if (ui->svc.pv_loading) {
      line(ui, self, comp, 2, "fetching the list…", style->dim_fg, 0);
      return;
    }

    snprintf(text, sizeof text,
             "%d in the list, %d ticked \xc2\xb7 Space ticks \xc2\xb7 * all "
             "or none \xc2\xb7 Enter subscribes the ticked \xc2\xb7 Esc "
             "cancels",
             ui->svc.pv ? ui->svc.pv->j.nfollows : 0, ticked(ui));
    line(ui, self, comp, 1, text, style->dim_fg, 0);
    int frame_w = self->w * 2 / 5;

    memcpy(ui->svc.pv_columns, pv_cols, sizeof pv_cols);
    ui->svc.pv_columns[2].width = frame_w < 20 ? 20 : frame_w;
    ui->svc.tab.columns = ui->svc.pv_columns;
    ui->svc.tab.column_count = 3;
    ui->svc.tab.count = ui->svc.pv ? ui->svc.pv->j.nfollows : 0;
    top = 3;
  }

  else if (page == SRC_SERVICES) {
    line(ui, self, comp, 0,
         "Services \xc2\xb7 their feeds, and lists kept subscribed",
         style->title_fg, 1);
    line(ui, self, comp, 1,
         ui->st.nlists ? "A list's new entries are subscribed daily (by the "
                         "watcher); ones it loses are marked, not removed."
                       : "Enter on an Add row: one feed (a repository's "
                         "commits, ...) or a whole list kept subscribed.",
         style->dim_fg, 0);
    ui->svc.tab.columns = svc_cols;
    /* without lists, the Add rows get the width */
    ui->svc.tab.column_count = ui->st.nlists ? 5 : 2;
    ui->svc.tab.count = ui->st.nlists + offers();
    top = 3;
  }

  else {
    const CTUI_WM_FEEDS_LIST *list = shown_list(ui);
    if (!list) {
      return;
    }

    ctui_wm_feeds_list_label(list, text, sizeof text);
    line(ui, self, comp, 0, text, style->title_fg, 1);
    char when[64];
    char next[64];
    ago(list->synced, when, sizeof when);
    long long in = ctui_wm_feeds_list_due_in(list, (long long)time(NULL));

    ctui_wm_feeds_rd_span(in > 0 ? in : 0, next, sizeof next);
    snprintf(text, sizeof text,
             "into %s%s%s \xc2\xb7 synced %s \xc2\xb7 next in %s \xc2\xb7 %d "
             "followed, %d no longer, %d dismissed",
             list->folder[0] ? "\"" : "",
             list->folder[0] ? list->folder : "no folder",
             list->folder[0] ? "\"" : "", when, next,
             ctui_wm_feeds_list_count(list, CTUI_WM_FEEDS_FOLLOWED),
             ctui_wm_feeds_list_count(list, CTUI_WM_FEEDS_GONE),
             ctui_wm_feeds_list_count(list, CTUI_WM_FEEDS_DISMISSED));
    line(ui, self, comp, 1, text, style->dim_fg, 0);
    top = 2;

    if (list->err[0]) {
      snprintf(text, sizeof text, "the last sync failed: %s", list->err);
      line(ui, self, comp, 2, text, style->error_fg, 0);
      top = 3;
    }

    top++;
    ui->svc.tab.columns = list_cols;
    ui->svc.tab.column_count = 4;
    ui->svc.tab.count = list->nm;
  }

  if (top >= self->h) {
    return;
  }

  ui->svc.tab.style = style;
  ui->svc.tab.header = 1;
  ui->svc.tab.sort_col = -1;
  ui->svc.tab.cell = cell;
  ui->svc.tab.row_fg = row_fg;
  ctui_table_select(&ui->svc.tab, ui->svc.tab.selected);
  CTUI_WIDGET list_area = *self;

  list_area.y += top;
  list_area.h -= top;

  if (list_area.buf) {
    list_area.buf += (size_t)top * (size_t)comp->cols;
  }

  list_area.widget_data = &ui->svc.tab;
  ui->svc.tab_area = list_area;
  ctui_table_render(&list_area, comp);
}

/* --- keys --- */

static int is_char(const CTUI_KEYPRESS_EVENT_DATA *keypress, uint32_t ch) {
  return keypress->type == CTUI_KEY_CHAR && keypress->ch == ch &&
         !(keypress->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

/* Enter on row */
static void activate(FEEDS_UI *ui, int row) {
  if (ui->svc.preview) {
    folder_ask(ui);
  }

  else if (ui->src_kind == SRC_SERVICES) {
    if (row < ui->st.nlists) {
      char key[600];
      ctui_wm_feeds_rd_list_key(&ui->st.lists[row], key, sizeof key);
      ctui_wm_feeds_rd_show(ui, SRC_LIST, key);
    }

    else if (row < ui->st.nlists + offers()) {
      account_ask(ui, row - ui->st.nlists);
    }
  }

  else {
    const CTUI_WM_FEEDS_LIST *list = shown_list(ui);
    if (!list || row < 0 || row >= list->nm) {
      return;
    }

    if (!ctui_wm_feeds_rd_show(ui, SRC_FEED, list->m[row].url)) {
      /* folded away: the feed's own row isn't there, its folder is */
      int found = ctui_wm_feeds_find(&ui->st, list->m[row].url);
      if (found < 0) {
        ctui_wm_feeds_rd_status(ui, 0, "not subscribed: %s", list->m[row].url);
      }

      else if (!ctui_wm_feeds_rd_show(ui, SRC_FOLDER,
                                      ui->st.feeds[found].folder)) {
        ctui_wm_feeds_rd_status(ui, 0, "%s is folded away", list->m[row].title);
      }
    }
  }
}

int ctui_wm_feeds_rd_svc_key(FEEDS_UI *ui,
                             const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (ui->svc.preview) {
    if (keypress->type == CTUI_KEY_ESC || is_char(keypress, 'q')) {
      preview_close(ui);
      ctui_wm_feeds_rd_status(ui, 0, "not added");
      return 1;
    }

    if (ui->svc.pv_loading) {
      return 1;
    }

    if (is_char(keypress, ' ') && ui->svc.pick &&
        ui->svc.tab.selected < ui->svc.pv->j.nfollows) {
      ui->svc.pick[ui->svc.tab.selected] = !ui->svc.pick[ui->svc.tab.selected];
      ctui_table_select(&ui->svc.tab, ui->svc.tab.selected + 1);
      return 1;
    }

    if (is_char(keypress, '*') && ui->svc.pick) {
      int all = ticked(ui) < ui->svc.pv->j.nfollows;
      memset(ui->svc.pick, all,
             (size_t)(ui->svc.pv->j.nfollows ? ui->svc.pv->j.nfollows : 1));
      return 1;
    }
  }

  else {
    /* src_kind, not svc.page: the sidebar hands keys over before the
     * page is drawn */
    int list = ui->src_kind == SRC_LIST
                   ? ctui_wm_feeds_rd_list_by_key(ui, ui->src_key)
               : ui->src_kind == SRC_SERVICES && ui->svc.page == SRC_SERVICES
                   ? ui->svc.tab.selected
                   : -1;
    int is_list = list >= 0 && list < ui->st.nlists;

    if (keypress->type == CTUI_KEY_LEFT || is_char(keypress, 'h')) {
      ui->focus = FOCUS_SIDE;
      return 1;
    }

    if (is_char(keypress, 's')) {
      if (is_list) {
        ctui_wm_feeds_rd_sync(ui, list);
      }

      return 1;
    }

    if (is_char(keypress, 'x') ||
        (is_char(keypress, 'd') && ui->src_kind == SRC_SERVICES)) {
      if (is_list) {
        unlist_ask(ui, list);
      }

      return 1;
    }

    if (is_char(keypress, 'd') && ui->src_kind == SRC_LIST) {
      const CTUI_WM_FEEDS_LIST *feeds_list = shown_list(ui);
      int found = feeds_list && ui->svc.tab.selected < feeds_list->nm
                      ? ctui_wm_feeds_find(
                            &ui->st, feeds_list->m[ui->svc.tab.selected].url)
                      : -1;

      if (found >= 0) {
        ctui_wm_feeds_rd_ask_remove(ui, found);
      }

      else {
        ctui_wm_feeds_rd_status(ui, 0, "not subscribed");
      }

      return 1;
    }
  }

  if (is_char(keypress, 'j') || is_char(keypress, 'k')) {
    ctui_table_select(&ui->svc.tab,
                      ui->svc.tab.selected + (keypress->ch == 'j' ? 1 : -1));
    return 1;
  }

  if (keypress->type == CTUI_KEY_RIGHT || is_char(keypress, 'l')) {
    activate(ui, ui->svc.tab.selected);
    return 1;
  }

  int what = ctui_table_key(&ui->svc.tab, keypress);
  if (what == CTUI_TABLE_ACTIVATE) {
    activate(ui, ui->svc.tab.selected);
  }

  return what != CTUI_TABLE_NONE || ui->svc.preview;
}

int ctui_wm_feeds_rd_svc_mouse(FEEDS_UI *ui,
                               const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (ui->svc.tab_area.w <= 0 || ui->svc.pv_loading) {
    return 0;
  }

  int what = ctui_table_mouse(&ui->svc.tab, &ui->svc.tab_area, mouse);
  if (what == CTUI_TABLE_ACTIVATE) {
    activate(ui, ui->svc.tab.selected);
  }

  else if (what == CTUI_TABLE_SORT) {
    ui->svc.tab.sort_col = -1;
  }

  return what != CTUI_TABLE_NONE;
}

const char *ctui_wm_feeds_rd_svc_hint(FEEDS_UI *ui) {
  if (ui->svc.preview) {
    return "Space ticks \xc2\xb7 * all/none \xc2\xb7 Enter subscribes "
           "\xc2\xb7 Esc cancels";
  }

  if (ui->focus != FOCUS_LIST) {
    return NULL;
  }

  if (ui->src_kind == SRC_SERVICES) {
    return "Enter opens a list / adds one \xc2\xb7 s sync now \xc2\xb7 x stop "
           "keeping \xc2\xb7 a add a feed \xc2\xb7 q quits";
  }

  if (ui->src_kind == SRC_LIST) {
    return "Enter shows the feed \xc2\xb7 d removes it \xc2\xb7 s sync now "
           "\xc2\xb7 x stop keeping the list \xc2\xb7 h back";
  }

  return NULL;
}

void ctui_wm_feeds_rd_svc_free(FEEDS_UI *ui) {
  preview_close(ui);
  while (ui->svc.nlive) {
    LIVE *live = ui->svc.live[--ui->svc.nlive];
    ctui_wm_feeds_svc_job_free(&live->j);
    free(live);
  }

  free(ui->svc.live);
  ui->svc.live = NULL;
}
