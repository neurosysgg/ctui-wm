/* ctui-files: field names completed as a query is typed (complete.h's
 * logic) -- in the search's entry, the filter and the form's Also: a
 * list of the names matching the word at the cursor, each with its line
 * of help (what `ctui-files --fields` says), ↑↓ to pick, Tab to write it */
#define _GNU_SOURCE

#include "files_internal.h"

#include <stdio.h>
#include <string.h>

/* meta's fields too once it's there (they're what's worth listing) */
static const CTUI_QUERY_SCHEMA *schema(FILES_UI *ui) {
  return ui->ff.meta ? &ui->ff.schema : &ctui_wm_files_schema;
}

static const char *help(FILES_UI *ui, int field) {
  return ui->ff.meta ? ctui_wm_files_fields_help(&ui->ff, field)
                     : ctui_wm_files_field_help(field);
}

/* owner's entry has the focus now */
static int focused(FILES_UI *ui, int owner) {
  switch (owner) {
  case COMPL_SEARCH:
    return ui->focus == FOCUS_SEARCH && !ui->sf.open;
  case COMPL_FILTER:
    return ui->focus == FOCUS_FILTER && !ui->sf.open;
  case COMPL_ALSO:
    return ui->sf.open && ui->sf.form.focus == ui->sf.row_also;
  default:
    return 0;
  }
}

static int shown(FILES_UI *ui, int owner) {
  return ui->compl.owner == owner && ui->compl.c.n > 0 &&
         !ui->compl.dismissed && focused(ui, owner) && !ui->dlg.open &&
         !ui->go.open;
}

void ctui_wm_files_ui_compl_update(FILES_UI *ui, CTUI_ENTRY *e, int owner) {
  FILES_UI_COMPL *k = &ui->compl;
  ctui_wm_files_ui_meta_load(ui);
  int changed = k->owner != owner || strcmp(k->text, e->buf) != 0;
  size_t start = k->c.start;
  ctui_wm_files_complete(schema(ui), e->buf, e->cursor, &k->c);
  if (changed || start != k->c.start) {
    k->sel = 0;
  }
  if (changed) {
    k->dismissed = 0;
  }
  if (k->sel >= k->c.n) {
    k->sel = 0;
  }
  k->owner = owner;
  snprintf(k->text, sizeof k->text, "%s", e->buf);
}

void ctui_wm_files_ui_compl_close(FILES_UI *ui) {
  ui->compl.owner = COMPL_NONE;
  ui->compl.c.n = 0;
}

int ctui_wm_files_ui_compl_key(FILES_UI *ui, CTUI_ENTRY *e, int owner,
                               const CTUI_KEYPRESS_EVENT_DATA *kp) {
  FILES_UI_COMPL *k = &ui->compl;
  if (!shown(ui, owner)) {
    return 0;
  }
  switch (kp->type) {
  case CTUI_KEY_UP:
    k->sel = (k->sel + k->c.n - 1) % k->c.n;
    return 1;
  case CTUI_KEY_DOWN:
    k->sel = (k->sel + 1) % k->c.n;
    return 1;
  case CTUI_KEY_TAB: {
    size_t cursor;
    if (ctui_wm_files_complete_apply(schema(ui), &k->c, k->sel, e->buf, e->cap,
                                     &cursor) == 0) {
      e->cursor = cursor;
    }
    ctui_wm_files_ui_compl_update(ui, e, owner);
    k->dismissed = 1; /* done: the next edit shows what's left */
    return 1;
  }
  default:
    return 0;
  }
}

void ctui_wm_files_ui_compl_render(FILES_UI *ui, CTUI_WIDGET *self,
                                   CTUI_COMPOSITOR *comp, int ax, int ay,
                                   int owner) {
  if (!shown(ui, owner)) {
    return;
  }
  const FILES_UI_COMPL *k = &ui->compl;
  int w = 0;
  char lines[CTUI_WM_FILES_COMPLETE_MAX][160];
  for (int i = 0; i < k->c.n; i++) {
    int f = k->c.fields[i];
    snprintf(lines[i], sizeof lines[i], "%-12s %s", schema(ui)->fields[f].name,
             help(ui, f));
    int lw = ctui_utf8_width(lines[i]) + 4;
    w = lw > w ? lw : w;
  }
  w = w > 76 ? 76 : w;
  w = w > self->w ? self->w : w;
  int h = k->c.n + 2;
  /* under the entry when it fits, else above it (the status line's) */
  int row = ay + 1 + h <= self->y + self->h ? ay + 1 : ay - h;
  int col = ax + w <= self->x + self->w ? ax : self->x + self->w - w;
  if (row < self->y || w < 20) {
    return;
  }
  row -= self->y;
  col -= self->x;
  ctui_wm_appshell_box(&ui->sh, self, comp, row, col, w, h, NULL, NULL);
  for (int i = 0; i < k->c.n; i++) {
    ctui_wm_appshell_list_row(&ui->sh, self, comp, row + 1 + i, col + 1, w - 2,
                              lines[i], i == k->sel);
  }
}
