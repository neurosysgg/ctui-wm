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
#define MAX_CTL 160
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

typedef struct {
  CTUI_WM_PHOTO_PARAM p;
  char section[24];
  char section_label[32];
} CTL;

static struct {
  int open;
  int filter; /* over the picture (else a file being opened) */
  char path[CTUI_WM_PHOTO_PATH];
  unsigned char *data; /* the file's bytes */
  size_t len;
  CTUI_WM_PHOTO_DEV *dev; /* the preview's session (the worker's) */
  int loading;
  CTL ctl[MAX_CTL];
  int nctl;
  int tab, cur, scroll;
  int dragging; /* a slider's index + 1 */
  /* the preview */
  unsigned char *prev;
  int pw, ph;
  unsigned hist[1024];
  int gen, running, wanted, wanted_draft;
  int src_w, src_h, raw;
  char note[160];
  int finishing;
  int restored; /* the file's remembered settings were put back */
} R;

int ctui_wm_photo_raw_open(void) { return R.open; }

/* --- the controls --- */

static int load_controls(void) {
  char *js = g_ops->dev_controls();
  CTUI_JSON *j = js ? ctui_json_parse(js, NULL, 0) : NULL;
  free(js);
  if (!j || j->type != CTUI_JSON_ARRAY) {
    ctui_json_free(j);
    return -1;
  }
  R.nctl = 0;
  for (int i = 0; i < j->count && R.nctl < MAX_CTL; i++) {
    const CTUI_JSON *c = &j->items[i];
    CTL *k = &R.ctl[R.nctl++];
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
static int tab_list(int tab, int *out) {
  int n = 0;
  for (int s = 0; s < 4 && TABS[tab].sections[s]; s++) {
    for (int i = 0; i < R.nctl; i++) {
      if (!strcmp(R.ctl[i].section, TABS[tab].sections[s])) {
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

static void save_settings(void) {
  char path[PATH_MAX + 64], real[PATH_MAX];
  if (R.filter ||
      settings_path(R.path, path, sizeof path, real, sizeof real) != 0) {
    return;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"file\":");
  ctui_json_quote(&b, real);
  ctui_buf_printf(&b, ",\"controls\":{");
  int first = 1;
  for (int i = 0; i < R.nctl; i++) {
    if (R.ctl[i].p.value == R.ctl[i].p.def) {
      continue; /* the defaults: nothing to keep */
    }
    ctui_buf_printf(&b, "%s", first ? "" : ",");
    ctui_json_quote(&b, R.ctl[i].p.key);
    ctui_buf_printf(&b, ":%.10g", R.ctl[i].p.value);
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
static int load_settings(void) {
  char path[PATH_MAX + 64], real[PATH_MAX];
  if (R.filter ||
      settings_path(R.path, path, sizeof path, real, sizeof real) != 0) {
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
    for (int k = 0; k < R.nctl; k++) {
      if (!strcmp(R.ctl[k].p.key, c->keys[i])) {
        /* as it was: clamped, not snapped (an as-shot 6025 K stays) */
        double v = ctui_json_num(&c->items[i], R.ctl[k].p.def);
        const CTUI_WM_PHOTO_PARAM *p = &R.ctl[k].p;
        R.ctl[k].p.value = v < p->min ? p->min : v > p->max ? p->max : v;
        any = 1;
      }
    }
  }
  ctui_json_free(j);
  return any;
}

/* --- the layout --- */

static PHOTO_BOX panel(void) {
  int w = RAW_PANEL < g_cols - 20 ? RAW_PANEL : g_cols - 20;
  return (PHOTO_BOX){g_cols - w, 1, w, g_rows - 3};
}

int ctui_wm_photo_raw_preview(PHOTO_BOX *b) {
  if (!R.open) {
    return 0;
  }
  PHOTO_BOX p = panel();
  *b = (PHOTO_BOX){1, 1, p.col - 2, g_rows - 3};
  return b->cols > 0 && b->rows > 0;
}

static PHOTO_BOX hist_box(void) {
  PHOTO_BOX p = panel();
  return (PHOTO_BOX){p.col + 1, p.row + 1, p.cols - 2, HIST_ROWS};
}

static int tabs_row(void) { return hist_box().row + HIST_ROWS + 1; }

/* tab i's cells on the tab rows (two rows of five) */
static PHOTO_BOX tab_box(int i) {
  PHOTO_BOX p = panel();
  int per = (NTABS + 1) / 2, w = (p.cols - 2) / per;
  return (PHOTO_BOX){p.col + 1 + (i % per) * w, tabs_row() + i / per, w, 1};
}

static int list_row(void) { return tabs_row() + 3; }

static int list_rows(void) {
  PHOTO_BOX p = panel();
  return p.row + p.rows - list_row() - 1;
}

static PHOTO_ROWFMT list_fmt(void) {
  PHOTO_BOX p = panel();
  PHOTO_ROWFMT f = {15, p.cols - 2 - 15 - 8, 8};
  return f;
}

static const char *const BUTTONS[] = {"Auto", "Default", "Cancel", "OK"};

static PHOTO_BOX button_box(int i) {
  int w = 10;
  return (PHOTO_BOX){g_cols - 2 - (4 - i) * (w + 1), g_rows - 2, w, 1};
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

static void set_all(CTUI_WM_PHOTO_DEV *d, RJOB *j) {
  for (int i = 0; i < j->n; i++) {
    g_ops->dev_set(d, j->ids[i], j->values[i]);
  }
}

static void read_all(CTUI_WM_PHOTO_DEV *d, RJOB *j) {
  for (int i = 0; i < j->n; i++) {
    g_ops->dev_get(d, j->ids[i], &j->values[i]);
  }
}

static void raw_work(void *arg, const int *cancel) {
  (void)cancel;
  RJOB *j = arg;
  if (j->kind == 5) { /* the session let go of, behind its last render */
    g_ops->dev_free(j->dev);
    j->dev = NULL;
    return;
  }
  if (j->kind == 4) { /* the preview's session */
    j->dev = j->data
                 ? g_ops->dev_open(j->data, j->len, 2048, j->err, sizeof j->err)
                 : g_ops->dev_open_rgba(j->pic, j->pic_w, j->pic_h, 2048,
                                        j->err, sizeof j->err);
    if (j->dev) {
      read_all(j->dev, j);
      j->rc = g_ops->dev_render(j->dev, j->w, j->h, 0, &j->out, &j->ow, &j->oh,
                                j->hist, j->err, sizeof j->err);
    } else {
      j->rc = -1;
    }
    return;
  }
  if (j->kind == 3) { /* the whole picture */
    CTUI_WM_PHOTO_DEV *d =
        j->data ? g_ops->dev_open(j->data, j->len, 0, j->err, sizeof j->err)
                : g_ops->dev_open_rgba(j->pic, j->pic_w, j->pic_h, 0, j->err,
                                       sizeof j->err);
    if (!d) {
      j->rc = -1;
      return;
    }
    set_all(d, j);
    j->rc = g_ops->dev_render(d, 0, 0, 0, &j->out, &j->ow, &j->oh, NULL, j->err,
                              sizeof j->err);
    g_ops->dev_free(d);
    return;
  }
  if (j->kind == 1 || j->kind == 2) {
    set_all(j->dev, j);
    g_ops->dev_reset(j->dev, j->kind == 1);
    read_all(j->dev, j);
  } else {
    set_all(j->dev, j);
  }
  j->rc = g_ops->dev_render(j->dev, j->w, j->h, j->draft, &j->out, &j->ow,
                            &j->oh, j->hist, j->err, sizeof j->err);
}

static RJOB *job_new(int kind) {
  RJOB *j = calloc(1, sizeof *j);
  if (!j) {
    return NULL;
  }
  j->kind = kind;
  j->gen = ++R.gen;
  PHOTO_BOX b;
  if (ctui_wm_photo_raw_preview(&b)) {
    j->w = b.cols * g_cw;
    j->h = b.rows * g_ch;
  }
  j->dev = kind <= 2 ? R.dev : NULL;
  j->n = R.nctl;
  for (int i = 0; i < R.nctl; i++) {
    j->values[i] = R.ctl[i].p.value;
    snprintf(j->ids[i], sizeof j->ids[i], "%s", R.ctl[i].p.key);
  }
  return j;
}

static void raw_done(void *arg);

static void close_raw(void) {
  if (R.dev) {
    /* freed on the worker, behind whatever it's doing with it */
    RJOB *j = calloc(1, sizeof *j);
    if (j) {
      j->kind = 5;
      j->dev = R.dev;
      ctui_wm_photo_job(raw_work, raw_done, j, 0);
    }
    R.dev = NULL;
  }
  free(R.prev);
  free(R.data);
  memset(&R, 0, sizeof R);
  g_chrome_dirty = g_pic_dirty = 1;
}

static void request(int draft);

static void raw_done(void *arg) {
  RJOB *j = arg;
  if (j->kind == 5) {
    free(j);
    return;
  }
  R.running = 0;
  if (!R.open) {
    if (j->kind == 4 && j->dev) {
      g_ops->dev_free(j->dev); /* opened after it was closed */
    }
    free(j->out);
    free(j->data);
    free(j);
    return;
  }
  switch (j->kind) {
  case 4:
    R.loading = 0;
    if (!j->dev) {
      char t[400];
      snprintf(t, sizeof t, "Camera Raw can't open it: %s", j->err);
      close_raw();
      ctui_wm_photo_dlg_message("Camera Raw", t, NULL, NULL, NULL, NULL);
      free(j);
      return;
    }
    R.dev = j->dev;
    j->dev = NULL;
    g_ops->dev_size(R.dev, &R.src_w, &R.src_h, NULL, NULL, &R.raw);
    for (int i = 0; i < j->n && i < R.nctl; i++) {
      R.ctl[i].p.value = j->values[i];
    }
    if (load_settings()) { /* how it was last developed */
      R.restored = 1;
      R.wanted = 1;
      R.wanted_draft = 0;
    }
    break;
  case 1:
  case 2:
    for (int i = 0; i < j->n && i < R.nctl; i++) {
      R.ctl[i].p.value = j->values[i];
    }
    break;
  case 3: {
    R.finishing = 0;
    if (j->rc != 0) {
      ctui_wm_photo_dlg_message("Camera Raw", j->err, NULL, NULL, NULL, NULL);
      break;
    }
    int filter = R.filter;
    char path[CTUI_WM_PHOTO_PATH];
    snprintf(path, sizeof path, "%s", R.path);
    close_raw();
    if (filter) {
      if (ctui_wm_photo_doc_begin_full(&g_doc, "Camera Raw Filter") == 0) {
        free(g_doc.px);
        free(g_doc.mask);
        g_doc.mask = NULL;
        g_doc.px = j->out;
        g_doc.w = j->ow;
        g_doc.h = j->oh;
        j->out = NULL;
        ctui_wm_photo_doc_commit(&g_doc);
        ctui_wm_photo_reset_view();
      }
    } else {
      ctui_wm_photo_set_doc(j->out, j->ow, j->oh, path, "Camera Raw");
      j->out = NULL;
    }
    ctui_wm_photo_title_set();
    free(j->out);
    free(j->data);
    free(j);
    return;
  }
  default:
    break;
  }
  if (j->rc == 0 && j->gen == R.gen && j->out) {
    free(R.prev);
    R.prev = j->out;
    R.pw = j->ow;
    R.ph = j->oh;
    j->out = NULL;
    memcpy(R.hist, j->hist, sizeof R.hist);
    g_pic_dirty = 1;
  }
  free(j->out);
  free(j->data);
  free(j);
  g_chrome_dirty = 1;
  if (R.wanted) {
    R.wanted = 0;
    request(R.wanted_draft);
  }
}

static void request(int draft) {
  if (!R.open || !R.dev) {
    return;
  }
  if (R.running) {
    R.wanted = 1;
    R.wanted_draft = draft;
    R.gen++;
    return;
  }
  RJOB *j = job_new(0);
  if (!j) {
    return;
  }
  j->draft = draft;
  R.running = 1;
  ctui_wm_photo_job(raw_work, raw_done, j, 0);
}

static void reset_to(int kind) {
  if (!R.dev || R.running) {
    return;
  }
  RJOB *j = job_new(kind);
  if (j) {
    R.running = 1;
    ctui_wm_photo_job(raw_work, raw_done, j, 0);
  }
}

static int start(int filter, const char *path, unsigned char *data,
                 size_t len) {
  if (R.open) {
    free(data);
    return -1;
  }
  memset(&R, 0, sizeof R);
  if (load_controls() != 0) {
    free(data);
    return -1;
  }
  R.open = 1;
  R.filter = filter;
  R.data = data;
  R.len = len;
  snprintf(R.path, sizeof R.path, "%s", path ? path : "");
  R.loading = 1;
  R.cur = 0;
  RJOB *j = job_new(4);
  if (!j || (data && !(j->data = malloc(len)))) {
    free(j);
    close_raw();
    return -1;
  }
  if (data) {
    memcpy(j->data, data, len);
    j->len = len;
  }
  if (filter) {
    j->pic = g_doc.px;
    j->pic_w = g_doc.w;
    j->pic_h = g_doc.h;
  }
  R.running = 1;
  ctui_wm_photo_job(raw_work, raw_done, j, 0);
  g_chrome_dirty = g_pic_dirty = 1;
  return 0;
}

int ctui_wm_photo_raw_file(const char *path, unsigned char *data, size_t len) {
  return start(0, path, data, len);
}

int ctui_wm_photo_raw_filter(void) {
  if (!g_have_doc) {
    return -1;
  }
  return start(1, NULL, NULL, 0);
}

static void finish(int ok) {
  if (!ok) {
    close_raw();
    return;
  }
  if (!R.dev || R.finishing) {
    return;
  }
  save_settings();
  RJOB *j = job_new(3);
  if (!j) {
    return;
  }
  j->data = NULL;
  if (!R.filter) {
    /* the file's bytes again: the job owns a copy */
    j->data = malloc(R.len);
    if (!j->data) {
      free(j);
      return;
    }
    memcpy(j->data, R.data, R.len);
    j->len = R.len;
  } else {
    j->pic = g_doc.px;
    j->pic_w = g_doc.w;
    j->pic_h = g_doc.h;
  }
  R.finishing = 1;
  ctui_wm_photo_job(raw_work, raw_done, j, 1);
}

/* --- painting --- */

void ctui_wm_photo_raw_pic(unsigned char *px, int w, int h) {
  const unsigned char *bg = ctui_wm_photo_role(CTUI_LOOK_SHADOW);
  for (size_t i = 0; i < (size_t)w * (size_t)h; i++) {
    px[i * 4] = bg[0];
    px[i * 4 + 1] = bg[1];
    px[i * 4 + 2] = bg[2];
    px[i * 4 + 3] = 255;
  }
  if (!R.prev) {
    return;
  }
  int ox = (w - R.pw) / 2, oy = (h - R.ph) / 2;
  for (int y = 0; y < R.ph; y++) {
    if (oy + y < 0 || oy + y >= h) {
      continue;
    }
    int x0 = ox < 0 ? -ox : 0, x1 = ox + R.pw > w ? w - ox : R.pw;
    if (x1 > x0) {
      memcpy(px + ((size_t)(oy + y) * (size_t)w + (size_t)(ox + x0)) * 4,
             R.prev + ((size_t)y * (size_t)R.pw + (size_t)x0) * 4,
             (size_t)(x1 - x0) * 4);
    }
  }
}

void ctui_wm_photo_raw_paint(void) {
  PHOTO_BOX title = {0, 0, g_cols, 1};
  ctui_wm_photo_titlebar(&title, 1);
  PHOTO_BOX pv;
  if (ctui_wm_photo_raw_preview(&pv)) {
    PHOTO_BOX frame = {pv.col - 1, pv.row, pv.cols + 2, pv.rows};
    (void)frame;
    /* the preview's hole */
    for (int y = pv.row * g_ch; y < (pv.row + pv.rows) * g_ch && y < g_cv->h;
         y++) {
      memset(g_cv->px +
                 ((size_t)y * (size_t)g_cv->w + (size_t)(pv.col * g_cw)) * 4,
             0, (size_t)(pv.cols * g_cw) * 4);
    }
  }
  PHOTO_BOX p = panel();
  ctui_wm_photo_panel(&p, 0);
  /* the histogram: red, green, blue over each other, sunken */
  PHOTO_BOX hb = hist_box();
  int hx = hb.col * g_cw, hy = hb.row * g_ch, hw = hb.cols * g_cw,
      hh = hb.rows * g_ch;
  static const unsigned char BLACK[3] = {16, 16, 16};
  ctui_look_paint_box(g_cv, hx, hy, hw, hh, &g_look, CTUI_LOOK_PAINT_SUNKEN, 1,
                      0, BLACK);
  unsigned max = 1;
  for (int c = 0; c < 3; c++) {
    for (int i = 1; i < 255; i++) { /* the clipped ends would dwarf it */
      max = R.hist[c * 256 + i] > max ? R.hist[c * 256 + i] : max;
    }
  }
  for (int x = 2; x < hw - 2; x++) {
    int bin = (x - 2) * 256 / (hw - 4);
    int top[3];
    for (int c = 0; c < 3; c++) {
      double v = sqrt((double)R.hist[c * 256 + bin] / max);
      top[c] = hh - 2 - (int)lround(fmin(1, v) * (hh - 4));
    }
    for (int y = 2; y < hh - 2; y++) {
      unsigned char rgb[3];
      for (int c = 0; c < 3; c++) {
        rgb[c] = y >= top[c] ? 200 : BLACK[c];
      }
      if (rgb[0] != BLACK[0] || rgb[1] != BLACK[1] || rgb[2] != BLACK[2]) {
        ctui_look_paint_px(g_cv, hx + x, hy + y, rgb);
      }
    }
  }
  /* the tabs: the current one sunken */
  for (int i = 0; i < NTABS; i++) {
    PHOTO_BOX tb = tab_box(i);
    ctui_look_paint_box(
        g_cv, tb.col * g_cw, tb.row * g_ch, tb.cols * g_cw - 2, g_ch, &g_look,
        i == R.tab ? CTUI_LOOK_PAINT_SUNKEN : CTUI_LOOK_PAINT_RAISED, 1, 0,
        ctui_wm_photo_role(i == R.tab ? CTUI_LOOK_LIGHT : CTUI_LOOK_FACE));
  }
  int list[MAX_CTL];
  int n = tab_list(R.tab, list);
  PHOTO_ROWFMT f = list_fmt();
  int rows = list_rows();
  for (int r = 0; r < rows && R.scroll + r < n; r++) {
    int k = list[R.scroll + r];
    if (R.cur == R.scroll + r) { /* the keys' row: its label on the accent */
      ctui_look_paint_rect(g_cv, (p.col + 1) * g_cw, (list_row() + r) * g_ch,
                           (f.label - 1) * g_cw, g_ch,
                           ctui_wm_photo_role(CTUI_LOOK_ACCENT));
    }
    ctui_wm_photo_row_paint(&R.ctl[k].p, list_row() + r, p.col + 1, &f,
                            R.cur == R.scroll + r);
  }
  for (int i = 0; i < 4; i++) {
    PHOTO_BOX bb = button_box(i);
    CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_BUTTON,
                           .flags = i == 3 ? CTUI_LOOK_CTL_FOCUSED : 0};
    ctui_wm_photo_ctl(&c, bb.col * g_cw, bb.row * g_ch - g_ch / 4,
                      bb.cols * g_cw, g_ch + g_ch / 2);
  }
}

void ctui_wm_photo_raw_text(CTUI_COMPOSITOR *comp) {
  char t[400];
  const char *name =
      R.filter ? ctui_wm_photo_name()
               : (strrchr(R.path, '/') ? strrchr(R.path, '/') + 1 : R.path);
  /* a file's own size isn't known before its whole decode: the filter's */
  char size[48] = "";
  if (R.filter) {
    snprintf(size, sizeof size, "%d x %d", g_doc.w, g_doc.h);
  }
  snprintf(t, sizeof t, "Camera Raw - %s  %s%s%s", name, R.raw ? "(raw) " : "",
           size,
           R.loading     ? "  Opening..."
           : R.finishing ? "  Rendering the whole picture..."
           : R.running   ? "  ..."
           : R.restored  ? "  (as you last developed it)"
                         : "");
  ctui_wm_photo_text(comp, 0, 1, t, g_cols - 2, CTUI_LOOK_ACCENT_TEXT,
                     CTUI_ATTR_BOLD);
  PHOTO_BOX p = panel();
  for (int i = 0; i < NTABS; i++) {
    PHOTO_BOX tb = tab_box(i);
    int l = (int)strlen(TABS[i].name);
    ctui_wm_photo_text(comp, tb.row, tb.col + (tb.cols - l) / 2, TABS[i].name,
                       tb.cols - 1, CTUI_LOOK_TEXT,
                       i == R.tab ? CTUI_ATTR_BOLD : 0);
  }
  int list[MAX_CTL];
  int n = tab_list(R.tab, list);
  if (n > 0) {
    ctui_wm_photo_text(comp, list_row() - 1, p.col + 1,
                       R.ctl[list[R.cur < n ? R.cur : 0]].section_label,
                       p.cols - 2, CTUI_LOOK_TEXT, CTUI_ATTR_BOLD);
  }
  PHOTO_ROWFMT f = list_fmt();
  int rows = list_rows();
  for (int r = 0; r < rows && R.scroll + r < n; r++) {
    int k = list[R.scroll + r];
    ctui_wm_photo_row_text(comp, &R.ctl[k].p, list_row() + r, p.col + 1, &f,
                           R.cur == R.scroll + r, NULL);
    if (R.cur == R.scroll + r) {
      char lab[64];
      snprintf(lab, sizeof lab, "%s:", R.ctl[k].p.label);
      ctui_wm_photo_text(comp, list_row() + r, p.col + 1, lab, f.label - 1,
                         CTUI_LOOK_ACCENT_TEXT, 0);
    }
  }
  for (int i = 0; i < 4; i++) {
    PHOTO_BOX bb = button_box(i);
    const char *l = i == 3 && !R.filter ? "Open" : BUTTONS[i];
    ctui_wm_photo_text(comp, bb.row, bb.col + (bb.cols - (int)strlen(l)) / 2, l,
                       bb.cols, CTUI_LOOK_TEXT, 0);
  }
  ctui_wm_photo_text(comp, g_rows - 2, 1,
                     "Up/Down pick, Left/Right adjust (Shift: x10), Tab: the "
                     "next tab, a label resets",
                     button_box(0).col - 2, CTUI_LOOK_TEXT, 0);
}

/* --- input --- */

static void keep_cur_shown(int n) {
  int rows = list_rows();
  R.cur = R.cur < 0 ? 0 : R.cur >= n ? n - 1 : R.cur;
  if (R.cur < R.scroll) {
    R.scroll = R.cur;
  } else if (R.cur >= R.scroll + rows) {
    R.scroll = R.cur - rows + 1;
  }
}

int ctui_wm_photo_raw_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int list[MAX_CTL];
  int n = tab_list(R.tab, list);
  g_chrome_dirty = 1;
  switch (kp->type) {
  case CTUI_KEY_ESC:
    if (!R.finishing) {
      finish(0);
    }
    return 1;
  case CTUI_KEY_ENTER:
    finish(1);
    return 1;
  case CTUI_KEY_TAB:
  case CTUI_KEY_BACKTAB:
    R.tab =
        (R.tab + (kp->type == CTUI_KEY_BACKTAB || (kp->mods & CTUI_MOD_SHIFT)
                      ? NTABS - 1
                      : 1)) %
        NTABS;
    R.cur = R.scroll = 0;
    return 1;
  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN:
    R.cur += kp->type == CTUI_KEY_UP ? -1 : 1;
    keep_cur_shown(n);
    return 1;
  case CTUI_KEY_PGUP:
  case CTUI_KEY_PGDN:
    R.cur += (kp->type == CTUI_KEY_PGUP ? -1 : 1) * list_rows();
    keep_cur_shown(n);
    return 1;
  default:
    break;
  }
  if (n > 0 && R.cur < n) {
    CTUI_WM_PHOTO_PARAM *p = &R.ctl[list[R.cur]].p;
    if (ctui_wm_photo_row_key(p, kp)) {
      request(0);
    }
  }
  return 1;
}

int ctui_wm_photo_raw_mouse(const CTUI_MOUSE_EVENT_DATA *m, int px, int py) {
  int list[MAX_CTL];
  int n = tab_list(R.tab, list);
  PHOTO_BOX p = panel();
  PHOTO_ROWFMT f = list_fmt();
  int row = py / g_ch;
  if (m->action == CTUI_MOUSE_MOTION && R.dragging) {
    int part;
    if (ctui_wm_photo_row_mouse(&R.ctl[R.dragging - 1].p, 0, p.col + 1, &f, px,
                                0, &part)) {
      request(1);
      g_chrome_dirty = 1;
    }
    return 1;
  }
  if (m->action == CTUI_MOUSE_RELEASE) {
    if (R.dragging) {
      R.dragging = 0;
      request(0);
    }
    return 1;
  }
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    int rows = list_rows();
    R.scroll += m->action == CTUI_MOUSE_SCROLL_UP ? -3 : 3;
    R.scroll = R.scroll > n - rows ? n - rows : R.scroll;
    R.scroll = R.scroll < 0 ? 0 : R.scroll;
    g_chrome_dirty = 1;
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 0;
  }
  g_chrome_dirty = 1;
  for (int i = 0; i < 4; i++) {
    PHOTO_BOX bb = button_box(i);
    if (ctui_wm_photo_in(&bb, px, py)) {
      if (i == 0 || i == 1) {
        reset_to(i == 0 ? 1 : 2);
      } else {
        finish(i == 3);
      }
      return 1;
    }
  }
  for (int i = 0; i < NTABS; i++) {
    PHOTO_BOX tb = tab_box(i);
    if (ctui_wm_photo_in(&tb, px, py)) {
      R.tab = i;
      R.cur = R.scroll = 0;
      return 1;
    }
  }
  int r = row - list_row();
  if (r >= 0 && r < list_rows() && R.scroll + r < n &&
      px >= (p.col + 1) * g_cw) {
    R.cur = R.scroll + r;
    CTUI_WM_PHOTO_PARAM *prm = &R.ctl[list[R.cur]].p;
    int part;
    int c = px / g_cw - (p.col + 1);
    if (c < f.label) {
      /* a label: back to its default (Adobe's double-click, here one) */
      prm->value = prm->def;
      request(0);
      return 1;
    }
    if (ctui_wm_photo_row_mouse(prm, row, p.col + 1, &f, px, 1, &part)) {
      request(1);
    }
    if (part == 1) {
      R.dragging = list[R.cur] + 1;
    }
    return 1;
  }
  return 1;
}

void ctui_wm_photo_raw_done(void *result) { (void)result; }
