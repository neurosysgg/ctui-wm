/* ctui-photo's Camera Raw (photo_internal.h): lightcraft's develop over a
 * camera RAW being opened, or over the picture (Filter > Camera Raw
 * Filter). The whole window: the preview on the left (the picture's
 * image), the histogram, tabs of the develop controls (lightcraft's
 * sections in Adobe's groups) and their sliders on the right, the buttons
 * at the bottom. The session lives on the worker: each render carries the
 * sliders' values; a drag renders in draft, its release in full; OK
 * renders the whole picture. */
#define _GNU_SOURCE

#include "photo_internal.h"

#include "json/json.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define RAW_PANEL 44
#define MAX_CTL PHOTO_MAX_CTL
#define HIST_ROWS 5

/* the tabs: Adobe's names over lightcraft's sections */
static const struct {
  const char *name;
  const char *sections[4];
} TABS[] = {
    {"Basic", {"profile", "color", "light", NULL}},
    {"Curve", {"curve", NULL}},
    {"HSL", {"mixer", NULL}},
    {"B&W", {"bwMix", NULL}},
    {"Grading", {"grading", NULL}},
    {"Detail", {"detail", NULL}},
    {"Effects", {"effects", "vignette", "grain", NULL}},
    {"Optics", {"optics", NULL}},
    {"Geometry", {"geometry", NULL}},
    {"Calibr.", {"calibration", NULL}},
};
#define NTABS ((int)(sizeof TABS / sizeof *TABS))

typedef PHOTO_CTL CTL;

int ctui_wm_photo_raw_open(PHOTO_UI *ui) { return ui->raw.open; }

/* --- the controls --- */

static int load_controls(PHOTO_UI *ui) {
  char *js = ui->ops->dev_controls();
  CTUI_JSON *j = js ? ctui_json_parse(js, NULL, 0) : NULL;
  free(js);
  if (!j || j->type != CTUI_JSON_ARRAY) {
    ctui_json_free(j);
    return -1;
  }
  ui->raw.nctl = 0;
  for (int i = 0; i < j->count && ui->raw.nctl < MAX_CTL; i++) {
    const CTUI_JSON *c = &j->items[i];
    CTL *k = &ui->raw.ctl[ui->raw.nctl++];
    k->p =
        ctui_wm_photo_param_num(ctui_json_str(ctui_json_get(c, "id"), ""),
                                ctui_json_str(ctui_json_get(c, "label"), ""),
                                ctui_json_num(ctui_json_get(c, "min"), 0),
                                ctui_json_num(ctui_json_get(c, "max"), 1),
                                ctui_json_num(ctui_json_get(c, "default"), 0),
                                ctui_json_num(ctui_json_get(c, "step"), 1), "");
    snprintf(k->section, sizeof k->section, "%s",
             ctui_json_str(ctui_json_get(c, "section"), ""));
    snprintf(k->section_label, sizeof k->section_label, "%s",
             ctui_json_str(ctui_json_get(c, "sectionLabel"), ""));
  }
  ctui_json_free(j);
  return 0;
}

/* the tab's controls in order: their indexes into out */
static int tab_list(PHOTO_UI *ui, int tab, int *out) {
  int n = 0;
  for (int s = 0; s < 4 && TABS[tab].sections[s]; s++) {
    for (int i = 0; i < ui->raw.nctl; i++) {
      if (!strcmp(ui->raw.ctl[i].section, TABS[tab].sections[s])) {
        out[n++] = i;
      }
    }
  }
  return n;
}

/* --- a RAW's settings, remembered ---
 * In ctui-photo's own state, never beside the file (an XMP sidecar is the
 * user's call): $XDG_STATE_HOME/ctui-wm/photo/raw/HASH.json, HASH the
 * file's real path's FNV-1a; {"file": PATH, "controls": {ID: VALUE}}. */

static int settings_path(const char *file, char *out, size_t cap, char *real,
                         size_t real_cap) {
  char rp[PATH_MAX];
  if (!realpath(file, rp)) {
    return -1;
  }
  snprintf(real, real_cap, "%s", rp);
  uint64_t h = 1469598103934665603ULL;
  for (const char *s = rp; *s; s++) {
    h = (h ^ (unsigned char)*s) * 1099511628211ULL;
  }
  const char *st = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
  char dir[PATH_MAX];
  if (st && *st) {
    snprintf(dir, sizeof dir, "%s/ctui-wm/photo/raw", st);
  } else if (home) {
    snprintf(dir, sizeof dir, "%s/.local/state/ctui-wm/photo/raw", home);
  } else {
    return -1;
  }
  snprintf(out, cap, "%s/%016llx.json", dir, (unsigned long long)h);
  return 0;
}

/* mkdir -p of path's directory */
static void make_dirs(const char *path) {
  char d[PATH_MAX];
  snprintf(d, sizeof d, "%s", path);
  for (char *s = d + 1; *s; s++) {
    if (*s == '/') {
      *s = '\0';
      if (mkdir(d, 0700) != 0 && errno != EEXIST) {
        return;
      }
      *s = '/';
    }
  }
}

static void save_settings(PHOTO_UI *ui) {
  char path[PATH_MAX + 64], real[PATH_MAX];
  if (ui->raw.filter ||
      settings_path(ui->raw.path, path, sizeof path, real, sizeof real) != 0) {
    return;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"file\":");
  ctui_json_quote(&b, real);
  ctui_buf_printf(&b, ",\"controls\":{");
  int first = 1;
  for (int i = 0; i < ui->raw.nctl; i++) {
    if (ui->raw.ctl[i].p.value == ui->raw.ctl[i].p.def) {
      continue; /* the defaults: nothing to keep */
    }
    ctui_buf_printf(&b, "%s", first ? "" : ",");
    ctui_json_quote(&b, ui->raw.ctl[i].p.key);
    ctui_buf_printf(&b, ":%.10g", ui->raw.ctl[i].p.value);
    first = 0;
  }
  ctui_buf_printf(&b, "}}\n");
  make_dirs(path);
  char tmp[PATH_MAX + 80];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  FILE *f = fopen(tmp, "w");
  int ok = f && b.s && fputs(b.s, f) >= 0;
  ok = (f ? fclose(f) == 0 : 0) && ok;
  if (!ok || rename(tmp, path) != 0) {
    remove(tmp);
  }
  free(b.s);
}

/* the file's remembered settings over the sliders: 1 when there were */
static int load_settings(PHOTO_UI *ui) {
  char path[PATH_MAX + 64], real[PATH_MAX];
  if (ui->raw.filter ||
      settings_path(ui->raw.path, path, sizeof path, real, sizeof real) != 0) {
    return 0;
  }
  FILE *f = fopen(path, "r");
  if (!f) {
    return 0;
  }
  char buf[65536];
  size_t n = fread(buf, 1, sizeof buf - 1, f);
  fclose(f);
  buf[n] = '\0';
  CTUI_JSON *j = ctui_json_parse(buf, NULL, 0);
  const CTUI_JSON *c = j ? ctui_json_get(j, "controls") : NULL;
  int any = 0;
  for (int i = 0; c && c->type == CTUI_JSON_OBJECT && i < c->count; i++) {
    for (int k = 0; k < ui->raw.nctl; k++) {
      if (!strcmp(ui->raw.ctl[k].p.key, c->keys[i])) {
        /* as it was: clamped, not snapped (an as-shot 6025 K stays) */
        double v = ctui_json_num(&c->items[i], ui->raw.ctl[k].p.def);
        const CTUI_WM_PHOTO_PARAM *p = &ui->raw.ctl[k].p;
        ui->raw.ctl[k].p.value = v < p->min ? p->min : v > p->max ? p->max : v;
        any = 1;
      }
    }
  }
  ctui_json_free(j);
  return any;
}

/* --- the layout --- */

static PHOTO_BOX panel(PHOTO_UI *ui) {
  int w = RAW_PANEL < ui->cols - 20 ? RAW_PANEL : ui->cols - 20;
  return (PHOTO_BOX){ui->cols - w, 1, w, ui->rows - 3};
}

int ctui_wm_photo_raw_preview(PHOTO_UI *ui, PHOTO_BOX *b) {
  if (!ui->raw.open) {
    return 0;
  }
  PHOTO_BOX p = panel(ui);
  *b = (PHOTO_BOX){1, 1, p.col - 2, ui->rows - 3};
  return b->cols > 0 && b->rows > 0;
}

static PHOTO_BOX hist_box(PHOTO_UI *ui) {
  PHOTO_BOX p = panel(ui);
  return (PHOTO_BOX){p.col + 1, p.row + 1, p.cols - 2, HIST_ROWS};
}

static int tabs_row(PHOTO_UI *ui) { return hist_box(ui).row + HIST_ROWS + 1; }

/* tab i's cells on the tab rows (two rows of five) */
static PHOTO_BOX tab_box(PHOTO_UI *ui, int i) {
  PHOTO_BOX p = panel(ui);
  int per = (NTABS + 1) / 2, w = (p.cols - 2) / per;
  return (PHOTO_BOX){p.col + 1 + (i % per) * w, tabs_row(ui) + i / per, w, 1};
}

static int list_row(PHOTO_UI *ui) { return tabs_row(ui) + 3; }

static int list_rows(PHOTO_UI *ui) {
  PHOTO_BOX p = panel(ui);
  return p.row + p.rows - list_row(ui) - 1;
}

static PHOTO_ROWFMT list_fmt(PHOTO_UI *ui) {
  PHOTO_BOX p = panel(ui);
  PHOTO_ROWFMT f = {15, p.cols - 2 - 15 - 8, 8};
  return f;
}

static const char *const BUTTONS[] = {"Auto", "Default", "Cancel", "OK"};

static PHOTO_BOX button_box(PHOTO_UI *ui, int i) {
  int w = 10;
  return (PHOTO_BOX){ui->cols - 2 - (4 - i) * (w + 1), ui->rows - 2, w, 1};
}

/* --- the worker --- */

typedef struct {
  int gen, draft, kind; /* 0 render, 1 auto, 2 default, 3 final */
  int w, h;
  double values[MAX_CTL];
  char ids[MAX_CTL][40];
  int n;
  unsigned char *out;
  int ow, oh;
  unsigned hist[1024];
  int rc;
  char err[256];
  /* opening: the file's bytes (the job's own copy) or the picture */
  unsigned char *data;
  size_t len;
  const unsigned char *pic;
  int pic_w, pic_h;
  CTUI_WM_PHOTO_DEV *dev;
} RJOB;

static void set_all(PHOTO_UI *ui, CTUI_WM_PHOTO_DEV *d, RJOB *j) {
  for (int i = 0; i < j->n; i++) {
    ui->ops->dev_set(d, j->ids[i], j->values[i]);
  }
}

static void read_all(PHOTO_UI *ui, CTUI_WM_PHOTO_DEV *d, RJOB *j) {
  for (int i = 0; i < j->n; i++) {
    ui->ops->dev_get(d, j->ids[i], &j->values[i]);
  }
}

static void raw_work(PHOTO_UI *ui, void *arg, const int *cancel) {
  (void)cancel;
  RJOB *j = arg;
  if (j->kind == 5) { /* the session let go of, behind its last render */
    ui->ops->dev_free(j->dev);
    j->dev = NULL;
    return;
  }
  if (j->kind == 4) { /* the preview's session */
    j->dev = j->data ? ui->ops->dev_open(j->data, j->len, 2048, j->err,
                                         sizeof j->err)
                     : ui->ops->dev_open_rgba(j->pic, j->pic_w, j->pic_h, 2048,
                                              j->err, sizeof j->err);
    if (j->dev) {
      read_all(ui, j->dev, j);
      j->rc = ui->ops->dev_render(j->dev, j->w, j->h, 0, &j->out, &j->ow,
                                  &j->oh, j->hist, j->err, sizeof j->err);
    } else {
      j->rc = -1;
    }
    return;
  }
  if (j->kind == 3) { /* the whole picture */
    CTUI_WM_PHOTO_DEV *d =
        j->data ? ui->ops->dev_open(j->data, j->len, 0, j->err, sizeof j->err)
                : ui->ops->dev_open_rgba(j->pic, j->pic_w, j->pic_h, 0, j->err,
                                         sizeof j->err);
    if (!d) {
      j->rc = -1;
      return;
    }
    set_all(ui, d, j);
    j->rc = ui->ops->dev_render(d, 0, 0, 0, &j->out, &j->ow, &j->oh, NULL,
                                j->err, sizeof j->err);
    ui->ops->dev_free(d);
    return;
  }
  if (j->kind == 1 || j->kind == 2) {
    set_all(ui, j->dev, j);
    ui->ops->dev_reset(j->dev, j->kind == 1);
    read_all(ui, j->dev, j);
  } else {
    set_all(ui, j->dev, j);
  }
  j->rc = ui->ops->dev_render(j->dev, j->w, j->h, j->draft, &j->out, &j->ow,
                              &j->oh, j->hist, j->err, sizeof j->err);
}

static RJOB *job_new(PHOTO_UI *ui, int kind) {
  RJOB *j = calloc(1, sizeof *j);
  if (!j) {
    return NULL;
  }
  j->kind = kind;
  j->gen = ++ui->raw.gen;
  PHOTO_BOX b;
  if (ctui_wm_photo_raw_preview(ui, &b)) {
    j->w = b.cols * ui->cw;
    j->h = b.rows * ui->ch;
  }
  j->dev = kind <= 2 ? ui->raw.dev : NULL;
  j->n = ui->raw.nctl;
  for (int i = 0; i < ui->raw.nctl; i++) {
    j->values[i] = ui->raw.ctl[i].p.value;
    snprintf(j->ids[i], sizeof j->ids[i], "%s", ui->raw.ctl[i].p.key);
  }
  return j;
}

static void raw_done(PHOTO_UI *ui, void *arg);

static void close_raw(PHOTO_UI *ui) {
  if (ui->raw.dev) {
    /* freed on the worker, behind whatever it's doing with it */
    RJOB *j = calloc(1, sizeof *j);
    if (j) {
      j->kind = 5;
      j->dev = ui->raw.dev;
      ctui_wm_photo_job(ui, raw_work, raw_done, j, 0);
    }
    ui->raw.dev = NULL;
  }
  free(ui->raw.prev);
  free(ui->raw.data);
  memset(&ui->raw, 0, sizeof ui->raw);
  ui->chrome_dirty = ui->pic_dirty = 1;
}

static void request(PHOTO_UI *ui, int draft);

static void raw_done(PHOTO_UI *ui, void *arg) {
  RJOB *j = arg;
  if (j->kind == 5) {
    free(j);
    return;
  }
  ui->raw.running = 0;
  if (!ui->raw.open) {
    if (j->kind == 4 && j->dev) {
      ui->ops->dev_free(j->dev); /* opened after it was closed */
    }
    free(j->out);
    free(j->data);
    free(j);
    return;
  }
  switch (j->kind) {
  case 4:
    ui->raw.loading = 0;
    if (!j->dev) {
      char t[400];
      snprintf(t, sizeof t, "Camera Raw can't open it: %s", j->err);
      close_raw(ui);
      ctui_wm_photo_dlg_message(ui, "Camera Raw", t, NULL, NULL, NULL, NULL);
      free(j);
      return;
    }
    ui->raw.dev = j->dev;
    j->dev = NULL;
    ui->ops->dev_size(ui->raw.dev, &ui->raw.src_w, &ui->raw.src_h, NULL, NULL,
                      &ui->raw.raw);
    for (int i = 0; i < j->n && i < ui->raw.nctl; i++) {
      ui->raw.ctl[i].p.value = j->values[i];
    }
    if (load_settings(ui)) { /* how it was last developed */
      ui->raw.restored = 1;
      ui->raw.wanted = 1;
      ui->raw.wanted_draft = 0;
    }
    break;
  case 1:
  case 2:
    for (int i = 0; i < j->n && i < ui->raw.nctl; i++) {
      ui->raw.ctl[i].p.value = j->values[i];
    }
    break;
  case 3: {
    ui->raw.finishing = 0;
    if (j->rc != 0) {
      ctui_wm_photo_dlg_message(ui, "Camera Raw", j->err, NULL, NULL, NULL,
                                NULL);
      break;
    }
    int filter = ui->raw.filter;
    char path[CTUI_WM_PHOTO_PATH];
    snprintf(path, sizeof path, "%s", ui->raw.path);
    close_raw(ui);
    if (filter) {
      if (ctui_wm_photo_doc_begin_full(&ui->doc, "Camera Raw Filter") == 0) {
        free(ui->doc.px);
        free(ui->doc.mask);
        ui->doc.mask = NULL;
        ui->doc.px = j->out;
        ui->doc.w = j->ow;
        ui->doc.h = j->oh;
        j->out = NULL;
        ctui_wm_photo_doc_commit(&ui->doc);
        ctui_wm_photo_reset_view(ui);
      }
    } else {
      ctui_wm_photo_set_doc(ui, j->out, j->ow, j->oh, path, "Camera Raw");
      j->out = NULL;
    }
    ctui_wm_photo_title_set(ui);
    free(j->out);
    free(j->data);
    free(j);
    return;
  }
  default:
    break;
  }
  if (j->rc == 0 && j->gen == ui->raw.gen && j->out) {
    free(ui->raw.prev);
    ui->raw.prev = j->out;
    ui->raw.pw = j->ow;
    ui->raw.ph = j->oh;
    j->out = NULL;
    memcpy(ui->raw.hist, j->hist, sizeof ui->raw.hist);
    ui->pic_dirty = 1;
  }
  free(j->out);
  free(j->data);
  free(j);
  ui->chrome_dirty = 1;
  if (ui->raw.wanted) {
    ui->raw.wanted = 0;
    request(ui, ui->raw.wanted_draft);
  }
}

static void request(PHOTO_UI *ui, int draft) {
  if (!ui->raw.open || !ui->raw.dev) {
    return;
  }
  if (ui->raw.running) {
    ui->raw.wanted = 1;
    ui->raw.wanted_draft = draft;
    ui->raw.gen++;
    return;
  }
  RJOB *j = job_new(ui, 0);
  if (!j) {
    return;
  }
  j->draft = draft;
  ui->raw.running = 1;
  ctui_wm_photo_job(ui, raw_work, raw_done, j, 0);
}

static void reset_to(PHOTO_UI *ui, int kind) {
  if (!ui->raw.dev || ui->raw.running) {
    return;
  }
  RJOB *j = job_new(ui, kind);
  if (j) {
    ui->raw.running = 1;
    ctui_wm_photo_job(ui, raw_work, raw_done, j, 0);
  }
}

static int start(PHOTO_UI *ui, int filter, const char *path,
                 unsigned char *data, size_t len) {
  if (ui->raw.open) {
    free(data);
    return -1;
  }
  memset(&ui->raw, 0, sizeof ui->raw);
  if (load_controls(ui) != 0) {
    free(data);
    return -1;
  }
  ui->raw.open = 1;
  ui->raw.filter = filter;
  ui->raw.data = data;
  ui->raw.len = len;
  snprintf(ui->raw.path, sizeof ui->raw.path, "%s", path ? path : "");
  ui->raw.loading = 1;
  ui->raw.cur = 0;
  RJOB *j = job_new(ui, 4);
  if (!j || (data && !(j->data = malloc(len)))) {
    free(j);
    close_raw(ui);
    return -1;
  }
  if (data) {
    memcpy(j->data, data, len);
    j->len = len;
  }
  if (filter) {
    j->pic = ui->doc.px;
    j->pic_w = ui->doc.w;
    j->pic_h = ui->doc.h;
  }
  ui->raw.running = 1;
  ctui_wm_photo_job(ui, raw_work, raw_done, j, 0);
  ui->chrome_dirty = ui->pic_dirty = 1;
  return 0;
}

int ctui_wm_photo_raw_file(PHOTO_UI *ui, const char *path, unsigned char *data,
                           size_t len) {
  return start(ui, 0, path, data, len);
}

int ctui_wm_photo_raw_filter(PHOTO_UI *ui) {
  if (!ui->have_doc) {
    return -1;
  }
  return start(ui, 1, NULL, NULL, 0);
}

static void finish(PHOTO_UI *ui, int ok) {
  if (!ok) {
    close_raw(ui);
    return;
  }
  if (!ui->raw.dev || ui->raw.finishing) {
    return;
  }
  save_settings(ui);
  RJOB *j = job_new(ui, 3);
  if (!j) {
    return;
  }
  j->data = NULL;
  if (!ui->raw.filter) {
    /* the file's bytes again: the job owns a copy */
    j->data = malloc(ui->raw.len);
    if (!j->data) {
      free(j);
      return;
    }
    memcpy(j->data, ui->raw.data, ui->raw.len);
    j->len = ui->raw.len;
  } else {
    j->pic = ui->doc.px;
    j->pic_w = ui->doc.w;
    j->pic_h = ui->doc.h;
  }
  ui->raw.finishing = 1;
  ctui_wm_photo_job(ui, raw_work, raw_done, j, 1);
}

/* --- painting --- */

void ctui_wm_photo_raw_pic(PHOTO_UI *ui, unsigned char *px, int w, int h) {
  const unsigned char *bg = ctui_wm_photo_role(ui, CTUI_LOOK_SHADOW);
  for (size_t i = 0; i < (size_t)w * (size_t)h; i++) {
    px[i * 4] = bg[0];
    px[i * 4 + 1] = bg[1];
    px[i * 4 + 2] = bg[2];
    px[i * 4 + 3] = 255;
  }
  if (!ui->raw.prev) {
    return;
  }
  int ox = (w - ui->raw.pw) / 2, oy = (h - ui->raw.ph) / 2;
  for (int y = 0; y < ui->raw.ph; y++) {
    if (oy + y < 0 || oy + y >= h) {
      continue;
    }
    int x0 = ox < 0 ? -ox : 0, x1 = ox + ui->raw.pw > w ? w - ox : ui->raw.pw;
    if (x1 > x0) {
      memcpy(px + ((size_t)(oy + y) * (size_t)w + (size_t)(ox + x0)) * 4,
             ui->raw.prev + ((size_t)y * (size_t)ui->raw.pw + (size_t)x0) * 4,
             (size_t)(x1 - x0) * 4);
    }
  }
}

void ctui_wm_photo_raw_paint(PHOTO_UI *ui) {
  PHOTO_BOX title = {0, 0, ui->cols, 1};
  ctui_wm_photo_titlebar(ui, &title, 1);
  PHOTO_BOX pv;
  if (ctui_wm_photo_raw_preview(ui, &pv)) {
    PHOTO_BOX frame = {pv.col - 1, pv.row, pv.cols + 2, pv.rows};
    (void)frame;
    /* the preview's hole */
    for (int y = pv.row * ui->ch;
         y < (pv.row + pv.rows) * ui->ch && y < ui->cv->h; y++) {
      memset(ui->cv->px +
                 ((size_t)y * (size_t)ui->cv->w + (size_t)(pv.col * ui->cw)) *
                     4,
             0, (size_t)(pv.cols * ui->cw) * 4);
    }
  }
  PHOTO_BOX p = panel(ui);
  ctui_wm_photo_panel(ui, &p, 0);
  /* the histogram: red, green, blue over each other, sunken */
  PHOTO_BOX hb = hist_box(ui);
  int hx = hb.col * ui->cw, hy = hb.row * ui->ch, hw = hb.cols * ui->cw,
      hh = hb.rows * ui->ch;
  static const unsigned char BLACK[3] = {16, 16, 16};
  ctui_look_paint_box(ui->cv, hx, hy, hw, hh, &ui->look, CTUI_LOOK_PAINT_SUNKEN,
                      1, 0, BLACK);
  unsigned max = 1;
  for (int c = 0; c < 3; c++) {
    for (int i = 1; i < 255; i++) { /* the clipped ends would dwarf it */
      max = ui->raw.hist[c * 256 + i] > max ? ui->raw.hist[c * 256 + i] : max;
    }
  }
  for (int x = 2; x < hw - 2; x++) {
    int bin = (x - 2) * 256 / (hw - 4);
    int top[3];
    for (int c = 0; c < 3; c++) {
      double v = sqrt((double)ui->raw.hist[c * 256 + bin] / max);
      top[c] = hh - 2 - (int)lround(fmin(1, v) * (hh - 4));
    }
    for (int y = 2; y < hh - 2; y++) {
      unsigned char rgb[3];
      for (int c = 0; c < 3; c++) {
        rgb[c] = y >= top[c] ? 200 : BLACK[c];
      }
      if (rgb[0] != BLACK[0] || rgb[1] != BLACK[1] || rgb[2] != BLACK[2]) {
        ctui_look_paint_px(ui->cv, hx + x, hy + y, rgb);
      }
    }
  }
  /* the tabs: the current one sunken */
  for (int i = 0; i < NTABS; i++) {
    PHOTO_BOX tb = tab_box(ui, i);
    ctui_look_paint_box(
        ui->cv, tb.col * ui->cw, tb.row * ui->ch, tb.cols * ui->cw - 2, ui->ch,
        &ui->look,
        i == ui->raw.tab ? CTUI_LOOK_PAINT_SUNKEN : CTUI_LOOK_PAINT_RAISED, 1,
        0,
        ctui_wm_photo_role(ui, i == ui->raw.tab ? CTUI_LOOK_LIGHT
                                                : CTUI_LOOK_FACE));
  }
  int list[MAX_CTL];
  int n = tab_list(ui, ui->raw.tab, list);
  PHOTO_ROWFMT f = list_fmt(ui);
  int rows = list_rows(ui);
  for (int r = 0; r < rows && ui->raw.scroll + r < n; r++) {
    int k = list[ui->raw.scroll + r];
    if (ui->raw.cur ==
        ui->raw.scroll + r) { /* the keys' row: its label on the accent */
      ctui_look_paint_rect(ui->cv, (p.col + 1) * ui->cw,
                           (list_row(ui) + r) * ui->ch, (f.label - 1) * ui->cw,
                           ui->ch, ctui_wm_photo_role(ui, CTUI_LOOK_ACCENT));
    }
    ctui_wm_photo_row_paint(ui, &ui->raw.ctl[k].p, list_row(ui) + r, p.col + 1,
                            &f, ui->raw.cur == ui->raw.scroll + r);
  }
  for (int i = 0; i < 4; i++) {
    PHOTO_BOX bb = button_box(ui, i);
    CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_BUTTON,
                           .flags = i == 3 ? CTUI_LOOK_CTL_FOCUSED : 0};
    ctui_wm_photo_ctl(ui, &c, bb.col * ui->cw, bb.row * ui->ch - ui->ch / 4,
                      bb.cols * ui->cw, ui->ch + ui->ch / 2);
  }
}

void ctui_wm_photo_raw_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp) {
  char t[400];
  const char *name = ui->raw.filter ? ctui_wm_photo_name(ui)
                                    : (strrchr(ui->raw.path, '/')
                                           ? strrchr(ui->raw.path, '/') + 1
                                           : ui->raw.path);
  /* a file's own size isn't known before its whole decode: the filter's */
  char size[48] = "";
  if (ui->raw.filter) {
    snprintf(size, sizeof size, "%d x %d", ui->doc.w, ui->doc.h);
  }
  snprintf(t, sizeof t, "Camera Raw - %s  %s%s%s", name,
           ui->raw.raw ? "(raw) " : "", size,
           ui->raw.loading     ? "  Opening..."
           : ui->raw.finishing ? "  Rendering the whole picture..."
           : ui->raw.running   ? "  ..."
           : ui->raw.restored  ? "  (as you last developed it)"
                               : "");
  ctui_wm_photo_text(ui, comp, 0, 1, t, ui->cols - 2, CTUI_LOOK_ACCENT_TEXT,
                     CTUI_ATTR_BOLD);
  PHOTO_BOX p = panel(ui);
  for (int i = 0; i < NTABS; i++) {
    PHOTO_BOX tb = tab_box(ui, i);
    int l = (int)strlen(TABS[i].name);
    ctui_wm_photo_text(ui, comp, tb.row, tb.col + (tb.cols - l) / 2,
                       TABS[i].name, tb.cols - 1, CTUI_LOOK_TEXT,
                       i == ui->raw.tab ? CTUI_ATTR_BOLD : 0);
  }
  int list[MAX_CTL];
  int n = tab_list(ui, ui->raw.tab, list);
  if (n > 0) {
    ctui_wm_photo_text(
        ui, comp, list_row(ui) - 1, p.col + 1,
        ui->raw.ctl[list[ui->raw.cur < n ? ui->raw.cur : 0]].section_label,
        p.cols - 2, CTUI_LOOK_TEXT, CTUI_ATTR_BOLD);
  }
  PHOTO_ROWFMT f = list_fmt(ui);
  int rows = list_rows(ui);
  for (int r = 0; r < rows && ui->raw.scroll + r < n; r++) {
    int k = list[ui->raw.scroll + r];
    ctui_wm_photo_row_text(ui, comp, &ui->raw.ctl[k].p, list_row(ui) + r,
                           p.col + 1, &f, ui->raw.cur == ui->raw.scroll + r,
                           NULL);
    if (ui->raw.cur == ui->raw.scroll + r) {
      char lab[64];
      snprintf(lab, sizeof lab, "%s:", ui->raw.ctl[k].p.label);
      ctui_wm_photo_text(ui, comp, list_row(ui) + r, p.col + 1, lab,
                         f.label - 1, CTUI_LOOK_ACCENT_TEXT, 0);
    }
  }
  for (int i = 0; i < 4; i++) {
    PHOTO_BOX bb = button_box(ui, i);
    const char *l = i == 3 && !ui->raw.filter ? "Open" : BUTTONS[i];
    ctui_wm_photo_text(ui, comp, bb.row,
                       bb.col + (bb.cols - (int)strlen(l)) / 2, l, bb.cols,
                       CTUI_LOOK_TEXT, 0);
  }
  ctui_wm_photo_text(ui, comp, ui->rows - 2, 1,
                     "Up/Down pick, Left/Right adjust (Shift: x10), Tab: the "
                     "next tab, a label resets",
                     button_box(ui, 0).col - 2, CTUI_LOOK_TEXT, 0);
}

/* --- input --- */

static void keep_cur_shown(PHOTO_UI *ui, int n) {
  int rows = list_rows(ui);
  ui->raw.cur = ui->raw.cur < 0 ? 0 : ui->raw.cur >= n ? n - 1 : ui->raw.cur;
  if (ui->raw.cur < ui->raw.scroll) {
    ui->raw.scroll = ui->raw.cur;
  } else if (ui->raw.cur >= ui->raw.scroll + rows) {
    ui->raw.scroll = ui->raw.cur - rows + 1;
  }
}

int ctui_wm_photo_raw_key(PHOTO_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int list[MAX_CTL];
  int n = tab_list(ui, ui->raw.tab, list);
  ui->chrome_dirty = 1;
  switch (kp->type) {
  case CTUI_KEY_ESC:
    if (!ui->raw.finishing) {
      finish(ui, 0);
    }
    return 1;
  case CTUI_KEY_ENTER:
    finish(ui, 1);
    return 1;
  case CTUI_KEY_TAB:
  case CTUI_KEY_BACKTAB:
    ui->raw.tab = (ui->raw.tab +
                   (kp->type == CTUI_KEY_BACKTAB || (kp->mods & CTUI_MOD_SHIFT)
                        ? NTABS - 1
                        : 1)) %
                  NTABS;
    ui->raw.cur = ui->raw.scroll = 0;
    return 1;
  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN:
    ui->raw.cur += kp->type == CTUI_KEY_UP ? -1 : 1;
    keep_cur_shown(ui, n);
    return 1;
  case CTUI_KEY_PGUP:
  case CTUI_KEY_PGDN:
    ui->raw.cur += (kp->type == CTUI_KEY_PGUP ? -1 : 1) * list_rows(ui);
    keep_cur_shown(ui, n);
    return 1;
  default:
    break;
  }
  if (n > 0 && ui->raw.cur < n) {
    CTUI_WM_PHOTO_PARAM *p = &ui->raw.ctl[list[ui->raw.cur]].p;
    if (ctui_wm_photo_row_key(p, kp)) {
      request(ui, 0);
    }
  }
  return 1;
}

int ctui_wm_photo_raw_mouse(PHOTO_UI *ui, const CTUI_MOUSE_EVENT_DATA *m,
                            int px, int py) {
  int list[MAX_CTL];
  int n = tab_list(ui, ui->raw.tab, list);
  PHOTO_BOX p = panel(ui);
  PHOTO_ROWFMT f = list_fmt(ui);
  int row = py / ui->ch;
  if (m->action == CTUI_MOUSE_MOTION && ui->raw.dragging) {
    int part;
    if (ctui_wm_photo_row_mouse(ui, &ui->raw.ctl[ui->raw.dragging - 1].p, 0,
                                p.col + 1, &f, px, 0, &part)) {
      request(ui, 1);
      ui->chrome_dirty = 1;
    }
    return 1;
  }
  if (m->action == CTUI_MOUSE_RELEASE) {
    if (ui->raw.dragging) {
      ui->raw.dragging = 0;
      request(ui, 0);
    }
    return 1;
  }
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    int rows = list_rows(ui);
    ui->raw.scroll += m->action == CTUI_MOUSE_SCROLL_UP ? -3 : 3;
    ui->raw.scroll = ui->raw.scroll > n - rows ? n - rows : ui->raw.scroll;
    ui->raw.scroll = ui->raw.scroll < 0 ? 0 : ui->raw.scroll;
    ui->chrome_dirty = 1;
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 0;
  }
  ui->chrome_dirty = 1;
  for (int i = 0; i < 4; i++) {
    PHOTO_BOX bb = button_box(ui, i);
    if (ctui_wm_photo_in(ui, &bb, px, py)) {
      if (i == 0 || i == 1) {
        reset_to(ui, i == 0 ? 1 : 2);
      } else {
        finish(ui, i == 3);
      }
      return 1;
    }
  }
  for (int i = 0; i < NTABS; i++) {
    PHOTO_BOX tb = tab_box(ui, i);
    if (ctui_wm_photo_in(ui, &tb, px, py)) {
      ui->raw.tab = i;
      ui->raw.cur = ui->raw.scroll = 0;
      return 1;
    }
  }
  int r = row - list_row(ui);
  if (r >= 0 && r < list_rows(ui) && ui->raw.scroll + r < n &&
      px >= (p.col + 1) * ui->cw) {
    ui->raw.cur = ui->raw.scroll + r;
    CTUI_WM_PHOTO_PARAM *prm = &ui->raw.ctl[list[ui->raw.cur]].p;
    int part;
    int c = px / ui->cw - (p.col + 1);
    if (c < f.label) {
      /* a label: back to its default (Adobe's double-click, here one) */
      prm->value = prm->def;
      request(ui, 0);
      return 1;
    }
    if (ctui_wm_photo_row_mouse(ui, prm, row, p.col + 1, &f, px, 1, &part)) {
      request(ui, 1);
    }
    if (part == 1) {
      ui->raw.dragging = list[ui->raw.cur] + 1;
    }
    return 1;
  }
  return 1;
}

void ctui_wm_photo_raw_done(void *result) { (void)result; }
