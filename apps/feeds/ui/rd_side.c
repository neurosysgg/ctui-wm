/* ctui-feeds' reader: the sidebar -- All, Starred, the folders (folded
 * or not) and their feeds, the Services row and its lists; a row picked
 * and shown */
#define _GNU_SOURCE

#include "ui/feeds_internal.h"

#include "lists.h"
#include "refresh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int closed(FEEDS_UI *ui, const char *folder) {
  for (int i = 0; i < ui->side.nclosed; i++) {
    if (!strcmp(ui->side.closed[i], folder)) {
      return 1;
    }
  }
  return 0;
}

static void fold(FEEDS_UI *ui, const char *folder) {
  for (int i = 0; i < ui->side.nclosed; i++) {
    if (!strcmp(ui->side.closed[i], folder)) {
      free(ui->side.closed[i]);
      ui->side.closed[i] = ui->side.closed[--ui->side.nclosed];
      return;
    }
  }
  char **n =
      realloc(ui->side.closed, (size_t)(ui->side.nclosed + 1) * sizeof *n);
  if (n) {
    ui->side.closed = n;
    if ((ui->side.closed[ui->side.nclosed] = strdup(folder))) {
      ui->side.nclosed++;
    }
  }
}

/* 1 if feed i's folder is folder's first feed (folders listed by it) */
static int first_of_folder(FEEDS_UI *ui, int i) {
  for (int j = 0; j < i; j++) {
    if (!strcmp(ui->st.feeds[j].folder, ui->st.feeds[i].folder)) {
      return 0;
    }
  }
  return 1;
}

static int row_is(FEEDS_UI *ui, const SROW *r, int kind, const char *key) {
  if (r->kind != kind) {
    return 0;
  }
  if (kind == SRC_FOLDER) {
    return !strcmp(r->folder, key);
  }
  if (kind == SRC_FEED) {
    return !strcmp(ui->st.feeds[r->feed].url, key);
  }
  if (kind == SRC_LIST) {
    char k[4096];
    ctui_wm_feeds_rd_list_key(&ui->st.lists[r->feed], k, sizeof k);
    return !strcmp(k, key);
  }
  return 1;
}

void ctui_wm_feeds_rd_side_build(FEEDS_UI *ui) {
  int kind = SRC_ALL;
  char key[4096] = "";
  if (ui->side.sel >= 0 && ui->side.sel < ui->side.n) {
    const SROW *r = &ui->side.rows[ui->side.sel];
    kind = r->kind;
    if (kind == SRC_FOLDER) {
      snprintf(key, sizeof key, "%s", r->folder);
    } else if (kind == SRC_FEED && r->feed < ui->st.n) {
      snprintf(key, sizeof key, "%s", ui->st.feeds[r->feed].url);
    } else if (kind == SRC_LIST && r->feed < ui->st.nlists) {
      ctui_wm_feeds_rd_list_key(&ui->st.lists[r->feed], key, sizeof key);
    }
  }
  SROW *rows =
      malloc(sizeof *rows * (size_t)(3 + 2 * ui->st.n + ui->st.nlists));
  if (!rows) {
    return;
  }
  free(ui->side.rows);
  ui->side.rows = rows;
  ui->side.n = 0;
  ui->side.rows[ui->side.n++] = (SROW){SRC_ALL, -1, ""};
  ui->side.rows[ui->side.n++] = (SROW){SRC_STAR, -1, ""};
  for (int i = 0; i < ui->st.n; i++) {
    if (!ui->st.feeds[i].folder[0]) {
      ui->side.rows[ui->side.n++] = (SROW){SRC_FEED, i, ""};
    }
  }
  for (int i = 0; i < ui->st.n; i++) {
    const char *fo = ui->st.feeds[i].folder;
    if (!fo[0] || !first_of_folder(ui, i)) {
      continue;
    }
    ui->side.rows[ui->side.n++] = (SROW){SRC_FOLDER, -1, fo};
    for (int j = i; !closed(ui, fo) && j < ui->st.n; j++) {
      if (!strcmp(ui->st.feeds[j].folder, fo)) {
        ui->side.rows[ui->side.n++] = (SROW){SRC_FEED, j, fo};
      }
    }
  }
  /* the services' lists, under a row of their own */
  ui->side.rows[ui->side.n++] = (SROW){SRC_SERVICES, -1, ""};
  for (int i = 0; i < ui->st.nlists; i++) {
    ui->side.rows[ui->side.n++] = (SROW){SRC_LIST, i, ""};
  }
  int sel = 0;
  for (int i = 0; i < ui->side.n; i++) {
    if (row_is(ui, &ui->side.rows[i], kind, key)) {
      sel = i;
      break;
    }
  }
  /* a folded feed: its folder */
  for (int i = 0; kind == SRC_FEED && !sel && i < ui->side.n; i++) {
    int f = ctui_wm_feeds_find(&ui->st, key);
    if (f >= 0 && ui->side.rows[i].kind == SRC_FOLDER &&
        !strcmp(ui->side.rows[i].folder, ui->st.feeds[f].folder)) {
      sel = i;
    }
  }
  ctui_wm_feeds_rd_side_select(ui, sel);
}

void ctui_wm_feeds_rd_side_select(FEEDS_UI *ui, int row) {
  ui->side.sel = row < 0 ? 0 : row >= ui->side.n ? ui->side.n - 1 : row;
  int page = ui->side.page > 0 ? ui->side.page : 1;
  if (ui->side.sel < ui->side.top) {
    ui->side.top = ui->side.sel;
  } else if (ui->side.sel >= ui->side.top + page) {
    ui->side.top = ui->side.sel - page + 1;
  }
}

int ctui_wm_feeds_rd_side_unread(FEEDS_UI *ui, const SROW *r) {
  int n = 0;
  if (r->kind == SRC_SERVICES) {
    return 0;
  }
  if (r->kind == SRC_LIST) {
    const CTUI_WM_FEEDS_LIST *l = &ui->st.lists[r->feed];
    for (int k = 0; k < l->nm; k++) {
      int f = l->m[k].state == CTUI_WM_FEEDS_DISMISSED
                  ? -1
                  : ctui_wm_feeds_find(&ui->st, l->m[k].url);
      n += f >= 0 ? ui->st.feeds[f].unread : 0;
    }
    return n;
  }
  for (int i = 0; i < ui->st.n; i++) {
    const CTUI_WM_FEEDS_FEED *f = &ui->st.feeds[i];
    if (r->kind == SRC_STAR) {
      for (int k = 0; k < f->nitems; k++) {
        n += (f->items[k].flags & CTUI_WM_FEEDS_STAR) != 0;
      }
    } else if (r->kind == SRC_ALL ||
               (r->kind == SRC_FOLDER && !strcmp(f->folder, r->folder)) ||
               (r->kind == SRC_FEED && r->feed == i)) {
      n += f->unread;
    }
  }
  return n;
}

int ctui_wm_feeds_rd_side_feed(FEEDS_UI *ui) {
  if (ui->side.sel < 0 || ui->side.sel >= ui->side.n ||
      ui->side.rows[ui->side.sel].kind != SRC_FEED) {
    return -1;
  }
  return ui->side.rows[ui->side.sel].feed;
}

void ctui_wm_feeds_rd_side_activate(FEEDS_UI *ui) {
  if (ui->side.sel < 0 || ui->side.sel >= ui->side.n) {
    return;
  }
  const SROW *r = &ui->side.rows[ui->side.sel];
  ui->src_kind = r->kind;
  ui->src_key[0] = '\0';
  if (r->kind == SRC_FOLDER) {
    snprintf(ui->src_key, sizeof ui->src_key, "%s", r->folder);
  } else if (r->kind == SRC_LIST) {
    ctui_wm_feeds_rd_list_key(&ui->st.lists[r->feed], ui->src_key,
                              sizeof ui->src_key);
  } else if (r->kind == SRC_FEED) {
    snprintf(ui->src_key, sizeof ui->src_key, "%s", ui->st.feeds[r->feed].url);
    const CTUI_WM_FEEDS_FEED *f = &ui->st.feeds[r->feed];
    if (f->gone > 0 && f->gone <= ui->st.nlists) {
      char label[512];
      ctui_wm_feeds_list_label(&ui->st.lists[f->gone - 1], label, sizeof label);
      ctui_wm_feeds_rd_status(ui, 0, "no longer in %s: d removes it", label);
    }
    if (f->err[0]) {
      char when[64] = "";
      long long in = ctui_wm_feeds_due_in(f, (long long)time(NULL));
      if (f->fails > 1 && in > 0) {
        char span[32];
        snprintf(when, sizeof when, " \xc2\xb7 failed %d times, next try in %s",
                 f->fails, ctui_wm_feeds_rd_span(in, span, sizeof span));
      }
      ctui_wm_feeds_rd_status(ui, 1, "%s: %s%s", ctui_wm_feeds_label(f), f->err,
                              when);
    }
  }
  if (ui->view) {
    ctui_wm_feeds_rd_close(ui);
  }
  ui->list.selected = ui->list.scroll = 0;
  ctui_wm_feeds_rd_list_build(ui);
  ctui_table_select(&ui->list, 0);
  ui->focus = FOCUS_LIST;
  ctui_wm_feeds_rd_title(ui);
}

void ctui_wm_feeds_rd_fold(FEEDS_UI *ui) {
  if (ui->side.sel >= 0 && ui->side.sel < ui->side.n &&
      ui->side.rows[ui->side.sel].kind == SRC_FOLDER) {
    fold(ui, ui->side.rows[ui->side.sel].folder);
    ctui_wm_feeds_rd_side_build(ui);
  }
}

int ctui_wm_feeds_rd_show(FEEDS_UI *ui, int kind, const char *key) {
  for (int s = 0; s < ui->side.n; s++) {
    if (row_is(ui, &ui->side.rows[s], kind, key)) {
      ctui_wm_feeds_rd_side_select(ui, s);
      ctui_wm_feeds_rd_side_activate(ui);
      return 1;
    }
  }
  return 0;
}

void ctui_wm_feeds_rd_side_free(FEEDS_UI *ui) {
  for (int i = 0; i < ui->side.nclosed; i++) {
    free(ui->side.closed[i]);
  }
  free(ui->side.closed);
  ui->side.closed = NULL;
  ui->side.nclosed = 0;
  free(ui->side.rows);
  ui->side.rows = NULL;
  ui->side.n = 0;
}
