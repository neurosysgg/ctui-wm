/* ctui-mail's reader (reader_internal.h): the accounts' sessions and what
 * they answer, the sidebar's folders, the open folder's list (paged in a
 * chunk at a time, newest first); the open message is rd_message.c's. */
/* explicit_bzero(), pipe2() */
#define _GNU_SOURCE

#include "ui/reader_internal.h"

#include "hcache.h"
#include "imap.h"
#include "ui/load.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

void ctui_wm_mail_rd_status(MAIL_UI *ui, int error, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(ui->status, sizeof ui->status, fmt, ap);
  va_end(ap);
  ui->status_error = error;
}

void ctui_wm_mail_rd_title(MAIL_UI *ui) {
  char text[400];
  if (ui->cur >= 0) {
    snprintf(text, sizeof text, "Mail \xc2\xb7 %s", ui->box_label);
  }

  else {
    snprintf(text, sizeof text, "Mail");
  }

  ctui_wm_appshell_title(text);
}

void ctui_wm_mail_rd_ask(MAIL_UI *ui, int acc, CTUI_WM_MAIL_REQ *req) {
  if (acc < 0 || acc >= ui->nacc || !ui->acc[acc].started) {
    free(req->uids);
    free(req->set);
    free(req->data);
    ctui_wm_mail_rd_status(ui, 1, "can't ask the server (no session)");
  }

  else if (ctui_wm_mail_session_ask(&ui->acc[acc].s, req) != 0) {
    ctui_wm_mail_rd_status(ui, 1, "can't ask the server (no session)");
  }
}

const CTUI_WM_MAIL_FOLDER *ctui_wm_mail_rd_folder(MAIL_UI *ui, int acc,
                                                  const char *name) {
  if (acc < 0 || acc >= ui->nacc) {
    return NULL;
  }

  for (int i = 0; i < ui->acc[acc].nfolders; i++) {
    if (!strcmp(ui->acc[acc].folders[i].name, name)) {
      return &ui->acc[acc].folders[i];
    }
  }

  return NULL;
}

static CTUI_WM_MAIL_FOLDER *folder_mut(MAIL_UI *ui, int acc, const char *name) {
  return (CTUI_WM_MAIL_FOLDER *)ctui_wm_mail_rd_folder(ui, acc, name);
}

/* --- the sidebar --- */

void ctui_wm_mail_rd_side_build(MAIL_UI *ui) {
  SROW keep = {-1, -1};
  char keep_name[512] = "";

  if (ui->side_sel >= 0 && ui->side_sel < ui->nside) {
    keep = ui->side[ui->side_sel];
    if (keep.folder >= 0) {
      snprintf(keep_name, sizeof keep_name, "%s",
               ui->acc[keep.acc].folders[keep.folder].name);
    }
  }

  int count = 0;
  for (int acc_at = 0; acc_at < ui->nacc; acc_at++) {
    count += 1 + (ui->acc[acc_at].closed ? 0 : ui->acc[acc_at].nfolders);
  }

  SROW *rows = malloc(sizeof *rows * (size_t)(count ? count : 1));
  if (!rows) {
    return;
  }

  free(ui->side);
  ui->side = rows;
  ui->nside = 0;
  int sel = 0;

  for (int acc_at = 0; acc_at < ui->nacc; acc_at++) {
    if (keep.acc == acc_at && keep.folder < 0) {
      sel = ui->nside;
    }

    ui->side[ui->nside++] = (SROW){acc_at, -1};
    for (int folder_at = 0;
         !ui->acc[acc_at].closed && folder_at < ui->acc[acc_at].nfolders;
         folder_at++) {
      if (keep.acc == acc_at &&
          !strcmp(ui->acc[acc_at].folders[folder_at].name, keep_name)) {
        sel = ui->nside;
      }

      ui->side[ui->nside++] = (SROW){acc_at, folder_at};
    }
  }

  if (keep.acc >= 0 && keep.folder >= 0 && ui->acc[keep.acc].closed) {
    for (int i = 0; i < ui->nside; i++) {
      if (ui->side[i].acc == keep.acc) {
        sel = i;
        break;
      }
    }
  }

  ctui_wm_mail_rd_side_select(ui, sel);
}

void ctui_wm_mail_rd_side_select(MAIL_UI *ui, int row) {
  ui->side_sel = row < 0 ? 0 : row >= ui->nside ? ui->nside - 1 : row;
  /* not laid out yet: no scrolling (the drawing clamps it) */
  int page = ui->side_page > 0 ? ui->side_page : ui->nside;

  if (ui->side_sel < ui->side_top) {
    ui->side_top = ui->side_sel;
  }

  else if (ui->side_sel >= ui->side_top + page) {
    ui->side_top = ui->side_sel - page + 1;
  }
}

void ctui_wm_mail_rd_side_activate(MAIL_UI *ui) {
  if (ui->side_sel < 0 || ui->side_sel >= ui->nside) {
    return;
  }

  SROW side_row = ui->side[ui->side_sel];
  ACCT *account = &ui->acc[side_row.acc];

  if (side_row.folder < 0) {
    if (!account->secret) {
      ctui_wm_mail_rd_status(ui, 1, "%s: %s", account->a->name, account->err);
      return;
    }

    if (!account->listed && !account->nfolders) {
      CTUI_WM_MAIL_REQ request = {.kind = CTUI_WM_MAIL_REQ_FOLDERS};
      ctui_wm_mail_rd_ask(ui, side_row.acc, &request);
      ctui_wm_mail_rd_status(ui, 0, "%s: asking for its folders…",
                             account->a->name);

      return;
    }

    account->closed = !account->closed;
    ctui_wm_mail_rd_side_build(ui);
    return;
  }

  const CTUI_WM_MAIL_FOLDER *folder = &account->folders[side_row.folder];
  if (folder->noselect) {
    ctui_wm_mail_rd_status(ui, 0, "%s holds only folders", folder->label);
    return;
  }

  ctui_wm_mail_rd_open_box(ui, side_row.acc, folder->name);
  ui->focus = FOCUS_LIST;
}

/* --- the open folder --- */

/* what's known of it besides its lines (hcache.h's) */

static void chunks_free(MAIL_UI *ui) {
  for (int i = 0; i < ui->nchunks; i++) {
    free(ui->chunks[i]);
  }

  free(ui->chunks);
  free(ui->asked);
  ui->chunks = NULL;
  ui->asked = NULL;
  ui->nchunks = 0;
}

static void chunks_make(MAIL_UI *ui) {
  chunks_free(ui);
  int total = (int)((ui->count + CHUNK - 1) / CHUNK);

  ui->chunks = calloc(total ? (size_t)total : 1, sizeof *ui->chunks);
  ui->asked = calloc(total ? (size_t)total : 1, 1);

  if (!ui->chunks || !ui->asked) {
    free(ui->chunks);
    free(ui->asked);
    ui->chunks = NULL;
    ui->asked = NULL;

    return;
  }

  ui->nchunks = total;
}

/* the list emptied (a folder with nothing known yet) */
static void list_clear(MAIL_UI *ui) {
  free(ui->uids);
  ui->uids = NULL;
  ui->count = 0;
  ui->validity = ui->modseq = ui->uidnext = -1;
  chunks_make(ui);
}

/* the open folder's row (newest first): its line, NULL if not come */
static CTUI_WM_MAIL_SUMMARY *box_row(MAIL_UI *ui, long long row) {
  if (row < 0 || row >= ui->count || !ui->chunks) {
    return NULL;
  }

  LCHUNK *chunk = ui->chunks[row / CHUNK];
  return chunk && chunk->have[row % CHUNK] ? &chunk->m[row % CHUNK] : NULL;
}

int ctui_wm_mail_rd_rows(MAIL_UI *ui) {
  return ui->search ? ui->nhits : (int)ui->count;
}

const CTUI_WM_MAIL_SUMMARY *ctui_wm_mail_rd_row(MAIL_UI *ui, int row) {
  if (ui->search) {
    return row >= 0 && row < ui->nhits ? &ui->hits[row].m : NULL;
  }

  return box_row(ui, row);
}

const char *ctui_wm_mail_rd_row_box(MAIL_UI *ui, int row) {
  if (ui->search) {
    return row >= 0 && row < ui->nhits ? ui->hit_boxes[ui->hits[row].box] : "";
  }

  return ui->box;
}

unsigned ctui_wm_mail_rd_row_uid(MAIL_UI *ui, int row) {
  if (ui->search) {
    return row >= 0 && row < ui->nhits ? ui->hits[row].m.uid : 0;
  }

  return row >= 0 && row < ui->count ? ui->uids[ui->count - 1 - row] : 0;
}

void ctui_wm_mail_rd_list_fit(MAIL_UI *ui) {
  int total = ctui_wm_mail_rd_rows(ui);
  if (total != ui->list.count || !ui->list.marks) {
    unsigned char *buf = realloc(ui->list.marks, total ? (size_t)total : 1);
    if (buf) {
      if (total > ui->list.count) {
        memset(buf + ui->list.count, 0, (size_t)(total - ui->list.count));
      }

      if (!ui->list.marks) {
        memset(buf, 0, total ? (size_t)total : 1);
      }

      ui->list.marks = buf;
    }

    ui->list.count = total;
  }
}

/* uid's index in uids[0..count) (ascending), -1 if it isn't there */
static long long uid_index(const unsigned *uids, long long count,
                           unsigned uid) {
  long long lo = 0;
  long long hi = count - 1;

  while (lo <= hi) {
    long long mid = lo + (hi - lo) / 2;
    if (uids[mid] == uid) {
      return mid;
    }

    if (uids[mid] < uid) {
      lo = mid + 1;
    }

    else {
      hi = mid - 1;
    }
  }

  return -1;
}

/* uid's row in the list, -1 if it isn't there */
static int uid_row(MAIL_UI *ui, unsigned uid) {
  long long i = uid_index(ui->uids, ui->count, uid);
  return i < 0 ? -1 : (int)(ui->count - 1 - i);
}

/* `summary` kept as its UID's line (not in the list: dropped) */
static void line_put(MAIL_UI *ui, const CTUI_WM_MAIL_SUMMARY *summary) {
  int row = uid_row(ui, summary->uid);
  if (row < 0 || !ui->chunks) {
    return;
  }

  LCHUNK **chunk = &ui->chunks[row / CHUNK];
  if (!*chunk && !(*chunk = calloc(1, sizeof **chunk))) {
    return;
  }

  (*chunk)->m[row % CHUNK] = *summary;
  (*chunk)->have[row % CHUNK] = 1;
}

/* the open folder as the header cache had it: 1, or 0 if it had nothing */
static int box_load(MAIL_UI *ui, int acc, const char *name) {
  list_clear(ui);
  CTUI_WM_MAIL_BOX box;

  if (!ui->acc[acc].cache[0] ||
      !ctui_wm_mail_hcache_box_load(ui->acc[acc].cache, name, &box)) {
    return 0;
  }

  ui->uids = box.uids;
  ui->count = box.n;
  box.uids = NULL;
  ui->validity = box.validity;
  ui->modseq = box.modseq;
  ui->uidnext = box.uidnext;
  chunks_make(ui);

  for (int i = 0; i < box.nsums; i++) {
    line_put(ui, &box.sums[i]);
  }

  ctui_wm_mail_box_free(&box);
  return 1;
}

/* the UIDs whose lines are known, as a set (runs of neighbouring rows as
 * lo:hi: the UIDs between them are theirs), malloc'd; NULL if none */
static char *known_set(MAIL_UI *ui) {
  CTUI_BUF buf = {0};
  for (long long i = 0; i < ui->count;) {
    if (!box_row(ui, ui->count - 1 - i)) {
      i++;
      continue;
    }

    long long j = i;
    while (j + 1 < ui->count && box_row(ui, ui->count - 2 - j)) {
      j++;
    }

    ctui_wm_imap_set_add(&buf, ui->uids[i], ui->uids[j]);
    i = j + 1;
  }

  return buf.s;
}

void ctui_wm_mail_rd_save(MAIL_UI *ui) {
  if (ui->cur < 0 || !ui->dirty || !ui->acc[ui->cur].cache[0] ||
      ui->validity <= 0) {
    return;
  }

  CTUI_WM_MAIL_BOX mail_box = {
      ui->validity, ui->modseq, ui->uidnext, ui->uids, (int)ui->count, NULL, 0};
  mail_box.sums =
      malloc((ui->count ? (size_t)ui->count : 1) * sizeof *mail_box.sums);

  if (!mail_box.sums) {
    return;
  }

  for (long long i = 0; i < ui->count; i++) {
    /* UIDs ascending */
    const CTUI_WM_MAIL_SUMMARY *summary = box_row(ui, ui->count - 1 - i);
    if (summary) {
      mail_box.sums[mail_box.nsums++] = *summary;
    }
  }

  if (ctui_wm_mail_hcache_box_save(ui->acc[ui->cur].cache, ui->box,
                                   &mail_box) == 0) {
    ui->dirty = 0;
  }

  free(mail_box.sums);
}

/* OPEN asked with what's known, so only what changed comes */
static void ask_open(MAIL_UI *ui) {
  CTUI_WM_MAIL_REQ request = {.kind = CTUI_WM_MAIL_REQ_OPEN,
                              .id = ui->gen,
                              .validity = ui->validity,
                              .modseq = ui->modseq,
                              .uidnext = ui->uidnext};
  snprintf(request.mailbox, sizeof request.mailbox, "%s", ui->box);

  if (ui->count && ui->validity > 0) {
    request.uids = malloc((size_t)ui->count * sizeof *request.uids);
    if (request.uids) {
      memcpy(request.uids, ui->uids, (size_t)ui->count * sizeof *request.uids);
      request.nuids = (int)ui->count;
      request.set = known_set(ui);
    }

    else {
      request.validity = -1;
    }
  }

  else {
    request.validity = -1;
  }

  ui->syncing = 1;
  ctui_wm_mail_rd_ask(ui, ui->cur, &request);
}

void ctui_wm_mail_rd_resync(MAIL_UI *ui) {
  if (ui->cur >= 0) {
    ask_open(ui);
  }
}

void ctui_wm_mail_rd_open_box(MAIL_UI *ui, int acc, const char *name_in) {
  char name[sizeof ui->box]; /* name_in may be ui->box itself (opened again) */
  snprintf(name, sizeof name, "%s", name_in);
  const CTUI_WM_MAIL_FOLDER *folder = ctui_wm_mail_rd_folder(ui, acc, name);

  if (acc == ui->cur && !strcmp(name, ui->box)) {
    if (ui->search) {
      ctui_wm_mail_rd_search_end(ui);
    }

    ask_open(ui); /* the open one again: what changed */
    return;
  }

  ctui_wm_mail_rd_save(ui);
  ui->keep_row = -1;
  ctui_wm_mail_rd_message_close(ui);
  ctui_wm_mail_rd_search_end(ui);

  if (ui->cur >= 0 && ui->cur != acc) {
    ctui_wm_mail_session_forget(&ui->acc[ui->cur].s);
  }

  ui->cur = acc;
  snprintf(ui->box, sizeof ui->box, "%s", name);
  snprintf(ui->box_label, sizeof ui->box_label, "%s",
           folder ? folder->label : name);
  ui->gen++;
  ui->unseen = folder && folder->unseen >= 0 ? folder->unseen : -1;
  ui->list_err[0] = '\0';
  ui->dirty = 0;
  ui->opening = !box_load(ui, acc, name);
  free(ui->list.marks);
  ui->list.marks = NULL;
  ui->list.count = 0;
  ctui_wm_mail_rd_list_fit(ui);
  ctui_table_select(&ui->list, 0);
  ask_open(ui);
  ctui_wm_mail_rd_title(ui);
  ctui_wm_mail_rd_want_rows(ui);
}

void ctui_wm_mail_rd_reload(MAIL_UI *ui) {
  for (int acc_at = 0; acc_at < ui->nacc; acc_at++) {
    if (ui->acc[acc_at].secret) {
      CTUI_WM_MAIL_REQ request = {.kind = CTUI_WM_MAIL_REQ_FOLDERS};
      ctui_wm_mail_rd_ask(ui, acc_at, &request);
    }
  }

  if (ui->cur >= 0) {
    ask_open(ui);
  }

  if (ui->search && !ui->qedit) {
    ctui_wm_mail_rd_search_run(ui, ui->nhit_boxes > 1);
  }

  ctui_wm_mail_rd_status(ui, 0, "checking…");
  ui->waiting_note = 1;
}

/* the lines missing in the chunks on screen (and a bit around) asked for */
void ctui_wm_mail_rd_want_rows(MAIL_UI *ui) {
  if (ui->cur < 0 || !ui->nchunks || !ui->uids || ui->search) {
    return;
  }

  int page = ui->list.page > 0 ? ui->list.page : 40;
  int from = ui->list.scroll - CHUNK / 4;
  int to = ui->list.scroll + page + CHUNK / 4;

  from = from < 0 ? 0 : from;
  to = to >= ui->count ? (int)ui->count - 1 : to;

  for (int c = from / CHUNK; c <= to / CHUNK && c < ui->nchunks; c++) {
    if (ui->asked[c]) {
      continue;
    }

    ui->asked[c] = 1;
    /* the chunk's rows without a line, as UID runs (rows go down as UIDs
     * go up) */
    CTUI_BUF set = {0};
    int end = (c + 1) * CHUNK > ui->count ? (int)ui->count : (c + 1) * CHUNK;

    for (int r = end - 1; r >= c * CHUNK;) {
      if (box_row(ui, r)) {
        r--;
        continue;
      }

      int top = r;
      while (top - 1 >= c * CHUNK && !box_row(ui, top - 1)) {
        top--;
      }

      ctui_wm_imap_set_add(&set, ui->uids[ui->count - 1 - r],
                           ui->uids[ui->count - 1 - top]);
      r = top - 1;
    }

    if (!set.s) {
      continue;
    }

    CTUI_WM_MAIL_REQ request = {
        .kind = CTUI_WM_MAIL_REQ_SUMMARIES, .id = ui->gen, .set = set.s};
    snprintf(request.mailbox, sizeof request.mailbox, "%s", ui->box);
    ctui_wm_mail_rd_ask(ui, ui->cur, &request);
  }
}

static void set_unseen(MAIL_UI *ui, long long total) {
  ui->unseen = total < 0 ? 0 : total;
  CTUI_WM_MAIL_FOLDER *folder = folder_mut(ui, ui->cur, ui->box);

  if (folder) {
    folder->unseen = ui->unseen;
    folder->messages = ui->count;
  }
}

static int unread(unsigned flags) { return !(flags & CTUI_WM_MAIL_SEEN); }

void ctui_wm_mail_rd_set_flags(MAIL_UI *ui, const char *box, unsigned uid,
                               unsigned flags) {
  int known = 0;
  int delta = 0;
  int open = ui->cur >= 0 && !strcmp(box, ui->box);

  if (open) {
    long long i = uid_index(ui->uids, ui->count, uid);
    CTUI_WM_MAIL_SUMMARY *summary =
        i < 0 ? NULL : box_row(ui, ui->count - 1 - i);

    if (summary) {
      known = 1;
      delta = unread(flags) - unread(summary->flags);
      ui->dirty |= summary->flags != flags;
      summary->flags = flags;
    }
  }

  int h = ctui_wm_mail_rd_search_find(ui, box, uid);
  if (h >= 0) {
    if (!known) {
      delta = unread(flags) - unread(ui->hits[h].m.flags);
    }

    ui->hits[h].m.flags = flags;
  }

  if (!delta) {
    return;
  }

  if (open) {
    if (ui->unseen >= 0) {
      set_unseen(ui, ui->unseen + delta);
    }
  }

  else {
    CTUI_WM_MAIL_FOLDER *folder = folder_mut(ui, ui->cur, box);
    if (folder && folder->unseen >= 0) {
      folder->unseen = folder->unseen + delta < 0 ? 0 : folder->unseen + delta;
    }
  }
}

/* --- the cursor, the marks and the open message kept on their messages
 * while the rows change --- */

typedef MAIL_KEY KEY;
typedef MAIL_KEEP KEEP;

static void keep_take(MAIL_UI *ui, KEEP *keep) {
  memset(keep, 0, sizeof *keep);
  int total = ctui_wm_mail_rd_rows(ui);

  keep->sel_row = ui->list.selected;
  if (ui->list.selected >= 0 && ui->list.selected < total) {
    keep->sel = (KEY){ctui_wm_mail_rd_row_box(ui, ui->list.selected),
                      ctui_wm_mail_rd_row_uid(ui, ui->list.selected)};
  }

  int msg_at = 0;
  for (int r = 0; ui->list.marks && r < total && r < ui->list.count; r++) {
    msg_at += ui->list.marks[r] != 0;
  }

  if (!msg_at ||
      !(keep->marks = malloc((size_t)msg_at * sizeof *keep->marks))) {
    return;
  }

  for (int r = 0; r < total && r < ui->list.count; r++) {
    if (ui->list.marks[r]) {
      keep->marks[keep->nmarks++] =
          (KEY){ctui_wm_mail_rd_row_box(ui, r), ctui_wm_mail_rd_row_uid(ui, r)};
    }
  }
}

/* key's row now, -1 if it's gone */
static int row_of(MAIL_UI *ui, KEY key) {
  if (!key.uid || !key.box) {
    return -1;
  }

  if (ui->search) {
    return ctui_wm_mail_rd_search_find(ui, key.box, key.uid);
  }

  return strcmp(key.box, ui->box) != 0 ? -1 : uid_row(ui, key.uid);
}

static void keep_put(MAIL_UI *ui, KEEP *keep) {
  free(ui->list.marks);
  ui->list.marks = NULL;
  ui->list.count = 0;
  ctui_wm_mail_rd_list_fit(ui);

  for (int i = 0; i < keep->nmarks && ui->list.marks; i++) {
    int rc = row_of(ui, keep->marks[i]);
    if (rc >= 0) {
      ui->list.marks[rc] = 1;
    }
  }

  free(keep->marks);
  keep->marks = NULL;
  int row = row_of(ui, keep->sel);

  if (row < 0) {
    row = ui->keep_row >= 0 ? ui->keep_row : keep->sel_row;
  }

  int total = ctui_wm_mail_rd_rows(ui);
  ctui_table_select(&ui->list, row >= total ? total - 1 : row < 0 ? 0 : row);
  ui->keep_row = -1;

  if (ui->view) {
    int view_row = row_of(ui, (KEY){ui->view_box, ui->view_uid});
    ui->view_row = view_row >= 0           ? view_row
                   : ui->view_row >= total ? total - 1
                                           : ui->view_row;
  }
}

void ctui_wm_mail_rd_keep_begin(MAIL_UI *ui) { keep_take(ui, &ui->keeping); }

void ctui_wm_mail_rd_keep_end(MAIL_UI *ui) { keep_put(ui, &ui->keeping); }

/* the open folder's UIDs now uids[0..total) (taken): the lines known kept by
 * UID, unless fresh (what was known no longer holds) */
static void box_reuid(MAIL_UI *ui, unsigned *uids, long long total, int fresh) {
  unsigned *old = ui->uids;
  long long oldn = ui->count;
  LCHUNK **oldc = ui->chunks;
  int oldnc = ui->nchunks;

  free(ui->asked);
  ui->asked = NULL;
  ui->chunks = NULL;
  ui->nchunks = 0;
  ui->uids = uids;
  ui->count = total;
  chunks_make(ui);

  if (!fresh) {
    for (long long i = 0; i < oldn; i++) {
      long long row = oldn - 1 - i;
      LCHUNK *lchunk = oldc[row / CHUNK];

      if (lchunk && lchunk->have[row % CHUNK]) {
        line_put(ui, &lchunk->m[row % CHUNK]);
      }
    }
  }

  for (int i = 0; i < oldnc; i++) {
    free(oldc[i]);
  }

  free(oldc);
  free(old);
}

/* OPENED: the server's UIDs, the lines known kept by UID (all gone when
 * what was known no longer holds), the changed flags applied; the cursor
 * and the message shown stay on their messages */
static void opened(MAIL_UI *ui, CTUI_WM_MAIL_EV *event) {
  KEEP keep;
  keep_take(ui, &keep);
  box_reuid(ui, event->uids, event->nuids, event->fresh);
  event->uids = NULL;

  for (int i = 0; i < event->n; i++) {
    int row = uid_row(ui, event->sums[i].uid);
    CTUI_WM_MAIL_SUMMARY *summary = row < 0 ? NULL : box_row(ui, row);

    if (summary) {
      summary->flags = event->sums[i].flags;
    }

    int h = ctui_wm_mail_rd_search_find(ui, ui->box, event->sums[i].uid);
    if (h >= 0) {
      ui->hits[h].m.flags = event->sums[i].flags;
    }
  }

  ui->validity = event->uidvalidity;
  ui->modseq = event->modseq;
  ui->uidnext = event->uidnext;
  ui->dirty = 1;
  ui->opening = ui->syncing = 0;
  set_unseen(ui, event->unseen);
  keep_put(ui, &keep);
  ctui_wm_mail_rd_want_rows(ui);
}

static int cmp_u(const void *a, const void *b) {
  unsigned x = *(const unsigned *)a;
  unsigned y = *(const unsigned *)b;
  return x < y ? -1 : x > y;
}

void ctui_wm_mail_rd_drop(MAIL_UI *ui, const char *box, const unsigned *uids,
                          int total) {
  if (ui->cur < 0 || total <= 0) {
    return;
  }

  unsigned *gone = malloc((size_t)total * sizeof *gone);
  if (!gone) {
    ctui_wm_mail_rd_resync(ui);
    return;
  }

  memcpy(gone, uids, (size_t)total * sizeof *gone);
  qsort(gone, (size_t)total, sizeof *gone, cmp_u);
  KEEP keep;
  keep_take(ui, &keep);

  long long left = 0;
  long long unseen_gone = 0;
  long long known = 0;

  if (!strcmp(box, ui->box) && ui->uids) {
    unsigned *number =
        malloc((ui->count ? (size_t)ui->count : 1) * sizeof *number);
    if (!number) {
      free(gone);
      free(keep.marks);
      ctui_wm_mail_rd_resync(ui);

      return;
    }

    for (long long i = 0; i < ui->count; i++) {
      if (uid_index(gone, total, ui->uids[i]) >= 0) {
        const CTUI_WM_MAIL_SUMMARY *summary = box_row(ui, ui->count - 1 - i);
        unseen_gone += summary && unread(summary->flags);
        continue;
      }

      number[left++] = ui->uids[i];
    }

    box_reuid(ui, number, left, 0);
    ui->dirty = 1;

    if (ui->unseen >= 0) {
      set_unseen(ui, ui->unseen - unseen_gone);
    }

    known = 1;
  }

  if (ui->search) {
    int w = 0;
    for (int i = 0; i < ui->nhits; i++) {
      if (!strcmp(ui->hit_boxes[ui->hits[i].box], box) &&
          uid_index(gone, total, ui->hits[i].m.uid) >= 0) {
        unseen_gone += !known && unread(ui->hits[i].m.flags);
        continue;
      }

      ui->hits[w++] = ui->hits[i];
    }

    ui->nhits = w;
  }

  if (!known) {
    CTUI_WM_MAIL_FOLDER *folder = folder_mut(ui, ui->cur, box);
    if (folder) {
      folder->messages =
          folder->messages > total ? folder->messages - total : 0;
      if (folder->unseen >= 0) {
        folder->unseen =
            folder->unseen > unseen_gone ? folder->unseen - unseen_gone : 0;
      }
    }
  }

  free(gone);
  keep_put(ui, &keep);
  ctui_wm_mail_rd_want_rows(ui);
}

/* --- the sessions' answers --- */

/* on a session's thread */
static void on_session(CTUI_WM_MAIL_EV *event, void *ctx) {
  MAIL_UI *ui = ctx;
  pthread_mutex_lock(&ui->evlock);

  if (ui->nevq == ui->capevq) {
    int cap = ui->capevq ? ui->capevq * 2 : 32;
    CTUI_WM_MAIL_EV **grown = realloc(ui->evq, (size_t)cap * sizeof *grown);

    if (!grown) {
      pthread_mutex_unlock(&ui->evlock);
      ctui_wm_mail_ev_free(event);
      free(event);

      return;
    }

    ui->evq = grown;
    ui->capevq = cap;
  }

  ui->evq[ui->nevq++] = event;
  pthread_mutex_unlock(&ui->evlock);
  (void)!write(ui->evpipe[1], "e", 1);
}

/* acc's INBOX opened, its sidebar row selected */
static void open_inbox(MAIL_UI *ui, int acc) {
  ACCT *account = &ui->acc[acc];
  for (int i = 0; i < account->nfolders; i++) {
    if (account->folders[i].special == CTUI_WM_MAIL_F_INBOX) {
      ctui_wm_mail_rd_open_box(ui, acc, account->folders[i].name);
      for (int r = 0; r < ui->nside; r++) {
        if (ui->side[r].acc == acc && ui->side[r].folder == i) {
          ctui_wm_mail_rd_side_select(ui, r);
        }
      }

      return;
    }
  }
}

static void dispatch(MAIL_UI *ui, CTUI_WM_MAIL_EV *event) {
  ACCT *account = &ui->acc[event->account];
  if (ui->waiting_note && (event->kind == CTUI_WM_MAIL_EV_OPENED ||
                           event->kind == CTUI_WM_MAIL_EV_ERROR)) {
    ui->waiting_note = 0;
    if (!ui->status_error) {
      ui->status[0] = '\0';
    }
  }

  int here = event->account == ui->cur && !strcmp(event->mailbox, ui->box);
  switch (event->kind) {
  case CTUI_WM_MAIL_EV_STATE:
    account->online = event->online;
    snprintf(account->err, sizeof account->err, "%s", event->err);

    if (!event->online && event->account == ui->auto_acc && !account->listed) {
      /* the first account can't: the next one's INBOX then */
      for (int i = ui->auto_acc + 1; i < ui->nacc; i++) {
        if (ui->acc[i].secret) {
          ui->auto_acc = i;
          break;
        }
      }
    }

    break;
  case CTUI_WM_MAIL_EV_FOLDERS: {
    /* counts already known stay until new ones come */
    for (int i = 0; i < event->n; i++) {
      const CTUI_WM_MAIL_FOLDER *old =
          ctui_wm_mail_rd_folder(ui, event->account, event->folders[i].name);
      if (old) {
        event->folders[i].messages = old->messages;
        event->folders[i].unseen = old->unseen;
      }
    }

    free(account->folders);
    account->folders = event->folders;
    account->nfolders = event->n;
    event->folders = NULL;
    account->listed = 1;

    if (ui->cur >= 0 && event->account == ui->cur) {
      const CTUI_WM_MAIL_FOLDER *folder =
          ctui_wm_mail_rd_folder(ui, ui->cur, ui->box);
      if (folder && ui->unseen >= 0) {
        set_unseen(ui, ui->unseen);
      }
    }

    if (account->cache[0]) {
      ctui_wm_mail_hcache_prune(account->cache, account->folders,
                                account->nfolders);
    }

    ctui_wm_mail_rd_side_build(ui);
    if (ui->cur < 0 && (event->account == ui->auto_acc || ui->auto_acc < 0)) {
      open_inbox(ui, event->account);
    }

    break;
  }

  case CTUI_WM_MAIL_EV_STATUS: {
    CTUI_WM_MAIL_FOLDER *folder =
        folder_mut(ui, event->account, event->mailbox);
    if (folder && !here) {
      folder->messages = event->messages;
      folder->unseen = event->unseen;
    }

    break;
  }

  case CTUI_WM_MAIL_EV_OPENED:
    if (!here) {
      break;
    }

    if (event->reopened) {
      ask_open(ui); /* back after a drop: what changed meanwhile */
      break;
    }

    if (event->id == ui->gen) {
      opened(ui, event);
    }

    break;
  case CTUI_WM_MAIL_EV_SUMMARIES:
    if (!here || !ui->chunks) {
      break;
    }

    for (int i = 0; i < event->n; i++) {
      line_put(ui, &event->sums[i]);
    }

    ui->dirty |= event->n > 0;
    break;
  case CTUI_WM_MAIL_EV_HEAD:
    if (event->account == ui->cur && ui->view && event->id == ui->vgen) {
      ctui_wm_mail_rd_head_came(ui, event);
    }

    break;
  case CTUI_WM_MAIL_EV_SECTIONS:
    if (event->id < 0 && event->id == ui->att_op.id && ui->att_op.active) {
      ctui_wm_mail_rd_attachment_came(ui, event);
    }

    else if (event->account == ui->cur && ui->view && event->id == ui->vgen) {
      ctui_wm_mail_rd_sections_came(ui, event);
    }

    break;
  case CTUI_WM_MAIL_EV_STORED:
    break;
  case CTUI_WM_MAIL_EV_CHANGED:
    if (!here) {
      break;
    }

    if (event->messages >= 0 || event->expunged) {
      ask_open(ui); /* the UIDs changed: resynced */
      break;
    }

    for (int i = 0; i < event->n; i++) {
      long long row = ui->count - (long long)event->sums[i].seq;
      CTUI_WM_MAIL_SUMMARY *summary = row < 0 ? NULL : box_row(ui, row);

      if (summary &&
          (!event->sums[i].uid || event->sums[i].uid == summary->uid)) {
        ctui_wm_mail_rd_set_flags(ui, ui->box, summary->uid,
                                  event->sums[i].flags);
      }
    }

    break;
  case CTUI_WM_MAIL_EV_ERROR:
    switch (event->req) {
    case CTUI_WM_MAIL_REQ_FOLDERS:
      snprintf(account->err, sizeof account->err, "%s", event->err);
      ctui_wm_mail_rd_status(ui, 1, "%s: %s", account->a->name, event->err);
      break;
    case CTUI_WM_MAIL_REQ_OPEN:
    case CTUI_WM_MAIL_REQ_SUMMARIES:
      if (here && event->id == ui->gen) {
        ui->syncing = 0;
        if (ui->count) {
          /* the cached list stays */
          ctui_wm_mail_rd_status(ui, 1, "%s: %s", ui->box_label, event->err);
        }

        else {
          ui->opening = 0;
          snprintf(ui->list_err, sizeof ui->list_err, "%s", event->err);
        }
      }

      break;
    case CTUI_WM_MAIL_REQ_HEAD:
    case CTUI_WM_MAIL_REQ_SECTIONS:
      if (event->id < 0 && event->id == ui->att_op.id) {
        ui->att_op.active = 0;
        ctui_wm_mail_rd_status(ui, 1, "the attachment: %s", event->err);
      }

      else if (event->account == ui->cur && ui->view && event->id == ui->vgen) {
        ui->body_loading = 0;
        snprintf(ui->view_err, sizeof ui->view_err, "%s", event->err);
      }

      break;
    case CTUI_WM_MAIL_REQ_STORE:
      ctui_wm_mail_rd_status(ui, 1, "the flag didn't change: %s", event->err);
      ctui_wm_mail_rd_resync(ui);
      break;
    case CTUI_WM_MAIL_REQ_SEARCH:
      ctui_wm_mail_rd_search_event(ui, event);
      break;
    case CTUI_WM_MAIL_REQ_MOVE:
    case CTUI_WM_MAIL_REQ_EXPUNGE:
      ctui_wm_mail_act_event(ui, event);
      break;
    case CTUI_WM_MAIL_REQ_APPEND:
      ctui_wm_mail_rd_status(ui, 1, "sent, but no copy in %s: %s",
                             event->mailbox, event->err);
      break;
    }

    break;
  case CTUI_WM_MAIL_EV_APPENDED:
    break;
  case CTUI_WM_MAIL_EV_SEARCHED:
    ctui_wm_mail_rd_search_event(ui, event);
    break;
  case CTUI_WM_MAIL_EV_MOVED:
  case CTUI_WM_MAIL_EV_EXPUNGED:
    ctui_wm_mail_act_event(ui, event);
    break;
  }
}

static int on_events(CTUI_WIDGET *self, CTUI_EVENT *event) {
  MAIL_UI *ui = self->widget_data;
  (void)event;
  char buf[64];

  while (read(ui->evpipe[0], buf, sizeof buf) > 0) {
  }

  pthread_mutex_lock(&ui->evlock);
  CTUI_WM_MAIL_EV **mail_ev = ui->evq;
  int count = ui->nevq;

  ui->evq = NULL;
  ui->nevq = ui->capevq = 0;
  pthread_mutex_unlock(&ui->evlock);

  for (int i = 0; i < count; i++) {
    dispatch(ui, mail_ev[i]);
    ctui_wm_mail_ev_free(mail_ev[i]);
    free(mail_ev[i]);
  }

  free(mail_ev);
  ctui_wm_mail_rd_want_rows(ui);
  return count > 0;
}

/* --- setup --- */

/* the signal handler's pipe: a handler gets no userdata, so it stays a
 * global */
static int g_sig_pipe[2] = {-1, -1};

static void on_signal(int sig) {
  (void)sig;
  int saved_errno = errno;

  (void)!write(g_sig_pipe[1], "q", 1);
  errno = saved_errno;
}

static int on_sig_pipe(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)self;
  (void)event;
  char buf[16];

  while (read(g_sig_pipe[0], buf, sizeof buf) > 0) {
  }

  ctui_app_quit();
  return 1;
}

/* a session's thread, noting when it's done (quitting waits only a
 * moment for one stuck connecting) */
typedef MAIL_RUN RUN;

static void *session_thread(void *arg) {
  RUN *run = arg;
  ctui_wm_mail_session_run(&run->a->s);
  __atomic_store_n(&run->done, 1, __ATOMIC_RELEASE);

  return NULL;
}

static void sessions_stop(MAIL_UI *ui) {
  for (int i = 0; i < ui->nacc; i++) {
    if (ui->acc[i].started) {
      ctui_wm_mail_session_stop(&ui->acc[i].s);
    }
  }

  /* up to 3 s for them all */
  for (int thread_at = 0; thread_at < 150; thread_at++) {
    int left = 0;
    for (int i = 0; i < ui->nacc; i++) {
      left += ui->acc[i].started &&
              !__atomic_load_n(&ui->runs[i].done, __ATOMIC_ACQUIRE);
    }

    if (!left) {
      break;
    }

    struct timespec now = {0, 20 * 1000 * 1000};
    nanosleep(&now, NULL);
  }

  for (int i = 0; i < ui->nacc; i++) {
    ACCT *account = &ui->acc[i];
    if (account->started &&
        __atomic_load_n(&ui->runs[i].done, __ATOMIC_ACQUIRE)) {
      pthread_join(account->thread, NULL);
      ctui_wm_mail_session_free(&account->s);
      account->started = 0;
    }

    /* one still stuck: the process ends under it */
    if (account->secret && !account->started) {
      explicit_bzero(account->secret, strlen(account->secret));
      free(account->secret);
      account->secret = NULL;
    }

    if (account->smtp_secret) {
      explicit_bzero(account->smtp_secret, strlen(account->smtp_secret));
      free(account->smtp_secret);
      account->smtp_secret = NULL;
    }

    if (!account->started) {
      free(account->folders);
      account->folders = NULL;
    }
  }
}

/* the state's starting values: what isn't zero, and what points into it */
static void ui_init(MAIL_UI *ui, CTUI_WM_APPSHELL *shell) {
  ui->sh = shell;
  ui->auto_acc = -1;
  pthread_mutex_init(&ui->evlock, NULL);
  ui->evpipe[0] = ui->evpipe[1] = -1;
  ui->focus = FOCUS_LIST;
  ui->cur = -1;
  ui->unseen = -1;
  ui->validity = ui->modseq = ui->uidnext = -1;
  ui->keep_row = -1;
  ui->q = (CTUI_ENTRY){.buf = ui->qbuf, .cap = sizeof ui->qbuf};
  ui->prev_row = -1;
  ui->html = 1;
  ui->att_sel = -1;
  ui->sent_pipe[0] = ui->sent_pipe[1] = -1;
}

/* a session's answer awaited (connecting, a folder opening or syncing, a
 * search, a message's body, an attachment): ui/busy */
static int reader_busy(void *user) {
  MAIL_UI *ui = user;
  if (ui->waiting_note || ui->opening || ui->syncing || ui->busy ||
      ui->body_loading || ui->att_op.active) {
    return 1;
  }

  for (int i = 0; i < ui->nacc; i++) {
    if (ui->acc[i].started && ctui_wm_mail_session_busy(&ui->acc[i].s)) {
      return 1;
    }
  }

  /* answers taken from the sessions, not yet on the loop */
  pthread_mutex_lock(&ui->evlock);
  int queued = ui->nevq;

  pthread_mutex_unlock(&ui->evlock);
  return queued > 0;
}

int ctui_wm_mail_ui_reader(CTUI_WM_APPSHELL *shell, const char *profile_arg) {
  static MAIL_UI state;
  MAIL_UI *ui = &state;
  ui_init(ui, shell);
  CTUI_WM_MAIL_UI mail_ui;

  if (ctui_wm_mail_ui_load(&mail_ui, profile_arg) != 0) {
    return 1;
  }

  if (!mail_ui.have_vault) {
    ctui_wm_mail_ui_unload(&mail_ui);
    return 1;
  }

  if (mail_ui.n == 0) {
    fprintf(stderr,
            "ctui-mail: Thunderbird's profile %s has no mail "
            "accounts\n",
            mail_ui.profile);
    ctui_wm_mail_ui_unload(&mail_ui);
    return 1;
  }

  ui->nacc = mail_ui.n;
  ui->acc = calloc((size_t)mail_ui.n, sizeof *ui->acc);
  ui->runs = calloc((size_t)mail_ui.n, sizeof *ui->runs);

  if (!ui->acc || !ui->runs || pipe2(ui->evpipe, O_CLOEXEC | O_NONBLOCK) != 0) {
    fprintf(stderr, "ctui-mail: out of memory\n");
    return 1;
  }

  /* NSS on this thread only: every secret first, then NSS unloaded */
  for (int i = 0; i < mail_ui.n; i++) {
    ACCT *account = &ui->acc[i];
    account->a = &mail_ui.acc[i];

    if (strcmp(account->a->in.type, "imap") != 0) {
      snprintf(account->err, sizeof account->err, "%s: only IMAP is read",
               account->a->in.type[0] ? account->a->in.type : "no server");
      continue;
    }

    account->secret = ctui_wm_mail_ui_secret(
        &mail_ui, account->a, account->scope, sizeof account->scope,
        account->err, sizeof account->err);
    if (account->a->smtp.type[0] &&
        account->a->smtp.auth != CTUI_WM_MAIL_AUTH_NONE) {
      account->smtp_secret = ctui_wm_mail_ui_server_secret(
          &mail_ui, &account->a->smtp, account->smtp_scope,
          sizeof account->smtp_scope, account->smtp_err,
          sizeof account->smtp_err);
    }

    /* what the last run knew shows at once */
    if (ctui_wm_mail_hcache_dir(account->a, account->cache,
                                sizeof account->cache) != 0) {
      account->cache[0] = '\0';
    }

    else {
      ctui_wm_mail_hcache_folders_load(account->cache, &account->folders,
                                       &account->nfolders);
    }

    if (account->secret && ui->auto_acc < 0) {
      ui->auto_acc = i;
    }
  }

  ctui_wm_mail_ui_close_vault(&mail_ui);

  CTUI_GFX_MODE mode = CTUI_GFX_ANSI16;
  int rows;
  int cols;

  /* a ctui-term pane's link when there's one, else the terminal */
  if (ctui_wm_appshell_start(ui->sh, E_WRN | E_ERR, &mode, &rows, &cols) != 0) {
    fprintf(stderr, "ctui-mail: can't set up the terminal\n");
    return 1;
  }

  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  ui->list.ctx = ui;
  ui->list.cell = ctui_wm_mail_rd_cell;
  ui->list.cell_icon = ctui_wm_mail_rd_cell_icon;
  ui->list.row_fg = ctui_wm_mail_rd_fg;
  ui->list.style = &ui->sh->style;
  ui->list.header = 1;
  ui->list.sort_col = -1;

  if (ctui_wm_mail_web_init(ui) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-mail: can't start fetching\n");
    return 1;
  }

  ui->header_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_mail_rd_header_render,
                                  ctui_wm_mail_rd_header_layout);
  ui->side_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_mail_rd_side_render,
                                ctui_wm_mail_rd_side_layout);
  ui->main_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_mail_rd_main_render,
                                ctui_wm_mail_rd_main_layout);
  ui->status_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_mail_rd_status_render,
                                  ctui_wm_mail_rd_status_layout);
  ui->write_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_mail_wr_render,
                                 ctui_wm_mail_wr_layout);
  ui->dlg_w = ctui_widget_make(0, 0, 0, 0, &ui->dlg, ctui_dialog_render,
                               ctui_wm_mail_wr_dialog_layout);
  ui->pick_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_mail_act_pick_render,
                                ctui_wm_mail_act_pick_layout);
  CTUI_WIDGET *widgets[] = {&ui->header_w, &ui->side_w,   &ui->main_w,
                            &ui->write_w,  &ui->status_w, &ui->pick_w,
                            &ui->dlg_w};

  if (ctui_app_init(&ui->app, widgets, 7, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-mail: can't set up the app\n");
    return 1;
  }

  ctui_wm_appshell_setup(ui->sh, &ui->app, &ui->header_w);
  ctui_ui_busy(ui->sh->ui, reader_busy, ui);
  /* the selectors a test reads (node/ui.h; nothing without ui/) */
  ctui_ui_name(ui->sh->ui, &ui->list, "messages", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh->ui, &ui->q, "search", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh->ui, &ui->pk.e, "folders", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh->ui, &ui->dlg, "dialog", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh->ui, &ui->wr.e[0], "to", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh->ui, &ui->wr.e[1], "cc", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh->ui, &ui->wr.e[2], "bcc", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh->ui, &ui->wr.e[3], "subject", CTUI_UI_RDONLY, NULL, NULL);
  ctui_wm_mail_web_start(ui, cols, rows);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &ui->header_w,
                      ctui_wm_mail_rd_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &ui->header_w,
                      ctui_wm_mail_rd_on_mouse);
  ctui_io_watch(ui->evpipe[0], CTUI_IO_READ, &ui->status_w, on_events);
  ctui_wm_mail_wr_init(ui);

  if (pipe2(g_sig_pipe, O_CLOEXEC | O_NONBLOCK) == 0) {
    ctui_io_watch(g_sig_pipe[0], CTUI_IO_READ, &ui->status_w, on_sig_pipe);
    struct sigaction action = {.sa_handler = on_signal};

    sigemptyset(&action.sa_mask);
    sigaction(SIGHUP, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
  }

  for (int i = 0; i < ui->nacc; i++) {
    ACCT *account = &ui->acc[i];
    if (!account->secret) {
      continue;
    }

    account->s = (CTUI_WM_MAIL_SESSION){.a = account->a,
                                        .index = i,
                                        .secret = account->secret,
                                        .scope = account->scope,
                                        .report = on_session,
                                        .ud = ui};
    ui->runs[i].a = account;

    if (ctui_wm_mail_session_init(&account->s) != 0) {
      snprintf(account->err, sizeof account->err, "no pipe");
      continue;
    }

    account->started = pthread_create(&account->thread, NULL, session_thread,
                                      &ui->runs[i]) == 0;
    if (!account->started) {
      ctui_wm_mail_session_free(&account->s);
      snprintf(account->err, sizeof account->err, "no thread");
      continue;
    }

    CTUI_WM_MAIL_REQ request = {.kind = CTUI_WM_MAIL_REQ_FOLDERS};
    ctui_wm_mail_rd_ask(ui, i, &request);
  }

  ctui_wm_mail_rd_side_build(ui);
  ctui_wm_mail_rd_title(ui);
  ctui_wm_mail_rd_status(ui, 0, "connecting…");
  ui->waiting_note = 1;

  if (ui->auto_acc >= 0) {
    open_inbox(ui,
               ui->auto_acc); /* the cached one, while its session connects */
  }

  ctui_wm_appshell_attach(ui->sh, screen);
  ctui_app_run(&ui->app, screen, 0);

  ctui_wm_appshell_done(ui->sh);

  ctui_wm_mail_wr_quit(ui);
  ctui_wm_mail_rd_save(ui);

  for (int i = 0; i < ui->nacc; i++) {
    if (ui->acc[i].cache[0] && ui->acc[i].nfolders) {
      ctui_wm_mail_hcache_folders_save(ui->acc[i].cache, ui->acc[i].folders,
                                       ui->acc[i].nfolders);
    }
  }

  sessions_stop(ui);
  ctui_wm_mail_rd_message_close(ui);
  ctui_wm_mail_web_free(ui);
  chunks_free(ui);
  free(ui->uids);
  ui->uids = NULL;
  ctui_wm_mail_rd_search_end(ui);
  free(ui->list.marks);
  ui->list.marks = NULL;
  free(ui->side);
  pthread_mutex_lock(&ui->evlock);

  for (int i = 0; i < ui->nevq; i++) {
    ctui_wm_mail_ev_free(ui->evq[i]);
    free(ui->evq[i]);
  }

  free(ui->evq);
  ui->evq = NULL;
  ui->nevq = 0;
  pthread_mutex_unlock(&ui->evlock);
  ctui_wm_mail_rd_tmp_remove(ui);
  ctui_app_free(&ui->app);
  ctui_wm_appshell_stop(ui->sh); /* the link gives the screen its sink back */
  ctui_screen_free(screen);
  ctui_shutdown();
  /* a session still stuck holds its account: the process ends under it */
  int stuck = 0;

  for (int i = 0; i < ui->nacc; i++) {
    stuck |= ui->acc[i].started;
  }

  if (!stuck) {
    free(ui->acc);
    free(ui->runs);
    ctui_wm_mail_ui_unload(&mail_ui);
  }

  return 0;
}
