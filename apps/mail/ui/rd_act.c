/* ctui-mail's reader: what's done to messages (PLAN.md "b3") -- the
 * marks, flags (read, flagged), moves (to Trash, Archive, Junk, a folder
 * picked from a list), deleting for good inside Trash (asked first), and
 * undoing the last moves by where the server said they went (COPYUID).
 * Moved messages leave the list at once; a move that fails puts them back
 * (the folder asked again, the hits returned). */
#define _GNU_SOURCE

#include "ui/reader_internal.h"

#include "folders.h"
#include "imap.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UNDO_KEPT MAIL_UNDO_KEPT
#define ACTS_MAX MAIL_ACTS_MAX

/* --- the messages an action takes: the marked rows, else the open
 * message, else the cursor's --- */

typedef MAIL_TGT TGT;

static int cmp_tgt(const void *a, const void *b) {
  const TGT *x = a, *y = b;
  int c = strcmp(x->box, y->box);
  return c ? c : x->uid < y->uid ? -1 : x->uid > y->uid;
}

static TGT tgt_of(MAIL_UI *ui, int row) {
  const CTUI_WM_MAIL_SUMMARY *m = ctui_wm_mail_rd_row(ui, row);
  return (TGT){ctui_wm_mail_rd_row_box(ui, row),
               ctui_wm_mail_rd_row_uid(ui, row), m ? m->flags : 0, m != NULL,
               row};
}

int ctui_wm_mail_act_marked(MAIL_UI *ui) {
  int n = 0, rows = ctui_wm_mail_rd_rows(ui);
  for (int r = 0; ui->list.marks && r < rows && r < ui->list.count; r++) {
    n += ui->list.marks[r] != 0;
  }
  return n;
}

/* malloc'd, sorted by mailbox then UID; NULL (n 0) when there's none */
static TGT *targets(MAIL_UI *ui, int *n) {
  *n = 0;
  int rows = ctui_wm_mail_rd_rows(ui);
  int marked = ui->view ? 0 : ctui_wm_mail_act_marked(ui);
  TGT *t = malloc((size_t)(marked ? marked : 1) * sizeof *t);
  if (!t) {
    return NULL;
  }
  if (marked) {
    for (int r = 0; r < rows && r < ui->list.count; r++) {
      if (ui->list.marks[r]) {
        t[(*n)++] = tgt_of(ui, r);
      }
    }
  } else {
    int row = ui->view ? ui->view_row : ui->list.selected;
    if (row >= 0 && row < rows) {
      t[(*n)++] = tgt_of(ui, row);
    }
  }
  int k = 0;
  for (int i = 0; i < *n; i++) {
    if (t[i].uid) {
      t[k++] = t[i];
    }
  }
  *n = k;
  if (!k) {
    free(t);
    return NULL;
  }
  qsort(t, (size_t)k, sizeof *t, cmp_tgt);
  return t;
}

/* the run of targets from i on in one mailbox: its end */
static int group_end(const TGT *t, int n, int i) {
  int j = i + 1;
  while (j < n && !strcmp(t[j].box, t[i].box)) {
    j++;
  }
  return j;
}

/* t[i..j)'s UIDs as a set, malloc'd */
static char *uid_set(const TGT *t, int i, int j, unsigned **uids) {
  unsigned *u = malloc((size_t)(j - i) * sizeof *u);
  if (!u) {
    return NULL;
  }
  for (int k = i; k < j; k++) {
    u[k - i] = t[k].uid;
  }
  CTUI_BUF b = {0};
  ctui_wm_imap_set_of(&b, u, j - i);
  *uids = u;
  if (!b.s) {
    free(u);
    *uids = NULL;
  }
  return b.s;
}

static const char *plural(int n) { return n == 1 ? "" : "s"; }

/* --- marks --- */

void ctui_wm_mail_act_mark_all(MAIL_UI *ui) {
  ctui_wm_mail_rd_list_fit(ui);
  if (ui->list.marks && ui->list.count) {
    memset(ui->list.marks, 1, (size_t)ui->list.count);
    ctui_wm_mail_rd_status(ui, 0, "%d marked", ui->list.count);
  }
}

void ctui_wm_mail_act_mark_clear(MAIL_UI *ui) {
  if (ui->list.marks && ui->list.count) {
    memset(ui->list.marks, 0, (size_t)ui->list.count);
  }
}

void ctui_wm_mail_act_mark_extend(MAIL_UI *ui, int dir) {
  ctui_wm_mail_rd_list_fit(ui);
  int to = ui->list.selected + dir;
  if (!ui->list.marks || to < 0 || to >= ui->list.count) {
    return;
  }
  ui->list.marks[ui->list.selected] = 1;
  ui->list.marks[to] = 1;
  ctui_table_select(&ui->list, to);
}

/* --- flags --- */

void ctui_wm_mail_act_flag(MAIL_UI *ui, unsigned bit) {
  int n;
  TGT *t = targets(ui, &n);
  if (!t) {
    return;
  }
  /* on, unless every one known has it already */
  int add = 0, known = 0;
  for (int i = 0; i < n; i++) {
    known += t[i].known;
    add |= t[i].known && !(t[i].flags & bit);
  }
  add |= !known;
  for (int i = 0; i < n;) {
    int j = group_end(t, n, i);
    unsigned *u;
    char *set = uid_set(t, i, j, &u);
    if (set) {
      free(u);
      CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_STORE,
                            .id = ui->gen,
                            .add = add,
                            .set = set};
      snprintf(q.flags, sizeof q.flags, "%s",
               bit == CTUI_WM_MAIL_SEEN ? "\\Seen" : "\\Flagged");
      snprintf(q.mailbox, sizeof q.mailbox, "%s", t[i].box);
      ctui_wm_mail_rd_ask(ui, ui->cur, &q);
    }
    for (int k = i; k < j; k++) {
      if (t[k].known) {
        ctui_wm_mail_rd_set_flags(ui, t[k].box, t[k].uid,
                                  add ? t[k].flags | bit : t[k].flags & ~bit);
      }
    }
    i = j;
  }
  const char *what = bit == CTUI_WM_MAIL_SEEN ? (add ? "read" : "unread")
                     : add                    ? "flagged"
                                              : "not flagged";
  if (n == 1) {
    ctui_wm_mail_rd_status(ui, 0, "marked %s", what);
  } else {
    ctui_wm_mail_rd_status(ui, 0, "%d messages marked %s", n, what);
  }
  free(t);
}

/* --- moves --- */

/* a move or a delete on its way: what to put back if it fails */
typedef MAIL_ACT ACT;

/* moves done, newest last, for z */
typedef MAIL_UNDO UNDO;

static void act_free(ACT *a) {
  free(a->uids);
  free(a->hits);
  free(a->hit_box);
  free(a->u_src);
  free(a->u_dst);
  memset(a, 0, sizeof *a);
}

static void undo_free(UNDO *u) {
  free(u->src);
  free(u->dst);
  free(u->hits);
  free(u->hit_box);
  memset(u, 0, sizeof *u);
}

static void undo_push(MAIL_UI *ui, UNDO *u) {
  if (ui->nundo == UNDO_KEPT) {
    undo_free(&ui->undo[0]);
    memmove(&ui->undo[0], &ui->undo[1], (UNDO_KEPT - 1) * sizeof *ui->undo);
    ui->nundo--;
  }
  ui->undo[ui->nundo++] = *u;
}

static const CTUI_WM_MAIL_FOLDER *special(MAIL_UI *ui, int acc, int kind) {
  if (acc < 0) {
    return NULL;
  }
  for (int i = 0; i < ui->acc[acc].nfolders; i++) {
    const CTUI_WM_MAIL_FOLDER *f = &ui->acc[acc].folders[i];
    if (f->special == kind && !f->noselect) {
      return f;
    }
  }
  return NULL;
}

static const char *label_of(MAIL_UI *ui, const char *box) {
  const CTUI_WM_MAIL_FOLDER *f = ctui_wm_mail_rd_folder(ui, ui->cur, box);
  return f ? f->label : box;
}

/* the hits of box's uids[0..n) copied out (with their mailbox names) */
static void take_hits(MAIL_UI *ui, ACT *a, const char *box,
                      const unsigned *uids, int n) {
  if (!ui->search) {
    return;
  }
  for (int i = 0; i < n; i++) {
    int h = ctui_wm_mail_rd_search_find(ui, box, uids[i]);
    if (h < 0) {
      continue;
    }
    HIT *g = realloc(a->hits, (size_t)(a->nhits + 1) * sizeof *g);
    char (*b)[512] = realloc(a->hit_box, (size_t)(a->nhits + 1) * sizeof *b);
    if (g) {
      a->hits = g;
    }
    if (b) {
      a->hit_box = b;
    }
    if (!g || !b) {
      return;
    }
    a->hits[a->nhits] = ui->hits[h];
    snprintf(a->hit_box[a->nhits], sizeof *a->hit_box, "%s", box);
    a->nhits++;
  }
}

/* hits back in the list, their UIDs mapped through from[i] -> to[i]
 * (NULL: as they were) */
static void put_hits(MAIL_UI *ui, HIT *hits, char (*boxes)[512], int n,
                     const unsigned *from, const unsigned *to, int nmap) {
  if (!ui->search || !n) {
    return;
  }
  HIT *h = malloc((size_t)n * sizeof *h);
  int k = 0;
  for (int i = 0; h && i < n; i++) {
    int box = ctui_wm_mail_rd_search_box(ui, boxes[i]);
    if (box < 0) {
      continue;
    }
    h[k] = hits[i];
    h[k].box = box;
    if (from) {
      int found = 0;
      for (int j = 0; j < nmap; j++) {
        if (from[j] == hits[i].m.uid) {
          h[k].m.uid = to[j];
          found = 1;
          break;
        }
      }
      if (!found) {
        continue;
      }
    }
    k++;
  }
  ctui_wm_mail_rd_search_put(ui, h, k);
  free(h);
}

/* the counts of a folder a move added n messages to (u of them unread) */
static void counts_add(MAIL_UI *ui, const char *box, int n, long long u) {
  if (!strcmp(box, ui->box)) {
    return; /* the open one's come with its resync */
  }
  CTUI_WM_MAIL_FOLDER *f =
      (CTUI_WM_MAIL_FOLDER *)ctui_wm_mail_rd_folder(ui, ui->cur, box);
  if (!f) {
    return;
  }
  if (f->messages >= 0) {
    f->messages = f->messages + n < 0 ? 0 : f->messages + n;
  }
  if (f->unseen >= 0) {
    f->unseen = f->unseen + u < 0 ? 0 : f->unseen + u;
  }
}

static ACT *act_new(MAIL_UI *ui) {
  if (ui->nacts == ACTS_MAX) {
    ctui_wm_mail_rd_status(ui, 1, "too much on its way: wait a moment");
    return NULL;
  }
  ACT *a = &ui->acts[ui->nacts++];
  memset(a, 0, sizeof *a);
  a->id = ++ui->act_id;
  a->acc = ui->cur;
  return a;
}

/* after messages left: the open one's place taken by the next, if any */
static void view_follow(MAIL_UI *ui, int was_viewing, unsigned uid) {
  if (!was_viewing || !ui->view || ui->view_uid != uid) {
    return;
  }
  if (ctui_wm_mail_rd_search_find(ui, ui->view_box, uid) >= 0 ||
      (!ui->search && !strcmp(ui->view_box, ui->box) &&
       ctui_wm_mail_rd_row_uid(ui, ui->view_row) == uid)) {
    return; /* still there */
  }
  int rows = ctui_wm_mail_rd_rows(ui);
  if (ui->view_row >= 0 && ui->view_row < rows &&
      ctui_wm_mail_rd_row(ui, ui->view_row)) {
    ctui_wm_mail_rd_message_open(ui, ui->view_row);
  } else {
    ctui_wm_mail_rd_message_close(ui);
  }
}

/* t[i..j) (one mailbox) moved to dest (expunge: removed for good
 * instead): asked, and out of the list now */
static void send_move(MAIL_UI *ui, const TGT *t, int i, int j, const char *dest,
                      int expunge) {
  ACT *a = act_new(ui);
  if (!a) {
    return;
  }
  char *set = uid_set(t, i, j, &a->uids);
  if (!set) {
    ui->nacts--;
    return;
  }
  a->n = j - i;
  a->expunge = expunge;
  snprintf(a->box, sizeof a->box, "%s", t[i].box);
  snprintf(a->dest, sizeof a->dest, "%s", dest ? dest : "");
  for (int k = i; k < j; k++) {
    a->unseen += t[k].known && !(t[k].flags & CTUI_WM_MAIL_SEEN);
  }
  take_hits(ui, a, a->box, a->uids, a->n);
  CTUI_WM_MAIL_REQ q = {.kind = expunge ? CTUI_WM_MAIL_REQ_EXPUNGE
                                        : CTUI_WM_MAIL_REQ_MOVE,
                        .id = a->id,
                        .set = set};
  snprintf(q.mailbox, sizeof q.mailbox, "%s", a->box);
  snprintf(q.dest, sizeof q.dest, "%s", a->dest);
  ctui_wm_mail_rd_ask(ui, ui->cur, &q);
  ctui_wm_mail_rd_drop(ui, a->box, a->uids, a->n);
  if (!expunge) {
    counts_add(ui, a->dest, a->n, a->unseen);
  }
}

/* t[0..n) moved to dest: each mailbox's own request (those already in
 * dest left alone) */
static void move_to(MAIL_UI *ui, TGT *t, int n, const char *dest) {
  int moved = 0;
  int viewing = ui->view;
  unsigned vuid = ui->view_uid;
  for (int i = 0; i < n;) {
    int j = group_end(t, n, i);
    if (strcmp(t[i].box, dest) != 0) {
      send_move(ui, t, i, j, dest, 0);
      moved += j - i;
    }
    i = j;
  }
  if (moved) {
    ctui_wm_mail_rd_status(ui, 0, "%d message%s to %s…", moved, plural(moved),
                           label_of(ui, dest));
  } else {
    ctui_wm_mail_rd_status(ui, 0, "already in %s", label_of(ui, dest));
  }
  view_follow(ui, viewing, vuid);
}

/* --- the question (deleting for good) and the folder picker --- */

/* t's boxes copied into boxes (they point into the list's, which change) */
static int hold(TGT **t, int n, char (**boxes)[512]) {
  *boxes = malloc((size_t)(n ? n : 1) * sizeof **boxes);
  if (!*boxes) {
    return -1;
  }
  for (int i = 0; i < n; i++) {
    snprintf((*boxes)[i], sizeof **boxes, "%s", (*t)[i].box);
    (*t)[i].box = (*boxes)[i];
  }
  return 0;
}

int ctui_wm_mail_act_busy(MAIL_UI *ui) { return ui->ask.asking || ui->pk.open; }

static void ask_close(MAIL_UI *ui) {
  free(ui->ask.t);
  free(ui->ask.boxes);
  memset(&ui->ask, 0, sizeof ui->ask);
}

static void pick_close(MAIL_UI *ui) {
  free(ui->pk.t);
  free(ui->pk.boxes);
  free(ui->pk.rows);
  free(ui->pk.paths);
  ui->pk.t = NULL;
  ui->pk.boxes = NULL;
  ui->pk.rows = NULL;
  ui->pk.paths = NULL;
  ui->pk.open = 0;
}

static void pick_filter(MAIL_UI *ui) {
  const ACCT *a = &ui->acc[ui->cur];
  ui->pk.nrows = 0;
  char want[256];
  size_t wl = 0;
  for (const char *c = ui->pk.buf; *c && wl + 1 < sizeof want; c++) {
    want[wl++] = (char)tolower((unsigned char)*c);
  }
  want[wl] = '\0';
  for (int i = 0; i < a->nfolders && i < ui->pk.npaths; i++) {
    if (a->folders[i].noselect) {
      continue;
    }
    char low[512];
    size_t k = 0;
    for (const char *c = ui->pk.paths[i]; *c && k + 1 < sizeof low; c++) {
      low[k++] = (char)tolower((unsigned char)*c);
    }
    low[k] = '\0';
    if (!wl || strstr(low, want)) {
      ui->pk.rows[ui->pk.nrows++] = i;
    }
  }
  if (ui->pk.sel >= ui->pk.nrows) {
    ui->pk.sel = ui->pk.nrows ? ui->pk.nrows - 1 : 0;
  }
}

static void pick_open(MAIL_UI *ui, TGT *t, int n) {
  const ACCT *a = &ui->acc[ui->cur];
  pick_close(ui);
  ui->pk.rows = malloc((size_t)(a->nfolders ? a->nfolders : 1) * sizeof(int));
  ui->pk.paths =
      malloc((size_t)(a->nfolders ? a->nfolders : 1) * sizeof *ui->pk.paths);
  if (!ui->pk.rows || !ui->pk.paths || hold(&t, n, &ui->pk.boxes) != 0) {
    free(t);
    pick_close(ui);
    return;
  }
  ui->pk.npaths = a->nfolders;
  for (int i = 0; i < a->nfolders; i++) {
    const CTUI_WM_MAIL_FOLDER *f = &a->folders[i];
    CTUI_BUF b = {0};
    if (f->special == CTUI_WM_MAIL_F_INBOX) {
      ctui_buf_add(&b, "Inbox", 5);
    } else {
      ctui_wm_mail_mutf7(f->name, &b);
    }
    /* the levels shown as a › b */
    size_t o = 0;
    for (size_t k = 0; b.s && k < b.len && o + 6 < sizeof *ui->pk.paths; k++) {
      if (f->delim && b.s[k] == f->delim) {
        memcpy(ui->pk.paths[i] + o, " \xe2\x80\xba ", 5);
        o += 5;
      } else {
        ui->pk.paths[i][o++] = b.s[k];
      }
    }
    ui->pk.paths[i][o] = '\0';
    free(b.s);
  }
  ui->pk.t = t;
  ui->pk.n = n;
  ui->pk.buf[0] = '\0';
  ui->pk.e = (CTUI_ENTRY){.buf = ui->pk.buf,
                          .cap = sizeof ui->pk.buf,
                          .style = &ui->sh->style,
                          .placeholder = "type to narrow the list"};
  ui->pk.sel = ui->pk.top = 0;
  ui->pk.open = 1;
  pick_filter(ui);
}

static void pick_done(MAIL_UI *ui, int row) {
  if (row < 0 || row >= ui->pk.nrows) {
    return;
  }
  char dest[512];
  snprintf(dest, sizeof dest, "%s",
           ui->acc[ui->cur].folders[ui->pk.rows[row]].name);
  TGT *t = ui->pk.t;
  char (*boxes)[512] = ui->pk.boxes;
  int n = ui->pk.n;
  ui->pk.t = NULL;
  ui->pk.boxes = NULL;
  pick_close(ui);
  move_to(ui, t, n, dest);
  ctui_wm_mail_act_mark_clear(ui);
  free(t);
  free(boxes);
}

void ctui_wm_mail_act_move(MAIL_UI *ui, int kind) {
  if (ui->cur < 0) {
    return;
  }
  int n;
  TGT *t = targets(ui, &n);
  if (!t) {
    return;
  }
  if (kind == ACT_PICK) {
    pick_open(ui, t, n);
    return;
  }
  const CTUI_WM_MAIL_FOLDER *dest = NULL;
  if (kind == ACT_ARCHIVE) {
    dest = special(ui, ui->cur, CTUI_WM_MAIL_F_ARCHIVE);
    if (!dest) {
      dest = special(ui, ui->cur,
                     CTUI_WM_MAIL_F_ALL); /* Gmail: out of the Inbox */
    }
    if (!dest) {
      ctui_wm_mail_rd_status(ui, 1,
                             "%s has no Archive folder (m moves anywhere)",
                             ui->acc[ui->cur].a->name);
      free(t);
      return;
    }
    move_to(ui, t, n, dest->name);
  } else if (kind == ACT_JUNK) {
    const CTUI_WM_MAIL_FOLDER *junk = special(ui, ui->cur, CTUI_WM_MAIL_F_JUNK);
    const CTUI_WM_MAIL_FOLDER *inbox =
        special(ui, ui->cur, CTUI_WM_MAIL_F_INBOX);
    if (!junk) {
      ctui_wm_mail_rd_status(ui, 1, "%s has no Junk folder",
                             ui->acc[ui->cur].a->name);
      free(t);
      return;
    }
    /* in Junk already: back to the Inbox ("not junk") */
    int k = 0, back = 0;
    for (int i = 0; i < n; i++) {
      if (!strcmp(t[i].box, junk->name)) {
        back++;
      }
    }
    if (back && inbox) {
      TGT *b = malloc((size_t)back * sizeof *b);
      if (b) {
        for (int i = 0; i < n; i++) {
          if (!strcmp(t[i].box, junk->name)) {
            b[k++] = t[i];
          }
        }
        move_to(ui, b, k, inbox->name);
        free(b);
      }
    }
    if (back < n) {
      k = 0;
      for (int i = 0; i < n; i++) {
        if (strcmp(t[i].box, junk->name) != 0) {
          t[k++] = t[i];
        }
      }
      move_to(ui, t, k, junk->name);
    }
  } else {
    const CTUI_WM_MAIL_FOLDER *trash =
        special(ui, ui->cur, CTUI_WM_MAIL_F_TRASH);
    int k = 0, gone = 0;
    for (int i = 0; i < n; i++) {
      gone += !trash || !strcmp(t[i].box, trash->name);
    }
    if (trash && gone < n) {
      TGT *m = malloc((size_t)n * sizeof *m);
      for (int i = 0; m && i < n; i++) {
        if (strcmp(t[i].box, trash->name) != 0) {
          m[k++] = t[i];
        }
      }
      if (m) {
        move_to(ui, m, k, trash->name);
      }
      free(m);
    }
    if (gone) {
      /* the ones in Trash (or all, without one) go for good: asked */
      k = 0;
      for (int i = 0; i < n; i++) {
        if (!trash || !strcmp(t[i].box, trash->name)) {
          t[k++] = t[i];
        }
      }
      ask_close(ui);
      if (hold(&t, k, &ui->ask.boxes) != 0) {
        free(t);
        return;
      }
      ui->ask.t = t;
      ui->ask.n = k;
      ui->ask.asking = 1;
      char *text = ui->ask.text;
      snprintf(text, sizeof ui->ask.text,
               "%d message%s %s deleted for good: this can't be undone.", k,
               plural(k), trash ? "in Trash will be" : "will be");
      ui->dlg = (CTUI_DIALOG){.open = 1,
                              .title = "Delete for good?",
                              .text = text,
                              .buttons = {"Delete", "Keep"},
                              .button_count = 2,
                              .focus = 1,
                              .progress = -1,
                              .width = 52,
                              .style = &ui->sh->style};
      ctui_wm_mail_act_mark_clear(ui);
      return;
    }
  }
  ctui_wm_mail_act_mark_clear(ui);
  free(t);
}

static void ask_done(MAIL_UI *ui, int yes) {
  if (yes && ui->ask.n) {
    int viewing = ui->view;
    unsigned vuid = ui->view_uid;
    for (int i = 0; i < ui->ask.n;) {
      int j = group_end(ui->ask.t, ui->ask.n, i);
      send_move(ui, ui->ask.t, i, j, NULL, 1);
      i = j;
    }
    ctui_wm_mail_rd_status(ui, 0, "deleting %d message%s…", ui->ask.n,
                           plural(ui->ask.n));
    view_follow(ui, viewing, vuid);
  }
  ask_close(ui);
}

/* --- undo --- */

void ctui_wm_mail_act_undo(MAIL_UI *ui) {
  if (!ui->nundo) {
    ctui_wm_mail_rd_status(ui, 0, "nothing to undo");
    return;
  }
  UNDO *u = &ui->undo[ui->nundo - 1];
  if (u->acc != ui->cur) {
    ctui_wm_mail_rd_status(ui, 0,
                           "the last move was in %s: open one of its "
                           "folders to undo it",
                           ui->acc[u->acc].a->name);
    return;
  }
  ACT *a = act_new(ui);
  if (!a) {
    return;
  }
  CTUI_BUF set = {0};
  unsigned *dst = malloc((size_t)u->n * sizeof *dst);
  if (!dst) {
    ui->nacts--;
    return;
  }
  memcpy(dst, u->dst, (size_t)u->n * sizeof *dst);
  /* sets are ascending: dst sorted, src follows it */
  ctui_wm_imap_set_of(&set, dst, u->n);
  if (!set.s) {
    free(dst);
    ui->nacts--;
    return;
  }
  a->undo = 1;
  snprintf(a->box, sizeof a->box, "%s", u->dest);
  snprintf(a->dest, sizeof a->dest, "%s", u->box);
  a->uids = dst;
  a->n = u->n;
  /* the entry moves into the action: back on the stack if it fails */
  a->u_src = u->src;
  a->u_dst = u->dst;
  a->u_n = u->n;
  a->u_validity = u->validity;
  a->hits = u->hits;
  a->hit_box = u->hit_box;
  a->nhits = u->nhits;
  a->unseen = u->unseen;
  memset(u, 0, sizeof *u);
  ui->nundo--;
  CTUI_WM_MAIL_REQ q = {
      .kind = CTUI_WM_MAIL_REQ_MOVE, .id = a->id, .set = set.s};
  snprintf(q.mailbox, sizeof q.mailbox, "%s", a->box);
  snprintf(q.dest, sizeof q.dest, "%s", a->dest);
  ctui_wm_mail_rd_ask(ui, ui->cur, &q);
  ctui_wm_mail_rd_drop(ui, a->box, a->uids, a->n);
  counts_add(ui, a->box, 0, -a->unseen);
  counts_add(ui, a->dest, a->n, a->unseen);
  ctui_wm_mail_rd_status(ui, 0, "putting %d message%s back in %s…", a->n,
                         plural(a->n), label_of(ui, a->dest));
}

/* --- the answers --- */

void ctui_wm_mail_act_event(MAIL_UI *ui, CTUI_WM_MAIL_EV *e) {
  int i = 0;
  while (i < ui->nacts && ui->acts[i].id != e->id) {
    i++;
  }
  if (i == ui->nacts) {
    return;
  }
  ACT a = ui->acts[i];
  memmove(&ui->acts[i], &ui->acts[i + 1],
          (size_t)(ui->nacts - i - 1) * sizeof a);
  ui->nacts--;
  int same = a.acc == ui->cur;
  if (e->kind == CTUI_WM_MAIL_EV_ERROR) {
    if (a.undo) {
      /* the entry back on the stack */
      UNDO u = {.acc = a.acc,
                .validity = a.u_validity,
                .src = a.u_src,
                .dst = a.u_dst,
                .n = a.u_n,
                .hits = a.hits,
                .hit_box = a.hit_box,
                .nhits = a.nhits,
                .unseen = a.unseen};
      snprintf(u.box, sizeof u.box, "%s", a.dest);
      snprintf(u.dest, sizeof u.dest, "%s", a.box);
      a.u_src = a.u_dst = NULL;
      a.hits = NULL;
      a.hit_box = NULL;
      undo_push(ui, &u);
      ctui_wm_mail_rd_status(ui, 1, "not put back: %s", e->err);
    } else {
      ctui_wm_mail_rd_status(ui, 1, "%s: %s",
                             a.expunge ? "not deleted" : "not moved", e->err);
      if (same) {
        put_hits(ui, a.hits, a.hit_box, a.nhits, NULL, NULL, 0);
      }
    }
    if (same) {
      if (!a.expunge) {
        counts_add(ui, a.dest, -a.n, -a.unseen);
      }
      counts_add(ui, a.box, a.n, a.unseen); /* back where they were */
      ctui_wm_mail_rd_resync(ui);
    }
    act_free(&a);
    return;
  }
  if (a.expunge) {
    ctui_wm_mail_rd_status(ui, 0, "%d message%s deleted for good", a.n,
                           plural(a.n));
    act_free(&a);
    return;
  }
  if (a.undo) {
    /* the hits back, their UIDs followed: first move src -> dst, now dst
     * -> the new ones */
    if (same && e->nuids) {
      unsigned *now = malloc((size_t)a.u_n * sizeof *now);
      for (int j = 0; now && j < a.u_n; j++) {
        now[j] = 0;
        for (int m = 0; m < e->nuids; m++) {
          if (e->uids[m] == a.u_dst[j]) {
            now[j] = e->dst[m];
            break;
          }
        }
      }
      if (now) {
        put_hits(ui, a.hits, a.hit_box, a.nhits, a.u_src, now, a.u_n);
      }
      free(now);
    }
    ctui_wm_mail_rd_status(ui, 0, "%d message%s back in %s", a.n, plural(a.n),
                           same ? label_of(ui, a.dest) : a.dest);
    act_free(&a);
    return;
  }
  if (e->nuids > 0) {
    UNDO u = {.acc = a.acc,
              .validity = e->uidvalidity,
              .src = e->uids,
              .dst = e->dst,
              .n = e->nuids,
              .hits = a.hits,
              .hit_box = a.hit_box,
              .nhits = a.nhits,
              .unseen = a.unseen};
    snprintf(u.box, sizeof u.box, "%s", a.box);
    snprintf(u.dest, sizeof u.dest, "%s", a.dest);
    e->uids = e->dst = NULL;
    a.hits = NULL;
    a.hit_box = NULL;
    undo_push(ui, &u);
    ctui_wm_mail_rd_status(ui, 0, "%d message%s moved to %s \xc2\xb7 z undoes",
                           a.n, plural(a.n),
                           same ? label_of(ui, a.dest) : a.dest);
  } else {
    ctui_wm_mail_rd_status(ui, 0,
                           "%d message%s moved to %s (the server doesn't say "
                           "where: no undo)",
                           a.n, plural(a.n),
                           same ? label_of(ui, a.dest) : a.dest);
  }
  act_free(&a);
}

/* --- the picker, drawn and driven --- */

void ctui_wm_mail_act_pick_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

void ctui_wm_mail_act_pick_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  MAIL_UI *ui = self->widget_data;
  if (!ui->pk.open || self->w < 20 || self->h < 8) {
    return;
  }
  const CTUI_STYLE *st = &ui->sh->style;
  int iw = self->w - 8 > 60 ? 60 : self->w - 8;
  int list = ui->pk.nrows > 3 ? ui->pk.nrows : 3;
  int h = 4 + list; /* frame, the line to type into, a gap, the list */
  if (h > self->h - 4) {
    h = self->h - 4;
  }
  int w = iw + 4, x = (self->w - w) / 2, y = (self->h - h) / 2;
  ui->pk.x = x;
  ui->pk.y = y;
  ui->pk.w = w;
  ui->pk.h = h;
  char t[128];
  snprintf(t, sizeof t, "Move %d message%s to", ui->pk.n, plural(ui->pk.n));
  ctui_wm_appshell_box(ui->sh, self, comp, y, x, w, h, t, NULL);
  ctui_entry_draw(self, comp, y + 1, x + 2, iw, &ui->pk.e, 1);
  ui->pk.page = h - 4;
  if (ui->pk.sel < ui->pk.top) {
    ui->pk.top = ui->pk.sel;
  } else if (ui->pk.sel >= ui->pk.top + ui->pk.page) {
    ui->pk.top = ui->pk.sel - ui->pk.page + 1;
  }
  if (!ui->pk.nrows) {
    ctui_widget_puts(self, comp, y + 3, x + 2, "no folder by that name",
                     st->dim_fg, st->bg);
    return;
  }
  /* in the look the folders in a list box, a column in from the frame */
  int boxed = ctui_wm_appshell_listbox(self, y + 3, x + 1, iw + 2, ui->pk.page);
  for (int r = 0; r < ui->pk.page && ui->pk.top + r < ui->pk.nrows; r++) {
    int i = ui->pk.top + r;
    ctui_wm_appshell_list_row(ui->sh, self, comp, y + 3 + r, x + 1 + boxed,
                              iw + 2 - 2 * boxed, ui->pk.paths[ui->pk.rows[i]],
                              i == ui->pk.sel);
  }
}

static int pick_key(MAIL_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int page = ui->pk.page > 1 ? ui->pk.page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_ESC:
    pick_close(ui);
    ctui_wm_mail_rd_status(ui, 0, "not moved");
    return 1;
  case CTUI_KEY_ENTER:
    pick_done(ui, ui->pk.sel);
    return 1;
  case CTUI_KEY_UP:
    ui->pk.sel = ui->pk.sel > 0 ? ui->pk.sel - 1 : 0;
    return 1;
  case CTUI_KEY_DOWN:
    ui->pk.sel = ui->pk.sel + 1 < ui->pk.nrows ? ui->pk.sel + 1 : ui->pk.sel;
    return 1;
  case CTUI_KEY_PGUP:
    ui->pk.sel = ui->pk.sel > page ? ui->pk.sel - page : 0;
    return 1;
  case CTUI_KEY_PGDN:
    ui->pk.sel = ui->pk.sel + page < ui->pk.nrows ? ui->pk.sel + page
                 : ui->pk.nrows                   ? ui->pk.nrows - 1
                                                  : 0;
    return 1;
  default:
    if (ctui_entry_key(&ui->pk.e, kp)) {
      ui->pk.sel = ui->pk.top = 0;
      pick_filter(ui);
    }
    return 1;
  }
}

int ctui_wm_mail_act_key(MAIL_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (ui->ask.asking) {
    int r = ctui_dialog_key(&ui->dlg, kp);
    if (r == CTUI_DIALOG_CHOSEN || r == CTUI_DIALOG_CANCEL) {
      ask_done(ui, r == CTUI_DIALOG_CHOSEN && ui->dlg.focus == 0);
    }
    return 1;
  }
  return ui->pk.open ? pick_key(ui, kp) : 0;
}

int ctui_wm_mail_act_mouse(MAIL_UI *ui, const CTUI_MOUSE_EVENT_DATA *m) {
  if (ui->ask.asking) {
    int r = ctui_dialog_mouse(&ui->dlg, m);
    if (r == CTUI_DIALOG_CHOSEN || r == CTUI_DIALOG_CANCEL) {
      ask_done(ui, r == CTUI_DIALOG_CHOSEN && ui->dlg.focus == 0);
    }
    return 1;
  }
  if (!ui->pk.open) {
    return 0;
  }
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    int d = m->action == CTUI_MOUSE_SCROLL_UP ? -3 : 3;
    ui->pk.sel += d;
    ui->pk.sel = ui->pk.sel >= ui->pk.nrows ? ui->pk.nrows - 1 : ui->pk.sel;
    ui->pk.sel = ui->pk.sel < 0 ? 0 : ui->pk.sel;
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 1;
  }
  int r = m->row - ui->pick_w.y - ui->pk.y - 3;
  int c = m->col - ui->pick_w.x - ui->pk.x;
  if (m->row - ui->pick_w.y < ui->pk.y ||
      m->row - ui->pick_w.y >= ui->pk.y + ui->pk.h || c < 0 || c >= ui->pk.w) {
    pick_close(ui); /* a click beside the box */
    ctui_wm_mail_rd_status(ui, 0, "not moved");
    return 1;
  }
  if (r == -2) {
    ctui_entry_click(&ui->pk.e, c - 2);
  } else if (r >= 0 && r < ui->pk.page && ui->pk.top + r < ui->pk.nrows) {
    pick_done(ui, ui->pk.top + r);
  }
  return 1;
}
