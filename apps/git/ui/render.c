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

static uint32_t glyph_ch(int glyph) {
  switch (glyph) {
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
  GIT_UI *ui = self->widget_data;
  const CTUI_STYLE *style = &ui->sh.style;
  int x = 1;
  /* in the look 95's tabs on the face, else [the shown one] */
  int look = ctui_wm_appshell_bar(self, 0, 0, self->w);

  for (int part_at = 0; part_at < PAGES; part_at++) {
    char tab[32];
    int cur = part_at == ui->page;
    snprintf(tab, sizeof tab, cur && !look ? "[%s]" : " %s ",
             g_page_names[part_at]);
    int w = ctui_utf8_width(tab);

    ui->page_from[part_at] = self->x + x;
    if (look && x + w <= self->w &&
        ctui_wm_appshell_sheet_tab(self, 0, x, w, cur,
                                   ui->page_hover == part_at + 1)) {
      ctui_widget_puts_cut(self, comp, 0, x, tab, self->w - x, style->fg,
                           style->bg);
    }

    else {
      ctui_widget_puts_cut(self, comp, 0, x, tab, self->w - x,
                           cur ? style->title_fg : style->dim_fg, style->bg);
    }

    x += w;
    ui->page_to[part_at] = self->x + x;
  }

  char title[1100] = "";
  if (ctui_wm_git_cv_shown(ui)) {
    snprintf(title, sizeof title, " \xe2\x80\xba %s \xe2\x80\xba %.10s",
             ui->repo_name, ui->cv.hash);
  }

  else if (ui->page == PAGE_GITHUB && ui->gh_browse &&
           ctui_wm_git_ghb_path(ui)) {
    snprintf(title, sizeof title, " \xe2\x80\xba %s \xe2\x80\xba %s",
             ctui_wm_git_gh_shown(ui), ctui_wm_git_ghb_path(ui));
  }

  else if (ui->page == PAGE_GITHUB && ctui_wm_git_gh_shown(ui)) {
    snprintf(title, sizeof title, " \xe2\x80\xba %s \xe2\x80\xba %s",
             ui->gh_query, ctui_wm_git_gh_shown(ui));
  }

  else if (ui->page == PAGE_GITHUB && ui->gh_query[0]) {
    snprintf(title, sizeof title, " \xe2\x80\xba %s", ui->gh_query);
  }

  else if (ui->page == PAGE_LOG && ui->repo[0] && ui->log_ref[0]) {
    snprintf(title, sizeof title, " \xe2\x80\xba %s \xe2\x80\xba %s",
             ui->repo_name, ui->log_ref_name);
  }

  else if (ui->page != PAGE_REPOS && ui->page != PAGE_GITHUB && ui->repo[0]) {
    snprintf(title, sizeof title, " \xe2\x80\xba %s", ui->repo_name);
  }

  if (title[0] && x < self->w) {
    ctui_widget_puts_cut(self, comp, 0, x, title, self->w - x, style->title_fg,
                         style->bg);
    x += ctui_utf8_width(title);
  }

  char right[400];
  if (ui->page == PAGE_GITHUB) {
    ctui_wm_git_gh_right(ui, right, sizeof right);
  }

  else if (ui->page == PAGE_REPOS) {
    int busy = 0;
    for (int i = 0; i < ui->repo_count; i++) {
      busy += ui->repos[i].state == 0 || ui->repos[i].state == 1;
    }

    int subs = ui->repo_count - ui->top_count;
    char sub[48] = "";

    if (subs) {
      snprintf(sub, sizeof sub, " + %d submodule%s", subs,
               subs == 1 ? "" : "s");
    }

    snprintf(right, sizeof right, "%d repo%s%s%s", ui->top_count,
             ui->top_count == 1 ? "" : "s", sub,
             busy ? " \xc2\xb7 reading…" : "");
  }

  else if (ui->page == PAGE_STATUS) {
    const CTUI_WM_GIT_SUMMARY *summary = &ui->st_sum;
    char sync[48] = "";

    if (summary->ahead || summary->behind) {
      snprintf(sync, sizeof sync, " \xe2\x86\x91%d \xe2\x86\x93%d",
               summary->ahead, summary->behind);
    }

    snprintf(right, sizeof right, "%s%s%s \xc2\xb7 %d staged, %d not, %d new%s",
             ui->op_running ? "working… " : "", summary->branch, sync,
             summary->staged, summary->unstaged, summary->untracked,
             summary->conflicts ? " \xc2\xb7 conflicts" : "");
    if (ctui_wm_git_mem_shown(ui)) {
      snprintf(right, sizeof right, "not checked out");
    }

    else if (!ui->st_loaded) {
      snprintf(right, sizeof right, "reading…");
    }
  }

  else if (ui->page == PAGE_BRANCHES) {
    int kind_counts[CTUI_WM_GIT_R_KINDS] = {0};
    for (int i = 0; i < ui->ref_count; i++) {
      kind_counts[ui->refs[i].kind]++;
    }

    snprintf(right, sizeof right, "%s%d branch%s, %d tag%s, %d stash%s",
             ui->op_running ? "working… " : "", kind_counts[0],
             kind_counts[0] == 1 ? "" : "es", kind_counts[2],
             kind_counts[2] == 1 ? "" : "s", kind_counts[3],
             kind_counts[3] == 1 ? "" : "es");
    if (!ui->br_loaded) {
      snprintf(right, sizeof right, "reading…");
    }
  }

  else if (ctui_wm_git_cv_shown(ui)) {
    snprintf(right, sizeof right, "%d file%s", ui->cv.file_count,
             ui->cv.file_count == 1 ? "" : "s");
  }

  else {
    snprintf(right, sizeof right, "%s%s%s%d%s commit%s",
             ui->filter[0] ? "filter: " : "", ui->filter,
             ui->filter[0] ? " \xc2\xb7 "
             : ui->log_all ? "all \xc2\xb7 "
                           : "",
             ui->row_count, ui->log_running ? "+" : "",
             ui->row_count == 1 ? "" : "s");
  }

  int width = ctui_utf8_width(right);
  if (self->w > width + x + 2) {
    ctui_widget_puts(self, comp, 0, self->w - width - 1, right, style->dim_fg,
                     style->bg);
  }
}

/* in a look, a repo with submodules: its indent and the expander */
int ctui_wm_git_repo_cell_icon(void *ctx, int row, int col, CTUI_WIDGET *self,
                               CTUI_COMPOSITOR *comp, int line, int x, int w,
                               const CTUI_CELL *pen) {
  GIT_UI *ui = ctx;
  const REPO *repo = &ui->repos[ui->vis[row]];
  int in = 2 * repo->level;

  if (col != 0 || !repo->kids || !ctui_drawn_on() || w < in + 2) {
    return 0;
  }

  ctui_wm_appshell_picto(
      self, comp, line, x + in, 2, CTUI_LOOK_PICTO_EXPANDER, repo->open, 1, 0,
      -1, repo->open ? "\xe2\x96\xbe" : "\xe2\x96\xb8", pen->fg, pen->bg);
  return in + 2;
}

const char *ctui_wm_git_repo_cell(void *ctx, int row, int col, char *scratch,
                                  size_t cap) {
  GIT_UI *ui = ctx;
  const REPO *repo = &ui->repos[ui->vis[row]];

  switch (col) {
  case 0:
    if (repo->kids && ctui_drawn_on()) {
      return repo->name + repo->leaf; /* the rest is the cell_icon's */
    }

    /* the tree: two columns a level, ▸/▾ where there are submodules */
    snprintf(scratch, cap, "%*s%s%s", 2 * repo->level, "",
             !repo->kids  ? "  "
             : repo->open ? "\xe2\x96\xbe "
                          : "\xe2\x96\xb8 ",
             repo->name + repo->leaf);
    return scratch;
  case 1:
    return repo->state == 2 ? repo->sum.branch : "";
  case 2:
    if (repo->state == -1) {
      return repo->err;
    }

    if (repo->state != 2) {
      return "…";
    }

    if (repo->sum.conflicts) {
      snprintf(scratch, cap, "%d conflict%s", repo->sum.conflicts,
               repo->sum.conflicts == 1 ? "" : "s");
      return scratch;
    }

    if (!repo->sum.staged && !repo->sum.unstaged && !repo->sum.untracked) {
      return "clean";
    }

    scratch[0] = '\0';
    if (repo->sum.staged) {
      snprintf(scratch, cap, "+%d ", repo->sum.staged);
    }

    if (repo->sum.unstaged) {
      size_t len = strlen(scratch);
      snprintf(scratch + len, cap - len, "~%d ", repo->sum.unstaged);
    }

    if (repo->sum.untracked) {
      size_t text_len = strlen(scratch);
      snprintf(scratch + text_len, cap - text_len, "?%d", repo->sum.untracked);
    }

    return scratch;
  case 3:
    if (repo->state != 2 || !repo->sum.upstream) {
      return repo->state == 2 ? "-" : "";
    }

    if (!repo->sum.ahead && !repo->sum.behind) {
      return "=";
    }

    scratch[0] = '\0';
    if (repo->sum.ahead) {
      snprintf(scratch, cap, "\xe2\x86\x91%d ", repo->sum.ahead);
    }

    if (repo->sum.behind) {
      size_t text_len = strlen(scratch);
      snprintf(scratch + text_len, cap - text_len, "\xe2\x86\x93%d",
               repo->sum.behind);
    }

    return scratch;
  case 4:
    if (repo->state != 2 || !repo->last) {
      return "";
    }

    ctui_wm_git_age(repo->last, time(NULL), scratch, cap);
    return scratch;
  }

  return "";
}

unsigned char ctui_wm_git_repo_fg(void *ctx, int row) {
  GIT_UI *ui = ctx;
  const REPO *repo = &ui->repos[ui->vis[row]];

  if (repo->state == -1 || repo->sum.conflicts) {
    return CTUI_COLOR_RED;
  }

  if (repo->state == 2 && (repo->sum.staged || repo->sum.unstaged)) {
    return CTUI_COLOR_YELLOW;
  }

  return 0;
}

static void when_short(long long when, char *out, size_t cap) {
  time_t stamp = (time_t)when;
  time_t now = time(NULL);
  struct tm tm;
  struct tm date;

  localtime_r(&stamp, &tm);
  localtime_r(&now, &date);
  const char *fmt = tm.tm_year == date.tm_year && tm.tm_yday == date.tm_yday
                        ? "%H:%M"
                    : tm.tm_year == date.tm_year ? "%b %d"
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

static void log_render(GIT_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  if (!ui->repo[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         "No repo open: pick one on the Repos page (Tab).",
                         self->w, style->dim_fg, style->bg);
    return;
  }

  if (ui->log_err[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0, ui->log_err, self->w,
                         style->error_fg, style->bg);
    return;
  }

  if (!ui->row_count) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         ui->log_running ? "reading…" : "no commits", self->w,
                         style->dim_fg, style->bg);
    return;
  }

  CTUI_TABLE *table = &ui->log_table;
  table->page = self->h;
  table->count = ui->row_count;
  ctui_table_select(table, table->selected);
  int lanes = 0;

  for (int r = 0; r < self->h && table->scroll + r < ui->row_count; r++) {
    int total = ui->rows[table->scroll + r].ncells;
    lanes = total > lanes ? total : lanes;
  }

  lanes = lanes > MAX_LANES ? MAX_LANES : lanes;
  int gw = lanes * 2;
  int date_w = 10;
  int author_w = self->w >= 90 ? 16 : 0;
  int right_w = date_w + 1 + (author_w ? author_w + 1 : 0);

  for (int r = 0; r < self->h && table->scroll + r < ui->row_count; r++) {
    const ROW *row = &ui->rows[table->scroll + r];
    int sel = table->scroll + r == table->selected;
    unsigned char bg = sel ? style->sel_bg : style->bg;
    unsigned char fg = sel ? style->sel_fg : style->fg;

    if (sel) {
      for (int c = 0; c < self->w; c++) {
        ctui_widget_putc(self, comp, r, c, ' ', fg, bg);
      }
    }

    int x = 0;
    int is_head = 0;
    const char *real_path = row->c.refs;
    char name[256];
    int kind;

    while ((kind = ctui_wm_git_ref_next(&real_path, name, sizeof name))) {
      is_head |=
          kind == CTUI_WM_GIT_REF_HEAD || kind == CTUI_WM_GIT_REF_CURRENT;
    }

    if (!row->ncells) {
      ctui_widget_putc(self, comp, r, 0, is_head ? 0x25c9 : 0x25cf, fg, bg);
      x = 2;
    }

    for (int i = 0; i < row->ncells && i < lanes && x + 1 < self->w; i++) {
      const CTUI_WM_GIT_GCELL *cell = &row->cells[i];
      uint32_t ch = glyph_ch(cell->glyph);

      if (cell->glyph == CTUI_WM_GIT_G_COMMIT && is_head) {
        ch = 0x25c9; /* ◉ */
      }

      ctui_widget_putc(self, comp, r, x, ch,
                       cell->glyph == CTUI_WM_GIT_G_COMMIT && sel
                           ? fg
                           : g_lane_fg[cell->color],
                       bg);
      if (cell->fill) {
        ctui_widget_putc(self, comp, r, x + 1, 0x2500,
                         g_lane_fg[cell->fill_color], bg);
      }

      x += 2;
    }

    x = (row->ncells ? gw : 2) + 1;
    int text_end = self->w - right_w;

    real_path = row->c.refs;
    while ((kind = ctui_wm_git_ref_next(&real_path, name, sizeof name)) &&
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

    unsigned char dim = sel ? style->sel_fg : style->dim_fg;
    int right_x = self->w - right_w + 1;

    if (author_w && right_x > 0) {
      ctui_widget_puts_cut(self, comp, r, right_x, row->c.author, author_w, dim,
                           bg);
      right_x += author_w + 1;
    }

    char date[32];
    when_short(row->c.time, date, sizeof date);

    if (right_x > 0) {
      ctui_widget_puts_cut(self, comp, r, right_x, date, date_w, dim, bg);
    }
  }
}

/* where text_run() draws: w columns from column x0 of the widget */
typedef struct {
  int x0, w;
} AREA;

/* draws `text` (`len` bytes) at virtual column *vcol, the view shifted left by
 * skip columns: tabs to the next multiple of 8, control bytes as '?' */
static void text_run(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, AREA area,
                     int row, const char *text, int len, int *vcol, int skip,
                     unsigned char fg, unsigned char bg) {
  const char *end = text + len;
  while (text < end) {
    /* one glyph (grapheme cluster) at a time; control characters are
     * clusters of their own */
    uint32_t first;
    uint32_t codepoint;
    int w;
    ctui_utf8_decode(text, &first);
    size_t used = ctui_utf8_cluster(text, (size_t)(end - text), &codepoint, &w);

    if (used == 0 || text + used > end) {
      used = 1;
      first = codepoint = '?';
      w = 1;
    }

    text += used;
    if (first == '\t') {
      w = 8 - *vcol % 8;
      for (int k = 0; k < w; k++) {
        int x = *vcol + k - skip;
        if (x >= 0 && x < area.w) {
          ctui_widget_putc(self, comp, row, area.x0 + x, ' ', fg, bg);
        }
      }

      *vcol += w;
      continue;
    }

    if (first < 0x20 || first == 0x7f) {
      codepoint = '?';
      w = 1;
    }

    if (w <= 0) {
      continue;
    }

    int x = *vcol - skip;
    if (x >= 0 && x + w <= area.w) {
      ctui_widget_putc(self, comp, row, area.x0 + x, codepoint, fg, bg);
    }

    *vcol += w;
    if (*vcol - skip >= area.w) {
      return;
    }
  }
}

static unsigned char stat_fg(char state) {
  switch (state) {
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

/* `line` of `view` at row `row_at`, shifted left by skip columns, on bg;
 * stat0: the first line of `view`'s list of files (-1: none) */
static void view_line(GIT_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                      AREA area, int row_at, const CTUI_WM_GIT_VIEW *view,
                      int line, int stat0, int skip, unsigned char bg) {
  const CTUI_STYLE *style = &ui->sh.style;
  const CTUI_WM_GIT_LINE *git_line = &view->lines[line];
  const char *text = view->text.s + git_line->start;
  int vcol = 0;
  unsigned char fg = style->fg;

  switch (git_line->kind) {
  case CTUI_WM_GIT_L_TITLE:
    fg = line == 0 ? CTUI_COLOR_YELLOW : style->title_fg;
    break;
  case CTUI_WM_GIT_L_META:
  case CTUI_WM_GIT_L_NOTE:
    fg = style->dim_fg;
    break;
  case CTUI_WM_GIT_L_FILE:
    fg = !strncmp(text, "diff --git", 10) ? style->title_fg : style->dim_fg;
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
    int file_at = stat0 >= 0 ? line - stat0 : -1;
    if (file_at >= 0 && file_at < view->file_count) {
      const CTUI_WM_GIT_FILE *file = &view->files[file_at];
      /* " X path  +a -d": the letter, the path, the counts */
      text_run(self, comp, area, row_at, text, 2, &vcol, skip, fg, bg);
      text_run(self, comp, area, row_at, text + 2, 1, &vcol, skip,
               stat_fg(file->status), bg);
      const char *counts = strstr(text + 3, "  +");
      int plus_count = counts && counts < text + git_line->len
                           ? (int)(counts - text) - 3
                           : git_line->len - 3;

      text_run(self, comp, area, row_at, text + 3, plus_count, &vcol, skip, fg,
               bg);
      if (counts && counts < text + git_line->len) {
        const char *minus = strstr(counts, " -");
        int minus_count = minus ? (int)(minus - counts)
                                : git_line->len - (int)(counts - text);

        text_run(self, comp, area, row_at, counts, minus_count, &vcol, skip,
                 CTUI_COLOR_GREEN, bg);
        if (minus) {
          text_run(self, comp, area, row_at, minus,
                   git_line->len - (int)(minus - text), &vcol, skip,
                   CTUI_COLOR_RED, bg);
        }
      }

      return;
    }

    break;
  }
  }

  if (git_line->hl_from >= 0 && git_line->hl_to >= git_line->hl_from) {
    text_run(self, comp, area, row_at, text, git_line->hl_from, &vcol, skip, fg,
             bg);
    text_run(self, comp, area, row_at, text + git_line->hl_from,
             git_line->hl_to - git_line->hl_from, &vcol, skip, CTUI_COLOR_BLACK,
             fg);
    text_run(self, comp, area, row_at, text + git_line->hl_to,
             git_line->len - git_line->hl_to, &vcol, skip, fg, bg);
  }

  else {
    text_run(self, comp, area, row_at, text, git_line->len, &vcol, skip, fg,
             bg);
  }
}

static void commit_render(GIT_UI *ui, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  ui->cv_page = self->h;

  if (ui->cv_err[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0, ui->cv_err, self->w, style->error_fg,
                         style->bg);
    return;
  }

  if (ui->cv_loading) {
    ctui_widget_puts_cut(self, comp, 1, 0, "reading…", self->w, style->dim_fg,
                         style->bg);
    return;
  }

  ctui_wm_git_cv_scroll(ui, ui->cv_top);
  for (int r = 0; r < self->h && ui->cv_top + r < ui->cv.line_count; r++) {
    view_line(ui, self, comp, (AREA){0, self->w}, r, &ui->cv, ui->cv_top + r,
              ui->cv_stat0, ui->cv_hscroll, style->bg);
  }
}

static unsigned char letter_fg(GIT_UI *ui, char ch) {
  switch (ch) {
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
    return ui->sh.style.dim_fg;
  }

  return CTUI_COLOR_YELLOW;
}

/* the list's width beside the diff */
int ctui_wm_git_st_list_w(int w) {
  int line_w = w >= 120 ? 44 : w / 3;
  return line_w < 20 ? (w < 20 ? w : 20) : line_w;
}

int ctui_wm_git_list_w(const GIT_UI *ui, int w) {
  return ctui_wm_appshell_split_at(&ui->split, ctui_wm_git_st_list_w(w), 16,
                                   w - 24 > 16 ? w - 24 : 16);
}

static void st_list_rows(GIT_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  ui->st_page = self->h;

  if (!ui->srow_count) {
    ctui_widget_puts_cut(self, comp, 1, 1,
                         ui->st_loading ? "reading…" : "Nothing to commit.",
                         self->w - 1, style->dim_fg, style->bg);
    return;
  }

  if (ui->st_sel < ui->st_scroll) {
    ui->st_scroll = ui->st_sel;
  }

  else if (ui->st_sel >= ui->st_scroll + self->h) {
    ui->st_scroll = ui->st_sel - self->h + 1;
  }

  if (ui->st_sel > 0 && ui->st_sel - 1 < ui->st_scroll && ui->st_scroll > 0 &&
      ui->srows[ui->st_sel - 1].entry < 0) {
    ui->st_scroll--; /* its section's title stays in sight */
  }

  for (int r = 0; r < self->h && ui->st_scroll + r < ui->srow_count; r++) {
    int row = ui->st_scroll + r;
    const SROW *srow = &ui->srows[row];

    if (srow->entry < 0) {
      char text[64];
      int count = 0;

      for (int k = row + 1; k < ui->srow_count && ui->srows[k].entry >= 0;
           k++) {
        count++;
      }

      snprintf(text, sizeof text, "%s (%d)", g_sec_names[srow->sec], count);
      ctui_widget_puts_cut(self, comp, r, 0, text, self->w,
                           srow->sec == SEC_CONFLICT ? style->error_fg
                                                     : style->title_fg,
                           style->bg);
      continue;
    }

    const CTUI_WM_GIT_ENTRY *git_entry = &ui->ents[srow->entry];
    int sel = row == ui->st_sel;
    unsigned char bg =
        sel ? (ui->st_focus ? style->dim_fg : style->sel_bg) : style->bg;
    unsigned char fg = sel ? style->sel_fg : style->fg;

    if (sel) {
      for (int c = 0; c < self->w; c++) {
        ctui_widget_putc(self, comp, r, c, ' ', fg, bg);
      }
    }

    char letter = ctui_wm_git_st_letter(git_entry, srow->sec);
    ctui_widget_putc(self, comp, r, 1, (unsigned char)letter,
                     sel ? fg : letter_fg(ui, letter), bg);
    char name[8300];

    if (srow->sec == SEC_STAGED && git_entry->orig) {
      snprintf(name, sizeof name, "%s \xe2\x86\x92 %s", git_entry->orig,
               git_entry->path);
    }

    else {
      snprintf(name, sizeof name, "%s", git_entry->path);
    }

    /* a long path shows its end: the file's name */
    int width = ctui_utf8_width(name);
    int room = self->w - 3;
    const char *show = name;

    while (width > room && *show) {
      int used = ctui_utf8_decode(show, &(uint32_t){0});
      show += used > 0 ? used : 1;
      width = ctui_utf8_width(show) + 1;
    }

    if (show != name) {
      ctui_widget_puts_cut(self, comp, r, 3, "…", 1, style->dim_fg, bg);
      ctui_widget_puts_cut(self, comp, r, 4, show, room - 1, fg, bg);
    }

    else {
      ctui_widget_puts_cut(self, comp, r, 3, name, room, fg, bg);
    }
  }
}

static void dv_scroll_to_cursor(GIT_UI *ui) {
  int page = ui->dv_page > 0 ? ui->dv_page : 1;
  if (ui->dv_cur < ui->dv_top) {
    ui->dv_top = ui->dv_cur;
  }

  else if (ui->dv_cur >= ui->dv_top + page) {
    ui->dv_top = ui->dv_cur - page + 1;
  }

  int max = ui->dv.line_count - page;
  ui->dv_top = ui->dv_top > max ? max : ui->dv_top;
  ui->dv_top = ui->dv_top < 0 ? 0 : ui->dv_top;
}

static void st_diff_render(GIT_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                           AREA area) {
  const CTUI_STYLE *style = &ui->sh.style;
  ui->dv_page = self->h;
  const char *note = ui->dv_err[0]    ? ui->dv_err
                     : ui->dv_loading ? "reading…"
                     : !ui->dv.line_count && ui->dv_path[0]
                         ? "No changes to show (a mode change, or an empty "
                           "file)."
                         : NULL;

  if (note || !ui->dv.line_count) {
    ctui_widget_puts_cut(
        self, comp, 1, area.x0 + 1, note ? note : "", area.w - 1,
        ui->dv_err[0] ? style->error_fg : style->dim_fg, style->bg);
    return;
  }

  dv_scroll_to_cursor(ui);
  int hunk_from = -1;
  int hunk_to = -1;

  if (ui->dv_sec != SEC_CONFLICT &&
      ctui_wm_git_hunk_at(&ui->dv, ui->dv_cur, &hunk_from, &hunk_to) != 0) {
    hunk_from = hunk_to = -1;
  }

  /* a gutter marks the hunk space acts on, the text right of it */
  AREA text_area = {area.x0 + 1, area.w - 1};
  for (int r = 0; r < self->h && ui->dv_top + r < ui->dv.line_count; r++) {
    int line = ui->dv_top + r;
    unsigned char bg =
        line == ui->dv_cur && ui->st_focus ? style->sel_bg : style->bg;

    if (line >= hunk_from && line < hunk_to) {
      ctui_widget_putc(self, comp, r, area.x0, 0x258e, /* ▎ */
                       ui->st_focus ? CTUI_COLOR_CYAN : style->dim_fg,
                       style->bg);
    }

    if (bg != style->bg) {
      for (int c = 0; c < text_area.w; c++) {
        ctui_widget_putc(self, comp, r, text_area.x0 + c, ' ', style->fg, bg);
      }
    }

    view_line(ui, self, comp, text_area, r, &ui->dv, line, -1, ui->dv_hscroll,
              bg);
  }
}

static unsigned char kind_fg(int kind) {
  return kind == CTUI_WM_GIT_R_LOCAL    ? CTUI_COLOR_GREEN
         : kind == CTUI_WM_GIT_R_REMOTE ? CTUI_COLOR_RED
         : kind == CTUI_WM_GIT_R_TAG    ? CTUI_COLOR_YELLOW
                                        : CTUI_COLOR_MAGENTA;
}

/* "ahead 2, behind 1" as "↑2 ↓1"; "gone" as is */
static void track_short(const char *text, char *out, size_t cap) {
  int ahead = 0;
  int behind = 0;
  const char *pa = strstr(text, "ahead ");
  const char *pb = strstr(text, "behind ");

  if (pa) {
    ahead = atoi(pa + 6);
  }

  if (pb) {
    behind = atoi(pb + 7);
  }

  if (!strcmp(text, "gone")) {
    snprintf(out, cap, "gone");
  }

  else if (ahead && behind) {
    snprintf(out, cap, "\xe2\x86\x91%d \xe2\x86\x93%d", ahead, behind);
  }

  else if (ahead || behind) {
    snprintf(out, cap, "%s%d", ahead ? "\xe2\x86\x91" : "\xe2\x86\x93",
             ahead ? ahead : behind);
  }

  else {
    snprintf(out, cap, "%s", "");
  }
}

static void branches_rows(GIT_UI *ui, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  ui->br_page = self->h;

  if (!ui->repo[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         "No repo open: pick one on the Repos page (Tab).",
                         self->w, style->dim_fg, style->bg);
    return;
  }

  if (ui->br_err[0] || !ui->brow_count) {
    ctui_widget_puts_cut(self, comp, 1, 1,
                         ui->br_err[0]   ? ui->br_err
                         : ui->br_loaded ? "No branches yet (no commits)."
                                         : "reading…",
                         self->w - 1,
                         ui->br_err[0] ? style->error_fg : style->dim_fg,
                         style->bg);
    return;
  }

  if (ui->br_sel < ui->br_scroll) {
    ui->br_scroll = ui->br_sel;
  }

  else if (ui->br_sel >= ui->br_scroll + self->h) {
    ui->br_scroll = ui->br_sel - self->h + 1;
  }

  if (ui->br_sel > 0 && ui->br_sel - 1 < ui->br_scroll && ui->br_scroll > 0 &&
      ui->brows[ui->br_sel - 1].entry < 0) {
    ui->br_scroll--;
  }

  /* the name column as wide as the longest shown, within reason */
  int name_w = 8;
  for (int i = 0; i < ui->ref_count; i++) {
    int w = ctui_utf8_width(ui->refs[i].name);
    name_w = w > name_w ? w : name_w;
  }

  int max_name = self->w / 3 > 12 ? self->w / 3 : 12;
  name_w = name_w > max_name ? max_name : name_w;
  int up_w = self->w >= 100 ? 24 : 0;
  int age_w = 6;

  for (int r = 0; r < self->h && ui->br_scroll + r < ui->brow_count; r++) {
    int row = ui->br_scroll + r;
    const SROW *brow = &ui->brows[row];

    if (brow->entry < 0) {
      char text[64];
      int count = 0;

      for (int k = row + 1; k < ui->brow_count && ui->brows[k].entry >= 0;
           k++) {
        count++;
      }

      snprintf(text, sizeof text, "%s (%d)", g_kind_names[brow->sec], count);
      ctui_widget_puts_cut(self, comp, r, 0, text, self->w, style->title_fg,
                           style->bg);
      continue;
    }

    const CTUI_WM_GIT_REF *ref = &ui->refs[brow->entry];
    int sel = row == ui->br_sel;
    unsigned char bg = sel ? style->sel_bg : style->bg;
    unsigned char fg = sel ? style->sel_fg : style->fg;
    unsigned char dim = sel ? style->sel_fg : style->dim_fg;

    if (sel) {
      for (int c = 0; c < self->w; c++) {
        ctui_widget_putc(self, comp, r, c, ' ', fg, bg);
      }
    }

    int x = 1;
    ctui_widget_putc(self, comp, r, x, ref->head ? 0x25c9 : ' ', /* ◉ */
                     sel ? fg : CTUI_COLOR_CYAN, bg);
    x += 2;
    ctui_widget_puts_cut(self, comp, r, x, ref->name, name_w,
                         sel         ? fg
                         : ref->head ? CTUI_COLOR_CYAN
                                     : kind_fg(ref->kind),
                         bg);
    x += name_w + 2;

    if (up_w && x + up_w < self->w) {
      char up[300];
      char track_text[64];

      track_short(ref->track, track_text, sizeof track_text);
      snprintf(up, sizeof up, "%s%s%s", ref->upstream, track_text[0] ? " " : "",
               track_text);
      ctui_widget_puts_cut(self, comp, r, x, up, up_w, dim, bg);
      x += up_w + 1;
    }

    int end = self->w - age_w - 1;
    if (x < end) {
      ctui_widget_puts_cut(self, comp, r, x, ref->subject, end - x, fg, bg);
    }

    char age[16];
    ctui_wm_git_age(ref->time, time(NULL), age, sizeof age);

    if (end > 0) {
      ctui_widget_puts_cut(self, comp, r, self->w - age_w, age, age_w, dim, bg);
    }
  }
}

/* the list, a scrollbar in its last column when it's longer than its rows */
static void st_list_render(GIT_UI *ui, CTUI_WIDGET *self,
                           CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  CTUI_WIDGET widget = *self; /* narrower beside it: still self's buffer */

  ui->st_bar_on = self->w > 8 && ui->srow_count &&
                  ctui_scrollbar_wanted(style, ui->srow_count, self->h);
  widget.w -= ui->st_bar_on;
  st_list_rows(ui, &widget, comp);

  if (ui->st_bar_on) {
    ctui_scrollbar_render(self, comp, style, 0, self->w - 1, self->h,
                          ui->srow_count, self->h, ui->st_scroll);
  }
}

/* the branches, the same way */
static void branches_render(GIT_UI *ui, CTUI_WIDGET *self,
                            CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  CTUI_WIDGET widget = *self;

  ui->br_bar_on = self->w > 8 && ui->repo[0] && ui->brow_count &&
                  !ui->br_err[0] &&
                  ctui_scrollbar_wanted(style, ui->brow_count, self->h);
  widget.w -= ui->br_bar_on;
  branches_rows(ui, &widget, comp);

  if (ui->br_bar_on) {
    ctui_scrollbar_render(self, comp, style, 0, self->w - 1, self->h,
                          ui->brow_count, self->h, ui->br_scroll);
  }
}

static void status_page_render(GIT_UI *ui, CTUI_WIDGET *self,
                               CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  if (!ui->repo[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         "No repo open: pick one on the Repos page (Tab).",
                         self->w, style->dim_fg, style->bg);
    return;
  }

  if (ctui_wm_git_mem_shown(ui)) {
    ctui_widget_puts_cut(self, comp, 1, 1,
                         "A clone in memory: nothing is checked out, so "
                         "there's nothing to stage.",
                         self->w - 1, style->dim_fg, style->bg);
    ctui_widget_puts_cut(self, comp, 2, 1,
                         "K keeps it as a real clone (checked out).",
                         self->w - 1, style->dim_fg, style->bg);
    return;
  }

  if (ui->st_err[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0, ui->st_err, self->w, style->error_fg,
                         style->bg);
    return;
  }

  int line_w = ctui_wm_git_list_w(ui, self->w);
  CTUI_WIDGET widget = *self; /* narrower: its buffer is still self's */

  widget.w = line_w;
  st_list_render(ui, &widget, comp);

  if (!ctui_wm_appshell_splitter(self, comp, 0, line_w, self->h, style->bg)) {
    for (int r = 0; r < self->h; r++) {
      ctui_widget_putc(self, comp, r, line_w, 0x2502, style->dim_fg, style->bg);
    }
  }

  if (self->w - line_w - 1 > 2) {
    st_diff_render(ui, self, comp, (AREA){line_w + 1, self->w - line_w - 1});
  }
}

static void repos_render(GIT_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  if (!ui->repo_count) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         "No repos found: the config's \"git\": {\"scan\": "
                         "[dirs]} says where to look (docs/git.md).",
                         self->w, style->dim_fg, style->bg);
    return;
  }

  CTUI_WIDGET widget = *self;
  widget.widget_data = &ui->repo_table;
  ctui_table_render(&widget, comp);
}

void ctui_wm_git_body_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  GIT_UI *ui = self->widget_data;
  if (ui->page != PAGE_GITHUB) {
    ctui_wm_git_web_hide(ui);
  }

  if (ui->page == PAGE_REPOS) {
    repos_render(ui, self, comp);
  }

  else if (ui->page == PAGE_GITHUB) {
    ctui_wm_git_gh_render(ui, self, comp);
  }

  else if (ctui_wm_git_cv_shown(ui)) {
    commit_render(ui, self, comp);
  }

  else if (ui->page == PAGE_STATUS) {
    status_page_render(ui, self, comp);
  }

  else if (ui->page == PAGE_BRANCHES) {
    branches_render(ui, self, comp);
  }

  else {
    log_render(ui, self, comp);
  }
}

void ctui_wm_git_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  GIT_UI *ui = self->widget_data;
  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  const CTUI_STYLE *style = &ui->sh.style;
  const char *text = ui->status;
  int busy = !text[0] && ctui_wm_git_mem_line(ui);

  if (busy) {
    text = ctui_wm_git_mem_line(ui);
  }

  else if (!text[0] && ctui_wm_git_mem_shown(ui) && !ctui_wm_git_cv_shown(ui) &&
           ui->page != PAGE_REPOS && ui->page != PAGE_GITHUB) {
    text = ui->page == PAGE_STATUS
               ? "K keep as a clone \xc2\xb7 Tab page \xc2\xb7 q quit"
           : ui->page == PAGE_BRANCHES
               ? "Enter/l log \xc2\xb7 K keep as a clone \xc2\xb7 r read "
                 "again \xc2\xb7 Tab page \xc2\xb7 q quit"
               : "Enter commit \xc2\xb7 / filter \xc2\xb7 a all branches "
                 "\xc2\xb7 y copy hash \xc2\xb7 K keep as a clone \xc2\xb7 "
                 "Tab page \xc2\xb7 q quit";
  }

  else if (!text[0]) {
    text =
        ui->page == PAGE_GITHUB ? ctui_wm_git_gh_hint(ui)
        : ui->page == PAGE_REPOS
            ? "Enter log \xc2\xb7 r read again \xc2\xb7 Tab page \xc2\xb7 "
              "q quit"
        : ui->page == PAGE_STATUS && ui->st_focus
            ? "space stage/unstage hunk \xc2\xb7 d discard hunk \xc2\xb7 "
              "[ ] hunk \xc2\xb7 \xe2\x86\x90\xe2\x86\x92 sideways "
              "\xc2\xb7 Esc files"
        : ui->page == PAGE_STATUS
            ? "space stage/unstage \xc2\xb7 Enter diff \xc2\xb7 d discard "
              "\xc2\xb7 a/u all \xc2\xb7 c commit \xc2\xb7 C/A in editor "
              "\xc2\xb7 Tab page"
        : ui->page == PAGE_BRANCHES && !ctui_wm_git_cv_shown(ui)
            ? "Enter switch \xc2\xb7 l log \xc2\xb7 n new branch \xc2\xb7 t tag "
              "\xc2\xb7 R rename \xc2\xb7 d delete \xc2\xb7 s stash \xc2\xb7 a/p "
              "apply/pop \xc2\xb7 Tab page"
        : ctui_wm_git_cv_shown(ui)
            ? "\xe2\x86\x91\xe2\x86\x93 scroll \xc2\xb7 [ ] file \xc2\xb7 "
              "\xe2\x86\x90\xe2\x86\x92 sideways \xc2\xb7 y copy hash "
              "\xc2\xb7 Esc back \xc2\xb7 q quit"
            : "Enter commit \xc2\xb7 / filter \xc2\xb7 a all branches "
              "\xc2\xb7 y copy hash \xc2\xb7 r read again \xc2\xb7 Tab "
              "page \xc2\xb7 q quit";
  }

  ctui_widget_puts_cut(self, comp, 0, 1, text, self->w - 2,
                       ui->status[0] || busy ? ui->status_error && !busy
                                                   ? style->error_fg
                                                   : style->fg
                                             : style->dim_fg,
                       style->bg);
}

void ctui_wm_git_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  GIT_UI *ui = GIT_UI_OF(self, dlg_w);
  if (ui->dlg.open) {
    ctui_dialog_render(self, comp);
  }
}
