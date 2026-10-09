/* ctui-git's drawing: the widgets' layouts, the header's page tabs, each
 * page's body, the status line */
#define _GNU_SOURCE

#include "git_internal.h"

#include "look/drawn.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_LANES 24

static const char *const g_page_names[PAGES] = {"Repos", "Log", "Status",
                                                "Branches", "GitHub"};
static const char *const g_sec_names[SECS] = {"Conflicts", "Staged", "Unstaged",
                                              "Untracked"};
static const char *const g_kind_names[CTUI_WM_GIT_R_KINDS] = {
    "Branches", "Remote branches", "Tags", "Stashes"};

/* --- layout --- */

void ctui_wm_git_header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = 1;
}

void ctui_wm_git_body_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 1;
  self->y = 1;
  self->w = comp->cols - 2;
  self->h = comp->rows - 2;
}

void ctui_wm_git_full_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

void ctui_wm_git_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = comp->rows - 1;
  self->w = comp->cols;
  self->h = 1;
}

/* --- rendering --- */

static const unsigned char g_lane_fg[CTUI_WM_GIT_COLORS + 1] = {
    CTUI_COLOR_DEFAULT, CTUI_COLOR_BLUE, CTUI_COLOR_GREEN, CTUI_COLOR_YELLOW,
    CTUI_COLOR_MAGENTA, CTUI_COLOR_CYAN, CTUI_COLOR_RED,
};

static uint32_t glyph_ch(int g) {
  switch (g) {
  case CTUI_WM_GIT_G_VERT:
    return 0x2502; /* │ */
  case CTUI_WM_GIT_G_COMMIT:
    return 0x25cf; /* ● */
  case CTUI_WM_GIT_G_UP_LEFT:
    return 0x256f; /* ╯ */
  case CTUI_WM_GIT_G_UP_RIGHT:
    return 0x2570; /* ╰ */
  case CTUI_WM_GIT_G_DOWN_LEFT:
    return 0x256e; /* ╮ */
  case CTUI_WM_GIT_G_DOWN_RIGHT:
    return 0x256d; /* ╭ */
  case CTUI_WM_GIT_G_TEE_LEFT:
    return 0x2524; /* ┤ */
  case CTUI_WM_GIT_G_TEE_RIGHT:
    return 0x251c; /* ├ */
  case CTUI_WM_GIT_G_CROSS:
    return 0x253c; /* ┼ */
  case CTUI_WM_GIT_G_HORIZ:
    return 0x2500; /* ─ */
  }
  return ' ';
}

void ctui_wm_git_header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  int x = 1;
  /* in the look 95's tabs on the face, else [the shown one] */
  int look = ctui_wm_appshell_bar(self, 0, 0, self->w);
  for (int p = 0; p < PAGES; p++) {
    char tab[32];
    int cur = p == g_page;
    snprintf(tab, sizeof tab, cur && !look ? "[%s]" : " %s ", g_page_names[p]);
    int w = ctui_utf8_width(tab);
    g_page_from[p] = self->x + x;
    if (look && x + w <= self->w &&
        ctui_wm_appshell_sheet_tab(self, 0, x, w, cur)) {
      ctui_widget_puts_cut(self, comp, 0, x, tab, self->w - x, st->fg, st->bg);
    } else {
      ctui_widget_puts_cut(self, comp, 0, x, tab, self->w - x,
                           cur ? st->title_fg : st->dim_fg, st->bg);
    }
    x += w;
    g_page_to[p] = self->x + x;
  }
  char title[1100] = "";
  if (ctui_wm_git_cv_shown()) {
    snprintf(title, sizeof title, " \xe2\x80\xba %s \xe2\x80\xba %.10s",
             g_repo_name, g_cv.hash);
  } else if (g_page == PAGE_GITHUB && g_gh_browse && ctui_wm_git_ghb_path()) {
    snprintf(title, sizeof title, " \xe2\x80\xba %s \xe2\x80\xba %s",
             ctui_wm_git_gh_shown(), ctui_wm_git_ghb_path());
  } else if (g_page == PAGE_GITHUB && ctui_wm_git_gh_shown()) {
    snprintf(title, sizeof title, " \xe2\x80\xba %s \xe2\x80\xba %s",
             g_gh_query, ctui_wm_git_gh_shown());
  } else if (g_page == PAGE_GITHUB && g_gh_query[0]) {
    snprintf(title, sizeof title, " \xe2\x80\xba %s", g_gh_query);
  } else if (g_page == PAGE_LOG && g_repo[0] && g_log_ref[0]) {
    snprintf(title, sizeof title, " \xe2\x80\xba %s \xe2\x80\xba %s",
             g_repo_name, g_log_ref_name);
  } else if (g_page != PAGE_REPOS && g_page != PAGE_GITHUB && g_repo[0]) {
    snprintf(title, sizeof title, " \xe2\x80\xba %s", g_repo_name);
  }
  if (title[0] && x < self->w) {
    ctui_widget_puts_cut(self, comp, 0, x, title, self->w - x, st->title_fg,
                         st->bg);
    x += ctui_utf8_width(title);
  }
  char right[400];
  if (g_page == PAGE_GITHUB) {
    ctui_wm_git_gh_right(right, sizeof right);
  } else if (g_page == PAGE_REPOS) {
    int busy = 0;
    for (int i = 0; i < g_repo_count; i++) {
      busy += g_repos[i].state == 0 || g_repos[i].state == 1;
    }
    int subs = g_repo_count - g_top_count;
    char sub[48] = "";
    if (subs) {
      snprintf(sub, sizeof sub, " + %d submodule%s", subs,
               subs == 1 ? "" : "s");
    }
    snprintf(right, sizeof right, "%d repo%s%s%s", g_top_count,
             g_top_count == 1 ? "" : "s", sub,
             busy ? " \xc2\xb7 reading…" : "");
  } else if (g_page == PAGE_STATUS) {
    const CTUI_WM_GIT_SUMMARY *u = &g_st_sum;
    char sync[48] = "";
    if (u->ahead || u->behind) {
      snprintf(sync, sizeof sync, " \xe2\x86\x91%d \xe2\x86\x93%d", u->ahead,
               u->behind);
    }
    snprintf(right, sizeof right, "%s%s%s \xc2\xb7 %d staged, %d not, %d new%s",
             g_op_running ? "working… " : "", u->branch, sync, u->staged,
             u->unstaged, u->untracked,
             u->conflicts ? " \xc2\xb7 conflicts" : "");
    if (ctui_wm_git_mem_shown()) {
      snprintf(right, sizeof right, "not checked out");
    } else if (!g_st_loaded) {
      snprintf(right, sizeof right, "reading…");
    }
  } else if (g_page == PAGE_BRANCHES) {
    int n[CTUI_WM_GIT_R_KINDS] = {0};
    for (int i = 0; i < g_ref_count; i++) {
      n[g_refs[i].kind]++;
    }
    snprintf(right, sizeof right, "%s%d branch%s, %d tag%s, %d stash%s",
             g_op_running ? "working… " : "", n[0], n[0] == 1 ? "" : "es", n[2],
             n[2] == 1 ? "" : "s", n[3], n[3] == 1 ? "" : "es");
    if (!g_br_loaded) {
      snprintf(right, sizeof right, "reading…");
    }
  } else if (ctui_wm_git_cv_shown()) {
    snprintf(right, sizeof right, "%d file%s", g_cv.file_count,
             g_cv.file_count == 1 ? "" : "s");
  } else {
    snprintf(right, sizeof right, "%s%s%s%d%s commit%s",
             g_filter[0] ? "filter: " : "", g_filter,
             g_filter[0] ? " \xc2\xb7 "
             : g_log_all ? "all \xc2\xb7 "
                         : "",
             g_row_count, g_log_running ? "+" : "",
             g_row_count == 1 ? "" : "s");
  }
  int rw = ctui_utf8_width(right);
  if (self->w > rw + x + 2) {
    ctui_widget_puts(self, comp, 0, self->w - rw - 1, right, st->dim_fg,
                     st->bg);
  }
}

/* in a look, a repo with submodules: its indent and the expander */
int ctui_wm_git_repo_cell_icon(void *ctx, int row, int col, CTUI_WIDGET *self,
                               CTUI_COMPOSITOR *comp, int line, int x, int w,
                               const CTUI_CELL *pen) {
  (void)ctx;
  const REPO *r = &g_repos[g_vis[row]];
  int in = 2 * r->level;
  if (col != 0 || !r->kids || !ctui_drawn_on() || w < in + 2) {
    return 0;
  }
  ctui_wm_appshell_picto(self, comp, line, x + in, 2, CTUI_LOOK_PICTO_EXPANDER,
                         r->open, 1, 0, -1,
                         r->open ? "\xe2\x96\xbe" : "\xe2\x96\xb8",
                         pen->fg, pen->bg);
  return in + 2;
}

const char *ctui_wm_git_repo_cell(void *ctx, int row, int col, char *scratch,
                                  size_t cap) {
  (void)ctx;
  const REPO *r = &g_repos[g_vis[row]];
  switch (col) {
  case 0:
    if (r->kids && ctui_drawn_on()) {
      return r->name + r->leaf; /* the rest is the cell_icon's */
    }
    /* the tree: two columns a level, ▸/▾ where there are submodules */
    snprintf(scratch, cap, "%*s%s%s", 2 * r->level, "",
             !r->kids  ? "  "
             : r->open ? "\xe2\x96\xbe "
                       : "\xe2\x96\xb8 ",
             r->name + r->leaf);
    return scratch;
  case 1:
    return r->state == 2 ? r->sum.branch : "";
  case 2:
    if (r->state == -1) {
      return r->err;
    }
    if (r->state != 2) {
      return "…";
    }
    if (r->sum.conflicts) {
      snprintf(scratch, cap, "%d conflict%s", r->sum.conflicts,
               r->sum.conflicts == 1 ? "" : "s");
      return scratch;
    }
    if (!r->sum.staged && !r->sum.unstaged && !r->sum.untracked) {
      return "clean";
    }
    scratch[0] = '\0';
    if (r->sum.staged) {
      snprintf(scratch, cap, "+%d ", r->sum.staged);
    }
    if (r->sum.unstaged) {
      size_t l = strlen(scratch);
      snprintf(scratch + l, cap - l, "~%d ", r->sum.unstaged);
    }
    if (r->sum.untracked) {
      size_t l = strlen(scratch);
      snprintf(scratch + l, cap - l, "?%d", r->sum.untracked);
    }
    return scratch;
  case 3:
    if (r->state != 2 || !r->sum.upstream) {
      return r->state == 2 ? "-" : "";
    }
    if (!r->sum.ahead && !r->sum.behind) {
      return "=";
    }
    scratch[0] = '\0';
    if (r->sum.ahead) {
      snprintf(scratch, cap, "\xe2\x86\x91%d ", r->sum.ahead);
    }
    if (r->sum.behind) {
      size_t l = strlen(scratch);
      snprintf(scratch + l, cap - l, "\xe2\x86\x93%d", r->sum.behind);
    }
    return scratch;
  case 4:
    if (r->state != 2 || !r->last) {
      return "";
    }
    ctui_wm_git_age(r->last, time(NULL), scratch, cap);
    return scratch;
  }
  return "";
}

unsigned char ctui_wm_git_repo_fg(void *ctx, int row) {
  (void)ctx;
  const REPO *r = &g_repos[g_vis[row]];
  if (r->state == -1 || r->sum.conflicts) {
    return CTUI_COLOR_RED;
  }
  if (r->state == 2 && (r->sum.staged || r->sum.unstaged)) {
    return CTUI_COLOR_YELLOW;
  }
  return 0;
}

static void when_short(long long t, char *out, size_t cap) {
  time_t tt = (time_t)t, now = time(NULL);
  struct tm tm, tn;
  localtime_r(&tt, &tm);
  localtime_r(&now, &tn);
  const char *fmt = tm.tm_year == tn.tm_year && tm.tm_yday == tn.tm_yday
                        ? "%H:%M"
                    : tm.tm_year == tn.tm_year ? "%b %d"
                                               : "%Y-%m-%d";
  if (!strftime(out, cap, fmt, &tm)) {
    snprintf(out, cap, "?");
  }
}

static int ref_fg(int kind) {
  switch (kind) {
  case CTUI_WM_GIT_REF_HEAD:
  case CTUI_WM_GIT_REF_CURRENT:
    return CTUI_COLOR_CYAN;
  case CTUI_WM_GIT_REF_BRANCH:
    return CTUI_COLOR_GREEN;
  case CTUI_WM_GIT_REF_REMOTE:
    return CTUI_COLOR_RED;
  case CTUI_WM_GIT_REF_TAG:
    return CTUI_COLOR_YELLOW;
  }
  return CTUI_COLOR_MAGENTA;
}

static void log_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (!g_repo[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         "No repo open: pick one on the Repos page (Tab).",
                         self->w, st->dim_fg, st->bg);
    return;
  }
  if (g_log_err[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0, g_log_err, self->w, st->error_fg,
                         st->bg);
    return;
  }
  if (!g_row_count) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         g_log_running ? "reading…" : "no commits", self->w,
                         st->dim_fg, st->bg);
    return;
  }
  CTUI_TABLE *t = &g_log_table;
  t->page = self->h;
  t->count = g_row_count;
  ctui_table_select(t, t->selected);
  int lanes = 0;
  for (int r = 0; r < self->h && t->scroll + r < g_row_count; r++) {
    int n = g_rows[t->scroll + r].ncells;
    lanes = n > lanes ? n : lanes;
  }
  lanes = lanes > MAX_LANES ? MAX_LANES : lanes;
  int gw = lanes * 2;
  int date_w = 10, author_w = self->w >= 90 ? 16 : 0;
  int right_w = date_w + 1 + (author_w ? author_w + 1 : 0);
  for (int r = 0; r < self->h && t->scroll + r < g_row_count; r++) {
    const ROW *row = &g_rows[t->scroll + r];
    int sel = t->scroll + r == t->selected;
    unsigned char bg = sel ? st->sel_bg : st->bg;
    unsigned char fg = sel ? st->sel_fg : st->fg;
    if (sel) {
      for (int c = 0; c < self->w; c++) {
        ctui_widget_putc(self, comp, r, c, ' ', fg, bg);
      }
    }
    int x = 0;
    int is_head = 0;
    const char *rp = row->c.refs;
    char name[256];
    int kind;
    while ((kind = ctui_wm_git_ref_next(&rp, name, sizeof name))) {
      is_head |=
          kind == CTUI_WM_GIT_REF_HEAD || kind == CTUI_WM_GIT_REF_CURRENT;
    }
    if (!row->ncells) {
      ctui_widget_putc(self, comp, r, 0, is_head ? 0x25c9 : 0x25cf, fg, bg);
      x = 2;
    }
    for (int i = 0; i < row->ncells && i < lanes && x + 1 < self->w; i++) {
      const CTUI_WM_GIT_GCELL *c = &row->cells[i];
      uint32_t ch = glyph_ch(c->glyph);
      if (c->glyph == CTUI_WM_GIT_G_COMMIT && is_head) {
        ch = 0x25c9; /* ◉ */
      }
      ctui_widget_putc(
          self, comp, r, x, ch,
          c->glyph == CTUI_WM_GIT_G_COMMIT && sel ? fg : g_lane_fg[c->color],
          bg);
      if (c->fill) {
        ctui_widget_putc(self, comp, r, x + 1, 0x2500, g_lane_fg[c->fill_color],
                         bg);
      }
      x += 2;
    }
    x = (row->ncells ? gw : 2) + 1;
    int text_end = self->w - right_w;
    rp = row->c.refs;
    while ((kind = ctui_wm_git_ref_next(&rp, name, sizeof name)) &&
           x < text_end - 4) {
      char chip[300];
      snprintf(chip, sizeof chip, kind == CTUI_WM_GIT_REF_TAG ? "<%s>" : "[%s]",
               name);
      x += ctui_widget_puts_cut(self, comp, r, x, chip, text_end - x,
                                ref_fg(kind), bg);
      x++;
    }
    if (x < text_end) {
      ctui_widget_puts_cut(self, comp, r, x, row->c.subject, text_end - x, fg,
                           bg);
    }
    unsigned char dim = sel ? st->sel_fg : st->dim_fg;
    int rx = self->w - right_w + 1;
    if (author_w && rx > 0) {
      ctui_widget_puts_cut(self, comp, r, rx, row->c.author, author_w, dim, bg);
      rx += author_w + 1;
    }
    char date[32];
    when_short(row->c.time, date, sizeof date);
    if (rx > 0) {
      ctui_widget_puts_cut(self, comp, r, rx, date, date_w, dim, bg);
    }
  }
}

/* where text_run() draws: w columns from column x0 of the widget */
typedef struct {
  int x0, w;
} AREA;

/* draws s (n bytes) at virtual column *vcol, the view shifted left by
 * skip columns: tabs to the next multiple of 8, control bytes as '?' */
static void text_run(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, AREA a, int row,
                     const char *s, int n, int *vcol, int skip,
                     unsigned char fg, unsigned char bg) {
  const char *end = s + n;
  while (s < end) {
    /* one glyph (grapheme cluster) at a time; control characters are
     * clusters of their own */
    uint32_t first, cp;
    int w;
    ctui_utf8_decode(s, &first);
    size_t used = ctui_utf8_cluster(s, (size_t)(end - s), &cp, &w);
    if (used == 0 || s + used > end) {
      used = 1;
      first = cp = '?';
      w = 1;
    }
    s += used;
    if (first == '\t') {
      w = 8 - *vcol % 8;
      for (int k = 0; k < w; k++) {
        int x = *vcol + k - skip;
        if (x >= 0 && x < a.w) {
          ctui_widget_putc(self, comp, row, a.x0 + x, ' ', fg, bg);
        }
      }
      *vcol += w;
      continue;
    }
    if (first < 0x20 || first == 0x7f) {
      cp = '?';
      w = 1;
    }
    if (w <= 0) {
      continue;
    }
    int x = *vcol - skip;
    if (x >= 0 && x + w <= a.w) {
      ctui_widget_putc(self, comp, row, a.x0 + x, cp, fg, bg);
    }
    *vcol += w;
    if (*vcol - skip >= a.w) {
      return;
    }
  }
}

static unsigned char stat_fg(char s) {
  switch (s) {
  case 'A':
    return CTUI_COLOR_GREEN;
  case 'D':
    return CTUI_COLOR_RED;
  case 'R':
    return CTUI_COLOR_CYAN;
  case 'B':
    return CTUI_COLOR_MAGENTA;
  }
  return CTUI_COLOR_YELLOW;
}

/* line li of v at row r, shifted left by skip columns, on bg; stat0: the
 * first line of v's list of files (-1: none) */
static void view_line(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, AREA a, int r,
                      const CTUI_WM_GIT_VIEW *v, int li, int stat0, int skip,
                      unsigned char bg) {
  const CTUI_STYLE *st = &g_sh.style;
  const CTUI_WM_GIT_LINE *l = &v->lines[li];
  const char *s = v->text.s + l->start;
  int vcol = 0;
  unsigned char fg = st->fg;
  switch (l->kind) {
  case CTUI_WM_GIT_L_TITLE:
    fg = li == 0 ? CTUI_COLOR_YELLOW : st->title_fg;
    break;
  case CTUI_WM_GIT_L_META:
  case CTUI_WM_GIT_L_NOTE:
    fg = st->dim_fg;
    break;
  case CTUI_WM_GIT_L_FILE:
    fg = !strncmp(s, "diff --git", 10) ? st->title_fg : st->dim_fg;
    break;
  case CTUI_WM_GIT_L_HUNK:
    fg = CTUI_COLOR_CYAN;
    break;
  case CTUI_WM_GIT_L_ADD:
    fg = CTUI_COLOR_GREEN;
    break;
  case CTUI_WM_GIT_L_DEL:
    fg = CTUI_COLOR_RED;
    break;
  case CTUI_WM_GIT_L_STAT: {
    int fi = stat0 >= 0 ? li - stat0 : -1;
    if (fi >= 0 && fi < v->file_count) {
      const CTUI_WM_GIT_FILE *f = &v->files[fi];
      /* " X path  +a -d": the letter, the path, the counts */
      text_run(self, comp, a, r, s, 2, &vcol, skip, fg, bg);
      text_run(self, comp, a, r, s + 2, 1, &vcol, skip, stat_fg(f->status), bg);
      const char *counts = strstr(s + 3, "  +");
      int pn =
          counts && counts < s + l->len ? (int)(counts - s) - 3 : l->len - 3;
      text_run(self, comp, a, r, s + 3, pn, &vcol, skip, fg, bg);
      if (counts && counts < s + l->len) {
        const char *minus = strstr(counts, " -");
        int an = minus ? (int)(minus - counts) : l->len - (int)(counts - s);
        text_run(self, comp, a, r, counts, an, &vcol, skip, CTUI_COLOR_GREEN,
                 bg);
        if (minus) {
          text_run(self, comp, a, r, minus, l->len - (int)(minus - s), &vcol,
                   skip, CTUI_COLOR_RED, bg);
        }
      }
      return;
    }
    break;
  }
  }
  if (l->hl_from >= 0 && l->hl_to >= l->hl_from) {
    text_run(self, comp, a, r, s, l->hl_from, &vcol, skip, fg, bg);
    text_run(self, comp, a, r, s + l->hl_from, l->hl_to - l->hl_from, &vcol,
             skip, CTUI_COLOR_BLACK, fg);
    text_run(self, comp, a, r, s + l->hl_to, l->len - l->hl_to, &vcol, skip, fg,
             bg);
  } else {
    text_run(self, comp, a, r, s, l->len, &vcol, skip, fg, bg);
  }
}

static void commit_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  g_cv_page = self->h;
  if (g_cv_err[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0, g_cv_err, self->w, st->error_fg,
                         st->bg);
    return;
  }
  if (g_cv_loading) {
    ctui_widget_puts_cut(self, comp, 1, 0, "reading…", self->w, st->dim_fg,
                         st->bg);
    return;
  }
  ctui_wm_git_cv_scroll(g_cv_top);
  for (int r = 0; r < self->h && g_cv_top + r < g_cv.line_count; r++) {
    view_line(self, comp, (AREA){0, self->w}, r, &g_cv, g_cv_top + r,
              g_cv_stat0, g_cv_hscroll, st->bg);
  }
}

static unsigned char letter_fg(char c) {
  switch (c) {
  case 'A':
    return CTUI_COLOR_GREEN;
  case 'D':
    return CTUI_COLOR_RED;
  case 'R':
  case 'C':
    return CTUI_COLOR_CYAN;
  case 'T':
    return CTUI_COLOR_MAGENTA;
  case 'U':
    return CTUI_COLOR_RED;
  case '?':
    return g_sh.style.dim_fg;
  }
  return CTUI_COLOR_YELLOW;
}

/* the list's width beside the diff */
int ctui_wm_git_st_list_w(int w) {
  int lw = w >= 120 ? 44 : w / 3;
  return lw < 20 ? (w < 20 ? w : 20) : lw;
}

static void st_list_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  g_st_page = self->h;
  if (!g_srow_count) {
    ctui_widget_puts_cut(self, comp, 1, 1,
                         g_st_loading ? "reading…" : "Nothing to commit.",
                         self->w - 1, st->dim_fg, st->bg);
    return;
  }
  if (g_st_sel < g_st_scroll) {
    g_st_scroll = g_st_sel;
  } else if (g_st_sel >= g_st_scroll + self->h) {
    g_st_scroll = g_st_sel - self->h + 1;
  }
  if (g_st_sel > 0 && g_st_sel - 1 < g_st_scroll && g_st_scroll > 0 &&
      g_srows[g_st_sel - 1].entry < 0) {
    g_st_scroll--; /* its section's title stays in sight */
  }
  for (int r = 0; r < self->h && g_st_scroll + r < g_srow_count; r++) {
    int row = g_st_scroll + r;
    const SROW *sr = &g_srows[row];
    if (sr->entry < 0) {
      char t[64];
      int count = 0;
      for (int k = row + 1; k < g_srow_count && g_srows[k].entry >= 0; k++) {
        count++;
      }
      snprintf(t, sizeof t, "%s (%d)", g_sec_names[sr->sec], count);
      ctui_widget_puts_cut(
          self, comp, r, 0, t, self->w,
          sr->sec == SEC_CONFLICT ? st->error_fg : st->title_fg, st->bg);
      continue;
    }
    const CTUI_WM_GIT_ENTRY *e = &g_ents[sr->entry];
    int sel = row == g_st_sel;
    unsigned char bg = sel ? (g_st_focus ? st->dim_fg : st->sel_bg) : st->bg;
    unsigned char fg = sel ? st->sel_fg : st->fg;
    if (sel) {
      for (int c = 0; c < self->w; c++) {
        ctui_widget_putc(self, comp, r, c, ' ', fg, bg);
      }
    }
    char letter = ctui_wm_git_st_letter(e, sr->sec);
    ctui_widget_putc(self, comp, r, 1, (unsigned char)letter,
                     sel ? fg : letter_fg(letter), bg);
    char name[8300];
    if (sr->sec == SEC_STAGED && e->orig) {
      snprintf(name, sizeof name, "%s \xe2\x86\x92 %s", e->orig, e->path);
    } else {
      snprintf(name, sizeof name, "%s", e->path);
    }
    /* a long path shows its end: the file's name */
    int nw = ctui_utf8_width(name), room = self->w - 3;
    const char *show = name;
    while (nw > room && *show) {
      int used = ctui_utf8_decode(show, &(uint32_t){0});
      show += used > 0 ? used : 1;
      nw = ctui_utf8_width(show) + 1;
    }
    if (show != name) {
      ctui_widget_puts_cut(self, comp, r, 3, "…", 1, st->dim_fg, bg);
      ctui_widget_puts_cut(self, comp, r, 4, show, room - 1, fg, bg);
    } else {
      ctui_widget_puts_cut(self, comp, r, 3, name, room, fg, bg);
    }
  }
}

static void dv_scroll_to_cursor(void) {
  int page = g_dv_page > 0 ? g_dv_page : 1;
  if (g_dv_cur < g_dv_top) {
    g_dv_top = g_dv_cur;
  } else if (g_dv_cur >= g_dv_top + page) {
    g_dv_top = g_dv_cur - page + 1;
  }
  int max = g_dv.line_count - page;
  g_dv_top = g_dv_top > max ? max : g_dv_top;
  g_dv_top = g_dv_top < 0 ? 0 : g_dv_top;
}

static void st_diff_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, AREA a) {
  const CTUI_STYLE *st = &g_sh.style;
  g_dv_page = self->h;
  const char *note = g_dv_err[0]    ? g_dv_err
                     : g_dv_loading ? "reading…"
                     : !g_dv.line_count && g_dv_path[0]
                         ? "No changes to show (a mode change, or an empty "
                           "file)."
                         : NULL;
  if (note || !g_dv.line_count) {
    ctui_widget_puts_cut(self, comp, 1, a.x0 + 1, note ? note : "", a.w - 1,
                         g_dv_err[0] ? st->error_fg : st->dim_fg, st->bg);
    return;
  }
  dv_scroll_to_cursor();
  int hf = -1, ht = -1;
  if (g_dv_sec != SEC_CONFLICT &&
      ctui_wm_git_hunk_at(&g_dv, g_dv_cur, &hf, &ht) != 0) {
    hf = ht = -1;
  }
  /* a gutter marks the hunk space acts on, the text right of it */
  AREA t = {a.x0 + 1, a.w - 1};
  for (int r = 0; r < self->h && g_dv_top + r < g_dv.line_count; r++) {
    int li = g_dv_top + r;
    unsigned char bg = li == g_dv_cur && g_st_focus ? st->sel_bg : st->bg;
    if (li >= hf && li < ht) {
      ctui_widget_putc(self, comp, r, a.x0, 0x258e, /* ▎ */
                       g_st_focus ? CTUI_COLOR_CYAN : st->dim_fg, st->bg);
    }
    if (bg != st->bg) {
      for (int c = 0; c < t.w; c++) {
        ctui_widget_putc(self, comp, r, t.x0 + c, ' ', st->fg, bg);
      }
    }
    view_line(self, comp, t, r, &g_dv, li, -1, g_dv_hscroll, bg);
  }
}

static unsigned char kind_fg(int kind) {
  return kind == CTUI_WM_GIT_R_LOCAL    ? CTUI_COLOR_GREEN
         : kind == CTUI_WM_GIT_R_REMOTE ? CTUI_COLOR_RED
         : kind == CTUI_WM_GIT_R_TAG    ? CTUI_COLOR_YELLOW
                                        : CTUI_COLOR_MAGENTA;
}

/* "ahead 2, behind 1" as "↑2 ↓1"; "gone" as is */
static void track_short(const char *t, char *out, size_t cap) {
  int a = 0, b = 0;
  const char *pa = strstr(t, "ahead "), *pb = strstr(t, "behind ");
  if (pa) {
    a = atoi(pa + 6);
  }
  if (pb) {
    b = atoi(pb + 7);
  }
  if (!strcmp(t, "gone")) {
    snprintf(out, cap, "gone");
  } else if (a && b) {
    snprintf(out, cap, "\xe2\x86\x91%d \xe2\x86\x93%d", a, b);
  } else if (a || b) {
    snprintf(out, cap, "%s%d", a ? "\xe2\x86\x91" : "\xe2\x86\x93", a ? a : b);
  } else {
    snprintf(out, cap, "%s", "");
  }
}

static void branches_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  g_br_page = self->h;
  if (!g_repo[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         "No repo open: pick one on the Repos page (Tab).",
                         self->w, st->dim_fg, st->bg);
    return;
  }
  if (g_br_err[0] || !g_brow_count) {
    ctui_widget_puts_cut(self, comp, 1, 1,
                         g_br_err[0]   ? g_br_err
                         : g_br_loaded ? "No branches yet (no commits)."
                                       : "reading…",
                         self->w - 1, g_br_err[0] ? st->error_fg : st->dim_fg,
                         st->bg);
    return;
  }
  if (g_br_sel < g_br_scroll) {
    g_br_scroll = g_br_sel;
  } else if (g_br_sel >= g_br_scroll + self->h) {
    g_br_scroll = g_br_sel - self->h + 1;
  }
  if (g_br_sel > 0 && g_br_sel - 1 < g_br_scroll && g_br_scroll > 0 &&
      g_brows[g_br_sel - 1].entry < 0) {
    g_br_scroll--;
  }
  /* the name column as wide as the longest shown, within reason */
  int name_w = 8;
  for (int i = 0; i < g_ref_count; i++) {
    int w = ctui_utf8_width(g_refs[i].name);
    name_w = w > name_w ? w : name_w;
  }
  int max_name = self->w / 3 > 12 ? self->w / 3 : 12;
  name_w = name_w > max_name ? max_name : name_w;
  int up_w = self->w >= 100 ? 24 : 0, age_w = 6;
  for (int r = 0; r < self->h && g_br_scroll + r < g_brow_count; r++) {
    int row = g_br_scroll + r;
    const SROW *sr = &g_brows[row];
    if (sr->entry < 0) {
      char t[64];
      int count = 0;
      for (int k = row + 1; k < g_brow_count && g_brows[k].entry >= 0; k++) {
        count++;
      }
      snprintf(t, sizeof t, "%s (%d)", g_kind_names[sr->sec], count);
      ctui_widget_puts_cut(self, comp, r, 0, t, self->w, st->title_fg, st->bg);
      continue;
    }
    const CTUI_WM_GIT_REF *f = &g_refs[sr->entry];
    int sel = row == g_br_sel;
    unsigned char bg = sel ? st->sel_bg : st->bg;
    unsigned char fg = sel ? st->sel_fg : st->fg;
    unsigned char dim = sel ? st->sel_fg : st->dim_fg;
    if (sel) {
      for (int c = 0; c < self->w; c++) {
        ctui_widget_putc(self, comp, r, c, ' ', fg, bg);
      }
    }
    int x = 1;
    ctui_widget_putc(self, comp, r, x, f->head ? 0x25c9 : ' ', /* ◉ */
                     sel ? fg : CTUI_COLOR_CYAN, bg);
    x += 2;
    ctui_widget_puts_cut(self, comp, r, x, f->name, name_w,
                         sel       ? fg
                         : f->head ? CTUI_COLOR_CYAN
                                   : kind_fg(f->kind),
                         bg);
    x += name_w + 2;
    if (up_w && x + up_w < self->w) {
      char up[300], tr[64];
      track_short(f->track, tr, sizeof tr);
      snprintf(up, sizeof up, "%s%s%s", f->upstream, tr[0] ? " " : "", tr);
      ctui_widget_puts_cut(self, comp, r, x, up, up_w, dim, bg);
      x += up_w + 1;
    }
    int end = self->w - age_w - 1;
    if (x < end) {
      ctui_widget_puts_cut(self, comp, r, x, f->subject, end - x, fg, bg);
    }
    char age[16];
    ctui_wm_git_age(f->time, time(NULL), age, sizeof age);
    if (end > 0) {
      ctui_widget_puts_cut(self, comp, r, self->w - age_w, age, age_w, dim, bg);
    }
  }
}

static void status_page_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (!g_repo[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         "No repo open: pick one on the Repos page (Tab).",
                         self->w, st->dim_fg, st->bg);
    return;
  }
  if (ctui_wm_git_mem_shown()) {
    ctui_widget_puts_cut(self, comp, 1, 1,
                         "A clone in memory: nothing is checked out, so "
                         "there's nothing to stage.",
                         self->w - 1, st->dim_fg, st->bg);
    ctui_widget_puts_cut(self, comp, 2, 1,
                         "K keeps it as a real clone (checked out).",
                         self->w - 1, st->dim_fg, st->bg);
    return;
  }
  if (g_st_err[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0, g_st_err, self->w, st->error_fg,
                         st->bg);
    return;
  }
  int lw = ctui_wm_git_st_list_w(self->w);
  CTUI_WIDGET l = *self; /* narrower: its buffer is still self's */
  l.w = lw;
  st_list_render(&l, comp);
  if (!ctui_wm_appshell_splitter(self, comp, 0, lw, self->h, st->bg)) {
    for (int r = 0; r < self->h; r++) {
      ctui_widget_putc(self, comp, r, lw, 0x2502, st->dim_fg, st->bg);
    }
  }
  if (self->w - lw - 1 > 2) {
    st_diff_render(self, comp, (AREA){lw + 1, self->w - lw - 1});
  }
}

static void repos_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (!g_repo_count) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         "No repos found: the config's \"git\": {\"scan\": "
                         "[dirs]} says where to look (docs/git.md).",
                         self->w, st->dim_fg, st->bg);
    return;
  }
  CTUI_WIDGET t = *self;
  t.widget_data = &g_repo_table;
  ctui_table_render(&t, comp);
}

void ctui_wm_git_body_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (g_page != PAGE_GITHUB) {
    ctui_wm_git_web_hide();
  }
  if (g_page == PAGE_REPOS) {
    repos_render(self, comp);
  } else if (g_page == PAGE_GITHUB) {
    ctui_wm_git_gh_render(self, comp);
  } else if (ctui_wm_git_cv_shown()) {
    commit_render(self, comp);
  } else if (g_page == PAGE_STATUS) {
    status_page_render(self, comp);
  } else if (g_page == PAGE_BRANCHES) {
    branches_render(self, comp);
  } else {
    log_render(self, comp);
  }
}

void ctui_wm_git_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  const CTUI_STYLE *st = &g_sh.style;
  const char *text = g_status;
  int busy = !text[0] && ctui_wm_git_mem_line();
  if (busy) {
    text = ctui_wm_git_mem_line();
  } else if (!text[0] && ctui_wm_git_mem_shown() && !ctui_wm_git_cv_shown() &&
             g_page != PAGE_REPOS && g_page != PAGE_GITHUB) {
    text = g_page == PAGE_STATUS
               ? "K keep as a clone \xc2\xb7 Tab page \xc2\xb7 q quit"
           : g_page == PAGE_BRANCHES
               ? "Enter/l log \xc2\xb7 K keep as a clone \xc2\xb7 r read "
                 "again \xc2\xb7 Tab page \xc2\xb7 q quit"
               : "Enter commit \xc2\xb7 / filter \xc2\xb7 a all branches "
                 "\xc2\xb7 y copy hash \xc2\xb7 K keep as a clone \xc2\xb7 "
                 "Tab page \xc2\xb7 q quit";
  } else if (!text[0]) {
    text =
        g_page == PAGE_GITHUB ? ctui_wm_git_gh_hint()
        : g_page == PAGE_REPOS
            ? "Enter log \xc2\xb7 r read again \xc2\xb7 Tab page \xc2\xb7 "
              "q quit"
        : g_page == PAGE_STATUS && g_st_focus
            ? "space stage/unstage hunk \xc2\xb7 d discard hunk \xc2\xb7 "
              "[ ] hunk \xc2\xb7 \xe2\x86\x90\xe2\x86\x92 sideways "
              "\xc2\xb7 Esc files"
        : g_page == PAGE_STATUS
            ? "space stage/unstage \xc2\xb7 Enter diff \xc2\xb7 d discard "
              "\xc2\xb7 a/u all \xc2\xb7 c commit \xc2\xb7 C/A in editor "
              "\xc2\xb7 Tab page"
        : g_page == PAGE_BRANCHES && !ctui_wm_git_cv_shown()
            ? "Enter switch \xc2\xb7 l log \xc2\xb7 n new branch \xc2\xb7 t tag "
              "\xc2\xb7 R rename \xc2\xb7 d delete \xc2\xb7 s stash \xc2\xb7 a/p "
              "apply/pop \xc2\xb7 Tab page"
        : ctui_wm_git_cv_shown()
            ? "\xe2\x86\x91\xe2\x86\x93 scroll \xc2\xb7 [ ] file \xc2\xb7 "
              "\xe2\x86\x90\xe2\x86\x92 sideways \xc2\xb7 y copy hash "
              "\xc2\xb7 Esc back \xc2\xb7 q quit"
            : "Enter commit \xc2\xb7 / filter \xc2\xb7 a all branches "
              "\xc2\xb7 y copy hash \xc2\xb7 r read again \xc2\xb7 Tab "
              "page \xc2\xb7 q quit";
  }
  ctui_widget_puts_cut(self, comp, 0, 1, text, self->w - 2,
                       g_status[0] || busy
                           ? g_status_error && !busy ? st->error_fg : st->fg
                           : st->dim_fg,
                       st->bg);
}

void ctui_wm_git_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (g_dlg.open) {
    ctui_dialog_render(self, comp);
  }
}
