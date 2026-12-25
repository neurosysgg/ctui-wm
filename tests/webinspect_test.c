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

static int find(const CMARKUP_DOM *dom, const char *sel) {
  char err[100];
  CMARKUP_CSS_SEL *css_sel = cmarkup_css_sel_parse(sel, err, sizeof err);
  int *matched;
  int count = css_sel ? cmarkup_css_select(css_sel, dom, 0, &matched) : 0;
  int first = count > 0 ? matched[0] : -1;

  if (count > 0) {
    free(matched);
  }

  cmarkup_css_sel_free(css_sel);
  return first;
}

static const char *row(const CTUI_WM_OUTLINE *outline, int row_at) {
  static char buf[200];
  CTUI_BUF out_buf = {0};

  ctui_wm_inspect_label(outline->d, outline->rows[row_at], 60, &out_buf);
  snprintf(buf, sizeof buf, "%*s%s", outline->depth[row_at] * 2, "",
           out_buf.s ? out_buf.s : "");
  free(out_buf.s);

  return buf;
}

static void test_outline(void) {
  CMARKUP_DOM *dom = cmarkup_dom_parse(PAGE, strlen(PAGE));
  CTUI_WM_OUTLINE outline = {0};

  ctui_wm_outline_set(&outline, dom);
  /* html, its head closed, body open and down its single children */
  CTUI_TEST_ASSERT(outline.nrows == 11 && !strcmp(row(&outline, 0), "html") &&
                       !strcmp(row(&outline, 1), "  head") &&
                       !strcmp(row(&outline, 2), "  body") &&
                       !strcmp(row(&outline, 3), "    div#wrap") &&
                       !strcmp(row(&outline, 4), "      main.content.wide") &&
                       !strcmp(row(&outline, 5), "        h1") &&
                       !strcmp(row(&outline, 10), "        p"),
                   "the start: %d rows, '%s' '%s'", outline.nrows,
                   row(&outline, 4), row(&outline, 10));
  CTUI_TEST_ASSERT(ctui_wm_outline_node(&outline) == outline.rows[0] &&
                       outline.cur == 0,
                   "the cursor on the first row");
  CTUI_TEST_ASSERT(ctui_wm_outline_has_kids(&outline, outline.rows[5]) &&
                       !ctui_wm_outline_has_kids(&outline, find(dom, "li") + 1),
                   "kids: an element with text; a text node none");

  int found = find(dom, "b");
  CTUI_TEST_ASSERT(ctui_wm_outline_reveal(&outline, found) &&
                       ctui_wm_outline_node(&outline) == found &&
                       !strcmp(row(&outline, outline.cur), "          b"),
                   "reveal: its ancestors opened, the cursor on it (%s)",
                   row(&outline, outline.cur));
  CTUI_TEST_ASSERT(
      !strcmp(row(&outline, outline.cur - 1), "          \"First\""),
      "text rows, quoted, trimmed: '%s'", row(&outline, outline.cur - 1));
  CTUI_TEST_ASSERT(
      !strcmp(row(&outline, outline.cur + 1), "          \"para.\""),
      "the text after: '%s'", row(&outline, outline.cur + 1));
  int rows = outline.nrows;

  CTUI_TEST_ASSERT(
      ctui_wm_outline_fold(&outline, 1) && outline.nrows == rows + 1 &&
          !strcmp(row(&outline, outline.cur + 1), "            \"bold\""),
      "unfold: its text shown (%d rows)", outline.nrows);
  ctui_wm_outline_fold(&outline, 1);
  CTUI_TEST_ASSERT(!strcmp(row(&outline, outline.cur), "            \"bold\""),
                   "unfolding an open one goes to its first child");
  CTUI_TEST_ASSERT(ctui_wm_outline_fold(&outline, 0) &&
                       ctui_wm_outline_node(&outline) == found,
                   "folding a leaf goes to its parent");
  CTUI_TEST_ASSERT(ctui_wm_outline_fold(&outline, 0) && outline.nrows == rows &&
                       ctui_wm_outline_node(&outline) == found,
                   "folding an open one closes it, the cursor stays");
  CTUI_TEST_ASSERT(ctui_wm_outline_fold(&outline, 0) &&
                       !strcmp(row(&outline, outline.cur), "        p.lead"),
                   "and once more: up to its parent");
  CTUI_TEST_ASSERT(ctui_wm_outline_fold(&outline, -1) &&
                       outline.nrows == rows - 3 &&
                       !strcmp(row(&outline, outline.cur), "        p.lead"),
                   "a flip closes it");
  CTUI_TEST_ASSERT(!ctui_wm_outline_move(&outline, -100) || outline.cur == 0,
                   "moves clamp at the top");
  ctui_wm_outline_move(&outline, 1000);
  CTUI_TEST_ASSERT(outline.cur == outline.nrows - 1, "and the bottom");
  CTUI_TEST_ASSERT(!ctui_wm_outline_reveal(&outline, 0) &&
                       !ctui_wm_outline_reveal(&outline, dom->nnodes),
                   "no reveal for the document or past the nodes");
  ctui_wm_outline_free(&outline);
  ctui_wm_outline_set(&outline, NULL);
  CTUI_TEST_ASSERT(outline.nrows == 0 && ctui_wm_outline_node(&outline) == -1 &&
                       !ctui_wm_outline_fold(&outline, 1),
                   "no tree, an empty outline");
  ctui_wm_outline_free(&outline);

  /* a fragment (a mail's): its top elements, each opened */
  const char *flat_html = "<p>a</p><div><p>b</p></div>";
  CMARKUP_DOM *flat_dom = cmarkup_dom_parse(flat_html, strlen(flat_html));

  ctui_wm_outline_set(&outline, flat_dom);
  CTUI_TEST_ASSERT(outline.nrows == 4 && !strcmp(row(&outline, 2), "div") &&
                       !strcmp(row(&outline, 3), "  p"),
                   "a fragment's top elements open (%d)", outline.nrows);
  ctui_wm_outline_free(&outline);
  cmarkup_dom_free(flat_dom);

  CTUI_BUF buf = {0};
  const char *label_html = "<div id=x class='a   b\tc' title=t>"
                           "0123456789012345678901234567890</div>";
  CMARKUP_DOM *label_dom = cmarkup_dom_parse(label_html, strlen(label_html));

  ctui_wm_inspect_label(label_dom, 1, 100, &buf);
  CTUI_TEST_ASSERT(buf.s && !strcmp(buf.s, "div#x.a.b.c"), "a label: %s",
                   buf.s);
  free(buf.s);
  buf = (CTUI_BUF){0};
  ctui_wm_inspect_label(label_dom, 2, 10, &buf);
  CTUI_TEST_ASSERT(buf.s && !strcmp(buf.s, "\"0123456789…\""), "a text cut: %s",
                   buf.s);
  free(buf.s);
  cmarkup_dom_free(label_dom);
  cmarkup_dom_free(dom);
}

static const char *q(const CMARKUP_DOM *dom, const char *sel, int how,
                     const char *attr, int *count) {
  static char out[2000];
  CTUI_BUF buf = {0};
  char err[200];

  *count = ctui_wm_inspect_query(dom, sel, how, attr, &buf, err, sizeof err);
  snprintf(out, sizeof out, "%s", *count < 0 ? err : buf.s ? buf.s : "");
  free(buf.s);

  return out;
}

static void test_query(void) {
  CMARKUP_DOM *dom = cmarkup_dom_parse(PAGE, strlen(PAGE));
  int count;
  const char *out = q(dom, "p", CTUI_WM_QUERY_TEXT, NULL, &count);

  CTUI_TEST_ASSERT(count == 3 &&
                       !strcmp(out, "First bold para.\nSecond\n& more\n"),
                   "text, a line each: %d '%s'", count, out);
  out = q(dom, "main", CTUI_WM_QUERY_TEXT, NULL, &count);
  CTUI_TEST_ASSERT(count == 1 && !strstr(out, "var x"), "no script text: '%s'",
                   out);
  out = q(dom, "li:last-child", CTUI_WM_QUERY_HTML, NULL, &count);
  CTUI_TEST_ASSERT(count == 1 && !strcmp(out, "<li>three\n"),
                   "HTML as written (an item without its end tag): '%s'", out);
  out = q(dom, "p", CTUI_WM_QUERY_ATTR, "class", &count);
  CTUI_TEST_ASSERT(count == 3 && !strcmp(out, "lead\n"),
                   "an attribute, where it's there: '%s'", out);
  out = q(dom, "li:nth-child(2)", CTUI_WM_QUERY_PATH, NULL, &count);
  CTUI_TEST_ASSERT(
      count == 1 &&
          !strcmp(out, "#wrap > main > ul:nth-child(5) > li:nth-child(2)\n"),
      "a path: '%s'", out);
  out = q(dom, "ul", CTUI_WM_QUERY_TREE, NULL, &count);
  CTUI_TEST_ASSERT(!strcmp(out,
                           "ul\n  li\n    \"one\"\n  li\n    \"two\"\n  li\n"
                           "    \"three\"\n"),
                   "a tree: '%s'", out);
  out = q(dom, "p:", CTUI_WM_QUERY_TEXT, NULL, &count);
  CTUI_TEST_ASSERT(count == -1 &&
                       !strcmp(out, "a pseudo-class name expected at 3"),
                   "a mistake said: '%s'", out);
  out = q(dom, "table", CTUI_WM_QUERY_TEXT, NULL, &count);
  CTUI_TEST_ASSERT(count == 0 && !strcmp(out, ""), "no match, nothing out");
  cmarkup_dom_free(dom);
}

static void test_lines(void) {
  CMARKUP_MARKUP *markup = cmarkup_html(PAGE, strlen(PAGE));
  const CMARKUP_DOM *dom = cmarkup_dom(markup);
  CTUI_TEST_ASSERT(dom != NULL && cmarkup_dom(NULL) == NULL,
                   "an HTML document keeps its tree");
  CMARKUP_LINES lines = {0};
  cmarkup_layout(markup, 40, &lines);
  int a;
  int b;
  int found_at = find(dom, "li:nth-child(2)");
  CTUI_TEST_ASSERT(
      cmarkup_node_lines(markup, &lines, found_at, &a, &b) && a == b &&
          strstr(lines.text + lines.runs[lines.lines[a].run].off, "two"),
      "an item's line (%d-%d)", a, b);
  int list_elem = find(dom, "ul");
  int ua;
  int ub;
  CTUI_TEST_ASSERT(cmarkup_node_lines(markup, &lines, list_elem, &ua, &ub) &&
                       ub - ua == 2 && ua < a && ub > a,
                   "the list's lines hold it (%d-%d)", ua, ub);

  int bold = find(dom, "b");
  int from;
  int to;
  CTUI_TEST_ASSERT(
      cmarkup_node_spans(markup, bold, &from, &to) && to == from + 1,
      "<b> its own span, not joined to its neighbours (%d-%d)", from, to);
  CTUI_TEST_ASSERT(
      !cmarkup_node_lines(markup, &lines, find(dom, "title"), &a, &b) &&
          !cmarkup_node_lines(markup, &lines, find(dom, "script"), &a, &b),
      "what isn't shown has no lines");
  CTUI_TEST_ASSERT(!cmarkup_node_lines(markup, &lines, -1, &a, &b) &&
                       !cmarkup_node_lines(markup, &lines, 100000, &a, &b),
                   "nor a node that isn't there");

  /* marked in the view: that text in the selection's colours, scrolled
   * to it */
  CTUI_WM_MARKUP_VIEW view = {.sel = -1};
  ctui_wm_markup_view_set(&view, markup);
  CTUI_COMPOSITOR *comp = ctui_compositor_create(4, 40);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 40, 4, &view, ctui_wm_markup_view_render, NULL);

  ctui_widget_init(&widget, comp);
  ctui_wm_markup_view_render(&widget, comp);
  CTUI_TEST_ASSERT(ctui_wm_markup_view_node(&view, found_at) && view.top > 0,
                   "marked and scrolled to (top %d)", view.top);
  ctui_wm_markup_view_render(&widget, comp);
  const CTUI_STYLE *style = ctui_style_of(NULL);
  int found = 0;

  for (int r = 0; r < 4; r++) {
    for (int c = 0; c < 38; c++) {
      const CTUI_CELL *x = &comp->cells[r * 40 + c];
      if (x->ch == 't' && comp->cells[r * 40 + c + 1].ch == 'w') {
        found = x->bg == style->sel_bg && x->fg == style->sel_fg;
      }
    }
  }

  CTUI_TEST_ASSERT(found, "the marked item drawn selected");
  CTUI_TEST_ASSERT(!ctui_wm_markup_view_node(&view, find(dom, "script")) &&
                       view.mark_from == view.mark_to,
                   "marking what isn't shown: no mark");
  ctui_wm_markup_view_free(&view);
  ctui_compositor_free(comp);
  cmarkup_lines_free(&lines);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_outline();
  test_query();
  test_lines();

  return ctui_test_summary();
}
