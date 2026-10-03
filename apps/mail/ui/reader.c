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

static CTUI_APP g_app; /* static: ctui has a global g_app of its own */

ACCT *g_acc;
int g_nacc;
SROW *g_side;
int g_nside, g_side_sel, g_side_top, g_side_page;
int g_focus = FOCUS_LIST;

int g_cur = -1;
char g_box[512], g_box_label[256];
long long g_count, g_unseen = -1;
int g_opening, g_syncing, g_gen;
unsigned *g_uids;
CTUI_TABLE g_list;
LCHUNK **g_chunks;
unsigned char *g_asked;
int g_nchunks;
char g_list_err[512];

int g_view, g_view_row;
unsigned g_view_uid;
char g_view_box[512];
CTUI_WM_MAIL_HEAD g_head;
int g_head_have, g_html = 1, g_body_loading;
char g_view_err[512];
int *g_atts;
int g_natts, g_att_sel = -1;
CTUI_WIDGET g_mv_area, g_list_area;
int g_att_row0, g_att_rows;

char g_status[512];
int g_status_error;
CTUI_WIDGET g_header_w, g_side_w, g_main_w, g_status_w;

static int g_vgen; /* the open message's requests */
/* the parts its sections were asked for, in order: those shown, then
 * the inline pictures (cid:) */
static int g_secpart[CTUI_WM_MAIL_SECS], g_nsecpart;
char **g_text;              /* per part of g_head: its text, NULL none */
static int g_keep_row = -1; /* a re-open keeps the cursor here */
static int g_auto = -1;     /* whose INBOX opens first */
static char g_tmp[4200];    /* opened attachments' dir, "" none yet */

/* an attachment being fetched to save or open */
static struct {
  int active, open, id;
  char enc[32];
  char path[4200];
} g_att_op;
static int g_agen;
static int g_waiting_note; /* the status line says "connecting…"/"checking…":
                            * gone once an answer comes */

void ctui_wm_mail_rd_status(int error, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status, sizeof g_status, fmt, ap);
  va_end(ap);
  g_status_error = error;
}

void ctui_wm_mail_rd_title(void) {
  char t[400];
  if (g_cur >= 0) {
    snprintf(t, sizeof t, "Mail \xc2\xb7 %s", g_box_label);
  } else {
    snprintf(t, sizeof t, "Mail");
  }
  ctui_wm_appshell_title(t);
}

void ctui_wm_mail_rd_ask(int acc, CTUI_WM_MAIL_REQ *r) {
  if (acc < 0 || acc >= g_nacc || !g_acc[acc].started) {
    free(r->uids);
    free(r->set);
    free(r->data);
    ctui_wm_mail_rd_status(1, "can't ask the server (no session)");
  } else if (ctui_wm_mail_session_ask(&g_acc[acc].s, r) != 0) {
    ctui_wm_mail_rd_status(1, "can't ask the server (no session)");
  }
}

const CTUI_WM_MAIL_FOLDER *ctui_wm_mail_rd_folder(int acc, const char *name) {
  if (acc < 0 || acc >= g_nacc) {
    return NULL;
  }
  for (int i = 0; i < g_acc[acc].nfolders; i++) {
    if (!strcmp(g_acc[acc].folders[i].name, name)) {
      return &g_acc[acc].folders[i];
    }
  }
  return NULL;
}

static CTUI_WM_MAIL_FOLDER *folder_mut(int acc, const char *name) {
  return (CTUI_WM_MAIL_FOLDER *)ctui_wm_mail_rd_folder(acc, name);
}

/* --- the sidebar --- */

void ctui_wm_mail_rd_side_build(void) {
  SROW keep = {-1, -1};
  char keep_name[512] = "";
  if (g_side_sel >= 0 && g_side_sel < g_nside) {
    keep = g_side[g_side_sel];
    if (keep.folder >= 0) {
      snprintf(keep_name, sizeof keep_name, "%s",
               g_acc[keep.acc].folders[keep.folder].name);
    }
  }
  int n = 0;
  for (int a = 0; a < g_nacc; a++) {
    n += 1 + (g_acc[a].closed ? 0 : g_acc[a].nfolders);
  }
  SROW *rows = malloc(sizeof *rows * (size_t)(n ? n : 1));
  if (!rows) {
    return;
  }
  free(g_side);
  g_side = rows;
  g_nside = 0;
  int sel = 0;
  for (int a = 0; a < g_nacc; a++) {
    if (keep.acc == a && keep.folder < 0) {
      sel = g_nside;
    }
    g_side[g_nside++] = (SROW){a, -1};
    for (int f = 0; !g_acc[a].closed && f < g_acc[a].nfolders; f++) {
      if (keep.acc == a && !strcmp(g_acc[a].folders[f].name, keep_name)) {
        sel = g_nside;
      }
      g_side[g_nside++] = (SROW){a, f};
    }
  }
  if (keep.acc >= 0 && keep.folder >= 0 && g_acc[keep.acc].closed) {
    for (int i = 0; i < g_nside; i++) {
      if (g_side[i].acc == keep.acc) {
        sel = i;
        break;
      }
    }
  }
  ctui_wm_mail_rd_side_select(sel);
}

void ctui_wm_mail_rd_side_select(int row) {
  g_side_sel = row < 0 ? 0 : row >= g_nside ? g_nside - 1 : row;
  /* not laid out yet: no scrolling (the drawing clamps it) */
  int page = g_side_page > 0 ? g_side_page : g_nside;
  if (g_side_sel < g_side_top) {
    g_side_top = g_side_sel;
  } else if (g_side_sel >= g_side_top + page) {
    g_side_top = g_side_sel - page + 1;
  }
}

void ctui_wm_mail_rd_side_activate(void) {
  if (g_side_sel < 0 || g_side_sel >= g_nside) {
    return;
  }
  SROW r = g_side[g_side_sel];
  ACCT *a = &g_acc[r.acc];
  if (r.folder < 0) {
    if (!a->secret) {
      ctui_wm_mail_rd_status(1, "%s: %s", a->a->name, a->err);
      return;
    }
    if (!a->listed && !a->nfolders) {
      CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_FOLDERS};
      ctui_wm_mail_rd_ask(r.acc, &q);
      ctui_wm_mail_rd_status(0, "%s: asking for its folders…", a->a->name);
      return;
    }
    a->closed = !a->closed;
    ctui_wm_mail_rd_side_build();
    return;
  }
  const CTUI_WM_MAIL_FOLDER *f = &a->folders[r.folder];
  if (f->noselect) {
    ctui_wm_mail_rd_status(0, "%s holds only folders", f->label);
    return;
  }
  ctui_wm_mail_rd_open_box(r.acc, f->name);
  g_focus = FOCUS_LIST;
}

/* --- the open folder --- */

/* what's known of it besides its lines (hcache.h's) */
static long long g_validity = -1, g_modseq = -1, g_uidnext = -1;
static int g_dirty; /* its lines or flags changed since the cache had them */

static void chunks_free(void) {
  for (int i = 0; i < g_nchunks; i++) {
    free(g_chunks[i]);
  }
  free(g_chunks);
  free(g_asked);
  g_chunks = NULL;
  g_asked = NULL;
  g_nchunks = 0;
}

static void chunks_make(void) {
  chunks_free();
  int n = (int)((g_count + CHUNK - 1) / CHUNK);
  g_chunks = calloc(n ? (size_t)n : 1, sizeof *g_chunks);
  g_asked = calloc(n ? (size_t)n : 1, 1);
  if (!g_chunks || !g_asked) {
    free(g_chunks);
    free(g_asked);
    g_chunks = NULL;
    g_asked = NULL;
    return;
  }
  g_nchunks = n;
}

/* the list emptied (a folder with nothing known yet) */
static void list_clear(void) {
  free(g_uids);
  g_uids = NULL;
  g_count = 0;
  g_validity = g_modseq = g_uidnext = -1;
  chunks_make();
}

/* the open folder's row (newest first): its line, NULL if not come */
static CTUI_WM_MAIL_SUMMARY *box_row(long long row) {
  if (row < 0 || row >= g_count || !g_chunks) {
    return NULL;
  }
  LCHUNK *c = g_chunks[row / CHUNK];
  return c && c->have[row % CHUNK] ? &c->m[row % CHUNK] : NULL;
}

int ctui_wm_mail_rd_rows(void) { return g_search ? g_nhits : (int)g_count; }

const CTUI_WM_MAIL_SUMMARY *ctui_wm_mail_rd_row(int row) {
  if (g_search) {
    return row >= 0 && row < g_nhits ? &g_hits[row].m : NULL;
  }
  return box_row(row);
}

const char *ctui_wm_mail_rd_row_box(int row) {
  if (g_search) {
    return row >= 0 && row < g_nhits ? g_hit_boxes[g_hits[row].box] : "";
  }
  return g_box;
}

unsigned ctui_wm_mail_rd_row_uid(int row) {
  if (g_search) {
    return row >= 0 && row < g_nhits ? g_hits[row].m.uid : 0;
  }
  return row >= 0 && row < g_count ? g_uids[g_count - 1 - row] : 0;
}

void ctui_wm_mail_rd_list_fit(void) {
  int n = ctui_wm_mail_rd_rows();
  if (n != g_list.count || !g_list.marks) {
    unsigned char *m = realloc(g_list.marks, n ? (size_t)n : 1);
    if (m) {
      if (n > g_list.count) {
        memset(m + g_list.count, 0, (size_t)(n - g_list.count));
      }
      if (!g_list.marks) {
        memset(m, 0, n ? (size_t)n : 1);
      }
      g_list.marks = m;
    }
    g_list.count = n;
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
static int uid_row(unsigned uid) {
  long long i = uid_index(g_uids, g_count, uid);
  return i < 0 ? -1 : (int)(g_count - 1 - i);
}

/* m kept as its UID's line (not in the list: dropped) */
static void line_put(const CTUI_WM_MAIL_SUMMARY *m) {
  int row = uid_row(m->uid);
  if (row < 0 || !g_chunks) {
    return;
  }
  LCHUNK **c = &g_chunks[row / CHUNK];
  if (!*c && !(*c = calloc(1, sizeof **c))) {
    return;
  }
  (*c)->m[row % CHUNK] = *m;
  (*c)->have[row % CHUNK] = 1;
}

/* the open folder as the header cache had it: 1, or 0 if it had nothing */
static int box_load(int acc, const char *name) {
  list_clear();
  CTUI_WM_MAIL_BOX b;
  if (!g_acc[acc].cache[0] ||
      !ctui_wm_mail_hcache_box_load(g_acc[acc].cache, name, &b)) {
    return 0;
  }
  g_uids = b.uids;
  g_count = b.n;
  b.uids = NULL;
  g_validity = b.validity;
  g_modseq = b.modseq;
  g_uidnext = b.uidnext;
  chunks_make();
  for (int i = 0; i < b.nsums; i++) {
    line_put(&b.sums[i]);
  }
  ctui_wm_mail_box_free(&b);
  return 1;
}

/* the UIDs whose lines are known, as a set (runs of neighbouring rows as
 * lo:hi: the UIDs between them are theirs), malloc'd; NULL if none */
static char *known_set(void) {
  CTUI_WM_BUF b = {0};
  for (long long i = 0; i < g_count;) {
    if (!box_row(g_count - 1 - i)) {
      i++;
      continue;
    }
    long long j = i;
    while (j + 1 < g_count && box_row(g_count - 2 - j)) {
      j++;
    }
    ctui_wm_imap_set_add(&b, g_uids[i], g_uids[j]);
    i = j + 1;
  }
  return b.s;
}

void ctui_wm_mail_rd_save(void) {
  if (g_cur < 0 || !g_dirty || !g_acc[g_cur].cache[0] || g_validity <= 0) {
    return;
  }
  CTUI_WM_MAIL_BOX b = {g_validity,   g_modseq, g_uidnext, g_uids,
                        (int)g_count, NULL,     0};
  b.sums = malloc((g_count ? (size_t)g_count : 1) * sizeof *b.sums);
  if (!b.sums) {
    return;
  }
  for (long long i = 0; i < g_count; i++) { /* UIDs ascending */
    const CTUI_WM_MAIL_SUMMARY *m = box_row(g_count - 1 - i);
    if (m) {
      b.sums[b.nsums++] = *m;
    }
  }
  if (ctui_wm_mail_hcache_box_save(g_acc[g_cur].cache, g_box, &b) == 0) {
    g_dirty = 0;
  }
  free(b.sums);
}

/* OPEN asked with what's known, so only what changed comes */
static void ask_open(void) {
  CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_OPEN,
                        .id = g_gen,
                        .validity = g_validity,
                        .modseq = g_modseq,
                        .uidnext = g_uidnext};
  snprintf(q.mailbox, sizeof q.mailbox, "%s", g_box);
  if (g_count && g_validity > 0) {
    q.uids = malloc((size_t)g_count * sizeof *q.uids);
    if (q.uids) {
      memcpy(q.uids, g_uids, (size_t)g_count * sizeof *q.uids);
      q.nuids = (int)g_count;
      q.set = known_set();
    } else {
      q.validity = -1;
    }
  } else {
    q.validity = -1;
  }
  g_syncing = 1;
  ctui_wm_mail_rd_ask(g_cur, &q);
}

void ctui_wm_mail_rd_resync(void) {
  if (g_cur >= 0) {
    ask_open();
  }
}

void ctui_wm_mail_rd_open_box(int acc, const char *name_in) {
  char name[sizeof g_box]; /* name_in may be g_box itself (opened again) */
  snprintf(name, sizeof name, "%s", name_in);
  const CTUI_WM_MAIL_FOLDER *f = ctui_wm_mail_rd_folder(acc, name);
  if (acc == g_cur && !strcmp(name, g_box)) {
    if (g_search) {
      ctui_wm_mail_rd_search_end();
    }
    ask_open(); /* the open one again: what changed */
    return;
  }
  ctui_wm_mail_rd_save();
  g_keep_row = -1;
  ctui_wm_mail_rd_message_close();
  ctui_wm_mail_rd_search_end();
  if (g_cur >= 0 && g_cur != acc) {
    ctui_wm_mail_session_forget(&g_acc[g_cur].s);
  }
  g_cur = acc;
  snprintf(g_box, sizeof g_box, "%s", name);
  snprintf(g_box_label, sizeof g_box_label, "%s", f ? f->label : name);
  g_gen++;
  g_unseen = f && f->unseen >= 0 ? f->unseen : -1;
  g_list_err[0] = '\0';
  g_dirty = 0;
  g_opening = !box_load(acc, name);
  free(g_list.marks);
  g_list.marks = NULL;
  g_list.count = 0;
  ctui_wm_mail_rd_list_fit();
  ctui_table_select(&g_list, 0);
  ask_open();
  ctui_wm_mail_rd_title();
  ctui_wm_mail_rd_want_rows();
}

void ctui_wm_mail_rd_reload(void) {
  for (int a = 0; a < g_nacc; a++) {
    if (g_acc[a].secret) {
      CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_FOLDERS};
      ctui_wm_mail_rd_ask(a, &q);
    }
  }
  if (g_cur >= 0) {
    ask_open();
  }
  if (g_search && !g_qedit) {
    ctui_wm_mail_rd_search_run(g_nhit_boxes > 1);
  }
  ctui_wm_mail_rd_status(0, "checking…");
  g_waiting_note = 1;
}

/* the lines missing in the chunks on screen (and a bit around) asked for */
void ctui_wm_mail_rd_want_rows(void) {
  if (g_cur < 0 || !g_nchunks || !g_uids || g_search) {
    return;
  }
  int page = g_list.page > 0 ? g_list.page : 40;
  int from = g_list.scroll - CHUNK / 4, to = g_list.scroll + page + CHUNK / 4;
  from = from < 0 ? 0 : from;
  to = to >= g_count ? (int)g_count - 1 : to;
  for (int c = from / CHUNK; c <= to / CHUNK && c < g_nchunks; c++) {
    if (g_asked[c]) {
      continue;
    }
    g_asked[c] = 1;
    /* the chunk's rows without a line, as UID runs (rows go down as UIDs
     * go up) */
    CTUI_WM_BUF set = {0};
    int end = (c + 1) * CHUNK > g_count ? (int)g_count : (c + 1) * CHUNK;
    for (int r = end - 1; r >= c * CHUNK;) {
      if (box_row(r)) {
        r--;
        continue;
      }
      int top = r;
      while (top - 1 >= c * CHUNK && !box_row(top - 1)) {
        top--;
      }
      ctui_wm_imap_set_add(&set, g_uids[g_count - 1 - r],
                           g_uids[g_count - 1 - top]);
      r = top - 1;
    }
    if (!set.s) {
      continue;
    }
    CTUI_WM_MAIL_REQ q = {
        .kind = CTUI_WM_MAIL_REQ_SUMMARIES, .id = g_gen, .set = set.s};
    snprintf(q.mailbox, sizeof q.mailbox, "%s", g_box);
    ctui_wm_mail_rd_ask(g_cur, &q);
  }
}

static void set_unseen(long long n) {
  g_unseen = n < 0 ? 0 : n;
  CTUI_WM_MAIL_FOLDER *f = folder_mut(g_cur, g_box);
  if (f) {
    f->unseen = g_unseen;
    f->messages = g_count;
  }
}

static int unread(unsigned flags) { return !(flags & CTUI_WM_MAIL_SEEN); }

void ctui_wm_mail_rd_set_flags(const char *box, unsigned uid, unsigned flags) {
  int known = 0, delta = 0;
  int open = g_cur >= 0 && !strcmp(box, g_box);
  if (open) {
    long long i = uid_index(g_uids, g_count, uid);
    CTUI_WM_MAIL_SUMMARY *m = i < 0 ? NULL : box_row(g_count - 1 - i);
    if (m) {
      known = 1;
      delta = unread(flags) - unread(m->flags);
      g_dirty |= m->flags != flags;
      m->flags = flags;
    }
  }
  int h = ctui_wm_mail_rd_search_find(box, uid);
  if (h >= 0) {
    if (!known) {
      delta = unread(flags) - unread(g_hits[h].m.flags);
    }
    g_hits[h].m.flags = flags;
  }
  if (!delta) {
    return;
  }
  if (open) {
    if (g_unseen >= 0) {
      set_unseen(g_unseen + delta);
    }
  } else {
    CTUI_WM_MAIL_FOLDER *f = folder_mut(g_cur, box);
    if (f && f->unseen >= 0) {
      f->unseen = f->unseen + delta < 0 ? 0 : f->unseen + delta;
    }
  }
}

/* --- the cursor, the marks and the open message kept on their messages
 * while the rows change --- */

typedef struct {
  const char *box; /* g_box or a g_hit_boxes entry: they stay put */
  unsigned uid;
} KEY;

typedef struct {
  KEY sel;
  int sel_row;
  KEY *marks;
  int nmarks;
} KEEP;

static void keep_take(KEEP *k) {
  memset(k, 0, sizeof *k);
  int n = ctui_wm_mail_rd_rows();
  k->sel_row = g_list.selected;
  if (g_list.selected >= 0 && g_list.selected < n) {
    k->sel = (KEY){ctui_wm_mail_rd_row_box(g_list.selected),
                   ctui_wm_mail_rd_row_uid(g_list.selected)};
  }
  int m = 0;
  for (int r = 0; g_list.marks && r < n && r < g_list.count; r++) {
    m += g_list.marks[r] != 0;
  }
  if (!m || !(k->marks = malloc((size_t)m * sizeof *k->marks))) {
    return;
  }
  for (int r = 0; r < n && r < g_list.count; r++) {
    if (g_list.marks[r]) {
      k->marks[k->nmarks++] =
          (KEY){ctui_wm_mail_rd_row_box(r), ctui_wm_mail_rd_row_uid(r)};
    }
  }
}

/* key's row now, -1 if it's gone */
static int row_of(KEY key) {
  if (!key.uid || !key.box) {
    return -1;
  }
  if (g_search) {
    return ctui_wm_mail_rd_search_find(key.box, key.uid);
  }
  return strcmp(key.box, g_box) != 0 ? -1 : uid_row(key.uid);
}

static void keep_put(KEEP *k) {
  free(g_list.marks);
  g_list.marks = NULL;
  g_list.count = 0;
  ctui_wm_mail_rd_list_fit();
  for (int i = 0; i < k->nmarks && g_list.marks; i++) {
    int r = row_of(k->marks[i]);
    if (r >= 0) {
      g_list.marks[r] = 1;
    }
  }
  free(k->marks);
  k->marks = NULL;
  int row = row_of(k->sel);
  if (row < 0) {
    row = g_keep_row >= 0 ? g_keep_row : k->sel_row;
  }
  int n = ctui_wm_mail_rd_rows();
  ctui_table_select(&g_list, row >= n ? n - 1 : row < 0 ? 0 : row);
  g_keep_row = -1;
  if (g_view) {
    int vr = row_of((KEY){g_view_box, g_view_uid});
    g_view_row = vr >= 0 ? vr : g_view_row >= n ? n - 1 : g_view_row;
  }
}

static KEEP g_keeping;

void ctui_wm_mail_rd_keep_begin(void) { keep_take(&g_keeping); }

void ctui_wm_mail_rd_keep_end(void) { keep_put(&g_keeping); }

/* the open folder's UIDs now uids[0..n) (taken): the lines known kept by
 * UID, unless fresh (what was known no longer holds) */
static void box_reuid(unsigned *uids, long long n, int fresh) {
  unsigned *old = g_uids;
  long long oldn = g_count;
  LCHUNK **oldc = g_chunks;
  int oldnc = g_nchunks;
  free(g_asked);
  g_asked = NULL;
  g_chunks = NULL;
  g_nchunks = 0;
  g_uids = uids;
  g_count = n;
  chunks_make();
  if (!fresh) {
    for (long long i = 0; i < oldn; i++) {
      long long row = oldn - 1 - i;
      LCHUNK *c = oldc[row / CHUNK];
      if (c && c->have[row % CHUNK]) {
        line_put(&c->m[row % CHUNK]);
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
static void opened(CTUI_WM_MAIL_EV *e) {
  KEEP k;
  keep_take(&k);
  box_reuid(e->uids, e->nuids, e->fresh);
  e->uids = NULL;
  for (int i = 0; i < e->n; i++) {
    int row = uid_row(e->sums[i].uid);
    CTUI_WM_MAIL_SUMMARY *m = row < 0 ? NULL : box_row(row);
    if (m) {
      m->flags = e->sums[i].flags;
    }
    int h = ctui_wm_mail_rd_search_find(g_box, e->sums[i].uid);
    if (h >= 0) {
      g_hits[h].m.flags = e->sums[i].flags;
    }
  }
  g_validity = e->uidvalidity;
  g_modseq = e->modseq;
  g_uidnext = e->uidnext;
  g_dirty = 1;
  g_opening = g_syncing = 0;
  set_unseen(e->unseen);
  keep_put(&k);
  ctui_wm_mail_rd_want_rows();
}

static int cmp_u(const void *a, const void *b) {
  unsigned x = *(const unsigned *)a, y = *(const unsigned *)b;
  return x < y ? -1 : x > y;
}

void ctui_wm_mail_rd_drop(const char *box, const unsigned *uids, int n) {
  if (g_cur < 0 || n <= 0) {
    return;
  }
  unsigned *gone = malloc((size_t)n * sizeof *gone);
  if (!gone) {
    ctui_wm_mail_rd_resync();
    return;
  }
  memcpy(gone, uids, (size_t)n * sizeof *gone);
  qsort(gone, (size_t)n, sizeof *gone, cmp_u);
  KEEP k;
  keep_take(&k);
  long long left = 0, unseen_gone = 0, known = 0;
  if (!strcmp(box, g_box) && g_uids) {
    unsigned *u = malloc((g_count ? (size_t)g_count : 1) * sizeof *u);
    if (!u) {
      free(gone);
      free(k.marks);
      ctui_wm_mail_rd_resync();
      return;
    }
    for (long long i = 0; i < g_count; i++) {
      if (uid_index(gone, n, g_uids[i]) >= 0) {
        const CTUI_WM_MAIL_SUMMARY *m = box_row(g_count - 1 - i);
        unseen_gone += m && unread(m->flags);
        continue;
      }
      u[left++] = g_uids[i];
    }
    box_reuid(u, left, 0);
    g_dirty = 1;
    if (g_unseen >= 0) {
      set_unseen(g_unseen - unseen_gone);
    }
    known = 1;
  }
  if (g_search) {
    int w = 0;
    for (int i = 0; i < g_nhits; i++) {
      if (!strcmp(g_hit_boxes[g_hits[i].box], box) &&
          uid_index(gone, n, g_hits[i].m.uid) >= 0) {
        unseen_gone += !known && unread(g_hits[i].m.flags);
        continue;
      }
      g_hits[w++] = g_hits[i];
    }
    g_nhits = w;
  }
  if (!known) {
    CTUI_WM_MAIL_FOLDER *f = folder_mut(g_cur, box);
    if (f) {
      f->messages = f->messages > n ? f->messages - n : 0;
      if (f->unseen >= 0) {
        f->unseen = f->unseen > unseen_gone ? f->unseen - unseen_gone : 0;
      }
    }
  }
  free(gone);
  keep_put(&k);
  ctui_wm_mail_rd_want_rows();
}

/* --- the open message --- */

static void texts_free(void) {
  for (int i = 0; g_text && i < g_head.parts.n; i++) {
    free(g_text[i]);
  }
  free(g_text);
  g_text = NULL;
}

void ctui_wm_mail_rd_message_close(void) {
  g_view = 0;
  g_vgen++;
  texts_free();
  ctui_wm_mail_head_free(&g_head);
  g_head_have = 0;
  g_body_loading = 0;
  g_view_err[0] = '\0';
  free(g_atts);
  g_atts = NULL;
  g_natts = 0;
  g_att_sel = -1;
  ctui_wm_mail_web_clear();
}

void ctui_wm_mail_rd_message_open(int row) {
  const CTUI_WM_MAIL_SUMMARY *m = ctui_wm_mail_rd_row(row);
  if (!m) {
    return;
  }
  unsigned uid = m->uid, flags = m->flags;
  char box[sizeof g_view_box];
  snprintf(box, sizeof box, "%s", ctui_wm_mail_rd_row_box(row));
  ctui_wm_mail_rd_message_close();
  g_view = 1;
  g_view_row = row;
  g_view_uid = uid;
  snprintf(g_view_box, sizeof g_view_box, "%s", box);
  ctui_table_select(&g_list, row);
  CTUI_WM_MAIL_REQ q = {
      .kind = CTUI_WM_MAIL_REQ_HEAD, .id = g_vgen, .uid = uid};
  snprintf(q.mailbox, sizeof q.mailbox, "%s", box);
  ctui_wm_mail_rd_ask(g_cur, &q);
  if (unread(flags)) {
    CTUI_WM_MAIL_REQ s = {
        .kind = CTUI_WM_MAIL_REQ_STORE, .id = g_gen, .uid = uid, .add = 1};
    snprintf(s.flags, sizeof s.flags, "\\Seen");
    snprintf(s.mailbox, sizeof s.mailbox, "%s", box);
    ctui_wm_mail_rd_ask(g_cur, &s);
    ctui_wm_mail_rd_set_flags(box, uid, flags | CTUI_WM_MAIL_SEEN);
  }
}

static void html_escape(const char *s, CTUI_WM_BUF *out) {
  for (; *s; s++) {
    switch (*s) {
    case '<':
      ctui_wm_buf_add(out, "&lt;", 4);
      break;
    case '>':
      ctui_wm_buf_add(out, "&gt;", 4);
      break;
    case '&':
      ctui_wm_buf_add(out, "&amp;", 5);
      break;
    case '\n':
      ctui_wm_buf_add(out, "<br>", 4);
      break;
    default:
      ctui_wm_buf_add(out, s, 1);
    }
  }
}

/* the parts shown in the mode wanted, as one document */
static void body_show(void) {
  if (!g_text) {
    return;
  }
  int bit = g_html ? CTUI_WM_MAIL_SHOW_HTML : CTUI_WM_MAIL_SHOW_PLAIN;
  int html = 0, any = 0;
  for (int i = 0; i < g_head.parts.n; i++) {
    const CTUI_WM_MAIL_PART *p = &g_head.parts.p[i];
    if ((p->show & bit) && g_text[i]) {
      any = 1;
      html |= !strcmp(p->subtype, "html");
    }
  }
  CTUI_WM_BUF b = {0};
  for (int i = 0; i < g_head.parts.n; i++) {
    const CTUI_WM_MAIL_PART *p = &g_head.parts.p[i];
    if (!(p->show & bit) || !g_text[i]) {
      continue;
    }
    if (!html) {
      if (b.len) {
        ctui_wm_buf_add(&b, "\n\n", 2);
      }
      ctui_wm_buf_add(&b, g_text[i], strlen(g_text[i]));
    } else if (!strcmp(p->subtype, "html")) {
      ctui_wm_buf_add(&b, g_text[i], strlen(g_text[i]));
    } else {
      ctui_wm_buf_add(&b, "<p>", 3);
      html_escape(g_text[i], &b);
      ctui_wm_buf_add(&b, "</p>", 4);
    }
  }
  const char *s = b.s ? b.s : "";
  ctui_wm_mail_web_show(s, any ? b.len : 0, any && html);
  free(b.s);
}

void ctui_wm_mail_rd_switch_body(void) {
  if (!g_view || !g_text) {
    return;
  }
  int has_plain = 0, has_html = 0;
  for (int i = 0; i < g_head.parts.n; i++) {
    has_plain |= (g_head.parts.p[i].show & CTUI_WM_MAIL_SHOW_PLAIN) &&
                 !strcmp(g_head.parts.p[i].subtype, "plain");
    has_html |= (g_head.parts.p[i].show & CTUI_WM_MAIL_SHOW_HTML) &&
                !strcmp(g_head.parts.p[i].subtype, "html");
  }
  if (!has_plain || !has_html) {
    ctui_wm_mail_rd_status(0, "this mail comes only as %s",
                           has_html ? "HTML" : "plain text");
    return;
  }
  g_html = !g_html;
  body_show();
  ctui_wm_mail_rd_status(0, "showing its %s", g_html ? "HTML" : "plain text");
}

/* the head came: the parts to show asked for, the attachments listed */
static void head_came(CTUI_WM_MAIL_EV *e) {
  g_head = e->head;
  memset(&e->head, 0, sizeof e->head);
  g_head_have = 1;
  g_text = calloc((size_t)g_head.parts.n, sizeof *g_text);
  g_atts = calloc((size_t)g_head.parts.n, sizeof *g_atts);
  if (!g_text || !g_atts) {
    snprintf(g_view_err, sizeof g_view_err, "out of memory");
    return;
  }
  CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_SECTIONS,
                        .id = g_vgen,
                        .uid = g_head.uid,
                        .max = BODY_MAX};
  snprintf(q.mailbox, sizeof q.mailbox, "%s", g_view_box);
  g_nsecpart = 0;
  for (int i = 0; i < g_head.parts.n; i++) {
    const CTUI_WM_MAIL_PART *p = &g_head.parts.p[i];
    if (p->listed) {
      g_atts[g_natts++] = i;
    }
    if (p->show && q.nsecs < CTUI_WM_MAIL_SECS) {
      g_secpart[g_nsecpart++] = i;
      snprintf(q.secs[q.nsecs++], sizeof q.secs[0], "%s", p->section);
    }
  }
  /* the pictures the HTML may name by cid: in the room left (an inline
   * one, or one also listed as an attachment) */
  for (int i = 0; i < g_head.parts.n && q.nsecs < CTUI_WM_MAIL_SECS; i++) {
    const CTUI_WM_MAIL_PART *p = &g_head.parts.p[i];
    if (!p->show && p->cid[0] && !strcmp(p->type, "image") &&
        p->size <= PIC_MAX) {
      g_secpart[g_nsecpart++] = i;
      snprintf(q.secs[q.nsecs++], sizeof q.secs[0], "%s", p->section);
    }
  }
  g_att_sel = g_natts ? 0 : -1;
  if (q.nsecs) {
    g_body_loading = 1;
    ctui_wm_mail_rd_ask(g_cur, &q);
  } else {
    body_show();
  }
}

static void sections_came(CTUI_WM_MAIL_EV *e) {
  g_body_loading = 0;
  for (int k = 0; k < e->n && k < g_nsecpart; k++) {
    int i = g_secpart[k];
    const CTUI_WM_MAIL_PART *p = &g_head.parts.p[i];
    const CTUI_WM_BUF *raw = &e->secs[k];
    if (!p->show) {
      /* an inline picture: its bytes */
      CTUI_WM_BUF pic = {0};
      if (raw->s) {
        ctui_wm_mail_decode(p->encoding, raw->s, raw->len, &pic);
      }
      ctui_wm_mail_web_resource(i, pic.s, pic.len);
      continue;
    }
    CTUI_WM_BUF out = {0};
    char cs[64];
    snprintf(cs, sizeof cs, "%s", p->charset);
    if (!cs[0] && !strcmp(p->subtype, "html") && raw->s) {
      /* no charset said: the page's own <meta>, else UTF-8 */
      CTUI_WM_BUF dec = {0};
      ctui_wm_mail_decode(p->encoding, raw->s, raw->len, &dec);
      if (dec.s) {
        ctui_wm_charset_sniff(dec.s, dec.len < 4096 ? dec.len : 4096, cs,
                              sizeof cs);
      }
      free(dec.s);
    }
    ctui_wm_mail_text(p->encoding, cs, p->flowed, p->delsp,
                      raw->s ? raw->s : "", raw->len, &out);
    g_text[i] = out.s;
  }
  body_show();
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

static int tmp_dir(void) {
  if (g_tmp[0]) {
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
  snprintf(g_tmp, sizeof g_tmp, "%s/%d", base, (int)getpid());
  if (mkdir(g_tmp, 0700) != 0 && errno != EEXIST) {
    g_tmp[0] = '\0';
    return -1;
  }
  return 0;
}

static void tmp_remove(void) {
  if (!g_tmp[0]) {
    return;
  }
  DIR *d = opendir(g_tmp);
  struct dirent *de;
  while (d && (de = readdir(d)) != NULL) {
    if (strcmp(de->d_name, ".") != 0 && strcmp(de->d_name, "..") != 0) {
      char p[8400];
      snprintf(p, sizeof p, "%s/%s", g_tmp, de->d_name);
      unlink(p);
    }
  }
  if (d) {
    closedir(d);
  }
  rmdir(g_tmp);
}

void ctui_wm_mail_rd_attachment(int open) {
  if (!g_view || g_att_sel < 0 || g_att_sel >= g_natts) {
    ctui_wm_mail_rd_status(0, "no attachment here");
    return;
  }
  if (g_att_op.active) {
    ctui_wm_mail_rd_status(0, "one attachment at a time: wait for it");
    return;
  }
  const CTUI_WM_MAIL_PART *p = &g_head.parts.p[g_atts[g_att_sel]];
  char name[300];
  file_name(p, name, sizeof name);
  if (open) {
    if (tmp_dir() != 0) {
      ctui_wm_mail_rd_status(1, "can't make a temporary dir");
      return;
    }
    snprintf(g_att_op.path, sizeof g_att_op.path, "%s/%s", g_tmp, name);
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
    int r = ctui_wm_appshell_choose(&g_sh, "save", dir[0] ? dir : NULL, name,
                                    "Save the attachment", NULL, g_att_op.path,
                                    sizeof g_att_op.path);
    if (r <= 0) {
      ctui_wm_mail_rd_status(
          r < 0, "%s", r < 0 ? "ctui-files couldn't be run" : "not saved");
      return;
    }
  }
  g_att_op.active = 1;
  g_att_op.open = open;
  g_att_op.id = -(++g_agen);
  snprintf(g_att_op.enc, sizeof g_att_op.enc, "%s", p->encoding);
  CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_SECTIONS,
                        .id = g_att_op.id,
                        .uid = g_head.uid,
                        .nsecs = 1};
  snprintf(q.secs[0], sizeof q.secs[0], "%s", p->section);
  snprintf(q.mailbox, sizeof q.mailbox, "%s", g_view_box);
  ctui_wm_mail_rd_ask(g_cur, &q);
  ctui_wm_mail_rd_status(0, "fetching %s…", name);
}

static void attachment_came(CTUI_WM_MAIL_EV *e) {
  g_att_op.active = 0;
  CTUI_WM_BUF out = {0};
  ctui_wm_mail_decode(g_att_op.enc, e->secs[0].s ? e->secs[0].s : "",
                      e->secs[0].len, &out);
  int fd = open(g_att_op.path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
                g_att_op.open ? 0600 : 0644);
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
    ctui_wm_mail_rd_status(1, "%s: %s", g_att_op.path, strerror(errno));
    return;
  }
  if (g_att_op.open) {
    int failed = ctui_wm_appshell_open(&g_sh, g_att_op.path) != 0;
    ctui_wm_mail_rd_status(failed, "%s %s", failed ? "can't open" : "opened",
                           strrchr(g_att_op.path, '/') + 1);
  } else {
    ctui_wm_mail_rd_status(0, "saved %s", g_att_op.path);
  }
}

void ctui_wm_mail_rd_link(const char *url) {
  if (!url) {
    return;
  }
  if (strncasecmp(url, "https://", 8) != 0 &&
      strncasecmp(url, "http://", 7) != 0) {
    ctui_wm_mail_rd_status(0, "%s: only web links open from here", url);
    return;
  }
  int failed = ctui_wm_appshell_open(&g_sh, url) != 0;
  ctui_wm_mail_rd_status(failed, "%s %s", failed ? "can't open" : "opened",
                         url);
}

/* --- the sessions' answers --- */

static pthread_mutex_t g_evlock = PTHREAD_MUTEX_INITIALIZER;
static CTUI_WM_MAIL_EV **g_evq;
static int g_nevq, g_capevq;
static int g_evpipe[2] = {-1, -1};

/* on a session's thread */
static void on_session(CTUI_WM_MAIL_EV *e, void *ud) {
  (void)ud;
  pthread_mutex_lock(&g_evlock);
  if (g_nevq == g_capevq) {
    int cap = g_capevq ? g_capevq * 2 : 32;
    CTUI_WM_MAIL_EV **q = realloc(g_evq, (size_t)cap * sizeof *q);
    if (!q) {
      pthread_mutex_unlock(&g_evlock);
      ctui_wm_mail_ev_free(e);
      free(e);
      return;
    }
    g_evq = q;
    g_capevq = cap;
  }
  g_evq[g_nevq++] = e;
  pthread_mutex_unlock(&g_evlock);
  (void)!write(g_evpipe[1], "e", 1);
}

/* acc's INBOX opened, its sidebar row selected */
static void open_inbox(int acc) {
  ACCT *a = &g_acc[acc];
  for (int i = 0; i < a->nfolders; i++) {
    if (a->folders[i].special == CTUI_WM_MAIL_F_INBOX) {
      ctui_wm_mail_rd_open_box(acc, a->folders[i].name);
      for (int r = 0; r < g_nside; r++) {
        if (g_side[r].acc == acc && g_side[r].folder == i) {
          ctui_wm_mail_rd_side_select(r);
        }
      }
      return;
    }
  }
}

static void dispatch(CTUI_WM_MAIL_EV *e) {
  ACCT *a = &g_acc[e->account];
  if (g_waiting_note &&
      (e->kind == CTUI_WM_MAIL_EV_OPENED || e->kind == CTUI_WM_MAIL_EV_ERROR)) {
    g_waiting_note = 0;
    if (!g_status_error) {
      g_status[0] = '\0';
    }
  }
  int here = e->account == g_cur && !strcmp(e->mailbox, g_box);
  switch (e->kind) {
  case CTUI_WM_MAIL_EV_STATE:
    a->online = e->online;
    snprintf(a->err, sizeof a->err, "%s", e->err);
    if (!e->online && e->account == g_auto && !a->listed) {
      /* the first account can't: the next one's INBOX then */
      for (int i = g_auto + 1; i < g_nacc; i++) {
        if (g_acc[i].secret) {
          g_auto = i;
          break;
        }
      }
    }
    break;
  case CTUI_WM_MAIL_EV_FOLDERS: {
    /* counts already known stay until new ones come */
    for (int i = 0; i < e->n; i++) {
      const CTUI_WM_MAIL_FOLDER *old =
          ctui_wm_mail_rd_folder(e->account, e->folders[i].name);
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
    if (g_cur >= 0 && e->account == g_cur) {
      const CTUI_WM_MAIL_FOLDER *f = ctui_wm_mail_rd_folder(g_cur, g_box);
      if (f && g_unseen >= 0) {
        set_unseen(g_unseen);
      }
    }
    if (a->cache[0]) {
      ctui_wm_mail_hcache_prune(a->cache, a->folders, a->nfolders);
    }
    ctui_wm_mail_rd_side_build();
    if (g_cur < 0 && (e->account == g_auto || g_auto < 0)) {
      open_inbox(e->account);
    }
    break;
  }
  case CTUI_WM_MAIL_EV_STATUS: {
    CTUI_WM_MAIL_FOLDER *f = folder_mut(e->account, e->mailbox);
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
      ask_open(); /* back after a drop: what changed meanwhile */
      break;
    }
    if (e->id == g_gen) {
      opened(e);
    }
    break;
  case CTUI_WM_MAIL_EV_SUMMARIES:
    if (!here || !g_chunks) {
      break;
    }
    for (int i = 0; i < e->n; i++) {
      line_put(&e->sums[i]);
    }
    g_dirty |= e->n > 0;
    break;
  case CTUI_WM_MAIL_EV_HEAD:
    if (e->account == g_cur && g_view && e->id == g_vgen) {
      head_came(e);
    }
    break;
  case CTUI_WM_MAIL_EV_SECTIONS:
    if (e->id < 0 && e->id == g_att_op.id && g_att_op.active) {
      attachment_came(e);
    } else if (e->account == g_cur && g_view && e->id == g_vgen) {
      sections_came(e);
    }
    break;
  case CTUI_WM_MAIL_EV_STORED:
    break;
  case CTUI_WM_MAIL_EV_CHANGED:
    if (!here) {
      break;
    }
    if (e->messages >= 0 || e->expunged) {
      ask_open(); /* the UIDs changed: resynced */
      break;
    }
    for (int i = 0; i < e->n; i++) {
      long long row = g_count - (long long)e->sums[i].seq;
      CTUI_WM_MAIL_SUMMARY *m = row < 0 ? NULL : box_row(row);
      if (m && (!e->sums[i].uid || e->sums[i].uid == m->uid)) {
        ctui_wm_mail_rd_set_flags(g_box, m->uid, e->sums[i].flags);
      }
    }
    break;
  case CTUI_WM_MAIL_EV_ERROR:
    switch (e->req) {
    case CTUI_WM_MAIL_REQ_FOLDERS:
      snprintf(a->err, sizeof a->err, "%s", e->err);
      ctui_wm_mail_rd_status(1, "%s: %s", a->a->name, e->err);
      break;
    case CTUI_WM_MAIL_REQ_OPEN:
    case CTUI_WM_MAIL_REQ_SUMMARIES:
      if (here && e->id == g_gen) {
        g_syncing = 0;
        if (g_count) {
          /* the cached list stays */
          ctui_wm_mail_rd_status(1, "%s: %s", g_box_label, e->err);
        } else {
          g_opening = 0;
          snprintf(g_list_err, sizeof g_list_err, "%s", e->err);
        }
      }
      break;
    case CTUI_WM_MAIL_REQ_HEAD:
    case CTUI_WM_MAIL_REQ_SECTIONS:
      if (e->id < 0 && e->id == g_att_op.id) {
        g_att_op.active = 0;
        ctui_wm_mail_rd_status(1, "the attachment: %s", e->err);
      } else if (e->account == g_cur && g_view && e->id == g_vgen) {
        g_body_loading = 0;
        snprintf(g_view_err, sizeof g_view_err, "%s", e->err);
      }
      break;
    case CTUI_WM_MAIL_REQ_STORE:
      ctui_wm_mail_rd_status(1, "the flag didn't change: %s", e->err);
      ctui_wm_mail_rd_resync();
      break;
    case CTUI_WM_MAIL_REQ_SEARCH:
      ctui_wm_mail_rd_search_event(e);
      break;
    case CTUI_WM_MAIL_REQ_MOVE:
    case CTUI_WM_MAIL_REQ_EXPUNGE:
      ctui_wm_mail_act_event(e);
      break;
    case CTUI_WM_MAIL_REQ_APPEND:
      ctui_wm_mail_rd_status(1, "sent, but no copy in %s: %s", e->mailbox,
                             e->err);
      break;
    }
    break;
  case CTUI_WM_MAIL_EV_APPENDED:
    break;
  case CTUI_WM_MAIL_EV_SEARCHED:
    ctui_wm_mail_rd_search_event(e);
    break;
  case CTUI_WM_MAIL_EV_MOVED:
  case CTUI_WM_MAIL_EV_EXPUNGED:
    ctui_wm_mail_act_event(e);
    break;
  }
}

static int on_events(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  char b[64];
  while (read(g_evpipe[0], b, sizeof b) > 0) {
  }
  pthread_mutex_lock(&g_evlock);
  CTUI_WM_MAIL_EV **q = g_evq;
  int n = g_nevq;
  g_evq = NULL;
  g_nevq = g_capevq = 0;
  pthread_mutex_unlock(&g_evlock);
  for (int i = 0; i < n; i++) {
    dispatch(q[i]);
    ctui_wm_mail_ev_free(q[i]);
    free(q[i]);
  }
  free(q);
  ctui_wm_mail_rd_want_rows();
  return n > 0;
}

/* --- setup --- */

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
typedef struct {
  ACCT *a;
  volatile int done;
} RUN;
static RUN *g_runs;

static void *session_thread(void *arg) {
  RUN *r = arg;
  ctui_wm_mail_session_run(&r->a->s);
  __atomic_store_n(&r->done, 1, __ATOMIC_RELEASE);
  return NULL;
}

static void sessions_stop(void) {
  for (int i = 0; i < g_nacc; i++) {
    if (g_acc[i].started) {
      ctui_wm_mail_session_stop(&g_acc[i].s);
    }
  }
  /* up to 3 s for them all */
  for (int t = 0; t < 150; t++) {
    int left = 0;
    for (int i = 0; i < g_nacc; i++) {
      left += g_acc[i].started &&
              !__atomic_load_n(&g_runs[i].done, __ATOMIC_ACQUIRE);
    }
    if (!left) {
      break;
    }
    struct timespec ts = {0, 20 * 1000 * 1000};
    nanosleep(&ts, NULL);
  }
  for (int i = 0; i < g_nacc; i++) {
    ACCT *a = &g_acc[i];
    if (a->started && __atomic_load_n(&g_runs[i].done, __ATOMIC_ACQUIRE)) {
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

int ctui_wm_mail_ui_reader(const char *profile_arg) {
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
  g_nacc = m.n;
  g_acc = calloc((size_t)m.n, sizeof *g_acc);
  g_runs = calloc((size_t)m.n, sizeof *g_runs);
  if (!g_acc || !g_runs || pipe2(g_evpipe, O_CLOEXEC | O_NONBLOCK) != 0) {
    fprintf(stderr, "ctui-mail: out of memory\n");
    return 1;
  }
  /* NSS on this thread only: every secret first, then NSS unloaded */
  for (int i = 0; i < m.n; i++) {
    ACCT *a = &g_acc[i];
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
    if (a->secret && g_auto < 0) {
      g_auto = i;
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
  g_list.cell = ctui_wm_mail_rd_cell;
  g_list.row_fg = ctui_wm_mail_rd_fg;
  g_list.style = &g_sh.style;
  g_list.header = 1;
  g_list.sort_col = -1;
  if (ctui_wm_mail_web_init() != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-mail: can't start fetching\n");
    return 1;
  }
  g_header_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_mail_rd_header_render,
                                ctui_wm_mail_rd_header_layout);
  g_side_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_mail_rd_side_render,
                              ctui_wm_mail_rd_side_layout);
  g_main_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_mail_rd_main_render,
                              ctui_wm_mail_rd_main_layout);
  g_status_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_mail_rd_status_render,
                                ctui_wm_mail_rd_status_layout);
  g_write_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_mail_wr_render,
                               ctui_wm_mail_wr_layout);
  g_dlg_w = ctui_widget_make(0, 0, 0, 0, &g_dlg, ctui_dialog_render,
                             ctui_wm_mail_wr_dialog_layout);
  g_pick_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_mail_act_pick_render,
                              ctui_wm_mail_act_pick_layout);
  CTUI_WIDGET *widgets[] = {&g_header_w, &g_side_w, &g_main_w, &g_write_w,
                            &g_status_w, &g_pick_w, &g_dlg_w};
  if (ctui_app_init(&g_app, widgets, 7, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-mail: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(&g_sh, &g_app, &g_header_w);
  ctui_wm_mail_web_start(cols, rows);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_header_w,
                      ctui_wm_mail_rd_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_header_w,
                      ctui_wm_mail_rd_on_mouse);
  ctui_io_watch(g_evpipe[0], CTUI_IO_READ, &g_status_w, on_events);
  ctui_wm_mail_wr_init();
  if (pipe2(g_sig_pipe, O_CLOEXEC | O_NONBLOCK) == 0) {
    ctui_io_watch(g_sig_pipe[0], CTUI_IO_READ, &g_status_w, on_sig_pipe);
    struct sigaction sa = {.sa_handler = on_signal};
    sigemptyset(&sa.sa_mask);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
  }

  for (int i = 0; i < g_nacc; i++) {
    ACCT *a = &g_acc[i];
    if (!a->secret) {
      continue;
    }
    a->s = (CTUI_WM_MAIL_SESSION){.a = a->a,
                                  .index = i,
                                  .secret = a->secret,
                                  .scope = a->scope,
                                  .report = on_session};
    g_runs[i].a = a;
    if (ctui_wm_mail_session_init(&a->s) != 0) {
      snprintf(a->err, sizeof a->err, "no pipe");
      continue;
    }
    a->started =
        pthread_create(&a->thread, NULL, session_thread, &g_runs[i]) == 0;
    if (!a->started) {
      ctui_wm_mail_session_free(&a->s);
      snprintf(a->err, sizeof a->err, "no thread");
      continue;
    }
    CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_FOLDERS};
    ctui_wm_mail_rd_ask(i, &q);
  }
  ctui_wm_mail_rd_side_build();
  ctui_wm_mail_rd_title();
  ctui_wm_mail_rd_status(0, "connecting…");
  g_waiting_note = 1;
  if (g_auto >= 0) {
    open_inbox(g_auto); /* the cached one, while its session connects */
  }

  ctui_app_run(&g_app, screen, 0);

  ctui_wm_mail_wr_quit();
  ctui_wm_mail_rd_save();
  for (int i = 0; i < g_nacc; i++) {
    if (g_acc[i].cache[0] && g_acc[i].nfolders) {
      ctui_wm_mail_hcache_folders_save(g_acc[i].cache, g_acc[i].folders,
                                       g_acc[i].nfolders);
    }
  }
  sessions_stop();
  ctui_wm_mail_rd_message_close();
  ctui_wm_mail_web_free();
  chunks_free();
  free(g_uids);
  g_uids = NULL;
  ctui_wm_mail_rd_search_end();
  free(g_list.marks);
  g_list.marks = NULL;
  free(g_side);
  pthread_mutex_lock(&g_evlock);
  for (int i = 0; i < g_nevq; i++) {
    ctui_wm_mail_ev_free(g_evq[i]);
    free(g_evq[i]);
  }
  free(g_evq);
  g_evq = NULL;
  g_nevq = 0;
  pthread_mutex_unlock(&g_evlock);
  tmp_remove();
  ctui_app_free(&g_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  /* a session still stuck holds its account: the process ends under it */
  int stuck = 0;
  for (int i = 0; i < g_nacc; i++) {
    stuck |= g_acc[i].started;
  }
  if (!stuck) {
    free(g_acc);
    free(g_runs);
    ctui_wm_mail_ui_unload(&m);
  }
  return 0;
}
