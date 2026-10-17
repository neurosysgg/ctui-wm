/* ctui-feeds' subscriptions as OPML, both ways (store.h) */
#include "store_internal.h"

#include "markup/markup.h"
#include "json/xml.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  const char *doc;
  size_t n;
  int added;
} IMPORT;

/* an OPEN outline's attribute, decoded, into out ("" if none) */
static void opml_attr(const CTUI_XML *x, const char *name, char *out,
                      size_t cap) {
  const char *v;
  size_t len;
  out[0] = '\0';
  if (!ctui_xml_attr(x, name, &v, &len)) {
    return;
  }
  CTUI_BUF b = {0};
  ctui_xml_unescape(v, len, ctui_wm_markup_entity, &b);
  if (b.s) {
    snprintf(out, cap, "%s", b.s);
  }
  free(b.s);
}

int ctui_wm_feeds_opml_read(const char *doc, size_t n, SUBS *l, char *err,
                            size_t err_cap) {
  CTUI_XML x;
  ctui_xml_init(&x, doc, n);
  x.entity = ctui_wm_markup_entity;
  /* the folder: the outermost open outline without an xmlUrl, opened at
   * depth folder_at */
  int depth = 0, folder_at = -1, any = 0, added = 0;
  char folder[512] = "", url[4096], name[512];
  int t;
  while ((t = ctui_xml_next(&x)) != CTUI_XML_END) {
    if (t == CTUI_XML_OPEN && ctui_xml_is(&x, "opml")) {
      any = 1;
    }
    if (t == CTUI_XML_CLOSE && ctui_xml_is(&x, "outline")) {
      if (depth > 0 && --depth == folder_at) {
        folder_at = -1;
        folder[0] = '\0';
      }
      continue;
    }
    if (t != CTUI_XML_OPEN || !ctui_xml_is(&x, "outline")) {
      continue;
    }
    opml_attr(&x, "xmlUrl", url, sizeof url);
    opml_attr(&x, "title", name, sizeof name);
    if (!name[0]) {
      opml_attr(&x, "text", name, sizeof name);
    }
    if (url[0]) {
      if (ctui_wm_feeds_subs_find(l, url) < 0) {
        if (ctui_wm_feeds_subs_add(l, url, "", folder) != 0) {
          snprintf(err, err_cap, "out of memory");
          return -1;
        }
        added++;
      }
    } else if (folder_at < 0 && !x.self) {
      snprintf(folder, sizeof folder, "%s", name);
      folder_at = depth;
    }
    depth += !x.self;
  }
  if (!any) {
    snprintf(err, err_cap, "not an OPML document");
    return -1;
  }
  return added;
}

static int edit_import(SUBS *l, void *ctx, char *err, size_t err_cap) {
  IMPORT *im = ctx;
  im->added = ctui_wm_feeds_opml_read(im->doc, im->n, l, err, err_cap);
  return im->added < 0 ? -1 : 0;
}

int ctui_wm_feeds_opml_import(CTUI_WM_FEEDS *s, const char *doc, size_t n,
                              char *err, size_t err_cap) {
  IMPORT im = {doc, n, 0};
  if (ctui_wm_feeds_subs_edit(s, edit_import, &im, err, err_cap) != 0) {
    return -1;
  }
  return im.added;
}

static void xml_attr_esc(CTUI_BUF *b, const char *s) {
  for (; *s; s++) {
    switch (*s) {
    case '&':
      ctui_wm_feeds_put(b, "&amp;");
      break;
    case '<':
      ctui_wm_feeds_put(b, "&lt;");
      break;
    case '>':
      ctui_wm_feeds_put(b, "&gt;");
      break;
    case '"':
      ctui_wm_feeds_put(b, "&quot;");
      break;
    case '\n':
      ctui_wm_feeds_put(b, "&#10;");
      break;
    default:
      ctui_buf_add(b, s, 1);
    }
  }
}

static void opml_feed(CTUI_BUF *b, const CTUI_WM_FEEDS_FEED *f,
                      const char *indent) {
  ctui_buf_printf(b, "%s<outline type=\"rss\" text=\"", indent);
  xml_attr_esc(b, ctui_wm_feeds_label(f));
  ctui_wm_feeds_put(b, "\" xmlUrl=\"");
  xml_attr_esc(b, f->url);
  if (f->site && f->site[0]) {
    ctui_wm_feeds_put(b, "\" htmlUrl=\"");
    xml_attr_esc(b, f->site);
  }
  ctui_wm_feeds_put(b, "\"/>\n");
}

int ctui_wm_feeds_opml_export(const CTUI_WM_FEEDS *s, char **out) {
  CTUI_BUF b = {0};
  ctui_wm_feeds_put(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                        "<opml version=\"2.0\">\n<head><title>ctui-feeds"
                        "</title></head>\n<body>\n");
  for (int i = 0; i < s->n; i++) {
    if (!s->feeds[i].folder[0]) {
      opml_feed(&b, &s->feeds[i], "");
    }
  }
  /* each folder once, in the order its first feed came */
  for (int i = 0; i < s->n; i++) {
    const char *fo = s->feeds[i].folder;
    int first = fo[0] != '\0';
    for (int j = 0; first && j < i; j++) {
      first = strcmp(s->feeds[j].folder, fo) != 0;
    }
    if (!first) {
      continue;
    }
    ctui_wm_feeds_put(&b, "<outline text=\"");
    xml_attr_esc(&b, fo);
    ctui_wm_feeds_put(&b, "\">\n");
    for (int j = i; j < s->n; j++) {
      if (!strcmp(s->feeds[j].folder, fo)) {
        opml_feed(&b, &s->feeds[j], "  ");
      }
    }
    ctui_wm_feeds_put(&b, "</outline>\n");
  }
  ctui_wm_feeds_put(&b, "</body>\n</opml>\n");
  *out = b.s;
  return b.s ? 0 : -1;
}
