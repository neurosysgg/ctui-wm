/* ctui-files: the search's form (`F`, notes/files-search.md f5) and
 * saved searches. The form's rows write the query (formquery.h), shown
 * under them as it's built; Search runs it as `/` would, Save keeps it
 * in the side panel (saved.h). F again over what it built brings its
 * rows back; over a query typed by hand, that query goes in "Also". */
#define _GNU_SOURCE

#include "files_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static const char *const WHERE[] = {"here \xe2\x86\x93", "home \xe2\x86\x93"};
static const char *const FLAG[] = {"any", "yes", "no"};

/* the type's field i's row: a flag's choice, else an entry */
static int is_flag_row(const FILES_UI_FORM *form, int i) {
  return form->rows[form->kind_row[i]].kind == CTUI_FORM_CHOICE;
}

/* the rows' values into form->v, and the query they make */
static void rebuild_query(FILES_UI *ui) {
  FILES_UI_FORM *form = &ui->sf;
  form->v.type = form->rows[form->row_type].value;
  form->v.size = form->rows[form->row_size].value;
  form->v.modified = form->rows[form->row_modified].value;
  form->where = form->rows[form->row_where].value;

  if (form->row_more >= 0) {
    form->v.more = form->rows[form->row_more].value;
  }

  for (int i = 0; i < form->nkinds; i++) {
    if (is_flag_row(form, i)) {
      int number = form->rows[form->kind_row[i]].value;
      snprintf(form->v.kind[i], sizeof form->v.kind[i], "%s",
               number ? FLAG[number] : "");
    }
  }

  if (ctui_wm_files_form_query(&form->v, &ui->ff.schema, form->query,
                               sizeof form->query) != 0) {
    snprintf(form->query, sizeof form->query, "(too long)");
  }
}

static CTUI_FORM_ROW choice(const char *label, int which, int value) {
  int count;
  const char *const *opts = ctui_wm_files_form_options(which, &count);
  return (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                         .label = label,
                         .value = value,
                         .options = opts,
                         .option_count = count};
}

static CTUI_FORM_ROW entry(const char *label, CTUI_ENTRY *entry, char *buf,
                           size_t cap, const char *hint) {
  *entry = (CTUI_ENTRY){
      .buf = buf, .cap = cap, .cursor = strlen(buf), .placeholder = hint};
  return (CTUI_FORM_ROW){
      .kind = CTUI_FORM_ENTRY, .label = label, .entry = entry};
}

/* the field called name in ui's fields (NULL: none) and its help */
static const CTUI_QUERY_FIELD *field_named(FILES_UI *ui, const char *name,
                                           const char **help) {
  for (int k = 0; k < ui->ff.schema.nfields; k++) {
    if (!strcmp(ui->ff.fields[k].name, name)) {
      *help = ctui_wm_files_fields_help(&ui->ff, k);
      return &ui->ff.fields[k];
    }
  }

  *help = NULL;
  return NULL;
}

/* the rows for form->v's type (its own fields between Type and Size, its
 * other ones too behind "More fields") */
static void rows_make(FILES_UI *ui) {
  FILES_UI_FORM *form = &ui->sf;
  int total = 0;

  form->rows[total++] = entry("Name", &form->name, form->v.name,
                              sizeof form->v.name, "words in the name");
  form->row_type = total;
  form->rows[total++] = choice("Type", CTUI_WM_FILES_FORM_TYPE, form->v.type);
  form->nkinds =
      ctui_wm_files_form_kind_fields(form->v.type, form->v.more, &ui->ff.schema,
                                     form->kinds, CTUI_WM_FILES_FORM_KIND_MAX);
  int base =
      ctui_wm_files_form_kind_fields(form->v.type, 0, &ui->ff.schema,
                                     form->kinds, CTUI_WM_FILES_FORM_KIND_MAX);

  form->row_more = -1;
  for (int i = 0; i < form->nkinds; i++) {
    if (i == base) {
      /* the switch above the rest */
      form->row_more = total;
      form->rows[total++] = (CTUI_FORM_ROW){
          .kind = CTUI_FORM_TOGGLE, .label = "  More fields", .value = 1};
    }

    form->kind_row[i] = total;
    snprintf(form->labels[i], sizeof form->labels[i], "  %s", form->kinds[i]);
    form->labels[i][2] = (char)toupper((unsigned char)form->labels[i][2]);
    const char *help;
    const CTUI_QUERY_FIELD *field = field_named(ui, form->kinds[i], &help);

    if (field && field->kind == CTUI_QUERY_FLAG) {
      const char *val = form->v.kind[i];
      form->rows[total++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                            .label = form->labels[i],
                                            .value = !strcmp(val, "yes")  ? 1
                                                     : !strcmp(val, "no") ? 2
                                                                          : 0,
                                            .options = FLAG,
                                            .option_count = 3,
                                            .hint = help};
      continue;
    }

    /* the base rows say how to write a value; the rest, the field's own
     * help line (bitrate's unit, ...) */
    const char *hint = i >= base && help                          ? help
                       : !field || field->kind == CTUI_QUERY_TEXT ? "contains"
                       : field->kind == CTUI_QUERY_DATE ? "2024, 2024-06, >2020"
                       : field->kind == CTUI_QUERY_DURATION
                           ? "<5m, 3:00..4:00"
                           : ">1999, 1990..1999";
    form->rows[total++] = entry(form->labels[i], &form->kind[i],
                                form->v.kind[i], sizeof form->v.kind[i], hint);
  }

  if (form->row_more < 0 &&
      ctui_wm_files_form_more_count(form->v.type, &ui->ff.schema) > 0) {
    form->row_more = total;
    form->rows[total++] = (CTUI_FORM_ROW){
        .kind = CTUI_FORM_TOGGLE, .label = "  More fields", .value = 0};
  }

  form->row_size = total;
  form->rows[total++] = choice("Size", CTUI_WM_FILES_FORM_SIZE, form->v.size);
  form->row_modified = total;
  form->rows[total++] =
      choice("Modified", CTUI_WM_FILES_FORM_MODIFIED, form->v.modified);
  form->row_where = total;
  form->rows[total++] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                        .label = "Where",
                                        .value = form->where,
                                        .options = WHERE,
                                        .option_count = 2};
  form->row_also = total;
  form->rows[total++] =
      entry("Also", &form->also, form->v.also, sizeof form->v.also,
            "more query: -ext:part OR ... (tab completes a field)");
  form->row_search = total;
  form->rows[total++] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Search"};
  form->rows[total++] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Save..."};
  form->rows[total++] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  int focus = form->form.focus;
  int scroll = form->form.scroll;

  form->form = (CTUI_FORM){.rows = form->rows,
                           .count = total,
                           .drag = -1,
                           .label_width = 14,
                           .scroll = scroll,
                           .style = &ui->sh.style};
  ctui_form_focus(&form->form, focus < total ? focus : 0);
  rebuild_query(ui);
}

void ctui_wm_files_ui_meta_load(FILES_UI *ui) {
  if (!ui->ff.meta && !ui->meta_tried) {
    ui->meta_tried = 1;
    const CTUI_WM_META_OPS *meta = ctui_wm_files_meta();

    if (meta) {
      ctui_wm_files_fields_init(&ui->ff, meta, ui->dir.path);
      ui->dir.fields = &ui->ff;
    }
  }
}

void ctui_wm_files_ui_form_open(FILES_UI *ui) {
  if (in_archive(ui) || ctui_wm_files_ui_in_trash(ui)) {
    ctui_wm_files_ui_status(ui, "no search in %s",
                            in_archive(ui) ? "an archive" : "the trash");
    return;
  }

  FILES_UI_FORM *form = &ui->sf;
  ctui_wm_files_ui_meta_load(ui); /* the kinds' rows need meta's fields */

  if (!form->built[0] || strcmp(form->built, ui->srch.query) != 0) {
    form->v = (CTUI_WM_FILES_FORM){0};
    snprintf(form->v.also, sizeof form->v.also, "%s", ui->srch.query);
    form->where = ui->srch.scope;
    form->form.focus = 0;
    form->form.scroll = 0;
  }

  rows_make(ui);
  form->open = 1;
  ui->status[0] = '\0';
}

/* the folder the form's Where means */
static void where_dir(FILES_UI *ui, char *out, size_t cap) {
  snprintf(out, cap, "%s",
           ui->sf.where      ? ui->home
           : ui->srch.active ? ui->srch.root
                             : ui->dir.path);
}

static void form_search(FILES_UI *ui) {
  FILES_UI_FORM *form = &ui->sf;
  rebuild_query(ui);

  if (!form->query[0]) {
    ctui_wm_files_ui_status(ui, "the form is empty: nothing to search for");
    return;
  }

  form->open = 0;
  snprintf(form->built, sizeof form->built, "%s", form->query);
  ctui_entry_set(&ui->srch.entry, form->query);
  ui->srch.scope = form->where;
  where_dir(ui, ui->srch.at, sizeof ui->srch.at);
  ctui_wm_files_ui_search_start(ui);
}

void ctui_wm_files_ui_save_ask(FILES_UI *ui, const char *query,
                               const char *in) {
  if (!query[0]) {
    ctui_wm_files_ui_status(ui, "nothing to save: no query");
    return;
  }

  if (ui->saved.count == CTUI_WM_FILES_SAVED_MAX) {
    ctui_wm_files_ui_status(ui, "%d searches saved already: remove one first",
                            CTUI_WM_FILES_SAVED_MAX);
    return;
  }

  snprintf(ui->save_query, sizeof ui->save_query, "%s", query);
  snprintf(ui->save_in, sizeof ui->save_in, "%s", in);
  /* a name to start from: the query, as much as a place's label shows */
  char start[48];

  snprintf(start, sizeof start, "%.40s", query);
  ctui_entry_set(&ui->name_entry, start);
  ui->name_entry.placeholder = "name";
  snprintf(ui->dlg_text, sizeof ui->dlg_text,
           "Save \xe2\x80\x9c%s\xe2\x80\x9d (below %s) in the side panel as:",
           query, in);
  ctui_wm_files_ui_dialog_open(ui, DLG_SAVE_SEARCH, "Save the search",
                               &ui->name_entry, 0, "Save", "Cancel", DLG_END);
}

/* the side panel's places again, the searches as they are now */
static void places_resync(FILES_UI *ui) {
  ctui_wm_files_places_searches(&ui->places, &ui->saved);
  ctui_wm_files_ui_places_items(ui);
  ctui_wm_files_ui_side_sync(ui);
}

static int saved_write(FILES_UI *ui) {
  char err[512];
  if (ctui_wm_files_saved_write(&ui->saved, ui->saved_path, err, sizeof err) !=
      0) {
    ctui_wm_files_ui_status(ui, "can't save the searches: %s", err);
    ctui_wm_files_saved_load(&ui->saved, ui->saved_path); /* as on disk */
    places_resync(ui);

    return -1;
  }

  places_resync(ui);
  return 0;
}

void ctui_wm_files_ui_save_done(FILES_UI *ui) {
  char name[sizeof ui->name];
  const char *text = ui->name + strspn(ui->name, " ");

  snprintf(name, sizeof name, "%s", text);
  for (size_t len = strlen(name); len && name[len - 1] == ' ';) {
    name[--len] = '\0';
  }

  if (!name[0]) {
    ctui_wm_files_ui_status(ui, "a saved search needs a name");
    return;
  }

  int replaced = 0;
  for (int i = 0; i < ui->saved.count; i++) {
    replaced |= !strcmp(ui->saved.items[i].name, name);
  }

  if (ctui_wm_files_saved_put(&ui->saved, name, ui->save_query, ui->save_in,
                              ui->home) < 0) {
    ctui_wm_files_ui_status(ui,
                            "can't save \xe2\x80\x9c%s\xe2\x80\x9d: too "
                            "long",
                            name);
    return;
  }

  if (saved_write(ui) == 0) {
    ctui_wm_files_ui_status(ui, "%s \xe2\x80\x9c%s\xe2\x80\x9d under Searches",
                            replaced ? "changed" : "saved", name);
  }
}

void ctui_wm_files_ui_forget_ask(FILES_UI *ui, int place) {
  if (place < 0 || place >= ui->places.count ||
      !ui->places.items[place].search) {
    return;
  }

  ui->forget = ui->places.items[place].search - 1;
  snprintf(ui->dlg_text, sizeof ui->dlg_text,
           "Remove the saved search \xe2\x80\x9c%s\xe2\x80\x9d? (Only the "
           "search: no file is touched.)",
           ui->saved.items[ui->forget].name);
  ctui_wm_files_ui_dialog_open(ui, DLG_FORGET, "Remove it?", NULL, 1, "Remove",
                               "Cancel", DLG_END);
}

void ctui_wm_files_ui_forget_done(FILES_UI *ui) {
  if (ui->forget < 0 || ui->forget >= ui->saved.count) {
    return;
  }

  char name[sizeof ui->saved.items[0].name];
  snprintf(name, sizeof name, "%s", ui->saved.items[ui->forget].name);
  ctui_wm_files_saved_remove(&ui->saved, ui->forget);
  ui->forget = -1;

  if (saved_write(ui) == 0) {
    ctui_wm_files_ui_status(ui, "removed \xe2\x80\x9c%s\xe2\x80\x9d", name);
  }
}

void ctui_wm_files_ui_saved_run(FILES_UI *ui, int i) {
  if (i < 0 || i >= ui->saved.count) {
    return;
  }

  const CTUI_WM_FILES_SAVED_ITEM *item = &ui->saved.items[i];
  char dir[PATH_MAX];
  ctui_wm_files_saved_dir(item, ui->home, dir, sizeof dir);
  struct stat file_info;

  if (stat(dir, &file_info) != 0 || !S_ISDIR(file_info.st_mode)) {
    ctui_wm_files_ui_status(ui,
                            "\xe2\x80\x9c%s\xe2\x80\x9d searches below %s: "
                            "it's gone",
                            item->name, item->in);
    return;
  }

  ui->dir.filter[0] = '\0';
  /* the results go back to a folder: from an archive or the trash, the
   * search's own */
  if ((in_archive(ui) || ctui_wm_files_ui_in_trash(ui)) &&
      ctui_wm_files_ui_go(ui, dir, NULL) != 0) {
    return;
  }

  ctui_entry_set(&ui->srch.entry, item->query);
  snprintf(ui->srch.at, sizeof ui->srch.at, "%s", dir);
  ctui_wm_files_ui_search_start(ui);
}

int ctui_wm_files_ui_saved_shown(FILES_UI *ui) {
  for (int i = 0; ui->srch.active && i < ui->saved.count; i++) {
    char dir[PATH_MAX];
    ctui_wm_files_saved_dir(&ui->saved.items[i], ui->home, dir, sizeof dir);

    if (!strcmp(ui->saved.items[i].query, ui->srch.query) &&
        !strcmp(dir, ui->srch.root)) {
      return i;
    }
  }

  return -1;
}

static void form_result(FILES_UI *ui, int what) {
  FILES_UI_FORM *form = &ui->sf;
  if (what == CTUI_FORM_CHANGED && form->form.focus == form->row_type) {
    form->v.type = form->rows[form->row_type].value;
    memset(form->v.kind, 0, sizeof form->v.kind); /* another type's fields */
    form->where = form->rows[form->row_where].value;
    form->v.size = form->rows[form->row_size].value;
    form->v.modified = form->rows[form->row_modified].value;
    rows_make(ui);

    return;
  }

  if (what == CTUI_FORM_CHANGED && form->form.focus == form->row_more) {
    rebuild_query(ui); /* the flags' values and the switch into v */
    rows_make(ui);
    return;
  }

  if (what == CTUI_FORM_CHANGED) {
    rebuild_query(ui);
    return;
  }

  if (what != CTUI_FORM_PRESSED) {
    return;
  }

  int row = form->form.focus;
  if (row == form->row_search + 2) {
    form->open = 0; /* Cancel */
  }

  else if (row == form->row_search + 1) {
    rebuild_query(ui);
    char in[PATH_MAX];

    where_dir(ui, in, sizeof in);
    snprintf(form->built, sizeof form->built, "%s", form->query);
    form->open = 0;
    ctui_wm_files_ui_save_ask(ui, form->query, in);
  }

  else {
    form_search(ui); /* Search, or Enter in a text row */
  }
}

int ctui_wm_files_ui_form_key(FILES_UI *ui,
                              const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  FILES_UI_FORM *form = &ui->sf;
  if (form->form.focus == form->row_also &&
      ctui_wm_files_ui_compl_key(ui, &form->also, COMPL_ALSO, keypress)) {
    rebuild_query(ui);
    return 1;
  }

  if (keypress->type == CTUI_KEY_ESC && !ctui_form_list_open(&form->form)) {
    form->open = 0;
    ctui_wm_files_ui_compl_close(ui);
    return 1;
  }

  ui->status[0] = '\0';
  /* Enter searches from any row; on an open list it takes the option */
  if (keypress->type == CTUI_KEY_ENTER && !ctui_form_list_open(&form->form) &&
      (form->rows[form->form.focus].kind == CTUI_FORM_CHOICE ||
       form->rows[form->form.focus].kind == CTUI_FORM_TOGGLE)) {
    form_search(ui); /* a search form: Enter searches from any row */
    return 1;
  }

  form_result(ui, ctui_form_key(&form->form, keypress));
  if (form->open && form->form.focus == form->row_also) {
    ctui_wm_files_ui_compl_update(ui, &form->also, COMPL_ALSO);
  }

  else {
    ctui_wm_files_ui_compl_close(ui);
  }

  return 1;
}

int ctui_wm_files_ui_form_mouse(FILES_UI *ui,
                                const CTUI_MOUSE_EVENT_DATA *mouse) {
  FILES_UI_FORM *form = &ui->sf;
  int inside = mouse->col >= form->form_w.x &&
               mouse->col < form->form_w.x + form->form_w.w &&
               mouse->row >= form->form_w.y &&
               mouse->row < form->form_w.y + form->form_w.h;
  int what = inside ? ctui_form_mouse(&form->form, &form->form_w, mouse) : 0;

  if (what == CTUI_FORM_HOVER) {
    return 1;
  }

  form_result(ui, what);
  return 1;
}

void ctui_wm_files_ui_form_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = FILES_UI_OF(self, sf.form_w);
  (void)comp;
  self->x = ui->sf.x + 2;
  self->y = ui->sf.y + 1;
  self->w = ui->sf.w - 4;
  self->h = ui->sf.h - 5;
}

void ctui_wm_files_ui_form_render(FILES_UI *ui, CTUI_WIDGET *self,
                                  CTUI_COMPOSITOR *comp) {
  FILES_UI_FORM *form = &ui->sf;
  const CTUI_STYLE *style = &ui->sh.style;
  int w = self->w - 4 < 84 ? self->w - 4 : 84;
  /* the query under the rows, the keys below; the rows scroll when the
   * screen is shorter than them */
  /* room under each choice for its whole list (it drops inside the form) */
  int rows = form->form.count;

  for (int i = 0; i < form->form.count; i++) {
    const CTUI_FORM_ROW *form_row = &form->rows[i];
    int need = form_row->kind == CTUI_FORM_CHOICE
                   ? i + 1 + form_row->option_count + 2
                   : 0;

    rows = need > rows ? need : rows;
  }

  int h = rows + 5;
  if (h > self->h - 1) {
    h = self->h - 1;
  }

  if (w < 36 || h < 10) {
    return;
  }

  form->w = w;
  form->h = h;
  form->x = self->x + (self->w - w) / 2;
  form->y = self->y + (self->h > h + 3 ? 2 : 0);
  ctui_wm_appshell_box(&ui->sh, self, comp, form->y - self->y,
                       form->x - self->x, w, h, "Search",
                       "\xe2\x86\x91\xe2\x86\x93 move \xc2\xb7 \xe2\x86\x90"
                       "\xe2\x86\x92 space choose \xc2\xb7 enter search "
                       "\xc2\xb7 esc cancel");
  ctui_widget_init(&form->form_w, comp);
  ctui_widget_dispatch_render(&form->form_w, comp);
  int row = form->y - self->y + 1 + (h - 5) + 1;

  ctui_widget_puts(self, comp, row, form->x - self->x + 2,
                   "query:", style->dim_fg, style->bg);
  ctui_widget_puts_cut(self, comp, row, form->x - self->x + 9,
                       form->query[0] ? form->query : "(everything)", w - 11,
                       style->fg, style->bg);
  /* the Also row's completions, under it */
  int also = form->row_also - form->form.scroll;

  if (also >= 0 && also < form->form_w.h) {
    ctui_wm_files_ui_compl_render(ui, self, comp,
                                  form->form_w.x + form->form.control_col,
                                  form->form_w.y + also, COMPL_ALSO);
  }
}
