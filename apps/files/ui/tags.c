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
  FILES_UI_TAGS *tg = &ui->tg;
  char err[256], list[CTUI_WM_FILES_TAGS_MAX * 2];
  tg->known[0] = '\0';
  CTUI_WM_FILES_INDEX *ix = ctui_wm_files_index_open(NULL, err, sizeof err);
  CTUI_WM_FILES_IX_SPARSE sp;
  if (ix && ctui_wm_files_index_sparse(ix, "col.xtags", &sp) == 0) {
    for (int i = 0; i < sp.n && sp.str; i++) {
      snprintf(list, sizeof list, "%s,%s", tg->known, sp.str[i]);
      ctui_wm_files_tags_tidy(list, tg->known, sizeof tg->known);
    }
  }
  ctui_wm_files_index_close(ix);
  for (int i = 0; i < ui->dir.shown_count && i < 4096; i++) {
    CTUI_WM_FILE *f = ctui_wm_files_at(&ui->dir, i);
    char path[PATH_MAX];
    CTUI_WM_FILES_XATTRS x;
    if (ctui_wm_files_join(&ui->dir, f->name, path, sizeof path) == 0 &&
        ctui_wm_files_xattrs_read(path, &x) && x.tags[0]) {
      snprintf(list, sizeof list, "%s,%s", tg->known, x.tags);
      ctui_wm_files_tags_tidy(list, tg->known, sizeof tg->known);
    }
  }
}

static CTUI_FORM_ROW entry_row(const char *label, CTUI_ENTRY *e, char *buf,
                               size_t cap, const char *hint) {
  *e = (CTUI_ENTRY){
      .buf = buf, .cap = cap, .cursor = strlen(buf), .placeholder = hint};
  return (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY, .label = label, .entry = e};
}

void ctui_wm_files_ui_tags_open(FILES_UI *ui) {
  FILES_UI_TAGS *tg = &ui->tg;
  if (in_archive(ui) || ctui_wm_files_ui_in_trash(ui)) {
    ctui_wm_files_ui_status(ui, "no tags in %s",
                            in_archive(ui) ? "an archive" : "the trash");
    return;
  }
  int n;
  char **paths = ctui_wm_files_ui_targets(ui, &n);
  if (!n) {
    ctui_wm_files_ui_paths_free(paths, n);
    ctui_wm_files_ui_status(ui, "nothing to tag");
    return;
  }
  ctui_wm_files_ui_tags_close(ui);
  tg->paths = paths;
  tg->npaths = n;
  ctui_wm_files_xattrs_shared(paths, n, &tg->before, &tg->mixed);
  memcpy(tg->tags, tg->before.tags, sizeof tg->tags);
  memcpy(tg->comment, tg->before.comment, sizeof tg->comment);
  known_load(ui);
  const char *slash = strrchr(paths[0], '/');
  if (n == 1) {
    snprintf(tg->title, sizeof tg->title, "Tags: %s",
             slash ? slash + 1 : paths[0]);
  } else {
    snprintf(tg->title, sizeof tg->title, "Tags: %d files", n);
  }
  int mixed_r = tg->mixed & CTUI_WM_FILES_MIXED_RATING;
  int stars = ctui_wm_files_stars(tg->before.rating);
  tg->rows[ROW_TAGS] =
      entry_row("Tags", &tg->tags_e, tg->tags, sizeof tg->tags,
                n > 1 ? "what all of them have (their others stay)"
                      : "a, b, c (tab completes one in use)");
  tg->rows[ROW_RATING] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                      .label = "Rating",
                      .value = mixed_r     ? 0
                               : stars < 0 ? 0
                                           : stars,
                      .options = mixed_r ? STARS_MIXED : STARS,
                      .option_count = mixed_r ? 7 : 6};
  tg->rows[ROW_COMMENT] = entry_row(
      "Comment", &tg->comment_e, tg->comment, sizeof tg->comment,
      tg->mixed & CTUI_WM_FILES_MIXED_COMMENT ? "(mixed: kept unless typed)"
                                              : "a line");
  tg->rows[ROW_SAVE] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Save"};
  tg->rows[ROW_CANCEL] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  tg->form = (CTUI_FORM){.rows = tg->rows,
                         .count = 5,
                         .drag = -1,
                         .label_width = 10,
                         .style = &ui->sh.style};
  ctui_form_focus(&tg->form, ROW_TAGS);
  tg->open = 1;
  ui->status[0] = '\0';
}

void ctui_wm_files_ui_tags_close(FILES_UI *ui) {
  FILES_UI_TAGS *tg = &ui->tg;
  ctui_wm_files_ui_paths_free(tg->paths, tg->npaths);
  tg->paths = NULL;
  tg->npaths = 0;
  tg->open = 0;
}

/* each file written: the index's change file told */
typedef struct {
  CTUI_WM_FILES_IX_CHANGES *changes;
} TOLD;

static void told(void *ud, const char *path, const CTUI_WM_FILES_XATTRS *x) {
  TOLD *t = ud;
  ctui_wm_files_index_changes_xattrs(t->changes, path, x);
}

static void save(FILES_UI *ui) {
  FILES_UI_TAGS *tg = &ui->tg;
  CTUI_WM_FILES_XATTRS after = tg->before;
  ctui_wm_files_tags_tidy(tg->tags, after.tags, sizeof after.tags);
  memcpy(after.comment, tg->comment, sizeof after.comment);
  int r = tg->rows[ROW_RATING].value;
  if (tg->mixed & CTUI_WM_FILES_MIXED_RATING) {
    r--; /* "(mixed)" first: left alone */
  }
  /* a rating left as it was keeps Dolphin's half stars */
  if (r >= 0 && !(r == ctui_wm_files_stars(tg->before.rating) ||
                  (r == 0 && tg->before.rating < 0))) {
    after.rating = r ? r * 2 : -1;
  }
  char index[PATH_MAX];
  TOLD t = {NULL};
  if (ctui_wm_files_index_path(index, sizeof index) == 0 &&
      ctui_wm_files_index_stale(index) >= 0) {
    t.changes = ctui_wm_files_index_changes_open(index);
  }
  int n = ctui_wm_files_xattrs_apply(tg->paths, tg->npaths, &tg->before, &after,
                                     told, &t);
  int e = errno;
  ctui_wm_files_index_changes_close(t.changes);
  if (n < 0) {
    ctui_wm_files_ui_status(ui, "can't tag: %s",
                            e == ENOTSUP ? "this file system keeps no tags"
                                         : strerror(e));
  } else if (n < tg->npaths) {
    ctui_wm_files_ui_status(ui, "tagged %d of %d files", n, tg->npaths);
  } else {
    ctui_wm_files_ui_status(ui, "%s", n == 1 ? "saved" : "saved on each");
  }
  ctui_wm_files_ui_tags_close(ui);
  ui->pv_name[0] = '\0'; /* the preview's card says them */
  ctui_wm_files_ui_preview_update(ui);
}

/* Tab in Tags: the tag being typed (after the last comma) completed from
 * the first in use that starts so and isn't in the list yet */
static void complete(FILES_UI *ui) {
  FILES_UI_TAGS *tg = &ui->tg;
  char *last = strrchr(tg->tags, ',');
  char *part = last ? last + 1 : tg->tags;
  while (*part == ' ') {
    part++;
  }
  size_t pl = strlen(part);
  const char *p = tg->known;
  const char *first = NULL;
  size_t first_len = 0;
  while (*p) {
    size_t n = strcspn(p, ",");
    char tag[CTUI_WM_FILES_TAGS_MAX];
    snprintf(tag, sizeof tag, "%.*s", (int)n, p);
    if (n > pl && !strncasecmp(p, part, pl) &&
        !ctui_wm_files_tags_has(tg->tags, tag)) {
      first = p;
      first_len = n;
      break;
    }
    p += n + (p[n] == ',');
  }
  if (!first) {
    return;
  }
  size_t at = (size_t)(part - tg->tags);
  if (at + first_len + 3 > sizeof tg->tags) {
    return;
  }
  memcpy(tg->tags + at, first, first_len);
  memcpy(tg->tags + at + first_len, ", ", 3);
  tg->tags_e.cursor = strlen(tg->tags);
}

static void result(FILES_UI *ui, int what) {
  FILES_UI_TAGS *tg = &ui->tg;
  if (what != CTUI_FORM_PRESSED) {
    return;
  }
  if (tg->form.focus == ROW_CANCEL) {
    ctui_wm_files_ui_tags_close(ui);
  } else {
    save(ui); /* Save, or Enter in a text row */
  }
}

int ctui_wm_files_ui_tags_key(FILES_UI *ui,
                              const CTUI_KEYPRESS_EVENT_DATA *kp) {
  FILES_UI_TAGS *tg = &ui->tg;
  if (kp->type == CTUI_KEY_ESC && !ctui_form_list_open(&tg->form)) {
    ctui_wm_files_ui_tags_close(ui);
    return 1;
  }
  if (kp->type == CTUI_KEY_TAB && tg->form.focus == ROW_TAGS) {
    complete(ui);
    return 1;
  }
  if (kp->type == CTUI_KEY_ENTER && !ctui_form_list_open(&tg->form) &&
      tg->form.focus == ROW_RATING) {
    save(ui);
    return 1;
  }
  result(ui, ctui_form_key(&tg->form, kp));
  return 1;
}

int ctui_wm_files_ui_tags_mouse(FILES_UI *ui, const CTUI_MOUSE_EVENT_DATA *m) {
  FILES_UI_TAGS *tg = &ui->tg;
  int inside = m->col >= tg->form_w.x && m->col < tg->form_w.x + tg->form_w.w &&
               m->row >= tg->form_w.y && m->row < tg->form_w.y + tg->form_w.h;
  int what = inside ? ctui_form_mouse(&tg->form, &tg->form_w, m) : 0;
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
  FILES_UI_TAGS *tg = &ui->tg;
  const CTUI_STYLE *st = &ui->sh.style;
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
  tg->w = w;
  tg->h = h;
  tg->x = self->x + (self->w - w) / 2;
  tg->y = self->y + (self->h > h + 3 ? 2 : 0);
  ctui_wm_appshell_box(&ui->sh, self, comp, tg->y - self->y, tg->x - self->x, w,
                       h, tg->title,
                       "\xe2\x86\x91\xe2\x86\x93 move \xc2\xb7 tab complete "
                       "\xc2\xb7 enter save \xc2\xb7 esc cancel");
  ctui_widget_init(&tg->form_w, comp);
  ctui_widget_dispatch_render(&tg->form_w, comp);
  int row = tg->y - self->y + h - 3;
  ctui_widget_puts(self, comp, row, tg->x - self->x + 2, "in use:", st->dim_fg,
                   st->bg);
  char shown[sizeof tg->known];
  snprintf(shown, sizeof shown, "%s", tg->known[0] ? tg->known : "(none yet)");
  for (char *c = shown; *c; c++) {
    *c = *c == ',' ? ' ' : *c;
  }
  ctui_widget_puts_cut(self, comp, row, tg->x - self->x + 10, shown, w - 12,
                       st->fg, st->bg);
}
