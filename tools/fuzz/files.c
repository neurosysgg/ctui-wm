/* ctui-files' readers of what other apps hand it: the clipboard (gnome's
 * and a URI list, written back in every format), drag and drop's base64,
 * bookmark URLs, the file chooser's filters. Parts: selector, input,
 * globs2 (the filters' MIME globs file). */
#include "fuzz.h"

#include "files/chooser.h"
#include "files/dnd.h"
#include "files/ops.h"
#include "files/places.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  char *part[3];
  fuzz_split(data, size, part, 3);
  int which = part[0][0] & 3;
  const char *in = part[1];

  if (which == 0 || which == 1) {
    CTUI_WM_FILES_CLIP clip = {0};
    if (ctui_wm_files_clip_parse(&clip, in, which) == 0) {
      free(ctui_wm_files_clip_gnome(&clip));
      char *uris = ctui_wm_files_clip_uris(&clip);
      CTUI_WM_FILES_CLIP back = {0};

      FUZZ_CHECK(uris && ctui_wm_files_clip_parse(&back, uris, 0) == 0 &&
                     back.count == clip.count,
                 "the URI list we write doesn't read back: %d paths -> %d",
                 clip.count, back.count);
      for (int i = 0; i < clip.count; i++) {
        FUZZ_CHECK(!strcmp(clip.paths[i], back.paths[i]),
                   "path %d came back different: \"%s\" -> \"%s\"", i,
                   clip.paths[i], back.paths[i]);
      }

      ctui_wm_files_clip_free(&back);
      free(uris);
      free(ctui_wm_files_clip_text(&clip));
    }

    ctui_wm_files_clip_free(&clip);
  }

  else if (which == 2) {
    size_t len = strlen(in);
    char *out = malloc(len / 4 * 3 + 4);
    size_t decoded_len = ctui_wm_files_b64_decode(in, len, out);

    FUZZ_CHECK(decoded_len <= len / 4 * 3 + 3, "b64 wrote %zu bytes for %zu",
               decoded_len, len);
    free(out);
    char *url = strdup(in);

    ctui_wm_files_url_decode(url);
    free(url);
  }

  else {
    CTUI_WM_FILES_FILTER filter = {0};
    if (ctui_wm_files_filter_parse(&filter, in, part[2]) == 0) {
      ctui_wm_files_filter_match(&filter, "Report.PDF");
      ctui_wm_files_filter_match(&filter, part[2]);
    }

    ctui_wm_files_filter_free(&filter);
  }

  fuzz_free(part, 3);
  return 0;
}
