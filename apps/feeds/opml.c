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
  const char *value;
  size_t len;

  out[0] = '\0';
  if (!ctui_xml_attr(x, name, &value, &len)) {
    return;
  }

  CTUI_BUF buf = {0};
  ctui_xml_unescape(value, len, cmarkup_entity, &buf);

  if (buf.s) {
    snprintf(out, cap, "%s", buf.s);
  }

  free(buf.s);
}

int ctui_wm_feeds_opml_read(const char *doc, size_t len, SUBS *subs, char *err,
                            size_t err_cap) {
  CTUI_XML x;
  ctui_xml_init(&x, doc, len);
  x.entity = cmarkup_entity;
  /* the folder: the outermost open outline without an xmlUrl, opened at
   * depth folder_at */
  int depth = 0;
  int folder_at = -1;
  int any = 0;
  int added = 0;
  char folder[512] = "";
  char url[4096];
  char name[512];
  int token;

  while ((token = ctui_xml_next(&x)) != CTUI_XML_END) {
    if (token == CTUI_XML_OPEN && ctui_xml_is(&x, "opml")) {
      any = 1;
    }

    if (token == CTUI_XML_CLOSE && ctui_xml_is(&x, "outline")) {
      if (depth > 0 && --depth == folder_at) {
        folder_at = -1;
        folder[0] = '\0';
      }

      continue;
    }

    if (token != CTUI_XML_OPEN || !ctui_xml_is(&x, "outline")) {
      continue;
    }

    opml_attr(&x, "xmlUrl", url, sizeof url);
    opml_attr(&x, "title", name, sizeof name);

    if (!name[0]) {
      opml_attr(&x, "text", name, sizeof name);
    }

    if (url[0]) {
      if (ctui_wm_feeds_subs_find(subs, url) < 0) {
        if (ctui_wm_feeds_subs_add(subs, url, "", folder) != 0) {
          snprintf(err, err_cap, "out of memory");
          return -1;
        }

        added++;
      }
    }

    else if (folder_at < 0 && !x.self) {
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

static int edit_import(SUBS *subs, void *ctx, char *err, size_t err_cap) {
  IMPORT *import = ctx;
  import->added =
      ctui_wm_feeds_opml_read(import->doc, import->n, subs, err, err_cap);
  return import->added < 0 ? -1 : 0;
}

int ctui_wm_feeds_opml_import(CTUI_WM_FEEDS *feeds, const char *doc, size_t len,
                              char *err, size_t err_cap) {
  IMPORT import = {doc, len, 0};
  if (ctui_wm_feeds_subs_edit(feeds, edit_import, &import, err, err_cap) != 0) {
    return -1;
  }

  return import.added;
}

static void xml_attr_esc(CTUI_BUF *buf, const char *text) {
  for (; *text; text++) {
    switch (*text) {
    case '&':
      ctui_wm_feeds_put(buf, "&amp;");
      break;
    case '<':
      ctui_wm_feeds_put(buf, "&lt;");
      break;
    case '>':
      ctui_wm_feeds_put(buf, "&gt;");
      break;
    case '"':
      ctui_wm_feeds_put(buf, "&quot;");
      break;
    case '\n':
      ctui_wm_feeds_put(buf, "&#10;");
      break;
    default:
      ctui_buf_add(buf, text, 1);
    }
  }
}

static void opml_feed(CTUI_BUF *buf, const CTUI_WM_FEEDS_FEED *feed,
                      const char *indent) {
  ctui_buf_printf(buf, "%s<outline type=\"rss\" text=\"", indent);
  xml_attr_esc(buf, ctui_wm_feeds_label(feed));
  ctui_wm_feeds_put(buf, "\" xmlUrl=\"");
  xml_attr_esc(buf, feed->url);

  if (feed->site && feed->site[0]) {
    ctui_wm_feeds_put(buf, "\" htmlUrl=\"");
    xml_attr_esc(buf, feed->site);
  }

  ctui_wm_feeds_put(buf, "\"/>\n");
}

int ctui_wm_feeds_opml_export(const CTUI_WM_FEEDS *feeds, char **out) {
  CTUI_BUF buf = {0};
  ctui_wm_feeds_put(&buf, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                          "<opml version=\"2.0\">\n<head><title>ctui-feeds"
                          "</title></head>\n<body>\n");

  for (int i = 0; i < feeds->n; i++) {
    if (!feeds->feeds[i].folder[0]) {
      opml_feed(&buf, &feeds->feeds[i], "");
    }
  }

  /* each folder once, in the order its first feed came */
  for (int i = 0; i < feeds->n; i++) {
    const char *folder = feeds->feeds[i].folder;
    int first = folder[0] != '\0';

    for (int j = 0; first && j < i; j++) {
      first = strcmp(feeds->feeds[j].folder, folder) != 0;
    }

    if (!first) {
      continue;
    }

    ctui_wm_feeds_put(&buf, "<outline text=\"");
    xml_attr_esc(&buf, folder);
    ctui_wm_feeds_put(&buf, "\">\n");

    for (int j = i; j < feeds->n; j++) {
      if (!strcmp(feeds->feeds[j].folder, folder)) {
        opml_feed(&buf, &feeds->feeds[j], "  ");
      }
    }

    ctui_wm_feeds_put(&buf, "</outline>\n");
  }

  ctui_wm_feeds_put(&buf, "</body>\n</opml>\n");
  *out = buf.s;
  return buf.s ? 0 : -1;
}
