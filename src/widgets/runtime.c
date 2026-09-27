/* the helpers every ctui-wm widget (and a plugin's) can use from the
 * process it runs in: setups after ctui_app_init(), colour names, word
 * wrap, whether kitty graphics are on (widgets/runtime.h) */

#include "widgets/runtime.h"

#include "base/config.h"

#include <stdio.h>
#include <string.h>

/* the first unknown colour name since ctui_wm_build() last looked */
static char g_bad_color[64];

/* whether this process negotiated kitty graphics (ctui_wm_zone_kitty()) */
static int g_kitty;

int ctui_wm_zone_kitty(void) { return g_kitty; }

void ctui_wm_zone_kitty_set(int on) { g_kitty = on; }

unsigned char ctui_wm_color(const CTUI_WM_JSON *v, unsigned char fallback) {
  if (!v) {
    return fallback;
  }
  const char *name = ctui_wm_json_str(v, NULL);
  unsigned char color;
  if (ctui_wm_color_name(name, &color) == 0) {
    return color;
  }
  if (!g_bad_color[0]) {
    snprintf(g_bad_color, sizeof g_bad_color, "%s",
             name ? name : "(not a string)");
  }
  return fallback;
}

const char *ctui_wm_color_bad(void) { return g_bad_color; }

void ctui_wm_color_bad_clear(void) { g_bad_color[0] = '\0'; }

/* --- setup queue (see ctui_wm_after_init()) --- */

#define CTUI_WM_MAX_SETUPS 64
static struct {
  CTUI_WIDGET *widget;
  void (*setup)(CTUI_WIDGET *widget);
} g_setups[CTUI_WM_MAX_SETUPS];
static int g_setup_count = 0;

void ctui_wm_after_init(CTUI_WIDGET *widget,
                        void (*setup)(CTUI_WIDGET *widget)) {
  if (g_setup_count == CTUI_WM_MAX_SETUPS) {
    ctui_log(E_ERR, "[CTUI_WM:ZONE] - too many widget setups queued\n");
    return;
  }
  g_setups[g_setup_count].widget = widget;
  g_setups[g_setup_count].setup = setup;
  g_setup_count++;
}

void ctui_wm_widget_setups_run(void) {
  for (int i = 0; i < g_setup_count; i++) {
    g_setups[i].setup(g_setups[i].widget);
  }
}

void ctui_wm_widget_setups_drop(void) { g_setup_count = 0; }

int ctui_wm_wrap(const char **p, int width, const char **line, size_t *len) {
  const char *s = *p;
  *line = s;
  if (!*s) {
    return 0;
  }
  size_t eol = strcspn(s, "\n");
  size_t take = ctui_utf8_prefix(s, width, NULL);
  if (take >= eol) {
    take = eol;
  } else {
    /* wrap at the last space that fits, if there is one */
    size_t sp = take;
    while (sp > 0 && s[sp] != ' ') {
      sp--;
    }
    if (sp > 0) {
      take = sp;
    }
    if (take == 0) {
      /* a glyph wider than the whole width: take it anyway, don't spin */
      uint32_t cp;
      take = (size_t)ctui_utf8_decode(s, &cp);
    }
  }
  *len = take;
  s += take;
  while (*s == ' ') {
    s++;
  }
  if (*s == '\n') {
    s++;
  }
  *p = s;
  return 1;
}
