/* src/web/frames.c: a frameset document read into its tree (Java 8's API
 * docs as they are written, grids of rows and columns, borders, what
 * isn't one) and its frames placed in cells (px, %, shares, too much and
 * too little room). */
#include "web/frames.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <string.h>

static CTUI_WM_FRAMES g_frames;
static CTUI_WM_FRAME_PANE_AT g_places[CTUI_WM_FRAMES_MAX];
static int g_place_count;

static int parse(const char *html) {
  ctui_wm_frames_free(&g_frames);
  return ctui_wm_frames_parse(html, strlen(html), &g_frames);
}

static void place(int w, int h) {
  g_place_count =
      ctui_wm_frames_place(&g_frames, w, h, g_places, CTUI_WM_FRAMES_MAX);
}

/* pane i at x, y, w x h */
static int at(int i, int x, int y, int w, int h) {
  if (i >= g_place_count) {
    printf("  pane %d of %d\n", i, g_place_count);
    return 0;
  }

  const CTUI_WM_FRAME_PANE_AT *pane_at = &g_places[i];
  if (pane_at->x != x || pane_at->y != y || pane_at->w != w ||
      pane_at->h != h) {
    printf("  pane %d: %d,%d %dx%d, want %d,%d %dx%d\n", i, pane_at->x,
           pane_at->y, pane_at->w, pane_at->h, x, y, w, h);
    return 0;
  }

  return 1;
}

static const char *src(int i) {
  return i < g_place_count
             ? ctui_wm_frames_str(&g_frames, g_frames.f[g_places[i].frame].src)
             : "";
}

static void test_javadoc(void) {
  /* docs.oracle.com/javase/8/docs/api/index.html's, as written */
  int ok = parse(
      "<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.01 Frameset//EN\">\n"
      "<html lang=\"en\"><head><title>Java Platform SE 8</title>"
      "<script type=\"text/javascript\">tmpTargetPage = \"\" + "
      "window.location.search;</script></head>\n"
      "<frameset cols=\"20%,80%\" title=\"Documentation frame\" "
      "onload=\"top.loadFrames()\">\n"
      "<frameset rows=\"30%,70%\" title=\"Left frames\" "
      "onload=\"top.loadFrames()\">\n"
      "<frame src=\"overview-frame.html\" name=\"packageListFrame\" "
      "title=\"All Packages\">\n"
      "<frame src=\"allclasses-frame.html\" name=\"packageFrame\" "
      "title=\"All classes and interfaces\">\n"
      "</frameset>\n"
      "<frame src=\"overview-summary.html\" name=\"classFrame\" "
      "title=\"Package, class and interface descriptions\" scrolling=\"yes\">\n"
      "<noframes><h2>Frame Alert</h2><p>Link to <a "
      "href=\"overview-summary.html\">Non-frame version</a>.</p></noframes>\n"
      "</frameset></html>");
  CTUI_TEST_ASSERT(ok && g_frames.panes == 3 && g_frames.n == 5,
                   "Java's API docs: two sets, three frames (%d, %d)",
                   g_frames.panes, g_frames.n);
  place(100, 40);
  CTUI_TEST_ASSERT(g_place_count == 3 && at(0, 0, 0, 19, 11) &&
                       at(1, 0, 12, 19, 28) && at(2, 20, 0, 80, 40),
                   "20%% / 80%% of 99 columns, the left 30%% / 70%% of 39 "
                   "rows, a cell between each");
  CTUI_TEST_ASSERT(!strcmp(src(0), "overview-frame.html") &&
                       !strcmp(src(2), "overview-summary.html"),
                   "each frame's src as written");
  int slot = ctui_wm_frames_named(&g_frames, "classFrame");

  CTUI_TEST_ASSERT(
      slot == g_places[2].frame &&
          !strcmp(ctui_wm_frames_str(&g_frames, g_frames.f[slot].title),
                  "Package, class and interface descriptions"),
      "named: classFrame, its title");
  CTUI_TEST_ASSERT(ctui_wm_frames_named(&g_frames, "classframe") < 0 &&
                       ctui_wm_frames_named(&g_frames, "") < 0,
                   "names are as written; none for \"\"");
}

static void test_sizes(void) {
  parse("<frameset cols=\"160,*\"><frame src=a><frame src=b></frameset>");
  place(80, 10);
  CTUI_TEST_ASSERT(at(0, 0, 0, 20, 10) && at(1, 21, 0, 59, 10),
                   "160px is 20 columns, * the rest");
  parse("<frameset rows=\"64,1*,2*\"><frame><frame><frame></frameset>");
  place(10, 27);
  CTUI_TEST_ASSERT(at(0, 0, 0, 10, 4) && at(1, 0, 5, 10, 7) &&
                       at(2, 0, 13, 10, 14),
                   "rows: 64px is 4, then 1* and 2* of the 21 left");
  parse("<frameset cols=\"800,800\"><frame><frame></frameset>");
  place(50, 5);
  CTUI_TEST_ASSERT(at(0, 0, 0, 24, 5) && at(1, 25, 0, 25, 5),
                   "too wide: both scaled down to the room");
  parse("<frameset cols=\"10%,10%\"><frame><frame></frameset>");
  place(41, 5);
  CTUI_TEST_ASSERT(at(0, 0, 0, 20, 5) && at(1, 21, 0, 20, 5),
                   "no shares and too little: scaled up to the room");
  parse("<frameset cols=\"*,*,*\"><frame><frame><frame></frameset>");
  place(3, 5);
  CTUI_TEST_ASSERT(at(0, 0, 0, 1, 5) && at(1, 1, 0, 1, 5) && at(2, 2, 0, 1, 5),
                   "three in 3 columns: no lines between, one each");
  parse("<frameset rows=\"100%,*\"><frame><frame></frameset>");
  place(5, 10);
  CTUI_TEST_ASSERT(at(0, 0, 0, 5, 8) && at(1, 0, 9, 5, 1),
                   "a share squeezed out still gets a cell");
  parse("<frameset><frame src=only></frameset>");
  place(30, 9);
  CTUI_TEST_ASSERT(g_place_count == 1 && at(0, 0, 0, 30, 9),
                   "neither rows nor cols: one frame, all of it");
}

static void test_borders(void) {
  parse("<frameset cols=\"*,*\" frameborder=0><frame><frame></frameset>");
  place(20, 4);
  CTUI_TEST_ASSERT(at(0, 0, 0, 10, 4) && at(1, 10, 0, 10, 4),
                   "frameborder=0: no cell between");
  parse("<frameset cols=\"*,*,*\"><frame><frame frameborder=no><frame>"
        "</frameset>");
  place(32, 4);
  CTUI_TEST_ASSERT(at(0, 0, 0, 10, 4) && at(1, 10, 0, 10, 4) &&
                       at(2, 20, 0, 12, 4),
                   "a frame without a border: none either side of it");
  parse("<frameset rows=\"*,*\" border=0><frameset cols=\"*,*\"><frame>"
        "<frame></frameset><frame></frameset>");
  place(20, 10);
  CTUI_TEST_ASSERT(at(0, 0, 0, 10, 5) && at(1, 10, 0, 10, 5) &&
                       at(2, 0, 5, 20, 5),
                   "border=0 holds for the sets inside too");
}

static void test_grid(void) {
  parse("<frameset rows=\"*,*\" cols=\"*,*\"><frame src=1><frame src=2>"
        "<frame src=3><frame src=4><frame src=5></frameset>");
  place(21, 11);
  CTUI_TEST_ASSERT(g_place_count == 4 && at(0, 0, 0, 10, 5) &&
                       at(1, 11, 0, 10, 5) && at(2, 0, 6, 10, 5) &&
                       at(3, 11, 6, 10, 5) && !strcmp(src(3), "4"),
                   "rows and cols: a grid, filled row by row; a fifth "
                   "frame has no place");
  parse("<frameset rows=\"*,*\"><frame src=a><frame src=b><frame src=c>"
        "</frameset>");
  place(10, 11);
  CTUI_TEST_ASSERT(g_place_count == 2 && !strcmp(src(1), "b"),
                   "more frames than rows: those past them dropped");
}

static void test_not_frames(void) {
  CTUI_TEST_ASSERT(!parse("<html><body><p>hi</p></body></html>"),
                   "a body: no frames");
  CTUI_TEST_ASSERT(!parse("<body><frameset><frame src=a></frameset></body>"),
                   "a frameset in a body: no frames");
  CTUI_TEST_ASSERT(!parse("<noframes><frameset><frame src=a></frameset>"
                          "</noframes><body>x</body>"),
                   "one in <noframes>: no frames");
  CTUI_TEST_ASSERT(!parse("<frameset rows=\"*\"></frameset>"),
                   "a frameset with no frames: none");
  CTUI_TEST_ASSERT(parse("<head><title>t</title></head><frameset><frame "
                         "src=x></frameset><body>old browsers</body>"),
                   "a body after the frameset (old browsers'): frames");
  place(0, 0);
  CTUI_TEST_ASSERT(g_place_count == 1 && at(0, 0, 0, 0, 0),
                   "no room: placed empty");
}

static void test_limits(void) {
  char text[8192] = "";
  for (int i = 0; i < 20; i++) {
    strcat(text, "<frameset rows=\"*,*\"><frame src=x>");
  }

  int ok = parse(text);
  place(80, 40);
  CTUI_TEST_ASSERT(ok && g_place_count == CTUI_WM_FRAMES_DEPTH &&
                       g_frames.n <= CTUI_WM_FRAMES_MAX,
                   "nested 20 deep: as deep as %d (%d frames)",
                   CTUI_WM_FRAMES_DEPTH, g_place_count);
  text[0] = 0;
  strcat(text, "<frameset rows=\"");

  for (int i = 0; i < 30; i++) {
    strcat(text, "*,");
  }

  strcat(text, "\">");
  for (int i = 0; i < 30; i++) {
    strcat(text, "<frame>");
  }

  parse(text);
  place(10, 100);
  CTUI_TEST_ASSERT(g_place_count == CTUI_WM_FRAMES_SIZES,
                   "30 rows: the first %d kept", CTUI_WM_FRAMES_SIZES);
  parse("<frameset cols=\" 25.5% , 3*,, junk\"><frame><frame><frame><frame>"
        "</frameset>");
  const CTUI_WM_FRAME *frame = &g_frames.f[0];

  CTUI_TEST_ASSERT(
      frame->nsizes == 4 && frame->unit[0] == CTUI_WM_FRAME_PCT &&
          frame->value[0] == 25 && frame->unit[1] == CTUI_WM_FRAME_STAR &&
          frame->value[1] == 3 && frame->unit[2] == CTUI_WM_FRAME_PX &&
          frame->value[2] == 0,
      "odd lengths: 25.5%% as 25, 3*, empty and junk as 0px");
}

int main(void) {
  ctui_log_init(E_ERR);
  test_javadoc();
  test_sizes();
  test_borders();
  test_grid();
  test_not_frames();
  test_limits();
  ctui_wm_frames_free(&g_frames);

  return ctui_test_summary();
}
