/* layout.c: the zone layout editor's handles, moves and the write-back
 * into the config's text. */
#include "layout.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdlib.h>
#include <string.h>

/* a DP-1 like the author's: a bar on top, a dock below, a widget column
 * and the main terminal between them, 10-12 px apart */
static const char *CONFIG =
    "{\n"
    "  // the widgets monitor\n"
    "  \"screens\": {\n"
    "    \"DP-1\": {\n"
    "      \"zones\": {\n"
    "        \"topbar\": { \"rect\": { \"edge\": \"top\", \"height\": \"28px\" },\n"
    "                    \"content\": { \"widget\": \"clock\" } },\n"
    "        \"dock\": { \"rect\": { \"edge\": \"bottom\", \"height\": 28 },\n"
    "                  \"content\": { \"widget\": \"clock\" } },\n"
    "        /* the column */\n"
    "        \"widgets\": { \"rect\": { \"x\": \"10px\", \"y\": \"40\", \"w\": \"415px\", \"h\": \"1360px\" },\n"
    "                     \"content\": { \"widget\": \"clock\" } },\n"
    "        \"main\": { \"rect\": { \"x\": \"17%\", \"y\": \"40px\", \"w\": \"2115px\", \"h\": \"1360px\" }, // keep\n"
    "                  \"content\": { \"widget\": \"clock\" } },\n"
    "      },\n"
    "      \"backdrop\": {},\n"
    "    },\n"
    "  },\n"
    "}\n";

static int find_zone(const CTUI_WM_LZONE *z, int count, const char *name) {
  for (int i = 0; i < count; i++) {
    if (strcmp(z[i].name, name) == 0) {
      return i;
    }
  }

  return -1;
}

/* the handle zone's side belongs to */
static const CTUI_WM_LHANDLE *handle_of(const CTUI_WM_LHANDLE *h, int new_h,
                                        int zone, CTUI_WM_LSIDE side) {
  for (int i = 0; i < new_h; i++) {
    for (int member_at = 0; member_at < h[i].count; member_at++) {
      if (h[i].m[member_at].zone == zone && h[i].m[member_at].side == side) {
        return &h[i];
      }
    }
  }

  return NULL;
}

int main(void) {
  ctui_log_init(E_ALL);
  char err[512] = "";
  CTUI_WM_CONFIG *config =
      ctui_wm_config_parse(CONFIG, "test", err, sizeof err);

  CTUI_TEST_ASSERT(config != NULL, "the fixture parses (%s)",
                   config ? "" : err);
  if (!config) {
    return ctui_test_summary();
  }

  CTUI_WM_LZONE z[16];
  int total = ctui_wm_layout_zones(config, "DP-1", 2560, 1440, z, 16);
  CTUI_TEST_ASSERT(total == 4, "four zones, the backdrop left out (%d)", total);
  int top = find_zone(z, total, "topbar");
  int dock = find_zone(z, total, "dock");
  int col = find_zone(z, total, "widgets");
  int main = find_zone(z, total, "main");

  CTUI_TEST_ASSERT(z[main].x == 435 && z[main].y == 40 && z[main].w == 2115,
                   "17%% of 2560 resolves to 435 (%d)", z[main].x);
  CTUI_TEST_ASSERT(z[dock].y == 1412 && z[dock].h == 28,
                   "the dock sits on the bottom edge");

  CTUI_WM_LHANDLE h[32];
  int new_h = ctui_wm_layout_handles(z, total, 24, h, 32);
  /* the bar's bottom + the column's and main's tops; the dock's top + both
   * bottoms; column right + main left; column left; main right */
  CTUI_TEST_ASSERT(new_h == 5, "five handles (%d)", new_h);
  const CTUI_WM_LHANDLE *bar = handle_of(h, new_h, top, CTUI_WM_LSIDE_BOTTOM);

  CTUI_TEST_ASSERT(bar && bar->count == 3 && !bar->vertical,
                   "the bar's inner edge moves the two tops below with it");
  CTUI_TEST_ASSERT(bar && bar->pos == 34 && bar->lo == 0 && bar->hi == 2560,
                   "drawn down the gap's middle, the whole width");
  const CTUI_WM_LHANDLE *mid = handle_of(h, new_h, col, CTUI_WM_LSIDE_RIGHT);

  CTUI_TEST_ASSERT(mid && mid->vertical && mid->count == 2 &&
                       handle_of(h, new_h, main, CTUI_WM_LSIDE_LEFT) == mid,
                   "column and main share the line between them");
  CTUI_TEST_ASSERT(handle_of(h, new_h, dock, CTUI_WM_LSIDE_BOTTOM) == NULL,
                   "an edge strip's outer edge isn't a handle");
  CTUI_TEST_ASSERT(handle_of(h, new_h, col, CTUI_WM_LSIDE_LEFT)->count == 1,
                   "an edge facing nothing is a handle of its own");

  /* moving */
  int moved = ctui_wm_layout_move(z, total, mid, 50, 2560, 1440, 40);
  CTUI_TEST_ASSERT(moved == 50 && z[col].w == 465 && z[main].x == 485 &&
                       z[main].w == 2065,
                   "the shared line widens one, narrows the other");
  CTUI_TEST_ASSERT(z[main].x - (z[col].x + z[col].w) == 10, "the gap stays");
  moved = ctui_wm_layout_move(z, total, mid, -1000, 2560, 1440, 40);
  CTUI_TEST_ASSERT(moved == -425 && z[col].w == 40,
                   "clamped so the column keeps its minimum (%d)", moved);
  ctui_wm_layout_move(z, total, mid, 375, 2560, 1440, 40);
  moved = ctui_wm_layout_move(z, total, bar, 6, 2560, 1440, 40);
  CTUI_TEST_ASSERT(moved == 6 && z[top].h == 34 && z[col].y == 46 &&
                       z[col].h == 1354 && z[main].y == 46,
                   "the bar grows, the zones below give way");
  const CTUI_WM_LHANDLE *right = handle_of(h, new_h, main, CTUI_WM_LSIDE_RIGHT);

  moved = ctui_wm_layout_move(z, total, right, 100, 2560, 1440, 40);
  CTUI_TEST_ASSERT(moved == 10, "not past the output's edge (%d)", moved);

  /* writing back */
  char *text = ctui_wm_layout_rewrite(CONFIG, "DP-1", z, total, 2560, 1440, err,
                                      sizeof err);
  CTUI_TEST_ASSERT(text != NULL, "rewritten (%s)", text ? "" : err);

  if (text) {
    CTUI_TEST_ASSERT(strstr(text, "\"height\": \"34px\""),
                     "px strings stay px strings");
    CTUI_TEST_ASSERT(strstr(text, "\"height\": 28 }"),
                     "an unchanged value isn't touched");
    CTUI_TEST_ASSERT(strstr(text, "\"y\": \"46\""),
                     "a bare-number string stays one");
    CTUI_TEST_ASSERT(strstr(text, "\"x\": \"17%\"") &&
                         strstr(text, "\"w\": \"2125px\""),
                     "main kept its 17%%, only its width changed");
    CTUI_TEST_ASSERT(strstr(text, "// the widgets monitor") &&
                         strstr(text, "/* the column */") &&
                         strstr(text, "}, // keep"),
                     "comments stay where they were");
    CTUI_WM_CONFIG *back =
        ctui_wm_config_parse(text, "rewritten", err, sizeof err);
    CTUI_WM_LZONE zones2[16];
    int count2 =
        back ? ctui_wm_layout_zones(back, "DP-1", 2560, 1440, zones2, 16) : 0;

    CTUI_TEST_ASSERT(count2 == total &&
                         memcmp(z, zones2, sizeof(*z) * (size_t)total) == 0,
                     "it reads back as the edited layout");
    ctui_wm_config_free(back);
    free(text);
  }

  /* a percentage comes back with as few decimals as it needs */
  z[main].x = 436;
  z[main].w -= 1;
  text = ctui_wm_layout_rewrite(CONFIG, "DP-1", z, total, 2560, 1440, err,
                                sizeof err);
  CTUI_TEST_ASSERT(text && strstr(text, "\"x\": \"17.03%\""),
                   "436 of 2560 px is 17.03%%");
  free(text);

  /* the hub message the editor and the backdrop get */
  static CTUI_WM_LAYOUT_STATE st;
  static CTUI_WM_LAYOUT_STATE back;

  snprintf(st.screen, sizeof st.screen, "DP-1");
  st.w = 2560;
  st.h = 1440;
  st.scale = 1.45;
  st.unsaved = 1;
  memcpy(st.zones, z, sizeof(*z) * (size_t)total);
  st.count = total;
  CTUI_BUF buf = {0};
  ctui_wm_layout_state_write(&buf, &st);
  CTUI_JSON *msg = ctui_json_parse(buf.s, err, sizeof err);

  CTUI_TEST_ASSERT(msg && ctui_wm_layout_state_read(msg, &back) == 0 &&
                       strcmp(back.screen, "DP-1") == 0 && back.w == 2560 &&
                       back.scale == 1.45 && back.unsaved &&
                       back.count == total &&
                       memcmp(back.zones, z, sizeof(*z) * (size_t)total) == 0,
                   "the layout message reads back as written");
  CTUI_TEST_ASSERT(back.zones[top].edge == CTUI_WM_EDGE_TOP &&
                       back.zones[dock].edge == CTUI_WM_EDGE_BOTTOM,
                   "edges included");
  ctui_json_free(msg);
  free(buf.s);

  /* one zone twice (a hub message, or a config key given twice) would be
     two edits over one value: refused, not written over each other */
  CTUI_WM_LZONE twice[2] = {z[main], z[main]};
  twice[0].w -= 20;
  twice[1].w -= 40;
  CTUI_TEST_ASSERT(ctui_wm_layout_rewrite(CONFIG, "DP-1", twice, 2, 2560, 1440,
                                          err, sizeof err) == NULL &&
                       strstr(err, "twice"),
                   "a zone given twice is an error: %s", err);

  CTUI_TEST_ASSERT(ctui_wm_layout_rewrite(CONFIG, "HDMI-A-1", z, total, 2560,
                                          1440, err, sizeof err) == NULL &&
                       strstr(err, "HDMI-A-1"),
                   "an unknown screen is an error: %s", err);
  ctui_wm_config_free(config);
  return ctui_test_summary();
}
