/* Screenshots without a compositor: the settings, slurp's geometry, which
 * output an area is on (shot.c), and the popup's toolbar, files and
 * commands (plugins/shot/shotview.c) against a tiny PNG in a temp dir. */
#define _DEFAULT_SOURCE

#include "shot.h"
#include "shotview.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* a 1x1 PNG, enough for its header */
static const unsigned char PNG[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00,
    0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x07, 0x80,
    0x00, 0x00, 0x04, 0x38, 0x08, 0x06, 0x00, 0x00, 0x00};

static CTUI_JSON *parse(const char *text) {
  char err[128] = "";
  return ctui_json_parse(text, err, sizeof err);
}

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static void test_capture_side(void) {
  CTUI_WM_SHOT_CFG config;
  setenv("HOME", "/home/u", 1);
  ctui_wm_shot_settings(NULL, &config);
  CTUI_TEST_ASSERT(
      strcmp(config.dir, "/home/u/Pictures/Screenshots") == 0 &&
          config.autosave && strcmp(config.select, "slurp") == 0 &&
          strstr(config.capture, "grim -g \"$GEOMETRY\" \"$FILE\""),
      "defaults: ~/Pictures/Screenshots, autosave, slurp + grim");
  CTUI_JSON *section = parse("{\"dir\":\"~/shots\",\"autosave\":false,"
                             "\"name\":\"s-%Y.png\"}");
  ctui_wm_shot_settings(section, &config);
  char path[4096];

  ctui_wm_shot_path(&config, 0, path, sizeof path);
  CTUI_TEST_ASSERT(!config.autosave &&
                       strcmp(path, "/home/u/shots/s-1970.png") == 0,
                   "dir with ~, a name pattern");
  ctui_json_free(section);

  int x;
  int y;
  int w;
  int h;
  CTUI_TEST_ASSERT(ctui_wm_shot_geometry("2600,40 800x600\n", &x, &y, &w, &h) ==
                           0 &&
                       x == 2600 && h == 600 &&
                       ctui_wm_shot_geometry("", &x, &y, &w, &h) == -1 &&
                       ctui_wm_shot_geometry("1,2 0x5", &x, &y, &w, &h) == -1,
                   "slurp's \"X,Y WxH\"; nothing or empty is no area");

  CTUI_WM_OUTPUT outs[2] = {
      {.name = "DP-1", .width = 2560, .height = 1440, .scale = 1, .y = 50},
      {.name = "HDMI-A-1",
       .width = 2560,
       .height = 1440,
       .scale = 1.5,
       .x = 2560}};
  int left_x;
  int local_y;
  int line_w;
  int line_h;
  CTUI_TEST_ASSERT(ctui_wm_shot_locate(outs, 2, 2600, 40, 800, 600, &left_x,
                                       &local_y, &line_w, &line_h) == 1 &&
                       left_x == 40 && local_y == 40 && line_w == 800,
                   "an area on the second output, made relative to it");
  CTUI_TEST_ASSERT(ctui_wm_shot_locate(outs, 2, 2000, 1400, 1000, 200, &left_x,
                                       &local_y, &line_w, &line_h) == 0 &&
                       local_y == 1350 && line_w == 560 && line_h == 90,
                   "one across outputs: cropped to the first");
  CTUI_TEST_ASSERT(ctui_wm_shot_locate(outs, 2, 10, 10, 5, 5, &left_x, &local_y,
                                       &line_w, &line_h) == -1,
                   "above DP-1 (it starts at y=50): nowhere");
}

static void test_popup(void) {
  char dir[] = "/tmp/ctui-wm-shot-XXXXXX";
  if (!mkdtemp(dir)) {
    CTUI_TEST_ASSERT(0, "a temp dir");
    return;
  }

  char tmp[256];
  char json[512];
  snprintf(tmp, sizeof tmp, "%s/shot.png", dir);
  FILE *file = fopen(tmp, "wb");

  if (file) {
    fwrite(PNG, 1, sizeof PNG, file);
    fclose(file);
  }

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", tmp);
  }

  int w;
  int h;
  CTUI_TEST_ASSERT(ctui_wm_shot_png_size(tmp, &w, &h) == 0 && w == 1920 &&
                       h == 1080 && ctui_wm_shot_png_size("/nope", &w, &h),
                   "the PNG's size from its header");

  snprintf(json, sizeof json,
           "{\"screenshot\":{\"dir\":\"%s/out\",\"name\":\"a.png\","
           "\"autosave\":false}}",
           dir);
  CTUI_JSON *doc = parse(json);
  CTUI_WM_CONFIG config = {.screenshot = ctui_json_get(doc, "screenshot")};
  snprintf(json, sizeof json, "{\"file\":\"%s\"}", tmp);
  CTUI_JSON *settings = parse(json);
  char err[256] = "";
  CTUI_WIDGET *widget =
      ctui_wm_shotview_build(settings, &config, err, sizeof err);

  CTUI_TEST_ASSERT(widget != NULL, "the popup builds on a PNG");
  if (!widget) {
    return;
  }

  CTUI_WM_SHOTVIEW *view = widget->widget_data;
  widget->layout = fill_layout;

  int rows = 4;
  int cols = 60;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET *widgets[] = {widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 3, "1920×1080") &&
          ctui_test_row_contains(screen, 3, "Copy  Save  Save as…  Folder  ✕"),
      "the toolbar on the bottom row: the size, the buttons");
  char cmd[4400];
  int save =
      ctui_wm_shotview_hit(view, 3, view->hits[CTUI_WM_SHOT_SAVE].col0 + 1);
  CTUI_TEST_ASSERT(save == CTUI_WM_SHOT_SAVE &&
                       ctui_wm_shotview_hit(view, 2, 50) == -1,
                   "buttons hit on the toolbar row only");
  char out[512];

  snprintf(out, sizeof out, "%s/out/a.png", dir);
  CTUI_TEST_ASSERT(
      !ctui_wm_shotview_press(view, CTUI_WM_SHOT_SAVE, cmd, sizeof cmd) &&
          access(out, R_OK) == 0 && strcmp(view->saved, out) == 0 &&
          strstr(view->status, "saved a.png"),
      "Save: into the dir, made first");
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 3, "Copy  Delete"),
                   "saved: Delete in Save's place");
  CTUI_TEST_ASSERT(
      ctui_wm_shotview_press(view, CTUI_WM_SHOT_COPY, cmd, sizeof cmd) &&
          strstr(cmd, "\"action\":\"copy\"") && strstr(cmd, "/out/a.png") &&
          view->quit,
      "Copy: the saved file to the supervisor, and close");
  view->quit = 0;

  ctui_wm_shotview_key(view, CTUI_KEY_CHAR, 'a', 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(view->editing && strcmp(view->edit, out) == 0,
                   "a: Save as, starting from the saved path");

  for (int i = 0; i < 5; i++) {
    ctui_wm_shotview_key(view, CTUI_KEY_CHAR, 0x7f, 0, cmd, sizeof cmd);
  }

  const char *more = "b.png";
  for (const char *cur = more; *cur; cur++) {
    ctui_wm_shotview_key(view, CTUI_KEY_CHAR, (uint32_t)*cur, 0, cmd,
                         sizeof cmd);
  }

  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 3, "save as") &&
                       ctui_test_row_contains(screen, 3, "b.png▏"),
                   "the path edited in the toolbar");
  ctui_wm_shotview_key(view, CTUI_KEY_ENTER, 0, 0, cmd, sizeof cmd);
  char moved[512];

  snprintf(moved, sizeof moved, "%s/out/b.png", dir);
  CTUI_TEST_ASSERT(!view->editing && access(moved, R_OK) == 0 &&
                       access(out, F_OK) != 0 &&
                       strcmp(view->saved, moved) == 0,
                   "Enter: saved there, the old copy gone");
  ctui_wm_shotview_key(view, CTUI_KEY_CHAR, 'd', 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(access(moved, F_OK) != 0 && !view->saved[0] &&
                       strstr(view->status, "deleted b.png"),
                   "d: Delete");
  CTUI_TEST_ASSERT(
      ctui_wm_shotview_key(view, CTUI_KEY_ENTER, 0, 0, cmd, sizeof cmd) &&
          strstr(cmd, tmp) && view->quit,
      "Enter unsaved: the capture itself is copied");
  view->quit = 0;
  ctui_wm_shotview_key(view, CTUI_KEY_ESC, 0, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(view->quit, "Esc closes");

  ctui_app_free(&app);
  ctui_screen_free(screen);
  ctui_json_free(settings);
  ctui_json_free(doc);
  char remove_cmd[300];

  snprintf(remove_cmd, sizeof remove_cmd, "rm -rf %s", dir);
  CTUI_TEST_ASSERT(system(remove_cmd) == 0, "cleanup");
}

int main(void) {
  ctui_log_init(E_WRN | E_ERR);
  test_capture_side();
  test_popup();
  ctui_log_shutdown();

  return ctui_test_summary();
}
