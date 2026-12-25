/* ctui-files: the tag box (`t`, notes/files-search.md f6 step 4) -- the
 * selection's (or the marked files') tags, rating and comment, in their
 * extended attributes (xtags.h). For several files it shows what they
 * share; the edit is applied to each (a tag added to all, one taken off
 * all, their other tags kept). Tab completes a tag from those in use. An
 * index (fileindex.h) hears of it through its change file. */
#define _GNU_SOURCE

#include "files_internal.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* "–", then 1 to 5 stars; "(mixed)" first when the files differ */
static const char *const STARS[] = {
    "\xe2\x80\x93",
    "\xe2\x98\x85",
    "\xe2\x98\x85\xe2\x98\x85",
    "\xe2\x98\x85\xe2\x98\x85\xe2\x98\x85",
    "\xe2\x98\x85\xe2\x98\x85\xe2\x98\x85\xe2\x98\x85",
    "\xe2\x98\x85\xe2\x98\x85\xe2\x98\x85\xe2\x98\x85\xe2\x98\x85"};
static const char *const STARS_MIXED[] = {
    "(mixed)",
    "\xe2\x80\x93",
    "\xe2\x98\x85",
    "\xe2\x98\x85\xe2\x98\x85",
    "\xe2\x98\x85\xe2\x98\x85\xe2\x98\x85",
    "\xe2\x98\x85\xe2\x98\x85\xe2\x98\x85\xe2\x98\x85",
    "\xe2\x98\x85\xe2\x98\x85\xe2\x98\x85\xe2\x98\x85\xe2\x98\x85"};

enum { ROW_TAGS, ROW_RATING, ROW_COMMENT, ROW_SAVE, ROW_CANCEL };

/* the tags in use: the index's (every one), then the folder's files' */
static void known_load(FILES_UI *ui) {
  FILES_UI_TAGS *tags = &ui->tg;
  char err[256];
  char list[CTUI_WM_FILES_TAGS_MAX * 2];
  tags->known[0] = '\0';
  CTUI_WM_FILES_INDEX *index = ctui_wm_files_index_open(NULL, err, sizeof err);
  CTUI_WM_FILES_IX_SPARSE sparse;

  if (index && ctui_wm_files_index_sparse(index, "col.xtags", &sparse) == 0) {
    for (int i = 0; i < sparse.n && sparse.str; i++) {
      snprintf(list, sizeof list, "%s,%s", tags->known, sparse.str[i]);
      ctui_wm_files_tags_tidy(list, tags->known, sizeof tags->known);
    }
  }

  ctui_wm_files_index_close(index);
  for (int i = 0; i < ui->dir.shown_count && i < 4096; i++) {
    CTUI_WM_FILE *file = ctui_wm_files_at(&ui->dir, i);
    char path[PATH_MAX];
    CTUI_WM_FILES_XATTRS x;

    if (ctui_wm_files_join(&ui->dir, file->name, path, sizeof path) == 0 &&
        ctui_wm_files_xattrs_read(path, &x) && x.tags[0]) {
      snprintf(list, sizeof list, "%s,%s", tags->known, x.tags);
      ctui_wm_files_tags_tidy(list, tags->known, sizeof tags->known);
    }
  }
}

static CTUI_FORM_ROW entry_row(const char *label, CTUI_ENTRY *entry, char *buf,
                               size_t cap, const char *hint) {
  *entry = (CTUI_ENTRY){
      .buf = buf, .cap = cap, .cursor = strlen(buf), .placeholder = hint};
  return (CTUI_FORM_ROW){
      .kind = CTUI_FORM_ENTRY, .label = label, .entry = entry};
}

void ctui_wm_files_ui_tags_open(FILES_UI *ui) {
  FILES_UI_TAGS *tags = &ui->tg;
  if (in_archive(ui) || ctui_wm_files_ui_in_trash(ui)) {
    ctui_wm_files_ui_status(ui, "no tags in %s",
                            in_archive(ui) ? "an archive" : "the trash");
    return;
  }

  int total;
  char **paths = ctui_wm_files_ui_targets(ui, &total);

  if (!total) {
    ctui_wm_files_ui_paths_free(paths, total);
    ctui_wm_files_ui_status(ui, "nothing to tag");
    return;
  }

  ctui_wm_files_ui_tags_close(ui);
  tags->paths = paths;
  tags->npaths = total;
  ctui_wm_files_xattrs_shared(paths, total, &tags->before, &tags->mixed);
  memcpy(tags->tags, tags->before.tags, sizeof tags->tags);
  memcpy(tags->comment, tags->before.comment, sizeof tags->comment);
  known_load(ui);
  const char *slash = strrchr(paths[0], '/');

  if (total == 1) {
    snprintf(tags->title, sizeof tags->title, "Tags: %s",
             slash ? slash + 1 : paths[0]);
  }

  else {
    snprintf(tags->title, sizeof tags->title, "Tags: %d files", total);
  }

  int mixed_r = tags->mixed & CTUI_WM_FILES_MIXED_RATING;
  int stars = ctui_wm_files_stars(tags->before.rating);

  tags->rows[ROW_TAGS] =
      entry_row("Tags", &tags->tags_e, tags->tags, sizeof tags->tags,
                total > 1 ? "what all of them have (their others stay)"
                          : "a, b, c (tab completes one in use)");
  tags->rows[ROW_RATING] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                      .label = "Rating",
                      .value = mixed_r     ? 0
                               : stars < 0 ? 0
                                           : stars,
                      .options = mixed_r ? STARS_MIXED : STARS,
                      .option_count = mixed_r ? 7 : 6};
  tags->rows[ROW_COMMENT] = entry_row(
      "Comment", &tags->comment_e, tags->comment, sizeof tags->comment,
      tags->mixed & CTUI_WM_FILES_MIXED_COMMENT ? "(mixed: kept unless typed)"
                                                : "a line");
  tags->rows[ROW_SAVE] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Save"};
  tags->rows[ROW_CANCEL] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  tags->form = (CTUI_FORM){.rows = tags->rows,
                           .count = 5,
                           .drag = -1,
                           .label_width = 10,
                           .style = &ui->sh.style};
  ctui_form_focus(&tags->form, ROW_TAGS);
  tags->open = 1;
  ui->status[0] = '\0';
}

void ctui_wm_files_ui_tags_close(FILES_UI *ui) {
  FILES_UI_TAGS *tags = &ui->tg;
  ctui_wm_files_ui_paths_free(tags->paths, tags->npaths);
  tags->paths = NULL;
  tags->npaths = 0;
  tags->open = 0;
}

/* each file written: the index's change file told */
typedef struct {
  CTUI_WM_FILES_IX_CHANGES *changes;
} TOLD;

static void told(void *ctx, const char *path, const CTUI_WM_FILES_XATTRS *x) {
  TOLD *told_ctx = ctx;
  ctui_wm_files_index_changes_xattrs(told_ctx->changes, path, x);
}

static void save(FILES_UI *ui) {
  FILES_UI_TAGS *tags = &ui->tg;
  CTUI_WM_FILES_XATTRS after = tags->before;

  ctui_wm_files_tags_tidy(tags->tags, after.tags, sizeof after.tags);
  memcpy(after.comment, tags->comment, sizeof after.comment);
  int rating = tags->rows[ROW_RATING].value;

  if (tags->mixed & CTUI_WM_FILES_MIXED_RATING) {
    rating--; /* "(mixed)" first: left alone */
  }

  /* a rating left as it was keeps Dolphin's half stars */
  if (rating >= 0 && !(rating == ctui_wm_files_stars(tags->before.rating) ||
                       (rating == 0 && tags->before.rating < 0))) {
    after.rating = rating ? rating * 2 : -1;
  }

  char index[PATH_MAX];
  TOLD told_ctx = {NULL};

  if (ctui_wm_files_index_path(index, sizeof index) == 0 &&
      ctui_wm_files_index_stale(index) >= 0) {
    told_ctx.changes = ctui_wm_files_index_changes_open(index);
  }

  int count = ctui_wm_files_xattrs_apply(
      tags->paths, tags->npaths, &tags->before, &after, told, &told_ctx);
  int saved_errno = errno;

  ctui_wm_files_index_changes_close(told_ctx.changes);
  if (count < 0) {
    ctui_wm_files_ui_status(ui, "can't tag: %s",
                            saved_errno == ENOTSUP
                                ? "this file system keeps no tags"
                                : strerror(saved_errno));
  }

  else if (count < tags->npaths) {
    ctui_wm_files_ui_status(ui, "tagged %d of %d files", count, tags->npaths);
  }

  else {
    ctui_wm_files_ui_status(ui, "%s", count == 1 ? "saved" : "saved on each");
  }

  ctui_wm_files_ui_tags_close(ui);
  ui->pv_name[0] = '\0'; /* the preview's card says them */
  ctui_wm_files_ui_preview_update(ui);
}

/* Tab in Tags: the tag being typed (after the last comma) completed from
 * the first in use that starts so and isn't in the list yet */
static void complete(FILES_UI *ui) {
  FILES_UI_TAGS *tags = &ui->tg;
  char *last = strrchr(tags->tags, ',');
  char *part = last ? last + 1 : tags->tags;

  while (*part == ' ') {
    part++;
  }

  size_t len = strlen(part);
  const char *cur = tags->known;
  const char *first = NULL;
  size_t first_len = 0;

  while (*cur) {
    size_t text_len = strcspn(cur, ",");
    char tag[CTUI_WM_FILES_TAGS_MAX];

    snprintf(tag, sizeof tag, "%.*s", (int)text_len, cur);
    if (text_len > len && !strncasecmp(cur, part, len) &&
        !ctui_wm_files_tags_has(tags->tags, tag)) {
      first = cur;
      first_len = text_len;
      break;
    }

    cur += text_len + (cur[text_len] == ',');
  }

  if (!first) {
    return;
  }

  size_t at = (size_t)(part - tags->tags);
  if (at + first_len + 3 > sizeof tags->tags) {
    return;
  }

  memcpy(tags->tags + at, first, first_len);
  memcpy(tags->tags + at + first_len, ", ", 3);
  tags->tags_e.cursor = strlen(tags->tags);
}

static void result(FILES_UI *ui, int what) {
  FILES_UI_TAGS *tags = &ui->tg;
  if (what != CTUI_FORM_PRESSED) {
    return;
  }

  if (tags->form.focus == ROW_CANCEL) {
    ctui_wm_files_ui_tags_close(ui);
  }

  else {
    save(ui); /* Save, or Enter in a text row */
  }
}

int ctui_wm_files_ui_tags_key(FILES_UI *ui,
                              const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  FILES_UI_TAGS *tags = &ui->tg;
  if (keypress->type == CTUI_KEY_ESC && !ctui_form_list_open(&tags->form)) {
    ctui_wm_files_ui_tags_close(ui);
    return 1;
  }

  if (keypress->type == CTUI_KEY_TAB && tags->form.focus == ROW_TAGS) {
    complete(ui);
    return 1;
  }

  if (keypress->type == CTUI_KEY_ENTER && !ctui_form_list_open(&tags->form) &&
      tags->form.focus == ROW_RATING) {
    save(ui);
    return 1;
  }

  result(ui, ctui_form_key(&tags->form, keypress));
  return 1;
}

int ctui_wm_files_ui_tags_mouse(FILES_UI *ui,
                                const CTUI_MOUSE_EVENT_DATA *mouse) {
  FILES_UI_TAGS *tags = &ui->tg;
  int inside = mouse->col >= tags->form_w.x &&
               mouse->col < tags->form_w.x + tags->form_w.w &&
               mouse->row >= tags->form_w.y &&
               mouse->row < tags->form_w.y + tags->form_w.h;
  int what = inside ? ctui_form_mouse(&tags->form, &tags->form_w, mouse) : 0;

  if (what != CTUI_FORM_HOVER) {
    result(ui, what);
  }

  return 1;
}

void ctui_wm_files_ui_tags_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  FILES_UI *ui = FILES_UI_OF(self, tg.form_w);
  (void)comp;
  self->x = ui->tg.x + 2;
  self->y = ui->tg.y + 1;
  self->w = ui->tg.w - 4;
  self->h = ui->tg.h - 4;
}

void ctui_wm_files_ui_tags_render(FILES_UI *ui, CTUI_WIDGET *self,
                                  CTUI_COMPOSITOR *comp) {
  FILES_UI_TAGS *tags = &ui->tg;
  const CTUI_STYLE *style = &ui->sh.style;
  int w = self->w - 4 < 72 ? self->w - 4 : 72;
  /* the rows (the rating's list drops under its row, inside the box),
   * the tags in use, the keys */
  int h = ROW_RATING + 1 + 7 + 4;

  if (h > self->h - 1) {
    h = self->h - 1;
  }

  if (w < 36 || h < 10) {
    return;
  }

  tags->w = w;
  tags->h = h;
  tags->x = self->x + (self->w - w) / 2;
  tags->y = self->y + (self->h > h + 3 ? 2 : 0);
  ctui_wm_appshell_box(&ui->sh, self, comp, tags->y - self->y,
                       tags->x - self->x, w, h, tags->title,
                       "\xe2\x86\x91\xe2\x86\x93 move \xc2\xb7 tab complete "
                       "\xc2\xb7 enter save \xc2\xb7 esc cancel");
  ctui_widget_init(&tags->form_w, comp);
  ctui_widget_dispatch_render(&tags->form_w, comp);
  int row = tags->y - self->y + h - 3;
  ctui_widget_puts(self, comp, row, tags->x - self->x + 2,
                   "in use:", style->dim_fg, style->bg);
  char shown[sizeof tags->known];

  snprintf(shown, sizeof shown, "%s",
           tags->known[0] ? tags->known : "(none yet)");
  for (char *c = shown; *c; c++) {
    *c = *c == ',' ? ' ' : *c;
  }

  ctui_widget_puts_cut(self, comp, row, tags->x - self->x + 10, shown, w - 12,
                       style->fg, style->bg);
}
