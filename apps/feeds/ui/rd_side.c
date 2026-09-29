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

static char **g_closed; /* folded folders' names */
static int g_nclosed;

static int closed(const char *folder) {
  for (int i = 0; i < g_nclosed; i++) {
    if (!strcmp(g_closed[i], folder)) {
      return 1;
    }
  }
  return 0;
}

static void fold(const char *folder) {
  for (int i = 0; i < g_nclosed; i++) {
    if (!strcmp(g_closed[i], folder)) {
      free(g_closed[i]);
      g_closed[i] = g_closed[--g_nclosed];
      return;
    }
  }
  char **n = realloc(g_closed, (size_t)(g_nclosed + 1) * sizeof *n);
  if (n) {
    g_closed = n;
    if ((g_closed[g_nclosed] = strdup(folder))) {
      g_nclosed++;
    }
  }
}

/* 1 if feed i's folder is folder's first feed (folders listed by it) */
static int first_of_folder(int i) {
  for (int j = 0; j < i; j++) {
    if (!strcmp(g_st.feeds[j].folder, g_st.feeds[i].folder)) {
      return 0;
    }
  }
  return 1;
}

static int row_is(const SROW *r, int kind, const char *key) {
  if (r->kind != kind) {
    return 0;
  }
  if (kind == SRC_FOLDER) {
    return !strcmp(r->folder, key);
  }
  if (kind == SRC_FEED) {
    return !strcmp(g_st.feeds[r->feed].url, key);
  }
  if (kind == SRC_LIST) {
    char k[4096];
    ctui_wm_feeds_rd_list_key(&g_st.lists[r->feed], k, sizeof k);
    return !strcmp(k, key);
  }
  return 1;
}

void ctui_wm_feeds_rd_side_build(void) {
  int kind = SRC_ALL;
  char key[4096] = "";
  if (g_side_sel >= 0 && g_side_sel < g_nside) {
    const SROW *r = &g_side[g_side_sel];
    kind = r->kind;
    if (kind == SRC_FOLDER) {
      snprintf(key, sizeof key, "%s", r->folder);
    } else if (kind == SRC_FEED && r->feed < g_st.n) {
      snprintf(key, sizeof key, "%s", g_st.feeds[r->feed].url);
    } else if (kind == SRC_LIST && r->feed < g_st.nlists) {
      ctui_wm_feeds_rd_list_key(&g_st.lists[r->feed], key, sizeof key);
    }
  }
  SROW *rows = malloc(sizeof *rows * (size_t)(3 + 2 * g_st.n + g_st.nlists));
  if (!rows) {
    return;
  }
  free(g_side);
  g_side = rows;
  g_nside = 0;
  g_side[g_nside++] = (SROW){SRC_ALL, -1, ""};
  g_side[g_nside++] = (SROW){SRC_STAR, -1, ""};
  for (int i = 0; i < g_st.n; i++) {
    if (!g_st.feeds[i].folder[0]) {
      g_side[g_nside++] = (SROW){SRC_FEED, i, ""};
    }
  }
  for (int i = 0; i < g_st.n; i++) {
    const char *fo = g_st.feeds[i].folder;
    if (!fo[0] || !first_of_folder(i)) {
      continue;
    }
    g_side[g_nside++] = (SROW){SRC_FOLDER, -1, fo};
    for (int j = i; !closed(fo) && j < g_st.n; j++) {
      if (!strcmp(g_st.feeds[j].folder, fo)) {
        g_side[g_nside++] = (SROW){SRC_FEED, j, fo};
      }
    }
  }
  /* the services' lists, under a row of their own */
  g_side[g_nside++] = (SROW){SRC_SERVICES, -1, ""};
  for (int i = 0; i < g_st.nlists; i++) {
    g_side[g_nside++] = (SROW){SRC_LIST, i, ""};
  }
  int sel = 0;
  for (int i = 0; i < g_nside; i++) {
    if (row_is(&g_side[i], kind, key)) {
      sel = i;
      break;
    }
  }
  /* a folded feed: its folder */
  for (int i = 0; kind == SRC_FEED && !sel && i < g_nside; i++) {
    int f = ctui_wm_feeds_find(&g_st, key);
    if (f >= 0 && g_side[i].kind == SRC_FOLDER &&
        !strcmp(g_side[i].folder, g_st.feeds[f].folder)) {
      sel = i;
    }
  }
  ctui_wm_feeds_rd_side_select(sel);
}

void ctui_wm_feeds_rd_side_select(int row) {
  g_side_sel = row < 0 ? 0 : row >= g_nside ? g_nside - 1 : row;
  int page = g_side_page > 0 ? g_side_page : 1;
  if (g_side_sel < g_side_top) {
    g_side_top = g_side_sel;
  } else if (g_side_sel >= g_side_top + page) {
    g_side_top = g_side_sel - page + 1;
  }
}

int ctui_wm_feeds_rd_side_unread(const SROW *r) {
  int n = 0;
  if (r->kind == SRC_SERVICES) {
    return 0;
  }
  if (r->kind == SRC_LIST) {
    const CTUI_WM_FEEDS_LIST *l = &g_st.lists[r->feed];
    for (int k = 0; k < l->nm; k++) {
      int f = l->m[k].state == CTUI_WM_FEEDS_DISMISSED
                  ? -1
                  : ctui_wm_feeds_find(&g_st, l->m[k].url);
      n += f >= 0 ? g_st.feeds[f].unread : 0;
    }
    return n;
  }
  for (int i = 0; i < g_st.n; i++) {
    const CTUI_WM_FEEDS_FEED *f = &g_st.feeds[i];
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

int ctui_wm_feeds_rd_side_feed(void) {
  if (g_side_sel < 0 || g_side_sel >= g_nside ||
      g_side[g_side_sel].kind != SRC_FEED) {
    return -1;
  }
  return g_side[g_side_sel].feed;
}

void ctui_wm_feeds_rd_side_activate(void) {
  if (g_side_sel < 0 || g_side_sel >= g_nside) {
    return;
  }
  const SROW *r = &g_side[g_side_sel];
  g_src_kind = r->kind;
  g_src_key[0] = '\0';
  if (r->kind == SRC_FOLDER) {
    snprintf(g_src_key, sizeof g_src_key, "%s", r->folder);
  } else if (r->kind == SRC_LIST) {
    ctui_wm_feeds_rd_list_key(&g_st.lists[r->feed], g_src_key,
                              sizeof g_src_key);
  } else if (r->kind == SRC_FEED) {
    snprintf(g_src_key, sizeof g_src_key, "%s", g_st.feeds[r->feed].url);
    const CTUI_WM_FEEDS_FEED *f = &g_st.feeds[r->feed];
    if (f->gone > 0 && f->gone <= g_st.nlists) {
      char label[512];
      ctui_wm_feeds_list_label(&g_st.lists[f->gone - 1], label, sizeof label);
      ctui_wm_feeds_rd_status(0, "no longer in %s: d removes it", label);
    }
    if (f->err[0]) {
      char when[64] = "";
      long long in = ctui_wm_feeds_due_in(f, (long long)time(NULL));
      if (f->fails > 1 && in > 0) {
        snprintf(when, sizeof when, " \xc2\xb7 failed %d times, next try in %s",
                 f->fails, ctui_wm_feeds_rd_span(in));
      }
      ctui_wm_feeds_rd_status(1, "%s: %s%s", ctui_wm_feeds_label(f), f->err,
                              when);
    }
  }
  if (g_view) {
    ctui_wm_feeds_rd_close();
  }
  g_list.selected = g_list.scroll = 0;
  ctui_wm_feeds_rd_list_build();
  ctui_table_select(&g_list, 0);
  g_focus = FOCUS_LIST;
  ctui_wm_feeds_rd_title();
}

void ctui_wm_feeds_rd_fold(void) {
  if (g_side_sel >= 0 && g_side_sel < g_nside &&
      g_side[g_side_sel].kind == SRC_FOLDER) {
    fold(g_side[g_side_sel].folder);
    ctui_wm_feeds_rd_side_build();
  }
}

int ctui_wm_feeds_rd_show(int kind, const char *key) {
  for (int s = 0; s < g_nside; s++) {
    if (row_is(&g_side[s], kind, key)) {
      ctui_wm_feeds_rd_side_select(s);
      ctui_wm_feeds_rd_side_activate();
      return 1;
    }
  }
  return 0;
}

void ctui_wm_feeds_rd_side_free(void) {
  for (int i = 0; i < g_nclosed; i++) {
    free(g_closed[i]);
  }
  free(g_closed);
  g_closed = NULL;
  g_nclosed = 0;
  free(g_side);
  g_side = NULL;
  g_nside = 0;
}
