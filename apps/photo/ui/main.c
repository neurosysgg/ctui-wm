/* ctui-photo: a photo editor in the terminal, Photoshop 5's window in the
 * look's 90s controls over ctui-rs's engine (plugins/photo.so: lightcraft's
 * develop and codecs, photocraft's filters and tools). One picture, its
 * history; kitty's graphics for everything drawn. See docs/photo.md. */
#define _GNU_SOURCE

#include "photo_internal.h"

#include "look/drawn.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

CTUI_WM_APPSHELL g_sh;
CTUI_APP g_app;
CTUI_WIDGET g_root;
static CTUI_WIDGET g_gfx_w;
const CTUI_WM_PHOTO_OPS *g_ops;
CTUI_WM_PHOTO_CATALOG g_cat;
CTUI_WM_PHOTO_MENUBAR g_menus;
CTUI_LOOK g_look;
int g_cw, g_ch, g_rows, g_cols;

CTUI_WM_PHOTO_DOC g_doc;
int g_have_doc;
CTUI_WM_PHOTO_VIEW g_view;
CTUI_WM_PHOTO_PYRAMID g_pyr;
int g_fitted = 1, g_edges = 1, g_ants;
unsigned char g_fg[3] = {0, 0, 0}, g_bg[3] = {255, 255, 255};
int g_pal[CTUI_WM_PHOTO_PALS] = {1, 1, 1, 1};
char g_status[160];
char g_last_filter[48];
int g_info_x = -1, g_info_y = -1;
int g_chrome_dirty = 1, g_pic_dirty = 1;

static int g_untitled; /* Untitled-N's N */

void ctui_wm_photo_say(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status, sizeof g_status, fmt, ap);
  va_end(ap);
  g_chrome_dirty = 1;
}

const char *ctui_wm_photo_name(void) {
  static char name[64];
  if (g_doc.path[0]) {
    const char *s = strrchr(g_doc.path, '/');
    return s ? s + 1 : g_doc.path;
  }
  snprintf(name, sizeof name, "Untitled-%d", g_untitled ? g_untitled : 1);
  return name;
}

void ctui_wm_photo_title_set(void) {
  char t[300];
  if (g_have_doc) {
    snprintf(t, sizeof t, "%s%s - ctui-photo", ctui_wm_photo_name(),
             ctui_wm_photo_doc_dirty(&g_doc) ? "*" : "");
  } else {
    snprintf(t, sizeof t, "ctui-photo");
  }
  ctui_wm_appshell_title(t);
}

void ctui_wm_photo_set_doc(unsigned char *px, int w, int h, const char *path,
                           const char *first) {
  if (g_have_doc) {
    ctui_wm_photo_doc_free(&g_doc);
    ctui_wm_photo_pyramid_free(&g_pyr);
  }
  ctui_wm_photo_doc_init(&g_doc, px, w, h, first, 0);
  if (path) {
    snprintf(g_doc.path, sizeof g_doc.path, "%s", path);
  } else {
    g_untitled++;
  }
  g_have_doc = 1;
  g_crop = 0;
  g_over = PHOTO_OVER_NONE;
  ctui_wm_photo_reset_view();
  ctui_wm_photo_title_set();
}

/* a file's bytes, malloc'd: NULL with errno */
static unsigned char *slurp(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (!f) {
    return NULL;
  }
  struct stat st;
  if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode) ||
      st.st_size > (off_t)2 << 30) {
    fclose(f);
    errno = EFBIG;
    return NULL;
  }
  unsigned char *b = malloc((size_t)st.st_size + 1);
  size_t n = b ? fread(b, 1, (size_t)st.st_size, f) : 0;
  fclose(f);
  if (!b || n != (size_t)st.st_size) {
    free(b);
    errno = EIO;
    return NULL;
  }
  *len = n;
  return b;
}

/* opening runs on the worker: a 36 MP JPEG takes half a second */
typedef struct {
  char path[CTUI_WM_PHOTO_PATH];
  unsigned char *data;
  size_t len;
  unsigned char *px;
  int w, h;
  char err[256];
} OPEN_JOB;

static void open_work(void *arg, const int *cancel) {
  (void)cancel;
  OPEN_JOB *j = arg;
  if (g_ops->decode(j->data, j->len, 0, &j->px, &j->w, &j->h, j->err,
                    sizeof j->err) != 0) {
    j->px = NULL;
  }
}

static void open_done(void *arg) {
  OPEN_JOB *j = arg;
  if (j->px) {
    ctui_wm_photo_set_doc(j->px, j->w, j->h, j->path, "Open");
    ctui_wm_photo_say("%s: %d x %d", ctui_wm_photo_name(), j->w, j->h);
  } else {
    ctui_wm_photo_dlg_message("Open", j->err[0] ? j->err : "can't read it",
                              NULL, NULL, NULL, NULL);
  }
  free(j->data);
  free(j);
}

int ctui_wm_photo_open(const char *path) {
  size_t len = 0;
  unsigned char *data = slurp(path, &len);
  if (!data) {
    char t[CTUI_WM_PHOTO_PATH + 64];
    snprintf(t, sizeof t, "Can't open %s: %s", path, strerror(errno));
    ctui_wm_photo_dlg_message("Open", t, NULL, NULL, NULL, NULL);
    return -1;
  }
  const char *kind = g_ops->kind(data, len);
  if (!kind) {
    free(data);
    ctui_wm_photo_dlg_message("Open", "Not a picture ctui-photo can read.",
                              NULL, NULL, NULL, NULL);
    return -1;
  }
  if (!strcmp(kind, "raw")) {
    return ctui_wm_photo_raw_file(path, data, len); /* takes data */
  }
  OPEN_JOB *j = calloc(1, sizeof *j);
  if (!j) {
    free(data);
    return -1;
  }
  snprintf(j->path, sizeof j->path, "%s", path);
  j->data = data;
  j->len = len;
  ctui_wm_photo_say("Opening %s...", path);
  return ctui_wm_photo_job(open_work, open_done, j, 1);
}

/* the format a path's extension asks for, or NULL */
static const char *format_of(const char *path) {
  const char *dot = strrchr(path, '.');
  if (!dot || strchr(dot, '/')) {
    return NULL;
  }
  if (!strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg")) {
    return "jpeg";
  }
  if (!strcasecmp(dot, ".png")) {
    return "png";
  }
  if (!strcasecmp(dot, ".tif") || !strcasecmp(dot, ".tiff")) {
    return "tiff";
  }
  return NULL;
}

int ctui_wm_photo_save(const char *path, int quality) {
  const char *fmt = format_of(path);
  if (!fmt) {
    ctui_wm_photo_dlg_message(
        "Save", "ctui-photo saves JPEG (.jpg), PNG (.png) and TIFF (.tif).",
        NULL, NULL, NULL, NULL);
    return -1;
  }
  unsigned char *out = NULL;
  size_t len = 0;
  char err[256] = "";
  if (g_ops->encode(g_doc.px, g_doc.w, g_doc.h, fmt, quality, &out, &len, err,
                    sizeof err) != 0) {
    ctui_wm_photo_dlg_message("Save", err, NULL, NULL, NULL, NULL);
    return -1;
  }
  /* beside it, then over it: a failed write leaves the old file */
  char tmp[CTUI_WM_PHOTO_PATH + 16];
  snprintf(tmp, sizeof tmp, "%s.%d~", path, (int)getpid());
  FILE *f = fopen(tmp, "wb");
  int ok = f && fwrite(out, 1, len, f) == len;
  ok = (f ? fclose(f) == 0 : 0) && ok;
  free(out);
  if (!ok || rename(tmp, path) != 0) {
    unlink(tmp);
    char t[CTUI_WM_PHOTO_PATH + 64];
    snprintf(t, sizeof t, "Can't write %s: %s", path, strerror(errno));
    ctui_wm_photo_dlg_message("Save", t, NULL, NULL, NULL, NULL);
    return -1;
  }
  snprintf(g_doc.path, sizeof g_doc.path, "%s", path);
  ctui_wm_photo_doc_saved(&g_doc);
  ctui_wm_photo_title_set();
  ctui_wm_photo_say("Saved %s (%zu KB)", path, len / 1024);
  return 0;
}

/* --- unsaved changes --- */

static void (*g_then)(void);
static void save_then(int b);

static void unsaved_answer(int b) {
  if (b == 0) { /* Save */
    const char *fmt = g_doc.path[0] ? format_of(g_doc.path) : NULL;
    if (fmt && strcmp(fmt, "jpeg") != 0) {
      if (ctui_wm_photo_save(g_doc.path, 92) == 0 && g_then) {
        g_then();
      }
    } else {
      ctui_wm_photo_act(CTUI_WM_PHOTO_ACT_SAVE_AS, 0);
    }
  } else if (b == 1 && g_then) { /* Don't Save */
    g_then();
  }
}

static void save_then(int b) { (void)b; }

void ctui_wm_photo_unsaved_then(void (*fn)(void)) {
  if (!g_have_doc || !ctui_wm_photo_doc_dirty(&g_doc)) {
    fn();
    return;
  }
  g_then = fn;
  char t[300];
  snprintf(t, sizeof t, "Save changes to \"%s\" before closing it?",
           ctui_wm_photo_name());
  ctui_wm_photo_dlg_message("ctui-photo", t, "Save", "Don't Save", "Cancel",
                            unsaved_answer);
  (void)save_then;
}

/* --- setup --- */

static void layout_cb(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
  int cw, ch;
  if (ctui_cell_px(&cw, &ch) == 0) {
    g_cw = cw;
    g_ch = ch;
  }
  if (self == &g_root) {
    ctui_wm_photo_layout(comp->rows, comp->cols);
    ctui_wm_photo_canvas_resize();
    g_chrome_dirty = g_pic_dirty = 1;
  }
}

static int on_resize(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  g_chrome_dirty = g_pic_dirty = 1;
  return 1;
}

static void usage(FILE *f) {
  fprintf(f,
          "usage: ctui-photo [--config=PATH] [FILE]\n"
          "A photo editor: Photoshop 5's window in the terminal (kitty), "
          "filters and\nadjustments from photocraft, Camera Raw from "
          "lightcraft (plugins/photo.so,\nctui-rs). Opens JPEG, PNG, TIFF, "
          "WebP, GIF, BMP, PSD, JPEG XL and camera RAW;\nsaves JPEG, PNG and "
          "TIFF. See docs/photo.md.\n");
}

int main(int argc, char **argv) {
  if (ctui_wm_appshell_init(&g_sh, "photo", &argc, argv) != 0) {
    return 2;
  }
  const char *path = NULL;
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
      usage(stdout);
      return 0;
    }
    if ((a[0] == '-' && a[1]) || path) {
      usage(stderr);
      return 2;
    }
    path = a;
  }
  char err[512] = "";
  const CTUI_WM_PLUGIN *p = ctui_wm_plugin_load("photo", NULL, err, sizeof err);
  if (!p || !p->photo) {
    fprintf(stderr,
            "ctui-photo: its engine, plugins/photo.so, isn't there (%s); "
            "build ctui-wm with ctui-rs (../ctui-rs)\n",
            err[0] ? err : "no photo slot");
    return 1;
  }
  g_ops = p->photo;
  char *cat = g_ops->catalog();
  if (!cat || ctui_wm_photo_catalog_parse(&g_cat, cat, err, sizeof err) != 0 ||
      ctui_wm_photo_menus_build(&g_menus, &g_cat) != 0) {
    fprintf(stderr, "ctui-photo: the engine's catalog: %s\n", err);
    free(cat);
    return 1;
  }
  free(cat);
  /* the look: the config's, else win95's (Photoshop 5 was on 95) */
  if (g_sh.has_look) {
    g_look = g_sh.look;
  } else {
    ctui_look_builtin("win95", &g_look);
  }
  ctui_wm_photo_tools_init();
  ctui_wm_photo_rgb_sync();

  CTUI_GFX_MODE gfx = CTUI_GFX_KITTY;
  if (ctui_init(E_WRN | E_ERR, &gfx) != 0) {
    fprintf(stderr, "ctui-photo: can't set up the terminal\n");
    return 1;
  }
  if (gfx != CTUI_GFX_KITTY) {
    ctui_shutdown();
    fprintf(stderr, "ctui-photo: needs kitty's graphics (a kitty terminal)\n");
    return 1;
  }
  int rows, cols;
  ctui_get_termsize(&rows, &cols);
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  g_root = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_photo_render, layout_cb);
  g_gfx_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_photo_render, layout_cb);
  ctui_widget_set_gfx_renderer(&g_gfx_w, CTUI_GFX_KITTY, ctui_wm_photo_gfx);
  CTUI_WIDGET *widgets[] = {&g_root, &g_gfx_w};
  if (ctui_app_init(&g_app, widgets, 2, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-photo: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(&g_sh, &g_app, &g_root);
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY);
  ctui_mouse_pixels_enable();
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_root,
                      ctui_wm_photo_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_root,
                      ctui_wm_photo_on_mouse);
  ctui_event_register("terminal", CTUI_RESIZE_EVENT, &g_root, on_resize);
  ctui_event_register("timer", CTUI_TICK_EVENT, &g_root, ctui_wm_photo_tick);
  ctui_wm_photo_jobs_init();
  ctui_wm_photo_title_set();
  if (path) {
    ctui_wm_photo_open(path);
  }

  ctui_app_run(&g_app, screen, 150);

  ctui_wm_photo_jobs_stop();
  if (g_have_doc) {
    ctui_wm_photo_doc_free(&g_doc);
    ctui_wm_photo_pyramid_free(&g_pyr);
  }
  ctui_wm_photo_images_free();
  ctui_wm_photo_menus_free(&g_menus);
  ctui_wm_photo_catalog_free(&g_cat);
  ctui_app_free(&g_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  return 0;
}
