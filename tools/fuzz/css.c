/* the element tree and CSS (src/markup/dom.c, css.c, select.c, cascade.c;
 * ctui-web's inspect.c on top): input = a selector NUL an HTML document
 * NUL a style sheet. The tree's links and offsets checked, the selector
 * matched on every element, and each match's path (dom_path) picking out
 * that element alone; the outline revealing each match; the sheet (and
 * the page's own <style>s, the sheet again for each it links to) cascaded
 * over the tree, the first elements' rules explained (selectors written
 * out); the sheet also as a user's for a page at the selector's text
 * taken as its URL (@-moz-document's blocks judged on it). */
#include "fuzz.h"

#include "markup/css.h"
#include "markup/dom.h"
#include "web/inspect.h"

#include "ctui.h"

static void check_tree(const CMARKUP_DOM *dom) {
  FUZZ_CHECK(dom->nnodes >= 1 && dom->nodes[0].parent == -1, "the document");
  for (int i = 0; i < dom->nnodes; i++) {
    const CMARKUP_DOM_NODE *node = &dom->nodes[i];
    FUZZ_CHECK((size_t)node->off + node->len <= dom->len,
               "node %d past the end", i);
    FUZZ_CHECK(i == 0 || (node->parent >= 0 && node->parent < i),
               "node %d's parent %d", i, node->parent);
    FUZZ_CHECK(node->next < 0 || dom->nodes[node->next].prev == i,
               "node %d's next", i);
    FUZZ_CHECK(node->first < 0 || dom->nodes[node->first].parent == i,
               "node %d's first child", i);
    FUZZ_CHECK(node->attr + node->nattr <= (uint32_t)dom->nattrs,
               "node %d's attrs", i);
    FUZZ_CHECK(node->name < dom->pool.len, "node %d's name", i);
  }

  for (int attr_at = 0; attr_at < dom->nattrs; attr_at++) {
    FUZZ_CHECK((size_t)dom->attrs[attr_at].raw + dom->attrs[attr_at].raw_len <=
                   dom->len,
               "attribute %d's value", attr_at);
  }
}

/* every linked or imported sheet is the input's (not NUL-terminated) */
typedef struct {
  const char *s;
  size_t n;
} LINKED;

static const char *linked_get(void *ctx, const char *from, const char *href,
                              size_t *len, const char **url) {
  const LINKED *linked = ctx;
  (void)from;
  FUZZ_CHECK(href && *href, "a linked sheet without an href");
  *len = linked->n;
  *url = href;

  return linked->s;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static int init;
  if (!init) {
    ctui_log_init(0);
    init = 1;
  }

  const uint8_t *nul = memchr(data, 0, size);
  size_t suffix_len = nul ? (size_t)(nul - data) : size;

  if (suffix_len > 512) {
    return 0;
  }

  char *sel = malloc(suffix_len + 1);
  memcpy(sel, data, suffix_len);
  sel[suffix_len] = '\0';
  const uint8_t *rest = nul ? nul + 1 : data + size;
  size_t rest_len = (size_t)(data + size - rest);
  const uint8_t *nul2 = memchr(rest, 0, rest_len);
  size_t head_len = nul2 ? (size_t)(nul2 - rest) : rest_len;
  char *html = malloc(head_len ? head_len : 1);
  memcpy(html, rest, head_len);
  size_t comment_len = nul2 ? rest_len - head_len - 1 : 0;
  char *css = malloc(comment_len ? comment_len : 1);
  memcpy(css, nul2 ? nul2 + 1 : rest, comment_len);
  CMARKUP_DOM *dom = cmarkup_dom_parse(html, head_len);

  free(html);
  if (dom) {
    check_tree(dom);
    CMARKUP_CSS_MEDIA media = {.width = 640, .height = 400};
    CMARKUP_CSS_SHEET *sheets[2] = {
        cmarkup_css_page_sheet(dom, &media),
        cmarkup_css_sheet_parse_doc(css, comment_len, &media, sel)};
    LINKED linked = {css, comment_len};
    CMARKUP_CSS_SHEET **all = NULL;
    int arg_count = cmarkup_css_page_sheets(
        dom, &media, &(CMARKUP_CSS_LINKED){.get = linked_get, .ctx = &linked},
        &all);
    CMARKUP_CSS_STYLES st;

    if (arg_count >= 0 &&
        cmarkup_css_cascade(dom, all, arg_count, &media, &st) == 0) {
      FUZZ_CHECK(st.n == dom->nnodes, "styles (linked) for %d of %d nodes",
                 st.n, dom->nnodes);
      cmarkup_css_styles_free(&st);
    }

    /* the dev console's Styles for the first few elements */
    for (int elem = 1, k = 0; arg_count >= 0 && elem < dom->nnodes && k < 3;
         elem++) {
      if (dom->nodes[elem].type == CMARKUP_DOM_ELEM) {
        CTUI_BUF why = {0};
        FUZZ_CHECK(
            cmarkup_css_explain(dom, all, arg_count, &media, elem, &why) == 0,
            "no explanation for element %d", elem);
        free(why.s);
        k++;
      }
    }

    cmarkup_css_sheets_free(all, arg_count > 0 ? arg_count : 0);
    if (cmarkup_css_cascade(dom, sheets, 2, &media, &st) == 0) {
      FUZZ_CHECK(st.n == dom->nnodes, "styles for %d of %d nodes", st.n,
                 dom->nnodes);
      for (int i = 0; i < st.n; i++) {
        FUZZ_CHECK(st.el[i].before < st.text.len &&
                       st.el[i].after < st.text.len &&
                       st.el[i].display <= CMARKUP_CSS_NONE,
                   "node %d's style", i);
      }

      cmarkup_css_styles_free(&st);
    }

    cmarkup_css_sheet_free(sheets[0]);
    cmarkup_css_sheet_free(sheets[1]);
  }

  free(css);
  char err[256];
  CMARKUP_CSS_SEL *css_sel = cmarkup_css_sel_parse(sel, err, sizeof err);

  if (css_sel == NULL) {
    FUZZ_CHECK(err[0], "a refused selector without a reason");
  }

  if (css_sel && dom) {
    int *matched;
    int count = cmarkup_css_select(css_sel, dom, 0, &matched);
    CTUI_WM_OUTLINE outline = {0};

    ctui_wm_outline_set(&outline, dom);
    for (int i = 0; i < count && i < 16; i++) {
      FUZZ_CHECK(cmarkup_css_sel_match(css_sel, dom, matched[i]),
                 "a match that isn't");
      CTUI_BUF buf = {0};
      cmarkup_dom_path(dom, matched[i], &buf);
      CMARKUP_CSS_SEL *part_sel =
          cmarkup_css_sel_parse(buf.s ? buf.s : "", err, sizeof err);
      FUZZ_CHECK(part_sel, "path %s doesn't parse: %s", buf.s, err);
      int *part_matched;
      int part_count = cmarkup_css_select(part_sel, dom, 0, &part_matched);

      FUZZ_CHECK(part_count == 1 && part_matched[0] == matched[i],
                 "path %s: %d matches", buf.s, part_count);
      free(part_matched);
      cmarkup_css_sel_free(part_sel);
      free(buf.s);
      ctui_wm_outline_reveal(&outline, matched[i]);
      ctui_wm_outline_fold(&outline, i & 1);
      ctui_wm_outline_move(&outline, i - 3);
    }

    free(matched);
    ctui_wm_outline_free(&outline);
    CTUI_BUF out = {0};

    ctui_wm_inspect_query(dom, sel, CTUI_WM_QUERY_TREE, NULL, &out, err,
                          sizeof err);
    free(out.s);
  }

  cmarkup_css_sel_free(css_sel);
  cmarkup_dom_free(dom);
  free(sel);

  return 0;
}
