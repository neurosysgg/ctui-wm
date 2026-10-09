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

int ctui_wm_mail_rd_search_box(MAIL_UI *ui, const char *box) {
  for (int i = 0; i < ui->nhit_boxes; i++) {
    if (!strcmp(ui->hit_boxes[i], box)) {
      return i;
    }
  }
  char (*g)[512] = realloc(ui->hit_boxes, (size_t)(ui->nhit_boxes + 1) *
                                              sizeof *ui->hit_boxes);
  if (!g) {
    return -1;
  }
  ui->hit_boxes = g;
  snprintf(ui->hit_boxes[ui->nhit_boxes], sizeof *ui->hit_boxes, "%s", box);
  return ui->nhit_boxes++;
}

int ctui_wm_mail_rd_search_find(MAIL_UI *ui, const char *box, unsigned uid) {
  for (int i = 0; ui->search && i < ui->nhits; i++) {
    if (ui->hits[i].m.uid == uid &&
        !strcmp(ui->hit_boxes[ui->hits[i].box], box)) {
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

static int grow(MAIL_UI *ui, int more) {
  if (ui->nhits + more <= ui->cap) {
    return 0;
  }
  int cap = ui->cap ? ui->cap : 64;
  while (cap < ui->nhits + more) {
    cap *= 2;
  }
  HIT *g = realloc(ui->hits, (size_t)cap * sizeof *g);
  if (!g) {
    return -1;
  }
  ui->hits = g;
  ui->cap = cap;
  return 0;
}

void ctui_wm_mail_rd_search_put(MAIL_UI *ui, const HIT *h, int n) {
  if (!ui->search || n <= 0 || grow(ui, n) != 0) {
    return;
  }
  ctui_wm_mail_rd_keep_begin(ui);
  memcpy(ui->hits + ui->nhits, h, (size_t)n * sizeof *h);
  ui->nhits += n;
  qsort(ui->hits, (size_t)ui->nhits, sizeof *ui->hits, cmp_hit);
  ctui_wm_mail_rd_keep_end(ui);
}

static void hits_free(MAIL_UI *ui) {
  free(ui->hits);
  ui->hits = NULL;
  ui->nhits = ui->cap = 0;
  free(ui->hit_boxes);
  ui->hit_boxes = NULL;
  ui->nhit_boxes = 0;
}

/* a search still running on the server ended (a newer SEARCH ends it: an
 * empty one searches nothing) */
static void cancel(MAIL_UI *ui) {
  if (ui->busy && ui->cur >= 0) {
    CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_SEARCH, .id = -1};
    ctui_wm_mail_rd_ask(ui, ui->cur, &q);
  }
  ui->busy = 0;
}

void ctui_wm_mail_rd_search_begin(MAIL_UI *ui) {
  if (ui->cur < 0 || ui->opening) {
    return;
  }
  if (!ui->search) {
    ui->prev_row = ui->list.selected;
  }
  ui->qedit = 1;
  ui->q.style = &ui->sh->style;
  ui->q.placeholder = "words, from: to: subject: body: is:unread since:2w …";
  ctui_entry_set(&ui->q, ui->qtext);
}

void ctui_wm_mail_rd_search_end(MAIL_UI *ui) {
  ui->qedit = 0;
  if (!ui->search) {
    return;
  }
  cancel(ui);
  ui->sid++;
  if (ui->view) {
    ctui_wm_mail_rd_message_close(ui);
  }
  ui->search = 0;
  hits_free(ui);
  free(ui->list.marks);
  ui->list.marks = NULL;
  ui->list.count = 0;
  ctui_wm_mail_rd_list_fit(ui);
  ctui_table_select(&ui->list, ui->prev_row < 0 ? 0 : ui->prev_row);
  ui->prev_row = -1;
  ctui_wm_mail_rd_want_rows(ui);
}

/* the folders a wide search goes through: with an "All Mail" (Gmail),
 * that one and what it leaves out (Junk, Trash); else every folder */
static int wide_boxes(MAIL_UI *ui, CTUI_BUF *names) {
  const ACCT *a = &ui->acc[ui->cur];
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
    ctui_buf_add(names, f->name, strlen(f->name) + 1);
    n++;
  }
  return n;
}

void ctui_wm_mail_rd_search_run(MAIL_UI *ui, int wide) {
  if (ui->cur < 0) {
    return;
  }
  char text[sizeof ui->qtext]; /* ui->qtext itself is written below */
  snprintf(text, sizeof text, "%s", ui->qedit ? ui->qbuf : ui->qtext);
  CTUI_WM_QUERY q;
  char err[256];
  if (ctui_wm_mail_query_parse(text, (long long)time(NULL), &q, err,
                               sizeof err) != 0) {
    ctui_wm_mail_rd_status(ui, 1, "%s", err);
    return;
  }
  ctui_wm_mail_query_free(&q);
  if (wide && !ui->acc[ui->cur].listed) {
    ctui_wm_mail_rd_status(ui, 1, "%s: its folders aren't known yet",
                           ui->acc[ui->cur].a->name);
    return;
  }
  snprintf(ui->qtext, sizeof ui->qtext, "%s", text);
  CTUI_BUF names = {0};
  int n;
  if (wide) {
    n = wide_boxes(ui, &names);
  } else {
    ctui_buf_add(&names, ui->box, strlen(ui->box) + 1);
    n = 1;
  }
  if (!names.s || !n) {
    free(names.s);
    ctui_wm_mail_rd_status(ui, 1, "no folder to search");
    return;
  }
  if (!ui->search) {
    ui->prev_row = ui->list.selected;
  }
  cancel(ui);
  if (ui->view) {
    ctui_wm_mail_rd_message_close(ui);
  }
  hits_free(ui);
  ui->search = 1;
  ui->qedit = 0;
  ui->wide = wide;
  ui->sid++;
  ui->busy = 1;
  ui->found = 0;
  ui->capped = ui->failed = 0;
  ui->fail[0] = '\0';
  free(ui->list.marks);
  ui->list.marks = NULL;
  ui->list.count = 0;
  ctui_wm_mail_rd_list_fit(ui);
  ctui_table_select(&ui->list, 0);
  /* the folders in the order given, so the hits' columns name them */
  for (const char *b = names.s; b < names.s + names.len; b += strlen(b) + 1) {
    ctui_wm_mail_rd_search_box(ui, b);
  }
  CTUI_WM_MAIL_REQ r = {.kind = CTUI_WM_MAIL_REQ_SEARCH,
                        .id = ui->sid,
                        .max = wide ? HITS_WIDE : HITS_ONE,
                        .set = strdup(ui->qtext),
                        .data = names.s,
                        .len = names.len};
  ctui_wm_mail_rd_ask(ui, ui->cur, &r);
  ctui_wm_mail_rd_status(ui, 0, "searching %s…",
                         wide ? ui->acc[ui->cur].a->name : ui->box_label);
}

void ctui_wm_mail_rd_search_event(MAIL_UI *ui, CTUI_WM_MAIL_EV *e) {
  if (!ui->search || e->id != ui->sid || e->account != ui->cur) {
    return;
  }
  if (e->kind == CTUI_WM_MAIL_EV_ERROR) {
    ui->busy = 0;
    ctui_wm_mail_rd_status(ui, 1, "the search: %s", e->err);
    return;
  }
  if (e->done) {
    ui->busy = 0;
    if (ui->failed) {
      ctui_wm_mail_rd_status(ui, 1, "%d folder%s not searched: %s", ui->failed,
                             ui->failed == 1 ? "" : "s", ui->fail);
    } else if (!ui->nhits) {
      ctui_wm_mail_rd_status(ui, 0, "nothing found");
    } else {
      ui->status[0] = '\0';
    }
    return;
  }
  if (e->err[0]) {
    ui->failed++;
    snprintf(ui->fail, sizeof ui->fail, "%s", e->err);
    return;
  }
  int box = ctui_wm_mail_rd_search_box(ui, e->mailbox);
  if (box < 0 || e->messages < 0) {
    return;
  }
  ui->found += e->messages;
  ui->capped |= e->messages > e->n;
  HIT *h = malloc((e->n ? (size_t)e->n : 1) * sizeof *h);
  if (!h) {
    return;
  }
  for (int i = 0; i < e->n; i++) {
    h[i] = (HIT){box, e->sums[i]};
  }
  ctui_wm_mail_rd_search_put(ui, h, e->n);
  free(h);
}

void ctui_wm_mail_rd_search_summary(MAIL_UI *ui, char *out, size_t cap) {
  char found[64];
  if (ui->capped) {
    snprintf(found, sizeof found, "%d of %lld found", ui->nhits, ui->found);
  } else {
    snprintf(found, sizeof found, "%d found", ui->nhits);
  }
  if (ui->busy) {
    snprintf(out, cap, "searching… %s", found);
  } else if (ui->wide) {
    snprintf(out, cap, "%s in %d folders", found, ui->nhit_boxes);
  } else {
    snprintf(out, cap, "%s", found);
  }
}

void ctui_wm_mail_rd_search_line(MAIL_UI *ui, CTUI_WIDGET *self,
                                 CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &ui->sh->style;
  char label[400];
  const char *where =
      ui->wide && ui->search ? ui->acc[ui->cur].a->name : ui->box_label;
  if (ui->qedit) {
    snprintf(label, sizeof label, " Search %s: ", where);
    int lw = ctui_utf8_width(label);
    if (lw > self->w / 2) {
      lw = self->w / 2;
    }
    ctui_widget_puts_cut(self, comp, 0, 0, label, lw, st->title_fg, st->bg);
    ctui_entry_draw(self, comp, 0, lw, self->w - lw - 1, &ui->q, 1);
    return;
  }
  char t[1000];
  snprintf(t, sizeof t, " \xe2\x80\x9c%s\xe2\x80\x9d in %s%s", ui->qtext, where,
           ui->wide ? "" : " \xc2\xb7 w: every folder");
  ctui_widget_puts_cut(self, comp, 0, 0, t, self->w - 1, st->mark_fg, st->bg);
}

int ctui_wm_mail_rd_search_key(MAIL_UI *ui,
                               const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC) {
    ui->qedit = 0;
    return 1;
  }
  if (kp->type == CTUI_KEY_ENTER) {
    /* an edited query searches where the last one did */
    ctui_wm_mail_rd_search_run(ui, ui->search && ui->wide);
    return 1;
  }
  if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_UP ||
      kp->type == CTUI_KEY_DOWN) {
    return 1;
  }
  ctui_entry_key(&ui->q, kp);
  return 1;
}
