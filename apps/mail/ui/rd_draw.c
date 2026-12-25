/* ctui-mail's reader, drawn: the header, the sidebar (accounts and their
 * folders), the list or the open message, the status line */
#define _GNU_SOURCE

#include "ui/reader_internal.h"

#include "look/drawn.h"

#include "mime.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

/* marks' colours that show on a dark list as on the face */
#define ARROW_BLUE 0x4a7fd8L
#define JUNK_RED 0xd03030L

#define ATT_SHOWN 4 /* attachment lines under a message's headers */

/* the sidebar's width: as its splitter (its last column) was dragged */
static int side_width(const MAIL_UI *ui, int cols) {
  int w = cols / 5;
  w = cols < 60 ? cols / 3 : w < 22 ? 22 : w > 34 ? 34 : w;
  return ctui_wm_appshell_split_at(&ui->split, w - 1, 10, cols / 2) + 1;
}

void ctui_wm_mail_rd_header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = 1;
}

void ctui_wm_mail_rd_side_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 1;
  self->w = side_width(self->widget_data, comp->cols);
  self->h = comp->rows > 2 ? comp->rows - 2 : 1;
}

void ctui_wm_mail_rd_main_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  int width = side_width(self->widget_data, comp->cols);
  self->x = width;
  self->y = 1;
  self->w = comp->cols - width > 1 ? comp->cols - width : 1;
  self->h = comp->rows > 2 ? comp->rows - 2 : 1;
}

void ctui_wm_mail_rd_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = comp->rows - 1;
  self->w = comp->cols;
  self->h = 1;
}

/* row painted in bg from col on */
static void fill(MAIL_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                 int col, unsigned char bg) {
  for (int c = col; c < self->w; c++) {
    ctui_widget_putc(self, comp, row, c, ' ', ui->sh->style.fg, bg);
  }
}

/* self's rows from y on, as a widget of its own */
static CTUI_WIDGET below(const CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         int y) {
  CTUI_WIDGET widget = *self;
  widget.y += y;
  widget.h -= y;

  if (widget.buf) {
    widget.buf += (size_t)y * (size_t)comp->cols;
  }

  return widget;
}

static void note(MAIL_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                 const char *text, unsigned char fg) {
  ctui_widget_puts_cut(self, comp, row, 1, text, self->w - 2, fg,
                       ui->sh->style.bg);
}

/* --- the header --- */

void ctui_wm_mail_rd_header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  MAIL_UI *ui = self->widget_data;
  const CTUI_STYLE *style = &ui->sh->style;
  char left[1200] = " Mail";

  if (ui->writing) {
    snprintf(left, sizeof left, " Mail \xe2\x80\xba %s",
             ctui_wm_mail_wr_title(ui));
  }

  else if (ui->cur >= 0) {
    snprintf(left, sizeof left, " Mail \xe2\x80\xba %s \xe2\x80\xba %s",
             ui->acc[ui->cur].a->name, ui->box_label);
  }

  char right[200] = "";
  if (ui->writing) {
    /* nothing: the fields say it */
  }

  else if (ui->cur >= 0 && ui->search) {
    ctui_wm_mail_rd_search_summary(ui, right, sizeof right);
  }

  else if (ui->cur >= 0 && ui->opening) {
    snprintf(right, sizeof right, "opening…");
  }

  else if (ui->cur >= 0) {
    if (ui->unseen > 0) {
      snprintf(right, sizeof right, "%lld unread \xc2\xb7 %lld message%s",
               ui->unseen, ui->count, ui->count == 1 ? "" : "s");
    }

    else {
      snprintf(right, sizeof right, "%lld message%s", ui->count,
               ui->count == 1 ? "" : "s");
    }

    if (!ui->acc[ui->cur].online && ui->acc[ui->cur].err[0]) {
      snprintf(right, sizeof right, "offline");
    }

    else if (ui->syncing) {
      size_t len = strlen(right);
      snprintf(right + len, sizeof right - len, " \xc2\xb7 updating…");
    }
  }

  int width = ctui_utf8_width(right);
  int left_w = self->w - width - 3;

  ctui_widget_puts_cut(self, comp, 0, 0, left, left_w > 0 ? left_w : 0,
                       style->title_fg, style->bg);
  if (width && self->w > width + 2) {
    ctui_widget_puts(self, comp, 0, self->w - width - 1, right, style->dim_fg,
                     style->bg);
  }
}

/* --- the sidebar --- */

static CTUI_LOOK_PICTO folder_picto(const CTUI_WM_MAIL_FOLDER *folder) {
  switch (folder->special) {
  case CTUI_WM_MAIL_F_INBOX:
    return CTUI_LOOK_PICTO_INBOX;
  case CTUI_WM_MAIL_F_DRAFTS:
    return CTUI_LOOK_PICTO_DRAFTS;
  case CTUI_WM_MAIL_F_SENT:
    return CTUI_LOOK_PICTO_SENT;
  case CTUI_WM_MAIL_F_ARCHIVE:
    return CTUI_LOOK_PICTO_ARCHIVE;
  case CTUI_WM_MAIL_F_JUNK:
    return CTUI_LOOK_PICTO_JUNK;
  case CTUI_WM_MAIL_F_TRASH:
    return CTUI_LOOK_PICTO_TRASH;
  case CTUI_WM_MAIL_F_FLAGGED:
    return CTUI_LOOK_PICTO_STAR;
  default:
    return CTUI_LOOK_PICTO_FOLDER;
  }
}

void ctui_wm_mail_rd_side_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  MAIL_UI *ui = self->widget_data;
  const CTUI_STYLE *style = &ui->sh->style;

  if (ui->writing) {
    return;
  }

  int w = self->w - 1; /* the last column: a line to the list */
  if (!ctui_wm_appshell_splitter(self, comp, 0, w, self->h, style->bg)) {
    for (int r = 0; r < self->h; r++) {
      ctui_widget_putc(self, comp, r, w, 0x2502, style->dim_fg, style->bg);
    }
  }

  ui->side_page = self->h;
  ctui_wm_mail_rd_side_select(ui, ui->side_sel);
  /* more folders than fit: a scrollbar before that line */
  ui->side_bar_col =
      w > 8 && ctui_scrollbar_wanted(style, ui->nside, self->h) ? --w : -1;

  if (ui->side_bar_col >= 0) {
    ctui_scrollbar_render(self, comp, style, 0, w, self->h, ui->nside, self->h,
                          ui->side_top);
  }

  for (int r = 0; r < self->h && ui->side_top + r < ui->nside; r++) {
    int i = ui->side_top + r;
    SROW side_row = ui->side[i];
    const ACCT *account = &ui->acc[side_row.acc];
    int sel = i == ui->side_sel;
    int hot = sel && ui->focus == FOCUS_SIDE;
    unsigned char bg = hot ? style->sel_bg : style->bg;
    CTUI_WIDGET row = *self;

    row.w = w;
    fill(ui, &row, comp, r, 0, bg);

    if (side_row.folder < 0) {
      char text[400];
      snprintf(text, sizeof text, "%s %s",
               account->closed ? "\xe2\x96\xb8" : "\xe2\x96\xbe",
               account->a->name);
      const char *mark = !account->secret                      ? " !"
                         : !account->online && account->err[0] ? " !"
                         : !account->listed                    ? " …"
                                                               : "";
      int width = ctui_utf8_width(mark);
      CTUI_CELL cell = {.fg = hot ? style->sel_fg : style->title_fg,
                        .bg = bg,
                        .attr = CTUI_ATTR_BOLD};
      int text_w = ctui_utf8_width(text);
      int room = w - 1 - width;

      if (text_w > room) {
        ctui_widget_puts_cut(&row, comp, r, 0, text, room, cell.fg, bg);
      }

      else {
        ctui_widget_puts_cell(&row, comp, r, 0, text, (size_t)-1, &cell);
      }

      if (width) {
        ctui_widget_puts(&row, comp, r, (text_w < room ? text_w : room), mark,
                         hot ? style->sel_fg : style->error_fg, bg);
      }

      /* over the ▸ / ▾ and its space, in a look */
      ctui_wm_appshell_picto(&row, comp, r, 0, w, CTUI_LOOK_PICTO_EXPANDER,
                             !account->closed, 1, 0, -1, NULL, cell.fg, bg);
      continue;
    }

    const CTUI_WM_MAIL_FOLDER *folder = &account->folders[side_row.folder];
    int open = side_row.acc == ui->cur && !strcmp(folder->name, ui->box);
    char count[24] = "";

    if (folder->unseen > 0) {
      snprintf(count, sizeof count, "%lld", folder->unseen);
    }

    int len = (int)strlen(count);
    int indent = 2 + 2 * folder->depth;

    if (indent > w / 2) {
      indent = w / 2;
    }

    unsigned char fg = hot                ? style->sel_fg
                       : folder->noselect ? style->dim_fg
                       : open             ? style->title_fg
                                          : style->fg;
    CTUI_CELL cell = {.fg = fg,
                      .bg = bg,
                      .attr = folder->unseen > 0 || open ? CTUI_ATTR_BOLD : 0};
    int room = w - indent - (len ? len + 2 : 1);

    if (ctui_drawn_on() && room > 3 + 4 &&
        ctui_wm_appshell_picto(
            &row, comp, r, indent, room, folder_picto(folder), open, 1, 0,
            folder->special == CTUI_WM_MAIL_F_JUNK ? JUNK_RED : -1, NULL, fg,
            bg)) {
      indent += 3; /* and a space */
      room -= 3;
    }

    char label[300];
    snprintf(label, sizeof label, "%s", folder->label);

    if (ctui_utf8_width(label) > room) {
      ctui_widget_puts_cut(&row, comp, r, indent, label, room, fg, bg);
    }

    else {
      ctui_widget_puts_cell(&row, comp, r, indent, label, (size_t)-1, &cell);
    }

    if (len && w - len - 1 > indent) {
      ctui_widget_puts(&row, comp, r, w - len - 1, count,
                       hot ? style->sel_fg : style->mark_fg, bg);
    }
  }

  if (!ui->nside) {
    note(ui, self, comp, 0, "no accounts", style->dim_fg);
  }
}

/* --- the list --- */

static int sent_like(MAIL_UI *ui, const char *box) {
  const CTUI_WM_MAIL_FOLDER *folder = ctui_wm_mail_rd_folder(ui, ui->cur, box);
  return folder && (folder->special == CTUI_WM_MAIL_F_SENT ||
                    folder->special == CTUI_WM_MAIL_F_DRAFTS);
}

/* the hits of several folders get a Folder column before the date */
static int folder_col(MAIL_UI *ui) { return ui->search && ui->nhit_boxes > 1; }

/* a line's mark: its glyph, its pictogram in *look_picto */
static const char *mark(const CTUI_WM_MAIL_SUMMARY *summary,
                        CTUI_LOOK_PICTO *look_picto) {
  static const struct {
    unsigned flag;
    CTUI_LOOK_PICTO picto;
    const char *glyph;
  } MARKS[] = {
      {CTUI_WM_MAIL_SEEN, CTUI_LOOK_PICTO_ENVELOPE,
       "\xe2\x97\x8f"}, /* unless */
      {CTUI_WM_MAIL_FLAGGED, CTUI_LOOK_PICTO_STAR, "\xe2\x98\x85"},
      {CTUI_WM_MAIL_ANSWERED, CTUI_LOOK_PICTO_REPLY, "\xe2\x86\xa9"},
      {CTUI_WM_MAIL_FORWARDED, CTUI_LOOK_PICTO_FORWARDED, "\xe2\x86\x92"},
  };
  for (size_t i = 0; i < sizeof MARKS / sizeof MARKS[0]; i++) {
    if (!(summary->flags & MARKS[i].flag) == (i == 0)) {
      if (look_picto) {
        *look_picto = MARKS[i].picto;
      }

      return MARKS[i].glyph;
    }
  }

  return "";
}

/* the mark column's pictogram (in a look) */
int ctui_wm_mail_rd_cell_icon(void *ctx, int row, int col, CTUI_WIDGET *self,
                              CTUI_COMPOSITOR *comp, int line, int x, int w,
                              const CTUI_CELL *pen) {
  MAIL_UI *ui = ctx;
  const CTUI_WM_MAIL_SUMMARY *summary = ctui_wm_mail_rd_row(ui, row);
  CTUI_LOOK_PICTO picto = CTUI_LOOK_PICTO_NONE;

  if (col != 0 || !summary || !mark(summary, &picto)[0]) {
    return 0;
  }

  long tint =
      picto == CTUI_LOOK_PICTO_REPLY || picto == CTUI_LOOK_PICTO_FORWARDED
          ? ARROW_BLUE
          : -1;
  return ctui_wm_appshell_picto(self, comp, line, x, w, picto, 0, 0, 0, tint,
                                NULL, pen->fg, pen->bg);
}

const char *ctui_wm_mail_rd_cell(void *ctx, int row, int col, char *scratch,
                                 size_t cap) {
  MAIL_UI *ui = ctx;
  const CTUI_WM_MAIL_SUMMARY *summary = ctui_wm_mail_rd_row(ui, row);

  if (!summary) {
    return col == 2 ? "…" : "";
  }

  switch (col) {
  case 0:
    return mark(summary, NULL);
  case 1:
    return sent_like(ui, ctui_wm_mail_rd_row_box(ui, row)) && summary->to[0]
               ? summary->to
               : summary->from;
  case 2:
    return summary->subject[0] ? summary->subject : "(no subject)";
  case 3:
    if (folder_col(ui)) {
      const CTUI_WM_MAIL_FOLDER *folder =
          ctui_wm_mail_rd_folder(ui, ui->cur, ctui_wm_mail_rd_row_box(ui, row));
      return folder ? folder->label : ctui_wm_mail_rd_row_box(ui, row);
    }

    /* fall through */
  default:
    ctui_wm_mail_date_short(summary->date, (long long)time(NULL), scratch, cap);
    return scratch;
  }
}

unsigned char ctui_wm_mail_rd_fg(void *ctx, int row) {
  MAIL_UI *ui = ctx;
  const CTUI_WM_MAIL_SUMMARY *summary = ctui_wm_mail_rd_row(ui, row);

  if (!summary) {
    return ui->sh->style.dim_fg;
  }

  if (summary->flags & CTUI_WM_MAIL_DELETED) {
    return ui->sh->style.dim_fg;
  }

  if (!(summary->flags & CTUI_WM_MAIL_SEEN)) {
    return ui->sh->style.title_fg;
  }

  return summary->flags & CTUI_WM_MAIL_FLAGGED ? ui->sh->style.mark_fg : 0;
}

static void list_render(MAIL_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh->style;
  char text[800];

  if (ui->cur < 0) {
    int any = 0;
    for (int i = 0; i < ui->nacc; i++) {
      any |= ui->acc[i].secret != NULL;
    }

    note(ui, self, comp, 1,
         any ? "connecting…"
             : "No account has a saved password or token: sign in with "
               "Thunderbird first.",
         any ? style->dim_fg : style->error_fg);
    return;
  }

  if (ui->list_err[0]) {
    snprintf(text, sizeof text, "%s: %s", ui->box_label, ui->list_err);
    note(ui, self, comp, 1, text, style->error_fg);
    return;
  }

  if (ui->opening) {
    snprintf(text, sizeof text, "opening %s…", ui->box_label);
    note(ui, self, comp, 1, text, style->dim_fg);
    return;
  }

  CTUI_WIDGET area = *self;
  if (ui->qedit || ui->search) {
    ctui_wm_mail_rd_search_line(ui, self, comp);
    area = below(self, comp, 1);
  }

  ui->list_area = area;
  if (ctui_wm_mail_rd_rows(ui) == 0) {
    note(ui, &area, comp, 1,
         ui->search ? "Nothing found (yet)." : "No messages here.",
         style->dim_fg);
    return;
  }

  static const CTUI_TABLE_COLUMN COLS[5] = {{"", 2, 0},
                                            {"From", 24, 0},
                                            {"Subject", 0, 0},
                                            {"Folder", 14, 0},
                                            {"Date", 10, 1}};
  CTUI_TABLE_COLUMN *cols = ui->list_cols;
  CTUI_TABLE_COLUMN *cols4 = ui->list_cols4;
  memcpy(cols, COLS, sizeof COLS);
  int frame_w = area.w / 4;

  cols[1].width = frame_w < 12 ? 12 : frame_w > 30 ? 30 : frame_w;
  cols[1].title = !ui->search && sent_like(ui, ui->box) ? "To" : "From";
  int box_w = area.w / 7;

  cols[3].width = box_w < 8 ? 8 : box_w > 20 ? 20 : box_w;
  if (folder_col(ui)) {
    ui->list.columns = cols;
    ui->list.column_count = 5;
  }

  else {
    cols4[0] = cols[0];
    cols4[1] = cols[1];
    cols4[2] = cols[2];
    cols4[3] = cols[4];
    ui->list.columns = cols4;
    ui->list.column_count = 4;
  }

  ctui_wm_mail_rd_list_fit(ui);
  CTUI_WIDGET list_area = area;

  list_area.widget_data = &ui->list;
  ctui_table_render(&list_area, comp);
  ctui_wm_mail_rd_want_rows(ui);
}

/* --- the open message --- */

static int header_line(MAIL_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       int row, const char *name, const char *value,
                       CTUI_CELL *cell) {
  const CTUI_STYLE *style = &ui->sh->style;
  if (!value || !value[0] || row >= self->h) {
    return row;
  }

  ctui_widget_puts(self, comp, row, 1, name, style->dim_fg, style->bg);
  int x = 10;
  int room = self->w - x - 1;

  if (ctui_utf8_width(value) > room || !cell) {
    ctui_widget_puts_cut(self, comp, row, x, value, room,
                         cell ? cell->fg : style->fg, style->bg);
  }

  else {
    ctui_widget_puts_cell(self, comp, row, x, value, (size_t)-1, cell);
  }

  return row + 1;
}

static void view_render(MAIL_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh->style;
  const CTUI_WM_MAIL_SUMMARY *summary = ctui_wm_mail_rd_row(ui, ui->view_row);
  int row = 0;

  if (!ui->head_have) {
    if (ui->view_err[0]) {
      note(ui, self, comp, 1, ui->view_err, style->error_fg);
      return;
    }

    if (summary) {
      CTUI_CELL title_cell = {
          .fg = style->title_fg, .bg = style->bg, .attr = CTUI_ATTR_BOLD};
      header_line(ui, self, comp, 0, "Subject", summary->subject, &title_cell);
    }

    note(ui, self, comp, 2, "reading…", style->dim_fg);
    return;
  }

  CTUI_CELL title_cell = {
      .fg = style->title_fg, .bg = style->bg, .attr = CTUI_ATTR_BOLD};
  row = header_line(ui, self, comp, row, "Subject",
                    ui->head.subject[0] ? ui->head.subject : "(no subject)",
                    &title_cell);
  row = header_line(ui, self, comp, row, "From", ui->head.from, NULL);
  row = header_line(ui, self, comp, row, "Reply-To", ui->head.reply_to, NULL);
  row = header_line(ui, self, comp, row, "To", ui->head.to, NULL);
  row = header_line(ui, self, comp, row, "Cc", ui->head.cc, NULL);

  if (ui->head.date >= 0) {
    char date_text[64];
    time_t when = (time_t)ui->head.date;
    struct tm tm;
    localtime_r(&when, &tm);
    strftime(date_text, sizeof date_text, "%a, %d %b %Y %H:%M", &tm);
    row = header_line(ui, self, comp, row, "Date", date_text, NULL);
  }

  /* the attachments, a window of them around the selected one */
  ui->att_row0 = row;
  ui->att_rows = 0;
  int first = ui->att_sel >= ATT_SHOWN ? ui->att_sel - ATT_SHOWN + 1 : 0;

  for (int k = first; k < ui->natts && k < first + ATT_SHOWN && row < self->h;
       k++) {
    const CTUI_WM_MAIL_PART *part = &ui->head.parts.p[ui->atts[k]];
    char size[32];
    char text[600];

    ctui_wm_mail_size(part->size, size, sizeof size);
    snprintf(text, sizeof text, "%s  %s/%s, %s",
             part->name[0] ? part->name : "(no name)", part->type,
             part->subtype, size);
    int sel = k == ui->att_sel;

    if (k == first) {
      ctui_widget_puts(self, comp, row, 1,
                       ui->natts == 1 ? "Attached" : "Files", style->dim_fg,
                       style->bg);
    }

    ctui_widget_puts_cut(self, comp, row, 10, text, self->w - 11,
                         sel ? style->sel_fg : style->mark_fg,
                         sel ? style->sel_bg : style->bg);
    row++;
    ui->att_rows++;
  }

  if (ui->natts > first + ATT_SHOWN && row < self->h) {
    char more[64];
    snprintf(more, sizeof more, "and %d more (a / A)",
             ui->natts - first - ATT_SHOWN);
    ctui_widget_puts(self, comp, row++, 10, more, style->dim_fg, style->bg);
  }

  if (row < self->h) {
    int etched = ctui_wm_appshell_groove(self, row, 0, self->w);
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc(self, comp, row, c, etched ? ' ' : 0x2500, style->dim_fg,
                       style->bg);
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
  if (ui->view_err[0] || ui->body_loading || !ui->wv.page.view.doc) {
    ctui_wm_mail_web_hide(ui);
  }

  if (ui->view_err[0]) {
    note(ui, &body, comp, 1, ui->view_err, style->error_fg);
  }

  else if (ui->body_loading) {
    note(ui, &body, comp, 1, "reading…", style->dim_fg);
  }

  else if (ui->wv.page.view.doc) {
    ctui_wm_mail_web_draw(ui, &body, comp);
  }
}

void ctui_wm_mail_rd_main_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  MAIL_UI *ui = self->widget_data;
  ui->mv_area = (CTUI_WIDGET){0};

  if (ui->writing || !ui->view) {
    ctui_wm_mail_web_hide(ui);
  }

  if (ui->writing) {
    return;
  }

  if (ui->view) {
    view_render(ui, self, comp);
  }

  else {
    list_render(ui, self, comp);
  }
}

/* --- the status line --- */

void ctui_wm_mail_rd_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  MAIL_UI *ui = self->widget_data;
  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  const CTUI_STYLE *style = &ui->sh->style;
  const char *text = ui->status;
  unsigned char fg = ui->status_error ? style->error_fg : style->fg;

  if (!text[0] && ui->writing) {
    fg = style->dim_fg;
    text = ctui_wm_mail_wr_hint(ui);
  }

  else if (!text[0]) {
    fg = style->dim_fg;
    int marked =
        !ui->view && ui->focus == FOCUS_LIST && ctui_wm_mail_act_marked(ui);
    char *title = ui->hint;

    if (marked) {
      snprintf(title, sizeof ui->hint,
               "%d marked \xc2\xb7 d Trash \xc2\xb7 e archive \xc2\xb7 m "
               "move \xc2\xb7 u read \xc2\xb7 * flag \xc2\xb7 Esc unmarks",
               marked);
    }

    text =
        ui->qedit  ? "Enter searches \xc2\xb7 Esc leaves it \xc2\xb7 "
                     "from: to: subject: body: is:unread since:2w -word a or b"
        : marked   ? title
        : ui->view ? "r reply \xc2\xb7 R all \xc2\xb7 f forward \xc2\xb7 d "
                     "Trash \xc2\xb7 e archive \xc2\xb7 m move \xc2\xb7 * flag "
                     "\xc2\xb7 u unread \xc2\xb7 q back \xc2\xb7 n/p "
                     "next/previous \xc2\xb7 v HTML/text \xc2\xb7 Tab a link "
                     "\xc2\xb7 a/A attachment, s saves, o opens"
        : ui->focus == FOCUS_SIDE
            ? "Enter opens the folder \xc2\xb7 Tab the list \xc2\xb7 c "
              "writes \xc2\xb7 F5 checks \xc2\xb7 q quits"
        : ui->search
            ? "Enter reads \xc2\xb7 w every folder \xc2\xb7 / edit "
              "\xc2\xb7 Esc back \xc2\xb7 Space marks \xc2\xb7 d Trash "
              "\xc2\xb7 e archive \xc2\xb7 m move \xc2\xb7 * flag"
            : "Enter reads \xc2\xb7 / search \xc2\xb7 c writes \xc2\xb7 "
              "Space marks \xc2\xb7 d Trash \xc2\xb7 e archive \xc2\xb7 "
              "m move \xc2\xb7 * flag \xc2\xb7 u read \xc2\xb7 z undo "
              "\xc2\xb7 q quits";
  }

  ctui_widget_puts_cut(self, comp, 0, 1, text, self->w - 2, fg, style->bg);
}
