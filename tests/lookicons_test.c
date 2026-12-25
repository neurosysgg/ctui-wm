/* A theme's icon in a look (widgets/lookicons.c): ctui's icon hook scales
 * a small one up by whole factors into ctui-wm's runtime dir, or takes
 * its bigger sibling. The look itself is tested in ctui (look_test). */
/* setenv(), mkdtemp() are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "look/drawn.h"
#include "look/icon.h"
#include "look/png.h"
#include "widgets/lookicons.h"
#include "xdg/icons.h"

#include "ctui.h"
#include "ctui_test.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int pngs(const char *dir) {
  DIR *folder = opendir(dir);
  int count = 0;

  for (struct dirent *entry; folder && (entry = readdir(folder));) {
    count += strstr(entry->d_name, ".png") != NULL;
  }

  if (folder) {
    closedir(folder);
  }

  return count;
}

static void test_icon_upscale(void) {
  char root[] = "/tmp/look_icon.XXXXXX";
  if (!mkdtemp(root)) {
    return;
  }

  setenv("XDG_RUNTIME_DIR", root, 1);
  char src[256];
  char dir[256];

  snprintf(src, sizeof src, "%s/i.png", root);
  snprintf(dir, sizeof dir, "%s/ctui-wm", root);
  unsigned char px[16 * 16 * 4];

  for (int i = 0; i < 256; i++) {
    px[i * 4] = (unsigned char)i;
    px[i * 4 + 1] = px[i * 4 + 2] = 0;
    px[i * 4 + 3] = 255;
  }

  ctui_look_png_write(src, px, 16, 16);
  ctui_icon_enable(1);
  ctui_drawn_cell(18, 40);
  CTUI_TEST_ASSERT(ctui_icon_id(src) != 0 && pngs(dir) == 0,
                   "no look: placed as it is");
  ctui_icon_reset();
  CTUI_LOOK look;
  ctui_look_builtin("win95", &look);
  ctui_wm_lookicons_set(&look);
  CTUI_TEST_ASSERT(ctui_icon_id(src) != 0 && pngs(dir) == 1,
                   "in a look: a copy at the cells' px");
  DIR *folder = opendir(dir);
  char made[512] = "";

  for (struct dirent *entry; folder && (entry = readdir(folder));) {
    if (entry->d_name[0] != '.') {
      snprintf(made, sizeof made, "%s/%s", dir, entry->d_name);
    }
  }

  if (folder) {
    closedir(folder);
  }

  unsigned char *got = NULL;
  int w = 0;
  int h = 0;

  CTUI_TEST_ASSERT(ctui_look_png_load(made, &got, &w, &h) == 0 && w == 36 &&
                       h == 40 && got[(4 * 36 + 2) * 4 + 3] == 255 &&
                       got[(4 * 36 + 2) * 4] == 0 &&
                       got[(4 * 36 + 4) * 4] == 1 &&
                       got[(4 * 36 + 5) * 4] == 1 && got[3] == 0,
                   "... 36x40: the 16 px icon at 2x, centred (%dx%d)", w, h);
  free(got);
  /* a bigger sibling: taken where it fills more of the cells */
  char big[256];
  unsigned char bpx[24 * 24 * 4];

  memset(bpx, 255, sizeof bpx);
  ctui_wm_icons_big_path(src, 16, big, sizeof big);
  ctui_look_png_write(big, bpx, 24, 24);
  ctui_icon_reset();
  CTUI_TEST_ASSERT(ctui_icon_id(src) != 0 && pngs(dir) == 1,
                   "36x40 with a 24 px sibling: still the 16 px one at 2x");
  ctui_icon_reset();
  ctui_drawn_cell(14, 30);
  unlink(made);
  CTUI_TEST_ASSERT(ctui_icon_id(src) != 0 && pngs(dir) == 1,
                   "2 cells of 14x30: a copy made");
  folder = opendir(dir);

  for (struct dirent *entry; folder && (entry = readdir(folder));) {
    if (entry->d_name[0] != '.') {
      snprintf(made, sizeof made, "%s/%s", dir, entry->d_name);
    }
  }

  if (folder) {
    closedir(folder);
  }

  got = NULL;
  CTUI_TEST_ASSERT(
      ctui_look_png_load(made, &got, &w, &h) == 0 && w == 28 && h == 30 &&
          got[(3 * 28 + 2) * 4 + 3] == 255 && got[(3 * 28 + 2) * 4] == 255 &&
          got[(3 * 28 + 1) * 4 + 3] == 0 && got[(2 * 28 + 2) * 4 + 3] == 0 &&
          got[(26 * 28 + 25) * 4 + 3] == 255,
      "... 28x30: the 24 px sibling at 1x, centred (%dx%d)", w, h);
  free(got);
  unlink(big);
  ctui_icon_reset();
  ctui_wm_lookicons_set(NULL);
  ctui_icon_enable(0);
  ctui_drawn_cell(0, 0);
  unlink(made);
  unlink(src);
  rmdir(dir);
  rmdir(root);
}

int main(void) {
  ctui_log_init(0);
  test_icon_upscale();
  return ctui_test_summary();
}
