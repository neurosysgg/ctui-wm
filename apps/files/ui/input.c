/* ctui-files: keys, the mouse, kitty's drag and drop (dnd.h) */
#define _GNU_SOURCE

#include "files_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* --- input --- */

static int filter_key(FILES_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (ctui_wm_files_ui_compl_key(ui, &ui->filter, COMPL_FILTER, keypress)) {
    if (keypress->type == CTUI_KEY_TAB) {
      /* the text changed: filter again */
      ctui_wm_files_ui_fields(ui, ui->dir.filter);
      ctui_wm_files_ui_review(ui);
    }

    return 1;
  }

  if (keypress->type == CTUI_KEY_ESC) {
    ctui_wm_files_ui_compl_close(ui);
    ctui_entry_clear(&ui->filter);
    ui->focus = FOCUS_TABLE;
    ctui_wm_files_ui_review(ui);

    return 1;
  }

  if (keypress->type == CTUI_KEY_ENTER || keypress->type == CTUI_KEY_DOWN ||
      keypress->type == CTUI_KEY_UP) {
    ctui_wm_files_ui_compl_close(ui);
    ui->focus = FOCUS_TABLE;

    if (keypress->type != CTUI_KEY_ENTER) {
      ctui_table_key(&ui->table, keypress);
      ctui_wm_files_ui_preview_update(ui);
    }

    return 1;
  }

  size_t len = strlen(ui->dir.filter);
  if (!ctui_entry_key(&ui->filter, keypress)) {
    return 0;
  }

  ctui_wm_files_ui_compl_update(ui, &ui->filter, COMPL_FILTER);
  if (strlen(ui->dir.filter) != len) {
    ctui_wm_files_ui_fields(ui, ui->dir.filter);
    ctui_wm_files_view(&ui->dir);
    ui->table.selected = 0;
    ui->table.scroll = 0;
    ctui_wm_files_ui_table_sync(ui);
    ui->pv_name[0] = '\0';
    ctui_wm_files_ui_preview_update(ui);
  }

  return 1;
}

static int table_key(FILES_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  uint32_t ch = keypress->type == CTUI_KEY_CHAR ? keypress->ch : 0;
  if (ctui_wm_files_ui_in_trash(ui) && !ui->choose) {
    if (ch == 'u') {
      ctui_wm_files_ui_restore(ui);
      return 1;
    }

    if (ch == 'E') {
      ctui_wm_files_ui_empty_ask(ui);
      return 1;
    }

    if (ch == 'd' || keypress->type == CTUI_KEY_DELETE) {
      ctui_wm_files_ui_delete_ask(ui); /* from the trash: for good */
      return 1;
    }

    /* nothing goes into the trash but by trashing */
    if ((ch && strchr("pnrx\x16\x18", (int)ch)) ||
        keypress->type == CTUI_KEY_F2 || keypress->type == CTUI_KEY_F7) {
      ctui_wm_files_ui_status(ui, "not in the trash: u restores, y copies out");
      return 1;
    }
  }

  if (in_archive(ui)) {
    if (ch == 'X') {
      ctui_wm_files_ui_arc_extract_here(ui);
      return 1;
    }

    if (ch == 0x12) {
      /* ctrl+r: the archive read again */
      char file[PATH_MAX];
      char inner[PATH_MAX];

      snprintf(file, sizeof file, "%s", ui->arc.file);
      snprintf(inner, sizeof inner, "%s", ui->arc.inner);

      if (ctui_wm_files_ui_arc_open(ui, file) == 0 && inner[0]) {
        ctui_wm_files_ui_arc_go(ui, inner, NULL);
      }

      return 1;
    }

    /* read-only: nothing is written into an archive */
    if ((ch && strchr("xpnrdDe\x16\x18", (int)ch)) ||
        keypress->type == CTUI_KEY_F2 || keypress->type == CTUI_KEY_F7 ||
        keypress->type == CTUI_KEY_DELETE) {
      ctui_wm_files_ui_status(
          ui, "an archive is read-only: X extracts, y copies out");
      return 1;
    }
  }

  if (ui->choose) {
    /* a chooser picks; it doesn't copy, move or delete */
    if (ch == 0x13 || keypress->type == CTUI_KEY_F10) {
      /* ctrl+s */
      ctui_wm_files_ui_choose_accept(ui);
      return 1;
    }

    if (ch == 'f') {
      ctui_wm_files_ui_choose_filter_next(ui);
      return 1;
    }

    if ((ch && strchr("yxpdDre\x03\x18\x16", (int)ch)) ||
        keypress->type == CTUI_KEY_DELETE || keypress->type == CTUI_KEY_F2) {
      return 1;
    }

    CTUI_WM_FILE *file = ctui_wm_files_ui_selected(ui);
    if (ui->choose == CTUI_WM_FILES_CHOOSE_SAVE &&
        keypress->type == CTUI_KEY_ENTER) {
      /* Enter saves, as the footer says: on a file under its name, on a
       * folder into the one shown (Right goes into it); a result's name
       * is its path from the search's start */
      if (file && !file->is_dir) {
        const char *base = strrchr(file->name, '/');
        ctui_entry_set(&ui->save_entry, base ? base + 1 : file->name);
      }

      ctui_wm_files_ui_choose_accept(ui);
      return 1;
    }

    if (file && !file->is_dir &&
        (keypress->type == CTUI_KEY_ENTER || keypress->type == CTUI_KEY_RIGHT ||
         ch == 'l')) {
      if (ui->choose == CTUI_WM_FILES_CHOOSE_SAVE) {
        const char *base = strrchr(file->name, '/');
        ctui_entry_set(&ui->save_entry, base ? base + 1 : file->name);
      }

      if (!ctui_wm_files_ui_choosing_dir(ui)) {
        ctui_wm_files_ui_choose_accept(ui);
      }

      return 1;
    }
  }

  if (keypress->type == CTUI_KEY_RIGHT || ch == 'l') {
    ctui_wm_files_ui_open_selected(ui);
    return 1;
  }

  if (keypress->type == CTUI_KEY_LEFT || ch == 'h' || ch == 0x7f ||
      ch == 0x08) {
    ctui_wm_files_ui_go_up(ui);
    return 1;
  }

  if (keypress->type == CTUI_KEY_F2) {
    ctui_wm_files_ui_rename_ask(ui);
    return 1;
  }

  if (keypress->type == CTUI_KEY_F7) {
    ctui_wm_files_ui_mkdir_ask(ui);
    return 1;
  }

  if (keypress->type == CTUI_KEY_DELETE) {
    if (keypress->mods & CTUI_MOD_SHIFT) {
      ctui_wm_files_ui_delete_ask(ui);
    }

    else {
      ctui_wm_files_ui_trash(ui);
    }

    return 1;
  }

  switch (ch) {
  case 'y':
  case 0x03: /* ctrl+c */
    ctui_wm_files_ui_clip_set(ui, CTUI_WM_FILES_COPY);
    return 1;
  case 'x':
  case 0x18: /* ctrl+x */
    ctui_wm_files_ui_clip_set(ui, CTUI_WM_FILES_CUT);
    return 1;
  case 'p':
  case 0x16: /* ctrl+v */
    ctui_wm_files_ui_paste(ui);
    return 1;
  case 'r':
    ctui_wm_files_ui_rename_ask(ui);
    return 1;
  case 'n':
    ctui_wm_files_ui_mkdir_ask(ui);
    return 1;
  case 'd':
    ctui_wm_files_ui_trash(ui);
    return 1;
  case 'D':
    ctui_wm_files_ui_delete_ask(ui);
    return 1;
  case 0x01: /* ctrl+a */
    ctui_wm_files_ui_mark_all(ui);
    return 1;
  case '/':
    ctui_wm_files_ui_search_open(ui);
    return 1;
  case 'F':
    ctui_wm_files_ui_form_open(ui);
    return 1;
  case 'I':
    ctui_wm_files_ui_index_rebuild(ui, 1);
    return 1;
  case 't':
    ctui_wm_files_ui_tags_open(ui);
    return 1;
  case 0x13: /* ctrl+s: the search shown, saved (a chooser's accepts) */
    if (ui->srch.active) {
      ctui_wm_files_ui_save_ask(ui, ui->srch.query, ui->srch.root);
    }

    else {
      ctui_wm_files_ui_status(ui, "ctrl+s saves a search: run one first "
                                  "(/ or F)");
    }

    return 1;
  case 0x06: /* ctrl+f: the folder's (or the results') filter */
    ui->focus = FOCUS_FILTER;
    ui->filter.cursor = strlen(ui->dir.filter);
    return 1;
  case '.':
    ui->dir.hidden = !ui->dir.hidden;
    if (ui->srch.active) {
      /* the walk itself leaves dot entries out: run again */
      ui->srch.folder.hidden = ui->dir.hidden;
      ctui_wm_files_ui_search_start(ui);
    }

    else {
      ctui_wm_files_ui_review(ui);
    }

    ctui_wm_files_ui_status(ui, ui->dir.hidden ? "showing hidden files"
                                               : "hiding hidden files");
    return 1;
  case 's': {
    static const char *const by[] = {"name", "size", "time"};
    ui->dir.sort = (ui->dir.sort + 1) % 3;
    ui->dir.desc = 0;
    ctui_wm_files_ui_review(ui);
    ctui_wm_files_ui_status(ui, "sorted by %s", by[ui->dir.sort]);

    return 1;
  }

  case 'S':
    ui->dir.desc = !ui->dir.desc;
    ctui_wm_files_ui_review(ui);
    return 1;
  case '~':
    ui->dir.filter[0] = '\0';
    ctui_wm_files_ui_go(ui, ui->home, NULL);
    return 1;
  case 'e':
    ctui_wm_files_ui_edit_selected(ui);
    return 1;
  case 'g':
    ctui_wm_files_ui_git_here(ui);
    return 1;
  case 0x12: /* ctrl+r */
    ctui_wm_files_ui_refresh(ui, NULL);
    if (!ui->srch.active) {
      ctui_wm_files_ui_status(ui, "reloaded");
    }

    return 1;
  case 'o':
    ctui_wm_files_ui_search_reveal(ui);
    return 1;
  case '-':
    ctui_wm_files_ui_go_up(ui);
    return 1;
  case 'j':
  case 'k': {
    CTUI_KEYPRESS_EVENT_DATA arrow = {.type = ch == 'j' ? CTUI_KEY_DOWN
                                                        : CTUI_KEY_UP};
    keypress = &arrow;
    int what = ctui_table_key(&ui->table, keypress);

    ctui_wm_files_ui_preview_update(ui);
    return what != CTUI_TABLE_NONE;
  }

  default:
    break;
  }

  int what = ctui_table_key(&ui->table, keypress);
  if (what == CTUI_TABLE_ACTIVATE) {
    ctui_wm_files_ui_open_selected(ui);
  }

  else if (what == CTUI_TABLE_MARK) {
    ctui_wm_files_ui_marks_from_table(ui);
    ctui_wm_files_ui_preview_update(ui);
  }

  else if (what == CTUI_TABLE_MOVED) {
    ui->status[0] = '\0';
    ctui_wm_files_ui_preview_update(ui);
  }

  return what != CTUI_TABLE_NONE;
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  FILES_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *keypress = event->event_data;

  if (ui->dlg.open) {
    int what = ctui_dialog_key(&ui->dlg, keypress);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      ctui_wm_files_ui_dialog_done(
          ui, what == CTUI_DIALOG_CHOSEN ? ui->dlg.focus : -1);
    }

    return 1;
  }

  if (ui->go.open) {
    return ctui_wm_files_ui_go_key(ui, keypress);
  }

  if (ui->sf.open) {
    return ctui_wm_files_ui_form_key(ui, keypress);
  }

  if (ui->tg.open) {
    return ctui_wm_files_ui_tags_key(ui, keypress);
  }

  int quit = keypress->type == CTUI_KEY_CHAR &&
             (keypress->ch == 0x03
                  ? ui->focus != FOCUS_TABLE || !ctui_wm_files_ui_selected(ui)
                  : keypress->ch == 'q' && ui->focus != FOCUS_FILTER &&
                        ui->focus != FOCUS_SEARCH);
  if (quit && ui->job.from_child >= 0 && !ui->quit_armed) {
    ui->quit_armed = 1;
    ctui_wm_files_ui_status(ui, "%s is still running: q again stops it",
                            ctui_wm_files_ui_job_verb(ui, ui->job.kind, 0));
    return 1;
  }

  if (quit) {
    if (ui->job.from_child >= 0) {
      ctui_wm_files_job_cancel(&ui->job);
      return 1; /* quits once the job's child is done (job_end) */
    }

    ctui_wm_files_ui_quit_app(ui);
    return 0;
  }

  ui->quit_armed = 0;
  if (ui->focus == FOCUS_FILTER) {
    return filter_key(ui, keypress);
  }

  if (ui->focus == FOCUS_SEARCH) {
    return ctui_wm_files_ui_search_key(ui, keypress);
  }

  if (ui->focus == FOCUS_NAME) {
    if (keypress->type == CTUI_KEY_ENTER) {
      ctui_wm_files_ui_choose_accept(ui);
      return 1;
    }

    if (keypress->type == CTUI_KEY_ESC) {
      ctui_wm_files_ui_quit_app(ui);
      return 0;
    }

    if (keypress->type == CTUI_KEY_UP || keypress->type == CTUI_KEY_DOWN ||
        keypress->type == CTUI_KEY_TAB || keypress->type == CTUI_KEY_BACKTAB) {
      ui->focus = FOCUS_TABLE;
      return 1;
    }

    if (keypress->type == CTUI_KEY_CHAR && keypress->ch == 0x13) {
      ctui_wm_files_ui_choose_accept(ui);
      return 1;
    }

    return ctui_entry_key(&ui->save_entry, keypress);
  }

  /* anywhere but in a text field: go to, tabs */
  uint32_t gch = keypress->type == CTUI_KEY_CHAR ? keypress->ch : 0;
  if (gch == ':') {
    ctui_wm_files_ui_go_open(ui);
    return 1;
  }

  if (!ui->choose && gch == 0x14) {
    /* ctrl+t */
    ctui_wm_files_ui_tab_new(ui);
    return 1;
  }

  if (!ui->choose && gch == 0x17) {
    /* ctrl+w */
    ctui_wm_files_ui_tab_close(ui, ui->tab_cur);
    return 1;
  }

  if (!ui->choose && (gch == '[' || gch == ']') && ui->tab_count > 1) {
    ctui_wm_files_ui_tab_switch(
        ui,
        (ui->tab_cur + (gch == ']' ? 1 : ui->tab_count - 1)) % ui->tab_count);
    return 1;
  }

  if (!ui->choose && gch >= '1' && gch <= '9' &&
      (keypress->mods & CTUI_MOD_ALT)) {
    ctui_wm_files_ui_tab_switch(ui, (int)(gch - '1'));
    return 1;
  }

  if (keypress->type == CTUI_KEY_TAB || keypress->type == CTUI_KEY_BACKTAB) {
    int order[] = {FOCUS_TABLE, FOCUS_PREVIEW, FOCUS_PLACES, FOCUS_NAME};
    int total = 0;
    int at = 0;
    int shown[4];

    for (int i = 0; i < 4; i++) {
      if ((order[i] == FOCUS_PREVIEW && !ui->pv_cols) ||
          (order[i] == FOCUS_PLACES && !ui->side_cols) ||
          (order[i] == FOCUS_NAME && ui->choose != CTUI_WM_FILES_CHOOSE_SAVE)) {
        continue;
      }

      if (order[i] == ui->focus) {
        at = total;
      }

      shown[total++] = order[i];
    }

    ui->focus =
        shown[(at + (keypress->type == CTUI_KEY_TAB ? 1 : total - 1)) % total];
    ui->status[0] = '\0'; /* the new pane's keys show at once */

    if (ui->focus == FOCUS_PLACES) {
      ctui_wm_files_ui_side_sync(ui);
    }

    return 1;
  }

  if (keypress->type == CTUI_KEY_ESC) {
    if (ui->dir.filter[0]) {
      ctui_entry_clear(&ui->filter);
      ctui_wm_files_ui_review(ui);
      return 1;
    }

    if (ctui_wm_files_marked(&ui->dir)) {
      ctui_wm_files_ui_marks_clear(ui);
      return 1;
    }

    if (ui->srch.running) {
      ctui_wm_files_ui_search_stop(ui);
      return 1;
    }

    if (ui->srch.active && ui->focus == FOCUS_TABLE) {
      ctui_wm_files_ui_search_back(ui);
      return 1;
    }

    if (ui->focus != FOCUS_TABLE) {
      ui->focus = FOCUS_TABLE;
      return 1;
    }

    if (ui->choose || ctui_wm_appshell_esc_quits(&ui->sh)) {
      ctui_wm_files_ui_quit_app(ui);
    }

    return 0;
  }

  if (ui->focus == FOCUS_PLACES) {
    int sel = ui->side.selected;
    if ((keypress->type == CTUI_KEY_DELETE ||
         (keypress->type == CTUI_KEY_CHAR && keypress->ch == 'd')) &&
        sel >= 0 && sel < ui->places.count && ui->places.items[sel].search) {
      ctui_wm_files_ui_forget_ask(ui, sel);
      return 1;
    }

    int what = ctui_tabs_key(&ui->side, keypress);
    if (what == CTUI_TABS_ACTIVATE ||
        (keypress->type == CTUI_KEY_RIGHT && ui->side.selected >= 0)) {
      ctui_wm_files_ui_go_place(ui, ui->side.selected);
      return 1;
    }

    return what != CTUI_TABS_NONE;
  }

  if (ui->focus == FOCUS_PREVIEW && ui->md.doc) {
    const char *url = ctui_wm_markup_view_link(&ui->md);
    if (keypress->type == CTUI_KEY_ENTER && url) {
      ctui_wm_files_ui_follow_link(ui, url);
      return 1;
    }

    if (keypress->type == CTUI_KEY_CHAR &&
        (keypress->ch == 'n' || keypress->ch == 'p')) {
      return ctui_wm_markup_view_select(&ui->md, keypress->ch == 'n' ? 1 : -1);
    }

    return ctui_wm_markup_view_key(&ui->md, keypress);
  }

  if (ui->focus == FOCUS_PREVIEW) {
    return ctui_textview_key(&ui->text, keypress);
  }

  return table_key(ui, keypress);
}

static int in(const CTUI_WIDGET *widget, const CTUI_MOUSE_EVENT_DATA *mouse) {
  return widget->w > 0 && ctui_widget_contains(widget, mouse->row, mouse->col);
}

/* a press on the selected row: it opens on the release, on that row, so
 * the press can start a drag instead (the terminal's drag and drop, which
 * then keeps the release); -1 = none */

/* the status line's text fields under the pointer: the filter, a save's
 * name (draw.c lays them out) */
static int in_field(FILES_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (!in(&ui->status_w, mouse)) {
    return 0;
  }

  int col = mouse->col - ui->status_w.x;
  if (ui->choose == CTUI_WM_FILES_CHOOSE_SAVE) {
    int room = ui->accept_x - 2;
    int entry_w = room / 2 > 12 ? room / 2 : 12;
    return col >= 7 && col < 7 + entry_w;
  }

  return (ui->focus == FOCUS_FILTER || ui->dir.filter[0]) && col >= 3 &&
         col < 3 + ui->status_w.w / 2;
}

/* the pointer moved, no button held: what's under it lit and its shape
 * said; 1 if something lit changed */
static int hover(FILES_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (ui->dlg.open) {
    return ctui_dialog_mouse(&ui->dlg, mouse) != CTUI_DIALOG_NONE;
  }

  if (ui->sf.open) {
    return ctui_form_mouse(&ui->sf.form, &ui->sf.form_w, mouse) !=
           CTUI_FORM_NONE;
  }

  if (ui->tg.open) {
    return ctui_form_mouse(&ui->tg.form, &ui->tg.form_w, mouse) !=
           CTUI_FORM_NONE;
  }

  int changed =
      ctui_tabs_mouse(&ui->side, &ui->side_w, mouse) == CTUI_TABS_HOVER;
  changed |=
      ctui_table_mouse(&ui->table, &ui->table_w, mouse) == CTUI_TABLE_HOVER;
  int tab = tab_rows(ui) && mouse->row == ui->oy + 1
                ? ctui_wm_files_ui_tab_at(ui, mouse->col - ui->ox)
                : -1;

  if (tab >= 0 && tab <= ui->tab_count) {
    ctui_pointer_shape("pointer"); /* a tab, or + */
  }

  int lit = tab >= 0 && tab < ui->tab_count ? tab + 1 : 0;
  changed |= lit != ui->tab_hover;
  ui->tab_hover = lit;

  if (ui->md.doc && in(&ui->text_w, mouse) &&
      ctui_wm_markup_view_link_at(&ui->md, &ui->text_w, mouse->row,
                                  mouse->col) >= 0) {
    ctui_pointer_shape("pointer");
  }

  if (in_field(ui, mouse)) {
    ctui_pointer_shape("text");
  }

  else if (ui->choose && in(&ui->status_w, mouse) && ui->accept_x >= 0 &&
           mouse->col - ui->status_w.x >= ui->accept_x) {
    ctui_pointer_shape("pointer"); /* accept, Cancel */
  }

  return changed;
}

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  FILES_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;
  /* the splitters, dragged (the panes' rows: under the header and tabs,
   * over the status line) */
  int first_row = ui->oy + 1 + tab_rows(ui);
  int last_row = ui->oy + ui->ih - 1;
  /* a box over the panes */
  int over = ui->dlg.open || ui->sf.open || ui->tg.open;

  if (!over && ui->side_cols &&
      ctui_wm_appshell_split_mouse(&ui->split_side, mouse, ui->ox,
                                   ui->ox + ui->side_cols, first_row,
                                   last_row)) {
    ctui_wm_appshell_relayout(&ui->app);
    return 1;
  }

  if (!over && ui->pv_cols &&
      ctui_wm_appshell_split_mouse(&ui->split_pv, mouse, ui->ox,
                                   ui->ox + ui->pv_x - 1, first_row,
                                   last_row)) {
    ctui_wm_appshell_relayout(&ui->app);
    return 1;
  }

  if (ctui_wm_appshell_hovering(mouse) && !ctui_scrollbar_held(mouse)) {
    return hover(ui, mouse);
  }

  if (ui->dlg.open) {
    int what = ctui_dialog_mouse(&ui->dlg, mouse);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      ctui_wm_files_ui_dialog_done(
          ui, what == CTUI_DIALOG_CHOSEN ? ui->dlg.focus : -1);
    }

    return 1;
  }

  if (ui->sf.open) {
    return ctui_wm_files_ui_form_mouse(ui, mouse);
  }

  if (ui->tg.open) {
    return ctui_wm_files_ui_tags_mouse(ui, mouse);
  }

  int press = mouse->action == CTUI_MOUSE_PRESS;
  int wheel = mouse->action == CTUI_MOUSE_SCROLL_UP ||
              mouse->action == CTUI_MOUSE_SCROLL_DOWN;

  if (ctui_scrollbar_held(mouse)) {
    /* a thumb's drag, wherever it went */
    if (ui->table.bar.dragging) {
      if (ctui_table_mouse(&ui->table, &ui->table_w, mouse) ==
          CTUI_TABLE_MOVED) {
        ctui_wm_files_ui_preview_update(ui);
      }
    }

    else if (ui->md.doc) {
      ctui_wm_markup_view_mouse(&ui->md, &ui->text_w, mouse);
    }

    else {
      ctui_textview_mouse(&ui->text, &ui->text_w, mouse);
    }

    return 1;
  }

  if (ui->go.open) {
    if (press) {
      ui->go.open = 0; /* a click elsewhere drops it */
    }

    return 1;
  }

  if (press && tab_rows(ui) && mouse->row == ui->oy + 1) {
    int i = ctui_wm_files_ui_tab_at(ui, mouse->col - ui->ox);
    if (i == ui->tab_count && mouse->button == 0) {
      ctui_wm_files_ui_tab_new(ui);
    }

    else if (i >= 0 && i < ui->tab_count && mouse->button == 1) {
      ctui_wm_files_ui_tab_close(ui, i);
    }

    else if (i >= 0 && i < ui->tab_count && mouse->button == 0) {
      ctui_wm_files_ui_tab_switch(ui, i);
    }

    return 1;
  }

  if (ui->choose && press && mouse->button == 0 && in(&ui->status_w, mouse) &&
      !ui->dir.filter[0]) {
    int col = mouse->col - ui->status_w.x;
    if (ui->accept_x >= 0 && col >= ui->accept_x && col < ui->cancel_x - 1) {
      ctui_wm_files_ui_choose_accept(ui);
    }

    else if (ui->cancel_x >= 0 && col >= ui->cancel_x) {
      ctui_wm_files_ui_quit_app(ui);
    }

    else if (ui->choose == CTUI_WM_FILES_CHOOSE_SAVE && col < ui->accept_x) {
      ui->focus = FOCUS_NAME;
    }

    return 1;
  }

  if (in(&ui->side_w, mouse)) {
    int row = ui->side.scroll + mouse->row - ui->side_w.y;
    ctui_tabs_mouse(&ui->side, &ui->side_w, mouse);

    if (press && mouse->button == 0 && row == ui->side.selected) {
      ctui_wm_files_ui_go_place(ui, row);
    }

    return 1;
  }

  if (mouse->action == CTUI_MOUSE_RELEASE && mouse->button == 0) {
    int row = ui->table.scroll + mouse->row - ui->table_w.y - ui->table.header;
    int open =
        ui->open_row >= 0 && in(&ui->table_w, mouse) && row == ui->open_row;

    ui->open_row = -1;
    if (open) {
      ctui_wm_files_ui_open_selected(ui);
    }

    return open;
  }

  if (press) {
    ui->open_row = -1;
  }

  if (in(&ui->table_w, mouse)) {
    if (press && ui->focus != FOCUS_FILTER) {
      ui->focus = FOCUS_TABLE;
    }

    int what = ctui_table_mouse(&ui->table, &ui->table_w, mouse);
    if (what == CTUI_TABLE_SORT) {
      /* the results have Folder second */
      int col = ui->table.sort_col - (ui->dir.results && ui->table.sort_col);
      ui->dir.sort_column = ui->table.sort_col - 4;
      ui->dir.sort =
          ui->dir.results && ui->table.sort_col >= 4   ? CTUI_WM_FILES_BY_COLUMN
          : ui->dir.results && ui->table.sort_col == 1 ? CTUI_WM_FILES_BY_FOLDER
          : col == 1                                   ? CTUI_WM_FILES_BY_SIZE
          : col == 2                                   ? CTUI_WM_FILES_BY_TIME
                                                       : CTUI_WM_FILES_BY_NAME;
      ui->dir.desc = ui->table.sort_desc;
      ctui_wm_files_ui_review(ui);
    }

    else if (what == CTUI_TABLE_ACTIVATE) {
      ui->open_row = ui->table.selected; /* on the release */
    }

    else if (what == CTUI_TABLE_MOVED || what == CTUI_TABLE_MENU) {
      ctui_wm_files_ui_preview_update(ui);
    }

    else if (what == CTUI_TABLE_MARK) {
      ctui_wm_files_ui_marks_from_table(ui);
    }

    return 1;
  }

  if (in(&ui->pv_w, mouse)) {
    if (press) {
      ui->focus = FOCUS_PREVIEW;
    }

    /* the wheel anywhere on the pane, the rest on the text (a link, the
     * scrollbar) */
    const CTUI_WIDGET *at = wheel ? &ui->pv_w : &ui->text_w;
    if (ui->md.doc) {
      if (ctui_wm_markup_view_mouse(&ui->md, at, mouse) == 2) {
        ctui_wm_files_ui_follow_link(ui, ctui_wm_markup_view_link(&ui->md));
      }

      return 1;
    }

    ctui_textview_mouse(&ui->text, at, mouse);
    return 1;
  }

  return 0;
}

/* --- drag and drop (dnd.h) --- */

/* the entry at screen cell (x, y) in the table, NULL if none */
static CTUI_WM_FILE *entry_at(FILES_UI *ui, int x, int y) {
  if (ui->table_w.w <= 0 || !ctui_widget_contains(&ui->table_w, y, x) ||
      x >= ui->table_w.x +
               ctui_table_width(&ui->table, ui->table_w.w, ui->table_w.h)) {
    return NULL; /* the scrollbar's column */
  }

  int i = ui->table.scroll + y - ui->table_w.y - ui->table.header;
  return i >= 0 && i < ui->dir.shown_count ? ctui_wm_files_at(&ui->dir, i)
                                           : NULL;
}

/* a drop goes into the folder under it (a folder row, a place), else the
 * folder shown; not into a trash, a chooser or what we can't write */
static int dnd_target(int x, int y, char *out, size_t cap, void *ctx) {
  FILES_UI *ui = ctx;
  char trash[PATH_MAX];

  if (ui->choose || ctui_wm_files_ui_in_trash(ui) || in_archive(ui) ||
      ui->dlg.open) {
    return -1;
  }

  if (ui->side_w.w > 0 && ctui_widget_contains(&ui->side_w, y, x)) {
    int i = ui->side.scroll + y - ui->side_w.y;
    if (i < 0 || i >= ui->places.count || !ui->places.items[i].path[0] ||
        ctui_wm_files_view_trash(ui->places.items[i].path, ui->trash,
                                 (unsigned)getuid(), trash, sizeof trash)) {
      return -1;
    }

    snprintf(out, cap, "%s", ui->places.items[i].path);
  }

  else if (ui->table_w.w > 0 && ctui_widget_contains(&ui->table_w, y, x)) {
    CTUI_WM_FILE *file = entry_at(ui, x, y);
    char path[PATH_MAX];

    if (file && file->is_dir &&
        ctui_wm_files_join(&ui->dir, file->name, path, sizeof path) == 0) {
      snprintf(out, cap, "%s", path);
    }

    else {
      snprintf(out, cap, "%s", ui->dir.path);
    }
  }

  else {
    return -1;
  }

  return access(out, W_OK) == 0 ? 0 : -1;
}

/* a drag from a row carries that entry, or every marked one when it's
 * marked */
static int dnd_source(int x, int y, char ***paths, void *ctx) {
  FILES_UI *ui = ctx;
  CTUI_WM_FILE *file = ui->choose || ui->dlg.open ? NULL : entry_at(ui, x, y);

  ui->open_row = -1; /* a drag, not a click */
  if (!file) {
    return 0;
  }

  if (file->marked) {
    int count;
    *paths = ctui_wm_files_ui_targets(ui, &count);
    return count;
  }

  char path[PATH_MAX];
  if (in_archive(ui)) {
    /* a copy taken out */
    char *one[1];
    char member[PATH_MAX];

    ctui_wm_files_ui_arc_member(ui, file->name, member, sizeof member);
    one[0] = member;
    char **out = ctui_wm_files_ui_arc_extract(ui, one, 1);

    if (!out) {
      return 0;
    }

    *paths = out;
    return 1;
  }

  if (ctui_wm_files_join(&ui->dir, file->name, path, sizeof path) != 0) {
    return 0;
  }

  *paths = calloc(1, sizeof **paths);
  (*paths)[0] = strdup(path);
  return 1;
}

/* dropped files are copied in (the job, as a paste would); what's
 * dropped back into the folder it's in stays */
static void dnd_dropped(char **paths, int count, const char *dir, void *ctx) {
  FILES_UI *ui = ctx;
  char **mine = calloc((size_t)count + 1, sizeof *mine);
  int mark_at = 0;

  for (int i = 0; mine && i < count; i++) {
    char parent[PATH_MAX];
    snprintf(parent, sizeof parent, "%s", paths[i]);
    char *slash = strrchr(parent, '/');

    if (slash) {
      slash[slash == parent ? 1 : 0] = '\0';
    }

    if (strcmp(parent, dir) != 0) {
      mine[mark_at++] = strdup(paths[i]);
    }
  }

  if (!mark_at) {
    ctui_wm_files_ui_status(ui, "already here");
    free(mine);
    return;
  }

  ctui_wm_files_ui_job_begin(ui, CTUI_WM_FILES_JOB_COPY, mine, mark_at, dir);
}

static int on_osc(CTUI_WIDGET *self, CTUI_EVENT *event) {
  FILES_UI *ui = self->widget_data;
  const CTUI_OSC_EVENT_DATA *data = event->event_data;
  return data->code == 72 && ctui_wm_files_dnd_osc(&ui->dnd, data->text);
}

/* drag and drop's codes to the terminal, or over a ctui-term pane's link */
static void dnd_write(const char *text, size_t len, void *ctx) {
  (void)ctx;
  ctui_wm_appshell_osc(text, len);
}

void ctui_wm_files_ui_input_setup(FILES_UI *ui) {
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &ui->header_w, on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &ui->header_w, on_mouse);
  ctui_event_register("input", CTUI_OSC_EVENT, &ui->header_w, on_osc);
  /* kitty 0.47+ and ctui-term speak the drag and drop protocol; others
   * never answer */
  const char *term = getenv("TERM");
  const char *prog = getenv("TERM_PROGRAM");

  ui->dnd = (CTUI_WM_FILES_DND){.target = dnd_target,
                                .source = dnd_source,
                                .dropped = dnd_dropped,
                                .write = dnd_write,
                                .ud = ui};
  ui->dnd_ok = getenv("KITTY_WINDOW_ID") ||
               (term && !strcmp(term, "xterm-kitty")) ||
               (prog && !strcmp(prog, "ctui-term"));
  ctui_wm_files_dnd_enable(&ui->dnd, ui->dnd_ok);
}
