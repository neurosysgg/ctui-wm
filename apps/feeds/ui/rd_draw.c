/* ctui-feeds' reader, drawn: the header, the sidebar (All, Starred,
 * folders and feeds), the list or the open item, the status line, the
 * dialog over them */
#define _GNU_SOURCE

#include "ui/feeds_internal.h"

#include "media.h"

#include "lists.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

/* the sidebar's width: as its splitter (its last column) was dragged */
static int side_width(const FEEDS_UI *ui, int cols) {
  int w = cols / 5;
  w = cols < 60 ? cols / 3 : w < 22 ? 22 : w > 34 ? 34 : w;
  return ctui_wm_appshell_split_at(&ui->split, w - 1, 10, cols / 2) + 1;
}

void ctui_wm_feeds_rd_header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = 1;
}

void ctui_wm_feeds_rd_side_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 1;
  self->w = side_width(self->widget_data, comp->cols);
  self->h = comp->rows > 2 ? comp->rows - 2 : 1;
}

void ctui_wm_feeds_rd_main_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FEEDS_UI *ui = self->widget_data;
  int sw = side_width(self->widget_data, comp->cols);
  self->x = sw;
  self->y = 1;
  self->w = comp->cols - sw > 1 ? comp->cols - sw : 1;
  self->h = comp->rows > 2 ? comp->rows - 2 : 1;
  if (ctui_wm_webview_layout(&ui->wv)) {
    ctui_wm_markup_view_relayout(&ui->item.view);
  }
}

void ctui_wm_feeds_rd_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = comp->rows - 1;
  self->w = comp->cols;
  self->h = 1;
}

void ctui_wm_feeds_rd_dlg_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

void ctui_wm_feeds_rd_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FEEDS_UI *ui = FEEDS_UI_OF(self, dlg_w);
  if (ui->dlg.box.open) {
    ctui_dialog_render(self, comp);
  }
}

static void fill(FEEDS_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                 int row, int col, unsigned char bg) {
  for (int c = col; c < self->w; c++) {
    ctui_widget_putc(self, comp, row, c, ' ', ui->sh->style.fg, bg);
  }
}

static CTUI_WIDGET below(const CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         int y) {
  CTUI_WIDGET r = *self;
  r.y += y;
  r.h -= y;
  if (r.buf) {
    r.buf += (size_t)y * (size_t)comp->cols;
  }
  return r;
}

static void note(FEEDS_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                 int row, const char *text, unsigned char fg) {
  ctui_widget_puts_cut(self, comp, row, 1, text, self->w - 2, fg,
                       ui->sh->style.bg);
}

/* a date for the list: today HH:MM, this year "Sep 01", else ISO */
static void date_short(long long t, char *out, size_t cap) {
  if (t <= 0) {
    snprintf(out, cap, "?");
    return;
  }
  time_t tt = (time_t)t, now = time(NULL);
  struct tm tm, tn;
  localtime_r(&tt, &tm);
  localtime_r(&now, &tn);
  const char *fmt = tm.tm_year != tn.tm_year   ? "%Y-%m-%d"
                    : tm.tm_yday == tn.tm_yday ? "%H:%M"
                                               : "%b %d";
  strftime(out, cap, fmt, &tm);
}

const char *ctui_wm_feeds_rd_label(FEEDS_UI *ui) {
  switch (ui->src_kind) {
  case SRC_STAR:
    return "Starred";
  case SRC_FOLDER:
    return ui->src_key;
  case SRC_FEED: {
    int i = ctui_wm_feeds_find(&ui->st, ui->src_key);
    return i >= 0 ? ctui_wm_feeds_label(&ui->st.feeds[i]) : ui->src_key;
  }
  case SRC_SERVICES:
    return "Services";
  case SRC_LIST: {
    int i = ctui_wm_feeds_rd_list_by_key(ui, ui->src_key);
    if (i < 0) {
      return "Services";
    }
    ctui_wm_feeds_list_label(&ui->st.lists[i], ui->label, sizeof ui->label);
    return ui->label;
  }
  default:
    return "All";
  }
}

/* --- the header --- */

void ctui_wm_feeds_rd_header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FEEDS_UI *ui = self->widget_data;
  const CTUI_STYLE *st = &ui->sh->style;
  char left[1200], right[200] = "";
  snprintf(left, sizeof left, " Feeds \xe2\x80\xba %s",
           ctui_wm_feeds_rd_label(ui));
  if (ui->filter[0]) {
    size_t n = strlen(left);
    snprintf(left + n, sizeof left - n, " \xe2\x80\xba \"%s\"", ui->filter);
  }
  if (ui->busy) {
    snprintf(right, sizeof right, "fetching %d…", ui->busy);
  } else if (ui->svc.preview || ui->src_kind == SRC_SERVICES ||
             ui->src_kind == SRC_LIST) {
    snprintf(right, sizeof right, "%d list%s kept", ui->st.nlists,
             ui->st.nlists == 1 ? "" : "s");
  } else {
    int unread = 0;
    for (int r = 0; r < ui->nrefs; r++) {
      CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, r, NULL);
      unread += it && !(it->flags & CTUI_WM_FEEDS_READ);
    }
    if (unread) {
      snprintf(right, sizeof right, "%d unread \xc2\xb7 %d item%s", unread,
               ui->nrefs, ui->nrefs == 1 ? "" : "s");
    } else {
      snprintf(right, sizeof right, "%d item%s", ui->nrefs,
               ui->nrefs == 1 ? "" : "s");
    }
  }
  int rw = ctui_utf8_width(right);
  int lw = self->w - rw - 3;
  ctui_widget_puts_cut(self, comp, 0, 0, left, lw > 0 ? lw : 0, st->title_fg,
                       st->bg);
  if (rw && self->w > rw + 2) {
    ctui_widget_puts(self, comp, 0, self->w - rw - 1, right, st->dim_fg,
                     st->bg);
  }
}

/* --- the sidebar --- */

static int shown(FEEDS_UI *ui, const SROW *r) {
  switch (r->kind) {
  case SRC_ALL:
  case SRC_STAR:
    return ui->src_kind == r->kind;
  case SRC_FOLDER:
    return ui->src_kind == SRC_FOLDER && !strcmp(ui->src_key, r->folder);
  case SRC_SERVICES:
    return ui->src_kind == SRC_SERVICES;
  case SRC_LIST: {
    char k[600];
    ctui_wm_feeds_rd_list_key(&ui->st.lists[r->feed], k, sizeof k);
    return ui->src_kind == SRC_LIST && !strcmp(ui->src_key, k);
  }
  default:
    return ui->src_kind == SRC_FEED &&
           !strcmp(ui->src_key, ui->st.feeds[r->feed].url);
  }
}

void ctui_wm_feeds_rd_side_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FEEDS_UI *ui = self->widget_data;
  const CTUI_STYLE *st = &ui->sh->style;
  int w = self->w - 1; /* the last column: a line to the list */
  if (!ctui_wm_appshell_splitter(self, comp, 0, w, self->h, st->bg)) {
    for (int r = 0; r < self->h; r++) {
      ctui_widget_putc(self, comp, r, w, 0x2502, st->dim_fg, st->bg);
    }
  }
  /* more sources than fit: a scrollbar before that line */
  ui->side.bar_col =
      w > 8 && ctui_scrollbar_wanted(st, ui->side.n, self->h) ? --w : -1;
  ui->side.page = self->h;
  ctui_wm_feeds_rd_side_select(ui, ui->side.sel);
  if (ui->side.bar_col >= 0) {
    ctui_scrollbar_render(self, comp, st, 0, w, self->h, ui->side.n, self->h,
                          ui->side.top);
  }
  for (int r = 0; r < self->h && ui->side.top + r < ui->side.n; r++) {
    int i = ui->side.top + r;
    const SROW *sr = &ui->side.rows[i];
    int hot = i == ui->side.sel && ui->focus == FOCUS_SIDE;
    int open = shown(ui, sr);
    unsigned char bg = hot ? st->sel_bg : st->bg;
    CTUI_WIDGET row = *self;
    row.w = w;
    fill(ui, &row, comp, r, 0, bg);
    char label[600], count[24] = "";
    int indent = 0, bold = open, err = 0, gone = 0, folded = 0;
    unsigned char fg = st->fg;
    int n = ctui_wm_feeds_rd_side_unread(ui, sr);
    switch (sr->kind) {
    case SRC_ALL:
      snprintf(label, sizeof label, "All");
      fg = st->title_fg;
      bold = 1;
      break;
    case SRC_STAR:
      snprintf(label, sizeof label, "\xe2\x98\x85 Starred");
      fg = st->mark_fg;
      break;
    case SRC_FOLDER: {
      folded = 1;
      for (int k = i + 1; k < ui->side.n; k++) {
        if (ui->side.rows[k].kind == SRC_FEED &&
            ui->side.rows[k].folder == sr->folder) {
          folded = 0;
          break;
        }
      }
      snprintf(label, sizeof label, "%s %s",
               folded ? "\xe2\x96\xb8" : "\xe2\x96\xbe", sr->folder);
      fg = st->title_fg;
      bold = 1;
      break;
    }
    case SRC_SERVICES:
      snprintf(label, sizeof label, "\xe2\x9f\xb3 Services");
      fg = st->title_fg;
      bold = 1;
      break;
    case SRC_LIST: {
      const CTUI_WM_FEEDS_LIST *l = &ui->st.lists[sr->feed];
      const CTUI_WM_FEEDS_SVC *svc = ctui_wm_feeds_svc_find(l->service);
      snprintf(label, sizeof label, "%s %s: %s", svc ? svc->title : l->service,
               l->kind, l->account);
      indent = 2;
      err = l->err[0] != '\0';
      gone = ctui_wm_feeds_list_count(l, CTUI_WM_FEEDS_GONE) > 0;
      break;
    }
    default: {
      const CTUI_WM_FEEDS_FEED *f = &ui->st.feeds[sr->feed];
      snprintf(label, sizeof label, "%s", ctui_wm_feeds_label(f));
      indent = sr->folder[0] ? 2 : 0;
      err = f->err[0] != '\0';
      gone = f->gone > 0;
      bold |= n > 0;
      break;
    }
    }
    if (n > 0) {
      snprintf(count, sizeof count, "%d", n);
    }
    if (hot) {
      fg = st->sel_fg;
    } else if (open && sr->kind == SRC_FEED) {
      fg = st->title_fg;
    }
    int cw = (int)strlen(count) + (err ? 2 : 0) + (gone ? 2 : 0);
    int room = w - indent - 2 - (cw ? cw + 1 : 0);
    CTUI_CELL c = {.fg = fg, .bg = bg, .attr = bold ? CTUI_ATTR_BOLD : 0};
    if (ctui_utf8_width(label) > room) {
      ctui_widget_puts_cut(&row, comp, r, indent + 1, label, room, fg, bg);
    } else {
      ctui_widget_puts_cell(&row, comp, r, indent + 1, label, (size_t)-1, &c);
    }
    if (sr->kind == SRC_STAR || sr->kind == SRC_FOLDER) {
      ctui_wm_appshell_picto(&row, comp, r, indent + 1, room,
                             sr->kind == SRC_STAR ? CTUI_LOOK_PICTO_STAR
                                                  : CTUI_LOOK_PICTO_EXPANDER,
                             !folded, 1, 0, -1, NULL, fg, bg);
    }
    if (cw && w - cw - 1 > indent) {
      int x = w - cw - 1;
      if (count[0]) {
        ctui_widget_puts(&row, comp, r, x, count,
                         hot ? st->sel_fg : st->mark_fg, bg);
        x += (int)strlen(count);
      }
      if (err) {
        ctui_widget_puts(&row, comp, r, x, " !",
                         hot ? st->sel_fg : st->error_fg, bg);
        x += 2;
      }
      if (gone) {
        /* no longer in its list: for the user to remove */
        ctui_widget_puts(&row, comp, r, x, " \xc3\x97",
                         hot ? st->sel_fg : st->mark_fg, bg);
      }
    }
  }
}

/* --- the list --- */

static int one_feed(FEEDS_UI *ui) { return ui->src_kind == SRC_FEED; }

/* column 0's pictogram (in a look): starred, unread, an episode kept or
 * there to fetch; one downloading keeps its ↓ */
static int cell_icon(void *ctx, int row, int col, CTUI_WIDGET *self,
                     CTUI_COMPOSITOR *comp, int line, int x, int w,
                     const CTUI_CELL *pen) {
  FEEDS_UI *ui = ctx;
  CTUI_WM_FEEDS_FEED *f;
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, row, &f);
  if (col != 0 || !it) {
    return 0;
  }
  CTUI_LOOK_PICTO p = CTUI_LOOK_PICTO_NONE;
  int pct, off = 0;
  if (it->flags & CTUI_WM_FEEDS_STAR) {
    p = CTUI_LOOK_PICTO_STAR;
  } else if (!(it->flags & CTUI_WM_FEEDS_READ)) {
    p = CTUI_LOOK_PICTO_DOT;
  } else if (it->enc_url) {
    int m = ctui_wm_feeds_rd_media_state(ui, it, &pct);
    p = m == MEDIA_LOADING ? CTUI_LOOK_PICTO_NONE : CTUI_LOOK_PICTO_NOTE;
    off = m != CTUI_WM_FEEDS_MEDIA_DONE;
  }
  if (p == CTUI_LOOK_PICTO_NONE) {
    return 0;
  }
  /* unread: a blue that shows on a dark list as on the face */
  return ctui_wm_appshell_picto(self, comp, line, x, w, p, 0, 0, off,
                                p == CTUI_LOOK_PICTO_DOT ? 0x4a7fd8L : -1, NULL,
                                pen->fg, pen->bg);
}

static const char *cell(void *ctx, int row, int col, char *scratch,
                        size_t cap) {
  FEEDS_UI *ui = ctx;
  CTUI_WM_FEEDS_FEED *f;
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, row, &f);
  if (!it) {
    return "";
  }
  if (one_feed(ui) && col >= 2) {
    col++; /* no feed column */
  }
  switch (col) {
  case 0: {
    if (it->flags & CTUI_WM_FEEDS_STAR) {
      return "\xe2\x98\x85";
    }
    if (!(it->flags & CTUI_WM_FEEDS_READ)) {
      return "\xe2\x97\x8f";
    }
    if (!it->enc_url) {
      return "";
    }
    /* an episode: downloading, downloaded, else there */
    int pct, m = ctui_wm_feeds_rd_media_state(ui, it, &pct);
    return m == MEDIA_LOADING              ? "\xe2\x86\x93"
           : m == CTUI_WM_FEEDS_MEDIA_DONE ? "\xe2\x99\xab"
                                           : "\xe2\x99\xaa";
  }
  case 1:
    date_short(it->date, scratch, cap);
    return scratch;
  case 2:
    return ctui_wm_feeds_label(f);
  default:
    return it->title && it->title[0] ? it->title : "(no title)";
  }
}

static unsigned char row_fg(void *ctx, int row) {
  FEEDS_UI *ui = ctx;
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, row, NULL);
  if (!it) {
    return ui->sh->style.dim_fg;
  }
  if (!(it->flags & CTUI_WM_FEEDS_READ)) {
    return ui->sh->style.title_fg;
  }
  return it->flags & CTUI_WM_FEEDS_STAR ? ui->sh->style.mark_fg
                                        : ui->sh->style.dim_fg;
}

static void list_render(FEEDS_UI *ui, CTUI_WIDGET *self,
                        CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &ui->sh->style;
  if (!ui->st.n) {
    note(ui, self, comp, 1, "No feeds yet.", st->fg);
    note(ui, self, comp, 3,
         "a adds one: a feed's URL, a site's (its feed is found), "
         "@user@host (Mastodon).",
         st->dim_fg);
    note(ui, self, comp, 4, "From a shell: ctui-feeds import FILE.opml",
         st->dim_fg);
    return;
  }
  if (!ui->nrefs) {
    note(ui, self, comp, 1,
         ui->filter[0] ? "Nothing matches the filter (/ changes it)."
         : ui->src_kind == SRC_STAR ? "Nothing starred yet (s stars an item)."
         : ui->busy                 ? "fetching…"
                                    : "No items here.",
         st->dim_fg);
    if (ui->src_kind == SRC_FEED) {
      int i = ctui_wm_feeds_find(&ui->st, ui->src_key);
      if (i >= 0 && ui->st.feeds[i].err[0]) {
        note(ui, self, comp, 3, ui->st.feeds[i].err, st->error_fg);
      }
    }
    return;
  }
  static const CTUI_TABLE_COLUMN cols[4] = {
      {"", 2, 0}, {"Date", 10, 0}, {"Feed", 20, 0}, {"Title", 0, 0}};
  static const CTUI_TABLE_COLUMN cols1[3] = {
      {"", 2, 0}, {"Date", 10, 0}, {"Title", 0, 0}};
  int fw = self->w / 5;
  memcpy(ui->list_columns, cols, sizeof cols);
  ui->list_columns[2].width = fw < 12 ? 12 : fw > 24 ? 24 : fw;
  ui->list.columns = one_feed(ui) ? cols1 : ui->list_columns;
  ui->list.column_count = one_feed(ui) ? 3 : 4;
  ui->list.count = ui->nrefs;
  ui->list.cell = cell;
  ui->list.cell_icon = cell_icon;
  ui->list.row_fg = row_fg;
  CTUI_WIDGET tw = *self;
  tw.widget_data = &ui->list;
  ctui_table_render(&tw, comp);
}

/* --- the open item --- */

static int header_line(FEEDS_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       int row, const char *name, const char *value,
                       CTUI_CELL *vc) {
  const CTUI_STYLE *st = &ui->sh->style;
  if (!value || !value[0] || row >= self->h) {
    return row;
  }
  ctui_widget_puts(self, comp, row, 1, name, st->dim_fg, st->bg);
  int x = 8;
  int room = self->w - x - 1;
  if (ctui_utf8_width(value) > room || !vc) {
    ctui_widget_puts_cut(self, comp, row, x, value, room, vc ? vc->fg : st->fg,
                         st->bg);
  } else {
    ctui_widget_puts_cell(self, comp, row, x, value, (size_t)-1, vc);
  }
  return row + 1;
}

static void size_text(long long n, char *out, size_t cap) {
  if (n >= 1 << 20) {
    snprintf(out, cap, "%.1f MB", (double)n / (1 << 20));
  } else if (n >= 1024) {
    snprintf(out, cap, "%lld KB", n / 1024);
  } else {
    snprintf(out, cap, "%lld bytes", n);
  }
}

static void view_render(FEEDS_UI *ui, CTUI_WIDGET *self,
                        CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &ui->sh->style;
  CTUI_WM_FEEDS_FEED *f;
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, ui->view_row, &f);
  if (!it) {
    return;
  }
  CTUI_CELL tc = {.fg = st->title_fg, .bg = st->bg, .attr = CTUI_ATTR_BOLD};
  int row =
      header_line(ui, self, comp, 0, "Title",
                  it->title && it->title[0] ? it->title : "(no title)", &tc);
  row = header_line(ui, self, comp, row, "Feed", ctui_wm_feeds_label(f), NULL);
  row = header_line(ui, self, comp, row, "By", it->author, NULL);
  if (it->date > 0) {
    char d[64];
    time_t t = (time_t)it->date;
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(d, sizeof d, "%a, %d %b %Y %H:%M", &tm);
    row = header_line(ui, self, comp, row, "Date", d, NULL);
  }
  CTUI_CELL lc = {.fg = st->mark_fg, .bg = st->bg, .attr = 0};
  row = header_line(ui, self, comp, row, "Link", it->link, &lc);
  if (it->enc_url) {
    char t[600], sz[32] = "";
    if (it->enc_len > 0) {
      size_text(it->enc_len, sz, sizeof sz);
    }
    char state[160];
    ctui_wm_feeds_rd_media_text(ui, it, state, sizeof state);
    snprintf(t, sizeof t, "%s%s%s \xc2\xb7 %s",
             it->enc_type ? it->enc_type : "a file", sz[0] ? ", " : "", sz,
             state);
    row = header_line(ui, self, comp, row, "Media", t, NULL);
  }
  if (row < self->h) {
    int etched = ctui_wm_appshell_groove(self, row, 0, self->w);
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc(self, comp, row, c, etched ? ' ' : 0x2500, st->dim_fg,
                       st->bg);
    }
    row++;
  }
  if (row >= self->h) {
    return;
  }
  CTUI_WIDGET body = below(self, comp, row);
  body.x += 1;
  body.w -= 2;
  if (body.buf) {
    body.buf += 1;
  }
  ui->mv_area = body;
  ctui_wm_feeds_rd_hide(ui, !ui->view_page,
                        ui->view_page || !ui->item.view.doc);
  if (ui->view_page && ctui_wm_webview_draw(&ui->wv, &body, comp)) {
    /* a failure or a fetch meanwhile: on the status line */
  } else if (ui->view_page && ui->wv.page.err[0]) {
    note(ui, &body, comp, 1, ui->wv.page.err, st->error_fg);
  } else if (ui->view_page) {
    note(ui, &body, comp, 1, "fetching the page…", st->dim_fg);
  } else if (ui->item.view.doc) {
    ctui_wm_feeds_rd_item_draw(ui, &body, comp);
  } else {
    note(ui, &body, comp, 1,
         it->link ? "The feed carries no text: Enter fetches the page, o "
                    "opens it in the browser."
                  : "The feed carries no text.",
         st->dim_fg);
  }
}

void ctui_wm_feeds_rd_main_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FEEDS_UI *ui = self->widget_data;
  ui->mv_area = (CTUI_WIDGET){0};
  if (ui->svc.preview || !ui->view) {
    ctui_wm_feeds_rd_hide(ui, 1, 1);
  }
  if (ui->svc.preview || (!ui->view && (ui->src_kind == SRC_SERVICES ||
                                        ui->src_kind == SRC_LIST))) {
    ctui_wm_feeds_rd_svc_render(ui, self, comp);
  } else if (ui->view) {
    view_render(ui, self, comp);
  } else {
    list_render(ui, self, comp);
  }
}

/* --- the status line --- */

void ctui_wm_feeds_rd_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FEEDS_UI *ui = self->widget_data;
  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  const CTUI_STYLE *st = &ui->sh->style;
  const char *text = ui->status;
  unsigned char fg = ui->status_error ? st->error_fg : st->fg;
  if (!text[0] && ctui_wm_feeds_rd_svc_hint(ui)) {
    fg = st->dim_fg;
    text = ctui_wm_feeds_rd_svc_hint(ui);
  } else if (!text[0]) {
    fg = st->dim_fg;
    text = ui->view && ui->view_page
               ? "q the item's text \xc2\xb7 Tab a link, Enter follows "
                 "\xc2\xb7 \xe2\x8c\xab back \xc2\xb7 r reader mode "
                 "\xc2\xb7 o browser \xc2\xb7 y copy link \xc2\xb7 ^R "
                 "reload"
           : ui->view
               ? "q back \xc2\xb7 n/p next/previous \xc2\xb7 Tab a link, "
                 "Enter opens it (no link: the page) \xc2\xb7 o browser "
                 "\xc2\xb7 s star \xc2\xb7 m unread \xc2\xb7 y copy link "
                 "\xc2\xb7 P/D/d episode"
           : ui->focus == FOCUS_SIDE
               ? "Enter shows \xc2\xb7 a add \xc2\xb7 e rename \xc2\xb7 f "
                 "folder \xc2\xb7 d remove \xc2\xb7 r/R refresh \xc2\xb7 Tab "
                 "the list \xc2\xb7 q quits"
               : "Enter reads \xc2\xb7 m read/unread \xc2\xb7 M all read "
                 "\xc2\xb7 s star \xc2\xb7 o browser \xc2\xb7 P play "
                 "\xc2\xb7 D download \xc2\xb7 d delete it \xc2\xb7 / "
                 "filter \xc2\xb7 a add \xc2\xb7 r/R refresh \xc2\xb7 q "
                 "quits";
  }
  ctui_widget_puts_cut(self, comp, 0, 1, text, self->w - 2, fg, st->bg);
}
