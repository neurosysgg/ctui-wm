/* ctui-web's inspector logic (apps/web/inspect.c): the outline of a
 * page's element tree (what opens first, folding, revealing a node, blank
 * text left out), labels, and queries in each output form; and the markup
 * side it stands on: each element's lines in the laid-out page, the view
 * marking one. */
#include "markup/markup.h"
#include "markup/view.h"
#include "web/inspect.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char PAGE[] =
    "<!doctype html><html><head><title>T</title></head>\n<body>\n"
    "<div id=wrap><main class='content wide'>\n"
    "<h1>Title</h1>\n<p class=lead>First <b>bold</b> para.</p>\n"
    "<p>Second</p><script>var x = '<p>';</script>\n"
    "<ul><li>one<li>two<li>three</ul>\n"
    "<p hidden-not>&amp; more</p>"
    "</main></div></body></html>";

static int find(const CTUI_WM_DOM *d, const char *sel) {
  char err[100];
  CTUI_WM_CSS_SEL *s = ctui_wm_css_sel_parse(sel, err, sizeof err);
  int *m;
  int n = s ? ctui_wm_css_select(s, d, 0, &m) : 0;
  int first = n > 0 ? m[0] : -1;
  if (n > 0) {
    free(m);
  }
  ctui_wm_css_sel_free(s);
  return first;
}

static const char *row(const CTUI_WM_OUTLINE *o, int r) {
  static char buf[200];
  CTUI_WM_BUF b = {0};
  ctui_wm_inspect_label(o->d, o->rows[r], 60, &b);
  snprintf(buf, sizeof buf, "%*s%s", o->depth[r] * 2, "", b.s ? b.s : "");
  free(b.s);
  return buf;
}

static void test_outline(void) {
  CTUI_WM_DOM *d = ctui_wm_dom_parse(PAGE, strlen(PAGE));
  CTUI_WM_OUTLINE o = {0};
  ctui_wm_outline_set(&o, d);
  /* html, its head closed, body open and down its single children */
  CTUI_TEST_ASSERT(
      o.nrows == 11 && !strcmp(row(&o, 0), "html") &&
          !strcmp(row(&o, 1), "  head") && !strcmp(row(&o, 2), "  body") &&
          !strcmp(row(&o, 3), "    div#wrap") &&
          !strcmp(row(&o, 4), "      main.content.wide") &&
          !strcmp(row(&o, 5), "        h1") &&
          !strcmp(row(&o, 10), "        p"),
      "the start: %d rows, '%s' '%s'", o.nrows, row(&o, 4), row(&o, 10));
  CTUI_TEST_ASSERT(ctui_wm_outline_node(&o) == o.rows[0] && o.cur == 0,
                   "the cursor on the first row");
  CTUI_TEST_ASSERT(ctui_wm_outline_has_kids(&o, o.rows[5]) &&
                       !ctui_wm_outline_has_kids(&o, find(d, "li") + 1),
                   "kids: an element with text; a text node none");

  int b = find(d, "b");
  CTUI_TEST_ASSERT(
      ctui_wm_outline_reveal(&o, b) && ctui_wm_outline_node(&o) == b &&
          !strcmp(row(&o, o.cur), "          b"),
      "reveal: its ancestors opened, the cursor on it (%s)", row(&o, o.cur));
  CTUI_TEST_ASSERT(!strcmp(row(&o, o.cur - 1), "          \"First\""),
                   "text rows, quoted, trimmed: '%s'", row(&o, o.cur - 1));
  CTUI_TEST_ASSERT(!strcmp(row(&o, o.cur + 1), "          \"para.\""),
                   "the text after: '%s'", row(&o, o.cur + 1));
  int rows = o.nrows;
  CTUI_TEST_ASSERT(ctui_wm_outline_fold(&o, 1) && o.nrows == rows + 1 &&
                       !strcmp(row(&o, o.cur + 1), "            \"bold\""),
                   "unfold: its text shown (%d rows)", o.nrows);
  ctui_wm_outline_fold(&o, 1);
  CTUI_TEST_ASSERT(!strcmp(row(&o, o.cur), "            \"bold\""),
                   "unfolding an open one goes to its first child");
  CTUI_TEST_ASSERT(ctui_wm_outline_fold(&o, 0) && ctui_wm_outline_node(&o) == b,
                   "folding a leaf goes to its parent");
  CTUI_TEST_ASSERT(ctui_wm_outline_fold(&o, 0) && o.nrows == rows &&
                       ctui_wm_outline_node(&o) == b,
                   "folding an open one closes it, the cursor stays");
  CTUI_TEST_ASSERT(ctui_wm_outline_fold(&o, 0) &&
                       !strcmp(row(&o, o.cur), "        p.lead"),
                   "and once more: up to its parent");
  CTUI_TEST_ASSERT(ctui_wm_outline_fold(&o, -1) && o.nrows == rows - 3 &&
                       !strcmp(row(&o, o.cur), "        p.lead"),
                   "a flip closes it");
  CTUI_TEST_ASSERT(!ctui_wm_outline_move(&o, -100) || o.cur == 0,
                   "moves clamp at the top");
  ctui_wm_outline_move(&o, 1000);
  CTUI_TEST_ASSERT(o.cur == o.nrows - 1, "and the bottom");
  CTUI_TEST_ASSERT(!ctui_wm_outline_reveal(&o, 0) &&
                       !ctui_wm_outline_reveal(&o, d->nnodes),
                   "no reveal for the document or past the nodes");
  ctui_wm_outline_free(&o);
  ctui_wm_outline_set(&o, NULL);
  CTUI_TEST_ASSERT(o.nrows == 0 && ctui_wm_outline_node(&o) == -1 &&
                       !ctui_wm_outline_fold(&o, 1),
                   "no tree, an empty outline");
  ctui_wm_outline_free(&o);

  /* a fragment (a mail's): its top elements, each opened */
  const char *fs = "<p>a</p><div><p>b</p></div>";
  CTUI_WM_DOM *f = ctui_wm_dom_parse(fs, strlen(fs));
  ctui_wm_outline_set(&o, f);
  CTUI_TEST_ASSERT(o.nrows == 4 && !strcmp(row(&o, 2), "div") &&
                       !strcmp(row(&o, 3), "  p"),
                   "a fragment's top elements open (%d)", o.nrows);
  ctui_wm_outline_free(&o);
  ctui_wm_dom_free(f);

  CTUI_WM_BUF l = {0};
  const char *gs = "<div id=x class='a   b\tc' title=t>"
                   "0123456789012345678901234567890</div>";
  CTUI_WM_DOM *g = ctui_wm_dom_parse(gs, strlen(gs));
  ctui_wm_inspect_label(g, 1, 100, &l);
  CTUI_TEST_ASSERT(l.s && !strcmp(l.s, "div#x.a.b.c"), "a label: %s", l.s);
  free(l.s);
  l = (CTUI_WM_BUF){0};
  ctui_wm_inspect_label(g, 2, 10, &l);
  CTUI_TEST_ASSERT(l.s && !strcmp(l.s, "\"0123456789…\""), "a text cut: %s",
                   l.s);
  free(l.s);
  ctui_wm_dom_free(g);
  ctui_wm_dom_free(d);
}

static const char *q(const CTUI_WM_DOM *d, const char *sel, int how,
                     const char *attr, int *n) {
  static char out[2000];
  CTUI_WM_BUF b = {0};
  char err[200];
  *n = ctui_wm_inspect_query(d, sel, how, attr, &b, err, sizeof err);
  snprintf(out, sizeof out, "%s", *n < 0 ? err : b.s ? b.s : "");
  free(b.s);
  return out;
}

static void test_query(void) {
  CTUI_WM_DOM *d = ctui_wm_dom_parse(PAGE, strlen(PAGE));
  int n;
  const char *o = q(d, "p", CTUI_WM_QUERY_TEXT, NULL, &n);
  CTUI_TEST_ASSERT(n == 3 && !strcmp(o, "First bold para.\nSecond\n& more\n"),
                   "text, a line each: %d '%s'", n, o);
  o = q(d, "main", CTUI_WM_QUERY_TEXT, NULL, &n);
  CTUI_TEST_ASSERT(n == 1 && !strstr(o, "var x"), "no script text: '%s'", o);
  o = q(d, "li:last-child", CTUI_WM_QUERY_HTML, NULL, &n);
  CTUI_TEST_ASSERT(n == 1 && !strcmp(o, "<li>three\n"),
                   "HTML as written (an item without its end tag): '%s'", o);
  o = q(d, "p", CTUI_WM_QUERY_ATTR, "class", &n);
  CTUI_TEST_ASSERT(n == 3 && !strcmp(o, "lead\n"),
                   "an attribute, where it's there: '%s'", o);
  o = q(d, "li:nth-child(2)", CTUI_WM_QUERY_PATH, NULL, &n);
  CTUI_TEST_ASSERT(
      n == 1 &&
          !strcmp(o, "#wrap > main > ul:nth-child(5) > li:nth-child(2)\n"),
      "a path: '%s'", o);
  o = q(d, "ul", CTUI_WM_QUERY_TREE, NULL, &n);
  CTUI_TEST_ASSERT(!strcmp(o, "ul\n  li\n    \"one\"\n  li\n    \"two\"\n  li\n"
                              "    \"three\"\n"),
                   "a tree: '%s'", o);
  o = q(d, "p:", CTUI_WM_QUERY_TEXT, NULL, &n);
  CTUI_TEST_ASSERT(n == -1 && !strcmp(o, "a pseudo-class name expected at 3"),
                   "a mistake said: '%s'", o);
  o = q(d, "table", CTUI_WM_QUERY_TEXT, NULL, &n);
  CTUI_TEST_ASSERT(n == 0 && !strcmp(o, ""), "no match, nothing out");
  ctui_wm_dom_free(d);
}

static void test_lines(void) {
  CTUI_WM_MARKUP *m = ctui_wm_markup_html(PAGE, strlen(PAGE));
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(m);
  CTUI_TEST_ASSERT(d != NULL && ctui_wm_markup_dom(NULL) == NULL,
                   "an HTML document keeps its tree");
  CTUI_WM_MARKUP_LINES l = {0};
  ctui_wm_markup_layout(m, 40, &l);
  int a, b;
  int li2 = find(d, "li:nth-child(2)");
  CTUI_TEST_ASSERT(ctui_wm_markup_node_lines(m, &l, li2, &a, &b) && a == b &&
                       strstr(l.text + l.runs[l.lines[a].run].off, "two"),
                   "an item's line (%d-%d)", a, b);
  int ul = find(d, "ul");
  int ua, ub;
  CTUI_TEST_ASSERT(ctui_wm_markup_node_lines(m, &l, ul, &ua, &ub) &&
                       ub - ua == 2 && ua < a && ub > a,
                   "the list's lines hold it (%d-%d)", ua, ub);
  int bold = find(d, "b");
  int from, to;
  CTUI_TEST_ASSERT(
      ctui_wm_markup_node_spans(m, bold, &from, &to) && to == from + 1,
      "<b> its own span, not joined to its neighbours (%d-%d)", from, to);
  CTUI_TEST_ASSERT(
      !ctui_wm_markup_node_lines(m, &l, find(d, "title"), &a, &b) &&
          !ctui_wm_markup_node_lines(m, &l, find(d, "script"), &a, &b),
      "what isn't shown has no lines");
  CTUI_TEST_ASSERT(!ctui_wm_markup_node_lines(m, &l, -1, &a, &b) &&
                       !ctui_wm_markup_node_lines(m, &l, 100000, &a, &b),
                   "nor a node that isn't there");

  /* marked in the view: that text in the selection's colours, scrolled
   * to it */
  CTUI_WM_MARKUP_VIEW v = {.sel = -1};
  ctui_wm_markup_view_set(&v, m);
  CTUI_COMPOSITOR *comp = ctui_compositor_create(4, 40);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 40, 4, &v, ctui_wm_markup_view_render, NULL);
  ctui_widget_init(&w, comp);
  ctui_wm_markup_view_render(&w, comp);
  CTUI_TEST_ASSERT(ctui_wm_markup_view_node(&v, li2) && v.top > 0,
                   "marked and scrolled to (top %d)", v.top);
  ctui_wm_markup_view_render(&w, comp);
  const CTUI_STYLE *st = ctui_style_of(NULL);
  int found = 0;
  for (int r = 0; r < 4; r++) {
    for (int c = 0; c < 38; c++) {
      const CTUI_CELL *x = &comp->cells[r * 40 + c];
      if (x->ch == 't' && comp->cells[r * 40 + c + 1].ch == 'w') {
        found = x->bg == st->sel_bg && x->fg == st->sel_fg;
      }
    }
  }
  CTUI_TEST_ASSERT(found, "the marked item drawn selected");
  CTUI_TEST_ASSERT(!ctui_wm_markup_view_node(&v, find(d, "script")) &&
                       v.mark_from == v.mark_to,
                   "marking what isn't shown: no mark");
  ctui_wm_markup_view_free(&v);
  ctui_compositor_free(comp);
  ctui_wm_markup_lines_free(&l);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_outline();
  test_query();
  test_lines();
  return ctui_test_summary();
}
