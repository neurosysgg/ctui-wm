/* ctui-git's readers of git's output, which carries a cloned repo's
 * contents: file names, messages, ref names, diffs. The first byte picks
 * the reader, the rest is its input. */
#include "fuzz.h"

#include "git/parse.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size < 1) {
    return 0;
  }
  int which = data[0] % 5;
  char *buf = malloc(size); /* no NUL at the end: the readers take len */
  memcpy(buf, data + 1, size - 1);
  size_t len = size - 1;
  if (which == 0) {
    size_t at = 0, used;
    CTUI_WM_GIT_COMMIT c = {0};
    while (at < len && (used = ctui_wm_git_log_parse(buf + at, len - at, &c))) {
      FUZZ_CHECK(used <= len - at, "log_parse used %zu of %zu", used,
                 len - at);
      at += used;
      ctui_wm_git_commit_free(&c);
      c = (CTUI_WM_GIT_COMMIT){0};
    }
    ctui_wm_git_commit_free(&c);
  } else if (which == 1) {
    CTUI_WM_GIT_SUMMARY s;
    CTUI_WM_GIT_ENTRY *e = NULL;
    int n = ctui_wm_git_status_parse(buf, len, &s, &e);
    ctui_wm_git_entries_free(e, n);
    ctui_wm_git_status_sum(buf, len, &s);
  } else if (which == 2 || which == 3) {
    CTUI_WM_GIT_REF *refs = NULL;
    int count = 0;
    ctui_wm_git_refs_parse(buf, len, which == 3, &refs, &count);
    ctui_wm_git_refs_free(refs, count);
  } else {
    CTUI_WM_GIT_VIEW v = {0};
    if (ctui_wm_git_view_build(&v, buf, len) == 0) {
      ctui_wm_git_view_patch(&v, buf, len);
    }
    ctui_wm_git_view_free(&v);
    char *s = fuzz_str(data + 1, size - 1);
    const char *p = s;
    char name[256];
    while (ctui_wm_git_ref_next(&p, name, sizeof name)) {
    }
    free(s);
  }
  free(buf);
  return 0;
}
