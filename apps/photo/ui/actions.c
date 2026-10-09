/* ctui-photo's menu actions (photo_internal.h): the File menu's opening
 * and saving, the engine's work as history steps (an item on the
 * worker, selections it finds, content-aware fill, fill, rotate, crop),
 * and every menu action. */
#define _GNU_SOURCE

#include "photo_internal.h"

#include "compositor/wlsel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* the clipboard (below) */
static void copy(PHOTO_UI *ui);
static void paste_now(PHOTO_UI *ui);

/* --- the engine's work as history steps --- */

typedef struct {
  char label[48];
  char *json;
  unsigned char *px, *mask; /* the picture's copy it works on */
  int w, h, rc;
  CTUI_WM_PHOTO_RECT r;
  char err[256];
} ITEM_JOB;

static void item_work(PHOTO_UI *ui, void *arg, const int *cancel) {
  ITEM_JOB *j = arg;
  j->rc = ui->ops->apply(j->px, j->w, j->h, j->mask, j->json, cancel,
                         &ui->progress, j->err, sizeof j->err);
}

static void item_done(PHOTO_UI *ui, void *arg) {
  ITEM_JOB *j = arg;
  __atomic_store_n(&ui->progress, -1, __ATOMIC_RELAXED);
  if (j->rc == 0) {
    for (int y = 0; y < j->r.h; y++) {
      size_t at =
          ((size_t)(j->r.y + y) * (size_t)ui->doc.w + (size_t)j->r.x) * 4;
      memcpy(ui->doc.px + at, j->px + at, (size_t)j->r.w * 4);
    }
    ctui_wm_photo_doc_commit(&ui->doc);
    ctui_wm_photo_changed(ui, j->r);
    ctui_wm_photo_say(ui, "%s", j->label);
  } else {
    ctui_wm_photo_doc_cancel(&ui->doc);
    if (j->rc == 1) {
      ctui_wm_photo_say(ui, "%s cancelled", j->label);
    } else {
      ctui_wm_photo_dlg_message(ui, j->label, j->err, NULL, NULL, NULL, NULL);
    }
  }
  ctui_wm_photo_title_set(ui);
  free(j->json);
  free(j->px);
  free(j->mask);
  free(j);
  ctui_wm_photo_dirty_all(ui);
}

void ctui_wm_photo_run_item(PHOTO_UI *ui, const char *label, const char *json) {
  if (!ui->have_doc || ctui_wm_photo_busy(ui)) {
    return;
  }
  ITEM_JOB *j = calloc(1, sizeof *j);
  size_t n = (size_t)ui->doc.w * (size_t)ui->doc.h;
  if (!j) {
    return;
  }
  snprintf(j->label, sizeof j->label, "%s", label);
  /* "Gaussian Blur…" names the step "Gaussian Blur" */
  char *dots = strstr(j->label, "\xe2\x80\xa6");
  if (dots) {
    *dots = '\0';
  }
  j->json = strdup(json);
  j->px = malloc(n * 4);
  j->mask = ui->doc.mask ? malloc(n) : NULL;
  j->w = ui->doc.w;
  j->h = ui->doc.h;
  j->r = ctui_wm_photo_work_rect(ui);
  if (!j->json || !j->px || (ui->doc.mask && !j->mask) ||
      ctui_wm_photo_doc_begin(&ui->doc, j->label, j->r.x, j->r.y, j->r.w,
                              j->r.h) != 0) {
    free(j->json);
    free(j->px);
    free(j->mask);
    free(j);
    ctui_wm_photo_say(ui, "Not enough memory for %s", label);
    return;
  }
  memcpy(j->px, ui->doc.px, n * 4);
  if (j->mask) {
    memcpy(j->mask, ui->doc.mask, n);
  }
  ui->undo_toggled = 0;
  __atomic_store_n(&ui->progress, 0, __ATOMIC_RELAXED);
  ctui_wm_photo_job(ui, item_work, item_done, j, 1);
}

/* a selection the engine finds (subject, sky): on the worker */
typedef struct {
  char what[16];
  unsigned char *px, *out;
  int w, h, rc;
  char err[256];
} SEL_JOB;

static void sel_work(PHOTO_UI *ui, void *arg, const int *cancel) {
  (void)cancel;
  SEL_JOB *j = arg;
  j->rc = ui->ops->select(j->px, j->w, j->h, j->what, j->out, j->err,
                          sizeof j->err);
}

static void sel_done(PHOTO_UI *ui, void *arg) {
  SEL_JOB *j = arg;
  if (j->rc == 1 && j->w == ui->doc.w && j->h == ui->doc.h) {
    ctui_wm_photo_doc_select(
        &ui->doc, !strcmp(j->what, "sky") ? "Sky" : "Subject", j->out);
    j->out = NULL;
  } else if (j->rc == 0) {
    ctui_wm_photo_say(ui, "No %s found", j->what);
  } else {
    ctui_wm_photo_dlg_message(ui, "Select", j->err, NULL, NULL, NULL, NULL);
  }
  free(j->px);
  free(j->out);
  free(j);
  ctui_wm_photo_dirty_all(ui);
}

static void select_find(PHOTO_UI *ui, const char *what) {
  SEL_JOB *j = calloc(1, sizeof *j);
  size_t n = (size_t)ui->doc.w * (size_t)ui->doc.h;
  if (!j || !(j->px = malloc(n * 4)) || !(j->out = malloc(n))) {
    if (j) {
      free(j->px);
    }
    free(j);
    return;
  }
  memcpy(j->px, ui->doc.px, n * 4);
  snprintf(j->what, sizeof j->what, "%s", what);
  j->w = ui->doc.w;
  j->h = ui->doc.h;
  ctui_wm_photo_job(ui, sel_work, sel_done, j, 1);
}

/* Content-Aware Fill inside mask (heal's own, or the selection) */
typedef struct {
  unsigned char *px, *mask;
  int w, h, rc;
  CTUI_WM_PHOTO_RECT r;
  char label[32];
} FILL_JOB;

static void fill_work(PHOTO_UI *ui, void *arg, const int *cancel) {
  (void)cancel;
  FILL_JOB *j = arg;
  j->rc = ui->ops->fill_aware(j->px, j->w, j->h, j->mask, NULL, 0);
}

static void fill_done(PHOTO_UI *ui, void *arg) {
  FILL_JOB *j = arg;
  if (j->rc == 1) {
    for (int y = 0; y < j->r.h; y++) {
      size_t at =
          ((size_t)(j->r.y + y) * (size_t)ui->doc.w + (size_t)j->r.x) * 4;
      memcpy(ui->doc.px + at, j->px + at, (size_t)j->r.w * 4);
    }
    ctui_wm_photo_doc_commit(&ui->doc);
    ctui_wm_photo_changed(ui, j->r);
  } else {
    ctui_wm_photo_doc_cancel(&ui->doc);
  }
  free(j->px);
  free(j->mask);
  free(j);
  ctui_wm_photo_title_set(ui);
  ctui_wm_photo_dirty_all(ui);
}

/* takes mask over */
void ctui_wm_photo_fill_aware(PHOTO_UI *ui, const char *label,
                              unsigned char *mask) {
  FILL_JOB *j = calloc(1, sizeof *j);
  size_t n = (size_t)ui->doc.w * (size_t)ui->doc.h;
  if (!j || !mask || !(j->px = malloc(n * 4))) {
    free(j);
    free(mask);
    return;
  }
  j->mask = mask;
  j->w = ui->doc.w;
  j->h = ui->doc.h;
  /* what it changes: the hole's box */
  CTUI_WM_PHOTO_DOC tmp = {.mask = mask, .w = ui->doc.w, .h = ui->doc.h};
  if (ctui_wm_photo_doc_sel_box(&tmp, &j->r) != 0 ||
      ctui_wm_photo_doc_begin(&ui->doc, label, j->r.x, j->r.y, j->r.w,
                              j->r.h) != 0) {
    free(j->px);
    free(j->mask);
    free(j);
    return;
  }
  memcpy(j->px, ui->doc.px, n * 4);
  snprintf(j->label, sizeof j->label, "%s", label);
  ctui_wm_photo_job(ui, fill_work, fill_done, j, 1);
}

/* Edit > Fill's colours over the selection (Delete: the background) */
void ctui_wm_photo_fill(PHOTO_UI *ui, const char *label,
                        const unsigned char rgb[3], double opacity) {
  CTUI_WM_PHOTO_RECT r = ctui_wm_photo_work_rect(ui);
  if (ctui_wm_photo_doc_begin(&ui->doc, label, r.x, r.y, r.w, r.h) != 0) {
    return;
  }
  for (int y = r.y; y < r.y + r.h; y++) {
    for (int x = r.x; x < r.x + r.w; x++) {
      size_t i = (size_t)y * (size_t)ui->doc.w + (size_t)x;
      double k = opacity * (ui->doc.mask ? ui->doc.mask[i] / 255.0 : 1);
      unsigned char *p = ui->doc.px + i * 4;
      for (int c = 0; c < 3; c++) {
        p[c] = (unsigned char)lround(p[c] + (rgb[c] - p[c]) * k);
      }
    }
  }
  ctui_wm_photo_doc_commit(&ui->doc);
  ctui_wm_photo_changed(ui, r);
  ctui_wm_photo_title_set(ui);
  ui->undo_toggled = 0;
}

/* Image > Rotate Canvas: 0 180°, 1 CW, 2 CCW, 3 flip h, 4 flip v */
static void rotate(PHOTO_UI *ui, int how) {
  static const char *const L[] = {"Rotate 180°", "Rotate 90° CW",
                                  "Rotate 90° CCW", "Flip Horizontal",
                                  "Flip Vertical"};
  int w = ui->doc.w, h = ui->doc.h;
  int nw = how == 1 || how == 2 ? h : w, nh = how == 1 || how == 2 ? w : h;
  unsigned char *np = malloc((size_t)w * (size_t)h * 4);
  unsigned char *nm = ui->doc.mask ? malloc((size_t)w * (size_t)h) : NULL;
  if (!np || (ui->doc.mask && !nm) ||
      ctui_wm_photo_doc_begin_full(&ui->doc, L[how]) != 0) {
    free(np);
    free(nm);
    return;
  }
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      int dx, dy;
      switch (how) {
      case 0:
        dx = w - 1 - x, dy = h - 1 - y;
        break;
      case 1:
        dx = h - 1 - y, dy = x;
        break;
      case 2:
        dx = y, dy = w - 1 - x;
        break;
      case 3:
        dx = w - 1 - x, dy = y;
        break;
      default:
        dx = x, dy = h - 1 - y;
      }
      size_t s = (size_t)y * (size_t)w + (size_t)x;
      size_t d = (size_t)dy * (size_t)nw + (size_t)dx;
      memcpy(np + d * 4, ui->doc.px + s * 4, 4);
      if (nm) {
        nm[d] = ui->doc.mask[s];
      }
    }
  }
  free(ui->doc.px);
  free(ui->doc.mask);
  ui->doc.px = np;
  ui->doc.mask = nm;
  ui->doc.w = nw;
  ui->doc.h = nh;
  ctui_wm_photo_doc_commit(&ui->doc);
  ctui_wm_photo_reset_view(ui);
  ctui_wm_photo_title_set(ui);
}

/* the picture cut to r (Crop) */
void ctui_wm_photo_crop_to(PHOTO_UI *ui, CTUI_WM_PHOTO_RECT r,
                           const char *label) {
  r = ctui_wm_photo_rect_clip(r, ui->doc.w, ui->doc.h);
  if (r.w <= 0 || r.h <= 0 ||
      ctui_wm_photo_doc_begin_full(&ui->doc, label) != 0) {
    return;
  }
  unsigned char *np = malloc((size_t)r.w * (size_t)r.h * 4);
  if (!np) {
    ctui_wm_photo_doc_cancel(&ui->doc);
    return;
  }
  for (int y = 0; y < r.h; y++) {
    memcpy(np + (size_t)y * (size_t)r.w * 4,
           ui->doc.px +
               ((size_t)(r.y + y) * (size_t)ui->doc.w + (size_t)r.x) * 4,
           (size_t)r.w * 4);
  }
  free(ui->doc.px);
  free(ui->doc.mask);
  ui->doc.mask = NULL; /* Photoshop deselects after a crop */
  ui->doc.px = np;
  ui->doc.w = r.w;
  ui->doc.h = r.h;
  ctui_wm_photo_doc_commit(&ui->doc);
  ctui_wm_photo_reset_view(ui);
  ctui_wm_photo_title_set(ui);
}

void ctui_wm_photo_crop_box(PHOTO_UI *ui) {
  double x0 = fmin(ui->ox0, ui->ox1), y0 = fmin(ui->oy0, ui->oy1);
  double x1 = fmax(ui->ox0, ui->ox1), y1 = fmax(ui->oy0, ui->oy1);
  ui->crop = 0;
  ui->over = PHOTO_OVER_NONE;
  ctui_wm_photo_crop_to(ui,
                        (CTUI_WM_PHOTO_RECT){(int)lround(x0), (int)lround(y0),
                                             (int)lround(x1 - x0),
                                             (int)lround(y1 - y0)},
                        "Crop");
}

/* --- the file menu --- */

static void quit_now(PHOTO_UI *ui) {
  (void)ui;
  ctui_app_quit();
}

/* where the chooser starts: beside the picture, else ~/Pictures (NULL:
 * the cwd) */
static const char *start_dir(PHOTO_UI *ui, char *dir, size_t cap) {
  dir[0] = '\0';
  if (ui->have_doc && ui->doc.path[0]) {
    snprintf(dir, cap, "%s", ui->doc.path);
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) {
      *slash = '\0';
      return dir;
    }
  }
  const char *home = getenv("HOME");
  if (home) {
    snprintf(dir, cap, "%s/Pictures", home);
    if (access(dir, X_OK) == 0) {
      return dir;
    }
  }
  return NULL;
}

static void open_chosen(PHOTO_UI *ui) {
  char path[CTUI_WM_PHOTO_PATH];
  static const char *const FILTERS[] = {
      "Pictures\tglob:*.jpg\tglob:*.jpeg\tglob:*.png\tglob:*.tif\tglob:*.tiff"
      "\tglob:*.webp\tglob:*.gif\tglob:*.bmp\tglob:*.psd\tglob:*.jxl"
      "\tglob:*.dng\tglob:*.nef\tglob:*.cr2\tglob:*.cr3\tglob:*.arw"
      "\tglob:*.raf\tglob:*.orf\tglob:*.rw2",
      NULL};
  char dir[CTUI_WM_PHOTO_PATH];
  int rc =
      ctui_wm_appshell_choose(&ui->sh, "open", start_dir(ui, dir, sizeof dir),
                              NULL, "Open", FILTERS, path, sizeof path);
  ctui_wm_photo_dirty_all(ui);
  if (rc == 1) {
    ctui_wm_photo_open(ui, path);
  }
}

/* the JPEG Options dialog said OK (dialogs.c) */
void ctui_wm_photo_save_jpeg(PHOTO_UI *ui, int quality) {
  ui->save_quality = quality;
  if (ctui_wm_photo_save(ui, ui->save_path, quality) == 0 && 0) {
  }
}

static void save_to(PHOTO_UI *ui, const char *path) {
  snprintf(ui->save_path, sizeof ui->save_path, "%s", path);
  const char *dot = strrchr(path, '.');
  if (dot && (!strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg"))) {
    ctui_wm_photo_dlg_kind(ui, PHOTO_DLG_JPEG, ui->save_quality);
    return;
  }
  ctui_wm_photo_save(ui, path, ui->save_quality);
}

static void save_as(PHOTO_UI *ui) {
  char path[CTUI_WM_PHOTO_PATH], name[256];
  const char *n = ctui_wm_photo_name(ui);
  /* a RAW or another format saves as TIFF beside it */
  snprintf(name, sizeof name, "%s", n);
  char *dot = strrchr(name, '.');
  if (dot) {
    *dot = '\0';
  }
  size_t l = strlen(name);
  snprintf(name + l, sizeof name - l, "%s", ".tif");
  if (ui->doc.path[0]) {
    const char *d = strrchr(ui->doc.path, '.');
    if (d && (!strcasecmp(d, ".jpg") || !strcasecmp(d, ".jpeg") ||
              !strcasecmp(d, ".png") || !strcasecmp(d, ".tif") ||
              !strcasecmp(d, ".tiff"))) {
      snprintf(name, sizeof name, "%s", n);
    }
  }
  char dir[CTUI_WM_PHOTO_PATH];
  int rc =
      ctui_wm_appshell_choose(&ui->sh, "save", start_dir(ui, dir, sizeof dir),
                              name, "Save As", NULL, path, sizeof path);
  ctui_wm_photo_dirty_all(ui);
  if (rc == 1) {
    save_to(ui, path);
  }
}

static void save(PHOTO_UI *ui) {
  const char *d = ui->doc.path[0] ? strrchr(ui->doc.path, '.') : NULL;
  if (d && (!strcasecmp(d, ".png") || !strcasecmp(d, ".tif") ||
            !strcasecmp(d, ".tiff") || !strcasecmp(d, ".jpg") ||
            !strcasecmp(d, ".jpeg"))) {
    save_to(ui, ui->doc.path);
  } else {
    save_as(ui);
  }
}

static void revert(PHOTO_UI *ui) {
  if (ui->doc.path[0]) {
    char p[CTUI_WM_PHOTO_PATH];
    snprintf(p, sizeof p, "%s", ui->doc.path);
    ctui_wm_photo_open(ui, p);
  }
}

/* --- actions --- */

static void about(PHOTO_UI *ui) {
  char t[512];
  snprintf(t, sizeof t,
           "ctui-photo: Photoshop 5's window in the terminal.\n\n"
           "Engine: %s -- lightcraft's Camera Raw and codecs, photocraft's "
           "filters, adjustments and tools (storytold's Craft apps, "
           "through ctui-rs).",
           ui->ops->version());
  ctui_wm_photo_dlg_message(ui, "About ctui-photo", t, NULL, NULL, NULL, NULL);
}

void ctui_wm_photo_act(PHOTO_UI *ui, int act, int arg) {
  int doc = ui->have_doc;
  ui->status[0] = '\0';
  switch (act) {
  case CTUI_WM_PHOTO_ACT_NEW:
    ctui_wm_photo_dlg_kind(ui, PHOTO_DLG_NEW, 0);
    return;
  case CTUI_WM_PHOTO_ACT_OPEN:
    ctui_wm_photo_unsaved_then(ui, open_chosen);
    return;
  case CTUI_WM_PHOTO_ACT_QUIT:
    ctui_wm_photo_unsaved_then(ui, quit_now);
    return;
  case CTUI_WM_PHOTO_ACT_KEYS:
    ctui_wm_photo_dlg_kind(ui, PHOTO_DLG_KEYS, 0);
    return;
  case CTUI_WM_PHOTO_ACT_ABOUT:
    about(ui);
    return;
  case CTUI_WM_PHOTO_ACT_PASTE:
    if (!ctui_wm_photo_busy(ui)) {
      ctui_wm_photo_unsaved_then(ui, paste_now);
    }
    return;
  case CTUI_WM_PHOTO_ACT_PALETTE:
    if (arg >= 0 && arg < CTUI_WM_PHOTO_PALS) {
      ui->pal[arg] = !ui->pal[arg];
      ctui_wm_photo_layout(ui, ui->rows, ui->cols);
      ctui_wm_photo_canvas_resize(ui);
      ctui_wm_photo_dirty_all(ui);
    }
    return;
  default:
    break;
  }
  if (!doc || ctui_wm_photo_busy(ui)) {
    return;
  }
  switch (act) {
  case CTUI_WM_PHOTO_ACT_REVERT:
    ctui_wm_photo_unsaved_then(ui, revert);
    break;
  case CTUI_WM_PHOTO_ACT_SAVE:
    save(ui);
    break;
  case CTUI_WM_PHOTO_ACT_SAVE_AS:
    save_as(ui);
    break;
  case CTUI_WM_PHOTO_ACT_UNDO: {
    int w = ui->doc.w, h = ui->doc.h;
    if (ui->undo_toggled && ctui_wm_photo_doc_redo(&ui->doc) == 0) {
      ui->undo_toggled = 0;
    } else if (ctui_wm_photo_doc_undo(&ui->doc) == 0) {
      ui->undo_toggled = 1;
    }
    if (w != ui->doc.w || h != ui->doc.h) {
      ctui_wm_photo_reset_view(ui);
    } else {
      ctui_wm_photo_changed(ui, (CTUI_WM_PHOTO_RECT){0, 0, 0, 0});
    }
    ctui_wm_photo_title_set(ui);
    break;
  }
  case CTUI_WM_PHOTO_ACT_STEP_FWD:
  case CTUI_WM_PHOTO_ACT_STEP_BACK: {
    int w = ui->doc.w, h = ui->doc.h;
    if (act == CTUI_WM_PHOTO_ACT_STEP_FWD) {
      ctui_wm_photo_doc_redo(&ui->doc);
    } else {
      ctui_wm_photo_doc_undo(&ui->doc);
    }
    ui->undo_toggled = 0;
    if (w != ui->doc.w || h != ui->doc.h) {
      ctui_wm_photo_reset_view(ui);
    } else {
      ctui_wm_photo_changed(ui, (CTUI_WM_PHOTO_RECT){0, 0, 0, 0});
    }
    ctui_wm_photo_title_set(ui);
    break;
  }
  case CTUI_WM_PHOTO_ACT_FILL:
    ctui_wm_photo_dlg_kind(ui, PHOTO_DLG_FILL, 0);
    break;
  case CTUI_WM_PHOTO_ACT_FILL_AWARE:
    if (!ui->doc.mask) {
      ctui_wm_photo_say(ui,
                        "Content-Aware Fill fills the selection: select first");
    } else {
      unsigned char *m = malloc((size_t)ui->doc.w * (size_t)ui->doc.h);
      if (m) {
        memcpy(m, ui->doc.mask, (size_t)ui->doc.w * (size_t)ui->doc.h);
        ctui_wm_photo_fill_aware(ui, "Content-Aware Fill", m);
      }
    }
    break;
  case CTUI_WM_PHOTO_ACT_COPY:
    copy(ui);
    break;
  case CTUI_WM_PHOTO_ACT_CUT:
    if (ui->doc.mask) { /* the copy has its own pixels: clear after it */
      copy(ui);
      ctui_wm_photo_fill(ui, "Cut", ui->bg, 1);
    }
    break;
  case CTUI_WM_PHOTO_ACT_CLEAR:
    /* only a selection: Del with nothing selected doesn't wipe it all */
    if (ui->doc.mask) {
      ctui_wm_photo_fill(ui, "Clear", ui->bg, 1);
    }
    break;
  case CTUI_WM_PHOTO_ACT_ITEM:
    if (arg >= 0 && arg < ui->menus.nitems) {
      CTUI_WM_PHOTO_ITEM *it = ui->menus.items[arg];
      if (it->nparams > 0) {
        ctui_wm_photo_dlg_item(ui, it);
      } else {
        CTUI_BUF b = {0};
        if (ctui_wm_photo_item_json(it, &b) == 0) {
          ctui_wm_photo_run_item(ui, it->label, b.s);
          if (strstr(it->base, "\"filter\"") &&
              !strstr(it->base, "\"adjust\"")) {
            snprintf(ui->last_filter, sizeof ui->last_filter, "%s", it->id);
          }
        }
        free(b.s);
      }
    }
    break;
  case CTUI_WM_PHOTO_ACT_LAST_FILTER: {
    CTUI_WM_PHOTO_ITEM *it =
        ui->last_filter[0]
            ? ctui_wm_photo_catalog_find(&ui->cat, ui->last_filter)
            : NULL;
    if (it) {
      CTUI_BUF b = {0};
      if (ctui_wm_photo_item_json(it, &b) == 0) {
        ctui_wm_photo_run_item(ui, it->label, b.s);
      }
      free(b.s);
    }
    break;
  }
  case CTUI_WM_PHOTO_ACT_CAMERA_RAW:
    ctui_wm_photo_raw_filter(ui);
    break;
  case CTUI_WM_PHOTO_ACT_IMAGE_SIZE:
    ctui_wm_photo_dlg_kind(ui, PHOTO_DLG_SIZE, 0);
    break;
  case CTUI_WM_PHOTO_ACT_CANVAS_SIZE:
    ctui_wm_photo_dlg_kind(ui, PHOTO_DLG_CANVAS, 0);
    break;
  case CTUI_WM_PHOTO_ACT_ROTATE:
    rotate(ui, arg);
    break;
  case CTUI_WM_PHOTO_ACT_CROP:
    if (ui->crop) {
      ctui_wm_photo_crop_box(ui);
    } else {
      CTUI_WM_PHOTO_RECT r;
      if (ctui_wm_photo_doc_sel_box(&ui->doc, &r) == 0) {
        ctui_wm_photo_crop_to(ui, r, "Crop");
      }
    }
    break;
  case CTUI_WM_PHOTO_ACT_SELECT_ALL: {
    unsigned char *m = malloc((size_t)ui->doc.w * (size_t)ui->doc.h);
    if (m) {
      memset(m, 255, (size_t)ui->doc.w * (size_t)ui->doc.h);
      ctui_wm_photo_doc_select(&ui->doc, "Select All", m);
    }
    break;
  }
  case CTUI_WM_PHOTO_ACT_DESELECT:
    if (ui->doc.mask) {
      ctui_wm_photo_doc_select(&ui->doc, "Deselect", NULL);
    }
    break;
  case CTUI_WM_PHOTO_ACT_RESELECT:
    if (ui->doc.last_mask && ui->doc.last_w == ui->doc.w &&
        ui->doc.last_h == ui->doc.h) {
      unsigned char *m = malloc((size_t)ui->doc.w * (size_t)ui->doc.h);
      if (m) {
        memcpy(m, ui->doc.last_mask, (size_t)ui->doc.w * (size_t)ui->doc.h);
        ctui_wm_photo_doc_select(&ui->doc, "Reselect", m);
      }
    }
    break;
  case CTUI_WM_PHOTO_ACT_INVERSE:
    ctui_wm_photo_doc_select(
        &ui->doc, "Select Inverse",
        ctui_wm_photo_sel_invert(ui->doc.mask, ui->doc.w, ui->doc.h));
    break;
  case CTUI_WM_PHOTO_ACT_SUBJECT:
    select_find(ui, "subject");
    break;
  case CTUI_WM_PHOTO_ACT_SKY:
    select_find(ui, "sky");
    break;
  case CTUI_WM_PHOTO_ACT_MODIFY:
    if (ui->doc.mask) {
      ctui_wm_photo_dlg_kind(ui, PHOTO_DLG_MODIFY, arg);
    }
    break;
  case CTUI_WM_PHOTO_ACT_ZOOM_IN:
    ctui_wm_photo_zoom_step(ui, 1);
    break;
  case CTUI_WM_PHOTO_ACT_ZOOM_OUT:
    ctui_wm_photo_zoom_step(ui, -1);
    break;
  case CTUI_WM_PHOTO_ACT_FIT:
    ctui_wm_photo_view_fit(&ui->view, ui->doc.w, ui->doc.h);
    ui->fitted = 1;
    break;
  case CTUI_WM_PHOTO_ACT_ACTUAL:
    ctui_wm_photo_zoom_to(ui, 1, ui->view.vw / 2.0, ui->view.vh / 2.0);
    break;
  case CTUI_WM_PHOTO_ACT_EDGES:
    ui->edges = !ui->edges;
    break;
  default:
    break;
  }
  ctui_wm_photo_dirty_all(ui);
}

/* --- the clipboard --- */

typedef struct {
  unsigned char *px; /* the box's pixels, the selection's coverage as alpha */
  int w, h, rc;
  unsigned char *png;
  size_t len;
  char err[256];
} COPY_JOB;

static void copy_work(PHOTO_UI *ui, void *arg, const int *cancel) {
  (void)cancel;
  COPY_JOB *j = arg;
  j->rc = ui->ops->encode(j->px, j->w, j->h, "png", 0, &j->png, &j->len, j->err,
                          sizeof j->err);
}

static void copy_done(PHOTO_UI *ui, void *arg) {
  COPY_JOB *j = arg;
  if (j->rc == 0) {
    CTUI_WM_WLSEL_ITEM it = {"image/png", (const char *)j->png, j->len};
    if (ctui_wm_wlsel_serve(&it, 1) == 0) {
      ctui_wm_photo_say(ui, "Copied %d x %d", j->w, j->h);
    } else {
      ctui_wm_photo_say(ui, "No clipboard here (a Wayland compositor with "
                            "ext-data-control)");
    }
  } else {
    ctui_wm_photo_dlg_message(ui, "Copy", j->err, NULL, NULL, NULL, NULL);
  }
  free(j->px);
  free(j->png);
  free(j);
}

/* the selection's box (else everything) onto the clipboard as a PNG, the
 * pixels outside a selection's shape clear */
static void copy(PHOTO_UI *ui) {
  CTUI_WM_PHOTO_RECT r = ctui_wm_photo_work_rect(ui);
  COPY_JOB *j = calloc(1, sizeof *j);
  if (!j || !(j->px = malloc((size_t)r.w * (size_t)r.h * 4))) {
    free(j);
    return;
  }
  j->w = r.w;
  j->h = r.h;
  for (int y = 0; y < r.h; y++) {
    size_t at = (size_t)(r.y + y) * (size_t)ui->doc.w + (size_t)r.x;
    unsigned char *o = j->px + (size_t)y * (size_t)r.w * 4;
    memcpy(o, ui->doc.px + at * 4, (size_t)r.w * 4);
    for (int x = 0; ui->doc.mask && x < r.w; x++) {
      o[x * 4 + 3] = (unsigned char)(o[x * 4 + 3] * ui->doc.mask[at + x] / 255);
    }
  }
  ctui_wm_photo_job(ui, copy_work, copy_done, j, 1);
}

typedef struct {
  char *data;
  size_t len;
  unsigned char *px;
  int w, h;
  char err[256];
} PASTE_JOB;

static void paste_work(PHOTO_UI *ui, void *arg, const int *cancel) {
  (void)cancel;
  PASTE_JOB *j = arg;
  if (ui->ops->decode(j->data, j->len, 0, &j->px, &j->w, &j->h, j->err,
                      sizeof j->err) != 0) {
    j->px = NULL;
  }
}

static void paste_done(PHOTO_UI *ui, void *arg) {
  PASTE_JOB *j = arg;
  if (j->px) {
    ctui_wm_photo_set_doc(ui, j->px, j->w, j->h, NULL, "Paste");
    ctui_wm_photo_say(ui, "Pasted %d x %d", j->w, j->h);
  } else {
    ctui_wm_photo_dlg_message(ui, "Paste", j->err, NULL, NULL, NULL, NULL);
  }
  free(j->data);
  free(j);
}

/* the clipboard's picture as the new picture (no layers to paste into) */
static void paste_now(PHOTO_UI *ui) {
  static const char *const WANT[] = {"image/png",  "image/jpeg", "image/tiff",
                                     "image/webp", "image/bmp",  "image/gif"};
  PASTE_JOB *j = calloc(1, sizeof *j);
  int which;
  if (!j || ctui_wm_wlsel_get(WANT, (int)(sizeof WANT / sizeof *WANT), 1500,
                              &j->data, &j->len, &which) != 0) {
    free(j);
    ctui_wm_photo_say(ui, "No picture on the clipboard");
    return;
  }
  ctui_wm_photo_job(ui, paste_work, paste_done, j, 1);
}

/* --- the menus' state --- */

static void flag(CTUI_WM_PHOTO_MITEM *it, int bit, int on) {
  if (it) {
    it->flags = on ? it->flags | bit : it->flags & ~bit;
  }
}

static void off_all(CTUI_WM_PHOTO_MLIST *l, int off) {
  for (int i = 0; i < l->n; i++) {
    if (!(l->items[i].flags & CTUI_WM_PHOTO_ITEM_SEP)) {
      flag(&l->items[i], CTUI_WM_PHOTO_ITEM_OFF, off);
    }
    if (l->items[i].sub) {
      off_all(l->items[i].sub, off);
    }
  }
}

void ctui_wm_photo_menus_sync(PHOTO_UI *ui) {
  int doc = ui->have_doc && !ctui_wm_photo_busy(ui);
  int sel = doc && ui->doc.mask != NULL;
  /* everything but File's open / new / exit, Window and Help wants a
   * picture */
  for (int m = 0; m < CTUI_WM_PHOTO_MENUS; m++) {
    off_all(&ui->menus.bar[m], m >= 6 ? 0 : !doc);
  }
  static const int ALWAYS[] = {CTUI_WM_PHOTO_ACT_NEW, CTUI_WM_PHOTO_ACT_OPEN,
                               CTUI_WM_PHOTO_ACT_QUIT, CTUI_WM_PHOTO_ACT_PASTE};
  for (size_t i = 0; i < sizeof ALWAYS / sizeof *ALWAYS; i++) {
    flag(ctui_wm_photo_menus_find(&ui->menus, ALWAYS[i], 0),
         CTUI_WM_PHOTO_ITEM_OFF, 0);
  }
  flag(ctui_wm_photo_menus_find(&ui->menus, CTUI_WM_PHOTO_ACT_EDGES, 0),
       CTUI_WM_PHOTO_ITEM_CHECKED, ui->edges);
  for (int p = 0; p < CTUI_WM_PHOTO_PALS; p++) {
    flag(ctui_wm_photo_menus_find(&ui->menus, CTUI_WM_PHOTO_ACT_PALETTE, p),
         CTUI_WM_PHOTO_ITEM_CHECKED, ui->pal[p]);
  }
  if (!doc) {
    return;
  }
  CTUI_WM_PHOTO_MITEM *u =
      ctui_wm_photo_menus_find(&ui->menus, CTUI_WM_PHOTO_ACT_UNDO, 0);
  if (u) {
    /* Photoshop's: "Undo Gaussian Blur", or "Redo" right after an undo */
    int redo = ui->undo_toggled && ui->doc.at < ui->doc.n;
    const char *step = redo ? ctui_wm_photo_doc_state(&ui->doc, ui->doc.at + 1)
                       : ui->doc.at > 0
                           ? ctui_wm_photo_doc_state(&ui->doc, ui->doc.at)
                           : "";
    snprintf(u->label, sizeof u->label, "&%s %s", redo ? "Redo" : "Undo", step);
    flag(u, CTUI_WM_PHOTO_ITEM_OFF, !redo && ui->doc.at == 0);
  }
  flag(ctui_wm_photo_menus_find(&ui->menus, CTUI_WM_PHOTO_ACT_STEP_FWD, 0),
       CTUI_WM_PHOTO_ITEM_OFF, ui->doc.at >= ui->doc.n);
  flag(ctui_wm_photo_menus_find(&ui->menus, CTUI_WM_PHOTO_ACT_STEP_BACK, 0),
       CTUI_WM_PHOTO_ITEM_OFF, ui->doc.at == 0);
  flag(ctui_wm_photo_menus_find(&ui->menus, CTUI_WM_PHOTO_ACT_REVERT, 0),
       CTUI_WM_PHOTO_ITEM_OFF, !ui->doc.path[0]);
  static const int SEL[] = {CTUI_WM_PHOTO_ACT_DESELECT, CTUI_WM_PHOTO_ACT_CLEAR,
                            CTUI_WM_PHOTO_ACT_CUT, CTUI_WM_PHOTO_ACT_FILL_AWARE,
                            CTUI_WM_PHOTO_ACT_CROP};
  for (size_t i = 0; i < sizeof SEL / sizeof *SEL; i++) {
    flag(ctui_wm_photo_menus_find(&ui->menus, SEL[i], 0),
         CTUI_WM_PHOTO_ITEM_OFF,
         !sel && !(SEL[i] == CTUI_WM_PHOTO_ACT_CROP && ui->crop));
  }
  for (int k = 0; k < 5; k++) {
    flag(ctui_wm_photo_menus_find(&ui->menus, CTUI_WM_PHOTO_ACT_MODIFY, k),
         CTUI_WM_PHOTO_ITEM_OFF, !sel);
  }
  flag(ctui_wm_photo_menus_find(&ui->menus, CTUI_WM_PHOTO_ACT_RESELECT, 0),
       CTUI_WM_PHOTO_ITEM_OFF,
       !(ui->doc.last_mask && ui->doc.last_w == ui->doc.w &&
         ui->doc.last_h == ui->doc.h));
  flag(ctui_wm_photo_menus_find(&ui->menus, CTUI_WM_PHOTO_ACT_LAST_FILTER, 0),
       CTUI_WM_PHOTO_ITEM_OFF, !ui->last_filter[0]);
}
