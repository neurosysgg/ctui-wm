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

#define UNDO_KEPT 16
#define ACTS_MAX 64

CTUI_WIDGET g_pick_w;

/* --- the messages an action takes: the marked rows, else the open
 * message, else the cursor's --- */

typedef struct {
  const char *box;
  unsigned uid;
  unsigned flags;
  int known; /* its line is here (flags known) */
  int row;
} TGT;

static int cmp_tgt(const void *a, const void *b) {
  const TGT *x = a, *y = b;
  int c = strcmp(x->box, y->box);
  return c ? c : x->uid < y->uid ? -1 : x->uid > y->uid;
}

static TGT tgt_of(int row) {
  const CTUI_WM_MAIL_SUMMARY *m = ctui_wm_mail_rd_row(row);
  return (TGT){ctui_wm_mail_rd_row_box(row), ctui_wm_mail_rd_row_uid(row),
               m ? m->flags : 0, m != NULL, row};
}

int ctui_wm_mail_act_marked(void) {
  int n = 0, rows = ctui_wm_mail_rd_rows();
  for (int r = 0; g_list.marks && r < rows && r < g_list.count; r++) {
    n += g_list.marks[r] != 0;
  }
  return n;
}

/* malloc'd, sorted by mailbox then UID; NULL (n 0) when there's none */
static TGT *targets(int *n) {
  *n = 0;
  int rows = ctui_wm_mail_rd_rows();
  int marked = g_view ? 0 : ctui_wm_mail_act_marked();
  TGT *t = malloc((size_t)(marked ? marked : 1) * sizeof *t);
  if (!t) {
    return NULL;
  }
  if (marked) {
    for (int r = 0; r < rows && r < g_list.count; r++) {
      if (g_list.marks[r]) {
        t[(*n)++] = tgt_of(r);
      }
    }
  } else {
    int row = g_view ? g_view_row : g_list.selected;
    if (row >= 0 && row < rows) {
      t[(*n)++] = tgt_of(row);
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
  CTUI_WM_BUF b = {0};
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

void ctui_wm_mail_act_mark_all(void) {
  ctui_wm_mail_rd_list_fit();
  if (g_list.marks && g_list.count) {
    memset(g_list.marks, 1, (size_t)g_list.count);
    ctui_wm_mail_rd_status(0, "%d marked", g_list.count);
  }
}

void ctui_wm_mail_act_mark_clear(void) {
  if (g_list.marks && g_list.count) {
    memset(g_list.marks, 0, (size_t)g_list.count);
  }
}

void ctui_wm_mail_act_mark_extend(int dir) {
  ctui_wm_mail_rd_list_fit();
  int to = g_list.selected + dir;
  if (!g_list.marks || to < 0 || to >= g_list.count) {
    return;
  }
  g_list.marks[g_list.selected] = 1;
  g_list.marks[to] = 1;
  ctui_table_select(&g_list, to);
}

/* --- flags --- */

void ctui_wm_mail_act_flag(unsigned bit) {
  int n;
  TGT *t = targets(&n);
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
      CTUI_WM_MAIL_REQ q = {
          .kind = CTUI_WM_MAIL_REQ_STORE, .id = g_gen, .add = add, .set = set};
      snprintf(q.flags, sizeof q.flags, "%s",
               bit == CTUI_WM_MAIL_SEEN ? "\\Seen" : "\\Flagged");
      snprintf(q.mailbox, sizeof q.mailbox, "%s", t[i].box);
      ctui_wm_mail_rd_ask(g_cur, &q);
    }
    for (int k = i; k < j; k++) {
      if (t[k].known) {
        ctui_wm_mail_rd_set_flags(t[k].box, t[k].uid,
                                  add ? t[k].flags | bit : t[k].flags & ~bit);
      }
    }
    i = j;
  }
  const char *what = bit == CTUI_WM_MAIL_SEEN ? (add ? "read" : "unread")
                     : add                    ? "flagged"
                                              : "not flagged";
  if (n == 1) {
    ctui_wm_mail_rd_status(0, "marked %s", what);
  } else {
    ctui_wm_mail_rd_status(0, "%d messages marked %s", n, what);
  }
  free(t);
}

/* --- moves --- */

/* a move or a delete on its way: what to put back if it fails */
typedef struct {
  int id;
  int acc, undo; /* undo: it undoes the entry below */
  int expunge;
  char box[512], dest[512];
  unsigned *uids;
  int n;
  HIT *hits; /* the hits it took out (box names in hit_box) */
  char (*hit_box)[512];
  int nhits;
  long long unseen; /* how many of them were unread (known) */
  /* an undo's: the move it undoes (its src -> dst) */
  unsigned *u_src, *u_dst;
  int u_n;
  long long u_validity;
} ACT;

static ACT g_acts[ACTS_MAX];
static int g_nacts, g_act_id;

/* moves done, newest last, for z */
typedef struct {
  int acc;
  char box[512], dest[512]; /* from, to */
  long long validity;       /* dest's */
  unsigned *src, *dst;      /* the UIDs before and in dest */
  int n;
  HIT *hits; /* the hits it took (their box names in hit_box) */
  char (*hit_box)[512];
  int nhits;
  long long unseen; /* how many were unread */
} UNDO;

static UNDO g_undo[UNDO_KEPT];
static int g_nundo;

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

static void undo_push(UNDO *u) {
  if (g_nundo == UNDO_KEPT) {
    undo_free(&g_undo[0]);
    memmove(&g_undo[0], &g_undo[1], (UNDO_KEPT - 1) * sizeof *g_undo);
    g_nundo--;
  }
  g_undo[g_nundo++] = *u;
}

static const CTUI_WM_MAIL_FOLDER *special(int acc, int kind) {
  if (acc < 0) {
    return NULL;
  }
  for (int i = 0; i < g_acc[acc].nfolders; i++) {
    const CTUI_WM_MAIL_FOLDER *f = &g_acc[acc].folders[i];
    if (f->special == kind && !f->noselect) {
      return f;
    }
  }
  return NULL;
}

static const char *label_of(const char *box) {
  const CTUI_WM_MAIL_FOLDER *f = ctui_wm_mail_rd_folder(g_cur, box);
  return f ? f->label : box;
}

/* the hits of box's uids[0..n) copied out (with their mailbox names) */
static void take_hits(ACT *a, const char *box, const unsigned *uids, int n) {
  if (!g_search) {
    return;
  }
  for (int i = 0; i < n; i++) {
    int h = ctui_wm_mail_rd_search_find(box, uids[i]);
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
    a->hits[a->nhits] = g_hits[h];
    snprintf(a->hit_box[a->nhits], sizeof *a->hit_box, "%s", box);
    a->nhits++;
  }
}

/* hits back in the list, their UIDs mapped through from[i] -> to[i]
 * (NULL: as they were) */
static void put_hits(HIT *hits, char (*boxes)[512], int n, const unsigned *from,
                     const unsigned *to, int nmap) {
  if (!g_search || !n) {
    return;
  }
  HIT *h = malloc((size_t)n * sizeof *h);
  int k = 0;
  for (int i = 0; h && i < n; i++) {
    int box = ctui_wm_mail_rd_search_box(boxes[i]);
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
  ctui_wm_mail_rd_search_put(h, k);
  free(h);
}

/* the counts of a folder a move added n messages to (u of them unread) */
static void counts_add(const char *box, int n, long long u) {
  if (!strcmp(box, g_box)) {
    return; /* the open one's come with its resync */
  }
  CTUI_WM_MAIL_FOLDER *f =
      (CTUI_WM_MAIL_FOLDER *)ctui_wm_mail_rd_folder(g_cur, box);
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

static ACT *act_new(void) {
  if (g_nacts == ACTS_MAX) {
    ctui_wm_mail_rd_status(1, "too much on its way: wait a moment");
    return NULL;
  }
  ACT *a = &g_acts[g_nacts++];
  memset(a, 0, sizeof *a);
  a->id = ++g_act_id;
  a->acc = g_cur;
  return a;
}

/* after messages left: the open one's place taken by the next, if any */
static void view_follow(int was_viewing, unsigned uid) {
  if (!was_viewing || !g_view || g_view_uid != uid) {
    return;
  }
  if (ctui_wm_mail_rd_search_find(g_view_box, uid) >= 0 ||
      (!g_search && !strcmp(g_view_box, g_box) &&
       ctui_wm_mail_rd_row_uid(g_view_row) == uid)) {
    return; /* still there */
  }
  int rows = ctui_wm_mail_rd_rows();
  if (g_view_row >= 0 && g_view_row < rows && ctui_wm_mail_rd_row(g_view_row)) {
    ctui_wm_mail_rd_message_open(g_view_row);
  } else {
    ctui_wm_mail_rd_message_close();
  }
}

/* t[i..j) (one mailbox) moved to dest (expunge: removed for good
 * instead): asked, and out of the list now */
static void send_move(const TGT *t, int i, int j, const char *dest,
                      int expunge) {
  ACT *a = act_new();
  if (!a) {
    return;
  }
  char *set = uid_set(t, i, j, &a->uids);
  if (!set) {
    g_nacts--;
    return;
  }
  a->n = j - i;
  a->expunge = expunge;
  snprintf(a->box, sizeof a->box, "%s", t[i].box);
  snprintf(a->dest, sizeof a->dest, "%s", dest ? dest : "");
  for (int k = i; k < j; k++) {
    a->unseen += t[k].known && !(t[k].flags & CTUI_WM_MAIL_SEEN);
  }
  take_hits(a, a->box, a->uids, a->n);
  CTUI_WM_MAIL_REQ q = {.kind = expunge ? CTUI_WM_MAIL_REQ_EXPUNGE
                                        : CTUI_WM_MAIL_REQ_MOVE,
                        .id = a->id,
                        .set = set};
  snprintf(q.mailbox, sizeof q.mailbox, "%s", a->box);
  snprintf(q.dest, sizeof q.dest, "%s", a->dest);
  ctui_wm_mail_rd_ask(g_cur, &q);
  ctui_wm_mail_rd_drop(a->box, a->uids, a->n);
  if (!expunge) {
    counts_add(a->dest, a->n, a->unseen);
  }
}

/* t[0..n) moved to dest: each mailbox's own request (those already in
 * dest left alone) */
static void move_to(TGT *t, int n, const char *dest) {
  int moved = 0;
  int viewing = g_view;
  unsigned vuid = g_view_uid;
  for (int i = 0; i < n;) {
    int j = group_end(t, n, i);
    if (strcmp(t[i].box, dest) != 0) {
      send_move(t, i, j, dest, 0);
      moved += j - i;
    }
    i = j;
  }
  if (moved) {
    ctui_wm_mail_rd_status(0, "%d message%s to %s…", moved, plural(moved),
                           label_of(dest));
  } else {
    ctui_wm_mail_rd_status(0, "already in %s", label_of(dest));
  }
  view_follow(viewing, vuid);
}

/* --- the question (deleting for good) and the folder picker --- */

static struct {
  int asking; /* g_dlg is ours */
  TGT *t;     /* what it's about (box names copied into boxes) */
  char (*boxes)[512];
  int n;
} g_ask;

static struct {
  int open;
  TGT *t; /* what goes (box names in boxes) */
  char (*boxes)[512];
  int n;
  char buf[256];
  CTUI_ENTRY e;
  int *rows; /* the folders shown (indices into the account's) */
  int nrows, sel, top, page;
  char (*paths)[512]; /* per folder of the account: its path as shown */
  int npaths;
  int x, y, w, h; /* the last drawing's box */
} g_pk;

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

int ctui_wm_mail_act_busy(void) { return g_ask.asking || g_pk.open; }

static void ask_close(void) {
  free(g_ask.t);
  free(g_ask.boxes);
  memset(&g_ask, 0, sizeof g_ask);
}

static void pick_close(void) {
  free(g_pk.t);
  free(g_pk.boxes);
  free(g_pk.rows);
  free(g_pk.paths);
  g_pk.t = NULL;
  g_pk.boxes = NULL;
  g_pk.rows = NULL;
  g_pk.paths = NULL;
  g_pk.open = 0;
}

static void pick_filter(void) {
  const ACCT *a = &g_acc[g_cur];
  g_pk.nrows = 0;
  char want[256];
  size_t wl = 0;
  for (const char *c = g_pk.buf; *c && wl + 1 < sizeof want; c++) {
    want[wl++] = (char)tolower((unsigned char)*c);
  }
  want[wl] = '\0';
  for (int i = 0; i < a->nfolders && i < g_pk.npaths; i++) {
    if (a->folders[i].noselect) {
      continue;
    }
    char low[512];
    size_t k = 0;
    for (const char *c = g_pk.paths[i]; *c && k + 1 < sizeof low; c++) {
      low[k++] = (char)tolower((unsigned char)*c);
    }
    low[k] = '\0';
    if (!wl || strstr(low, want)) {
      g_pk.rows[g_pk.nrows++] = i;
    }
  }
  if (g_pk.sel >= g_pk.nrows) {
    g_pk.sel = g_pk.nrows ? g_pk.nrows - 1 : 0;
  }
}

static void pick_open(TGT *t, int n) {
  const ACCT *a = &g_acc[g_cur];
  pick_close();
  g_pk.rows = malloc((size_t)(a->nfolders ? a->nfolders : 1) * sizeof(int));
  g_pk.paths =
      malloc((size_t)(a->nfolders ? a->nfolders : 1) * sizeof *g_pk.paths);
  if (!g_pk.rows || !g_pk.paths || hold(&t, n, &g_pk.boxes) != 0) {
    free(t);
    pick_close();
    return;
  }
  g_pk.npaths = a->nfolders;
  for (int i = 0; i < a->nfolders; i++) {
    const CTUI_WM_MAIL_FOLDER *f = &a->folders[i];
    CTUI_WM_BUF b = {0};
    if (f->special == CTUI_WM_MAIL_F_INBOX) {
      ctui_wm_buf_add(&b, "Inbox", 5);
    } else {
      ctui_wm_mail_mutf7(f->name, &b);
    }
    /* the levels shown as a › b */
    size_t o = 0;
    for (size_t k = 0; b.s && k < b.len && o + 6 < sizeof *g_pk.paths; k++) {
      if (f->delim && b.s[k] == f->delim) {
        memcpy(g_pk.paths[i] + o, " \xe2\x80\xba ", 5);
        o += 5;
      } else {
        g_pk.paths[i][o++] = b.s[k];
      }
    }
    g_pk.paths[i][o] = '\0';
    free(b.s);
  }
  g_pk.t = t;
  g_pk.n = n;
  g_pk.buf[0] = '\0';
  g_pk.e = (CTUI_ENTRY){.buf = g_pk.buf,
                        .cap = sizeof g_pk.buf,
                        .style = &g_sh.style,
                        .placeholder = "type to narrow the list"};
  g_pk.sel = g_pk.top = 0;
  g_pk.open = 1;
  pick_filter();
}

static void pick_done(int row) {
  if (row < 0 || row >= g_pk.nrows) {
    return;
  }
  char dest[512];
  snprintf(dest, sizeof dest, "%s", g_acc[g_cur].folders[g_pk.rows[row]].name);
  TGT *t = g_pk.t;
  char (*boxes)[512] = g_pk.boxes;
  int n = g_pk.n;
  g_pk.t = NULL;
  g_pk.boxes = NULL;
  pick_close();
  move_to(t, n, dest);
  ctui_wm_mail_act_mark_clear();
  free(t);
  free(boxes);
}

void ctui_wm_mail_act_move(int kind) {
  if (g_cur < 0) {
    return;
  }
  int n;
  TGT *t = targets(&n);
  if (!t) {
    return;
  }
  if (kind == ACT_PICK) {
    pick_open(t, n);
    return;
  }
  const CTUI_WM_MAIL_FOLDER *dest = NULL;
  if (kind == ACT_ARCHIVE) {
    dest = special(g_cur, CTUI_WM_MAIL_F_ARCHIVE);
    if (!dest) {
      dest = special(g_cur, CTUI_WM_MAIL_F_ALL); /* Gmail: out of the Inbox */
    }
    if (!dest) {
      ctui_wm_mail_rd_status(1, "%s has no Archive folder (m moves anywhere)",
                             g_acc[g_cur].a->name);
      free(t);
      return;
    }
    move_to(t, n, dest->name);
  } else if (kind == ACT_JUNK) {
    const CTUI_WM_MAIL_FOLDER *junk = special(g_cur, CTUI_WM_MAIL_F_JUNK);
    const CTUI_WM_MAIL_FOLDER *inbox = special(g_cur, CTUI_WM_MAIL_F_INBOX);
    if (!junk) {
      ctui_wm_mail_rd_status(1, "%s has no Junk folder", g_acc[g_cur].a->name);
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
        move_to(b, k, inbox->name);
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
      move_to(t, k, junk->name);
    }
  } else {
    const CTUI_WM_MAIL_FOLDER *trash = special(g_cur, CTUI_WM_MAIL_F_TRASH);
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
        move_to(m, k, trash->name);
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
      ask_close();
      if (hold(&t, k, &g_ask.boxes) != 0) {
        free(t);
        return;
      }
      g_ask.t = t;
      g_ask.n = k;
      g_ask.asking = 1;
      static char text[300];
      snprintf(text, sizeof text,
               "%d message%s %s deleted for good: this can't be undone.", k,
               plural(k), trash ? "in Trash will be" : "will be");
      g_dlg = (CTUI_DIALOG){.open = 1,
                            .title = "Delete for good?",
                            .text = text,
                            .buttons = {"Delete", "Keep"},
                            .button_count = 2,
                            .focus = 1,
                            .progress = -1,
                            .width = 52,
                            .style = &g_sh.style};
      ctui_wm_mail_act_mark_clear();
      return;
    }
  }
  ctui_wm_mail_act_mark_clear();
  free(t);
}

static void ask_done(int yes) {
  if (yes && g_ask.n) {
    int viewing = g_view;
    unsigned vuid = g_view_uid;
    for (int i = 0; i < g_ask.n;) {
      int j = group_end(g_ask.t, g_ask.n, i);
      send_move(g_ask.t, i, j, NULL, 1);
      i = j;
    }
    ctui_wm_mail_rd_status(0, "deleting %d message%s…", g_ask.n,
                           plural(g_ask.n));
    view_follow(viewing, vuid);
  }
  ask_close();
}

/* --- undo --- */

void ctui_wm_mail_act_undo(void) {
  if (!g_nundo) {
    ctui_wm_mail_rd_status(0, "nothing to undo");
    return;
  }
  UNDO *u = &g_undo[g_nundo - 1];
  if (u->acc != g_cur) {
    ctui_wm_mail_rd_status(0,
                           "the last move was in %s: open one of its "
                           "folders to undo it",
                           g_acc[u->acc].a->name);
    return;
  }
  ACT *a = act_new();
  if (!a) {
    return;
  }
  CTUI_WM_BUF set = {0};
  unsigned *dst = malloc((size_t)u->n * sizeof *dst);
  if (!dst) {
    g_nacts--;
    return;
  }
  memcpy(dst, u->dst, (size_t)u->n * sizeof *dst);
  /* sets are ascending: dst sorted, src follows it */
  ctui_wm_imap_set_of(&set, dst, u->n);
  if (!set.s) {
    free(dst);
    g_nacts--;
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
  g_nundo--;
  CTUI_WM_MAIL_REQ q = {
      .kind = CTUI_WM_MAIL_REQ_MOVE, .id = a->id, .set = set.s};
  snprintf(q.mailbox, sizeof q.mailbox, "%s", a->box);
  snprintf(q.dest, sizeof q.dest, "%s", a->dest);
  ctui_wm_mail_rd_ask(g_cur, &q);
  ctui_wm_mail_rd_drop(a->box, a->uids, a->n);
  counts_add(a->box, 0, -a->unseen);
  counts_add(a->dest, a->n, a->unseen);
  ctui_wm_mail_rd_status(0, "putting %d message%s back in %s…", a->n,
                         plural(a->n), label_of(a->dest));
}

/* --- the answers --- */

void ctui_wm_mail_act_event(CTUI_WM_MAIL_EV *e) {
  int i = 0;
  while (i < g_nacts && g_acts[i].id != e->id) {
    i++;
  }
  if (i == g_nacts) {
    return;
  }
  ACT a = g_acts[i];
  memmove(&g_acts[i], &g_acts[i + 1], (size_t)(g_nacts - i - 1) * sizeof a);
  g_nacts--;
  int same = a.acc == g_cur;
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
      undo_push(&u);
      ctui_wm_mail_rd_status(1, "not put back: %s", e->err);
    } else {
      ctui_wm_mail_rd_status(1, "%s: %s",
                             a.expunge ? "not deleted" : "not moved", e->err);
      if (same) {
        put_hits(a.hits, a.hit_box, a.nhits, NULL, NULL, 0);
      }
    }
    if (same) {
      if (!a.expunge) {
        counts_add(a.dest, -a.n, -a.unseen);
      }
      counts_add(a.box, a.n, a.unseen); /* back where they were */
      ctui_wm_mail_rd_resync();
    }
    act_free(&a);
    return;
  }
  if (a.expunge) {
    ctui_wm_mail_rd_status(0, "%d message%s deleted for good", a.n,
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
        put_hits(a.hits, a.hit_box, a.nhits, a.u_src, now, a.u_n);
      }
      free(now);
    }
    ctui_wm_mail_rd_status(0, "%d message%s back in %s", a.n, plural(a.n),
                           same ? label_of(a.dest) : a.dest);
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
    undo_push(&u);
    ctui_wm_mail_rd_status(0, "%d message%s moved to %s \xc2\xb7 z undoes", a.n,
                           plural(a.n), same ? label_of(a.dest) : a.dest);
  } else {
    ctui_wm_mail_rd_status(0,
                           "%d message%s moved to %s (the server doesn't say "
                           "where: no undo)",
                           a.n, plural(a.n), same ? label_of(a.dest) : a.dest);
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
  if (!g_pk.open || self->w < 20 || self->h < 8) {
    return;
  }
  const CTUI_STYLE *st = &g_sh.style;
  int iw = self->w - 8 > 60 ? 60 : self->w - 8;
  int list = g_pk.nrows > 3 ? g_pk.nrows : 3;
  int h = 4 + list; /* frame, the line to type into, a gap, the list */
  if (h > self->h - 4) {
    h = self->h - 4;
  }
  int w = iw + 4, x = (self->w - w) / 2, y = (self->h - h) / 2;
  g_pk.x = x;
  g_pk.y = y;
  g_pk.w = w;
  g_pk.h = h;
  for (int r = 0; r < h; r++) {
    for (int c = 0; c < w; c++) {
      uint32_t ch = ' ';
      if (r == 0 || r == h - 1) {
        ch = c == 0       ? (r ? 0x2570 : 0x256d)
             : c == w - 1 ? (r ? 0x256f : 0x256e)
                          : 0x2500;
      } else if (c == 0 || c == w - 1) {
        ch = 0x2502;
      }
      ctui_widget_putc(self, comp, y + r, x + c, ch, st->dim_fg, st->bg);
    }
  }
  char t[128];
  snprintf(t, sizeof t, " Move %d message%s to ", g_pk.n, plural(g_pk.n));
  ctui_widget_puts_cut(self, comp, y, x + 2, t, w - 4, st->title_fg, st->bg);
  ctui_entry_draw(self, comp, y + 1, x + 2, iw, &g_pk.e, 1);
  g_pk.page = h - 4;
  if (g_pk.sel < g_pk.top) {
    g_pk.top = g_pk.sel;
  } else if (g_pk.sel >= g_pk.top + g_pk.page) {
    g_pk.top = g_pk.sel - g_pk.page + 1;
  }
  if (!g_pk.nrows) {
    ctui_widget_puts(self, comp, y + 3, x + 2, "no folder by that name",
                     st->dim_fg, st->bg);
  }
  for (int r = 0; r < g_pk.page && g_pk.top + r < g_pk.nrows; r++) {
    int i = g_pk.top + r;
    int sel = i == g_pk.sel;
    unsigned char fg = sel ? st->sel_fg : st->fg,
                  bg = sel ? st->sel_bg : st->bg;
    for (int c = 0; c < iw; c++) {
      ctui_widget_putc(self, comp, y + 3 + r, x + 2 + c, ' ', fg, bg);
    }
    ctui_widget_puts_cut(self, comp, y + 3 + r, x + 2, g_pk.paths[g_pk.rows[i]],
                         iw, fg, bg);
  }
}

static int pick_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int page = g_pk.page > 1 ? g_pk.page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_ESC:
    pick_close();
    ctui_wm_mail_rd_status(0, "not moved");
    return 1;
  case CTUI_KEY_ENTER:
    pick_done(g_pk.sel);
    return 1;
  case CTUI_KEY_UP:
    g_pk.sel = g_pk.sel > 0 ? g_pk.sel - 1 : 0;
    return 1;
  case CTUI_KEY_DOWN:
    g_pk.sel = g_pk.sel + 1 < g_pk.nrows ? g_pk.sel + 1 : g_pk.sel;
    return 1;
  case CTUI_KEY_PGUP:
    g_pk.sel = g_pk.sel > page ? g_pk.sel - page : 0;
    return 1;
  case CTUI_KEY_PGDN:
    g_pk.sel = g_pk.sel + page < g_pk.nrows ? g_pk.sel + page
               : g_pk.nrows                 ? g_pk.nrows - 1
                                            : 0;
    return 1;
  default:
    if (ctui_entry_key(&g_pk.e, kp)) {
      g_pk.sel = g_pk.top = 0;
      pick_filter();
    }
    return 1;
  }
}

int ctui_wm_mail_act_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (g_ask.asking) {
    int r = ctui_dialog_key(&g_dlg, kp);
    if (r == CTUI_DIALOG_CHOSEN || r == CTUI_DIALOG_CANCEL) {
      ask_done(r == CTUI_DIALOG_CHOSEN && g_dlg.focus == 0);
    }
    return 1;
  }
  return g_pk.open ? pick_key(kp) : 0;
}

int ctui_wm_mail_act_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  if (g_ask.asking) {
    int r = ctui_dialog_mouse(&g_dlg, m);
    if (r == CTUI_DIALOG_CHOSEN || r == CTUI_DIALOG_CANCEL) {
      ask_done(r == CTUI_DIALOG_CHOSEN && g_dlg.focus == 0);
    }
    return 1;
  }
  if (!g_pk.open) {
    return 0;
  }
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    int d = m->action == CTUI_MOUSE_SCROLL_UP ? -3 : 3;
    g_pk.sel += d;
    g_pk.sel = g_pk.sel >= g_pk.nrows ? g_pk.nrows - 1 : g_pk.sel;
    g_pk.sel = g_pk.sel < 0 ? 0 : g_pk.sel;
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 1;
  }
  int r = m->row - g_pick_w.y - g_pk.y - 3;
  int c = m->col - g_pick_w.x - g_pk.x;
  if (m->row - g_pick_w.y < g_pk.y || m->row - g_pick_w.y >= g_pk.y + g_pk.h ||
      c < 0 || c >= g_pk.w) {
    pick_close(); /* a click beside the box */
    ctui_wm_mail_rd_status(0, "not moved");
    return 1;
  }
  if (r == -2) {
    ctui_entry_click(&g_pk.e, c - 2);
  } else if (r >= 0 && r < g_pk.page && g_pk.top + r < g_pk.nrows) {
    pick_done(g_pk.top + r);
  }
  return 1;
}
