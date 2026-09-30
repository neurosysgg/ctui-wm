/* ctui-mail's reader: search (PLAN.md "b3"). `/` opens a query line over
 * the list; Enter searches the open folder on the server, `w` every
 * folder of its account; the list then shows the hits (their lines come
 * with them), newest first, until Esc goes back to the folder. */
#define _GNU_SOURCE

#include "ui/reader_internal.h"

#include "query.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define HITS_ONE 1000 /* the newest hits shown of one folder */
#define HITS_WIDE 300 /* ... of each folder, searching them all */

int g_search, g_qedit;
HIT *g_hits;
int g_nhits;
char (*g_hit_boxes)[512];
int g_nhit_boxes;

static int g_cap;
static char g_qbuf[512];
static CTUI_ENTRY g_q = {.buf = g_qbuf, .cap = sizeof g_qbuf};
static char g_qtext[512]; /* the query searched */
static int g_sid;         /* the search's id: answers to an older one dropped */
static int g_busy;        /* asked, not all answered */
static int g_wide;        /* the account's folders, not only the open one */
static long long g_found;
static int g_capped;     /* a folder had more hits than shown */
static int g_failed;     /* folders that couldn't be searched */
static char g_fail[256]; /* the last one's why */
static int g_prev_row = -1;

int ctui_wm_mail_rd_search_box(const char *box) {
  for (int i = 0; i < g_nhit_boxes; i++) {
    if (!strcmp(g_hit_boxes[i], box)) {
      return i;
    }
  }
  char (*g)[512] =
      realloc(g_hit_boxes, (size_t)(g_nhit_boxes + 1) * sizeof *g_hit_boxes);
  if (!g) {
    return -1;
  }
  g_hit_boxes = g;
  snprintf(g_hit_boxes[g_nhit_boxes], sizeof *g_hit_boxes, "%s", box);
  return g_nhit_boxes++;
}

int ctui_wm_mail_rd_search_find(const char *box, unsigned uid) {
  for (int i = 0; g_search && i < g_nhits; i++) {
    if (g_hits[i].m.uid == uid && !strcmp(g_hit_boxes[g_hits[i].box], box)) {
      return i;
    }
  }
  return -1;
}

/* newest first; the same date: by folder, then UID */
static int cmp_hit(const void *a, const void *b) {
  const HIT *x = a, *y = b;
  if (x->m.date != y->m.date) {
    return x->m.date < y->m.date ? 1 : -1;
  }
  if (x->box != y->box) {
    return x->box < y->box ? -1 : 1;
  }
  return x->m.uid < y->m.uid ? 1 : x->m.uid > y->m.uid ? -1 : 0;
}

static int grow(int more) {
  if (g_nhits + more <= g_cap) {
    return 0;
  }
  int cap = g_cap ? g_cap : 64;
  while (cap < g_nhits + more) {
    cap *= 2;
  }
  HIT *g = realloc(g_hits, (size_t)cap * sizeof *g);
  if (!g) {
    return -1;
  }
  g_hits = g;
  g_cap = cap;
  return 0;
}

void ctui_wm_mail_rd_search_put(const HIT *h, int n) {
  if (!g_search || n <= 0 || grow(n) != 0) {
    return;
  }
  ctui_wm_mail_rd_keep_begin();
  memcpy(g_hits + g_nhits, h, (size_t)n * sizeof *h);
  g_nhits += n;
  qsort(g_hits, (size_t)g_nhits, sizeof *g_hits, cmp_hit);
  ctui_wm_mail_rd_keep_end();
}

static void hits_free(void) {
  free(g_hits);
  g_hits = NULL;
  g_nhits = g_cap = 0;
  free(g_hit_boxes);
  g_hit_boxes = NULL;
  g_nhit_boxes = 0;
}

/* a search still running on the server ended (a newer SEARCH ends it: an
 * empty one searches nothing) */
static void cancel(void) {
  if (g_busy && g_cur >= 0) {
    CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_SEARCH, .id = -1};
    ctui_wm_mail_rd_ask(g_cur, &q);
  }
  g_busy = 0;
}

void ctui_wm_mail_rd_search_begin(void) {
  if (g_cur < 0 || g_opening) {
    return;
  }
  if (!g_search) {
    g_prev_row = g_list.selected;
  }
  g_qedit = 1;
  g_q.style = &g_sh.style;
  g_q.placeholder = "words, from: to: subject: body: is:unread since:2w …";
  ctui_entry_set(&g_q, g_qtext);
}

void ctui_wm_mail_rd_search_end(void) {
  g_qedit = 0;
  if (!g_search) {
    return;
  }
  cancel();
  g_sid++;
  if (g_view) {
    ctui_wm_mail_rd_message_close();
  }
  g_search = 0;
  hits_free();
  free(g_list.marks);
  g_list.marks = NULL;
  g_list.count = 0;
  ctui_wm_mail_rd_list_fit();
  ctui_table_select(&g_list, g_prev_row < 0 ? 0 : g_prev_row);
  g_prev_row = -1;
  ctui_wm_mail_rd_want_rows();
}

/* the folders a wide search goes through: with an "All Mail" (Gmail),
 * that one and what it leaves out (Junk, Trash); else every folder */
static int wide_boxes(CTUI_WM_BUF *names) {
  const ACCT *a = &g_acc[g_cur];
  int all = -1, n = 0;
  for (int i = 0; i < a->nfolders; i++) {
    if (a->folders[i].special == CTUI_WM_MAIL_F_ALL &&
        !a->folders[i].noselect) {
      all = i;
    }
  }
  for (int i = 0; i < a->nfolders; i++) {
    const CTUI_WM_MAIL_FOLDER *f = &a->folders[i];
    if (f->noselect ||
        (all >= 0 && i != all && f->special != CTUI_WM_MAIL_F_JUNK &&
         f->special != CTUI_WM_MAIL_F_TRASH)) {
      continue;
    }
    ctui_wm_buf_add(names, f->name, strlen(f->name) + 1);
    n++;
  }
  return n;
}

void ctui_wm_mail_rd_search_run(int wide) {
  if (g_cur < 0) {
    return;
  }
  char text[sizeof g_qtext]; /* g_qtext itself is written below */
  snprintf(text, sizeof text, "%s", g_qedit ? g_qbuf : g_qtext);
  CTUI_WM_QUERY q;
  char err[256];
  if (ctui_wm_mail_query_parse(text, (long long)time(NULL), &q, err,
                               sizeof err) != 0) {
    ctui_wm_mail_rd_status(1, "%s", err);
    return;
  }
  ctui_wm_mail_query_free(&q);
  if (wide && !g_acc[g_cur].listed) {
    ctui_wm_mail_rd_status(1, "%s: its folders aren't known yet",
                           g_acc[g_cur].a->name);
    return;
  }
  snprintf(g_qtext, sizeof g_qtext, "%s", text);
  CTUI_WM_BUF names = {0};
  int n;
  if (wide) {
    n = wide_boxes(&names);
  } else {
    ctui_wm_buf_add(&names, g_box, strlen(g_box) + 1);
    n = 1;
  }
  if (!names.s || !n) {
    free(names.s);
    ctui_wm_mail_rd_status(1, "no folder to search");
    return;
  }
  if (!g_search) {
    g_prev_row = g_list.selected;
  }
  cancel();
  if (g_view) {
    ctui_wm_mail_rd_message_close();
  }
  hits_free();
  g_search = 1;
  g_qedit = 0;
  g_wide = wide;
  g_sid++;
  g_busy = 1;
  g_found = 0;
  g_capped = g_failed = 0;
  g_fail[0] = '\0';
  free(g_list.marks);
  g_list.marks = NULL;
  g_list.count = 0;
  ctui_wm_mail_rd_list_fit();
  ctui_table_select(&g_list, 0);
  /* the folders in the order given, so the hits' columns name them */
  for (const char *b = names.s; b < names.s + names.len; b += strlen(b) + 1) {
    ctui_wm_mail_rd_search_box(b);
  }
  CTUI_WM_MAIL_REQ r = {.kind = CTUI_WM_MAIL_REQ_SEARCH,
                        .id = g_sid,
                        .max = wide ? HITS_WIDE : HITS_ONE,
                        .set = strdup(g_qtext),
                        .data = names.s,
                        .len = names.len};
  ctui_wm_mail_rd_ask(g_cur, &r);
  ctui_wm_mail_rd_status(0, "searching %s…",
                         wide ? g_acc[g_cur].a->name : g_box_label);
}

void ctui_wm_mail_rd_search_event(CTUI_WM_MAIL_EV *e) {
  if (!g_search || e->id != g_sid || e->account != g_cur) {
    return;
  }
  if (e->kind == CTUI_WM_MAIL_EV_ERROR) {
    g_busy = 0;
    ctui_wm_mail_rd_status(1, "the search: %s", e->err);
    return;
  }
  if (e->done) {
    g_busy = 0;
    if (g_failed) {
      ctui_wm_mail_rd_status(1, "%d folder%s not searched: %s", g_failed,
                             g_failed == 1 ? "" : "s", g_fail);
    } else if (!g_nhits) {
      ctui_wm_mail_rd_status(0, "nothing found");
    } else {
      g_status[0] = '\0';
    }
    return;
  }
  if (e->err[0]) {
    g_failed++;
    snprintf(g_fail, sizeof g_fail, "%s", e->err);
    return;
  }
  int box = ctui_wm_mail_rd_search_box(e->mailbox);
  if (box < 0 || e->messages < 0) {
    return;
  }
  g_found += e->messages;
  g_capped |= e->messages > e->n;
  HIT *h = malloc((e->n ? (size_t)e->n : 1) * sizeof *h);
  if (!h) {
    return;
  }
  for (int i = 0; i < e->n; i++) {
    h[i] = (HIT){box, e->sums[i]};
  }
  ctui_wm_mail_rd_search_put(h, e->n);
  free(h);
}

void ctui_wm_mail_rd_search_summary(char *out, size_t cap) {
  char found[64];
  if (g_capped) {
    snprintf(found, sizeof found, "%d of %lld found", g_nhits, g_found);
  } else {
    snprintf(found, sizeof found, "%d found", g_nhits);
  }
  if (g_busy) {
    snprintf(out, cap, "searching… %s", found);
  } else if (g_wide) {
    snprintf(out, cap, "%s in %d folders", found, g_nhit_boxes);
  } else {
    snprintf(out, cap, "%s", found);
  }
}

void ctui_wm_mail_rd_search_line(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  char label[400];
  const char *where = g_wide && g_search ? g_acc[g_cur].a->name : g_box_label;
  if (g_qedit) {
    snprintf(label, sizeof label, " Search %s: ", where);
    int lw = ctui_utf8_width(label);
    if (lw > self->w / 2) {
      lw = self->w / 2;
    }
    ctui_widget_puts_cut(self, comp, 0, 0, label, lw, st->title_fg, st->bg);
    ctui_entry_draw(self, comp, 0, lw, self->w - lw - 1, &g_q, 1);
    return;
  }
  char t[1000];
  snprintf(t, sizeof t, " \xe2\x80\x9c%s\xe2\x80\x9d in %s%s", g_qtext, where,
           g_wide ? "" : " \xc2\xb7 w: every folder");
  ctui_widget_puts_cut(self, comp, 0, 0, t, self->w - 1, st->mark_fg, st->bg);
}

int ctui_wm_mail_rd_search_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC) {
    g_qedit = 0;
    return 1;
  }
  if (kp->type == CTUI_KEY_ENTER) {
    /* an edited query searches where the last one did */
    ctui_wm_mail_rd_search_run(g_search && g_wide);
    return 1;
  }
  if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_UP ||
      kp->type == CTUI_KEY_DOWN) {
    return 1;
  }
  ctui_entry_key(&g_q, kp);
  return 1;
}
