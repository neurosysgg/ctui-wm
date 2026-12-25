/* PNG files (icon themes', apps' pixmaps: ctui's look/png_read.c) decoded; a
 * decoded image's size is what its header said */
#include "fuzz.h"

#include "look/png.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  unsigned char *rgba = NULL;
  int w = 0;
  int h = 0;

  if (ctui_look_png_decode(data, size, &rgba, &w, &h) == 0) {
    FUZZ_CHECK(rgba && w > 0 && h > 0 && w <= CTUI_LOOK_PNG_MAX_SIDE &&
                   h <= CTUI_LOOK_PNG_MAX_SIDE &&
                   (long)w * h <= CTUI_LOOK_PNG_MAX_AREA,
               "decoded %dx%d", w, h);
    /* every pixel written: reading them all is in bounds */
    unsigned sum = 0;

    for (size_t i = 0; i < (size_t)w * (size_t)h * 4; i++) {
      sum += rgba[i];
    }

    (void)sum;
  }

  else {
    FUZZ_CHECK(!rgba, "refused, but an image came back");
  }

  free(rgba);
  return 0;
}
