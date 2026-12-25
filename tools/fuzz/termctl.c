/* ctui-term's control verbs (apps/term/termctl.c): what `ctui-wm ctl` and
 * the term/ctl node send, a line at a time, run against a mux of a few
 * tabs, groups and splits; after each line the model must still hold
 * together (a pane in every tab, its focus among its panes, the active
 * tab there) and `ls` give JSON that parses. */
#include "fuzz.h"

#include "term/termctl.h"
#include "term/termmux.h"

#include "ctui.h"

static int fake_spawn(void *ctx, CTUI_WM_TERM_PANE *pane) {
  (void)ctx;
  /* now and then a shell that won't start: the pane goes again */
  return pane->id % 7 == 0 ? -1 : 0;
}

static int fake_ask(void *ctx, const char *what) {
  (void)ctx;
  return what[0] == 'r' ? 0 : -1;
}

static void check(CTUI_WM_TERM_MUX *mux) {
  FUZZ_CHECK(mux->tab_count == 0
                 ? mux->active == -1
                 : mux->active >= 0 && mux->active < mux->tab_count,
             "the active tab in range");
  for (int i = 0; i < mux->tab_count; i++) {
    CTUI_WM_TERM_TAB *tab = mux->tabs[i];
    FUZZ_CHECK(tab->root && !tab->root->up, "a tab has a root");
    FUZZ_CHECK(ctui_wm_term_mux_panes(tab, NULL, 0) >= 1, "a tab has a pane");
    CTUI_WM_TERM_TAB *in = NULL;

    FUZZ_CHECK(ctui_wm_term_mux_pane(mux, tab->focus, &in) && in == tab,
               "a tab's focus is one of its panes");
  }

  CTUI_WM_MUX view;
  CTUI_BUF script_text = {0};

  ctui_wm_term_mux_view(mux, &view);
  ctui_wm_mux_summary(&view, &script_text);
  ctui_wm_mux_free(&view);
  char err[128];
  CTUI_JSON *json = ctui_json_parse(script_text.s, err, sizeof err);

  FUZZ_CHECK(json, "ls is JSON: %s", err);
  ctui_json_free(json);
  free(script_text.s);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static int quiet;
  if (!quiet) {
    ctui_log_init(0);
    quiet = 1;
  }

  CTUI_WM_TERM_MUX mux;
  ctui_wm_term_mux_init(&mux, NULL);
  ctui_wm_term_mux_new_tab(&mux, "/a");
  CTUI_WM_TERM_PANE *pane = ctui_wm_term_mux_new_tab(&mux, NULL);

  ctui_wm_term_mux_split(&mux, pane->id, CTUI_WM_TERM_SIDE, 0.5);
  ctui_wm_term_mux_group_left(&mux);
  ctui_wm_term_mux_new_tab(&mux, "/c");
  CTUI_WM_TERM_CTL ctl = {
      .spawn = fake_spawn, .ask = fake_ask, .area = {0, 0, 80, 24}};
  /* a line at a time, as the socket takes them */
  size_t at = 0;

  for (int lines = 0; at < size && lines < 64; lines++) {
    size_t end = at;
    while (end < size && data[end] != '\n') {
      end++;
    }

    char *line = malloc(end - at + 1);
    memcpy(line, data + at, end - at);
    line[end - at] = '\0';

    if (!memchr(line, '\0', end - at)) {
      CTUI_BUF reply = {0};
      int rc = ctui_wm_term_ctl(&mux, line, &ctl, &reply);

      FUZZ_CHECK(rc >= 0 && rc <= 2 && reply.s, "a reply for every line");
      free(reply.s);
      check(&mux);
    }

    free(line);
    at = end + 1;
  }

  ctui_wm_term_mux_free(&mux);
  return 0;
}
