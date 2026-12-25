/* Icons: the PNG writer and the pixmap cache (icons.c), and the tray,
 * window list and tasks widgets drawing an icon (kitty placeholder cells,
 * widgets/icon.c) where there's one, text where there isn't or icons are
 * off. Name lookups: tests/icontheme_test.c; SVG conversion (rsvg-convert)
 * is checked live (see HISTORY.md), not here. */
/* mkdtemp() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "look/icon.h"
#include "look/png.h"
#include "widgets/traybar.h"
#include "widgets/winlist.h"
#include "xdg/icons.h"

#include "ctui.h"
#include "ctui_test.h"

#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static CTUI_SCREEN *render(void *data,
                           void (*fn)(CTUI_WIDGET *, CTUI_COMPOSITOR *),
                           int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget = ctui_widget_make(0, 0, 0, 0, data, fn, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);

  return screen;
}

static CTUI_JSON *parse(const char *text) {
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(text, err, sizeof err);

  CTUI_TEST_ASSERT(msg != NULL, "test JSON parses");
  return msg;
}

/* the image id a cell shows, 0 if it's no placeholder */
static unsigned int icon_at(const CTUI_SCREEN *screen, int row, int col) {
  const CTUI_CELL *cell = &screen->cells[row * screen->cols + col];
  if (cell->ch != CTUI_GFX_KITTY_PLACEHOLDER ||
      cell->color_mode != CTUI_COLOR_MODE_RGB_FG) {
    return 0;
  }

  return (unsigned int)cell->fg_r << 16 | (unsigned int)cell->fg_g << 8 |
         cell->fg_b;
}

static uint32_t be32(const unsigned char *bytes) {
  return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 |
         (uint32_t)bytes[2] << 8 | bytes[3];
}

static uint32_t crc32_of(const unsigned char *bytes, size_t len) {
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; i++) {
    crc ^= bytes[i];
    for (int k = 0; k < 8; k++) {
      crc = crc & 1 ? 0xEDB88320u ^ (crc >> 1) : crc >> 1;
    }
  }

  return ~crc;
}

/* walks the chunks: 1 if every CRC holds and it's IHDR ... IEND */
static int png_ok(const unsigned char *png, size_t len, int *w, int *h) {
  if (len < 8 || memcmp(png, "\x89PNG\r\n\x1a\n", 8) != 0) {
    return 0;
  }

  size_t at = 8;
  int first = 1;
  int ended = 0;

  while (at + 12 <= len && !ended) {
    uint32_t chunk_len = be32(png + at);
    const unsigned char *type = png + at + 4;

    if (at + 12 + chunk_len > len ||
        crc32_of(type, chunk_len + 4) != be32(type + 4 + chunk_len)) {
      return 0;
    }

    if (first) {
      if (memcmp(type, "IHDR", 4) != 0 || chunk_len != 13 || type[12] != 8 ||
          type[13] != 6) {
        return 0;
      }

      *w = (int)be32(type + 4);
      *h = (int)be32(type + 8);
      first = 0;
    }

    if (memcmp(type, "IDAT", 4) == 0 && (type[4] & 0x0F) != 8) {
      return 0; /* not a zlib/deflate stream */
    }

    ended = memcmp(type, "IEND", 4) == 0;
    at += 12 + chunk_len;
  }

  return ended && at == len;
}

/* a stand-in filter: the icon's top-left pixel over the whole size */
static void corner_filter(const unsigned char *src, int w, int h,
                          unsigned char *out, int size, void *arg) {
  (void)w, (void)h, (void)arg;
  for (int i = 0; i < size * size; i++) {
    memcpy(out + i * 4, src, 4);
  }
}

static void test_filtered(const char *dir) {
  CTUI_WM_ICONS icons;
  char cache[256];
  char hand[256];
  char src[300];
  char mine[300];

  snprintf(cache, sizeof cache, "%s/fcache", dir);
  snprintf(hand, sizeof hand, "%s/hand", dir);
  mkdir(hand, 0700);
  ctui_wm_icons_init(&icons, cache);
  unsigned char px[20 * 20 * 4];

  for (size_t i = 0; i < sizeof px; i++) {
    px[i] = (unsigned char)(200 - i % 7);
  }

  snprintf(src, sizeof src, "%s/app.png", dir);
  ctui_look_png_write(src, px, 20, 20);
  CTUI_TEST_ASSERT(ctui_wm_icons_filtered(&icons, src, "app") == src &&
                       !ctui_wm_icons_filtered(&icons, NULL, "app"),
                   "no filter: the path itself");
  CTUI_WM_ICONS_FILTER filter = {.fn = corner_filter, .size = 16, .key = 42};

  snprintf(filter.overrides, sizeof filter.overrides, "%s", hand);
  ctui_wm_icons_set_filter(&icons, &filter);
  const char *got = ctui_wm_icons_filtered(&icons, src, "app");
  unsigned char *back = NULL;
  int w = 0;
  int h = 0;
  char *kept = strdup(got ? got : "");

  CTUI_TEST_ASSERT(got && strstr(got, "/flt-") &&
                       ctui_look_png_load(got, &back, &w, &h) == 0 && w == 16 &&
                       h == 16 && back[15 * 16 * 4 + 60] == px[0],
                   "a filter: its output as a PNG in the cache");
  free(back);
  char big[400];

  back = NULL;
  CTUI_TEST_ASSERT(ctui_wm_icons_big_path(kept, 16, big, sizeof big) == 24 &&
                       strstr(big, "@24.png") &&
                       ctui_look_png_load(big, &back, &w, &h) == 0 && w == 24 &&
                       h == 24 && back[23 * 24 * 4 + 92] == px[0],
                   "... and half again as big beside it (%s)", big);
  free(back);
  unlink(big);
  char tiny[8];
  CTUI_TEST_ASSERT(
      !ctui_wm_icons_big_path("/x/icon.svg", 16, big, sizeof big) &&
          !ctui_wm_icons_big_path(kept, 16, tiny, sizeof tiny),
      "no sibling for another kind of file or without room");
  int count = icons.count;

  got = ctui_wm_icons_filtered(&icons, src, "app");
  CTUI_TEST_ASSERT(got && strcmp(got, kept) == 0 && icons.count == count &&
                       access(big, F_OK) != 0,
                   "asked again: the same file, not filtered twice");
  CTUI_WM_ICONS again;
  ctui_wm_icons_init(&again, cache);
  ctui_wm_icons_set_filter(&again, &filter);
  got = ctui_wm_icons_filtered(&again, src, "app");
  CTUI_TEST_ASSERT(got && strcmp(got, kept) == 0 && access(big, F_OK) == 0,
                   "a cache from before the siblings: the missing one made");
  ctui_wm_icons_free(&again);
  filter.key = 43;
  ctui_wm_icons_set_filter(&icons, &filter);
  got = ctui_wm_icons_filtered(&icons, src, "app");
  CTUI_TEST_ASSERT(got && strstr(got, "/flt-") && strcmp(got, kept) != 0,
                   "another filter: another file");
  snprintf(mine, sizeof mine, "%s/app.png", hand);
  ctui_look_png_write(mine, px, 20, 20);
  got = ctui_wm_icons_filtered(&icons, src, "app");
  CTUI_TEST_ASSERT(got && strstr(got, "/flt-"),
                   "a hand-made icon added later: the cached answer stays "
                   "(the next start sees it)");
  filter.key = 44;
  ctui_wm_icons_set_filter(&icons, &filter);
  got = ctui_wm_icons_filtered(&icons, src, "app");
  const char *other = ctui_wm_icons_filtered(&icons, src, "../app");
  CTUI_TEST_ASSERT(got && strcmp(got, mine) == 0 && other &&
                       strstr(other, "/flt-"),
                   "a hand-made one wins; a name with a path in it isn't "
                   "looked for");
  char missing[300];

  snprintf(missing, sizeof missing, "%s/nothing.png", dir);
  CTUI_TEST_ASSERT(ctui_wm_icons_filtered(&icons, missing, NULL) == missing,
                   "a file that can't be read: the path as it is");
  ctui_wm_icons_free(&icons);
  free(kept);
  unlink(mine);
  unlink(src);
  rmdir(hand);
  char cmd[512];

  snprintf(cmd, sizeof cmd, "rm -rf '%s'", cache);
  CTUI_TEST_ASSERT(system(cmd) == 0, "cleaned up");
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- PNG and the pixmap cache --- */
  char dir[] = "/tmp/ctui-wm-icons-test.XXXXXX";
  CTUI_TEST_ASSERT(mkdtemp(dir) != NULL, "a scratch cache dir");
  unsigned char rgba[3 * 2 * 4];

  for (size_t i = 0; i < sizeof rgba; i++) {
    rgba[i] = (unsigned char)(i * 37);
  }

  CTUI_WM_ICONS icons;
  char cache[256];

  snprintf(cache, sizeof cache, "%s/icons", dir);
  ctui_wm_icons_init(&icons, cache);
  const char *path = ctui_wm_icons_pixmap(&icons, rgba, 3, 2);
  CTUI_TEST_ASSERT(path && strncmp(path, cache, strlen(cache)) == 0 &&
                       strstr(path, "/px-") && icons.count == 1,
                   "a pixmap becomes a PNG in the cache, named by its hash");
  char *first = strdup(path ? path : "");
  FILE *file = fopen(first, "rb");
  unsigned char png[4096];
  size_t len = file ? fread(png, 1, sizeof png, file) : 0;

  if (file) {
    fclose(file);
  }

  int w = 0;
  int h = 0;

  CTUI_TEST_ASSERT(png_ok(png, len, &w, &h) && w == 3 && h == 2,
                   "... a well-formed 3x2 RGBA PNG: IHDR, zlib IDAT, IEND, "
                   "every CRC right");
  path = ctui_wm_icons_pixmap(&icons, rgba, 3, 2);
  CTUI_TEST_ASSERT(path && strcmp(path, first) == 0 && icons.count == 1,
                   "the same pixels: the same file, not written twice");
  rgba[0] ^= 1;
  path = ctui_wm_icons_pixmap(&icons, rgba, 3, 2);
  CTUI_TEST_ASSERT(path && strcmp(path, first) != 0 && icons.count == 2,
                   "other pixels: another file");
  CTUI_TEST_ASSERT(ctui_wm_icons_pixmap(&icons, rgba, 0, 2) == NULL &&
                       ctui_wm_icons_name(&icons, "", NULL) == NULL,
                   "no size, no name: nothing");
  CTUI_TEST_ASSERT(ctui_look_png_write("/nonexistent/dir/x.png", rgba, 3, 2) ==
                       -1,
                   "an unwritable path fails");
  CTUI_TEST_ASSERT(ctui_wm_icons_idle(&icons), "no lookup waiting: idle");
  const char *copy = ctui_wm_icons_png(&icons, png, len);
  FILE *copy_file = copy ? fopen(copy, "rb") : NULL;
  unsigned char back[4096];
  size_t back_len = copy_file ? fread(back, 1, sizeof back, copy_file) : 0;

  if (copy_file) {
    fclose(copy_file);
  }

  CTUI_TEST_ASSERT(copy && strstr(copy, "/png-") && back_len == len &&
                       memcmp(back, png, len) == 0,
                   "PNG bytes (icon-data) are written as they are");
  CTUI_TEST_ASSERT(!ctui_wm_icons_png(&icons, rgba, sizeof rgba),
                   "bytes that aren't a PNG: nothing");

  /* an app id is a window's say: never a path to some file */
  (void)ctui_wm_icons_app(&icons, first, "");
  for (int round = 0; round < 250 && !ctui_wm_icons_idle(&icons); round++) {
    struct pollfd poll_fd;
    int total = ctui_wm_icons_prepare(&icons, &poll_fd, 1);

    if (total && poll(&poll_fd, 1, 20) > 0) {
      ctui_wm_icons_dispatch(&icons, &poll_fd, total);
    }
  }

  const char *found = ctui_wm_icons_app(&icons, first, "");
  CTUI_TEST_ASSERT(ctui_wm_icons_idle(&icons) && !found,
                   "an app id that's a path (%s) finds no icon (%s)", first,
                   found ? found : "none");
  ctui_wm_icons_free(&icons);
  test_filtered(dir);
  free(first);
  char cmd[512];

  snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
  CTUI_TEST_ASSERT(system(cmd) == 0, "scratch dir removed");

  /* --- ids --- */
  CTUI_TEST_ASSERT(ctui_icon_id("/a.png") == 0,
                   "icons off (not kitty): no ids");
  ctui_icon_enable(1);
  unsigned int a = ctui_icon_id("/a.png");
  unsigned int b = ctui_icon_id("/b.png");
  CTUI_TEST_ASSERT(a == 1 && b == 2 && ctui_icon_id("/a.png") == 1 &&
                       ctui_icon_id("") == 0 && ctui_icon_id(NULL) == 0,
                   "a path gets an id once; none for no path");

  /* --- the tray --- */
  CTUI_JSON *msg = parse(
      "{\"tray\":[{\"key\":\"k1\",\"id\":\"fw\",\"title\":\"Firewall\","
      "\"icon_path\":\"/a.png\",\"status\":\"Active\"},"
      "{\"key\":\"k2\",\"id\":\"vpn\",\"title\":\"Mullvad\",\"icon_path\":\"\","
      "\"status\":\"Active\"},"
      "{\"key\":\"k3\",\"id\":\"mic\",\"title\":\"Mic\","
      "\"icon_path\":\"/b.png\",\"status\":\"Active\"}]}");
  CTUI_WM_TRAYBAR traybar = ctui_wm_traybar_make();
  CTUI_TEST_ASSERT(ctui_wm_traybar_load(&traybar, msg),
                   "tray takes the snapshot");
  CTUI_SCREEN *screen = render(&traybar, ctui_wm_traybar_render, 1, 30);

  CTUI_TEST_ASSERT(icon_at(screen, 0, 0) == a && icon_at(screen, 0, 1) == a &&
                       ctui_test_row_contains(screen, 0, " Mullvad ") &&
                       icon_at(screen, 0, 11) == b &&
                       icon_at(screen, 0, 12) == b,
                   "tray: an icon (two cells) where there's one, the label "
                   "where there isn't");
  ctui_screen_free(screen);
  char out[512];

  CTUI_TEST_ASSERT(ctui_wm_traybar_click(&traybar, 1, CTUI_MOUSE_PRESS, 0, out,
                                         sizeof out) &&
                       strstr(out, "\"key\":\"k1\"") &&
                       ctui_wm_traybar_click(&traybar, 12, CTUI_MOUSE_PRESS, 0,
                                             out, sizeof out) &&
                       strstr(out, "\"key\":\"k3\""),
                   "... and the icons are click targets");
  traybar.icons = 0;
  screen = render(&traybar, ctui_wm_traybar_render, 1, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Firewall Mullvad Mic"),
                   "\"icons\": false: labels only");
  ctui_screen_free(screen);
  ctui_wm_traybar_clear(&traybar);
  ctui_json_free(msg);

  /* --- windows --- */
  msg = parse("{\"windows\":[{\"id\":\"w1\",\"caption\":\"nvim .\","
              "\"class\":\"kitty\",\"app\":\"kitty\",\"output\":\"DP-1\","
              "\"icon_path\":\"/a.png\",\"desktops\":[],\"minimized\":false},"
              "{\"id\":\"w2\",\"caption\":\"Video\",\"class\":\"zen\","
              "\"app\":\"zen\",\"output\":\"DP-1\",\"icon_path\":\"\","
              "\"desktops\":[],\"minimized\":false}],"
              "\"active\":\"w1\",\"desktop\":\"d1\"}");
  CTUI_WM_WINLIST winlist = ctui_wm_winlist_make(0);

  CTUI_TEST_ASSERT(ctui_wm_winlist_load(&winlist, msg),
                   "list takes the snapshot");
  screen = render(&winlist, ctui_wm_winlist_render, 3, 20);
  CTUI_TEST_ASSERT(icon_at(screen, 1, 0) == a && icon_at(screen, 1, 1) == a &&
                       ctui_test_row_contains(screen, 1, " nvim .") &&
                       screen->cells[1 * 20 + 3].ch == 'n' &&
                       screen->cells[2 * 20 + 3].ch == 'V' &&
                       icon_at(screen, 2, 0) == 0,
                   "window list: the icon in front, captions aligned even "
                   "without one");
  CTUI_TEST_ASSERT(screen->cells[1 * 20 + 0].bg == winlist.active_bg &&
                       screen->cells[1 * 20 + 19].bg == winlist.active_bg,
                   "... the active row's highlight runs under its icon too");
  ctui_screen_free(screen);

  CTUI_WM_WINLIST row = ctui_wm_winlist_make(1);
  ctui_wm_winlist_load(&row, msg);
  screen = render(&row, ctui_wm_winlist_render, 1, 30);
  CTUI_TEST_ASSERT(icon_at(screen, 0, 1) == a && icon_at(screen, 0, 2) == a &&
                       ctui_test_row_contains(screen, 0, " nvim .  ") &&
                       ctui_test_row_contains(screen, 0, " Video "),
                   "tasks: \" [icon] caption \" per window");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_winlist_click(&row, 0, 1, 0, out, sizeof out) &&
                       strstr(out, "w1"),
                   "... the icon is part of its window's hit box");
  row.icon_only = 1;
  screen = render(&row, ctui_wm_winlist_render, 1, 30);
  CTUI_TEST_ASSERT(icon_at(screen, 0, 1) == a &&
                       !ctui_test_row_contains(screen, 0, "nvim") &&
                       ctui_test_row_contains(screen, 0, " zen "),
                   "\"label\": \"icon\": the icon alone, the class where "
                   "there's no icon");
  ctui_screen_free(screen);

  ctui_wm_winlist_clear(&winlist);
  ctui_wm_winlist_clear(&row);
  ctui_json_free(msg);
  /* M11: an animating tray icon, a new file per frame */
  ctui_icon_reset();
  unsigned int keep = ctui_icon_id("/keep.png");
  unsigned int max_id = 0;
  char frame[64];

  for (int i = 0; i < 3 * CTUI_ICON_MAX; i++) {
    snprintf(frame, sizeof frame, "/frame-%d.png", i);
    unsigned int id = ctui_icon_id(frame);

    max_id = id > max_id ? id : max_id;
    if (i % 16 == 0) {
      ctui_icon_id("/keep.png"); /* still on screen */
    }
  }

  CTUI_TEST_ASSERT(
      max_id == CTUI_ICON_MAX && ctui_icon_id("/keep.png") == keep &&
          ctui_icon_id(frame) != 0,
      "ids stay within %d, an icon still in use keeps its id", CTUI_ICON_MAX);
  snprintf(frame, sizeof frame, "/frame-%d.png", 0);
  unsigned int again = ctui_icon_id(frame);

  CTUI_TEST_ASSERT(again >= 1 && again <= CTUI_ICON_MAX && again != keep,
                   "a path whose id went elsewhere gets one again");
  ctui_icon_reset();
  return ctui_test_summary();
}
