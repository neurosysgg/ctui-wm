/* ctui-mail's reader (reader_internal.h): the accounts' sessions and what
 * they answer, the sidebar's folders, the open folder's list (paged in a
 * chunk at a time, newest first), the open message (its parts fetched as
 * shown, marked read) and its attachments (saved through ctui-files'
 * chooser, or opened from a private temporary dir). */
/* explicit_bzero(), pipe2() */
#define _GNU_SOURCE

#include "ui/reader_internal.h"

#include "hcache.h"
#include "imap.h"
#include "mime.h"
#include "ui/load.h"

#include "base/charset.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define BODY_MAX (8ll << 20) /* a shown part's bytes fetched, at most */
#define PIC_MAX (4ll << 20)  /* an inline picture's (encoded) */

void ctui_wm_mail_rd_status(MAIL_UI *ui, int error, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(ui->status, sizeof ui->status, fmt, ap);
  va_end(ap);
  ui->status_error = error;
}

void ctui_wm_mail_rd_title(MAIL_UI *ui) {
  char t[400];
  if (ui->cur >= 0) {
    snprintf(t, sizeof t, "Mail \xc2\xb7 %s", ui->box_label);
  } else {
    snprintf(t, sizeof t, "Mail");
  }
  ctui_wm_appshell_title(t);
}

void ctui_wm_mail_rd_ask(MAIL_UI *ui, int acc, CTUI_WM_MAIL_REQ *r) {
  if (acc < 0 || acc >= ui->nacc || !ui->acc[acc].started) {
    free(r->uids);
    free(r->set);
    free(r->data);
    ctui_wm_mail_rd_status(ui, 1, "can't ask the server (no session)");
  } else if (ctui_wm_mail_session_ask(&ui->acc[acc].s, r) != 0) {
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
  int n = 0;
  for (int a = 0; a < ui->nacc; a++) {
    n += 1 + (ui->acc[a].closed ? 0 : ui->acc[a].nfolders);
  }
  SROW *rows = malloc(sizeof *rows * (size_t)(n ? n : 1));
  if (!rows) {
    return;
  }
  free(ui->side);
  ui->side = rows;
  ui->nside = 0;
  int sel = 0;
  for (int a = 0; a < ui->nacc; a++) {
    if (keep.acc == a && keep.folder < 0) {
      sel = ui->nside;
    }
    ui->side[ui->nside++] = (SROW){a, -1};
    for (int f = 0; !ui->acc[a].closed && f < ui->acc[a].nfolders; f++) {
      if (keep.acc == a && !strcmp(ui->acc[a].folders[f].name, keep_name)) {
        sel = ui->nside;
      }
      ui->side[ui->nside++] = (SROW){a, f};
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
  } else if (ui->side_sel >= ui->side_top + page) {
    ui->side_top = ui->side_sel - page + 1;
  }
}

void ctui_wm_mail_rd_side_activate(MAIL_UI *ui) {
  if (ui->side_sel < 0 || ui->side_sel >= ui->nside) {
    return;
  }
  SROW r = ui->side[ui->side_sel];
  ACCT *a = &ui->acc[r.acc];
  if (r.folder < 0) {
    if (!a->secret) {
      ctui_wm_mail_rd_status(ui, 1, "%s: %s", a->a->name, a->err);
      return;
    }
    if (!a->listed && !a->nfolders) {
      CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_FOLDERS};
      ctui_wm_mail_rd_ask(ui, r.acc, &q);
      ctui_wm_mail_rd_status(ui, 0, "%s: asking for its folders…", a->a->name);
      return;
    }
    a->closed = !a->closed;
    ctui_wm_mail_rd_side_build(ui);
    return;
  }
  const CTUI_WM_MAIL_FOLDER *f = &a->folders[r.folder];
  if (f->noselect) {
    ctui_wm_mail_rd_status(ui, 0, "%s holds only folders", f->label);
    return;
  }
  ctui_wm_mail_rd_open_box(ui, r.acc, f->name);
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
  int n = (int)((ui->count + CHUNK - 1) / CHUNK);
  ui->chunks = calloc(n ? (size_t)n : 1, sizeof *ui->chunks);
  ui->asked = calloc(n ? (size_t)n : 1, 1);
  if (!ui->chunks || !ui->asked) {
    free(ui->chunks);
    free(ui->asked);
    ui->chunks = NULL;
    ui->asked = NULL;
    return;
  }
  ui->nchunks = n;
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
  LCHUNK *c = ui->chunks[row / CHUNK];
  return c && c->have[row % CHUNK] ? &c->m[row % CHUNK] : NULL;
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
  int n = ctui_wm_mail_rd_rows(ui);
  if (n != ui->list.count || !ui->list.marks) {
    unsigned char *m = realloc(ui->list.marks, n ? (size_t)n : 1);
    if (m) {
      if (n > ui->list.count) {
        memset(m + ui->list.count, 0, (size_t)(n - ui->list.count));
      }
      if (!ui->list.marks) {
        memset(m, 0, n ? (size_t)n : 1);
      }
      ui->list.marks = m;
    }
    ui->list.count = n;
  }
}

/* uid's index in uids[0..n) (ascending), -1 if it isn't there */
static long long uid_index(const unsigned *uids, long long n, unsigned uid) {
  long long lo = 0, hi = n - 1;
  while (lo <= hi) {
    long long mid = lo + (hi - lo) / 2;
    if (uids[mid] == uid) {
      return mid;
    }
    if (uids[mid] < uid) {
      lo = mid + 1;
    } else {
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

/* m kept as its UID's line (not in the list: dropped) */
static void line_put(MAIL_UI *ui, const CTUI_WM_MAIL_SUMMARY *m) {
  int row = uid_row(ui, m->uid);
  if (row < 0 || !ui->chunks) {
    return;
  }
  LCHUNK **c = &ui->chunks[row / CHUNK];
  if (!*c && !(*c = calloc(1, sizeof **c))) {
    return;
  }
  (*c)->m[row % CHUNK] = *m;
  (*c)->have[row % CHUNK] = 1;
}

/* the open folder as the header cache had it: 1, or 0 if it had nothing */
static int box_load(MAIL_UI *ui, int acc, const char *name) {
  list_clear(ui);
  CTUI_WM_MAIL_BOX b;
  if (!ui->acc[acc].cache[0] ||
      !ctui_wm_mail_hcache_box_load(ui->acc[acc].cache, name, &b)) {
    return 0;
  }
  ui->uids = b.uids;
  ui->count = b.n;
  b.uids = NULL;
  ui->validity = b.validity;
  ui->modseq = b.modseq;
  ui->uidnext = b.uidnext;
  chunks_make(ui);
  for (int i = 0; i < b.nsums; i++) {
    line_put(ui, &b.sums[i]);
  }
  ctui_wm_mail_box_free(&b);
  return 1;
}

/* the UIDs whose lines are known, as a set (runs of neighbouring rows as
 * lo:hi: the UIDs between them are theirs), malloc'd; NULL if none */
static char *known_set(MAIL_UI *ui) {
  CTUI_BUF b = {0};
  for (long long i = 0; i < ui->count;) {
    if (!box_row(ui, ui->count - 1 - i)) {
      i++;
      continue;
    }
    long long j = i;
    while (j + 1 < ui->count && box_row(ui, ui->count - 2 - j)) {
      j++;
    }
    ctui_wm_imap_set_add(&b, ui->uids[i], ui->uids[j]);
    i = j + 1;
  }
  return b.s;
}

void ctui_wm_mail_rd_save(MAIL_UI *ui) {
  if (ui->cur < 0 || !ui->dirty || !ui->acc[ui->cur].cache[0] ||
      ui->validity <= 0) {
    return;
  }
  CTUI_WM_MAIL_BOX b = {
      ui->validity, ui->modseq, ui->uidnext, ui->uids, (int)ui->count, NULL, 0};
  b.sums = malloc((ui->count ? (size_t)ui->count : 1) * sizeof *b.sums);
  if (!b.sums) {
    return;
  }
  for (long long i = 0; i < ui->count; i++) { /* UIDs ascending */
    const CTUI_WM_MAIL_SUMMARY *m = box_row(ui, ui->count - 1 - i);
    if (m) {
      b.sums[b.nsums++] = *m;
    }
  }
  if (ctui_wm_mail_hcache_box_save(ui->acc[ui->cur].cache, ui->box, &b) == 0) {
    ui->dirty = 0;
  }
  free(b.sums);
}

/* OPEN asked with what's known, so only what changed comes */
static void ask_open(MAIL_UI *ui) {
  CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_OPEN,
                        .id = ui->gen,
                        .validity = ui->validity,
                        .modseq = ui->modseq,
                        .uidnext = ui->uidnext};
  snprintf(q.mailbox, sizeof q.mailbox, "%s", ui->box);
  if (ui->count && ui->validity > 0) {
    q.uids = malloc((size_t)ui->count * sizeof *q.uids);
    if (q.uids) {
      memcpy(q.uids, ui->uids, (size_t)ui->count * sizeof *q.uids);
      q.nuids = (int)ui->count;
      q.set = known_set(ui);
    } else {
      q.validity = -1;
    }
  } else {
    q.validity = -1;
  }
  ui->syncing = 1;
  ctui_wm_mail_rd_ask(ui, ui->cur, &q);
}

void ctui_wm_mail_rd_resync(MAIL_UI *ui) {
  if (ui->cur >= 0) {
    ask_open(ui);
  }
}

void ctui_wm_mail_rd_open_box(MAIL_UI *ui, int acc, const char *name_in) {
  char name[sizeof ui->box]; /* name_in may be ui->box itself (opened again) */
  snprintf(name, sizeof name, "%s", name_in);
  const CTUI_WM_MAIL_FOLDER *f = ctui_wm_mail_rd_folder(ui, acc, name);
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
  snprintf(ui->box_label, sizeof ui->box_label, "%s", f ? f->label : name);
  ui->gen++;
  ui->unseen = f && f->unseen >= 0 ? f->unseen : -1;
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
  for (int a = 0; a < ui->nacc; a++) {
    if (ui->acc[a].secret) {
      CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_FOLDERS};
      ctui_wm_mail_rd_ask(ui, a, &q);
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
  int from = ui->list.scroll - CHUNK / 4,
      to = ui->list.scroll + page + CHUNK / 4;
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
    CTUI_WM_MAIL_REQ q = {
        .kind = CTUI_WM_MAIL_REQ_SUMMARIES, .id = ui->gen, .set = set.s};
    snprintf(q.mailbox, sizeof q.mailbox, "%s", ui->box);
    ctui_wm_mail_rd_ask(ui, ui->cur, &q);
  }
}

static void set_unseen(MAIL_UI *ui, long long n) {
  ui->unseen = n < 0 ? 0 : n;
  CTUI_WM_MAIL_FOLDER *f = folder_mut(ui, ui->cur, ui->box);
  if (f) {
    f->unseen = ui->unseen;
    f->messages = ui->count;
  }
}

static int unread(unsigned flags) { return !(flags & CTUI_WM_MAIL_SEEN); }

void ctui_wm_mail_rd_set_flags(MAIL_UI *ui, const char *box, unsigned uid,
                               unsigned flags) {
  int known = 0, delta = 0;
  int open = ui->cur >= 0 && !strcmp(box, ui->box);
  if (open) {
    long long i = uid_index(ui->uids, ui->count, uid);
    CTUI_WM_MAIL_SUMMARY *m = i < 0 ? NULL : box_row(ui, ui->count - 1 - i);
    if (m) {
      known = 1;
      delta = unread(flags) - unread(m->flags);
      ui->dirty |= m->flags != flags;
      m->flags = flags;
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
  } else {
    CTUI_WM_MAIL_FOLDER *f = folder_mut(ui, ui->cur, box);
    if (f && f->unseen >= 0) {
      f->unseen = f->unseen + delta < 0 ? 0 : f->unseen + delta;
    }
  }
}

/* --- the cursor, the marks and the open message kept on their messages
 * while the rows change --- */

typedef MAIL_KEY KEY;
typedef MAIL_KEEP KEEP;

static void keep_take(MAIL_UI *ui, KEEP *k) {
  memset(k, 0, sizeof *k);
  int n = ctui_wm_mail_rd_rows(ui);
  k->sel_row = ui->list.selected;
  if (ui->list.selected >= 0 && ui->list.selected < n) {
    k->sel = (KEY){ctui_wm_mail_rd_row_box(ui, ui->list.selected),
                   ctui_wm_mail_rd_row_uid(ui, ui->list.selected)};
  }
  int m = 0;
  for (int r = 0; ui->list.marks && r < n && r < ui->list.count; r++) {
    m += ui->list.marks[r] != 0;
  }
  if (!m || !(k->marks = malloc((size_t)m * sizeof *k->marks))) {
    return;
  }
  for (int r = 0; r < n && r < ui->list.count; r++) {
    if (ui->list.marks[r]) {
      k->marks[k->nmarks++] =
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

static void keep_put(MAIL_UI *ui, KEEP *k) {
  free(ui->list.marks);
  ui->list.marks = NULL;
  ui->list.count = 0;
  ctui_wm_mail_rd_list_fit(ui);
  for (int i = 0; i < k->nmarks && ui->list.marks; i++) {
    int r = row_of(ui, k->marks[i]);
    if (r >= 0) {
      ui->list.marks[r] = 1;
    }
  }
  free(k->marks);
  k->marks = NULL;
  int row = row_of(ui, k->sel);
  if (row < 0) {
    row = ui->keep_row >= 0 ? ui->keep_row : k->sel_row;
  }
  int n = ctui_wm_mail_rd_rows(ui);
  ctui_table_select(&ui->list, row >= n ? n - 1 : row < 0 ? 0 : row);
  ui->keep_row = -1;
  if (ui->view) {
    int vr = row_of(ui, (KEY){ui->view_box, ui->view_uid});
    ui->view_row = vr >= 0 ? vr : ui->view_row >= n ? n - 1 : ui->view_row;
  }
}

void ctui_wm_mail_rd_keep_begin(MAIL_UI *ui) { keep_take(ui, &ui->keeping); }

void ctui_wm_mail_rd_keep_end(MAIL_UI *ui) { keep_put(ui, &ui->keeping); }

/* the open folder's UIDs now uids[0..n) (taken): the lines known kept by
 * UID, unless fresh (what was known no longer holds) */
static void box_reuid(MAIL_UI *ui, unsigned *uids, long long n, int fresh) {
  unsigned *old = ui->uids;
  long long oldn = ui->count;
  LCHUNK **oldc = ui->chunks;
  int oldnc = ui->nchunks;
  free(ui->asked);
  ui->asked = NULL;
  ui->chunks = NULL;
  ui->nchunks = 0;
  ui->uids = uids;
  ui->count = n;
  chunks_make(ui);
  if (!fresh) {
    for (long long i = 0; i < oldn; i++) {
      long long row = oldn - 1 - i;
      LCHUNK *c = oldc[row / CHUNK];
      if (c && c->have[row % CHUNK]) {
        line_put(ui, &c->m[row % CHUNK]);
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
static void opened(MAIL_UI *ui, CTUI_WM_MAIL_EV *e) {
  KEEP k;
  keep_take(ui, &k);
  box_reuid(ui, e->uids, e->nuids, e->fresh);
  e->uids = NULL;
  for (int i = 0; i < e->n; i++) {
    int row = uid_row(ui, e->sums[i].uid);
    CTUI_WM_MAIL_SUMMARY *m = row < 0 ? NULL : box_row(ui, row);
    if (m) {
      m->flags = e->sums[i].flags;
    }
    int h = ctui_wm_mail_rd_search_find(ui, ui->box, e->sums[i].uid);
    if (h >= 0) {
      ui->hits[h].m.flags = e->sums[i].flags;
    }
  }
  ui->validity = e->uidvalidity;
  ui->modseq = e->modseq;
  ui->uidnext = e->uidnext;
  ui->dirty = 1;
  ui->opening = ui->syncing = 0;
  set_unseen(ui, e->unseen);
  keep_put(ui, &k);
  ctui_wm_mail_rd_want_rows(ui);
}

static int cmp_u(const void *a, const void *b) {
  unsigned x = *(const unsigned *)a, y = *(const unsigned *)b;
  return x < y ? -1 : x > y;
}

void ctui_wm_mail_rd_drop(MAIL_UI *ui, const char *box, const unsigned *uids,
                          int n) {
  if (ui->cur < 0 || n <= 0) {
    return;
  }
  unsigned *gone = malloc((size_t)n * sizeof *gone);
  if (!gone) {
    ctui_wm_mail_rd_resync(ui);
    return;
  }
  memcpy(gone, uids, (size_t)n * sizeof *gone);
  qsort(gone, (size_t)n, sizeof *gone, cmp_u);
  KEEP k;
  keep_take(ui, &k);
  long long left = 0, unseen_gone = 0, known = 0;
  if (!strcmp(box, ui->box) && ui->uids) {
    unsigned *u = malloc((ui->count ? (size_t)ui->count : 1) * sizeof *u);
    if (!u) {
      free(gone);
      free(k.marks);
      ctui_wm_mail_rd_resync(ui);
      return;
    }
    for (long long i = 0; i < ui->count; i++) {
      if (uid_index(gone, n, ui->uids[i]) >= 0) {
        const CTUI_WM_MAIL_SUMMARY *m = box_row(ui, ui->count - 1 - i);
        unseen_gone += m && unread(m->flags);
        continue;
      }
      u[left++] = ui->uids[i];
    }
    box_reuid(ui, u, left, 0);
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
          uid_index(gone, n, ui->hits[i].m.uid) >= 0) {
        unseen_gone += !known && unread(ui->hits[i].m.flags);
        continue;
      }
      ui->hits[w++] = ui->hits[i];
    }
    ui->nhits = w;
  }
  if (!known) {
    CTUI_WM_MAIL_FOLDER *f = folder_mut(ui, ui->cur, box);
    if (f) {
      f->messages = f->messages > n ? f->messages - n : 0;
      if (f->unseen >= 0) {
        f->unseen = f->unseen > unseen_gone ? f->unseen - unseen_gone : 0;
      }
    }
  }
  free(gone);
  keep_put(ui, &k);
  ctui_wm_mail_rd_want_rows(ui);
}

/* --- the open message --- */

static void texts_free(MAIL_UI *ui) {
  for (int i = 0; ui->text && i < ui->head.parts.n; i++) {
    free(ui->text[i]);
  }
  free(ui->text);
  ui->text = NULL;
}

void ctui_wm_mail_rd_message_close(MAIL_UI *ui) {
  ui->view = 0;
  ui->vgen++;
  texts_free(ui);
  ctui_wm_mail_head_free(&ui->head);
  ui->head_have = 0;
  ui->body_loading = 0;
  ui->view_err[0] = '\0';
  free(ui->atts);
  ui->atts = NULL;
  ui->natts = 0;
  ui->att_sel = -1;
  ctui_wm_mail_web_clear(ui);
}

void ctui_wm_mail_rd_message_open(MAIL_UI *ui, int row) {
  const CTUI_WM_MAIL_SUMMARY *m = ctui_wm_mail_rd_row(ui, row);
  if (!m) {
    return;
  }
  unsigned uid = m->uid, flags = m->flags;
  char box[sizeof ui->view_box];
  snprintf(box, sizeof box, "%s", ctui_wm_mail_rd_row_box(ui, row));
  ctui_wm_mail_rd_message_close(ui);
  ui->view = 1;
  ui->view_row = row;
  ui->view_uid = uid;
  snprintf(ui->view_box, sizeof ui->view_box, "%s", box);
  ctui_table_select(&ui->list, row);
  CTUI_WM_MAIL_REQ q = {
      .kind = CTUI_WM_MAIL_REQ_HEAD, .id = ui->vgen, .uid = uid};
  snprintf(q.mailbox, sizeof q.mailbox, "%s", box);
  ctui_wm_mail_rd_ask(ui, ui->cur, &q);
  if (unread(flags)) {
    CTUI_WM_MAIL_REQ s = {
        .kind = CTUI_WM_MAIL_REQ_STORE, .id = ui->gen, .uid = uid, .add = 1};
    snprintf(s.flags, sizeof s.flags, "\\Seen");
    snprintf(s.mailbox, sizeof s.mailbox, "%s", box);
    ctui_wm_mail_rd_ask(ui, ui->cur, &s);
    ctui_wm_mail_rd_set_flags(ui, box, uid, flags | CTUI_WM_MAIL_SEEN);
  }
}

static void html_escape(const char *s, CTUI_BUF *out) {
  for (; *s; s++) {
    switch (*s) {
    case '<':
      ctui_buf_add(out, "&lt;", 4);
      break;
    case '>':
      ctui_buf_add(out, "&gt;", 4);
      break;
    case '&':
      ctui_buf_add(out, "&amp;", 5);
      break;
    case '\n':
      ctui_buf_add(out, "<br>", 4);
      break;
    default:
      ctui_buf_add(out, s, 1);
    }
  }
}

/* the parts shown in the mode wanted, as one document */
static void body_show(MAIL_UI *ui) {
  if (!ui->text) {
    return;
  }
  int bit = ui->html ? CTUI_WM_MAIL_SHOW_HTML : CTUI_WM_MAIL_SHOW_PLAIN;
  int html = 0, any = 0;
  for (int i = 0; i < ui->head.parts.n; i++) {
    const CTUI_WM_MAIL_PART *p = &ui->head.parts.p[i];
    if ((p->show & bit) && ui->text[i]) {
      any = 1;
      html |= !strcmp(p->subtype, "html");
    }
  }
  CTUI_BUF b = {0};
  for (int i = 0; i < ui->head.parts.n; i++) {
    const CTUI_WM_MAIL_PART *p = &ui->head.parts.p[i];
    if (!(p->show & bit) || !ui->text[i]) {
      continue;
    }
    if (!html) {
      if (b.len) {
        ctui_buf_add(&b, "\n\n", 2);
      }
      ctui_buf_add(&b, ui->text[i], strlen(ui->text[i]));
    } else if (!strcmp(p->subtype, "html")) {
      ctui_buf_add(&b, ui->text[i], strlen(ui->text[i]));
    } else {
      ctui_buf_add(&b, "<p>", 3);
      html_escape(ui->text[i], &b);
      ctui_buf_add(&b, "</p>", 4);
    }
  }
  const char *s = b.s ? b.s : "";
  ctui_wm_mail_web_show(ui, s, any ? b.len : 0, any && html);
  free(b.s);
}

void ctui_wm_mail_rd_switch_body(MAIL_UI *ui) {
  if (!ui->view || !ui->text) {
    return;
  }
  int has_plain = 0, has_html = 0;
  for (int i = 0; i < ui->head.parts.n; i++) {
    has_plain |= (ui->head.parts.p[i].show & CTUI_WM_MAIL_SHOW_PLAIN) &&
                 !strcmp(ui->head.parts.p[i].subtype, "plain");
    has_html |= (ui->head.parts.p[i].show & CTUI_WM_MAIL_SHOW_HTML) &&
                !strcmp(ui->head.parts.p[i].subtype, "html");
  }
  if (!has_plain || !has_html) {
    ctui_wm_mail_rd_status(ui, 0, "this mail comes only as %s",
                           has_html ? "HTML" : "plain text");
    return;
  }
  ui->html = !ui->html;
  body_show(ui);
  ctui_wm_mail_rd_status(ui, 0, "showing its %s",
                         ui->html ? "HTML" : "plain text");
}

/* the head came: the parts to show asked for, the attachments listed */
static void head_came(MAIL_UI *ui, CTUI_WM_MAIL_EV *e) {
  ui->head = e->head;
  memset(&e->head, 0, sizeof e->head);
  ui->head_have = 1;
  ui->text = calloc((size_t)ui->head.parts.n, sizeof *ui->text);
  ui->atts = calloc((size_t)ui->head.parts.n, sizeof *ui->atts);
  if (!ui->text || !ui->atts) {
    snprintf(ui->view_err, sizeof ui->view_err, "out of memory");
    return;
  }
  CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_SECTIONS,
                        .id = ui->vgen,
                        .uid = ui->head.uid,
                        .max = BODY_MAX};
  snprintf(q.mailbox, sizeof q.mailbox, "%s", ui->view_box);
  ui->nsecpart = 0;
  for (int i = 0; i < ui->head.parts.n; i++) {
    const CTUI_WM_MAIL_PART *p = &ui->head.parts.p[i];
    if (p->listed) {
      ui->atts[ui->natts++] = i;
    }
    if (p->show && q.nsecs < CTUI_WM_MAIL_SECS) {
      ui->secpart[ui->nsecpart++] = i;
      snprintf(q.secs[q.nsecs++], sizeof q.secs[0], "%s", p->section);
    }
  }
  /* the pictures the HTML may name by cid: in the room left (an inline
   * one, or one also listed as an attachment) */
  for (int i = 0; i < ui->head.parts.n && q.nsecs < CTUI_WM_MAIL_SECS; i++) {
    const CTUI_WM_MAIL_PART *p = &ui->head.parts.p[i];
    if (!p->show && p->cid[0] && !strcmp(p->type, "image") &&
        p->size <= PIC_MAX) {
      ui->secpart[ui->nsecpart++] = i;
      snprintf(q.secs[q.nsecs++], sizeof q.secs[0], "%s", p->section);
    }
  }
  ui->att_sel = ui->natts ? 0 : -1;
  if (q.nsecs) {
    ui->body_loading = 1;
    ctui_wm_mail_rd_ask(ui, ui->cur, &q);
  } else {
    body_show(ui);
  }
}

static void sections_came(MAIL_UI *ui, CTUI_WM_MAIL_EV *e) {
  ui->body_loading = 0;
  for (int k = 0; k < e->n && k < ui->nsecpart; k++) {
    int i = ui->secpart[k];
    const CTUI_WM_MAIL_PART *p = &ui->head.parts.p[i];
    const CTUI_BUF *raw = &e->secs[k];
    if (!p->show) {
      /* an inline picture: its bytes */
      CTUI_BUF pic = {0};
      if (raw->s) {
        ctui_wm_mail_decode(p->encoding, raw->s, raw->len, &pic);
      }
      ctui_wm_mail_web_resource(ui, i, pic.s, pic.len);
      continue;
    }
    CTUI_BUF out = {0};
    char cs[64];
    snprintf(cs, sizeof cs, "%s", p->charset);
    if (!cs[0] && !strcmp(p->subtype, "html") && raw->s) {
      /* no charset said: the page's own <meta>, else UTF-8 */
      CTUI_BUF dec = {0};
      ctui_wm_mail_decode(p->encoding, raw->s, raw->len, &dec);
      if (dec.s) {
        ctui_wm_charset_sniff(dec.s, dec.len < 4096 ? dec.len : 4096, cs,
                              sizeof cs);
      }
      free(dec.s);
    }
    ctui_wm_mail_text(p->encoding, cs, p->flowed, p->delsp,
                      raw->s ? raw->s : "", raw->len, &out);
    ui->text[i] = out.s;
  }
  body_show(ui);
}

/* a name for a part's file: no path in it, not hidden */
static void file_name(const CTUI_WM_MAIL_PART *p, char *out, size_t cap) {
  if (p->name[0]) {
    snprintf(out, cap, "%s", p->name);
  } else if (!strcmp(p->type, "message")) {
    snprintf(out, cap, "message-%s.eml", p->section);
  } else {
    snprintf(out, cap, "part-%s.%s", p->section,
             p->subtype[0] ? p->subtype : "bin");
  }
  for (char *c = out; *c; c++) {
    if (*c == '/' || *c == '\\') {
      *c = '_';
    }
  }
  if (out[0] == '.' || !out[0]) {
    out[0] = '_';
  }
}

static int tmp_dir(MAIL_UI *ui) {
  if (ui->tmp[0]) {
    return 0;
  }
  const char *rt = getenv("XDG_RUNTIME_DIR");
  char base[4096];
  if (rt && rt[0] == '/') {
    snprintf(base, sizeof base, "%s/ctui-mail", rt);
  } else {
    snprintf(base, sizeof base, "/tmp/ctui-mail-%u", (unsigned)getuid());
  }
  if (mkdir(base, 0700) != 0 && errno != EEXIST) {
    return -1;
  }
  snprintf(ui->tmp, sizeof ui->tmp, "%s/%d", base, (int)getpid());
  if (mkdir(ui->tmp, 0700) != 0 && errno != EEXIST) {
    ui->tmp[0] = '\0';
    return -1;
  }
  return 0;
}

static void tmp_remove(MAIL_UI *ui) {
  if (!ui->tmp[0]) {
    return;
  }
  DIR *d = opendir(ui->tmp);
  struct dirent *de;
  while (d && (de = readdir(d)) != NULL) {
    if (strcmp(de->d_name, ".") != 0 && strcmp(de->d_name, "..") != 0) {
      char p[8400];
      snprintf(p, sizeof p, "%s/%s", ui->tmp, de->d_name);
      unlink(p);
    }
  }
  if (d) {
    closedir(d);
  }
  rmdir(ui->tmp);
}

void ctui_wm_mail_rd_attachment(MAIL_UI *ui, int open) {
  if (!ui->view || ui->att_sel < 0 || ui->att_sel >= ui->natts) {
    ctui_wm_mail_rd_status(ui, 0, "no attachment here");
    return;
  }
  if (ui->att_op.active) {
    ctui_wm_mail_rd_status(ui, 0, "one attachment at a time: wait for it");
    return;
  }
  const CTUI_WM_MAIL_PART *p = &ui->head.parts.p[ui->atts[ui->att_sel]];
  char name[300];
  file_name(p, name, sizeof name);
  if (open) {
    if (tmp_dir(ui) != 0) {
      ctui_wm_mail_rd_status(ui, 1, "can't make a temporary dir");
      return;
    }
    snprintf(ui->att_op.path, sizeof ui->att_op.path, "%s/%s", ui->tmp, name);
  } else {
    char dir[4096] = "";
    const char *home = getenv("HOME");
    struct stat st;
    if (home) {
      snprintf(dir, sizeof dir, "%s/Downloads", home);
      if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
        snprintf(dir, sizeof dir, "%s", home);
      }
    }
    int r = ctui_wm_appshell_choose(ui->sh, "save", dir[0] ? dir : NULL, name,
                                    "Save the attachment", NULL,
                                    ui->att_op.path, sizeof ui->att_op.path);
    if (r <= 0) {
      ctui_wm_mail_rd_status(
          ui, r < 0, "%s", r < 0 ? "ctui-files couldn't be run" : "not saved");
      return;
    }
  }
  ui->att_op.active = 1;
  ui->att_op.open = open;
  ui->att_op.id = -(++ui->agen);
  snprintf(ui->att_op.enc, sizeof ui->att_op.enc, "%s", p->encoding);
  CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_SECTIONS,
                        .id = ui->att_op.id,
                        .uid = ui->head.uid,
                        .nsecs = 1};
  snprintf(q.secs[0], sizeof q.secs[0], "%s", p->section);
  snprintf(q.mailbox, sizeof q.mailbox, "%s", ui->view_box);
  ctui_wm_mail_rd_ask(ui, ui->cur, &q);
  ctui_wm_mail_rd_status(ui, 0, "fetching %s…", name);
}

static void attachment_came(MAIL_UI *ui, CTUI_WM_MAIL_EV *e) {
  ui->att_op.active = 0;
  CTUI_BUF out = {0};
  ctui_wm_mail_decode(ui->att_op.enc, e->secs[0].s ? e->secs[0].s : "",
                      e->secs[0].len, &out);
  int fd = open(ui->att_op.path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
                ui->att_op.open ? 0600 : 0644);
  size_t done = 0;
  while (fd >= 0 && done < out.len) {
    ssize_t w = write(fd, out.s + done, out.len - done);
    if (w <= 0) {
      break;
    }
    done += (size_t)w;
  }
  int ok = fd >= 0 && done == out.len && close(fd) == 0;
  if (!ok && fd >= 0) {
    close(fd);
  }
  free(out.s);
  if (!ok) {
    ctui_wm_mail_rd_status(ui, 1, "%s: %s", ui->att_op.path, strerror(errno));
    return;
  }
  if (ui->att_op.open) {
    int failed = ctui_wm_appshell_open(ui->sh, ui->att_op.path) != 0;
    ctui_wm_mail_rd_status(ui, failed, "%s %s",
                           failed ? "can't open" : "opened",
                           strrchr(ui->att_op.path, '/') + 1);
  } else {
    ctui_wm_mail_rd_status(ui, 0, "saved %s", ui->att_op.path);
  }
}

void ctui_wm_mail_rd_link(MAIL_UI *ui, const char *url) {
  if (!url) {
    return;
  }
  if (strncasecmp(url, "https://", 8) != 0 &&
      strncasecmp(url, "http://", 7) != 0) {
    ctui_wm_mail_rd_status(ui, 0, "%s: only web links open from here", url);
    return;
  }
  int failed = ctui_wm_appshell_open(ui->sh, url) != 0;
  ctui_wm_mail_rd_status(ui, failed, "%s %s", failed ? "can't open" : "opened",
                         url);
}

/* --- the sessions' answers --- */

/* on a session's thread */
static void on_session(CTUI_WM_MAIL_EV *e, void *ud) {
  MAIL_UI *ui = ud;
  pthread_mutex_lock(&ui->evlock);
  if (ui->nevq == ui->capevq) {
    int cap = ui->capevq ? ui->capevq * 2 : 32;
    CTUI_WM_MAIL_EV **q = realloc(ui->evq, (size_t)cap * sizeof *q);
    if (!q) {
      pthread_mutex_unlock(&ui->evlock);
      ctui_wm_mail_ev_free(e);
      free(e);
      return;
    }
    ui->evq = q;
    ui->capevq = cap;
  }
  ui->evq[ui->nevq++] = e;
  pthread_mutex_unlock(&ui->evlock);
  (void)!write(ui->evpipe[1], "e", 1);
}

/* acc's INBOX opened, its sidebar row selected */
static void open_inbox(MAIL_UI *ui, int acc) {
  ACCT *a = &ui->acc[acc];
  for (int i = 0; i < a->nfolders; i++) {
    if (a->folders[i].special == CTUI_WM_MAIL_F_INBOX) {
      ctui_wm_mail_rd_open_box(ui, acc, a->folders[i].name);
      for (int r = 0; r < ui->nside; r++) {
        if (ui->side[r].acc == acc && ui->side[r].folder == i) {
          ctui_wm_mail_rd_side_select(ui, r);
        }
      }
      return;
    }
  }
}

static void dispatch(MAIL_UI *ui, CTUI_WM_MAIL_EV *e) {
  ACCT *a = &ui->acc[e->account];
  if (ui->waiting_note &&
      (e->kind == CTUI_WM_MAIL_EV_OPENED || e->kind == CTUI_WM_MAIL_EV_ERROR)) {
    ui->waiting_note = 0;
    if (!ui->status_error) {
      ui->status[0] = '\0';
    }
  }
  int here = e->account == ui->cur && !strcmp(e->mailbox, ui->box);
  switch (e->kind) {
  case CTUI_WM_MAIL_EV_STATE:
    a->online = e->online;
    snprintf(a->err, sizeof a->err, "%s", e->err);
    if (!e->online && e->account == ui->auto_acc && !a->listed) {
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
    for (int i = 0; i < e->n; i++) {
      const CTUI_WM_MAIL_FOLDER *old =
          ctui_wm_mail_rd_folder(ui, e->account, e->folders[i].name);
      if (old) {
        e->folders[i].messages = old->messages;
        e->folders[i].unseen = old->unseen;
      }
    }
    free(a->folders);
    a->folders = e->folders;
    a->nfolders = e->n;
    e->folders = NULL;
    a->listed = 1;
    if (ui->cur >= 0 && e->account == ui->cur) {
      const CTUI_WM_MAIL_FOLDER *f =
          ctui_wm_mail_rd_folder(ui, ui->cur, ui->box);
      if (f && ui->unseen >= 0) {
        set_unseen(ui, ui->unseen);
      }
    }
    if (a->cache[0]) {
      ctui_wm_mail_hcache_prune(a->cache, a->folders, a->nfolders);
    }
    ctui_wm_mail_rd_side_build(ui);
    if (ui->cur < 0 && (e->account == ui->auto_acc || ui->auto_acc < 0)) {
      open_inbox(ui, e->account);
    }
    break;
  }
  case CTUI_WM_MAIL_EV_STATUS: {
    CTUI_WM_MAIL_FOLDER *f = folder_mut(ui, e->account, e->mailbox);
    if (f && !here) {
      f->messages = e->messages;
      f->unseen = e->unseen;
    }
    break;
  }
  case CTUI_WM_MAIL_EV_OPENED:
    if (!here) {
      break;
    }
    if (e->reopened) {
      ask_open(ui); /* back after a drop: what changed meanwhile */
      break;
    }
    if (e->id == ui->gen) {
      opened(ui, e);
    }
    break;
  case CTUI_WM_MAIL_EV_SUMMARIES:
    if (!here || !ui->chunks) {
      break;
    }
    for (int i = 0; i < e->n; i++) {
      line_put(ui, &e->sums[i]);
    }
    ui->dirty |= e->n > 0;
    break;
  case CTUI_WM_MAIL_EV_HEAD:
    if (e->account == ui->cur && ui->view && e->id == ui->vgen) {
      head_came(ui, e);
    }
    break;
  case CTUI_WM_MAIL_EV_SECTIONS:
    if (e->id < 0 && e->id == ui->att_op.id && ui->att_op.active) {
      attachment_came(ui, e);
    } else if (e->account == ui->cur && ui->view && e->id == ui->vgen) {
      sections_came(ui, e);
    }
    break;
  case CTUI_WM_MAIL_EV_STORED:
    break;
  case CTUI_WM_MAIL_EV_CHANGED:
    if (!here) {
      break;
    }
    if (e->messages >= 0 || e->expunged) {
      ask_open(ui); /* the UIDs changed: resynced */
      break;
    }
    for (int i = 0; i < e->n; i++) {
      long long row = ui->count - (long long)e->sums[i].seq;
      CTUI_WM_MAIL_SUMMARY *m = row < 0 ? NULL : box_row(ui, row);
      if (m && (!e->sums[i].uid || e->sums[i].uid == m->uid)) {
        ctui_wm_mail_rd_set_flags(ui, ui->box, m->uid, e->sums[i].flags);
      }
    }
    break;
  case CTUI_WM_MAIL_EV_ERROR:
    switch (e->req) {
    case CTUI_WM_MAIL_REQ_FOLDERS:
      snprintf(a->err, sizeof a->err, "%s", e->err);
      ctui_wm_mail_rd_status(ui, 1, "%s: %s", a->a->name, e->err);
      break;
    case CTUI_WM_MAIL_REQ_OPEN:
    case CTUI_WM_MAIL_REQ_SUMMARIES:
      if (here && e->id == ui->gen) {
        ui->syncing = 0;
        if (ui->count) {
          /* the cached list stays */
          ctui_wm_mail_rd_status(ui, 1, "%s: %s", ui->box_label, e->err);
        } else {
          ui->opening = 0;
          snprintf(ui->list_err, sizeof ui->list_err, "%s", e->err);
        }
      }
      break;
    case CTUI_WM_MAIL_REQ_HEAD:
    case CTUI_WM_MAIL_REQ_SECTIONS:
      if (e->id < 0 && e->id == ui->att_op.id) {
        ui->att_op.active = 0;
        ctui_wm_mail_rd_status(ui, 1, "the attachment: %s", e->err);
      } else if (e->account == ui->cur && ui->view && e->id == ui->vgen) {
        ui->body_loading = 0;
        snprintf(ui->view_err, sizeof ui->view_err, "%s", e->err);
      }
      break;
    case CTUI_WM_MAIL_REQ_STORE:
      ctui_wm_mail_rd_status(ui, 1, "the flag didn't change: %s", e->err);
      ctui_wm_mail_rd_resync(ui);
      break;
    case CTUI_WM_MAIL_REQ_SEARCH:
      ctui_wm_mail_rd_search_event(ui, e);
      break;
    case CTUI_WM_MAIL_REQ_MOVE:
    case CTUI_WM_MAIL_REQ_EXPUNGE:
      ctui_wm_mail_act_event(ui, e);
      break;
    case CTUI_WM_MAIL_REQ_APPEND:
      ctui_wm_mail_rd_status(ui, 1, "sent, but no copy in %s: %s", e->mailbox,
                             e->err);
      break;
    }
    break;
  case CTUI_WM_MAIL_EV_APPENDED:
    break;
  case CTUI_WM_MAIL_EV_SEARCHED:
    ctui_wm_mail_rd_search_event(ui, e);
    break;
  case CTUI_WM_MAIL_EV_MOVED:
  case CTUI_WM_MAIL_EV_EXPUNGED:
    ctui_wm_mail_act_event(ui, e);
    break;
  }
}

static int on_events(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  MAIL_UI *ui = self->widget_data;
  (void)ev;
  char b[64];
  while (read(ui->evpipe[0], b, sizeof b) > 0) {
  }
  pthread_mutex_lock(&ui->evlock);
  CTUI_WM_MAIL_EV **q = ui->evq;
  int n = ui->nevq;
  ui->evq = NULL;
  ui->nevq = ui->capevq = 0;
  pthread_mutex_unlock(&ui->evlock);
  for (int i = 0; i < n; i++) {
    dispatch(ui, q[i]);
    ctui_wm_mail_ev_free(q[i]);
    free(q[i]);
  }
  free(q);
  ctui_wm_mail_rd_want_rows(ui);
  return n > 0;
}

/* --- setup --- */

/* the signal handler's pipe: a handler gets no userdata, so it stays a
 * global */
static int g_sig_pipe[2] = {-1, -1};

static void on_signal(int sig) {
  (void)sig;
  int e = errno;
  (void)!write(g_sig_pipe[1], "q", 1);
  errno = e;
}

static int on_sig_pipe(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  char b[16];
  while (read(g_sig_pipe[0], b, sizeof b) > 0) {
  }
  ctui_app_quit();
  return 1;
}

/* a session's thread, noting when it's done (quitting waits only a
 * moment for one stuck connecting) */
typedef MAIL_RUN RUN;

static void *session_thread(void *arg) {
  RUN *r = arg;
  ctui_wm_mail_session_run(&r->a->s);
  __atomic_store_n(&r->done, 1, __ATOMIC_RELEASE);
  return NULL;
}

static void sessions_stop(MAIL_UI *ui) {
  for (int i = 0; i < ui->nacc; i++) {
    if (ui->acc[i].started) {
      ctui_wm_mail_session_stop(&ui->acc[i].s);
    }
  }
  /* up to 3 s for them all */
  for (int t = 0; t < 150; t++) {
    int left = 0;
    for (int i = 0; i < ui->nacc; i++) {
      left += ui->acc[i].started &&
              !__atomic_load_n(&ui->runs[i].done, __ATOMIC_ACQUIRE);
    }
    if (!left) {
      break;
    }
    struct timespec ts = {0, 20 * 1000 * 1000};
    nanosleep(&ts, NULL);
  }
  for (int i = 0; i < ui->nacc; i++) {
    ACCT *a = &ui->acc[i];
    if (a->started && __atomic_load_n(&ui->runs[i].done, __ATOMIC_ACQUIRE)) {
      pthread_join(a->thread, NULL);
      ctui_wm_mail_session_free(&a->s);
      a->started = 0;
    }
    /* one still stuck: the process ends under it */
    if (a->secret && !a->started) {
      explicit_bzero(a->secret, strlen(a->secret));
      free(a->secret);
      a->secret = NULL;
    }
    if (a->smtp_secret) {
      explicit_bzero(a->smtp_secret, strlen(a->smtp_secret));
      free(a->smtp_secret);
      a->smtp_secret = NULL;
    }
    if (!a->started) {
      free(a->folders);
      a->folders = NULL;
    }
  }
}

/* the state's starting values: what isn't zero, and what points into it */
static void ui_init(MAIL_UI *ui, CTUI_WM_APPSHELL *sh) {
  ui->sh = sh;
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

int ctui_wm_mail_ui_reader(CTUI_WM_APPSHELL *sh, const char *profile_arg) {
  static MAIL_UI state;
  MAIL_UI *ui = &state;
  ui_init(ui, sh);
  CTUI_WM_MAIL_UI m;
  if (ctui_wm_mail_ui_load(&m, profile_arg) != 0) {
    return 1;
  }
  if (!m.have_vault) {
    ctui_wm_mail_ui_unload(&m);
    return 1;
  }
  if (m.n == 0) {
    fprintf(stderr,
            "ctui-mail: Thunderbird's profile %s has no mail "
            "accounts\n",
            m.profile);
    ctui_wm_mail_ui_unload(&m);
    return 1;
  }
  ui->nacc = m.n;
  ui->acc = calloc((size_t)m.n, sizeof *ui->acc);
  ui->runs = calloc((size_t)m.n, sizeof *ui->runs);
  if (!ui->acc || !ui->runs || pipe2(ui->evpipe, O_CLOEXEC | O_NONBLOCK) != 0) {
    fprintf(stderr, "ctui-mail: out of memory\n");
    return 1;
  }
  /* NSS on this thread only: every secret first, then NSS unloaded */
  for (int i = 0; i < m.n; i++) {
    ACCT *a = &ui->acc[i];
    a->a = &m.acc[i];
    if (strcmp(a->a->in.type, "imap") != 0) {
      snprintf(a->err, sizeof a->err, "%s: only IMAP is read",
               a->a->in.type[0] ? a->a->in.type : "no server");
      continue;
    }
    a->secret = ctui_wm_mail_ui_secret(&m, a->a, a->scope, sizeof a->scope,
                                       a->err, sizeof a->err);
    if (a->a->smtp.type[0] && a->a->smtp.auth != CTUI_WM_MAIL_AUTH_NONE) {
      a->smtp_secret = ctui_wm_mail_ui_server_secret(
          &m, &a->a->smtp, a->smtp_scope, sizeof a->smtp_scope, a->smtp_err,
          sizeof a->smtp_err);
    }
    /* what the last run knew shows at once */
    if (ctui_wm_mail_hcache_dir(a->a, a->cache, sizeof a->cache) != 0) {
      a->cache[0] = '\0';
    } else {
      ctui_wm_mail_hcache_folders_load(a->cache, &a->folders, &a->nfolders);
    }
    if (a->secret && ui->auto_acc < 0) {
      ui->auto_acc = i;
    }
  }
  ctui_wm_mail_ui_close_vault(&m);

  CTUI_GFX_MODE gfx = CTUI_GFX_ANSI16;
  if (ctui_init(E_WRN | E_ERR, &gfx) != 0) {
    fprintf(stderr, "ctui-mail: can't set up the terminal\n");
    return 1;
  }
  int rows, cols;
  ctui_get_termsize(&rows, &cols);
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
  ctui_wm_mail_web_start(ui, cols, rows);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &ui->header_w,
                      ctui_wm_mail_rd_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &ui->header_w,
                      ctui_wm_mail_rd_on_mouse);
  ctui_io_watch(ui->evpipe[0], CTUI_IO_READ, &ui->status_w, on_events);
  ctui_wm_mail_wr_init(ui);
  if (pipe2(g_sig_pipe, O_CLOEXEC | O_NONBLOCK) == 0) {
    ctui_io_watch(g_sig_pipe[0], CTUI_IO_READ, &ui->status_w, on_sig_pipe);
    struct sigaction sa = {.sa_handler = on_signal};
    sigemptyset(&sa.sa_mask);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
  }

  for (int i = 0; i < ui->nacc; i++) {
    ACCT *a = &ui->acc[i];
    if (!a->secret) {
      continue;
    }
    a->s = (CTUI_WM_MAIL_SESSION){.a = a->a,
                                  .index = i,
                                  .secret = a->secret,
                                  .scope = a->scope,
                                  .report = on_session,
                                  .ud = ui};
    ui->runs[i].a = a;
    if (ctui_wm_mail_session_init(&a->s) != 0) {
      snprintf(a->err, sizeof a->err, "no pipe");
      continue;
    }
    a->started =
        pthread_create(&a->thread, NULL, session_thread, &ui->runs[i]) == 0;
    if (!a->started) {
      ctui_wm_mail_session_free(&a->s);
      snprintf(a->err, sizeof a->err, "no thread");
      continue;
    }
    CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_FOLDERS};
    ctui_wm_mail_rd_ask(ui, i, &q);
  }
  ctui_wm_mail_rd_side_build(ui);
  ctui_wm_mail_rd_title(ui);
  ctui_wm_mail_rd_status(ui, 0, "connecting…");
  ui->waiting_note = 1;
  if (ui->auto_acc >= 0) {
    open_inbox(ui,
               ui->auto_acc); /* the cached one, while its session connects */
  }

  ctui_app_run(&ui->app, screen, 0);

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
  tmp_remove(ui);
  ctui_app_free(&ui->app);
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
    ctui_wm_mail_ui_unload(&m);
  }
  return 0;
}
