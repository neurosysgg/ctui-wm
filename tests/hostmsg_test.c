/* base/hostmsg.c: ctui-host's control messages -- built from the panel
 * settings the supervisor makes, split back, refused when malformed, and
 * the settings as a layer surface's anchor, size and exclusive zone */

#include "base/hostmsg.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <string.h>

static int parse(const char *msg, CTUI_WM_HOSTMSG_OP *op, char *name,
                 CTUI_WM_HOSTSET *s) {
  char err[128];
  return ctui_wm_hostmsg_parse(msg, strlen(msg), op, name, s, err, sizeof err);
}

static void test_build_parse(void) {
  /* a top bar as ctui_wm_super_panel_settings() says it */
  const char *top[] = {"output-name=DP-1", "focus-policy=on-demand",
                       "layer=top",        "edge=top",
                       "lines=40px",       "namespace=ctui-wm-dock"};
  char msg[CTUI_WM_HOSTMSG_MAX];
  int n = ctui_wm_hostmsg_build(msg, sizeof msg, "surface", "DP-1/bar", top, 6);
  CTUI_TEST_ASSERT(
      n > 0 && strncmp(msg, "surface DP-1/bar\noutput-name=DP-1\n", 34) == 0,
      "built: the op line, then a line a setting (%d bytes)", n);
  CTUI_WM_HOSTMSG_OP op;
  char name[CTUI_WM_HOSTMSG_NAME];
  CTUI_WM_HOSTSET s;
  ctui_wm_hostset_init(&s);
  char err[128];
  int rc =
      ctui_wm_hostmsg_parse(msg, (size_t)n, &op, name, &s, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && op == CTUI_WM_HOSTMSG_SURFACE &&
                       strcmp(name, "DP-1/bar") == 0 &&
                       strcmp(s.output, "DP-1") == 0 &&
                       strcmp(s.ns, "ctui-wm-dock") == 0 && s.layer == 2 &&
                       s.edge == 1 && s.lines == 40 && s.focus == 2,
                   "split back: surface DP-1/bar, its output, namespace, "
                   "layer, edge and height");
  CTUI_WM_HOSTLAYER l;
  ctui_wm_hostset_layer(&s, &l);
  CTUI_TEST_ASSERT(l.anchor == (1u | 4u | 8u) && l.w == 0 && l.h == 40 &&
                       l.exclusive == 40,
                   "a top bar: anchored top, left and right, as wide as the "
                   "output, reserving its 40 px");

  /* a focus flip: only two lines, on top */
  rc = parse("set DP-1/bar\nlayer=overlay\nfocus-policy=exclusive", &op, name,
             &s);
  CTUI_TEST_ASSERT(rc == 0 && op == CTUI_WM_HOSTMSG_SET && s.layer == 3 &&
                       s.focus == 1 && s.lines == 40 &&
                       strcmp(s.output, "DP-1") == 0,
                   "set: its lines on top, the rest kept");
  rc = parse("close DP-1/bar\n", &op, name, &s);
  CTUI_TEST_ASSERT(rc == 0 && op == CTUI_WM_HOSTMSG_CLOSE,
                   "close: no settings needed");

  /* a side bar that doesn't reserve */
  ctui_wm_hostset_init(&s);
  rc = parse("surface DP-1/side\nedge=left\ncolumns=300px\n"
             "override-exclusive-zone=yes\nexclusive-zone=0",
             &op, name, &s);
  ctui_wm_hostset_layer(&s, &l);
  CTUI_TEST_ASSERT(rc == 0 && l.anchor == (4u | 1u | 2u) && l.w == 300 &&
                       l.h == 0 && l.exclusive == 0,
                   "a left bar overriding its zone: anchored left, top and "
                   "bottom, 300 px wide, reserving nothing");

  /* a free zone: placed by its margins, over what others reserve */
  ctui_wm_hostset_init(&s);
  rc = parse("surface DP-1/w\nlayer=background\nedge=none\nmargin-left=10\n"
             "margin-top=50\nmargin-right=1000\nmargin-bottom=200\n"
             "columns=900px\nlines=830px",
             &op, name, &s);
  ctui_wm_hostset_layer(&s, &l);
  CTUI_TEST_ASSERT(rc == 0 && s.layer == 0 && l.anchor == 15u && l.w == 900 &&
                       l.h == 830 && l.margin[0] == 50 && l.margin[3] == 10 &&
                       l.margin[1] == 1000 && l.margin[2] == 200 &&
                       l.exclusive == 0,
                   "a free zone as kitty asks: every edge anchored, four "
                   "margins, its size, reserving nothing");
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
  };
  CTUI_WM_HOSTSET s;
  ctui_wm_hostset_init(&s);
  CTUI_WM_HOSTSET was = s;
  CTUI_WM_HOSTMSG_OP op;
  char name[CTUI_WM_HOSTMSG_NAME];
  int refused = 0;
  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    refused += parse(bad[i], &op, name, &s) == -1;
  }
  CTUI_TEST_ASSERT(refused == (int)(sizeof bad / sizeof *bad) &&
                       memcmp(&s, &was, sizeof s) == 0,
                   "malformed: each refused (%d of %zu), the settings left "
                   "as they were",
                   refused, sizeof bad / sizeof *bad);
  CTUI_TEST_ASSERT(
      parse("surface DP-1/bar\nlayer=top\nedge=sky", &op, name, &s) == -1 &&
          s.layer == 1,
      "one bad line refuses the lines before it too");
  char nul[] = "surface DP-1/bar\nlayer=top";
  nul[17] = '\0';
  char err[128];
  CTUI_TEST_ASSERT(ctui_wm_hostmsg_parse(nul, sizeof nul - 1, &op, name, &s,
                                         err, sizeof err) == -1,
                   "a NUL inside: refused");
  char big[CTUI_WM_HOSTMSG_MAX + 2];
  memset(big, 'a', sizeof big);
  CTUI_TEST_ASSERT(ctui_wm_hostmsg_parse(big, sizeof big, &op, name, &s, err,
                                         sizeof err) == -1,
                   "past CTUI_WM_HOSTMSG_MAX: refused");
  char longname[400] = "surface ";
  memset(longname + 8, 'z', 300);
  longname[308] = '\0';
  CTUI_TEST_ASSERT(parse(longname, &op, name, &s) == -1,
                   "a name past CTUI_WM_HOSTMSG_NAME: refused");
  char small[24];
  const char *one[] = {"output-name=DP-1"};
  CTUI_TEST_ASSERT(ctui_wm_hostmsg_build(small, sizeof small, "surface",
                                         "DP-1/bar", one, 1) == -1,
                   "built into too small a buffer: -1");
}

int main(void) {
  ctui_log_init(E_WRN | E_ERR);
  test_build_parse();
  test_refused();
  ctui_log_shutdown();
  return ctui_test_summary();
}
