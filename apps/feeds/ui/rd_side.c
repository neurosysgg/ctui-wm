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

  char **names =
      realloc(ui->side.closed, (size_t)(ui->side.nclosed + 1) * sizeof *names);
  if (names) {
    ui->side.closed = names;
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

static int row_is(FEEDS_UI *ui, const SROW *side_row, int kind,
                  const char *key) {
  if (side_row->kind != kind) {
    return 0;
  }

  if (kind == SRC_FOLDER) {
    return !strcmp(side_row->folder, key);
  }

  if (kind == SRC_FEED) {
    return !strcmp(ui->st.feeds[side_row->feed].url, key);
  }

  if (kind == SRC_LIST) {
    char list_key[4096];
    ctui_wm_feeds_rd_list_key(&ui->st.lists[side_row->feed], list_key,
                              sizeof list_key);
    return !strcmp(list_key, key);
  }

  return 1;
}

void ctui_wm_feeds_rd_side_build(FEEDS_UI *ui) {
  int kind = SRC_ALL;
  char key[4096] = "";

  if (ui->side.sel >= 0 && ui->side.sel < ui->side.n) {
    const SROW *row = &ui->side.rows[ui->side.sel];
    kind = row->kind;

    if (kind == SRC_FOLDER) {
      snprintf(key, sizeof key, "%s", row->folder);
    }

    else if (kind == SRC_FEED && row->feed < ui->st.n) {
      snprintf(key, sizeof key, "%s", ui->st.feeds[row->feed].url);
    }

    else if (kind == SRC_LIST && row->feed < ui->st.nlists) {
      ctui_wm_feeds_rd_list_key(&ui->st.lists[row->feed], key, sizeof key);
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
    const char *folder = ui->st.feeds[i].folder;
    if (!folder[0] || !first_of_folder(ui, i)) {
      continue;
    }

    ui->side.rows[ui->side.n++] = (SROW){SRC_FOLDER, -1, folder};
    for (int j = i; !closed(ui, folder) && j < ui->st.n; j++) {
      if (!strcmp(ui->st.feeds[j].folder, folder)) {
        ui->side.rows[ui->side.n++] = (SROW){SRC_FEED, j, folder};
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
    int found = ctui_wm_feeds_find(&ui->st, key);
    if (found >= 0 && ui->side.rows[i].kind == SRC_FOLDER &&
        !strcmp(ui->side.rows[i].folder, ui->st.feeds[found].folder)) {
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
  }

  else if (ui->side.sel >= ui->side.top + page) {
    ui->side.top = ui->side.sel - page + 1;
  }
}

int ctui_wm_feeds_rd_side_unread(FEEDS_UI *ui, const SROW *side_row) {
  int count = 0;
  if (side_row->kind == SRC_SERVICES) {
    return 0;
  }

  if (side_row->kind == SRC_LIST) {
    const CTUI_WM_FEEDS_LIST *list = &ui->st.lists[side_row->feed];
    for (int k = 0; k < list->nm; k++) {
      int found = list->m[k].state == CTUI_WM_FEEDS_DISMISSED
                      ? -1
                      : ctui_wm_feeds_find(&ui->st, list->m[k].url);
      count += found >= 0 ? ui->st.feeds[found].unread : 0;
    }

    return count;
  }

  for (int i = 0; i < ui->st.n; i++) {
    const CTUI_WM_FEEDS_FEED *feed = &ui->st.feeds[i];
    if (side_row->kind == SRC_STAR) {
      for (int k = 0; k < feed->nitems; k++) {
        count += (feed->items[k].flags & CTUI_WM_FEEDS_STAR) != 0;
      }
    }

    else if (side_row->kind == SRC_ALL ||
             (side_row->kind == SRC_FOLDER &&
              !strcmp(feed->folder, side_row->folder)) ||
             (side_row->kind == SRC_FEED && side_row->feed == i)) {
      count += feed->unread;
    }
  }

  return count;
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

  const SROW *row = &ui->side.rows[ui->side.sel];
  ui->src_kind = row->kind;
  ui->src_key[0] = '\0';

  if (row->kind == SRC_FOLDER) {
    snprintf(ui->src_key, sizeof ui->src_key, "%s", row->folder);
  }

  else if (row->kind == SRC_LIST) {
    ctui_wm_feeds_rd_list_key(&ui->st.lists[row->feed], ui->src_key,
                              sizeof ui->src_key);
  }

  else if (row->kind == SRC_FEED) {
    snprintf(ui->src_key, sizeof ui->src_key, "%s",
             ui->st.feeds[row->feed].url);
    const CTUI_WM_FEEDS_FEED *feed = &ui->st.feeds[row->feed];

    if (feed->gone > 0 && feed->gone <= ui->st.nlists) {
      char label[512];
      ctui_wm_feeds_list_label(&ui->st.lists[feed->gone - 1], label,
                               sizeof label);
      ctui_wm_feeds_rd_status(ui, 0, "no longer in %s: d removes it", label);
    }

    if (feed->err[0]) {
      char when[64] = "";
      long long in = ctui_wm_feeds_due_in(feed, (long long)time(NULL));

      if (feed->fails > 1 && in > 0) {
        char span[32];
        snprintf(when, sizeof when, " \xc2\xb7 failed %d times, next try in %s",
                 feed->fails, ctui_wm_feeds_rd_span(in, span, sizeof span));
      }

      ctui_wm_feeds_rd_status(ui, 1, "%s: %s%s", ctui_wm_feeds_label(feed),
                              feed->err, when);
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
  for (int side_at = 0; side_at < ui->side.n; side_at++) {
    if (row_is(ui, &ui->side.rows[side_at], kind, key)) {
      ctui_wm_feeds_rd_side_select(ui, side_at);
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
