/* ctui-photo: a photo editor in the terminal, Photoshop 5's window in the
 * look's 90s controls over ctui-rs's engine (plugins/photo.so: lightcraft's
 * develop and codecs, photocraft's filters and tools). One picture, its
 * history; kitty's graphics for everything drawn. See docs/photo.md. */
#define _GNU_SOURCE

#include "photo_internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void ctui_wm_photo_say(PHOTO_UI *ui, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(ui->status, sizeof ui->status, fmt, ap);
  va_end(ap);
  ui->chrome_dirty = 1;
}

const char *ctui_wm_photo_name(PHOTO_UI *ui) {
  if (ui->doc.path[0]) {
    const char *text = strrchr(ui->doc.path, '/');
    return text ? text + 1 : ui->doc.path;
  }

  snprintf(ui->untitled_name, sizeof ui->untitled_name, "Untitled-%d",
           ui->untitled ? ui->untitled : 1);
  return ui->untitled_name;
}

void ctui_wm_photo_title_set(PHOTO_UI *ui) {
  char text[300];
  if (ui->have_doc) {
    snprintf(text, sizeof text, "%s%s - ctui-photo", ctui_wm_photo_name(ui),
             ctui_wm_photo_doc_dirty(&ui->doc) ? "*" : "");
  }

  else {
    snprintf(text, sizeof text, "ctui-photo");
  }

  ctui_wm_appshell_title(text);
}

void ctui_wm_photo_set_doc(PHOTO_UI *ui, unsigned char *px, int w, int h,
                           const char *path, const char *first) {
  if (ui->have_doc) {
    ctui_wm_photo_doc_free(&ui->doc);
    ctui_wm_photo_pyramid_free(&ui->pyr);
  }

  ctui_wm_photo_doc_init(&ui->doc, px, w, h, first, 0);
  if (path) {
    snprintf(ui->doc.path, sizeof ui->doc.path, "%s", path);
  }

  else {
    ui->untitled++;
  }

  ui->have_doc = 1;
  ui->crop = 0;
  ui->over = PHOTO_OVER_NONE;
  ctui_wm_photo_reset_view(ui);
  ctui_wm_photo_title_set(ui);
}

/* a file's bytes, malloc'd: NULL with errno */
static unsigned char *slurp(const char *path, size_t *len) {
  FILE *file = fopen(path, "rb");
  if (!file) {
    return NULL;
  }

  struct stat file_info;
  if (fstat(fileno(file), &file_info) != 0 || !S_ISREG(file_info.st_mode) ||
      file_info.st_size > (off_t)2 << 30) {
    fclose(file);
    errno = EFBIG;
    return NULL;
  }

  unsigned char *buf = malloc((size_t)file_info.st_size + 1);
  size_t got = buf ? fread(buf, 1, (size_t)file_info.st_size, file) : 0;

  fclose(file);
  if (!buf || got != (size_t)file_info.st_size) {
    free(buf);
    errno = EIO;
    return NULL;
  }

  *len = got;
  return buf;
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

static void open_work(PHOTO_UI *ui, void *arg, const int *cancel) {
  (void)cancel;
  OPEN_JOB *j = arg;

  if (ui->ops->decode(j->data, j->len, 0, &j->px, &j->w, &j->h, j->err,
                      sizeof j->err) != 0) {
    j->px = NULL;
  }
}

static void open_done(PHOTO_UI *ui, void *arg) {
  OPEN_JOB *j = arg;
  if (j->px) {
    ctui_wm_photo_set_doc(ui, j->px, j->w, j->h, j->path, "Open");
    ctui_wm_photo_say(ui, "%s: %d x %d", ctui_wm_photo_name(ui), j->w, j->h);
  }

  else {
    ctui_wm_photo_dlg_message(ui, "Open", j->err[0] ? j->err : "can't read it",
                              NULL, NULL, NULL, NULL);
  }

  free(j->data);
  free(j);
}

int ctui_wm_photo_open(PHOTO_UI *ui, const char *path) {
  size_t len = 0;
  unsigned char *data = slurp(path, &len);

  if (!data) {
    char text[CTUI_WM_PHOTO_PATH + 64];
    snprintf(text, sizeof text, "Can't open %s: %s", path, strerror(errno));
    ctui_wm_photo_dlg_message(ui, "Open", text, NULL, NULL, NULL, NULL);

    return -1;
  }

  const char *kind = ui->ops->kind(data, len);
  if (!kind) {
    free(data);
    ctui_wm_photo_dlg_message(ui, "Open", "Not a picture ctui-photo can read.",
                              NULL, NULL, NULL, NULL);
    return -1;
  }

  if (!strcmp(kind, "raw")) {
    return ctui_wm_photo_raw_file(ui, path, data, len); /* takes data */
  }

  OPEN_JOB *j = calloc(1, sizeof *j);
  if (!j) {
    free(data);
    return -1;
  }

  snprintf(j->path, sizeof j->path, "%s", path);
  j->data = data;
  j->len = len;
  ctui_wm_photo_say(ui, "Opening %s...", path);

  return ctui_wm_photo_job(ui, open_work, open_done, j, 1);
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

int ctui_wm_photo_save(PHOTO_UI *ui, const char *path, int quality) {
  const char *fmt = format_of(path);
  if (!fmt) {
    ctui_wm_photo_dlg_message(
        ui, "Save", "ctui-photo saves JPEG (.jpg), PNG (.png) and TIFF (.tif).",
        NULL, NULL, NULL, NULL);
    return -1;
  }

  unsigned char *out = NULL;
  size_t len = 0;
  char err[256] = "";

  if (ui->ops->encode(ui->doc.px, ui->doc.w, ui->doc.h, fmt, quality, &out,
                      &len, err, sizeof err) != 0) {
    ctui_wm_photo_dlg_message(ui, "Save", err, NULL, NULL, NULL, NULL);
    return -1;
  }

  /* beside it, then over it: a failed write leaves the old file */
  char tmp[CTUI_WM_PHOTO_PATH + 16];
  snprintf(tmp, sizeof tmp, "%s.%d~", path, (int)getpid());
  FILE *file = fopen(tmp, "wb");
  int ok = file && fwrite(out, 1, len, file) == len;

  ok = (file ? fclose(file) == 0 : 0) && ok;
  free(out);

  if (!ok || rename(tmp, path) != 0) {
    unlink(tmp);
    char text[CTUI_WM_PHOTO_PATH + 64];

    snprintf(text, sizeof text, "Can't write %s: %s", path, strerror(errno));
    ctui_wm_photo_dlg_message(ui, "Save", text, NULL, NULL, NULL, NULL);
    return -1;
  }

  snprintf(ui->doc.path, sizeof ui->doc.path, "%s", path);
  ctui_wm_photo_doc_saved(&ui->doc);
  ctui_wm_photo_title_set(ui);
  ctui_wm_photo_say(ui, "Saved %s (%zu KB)", path, len / 1024);

  return 0;
}

/* --- unsaved changes --- */

static void save_then(int button);

static void unsaved_answer(PHOTO_UI *ui, int button) {
  if (button == 0) {
    /* Save */
    const char *fmt = ui->doc.path[0] ? format_of(ui->doc.path) : NULL;
    if (fmt && strcmp(fmt, "jpeg") != 0) {
      if (ctui_wm_photo_save(ui, ui->doc.path, 92) == 0 && ui->then) {
        ui->then(ui);
      }
    }

    else {
      ctui_wm_photo_act(ui, CTUI_WM_PHOTO_ACT_SAVE_AS, 0);
    }
  }

  else if (button == 1 && ui->then) {
    /* Don't Save */
    ui->then(ui);
  }
}

static void save_then(int button) { (void)button; }

void ctui_wm_photo_unsaved_then(PHOTO_UI *ui, void (*fn)(PHOTO_UI *ui)) {
  if (!ui->have_doc || !ctui_wm_photo_doc_dirty(&ui->doc)) {
    fn(ui);
    return;
  }

  ui->then = fn;
  char text[300];

  snprintf(text, sizeof text, "Save changes to \"%s\" before closing it?",
           ctui_wm_photo_name(ui));
  ctui_wm_photo_dlg_message(ui, "ctui-photo", text, "Save", "Don't Save",
                            "Cancel", unsaved_answer);
  (void)save_then;
}

/* --- setup --- */

static void layout_cb(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  PHOTO_UI *ui = self->widget_data;
  self->x = self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
  int cell_w;
  int cell_h;

  if (ctui_cell_px(&cell_w, &cell_h) == 0) {
    ui->cw = cell_w;
    ui->ch = cell_h;
  }

  if (self == &ui->root) {
    ctui_wm_photo_layout(ui, comp->rows, comp->cols);
    ctui_wm_photo_canvas_resize(ui);
    ui->chrome_dirty = ui->pic_dirty = 1;
  }
}

static int on_resize(CTUI_WIDGET *self, CTUI_EVENT *event) {
  PHOTO_UI *ui = self->widget_data;
  (void)event;
  ui->chrome_dirty = ui->pic_dirty = 1;

  return 1;
}

static void usage(FILE *file) {
  fprintf(file,
          "usage: ctui-photo [--config=PATH] [FILE]\n"
          "A photo editor: Photoshop 5's window in the terminal (kitty), "
          "filters and\nadjustments from photocraft, Camera Raw from "
          "lightcraft (plugins/photo.so,\nctui-rs). Opens JPEG, PNG, TIFF, "
          "WebP, GIF, BMP, PSD, JPEG XL and camera RAW;\nsaves JPEG, PNG and "
          "TIFF. See docs/photo.md.\n");
}

/* the state's starting values: what isn't zero */
static void ui_init(PHOTO_UI *ui) {
  ui->fitted = ui->edges = 1;
  ui->bg[0] = ui->bg[1] = ui->bg[2] = 255;

  for (int i = 0; i < CTUI_WM_PHOTO_PALS; i++) {
    ui->pal[i] = 1;
  }

  ui->info_x = ui->info_y = -1;
  ui->chrome_dirty = ui->pic_dirty = 1;
  ui->tool = PHOTO_TOOL_BRUSH;
  ui->brush_x = ui->brush_y = -1;
  ui->canvas.base_gen = -1;
  ui->progress = -1;
  ui->save_quality = 92;
  pthread_mutex_init(&ui->jobs.lock, NULL);
  pthread_cond_init(&ui->jobs.wake, NULL);
  ui->jobs.pipe[0] = ui->jobs.pipe[1] = -1;
}

int main(int argc, char **argv) {
  static PHOTO_UI state;
  PHOTO_UI *ui = &state;

  ui_init(ui);
  if (ctui_wm_appshell_init(&ui->sh, "photo", &argc, argv) != 0) {
    return 2;
  }

  const char *path = NULL;
  for (int i = 1; i < argc; i++) {
    const char *arg = argv[i];
    if (!strcmp(arg, "-h") || !strcmp(arg, "--help")) {
      usage(stdout);
      return 0;
    }

    if ((arg[0] == '-' && arg[1]) || path) {
      usage(stderr);
      return 2;
    }

    path = arg;
  }

  char err[512] = "";
  const CTUI_WM_PLUGIN *plugin =
      ctui_wm_plugin_load("photo", NULL, err, sizeof err);

  if (!plugin || !plugin->photo) {
    fprintf(stderr,
            "ctui-photo: its engine, plugins/photo.so, isn't there (%s); "
            "build ctui-wm with ctui-rs (../ctui-rs)\n",
            err[0] ? err : "no photo slot");
    return 1;
  }

  ui->ops = plugin->photo;
  char *cat = ui->ops->catalog();

  if (!cat ||
      ctui_wm_photo_catalog_parse(&ui->cat, cat, err, sizeof err) != 0 ||
      ctui_wm_photo_menus_build(&ui->menus, &ui->cat) != 0) {
    fprintf(stderr, "ctui-photo: the engine's catalog: %s\n", err);
    free(cat);
    return 1;
  }

  free(cat);
  /* the look: the config's, else win95's (Photoshop 5 was on 95) */
  if (ui->sh.has_look) {
    ui->look = ui->sh.look;
  }

  else {
    ctui_look_builtin("win95", &ui->look);
  }

  ctui_wm_photo_tools_init(ui);
  ctui_wm_photo_rgb_sync(ui);

  CTUI_GFX_MODE mode = CTUI_GFX_KITTY;
  if (ctui_init(E_WRN | E_ERR, &mode) != 0) {
    fprintf(stderr, "ctui-photo: can't set up the terminal\n");
    return 1;
  }

  if (mode != CTUI_GFX_KITTY) {
    ctui_shutdown();
    fprintf(stderr, "ctui-photo: needs kitty's graphics (a kitty terminal)\n");
    return 1;
  }

  int rows;
  int cols;
  ctui_get_termsize(&rows, &cols);

  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  ui->root = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_photo_render, layout_cb);
  ui->gfx_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_photo_render, layout_cb);
  ctui_widget_set_gfx_renderer(&ui->gfx_w, CTUI_GFX_KITTY, ctui_wm_photo_gfx);
  CTUI_WIDGET *widgets[] = {&ui->root, &ui->gfx_w};

  if (ctui_app_init(&ui->app, widgets, 2, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-photo: can't set up the app\n");
    return 1;
  }

  ctui_wm_appshell_setup(&ui->sh, &ui->app, &ui->root);
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY);
  ctui_mouse_pixels_enable();
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &ui->root,
                      ctui_wm_photo_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &ui->root,
                      ctui_wm_photo_on_mouse);
  ctui_event_register("terminal", CTUI_RESIZE_EVENT, &ui->root, on_resize);
  ctui_event_register("timer", CTUI_TICK_EVENT, &ui->root, ctui_wm_photo_tick);
  ctui_wm_photo_jobs_init(ui);
  ctui_wm_photo_title_set(ui);

  if (path) {
    ctui_wm_photo_open(ui, path);
  }

  ctui_app_run(&ui->app, screen, 150);

  ctui_wm_appshell_done(&ui->sh);

  ctui_wm_photo_jobs_stop(ui);
  if (ui->have_doc) {
    ctui_wm_photo_doc_free(&ui->doc);
    ctui_wm_photo_pyramid_free(&ui->pyr);
  }

  ctui_wm_photo_images_free(ui);
  ctui_wm_photo_menus_free(&ui->menus);
  ctui_wm_photo_catalog_free(&ui->cat);
  ctui_app_free(&ui->app);
  ctui_screen_free(screen);
  ctui_shutdown();

  return 0;
}
