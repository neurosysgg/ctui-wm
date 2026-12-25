/* base/hostmsg.c: ctui-host's control messages -- built from the panel
 * settings the supervisor makes, split back, refused when malformed, and
 * the settings as a layer surface's anchor, size and exclusive zone */

#include "base/hostmsg.h"
#include "base/kittyconf.h"
#include "host/hostctl.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <string.h>

static int parse(const char *msg, CTUI_WM_HOSTMSG_OP *op, char *name,
                 CTUI_WM_HOSTSET *hosts) {
  char err[128];
  return ctui_wm_hostmsg_parse(msg, strlen(msg), op, name, hosts, err,
                               sizeof err);
}

static void test_build_parse(void) {
  /* a top bar as ctui_wm_super_panel_settings() says it */
  const char *top[] = {"output-name=DP-1", "focus-policy=on-demand",
                       "layer=top",        "edge=top",
                       "lines=40px",       "namespace=ctui-wm-dock"};
  char msg[CTUI_WM_HOSTMSG_MAX];
  int count =
      ctui_wm_hostmsg_build(msg, sizeof msg, "surface", "DP-1/bar", top, 6);
  CTUI_TEST_ASSERT(
      count > 0 &&
          strncmp(msg, "surface DP-1/bar\noutput-name=DP-1\n", 34) == 0,
      "built: the op line, then a line a setting (%d bytes)", count);
  CTUI_WM_HOSTMSG_OP op;
  char name[CTUI_WM_HOSTMSG_NAME];
  CTUI_WM_HOSTSET hosts;
  ctui_wm_hostset_init(&hosts);

  char err[128];
  int rc = ctui_wm_hostmsg_parse(msg, (size_t)count, &op, name, &hosts, err,
                                 sizeof err);
  CTUI_TEST_ASSERT(
      rc == 0 && op == CTUI_WM_HOSTMSG_SURFACE &&
          strcmp(name, "DP-1/bar") == 0 && strcmp(hosts.output, "DP-1") == 0 &&
          strcmp(hosts.ns, "ctui-wm-dock") == 0 && hosts.layer == 2 &&
          hosts.edge == 1 && hosts.lines == 40 && hosts.focus == 2,
      "split back: surface DP-1/bar, its output, namespace, "
      "layer, edge and height");
  CTUI_WM_HOSTLAYER hostlayer;
  ctui_wm_hostset_layer(&hosts, 0, 0, 120, &hostlayer);
  CTUI_TEST_ASSERT(hostlayer.anchor == (1u | 4u | 8u) && hostlayer.w == 0 &&
                       hostlayer.h == 40 && hostlayer.exclusive == 40,
                   "a top bar: anchored top, left and right, as wide as the "
                   "output, reserving its 40 px");

  /* a focus flip: only two lines, on top */
  rc = parse("set DP-1/bar\nlayer=overlay\nfocus-policy=exclusive", &op, name,
             &hosts);
  CTUI_TEST_ASSERT(rc == 0 && op == CTUI_WM_HOSTMSG_SET && hosts.layer == 3 &&
                       hosts.focus == 1 && hosts.lines == 40 &&
                       strcmp(hosts.output, "DP-1") == 0,
                   "set: its lines on top, the rest kept");
  rc = parse("close DP-1/bar\n", &op, name, &hosts);
  CTUI_TEST_ASSERT(rc == 0 && op == CTUI_WM_HOSTMSG_CLOSE,
                   "close: no settings needed");

  /* a side bar that doesn't reserve */
  ctui_wm_hostset_init(&hosts);
  rc = parse("surface DP-1/side\nedge=left\ncolumns=300px\n"
             "override-exclusive-zone=yes\nexclusive-zone=0",
             &op, name, &hosts);
  ctui_wm_hostset_layer(&hosts, 0, 0, 120, &hostlayer);
  CTUI_TEST_ASSERT(rc == 0 && hostlayer.anchor == (4u | 1u | 2u) &&
                       hostlayer.w == 300 && hostlayer.h == 0 &&
                       hostlayer.exclusive == 0,
                   "a left bar overriding its zone: anchored left, top and "
                   "bottom, 300 px wide, reserving nothing");

  /* a free zone: placed by its margins, over what others reserve */
  ctui_wm_hostset_init(&hosts);
  rc = parse("surface DP-1/w\nlayer=bottom\nedge=none\nmargin-left=10\n"
             "margin-top=50\nmargin-right=1000\nmargin-bottom=200\n"
             "columns=900px\nlines=830px",
             &op, name, &hosts);
  ctui_wm_hostset_layer(&hosts, 0, 0, 120, &hostlayer);
  CTUI_TEST_ASSERT(rc == 0 && hosts.layer == 1 &&
                       hostlayer.anchor == (1u | 4u) && hostlayer.w == 900 &&
                       hostlayer.h == 830 && hostlayer.margin[0] == 50 &&
                       hostlayer.margin[3] == 10 &&
                       hostlayer.margin[1] == 1000 &&
                       hostlayer.margin[2] == 200 && hostlayer.exclusive == -1,
                   "a free zone as kitty asks: anchored top-left, its size, "
                   "the margins placing it against the whole output");

  /* anchored to all four with a size, river centres it whatever the
   * margins (session 331: the widgets zone at x 1072, not 10) */
  rc = parse("set DP-1/w\nexclusive-zone=0", &op, name, &hosts);
  ctui_wm_hostset_layer(&hosts, 0, 0, 120, &hostlayer);
  CTUI_TEST_ASSERT(rc == 0 && hostlayer.anchor == (1u | 4u) &&
                       hostlayer.exclusive == 0,
                   "a free zone's exclusive zone as said, without "
                   "override-exclusive-zone (kitty's edge none)");

  /* a popup sized in cells, as kitten panel takes them: the host's cells
   * and the padding around them (z6) */
  ctui_wm_hostset_init(&hosts);
  rc = parse("surface DP-1/~menu.1\nlayer=overlay\nedge=none\n"
             "margin-left=40\nmargin-top=28\ncolumns=48\nlines=14\n"
             "padding=2,4,2,4",
             &op, name, &hosts);
  ctui_wm_hostset_layer(&hosts, 9, 18, 120, &hostlayer);
  CTUI_TEST_ASSERT(
      rc == 0 && hosts.columns_cells && hosts.lines_cells &&
          hostlayer.w == 48 * 9 + 8 && hostlayer.h == 14 * 18 + 4 &&
          hostlayer.anchor == (1u | 4u) && hostlayer.margin[3] == 40,
      "48x14 cells of 9x18 px and the padding: %dx%d px", hostlayer.w,
      hostlayer.h);
  /* at 1.5 (HDMI-A-1): 13x30 device px a cell, kitty's; the cells'
   * width in logical px from their device px, not 48 whole logical cells
   * (9 each: 432) */
  ctui_wm_hostset_layer(&hosts, 13, 30, 180, &hostlayer);
  CTUI_TEST_ASSERT(hostlayer.w == 416 + 8 && hostlayer.h == 280 + 4,
                   "48x14 cells of 13x30 device px at 1.5: 416x280 logical "
                   "px and the padding (%dx%d)",
                   hostlayer.w, hostlayer.h);
  ctui_wm_hostset_layer(&hosts, 13, 30, 0, &hostlayer);
  CTUI_TEST_ASSERT(hostlayer.w == 48 * 8 + 8,
                   "no scale: the 8x16 meanwhile (%d)", hostlayer.w);
  ctui_wm_hostset_layer(&hosts, 0, 0, 120, &hostlayer);
  CTUI_TEST_ASSERT(hostlayer.w == 48 * 8 + 8 && hostlayer.h == 14 * 16 + 4,
                   "no cell known yet: 8x16 meanwhile (%dx%d)", hostlayer.w,
                   hostlayer.h);
  rc = parse("set DP-1/~menu.1\ncolumns=300px\nlines=12", &op, name, &hosts);
  ctui_wm_hostset_layer(&hosts, 9, 18, 120, &hostlayer);
  CTUI_TEST_ASSERT(rc == 0 && !hosts.columns_cells && hostlayer.w == 300 &&
                       hostlayer.h == 12 * 18 + 4,
                   "\"px\" a size in px, a set's lines in cells again");

  /* the background layer: every edge, stretched between the margins */
  ctui_wm_hostset_init(&hosts);
  rc = parse("surface DP-1/bg\nlayer=background\nedge=top\nlines=28px\n"
             "margin-top=50",
             &op, name, &hosts);
  ctui_wm_hostset_layer(&hosts, 0, 0, 120, &hostlayer);
  CTUI_TEST_ASSERT(rc == 0 && hostlayer.anchor == 15u && hostlayer.w == 0 &&
                       hostlayer.h == 0 && hostlayer.margin[0] == 50 &&
                       hostlayer.exclusive == -1,
                   "a background panel as kitty's, whatever its edge: "
                   "anchored to every edge, stretched, over the rest");

  ctui_wm_hostset_init(&hosts);
  int made = parse("surface DP-1/w\nedge=none\ncolumns=900px\nlines=830px", &op,
                   name, &hosts);

  /* kitty's window padding, which the host pads instead */
  rc = parse("set DP-1/w\npadding=4,0,2,10", &op, name, &hosts);
  CTUI_TEST_ASSERT(made == 0 && rc == 0 && op == CTUI_WM_HOSTMSG_SET &&
                       hosts.pad[0] == 4 && hosts.pad[1] == 0 &&
                       hosts.pad[2] == 2 && hosts.pad[3] == 10 &&
                       hosts.columns == 900,
                   "padding: top, right, bottom, left in px, on top of the "
                   "rest");
  /* kitty's background_opacity, as a fraction */
  int was = hosts.alpha;
  int int_args[5] = {0};
  const char *const ops[] = {"set DP-1/w\nopacity=0.55",
                             "set DP-1/w\nopacity=0", "set DP-1/w\nopacity=1",
                             "set DP-1/w\nopacity=0.5",
                             "set DP-1/w\nopacity=1.000"};

  rc = 0;
  for (int i = 0; i < 5; i++) {
    rc |= parse(ops[i], &op, name, &hosts);
    int_args[i] = hosts.alpha;
  }

  CTUI_TEST_ASSERT(
      was == 255 && rc == 0 && int_args[0] == 140 && int_args[1] == 0 &&
          int_args[2] == 255 && int_args[3] == 128 && int_args[4] == 255,
      "opacity: opaque until said, then kitty's fraction as "
      "alpha (%d %d %d %d %d)",
      int_args[0], int_args[1], int_args[2], int_args[3], int_args[4]);
}

static void test_refused(void) {
  static const char *const bad[] = {
      "",
      "surface",
      "surface ",
      "move DP-1/bar",
      "surface DP-1 bar",
      "surface DP-1/bar\nlayer=sky",
      "surface DP-1/bar\nlines=40em",
      "surface DP-1/bar\nlines=0",
      "surface DP-1/bar\nlines=",
      "surface DP-1/bar\nmargin-top=1x",
      "surface DP-1/bar\nexclusive-zone=-2",
      "surface DP-1/bar\noverride-exclusive-zone=maybe",
      "surface DP-1/bar\nfont=Mono",
      "surface DP-1/bar\nedge",
      "surface DP-1/bar\npadding=1,2,3",
      "surface DP-1/bar\npadding=1,2,3,4,5",
      "surface DP-1/bar\npadding=1,-2,3,4",
      "surface DP-1/bar\npadding=1,2,,4",
      "surface DP-1/bar\npadding=1,2,3,4097",
      "surface DP-1/bar\nopacity=",
      "surface DP-1/bar\nopacity=1.5",
      "surface DP-1/bar\nopacity=2",
      "surface DP-1/bar\nopacity=-0.5",
      "surface DP-1/bar\nopacity=0.",
      "surface DP-1/bar\nopacity=.5",
      "surface DP-1/bar\nopacity=0.5555",
      "surface DP-1/bar\nopacity=0,5",
      "surface DP-1/bar\nopacity=55%",
  };
  CTUI_WM_HOSTSET hosts;
  ctui_wm_hostset_init(&hosts);

  CTUI_WM_HOSTSET was = hosts;
  CTUI_WM_HOSTMSG_OP op;
  char name[CTUI_WM_HOSTMSG_NAME];
  int refused = 0;

  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    refused += parse(bad[i], &op, name, &hosts) == -1;
  }

  CTUI_TEST_ASSERT(refused == (int)(sizeof bad / sizeof *bad) &&
                       memcmp(&hosts, &was, sizeof hosts) == 0,
                   "malformed: each refused (%d of %zu), the settings left "
                   "as they were",
                   refused, sizeof bad / sizeof *bad);
  CTUI_TEST_ASSERT(
      parse("surface DP-1/bar\nlayer=top\nedge=sky", &op, name, &hosts) == -1 &&
          hosts.layer == 1,
      "one bad line refuses the lines before it too");
  char nul[] = "surface DP-1/bar\nlayer=top";
  nul[17] = '\0';
  char err[128];
  CTUI_TEST_ASSERT(ctui_wm_hostmsg_parse(nul, sizeof nul - 1, &op, name, &hosts,
                                         err, sizeof err) == -1,
                   "a NUL inside: refused");
  char big[CTUI_WM_HOSTMSG_MAX + 2];

  memset(big, 'a', sizeof big);
  CTUI_TEST_ASSERT(ctui_wm_hostmsg_parse(big, sizeof big, &op, name, &hosts,
                                         err, sizeof err) == -1,
                   "past CTUI_WM_HOSTMSG_MAX: refused");
  char longname[400] = "surface ";

  memset(longname + 8, 'z', 300);
  longname[308] = '\0';
  CTUI_TEST_ASSERT(parse(longname, &op, name, &hosts) == -1,
                   "a name past CTUI_WM_HOSTMSG_NAME: refused");
  char small[24];
  const char *one[] = {"output-name=DP-1"};

  CTUI_TEST_ASSERT(ctui_wm_hostmsg_build(small, sizeof small, "surface",
                                         "DP-1/bar", one, 1) == -1,
                   "built into too small a buffer: -1");
}

/* kitty's 16 colours, foreground and background as `kitty +runpy` prints
 * them for ctui-host and an app's window (base/kittyconf.h) */
static void test_palette(void) {
  enum { N = CTUI_WM_KITTY_COLOURS, LEN = N * 8 };
  char out[LEN + 1];

  for (int i = 0; i < N; i++) {
    snprintf(out + i * 8, 9, "#%06x\n", i == 4 ? 0xb294ff : i * 0x010101);
  }

  uint32_t pal[N] = {0};
  CTUI_TEST_ASSERT(ctui_wm_kitty_palette_parse(out, LEN, pal) == 0 &&
                       pal[4] == 0xb294ff && pal[15] == 0x0f0f0f &&
                       pal[CTUI_WM_KITTY_BG] == 0x111111,
                   "18 lines: the theme's colours (%06x), its background "
                   "last",
                   pal[4]);
  uint32_t was = pal[4];
  out[4 * 8 + 3] = 'g';
  int bad = ctui_wm_kitty_palette_parse(out, LEN, pal) == -1;

  out[4 * 8 + 3] = '9';
  bad += ctui_wm_kitty_palette_parse(out, 16 * 8, pal) == -1;
  bad += ctui_wm_kitty_palette_parse("", 0, pal) == -1;
  CTUI_TEST_ASSERT(bad == 3 && pal[4] == was,
                   "not hex, 16 lines (no foreground / background), nothing: "
                   "refused, the colours kept");
}

/* a monitor gone and back, a re-exec: the ops; a surface's settings as
 * the lines a handoff writes, parsing back to the same */
static void test_handoff(void) {
  CTUI_WM_HOSTMSG_OP op;
  char name[CTUI_WM_HOSTMSG_NAME];
  CTUI_WM_HOSTSET hosts;
  ctui_wm_hostset_init(&hosts);
  CTUI_TEST_ASSERT(parse("park DP-1/main", &op, name, &hosts) == 0 &&
                       op == CTUI_WM_HOSTMSG_PARK &&
                       strcmp(name, "DP-1/main") == 0,
                   "park NAME");
  CTUI_TEST_ASSERT(parse("attach DP-1/main\noutput-name=DP-1\nlayer=bottom",
                         &op, name, &hosts) == 0 &&
                       op == CTUI_WM_HOSTMSG_ATTACH &&
                       strcmp(hosts.output, "DP-1") == 0,
                   "attach NAME with its settings");
  CTUI_TEST_ASSERT(parse("exec host", &op, name, &hosts) == 0 &&
                       op == CTUI_WM_HOSTMSG_EXEC,
                   "exec");

  ctui_wm_hostset_init(&hosts);
  const char *full =
      "surface DP-1/main\noutput-name=DP-1\nnamespace=ctui-wm-main\n"
      "layer=bottom\nedge=none\nfocus-policy=on-demand\nlines=1360px\n"
      "columns=40\nmargin-top=40\nmargin-left=435\nmargin-right=-3\n"
      "override-exclusive-zone=yes\nexclusive-zone=0\npadding=1,2,3,4\n"
      "opacity=0.85";
  CTUI_TEST_ASSERT(parse(full, &op, name, &hosts) == 0, "a zone's settings");
  char lines[CTUI_WM_HOSTMSG_MAX];
  char msg[CTUI_WM_HOSTMSG_MAX + 64];
  int count = ctui_wm_hostset_lines(&hosts, lines, sizeof lines);
  snprintf(msg, sizeof msg, "surface DP-1/main\n%s", lines);
  CTUI_WM_HOSTSET hostset;
  ctui_wm_hostset_init(&hostset);
  CTUI_TEST_ASSERT(count > 0 && parse(msg, &op, name, &hostset) == 0 &&
                       memcmp(&hosts, &hostset, sizeof hosts) == 0,
                   "as lines: the same settings back (%d bytes)", count);
  int alphas = 0;

  for (int arg_at = 0; arg_at <= 255; arg_at++) {
    ctui_wm_hostset_init(&hosts);
    hosts.alpha = arg_at;
    ctui_wm_hostset_lines(&hosts, lines, sizeof lines);
    snprintf(msg, sizeof msg, "surface x\n%s", lines);
    ctui_wm_hostset_init(&hostset);
    alphas += parse(msg, &op, name, &hostset) == 0 && hostset.alpha == arg_at;
  }

  CTUI_TEST_ASSERT(alphas == 256, "every opacity back as it was (%d of 256)",
                   alphas);
  ctui_wm_hostset_init(&hosts);
  snprintf(hosts.title, sizeof hosts.title, "a\nb");
  CTUI_TEST_ASSERT(ctui_wm_hostset_lines(&hosts, lines, sizeof lines) == -1,
                   "a newline in a value: refused");
  ctui_wm_hostset_init(&hosts);
  CTUI_TEST_ASSERT(ctui_wm_hostset_lines(&hosts, lines, 20) == -1,
                   "too small a buffer: refused");
}

int main(void) {
  ctui_log_init(E_WRN | E_ERR);
  test_build_parse();
  test_handoff();
  test_refused();
  test_palette();
  ctui_log_shutdown();

  return ctui_test_summary();
}
