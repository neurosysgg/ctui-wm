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

static int side_width(int cols) {
  int w = cols / 5;
  if (cols < 60) {
    return cols / 3;
  }
  return w < 22 ? 22 : w > 34 ? 34 : w;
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
  self->w = side_width(comp->cols);
  self->h = comp->rows > 2 ? comp->rows - 2 : 1;
}

void ctui_wm_mail_rd_main_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  int sw = side_width(comp->cols);
  self->x = sw;
  self->y = 1;
  self->w = comp->cols - sw > 1 ? comp->cols - sw : 1;
  self->h = comp->rows > 2 ? comp->rows - 2 : 1;
}

void ctui_wm_mail_rd_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = comp->rows - 1;
  self->w = comp->cols;
  self->h = 1;
}

/* row painted in bg from col on */
static void fill(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                 unsigned char bg) {
  for (int c = col; c < self->w; c++) {
    ctui_widget_putc(self, comp, row, c, ' ', g_sh.style.fg, bg);
  }
}

/* self's rows from y on, as a widget of its own */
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

static void note(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                 const char *text, unsigned char fg) {
  ctui_widget_puts_cut(self, comp, row, 1, text, self->w - 2, fg,
                       g_sh.style.bg);
}

/* --- the header --- */

void ctui_wm_mail_rd_header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  char left[1200] = " Mail";
  if (g_writing) {
    snprintf(left, sizeof left, " Mail \xe2\x80\xba %s",
             ctui_wm_mail_wr_title());
  } else if (g_cur >= 0) {
    snprintf(left, sizeof left, " Mail \xe2\x80\xba %s \xe2\x80\xba %s",
             g_acc[g_cur].a->name, g_box_label);
  }
  char right[200] = "";
  if (g_writing) {
    /* nothing: the fields say it */
  } else if (g_cur >= 0 && g_search) {
    ctui_wm_mail_rd_search_summary(right, sizeof right);
  } else if (g_cur >= 0 && g_opening) {
    snprintf(right, sizeof right, "opening…");
  } else if (g_cur >= 0) {
    if (g_unseen > 0) {
      snprintf(right, sizeof right, "%lld unread \xc2\xb7 %lld message%s",
               g_unseen, g_count, g_count == 1 ? "" : "s");
    } else {
      snprintf(right, sizeof right, "%lld message%s", g_count,
               g_count == 1 ? "" : "s");
    }
    if (!g_acc[g_cur].online && g_acc[g_cur].err[0]) {
      snprintf(right, sizeof right, "offline");
    } else if (g_syncing) {
      size_t n = strlen(right);
      snprintf(right + n, sizeof right - n, " \xc2\xb7 updating…");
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

static CTUI_LOOK_PICTO folder_picto(const CTUI_WM_MAIL_FOLDER *f) {
  switch (f->special) {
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
  const CTUI_STYLE *st = &g_sh.style;
  if (g_writing) {
    return;
  }
  int w = self->w - 1; /* the last column: a line to the list */
  if (!ctui_wm_appshell_splitter(self, comp, 0, w, self->h, st->bg)) {
    for (int r = 0; r < self->h; r++) {
      ctui_widget_putc(self, comp, r, w, 0x2502, st->dim_fg, st->bg);
    }
  }
  g_side_page = self->h;
  ctui_wm_mail_rd_side_select(g_side_sel);
  for (int r = 0; r < self->h && g_side_top + r < g_nside; r++) {
    int i = g_side_top + r;
    SROW sr = g_side[i];
    const ACCT *a = &g_acc[sr.acc];
    int sel = i == g_side_sel;
    int hot = sel && g_focus == FOCUS_SIDE;
    unsigned char bg = hot ? st->sel_bg : st->bg;
    CTUI_WIDGET row = *self;
    row.w = w;
    fill(&row, comp, r, 0, bg);
    if (sr.folder < 0) {
      char t[400];
      snprintf(t, sizeof t, "%s %s",
               a->closed ? "\xe2\x96\xb8" : "\xe2\x96\xbe", a->a->name);
      const char *mark = !a->secret                ? " !"
                         : !a->online && a->err[0] ? " !"
                         : !a->listed              ? " …"
                                                   : "";
      int mw = ctui_utf8_width(mark);
      CTUI_CELL c = {.fg = hot ? st->sel_fg : st->title_fg,
                     .bg = bg,
                     .attr = CTUI_ATTR_BOLD};
      int tw = ctui_utf8_width(t);
      int room = w - 1 - mw;
      if (tw > room) {
        ctui_widget_puts_cut(&row, comp, r, 0, t, room, c.fg, bg);
      } else {
        ctui_widget_puts_cell(&row, comp, r, 0, t, (size_t)-1, &c);
      }
      if (mw) {
        ctui_widget_puts(&row, comp, r, (tw < room ? tw : room), mark,
                         hot ? st->sel_fg : st->error_fg, bg);
      }
      /* over the ▸ / ▾ and its space, in a look */
      ctui_wm_appshell_picto(&row, comp, r, 0, w, CTUI_LOOK_PICTO_EXPANDER,
                             !a->closed, 1, 0, -1, NULL, c.fg, bg);
      continue;
    }
    const CTUI_WM_MAIL_FOLDER *f = &a->folders[sr.folder];
    int open = sr.acc == g_cur && !strcmp(f->name, g_box);
    char count[24] = "";
    if (f->unseen > 0) {
      snprintf(count, sizeof count, "%lld", f->unseen);
    }
    int cw = (int)strlen(count);
    int indent = 2 + 2 * f->depth;
    if (indent > w / 2) {
      indent = w / 2;
    }
    unsigned char fg = hot           ? st->sel_fg
                       : f->noselect ? st->dim_fg
                       : open        ? st->title_fg
                                     : st->fg;
    CTUI_CELL c = {
        .fg = fg, .bg = bg, .attr = f->unseen > 0 || open ? CTUI_ATTR_BOLD : 0};
    int room = w - indent - (cw ? cw + 2 : 1);
    if (ctui_drawn_on() && room > 3 + 4 &&
        ctui_wm_appshell_picto(&row, comp, r, indent, room, folder_picto(f),
                               open, 1, 0,
                               f->special == CTUI_WM_MAIL_F_JUNK ? JUNK_RED
                                                                 : -1,
                               NULL, fg, bg)) {
      indent += 3; /* and a space */
      room -= 3;
    }
    char label[300];
    snprintf(label, sizeof label, "%s", f->label);
    if (ctui_utf8_width(label) > room) {
      ctui_widget_puts_cut(&row, comp, r, indent, label, room, fg, bg);
    } else {
      ctui_widget_puts_cell(&row, comp, r, indent, label, (size_t)-1, &c);
    }
    if (cw && w - cw - 1 > indent) {
      ctui_widget_puts(&row, comp, r, w - cw - 1, count,
                       hot ? st->sel_fg : st->mark_fg, bg);
    }
  }
  if (!g_nside) {
    note(self, comp, 0, "no accounts", st->dim_fg);
  }
}

/* --- the list --- */

static int sent_like(const char *box) {
  const CTUI_WM_MAIL_FOLDER *f = ctui_wm_mail_rd_folder(g_cur, box);
  return f && (f->special == CTUI_WM_MAIL_F_SENT ||
               f->special == CTUI_WM_MAIL_F_DRAFTS);
}

/* the hits of several folders get a Folder column before the date */
static int folder_col(void) { return g_search && g_nhit_boxes > 1; }

/* a line's mark: its glyph, its pictogram in *p */
static const char *mark(const CTUI_WM_MAIL_SUMMARY *m, CTUI_LOOK_PICTO *p) {
  static const struct {
    unsigned flag;
    CTUI_LOOK_PICTO picto;
    const char *glyph;
  } MARKS[] = {
      {CTUI_WM_MAIL_SEEN, CTUI_LOOK_PICTO_ENVELOPE, "\xe2\x97\x8f"}, /* unless */
      {CTUI_WM_MAIL_FLAGGED, CTUI_LOOK_PICTO_STAR, "\xe2\x98\x85"},
      {CTUI_WM_MAIL_ANSWERED, CTUI_LOOK_PICTO_REPLY, "\xe2\x86\xa9"},
      {CTUI_WM_MAIL_FORWARDED, CTUI_LOOK_PICTO_FORWARDED, "\xe2\x86\x92"},
  };
  for (size_t i = 0; i < sizeof MARKS / sizeof MARKS[0]; i++) {
    if (!(m->flags & MARKS[i].flag) == (i == 0)) {
      if (p) {
        *p = MARKS[i].picto;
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
  (void)ctx;
  const CTUI_WM_MAIL_SUMMARY *m = ctui_wm_mail_rd_row(row);
  CTUI_LOOK_PICTO p = CTUI_LOOK_PICTO_NONE;
  if (col != 0 || !m || !mark(m, &p)[0]) {
    return 0;
  }
  long tint = p == CTUI_LOOK_PICTO_REPLY || p == CTUI_LOOK_PICTO_FORWARDED
                  ? ARROW_BLUE
                  : -1;
  return ctui_wm_appshell_picto(self, comp, line, x, w, p, 0, 0, 0, tint, NULL,
                                pen->fg, pen->bg);
}

const char *ctui_wm_mail_rd_cell(void *ctx, int row, int col, char *scratch,
                                 size_t cap) {
  (void)ctx;
  const CTUI_WM_MAIL_SUMMARY *m = ctui_wm_mail_rd_row(row);
  if (!m) {
    return col == 2 ? "…" : "";
  }
  switch (col) {
  case 0:
    return mark(m, NULL);
  case 1:
    return sent_like(ctui_wm_mail_rd_row_box(row)) && m->to[0] ? m->to
                                                               : m->from;
  case 2:
    return m->subject[0] ? m->subject : "(no subject)";
  case 3:
    if (folder_col()) {
      const CTUI_WM_MAIL_FOLDER *f =
          ctui_wm_mail_rd_folder(g_cur, ctui_wm_mail_rd_row_box(row));
      return f ? f->label : ctui_wm_mail_rd_row_box(row);
    }
    /* fall through */
  default:
    ctui_wm_mail_date_short(m->date, (long long)time(NULL), scratch, cap);
    return scratch;
  }
}

unsigned char ctui_wm_mail_rd_fg(void *ctx, int row) {
  (void)ctx;
  const CTUI_WM_MAIL_SUMMARY *m = ctui_wm_mail_rd_row(row);
  if (!m) {
    return g_sh.style.dim_fg;
  }
  if (m->flags & CTUI_WM_MAIL_DELETED) {
    return g_sh.style.dim_fg;
  }
  if (!(m->flags & CTUI_WM_MAIL_SEEN)) {
    return g_sh.style.title_fg;
  }
  return m->flags & CTUI_WM_MAIL_FLAGGED ? g_sh.style.mark_fg : 0;
}

static void list_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  char t[800];
  if (g_cur < 0) {
    int any = 0;
    for (int i = 0; i < g_nacc; i++) {
      any |= g_acc[i].secret != NULL;
    }
    note(self, comp, 1,
         any ? "connecting…"
             : "No account has a saved password or token: sign in with "
               "Thunderbird first.",
         any ? st->dim_fg : st->error_fg);
    return;
  }
  if (g_list_err[0]) {
    snprintf(t, sizeof t, "%s: %s", g_box_label, g_list_err);
    note(self, comp, 1, t, st->error_fg);
    return;
  }
  if (g_opening) {
    snprintf(t, sizeof t, "opening %s…", g_box_label);
    note(self, comp, 1, t, st->dim_fg);
    return;
  }
  CTUI_WIDGET area = *self;
  if (g_qedit || g_search) {
    ctui_wm_mail_rd_search_line(self, comp);
    area = below(self, comp, 1);
  }
  g_list_area = area;
  if (ctui_wm_mail_rd_rows() == 0) {
    note(&area, comp, 1,
         g_search ? "Nothing found (yet)." : "No messages here.", st->dim_fg);
    return;
  }
  static CTUI_TABLE_COLUMN cols[5] = {{"", 2, 0},
                                      {"From", 24, 0},
                                      {"Subject", 0, 0},
                                      {"Folder", 14, 0},
                                      {"Date", 10, 1}};
  static CTUI_TABLE_COLUMN cols4[4];
  int fw = area.w / 4;
  cols[1].width = fw < 12 ? 12 : fw > 30 ? 30 : fw;
  cols[1].title = !g_search && sent_like(g_box) ? "To" : "From";
  int bw = area.w / 7;
  cols[3].width = bw < 8 ? 8 : bw > 20 ? 20 : bw;
  if (folder_col()) {
    g_list.columns = cols;
    g_list.column_count = 5;
  } else {
    cols4[0] = cols[0];
    cols4[1] = cols[1];
    cols4[2] = cols[2];
    cols4[3] = cols[4];
    g_list.columns = cols4;
    g_list.column_count = 4;
  }
  ctui_wm_mail_rd_list_fit();
  CTUI_WIDGET tw = area;
  tw.widget_data = &g_list;
  ctui_table_render(&tw, comp);
  ctui_wm_mail_rd_want_rows();
}

/* --- the open message --- */

static int header_line(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                       const char *name, const char *value, CTUI_CELL *vc) {
  const CTUI_STYLE *st = &g_sh.style;
  if (!value || !value[0] || row >= self->h) {
    return row;
  }
  ctui_widget_puts(self, comp, row, 1, name, st->dim_fg, st->bg);
  int x = 10;
  int room = self->w - x - 1;
  if (ctui_utf8_width(value) > room || !vc) {
    ctui_widget_puts_cut(self, comp, row, x, value, room, vc ? vc->fg : st->fg,
                         st->bg);
  } else {
    ctui_widget_puts_cell(self, comp, row, x, value, (size_t)-1, vc);
  }
  return row + 1;
}

static void view_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  const CTUI_WM_MAIL_SUMMARY *m = ctui_wm_mail_rd_row(g_view_row);
  int row = 0;
  if (!g_head_have) {
    if (g_view_err[0]) {
      note(self, comp, 1, g_view_err, st->error_fg);
      return;
    }
    if (m) {
      CTUI_CELL sc = {.fg = st->title_fg, .bg = st->bg, .attr = CTUI_ATTR_BOLD};
      header_line(self, comp, 0, "Subject", m->subject, &sc);
    }
    note(self, comp, 2, "reading…", st->dim_fg);
    return;
  }
  CTUI_CELL sc = {.fg = st->title_fg, .bg = st->bg, .attr = CTUI_ATTR_BOLD};
  row = header_line(self, comp, row, "Subject",
                    g_head.subject[0] ? g_head.subject : "(no subject)", &sc);
  row = header_line(self, comp, row, "From", g_head.from, NULL);
  row = header_line(self, comp, row, "Reply-To", g_head.reply_to, NULL);
  row = header_line(self, comp, row, "To", g_head.to, NULL);
  row = header_line(self, comp, row, "Cc", g_head.cc, NULL);
  if (g_head.date >= 0) {
    char d[64];
    time_t t = (time_t)g_head.date;
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(d, sizeof d, "%a, %d %b %Y %H:%M", &tm);
    row = header_line(self, comp, row, "Date", d, NULL);
  }
  /* the attachments, a window of them around the selected one */
  g_att_row0 = row;
  g_att_rows = 0;
  int first = g_att_sel >= ATT_SHOWN ? g_att_sel - ATT_SHOWN + 1 : 0;
  for (int k = first; k < g_natts && k < first + ATT_SHOWN && row < self->h;
       k++) {
    const CTUI_WM_MAIL_PART *p = &g_head.parts.p[g_atts[k]];
    char size[32], t[600];
    ctui_wm_mail_size(p->size, size, sizeof size);
    snprintf(t, sizeof t, "%s  %s/%s, %s", p->name[0] ? p->name : "(no name)",
             p->type, p->subtype, size);
    int sel = k == g_att_sel;
    if (k == first) {
      ctui_widget_puts(self, comp, row, 1, g_natts == 1 ? "Attached" : "Files",
                       st->dim_fg, st->bg);
    }
    ctui_widget_puts_cut(self, comp, row, 10, t, self->w - 11,
                         sel ? st->sel_fg : st->mark_fg,
                         sel ? st->sel_bg : st->bg);
    row++;
    g_att_rows++;
  }
  if (g_natts > first + ATT_SHOWN && row < self->h) {
    char more[64];
    snprintf(more, sizeof more, "and %d more (a / A)",
             g_natts - first - ATT_SHOWN);
    ctui_widget_puts(self, comp, row++, 10, more, st->dim_fg, st->bg);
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
  g_mv_area = body;
  if (g_view_err[0] || g_body_loading || !g_wv.page.view.doc) {
    ctui_wm_mail_web_hide();
  }
  if (g_view_err[0]) {
    note(&body, comp, 1, g_view_err, st->error_fg);
  } else if (g_body_loading) {
    note(&body, comp, 1, "reading…", st->dim_fg);
  } else if (g_wv.page.view.doc) {
    ctui_wm_mail_web_draw(&body, comp);
  }
}

void ctui_wm_mail_rd_main_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  g_mv_area = (CTUI_WIDGET){0};
  if (g_writing || !g_view) {
    ctui_wm_mail_web_hide();
  }
  if (g_writing) {
    return;
  }
  if (g_view) {
    view_render(self, comp);
  } else {
    list_render(self, comp);
  }
}

/* --- the status line --- */

void ctui_wm_mail_rd_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  const CTUI_STYLE *st = &g_sh.style;
  const char *text = g_status;
  unsigned char fg = g_status_error ? st->error_fg : st->fg;
  if (!text[0] && g_writing) {
    fg = st->dim_fg;
    text = ctui_wm_mail_wr_hint();
  } else if (!text[0]) {
    fg = st->dim_fg;
    int marked = !g_view && g_focus == FOCUS_LIST && ctui_wm_mail_act_marked();
    static char t[200];
    if (marked) {
      snprintf(t, sizeof t,
               "%d marked \xc2\xb7 d Trash \xc2\xb7 e archive \xc2\xb7 m "
               "move \xc2\xb7 u read \xc2\xb7 * flag \xc2\xb7 Esc unmarks",
               marked);
    }
    text =
        g_qedit  ? "Enter searches \xc2\xb7 Esc leaves it \xc2\xb7 "
                   "from: to: subject: body: is:unread since:2w -word a or b"
        : marked ? t
        : g_view ? "r reply \xc2\xb7 R all \xc2\xb7 f forward \xc2\xb7 d "
                   "Trash \xc2\xb7 e archive \xc2\xb7 m move \xc2\xb7 * flag "
                   "\xc2\xb7 u unread \xc2\xb7 q back \xc2\xb7 n/p "
                   "next/previous \xc2\xb7 v HTML/text \xc2\xb7 Tab a link "
                   "\xc2\xb7 a/A attachment, s saves, o opens"
        : g_focus == FOCUS_SIDE
            ? "Enter opens the folder \xc2\xb7 Tab the list \xc2\xb7 c "
              "writes \xc2\xb7 F5 checks \xc2\xb7 q quits"
        : g_search ? "Enter reads \xc2\xb7 w every folder \xc2\xb7 / edit "
                     "\xc2\xb7 Esc back \xc2\xb7 Space marks \xc2\xb7 d Trash "
                     "\xc2\xb7 e archive \xc2\xb7 m move \xc2\xb7 * flag"
                   : "Enter reads \xc2\xb7 / search \xc2\xb7 c writes \xc2\xb7 "
                     "Space marks \xc2\xb7 d Trash \xc2\xb7 e archive \xc2\xb7 "
                     "m move \xc2\xb7 * flag \xc2\xb7 u read \xc2\xb7 z undo "
                     "\xc2\xb7 q quits";
  }
  ctui_widget_puts_cut(self, comp, 0, 1, text, self->w - 2, fg, st->bg);
}
