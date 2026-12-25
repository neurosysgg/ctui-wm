/* the helpers every ctui-wm widget (and a plugin's) can use from the
 * process it runs in: setups after ctui_app_init(), colour names, word
 * wrap, whether kitty graphics are on (widgets/runtime.h) */

#include "widgets/runtime.h"

#include "base/config.h"

#include <stdio.h>
#include <string.h>

#define CTUI_WM_MAX_SETUPS 64

/* the process's runtime, one object: a widget's builder (a plugin's
 * widget slot too) reaches it with no context to carry it -- the plugin
 * ABI's slots take none */
static struct {
  /* the first unknown colour name since ctui_wm_build() last looked */
  char bad_color[64];
  /* whether this process negotiated kitty graphics (ctui_wm_zone_kitty()) */
  int kitty;
  /* the setups waiting for ctui_app_init() (ctui_wm_after_init()) */
  struct {
    CTUI_WIDGET *widget;
    void (*setup)(CTUI_WIDGET *widget);
  } setups[CTUI_WM_MAX_SETUPS];
  int setup_count;
} g_rt;

int ctui_wm_zone_kitty(void) { return g_rt.kitty; }

void ctui_wm_zone_kitty_set(int on) { g_rt.kitty = on; }

unsigned char ctui_wm_color(const CTUI_JSON *value, unsigned char fallback) {
  if (!value) {
    return fallback;
  }

  const char *name = ctui_json_str(value, NULL);
  unsigned char color;

  if (ctui_wm_color_name(name, &color) == 0) {
    return color;
  }

  if (!g_rt.bad_color[0]) {
    snprintf(g_rt.bad_color, sizeof g_rt.bad_color, "%s",
             name ? name : "(not a string)");
  }

  return fallback;
}

const char *ctui_wm_color_bad(void) { return g_rt.bad_color; }

void ctui_wm_color_bad_clear(void) { g_rt.bad_color[0] = '\0'; }

/* --- setup queue (see ctui_wm_after_init()) --- */

void ctui_wm_after_init(CTUI_WIDGET *widget,
                        void (*setup)(CTUI_WIDGET *widget)) {
  if (g_rt.setup_count == CTUI_WM_MAX_SETUPS) {
    ctui_log(E_ERR, "[CTUI_WM:ZONE] - too many widget setups queued\n");
    return;
  }

  g_rt.setups[g_rt.setup_count].widget = widget;
  g_rt.setups[g_rt.setup_count].setup = setup;
  g_rt.setup_count++;
}

void ctui_wm_widget_setups_run(void) {
  for (int i = 0; i < g_rt.setup_count; i++) {
    g_rt.setups[i].setup(g_rt.setups[i].widget);
  }
}

void ctui_wm_widget_setups_drop(void) { g_rt.setup_count = 0; }

int ctui_wm_wrap(const char **cur_at, int width, const char **line,
                 size_t *len) {
  const char *text = *cur_at;
  *line = text;

  if (!*text) {
    return 0;
  }

  size_t text_len = strcspn(text, "\n");
  size_t take = ctui_utf8_prefix(text, width, NULL);

  if (take >= text_len) {
    take = text_len;
  }

  else {
    /* wrap at the last space that fits, if there is one */
    size_t space_at = take;
    while (space_at > 0 && text[space_at] != ' ') {
      space_at--;
    }

    if (space_at > 0) {
      take = space_at;
    }

    if (take == 0) {
      /* a glyph wider than the whole width: take it anyway, don't spin */
      take = ctui_utf8_cluster(text, (size_t)-1, NULL, NULL);
    }
  }

  *len = take;
  text += take;

  while (*text == ' ') {
    text++;
  }

  if (*text == '\n') {
    text++;
  }

  *cur_at = text;
  return 1;
}
