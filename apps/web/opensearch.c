/* strncasecmp is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "opensearch.h"

#include "base/json.h"
#include "markup/xml.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* the token's name without its prefix ("os:Url" -> "Url") is name */
static int local_is(const CTUI_WM_XML *x, const char *name) {
  const char *n = x->name;
  size_t len = x->name_len;
  const char *colon = memchr(n, ':', len);
  if (colon) {
    len -= (size_t)(colon + 1 - n);
    n = colon + 1;
  }
  return strlen(name) == len && !strncasecmp(n, name, len);
}

/* the OPEN token's attribute, entities decoded, into out ("" if none) */
static void attr(const CTUI_WM_XML *x, const char *name, char *out,
                 size_t cap) {
  const char *v;
  size_t len;
  out[0] = '\0';
  if (!ctui_wm_xml_attr(x, name, &v, &len)) {
    return;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_xml_unescape(v, len, &b);
  snprintf(out, cap, "%s", b.s ? b.s : "");
  free(b.s);
}

/* the element's text, trimmed, into out */
static void text(CTUI_WM_XML *x, char *out, size_t cap) {
  CTUI_WM_BUF b = {0};
  ctui_wm_xml_content(x, 0, &b);
  const char *s = b.s ? b.s : "";
  while (isspace((unsigned char)*s)) {
    s++;
  }
  size_t n = strlen(s);
  while (n > 0 && isspace((unsigned char)s[n - 1])) {
    n--;
  }
  snprintf(out, cap, "%.*s", (int)n, s);
  free(b.s);
}

/* the root element: 1 = OpenSearch, 2 = Mozilla's, 0 = neither */
static int root(CTUI_WM_XML *x) {
  for (int t; (t = ctui_wm_xml_next(x)) != CTUI_WM_XML_END;) {
    if (t == CTUI_WM_XML_OPEN) {
      return local_is(x, "OpenSearchDescription") ? 1
             : local_is(x, "SearchPlugin")        ? 2
                                                  : 0;
    }
  }
  return 0;
}

int ctui_wm_opensearch_is(const char *s, size_t n) {
  CTUI_WM_XML x;
  ctui_wm_xml_init(&x, s, n);
  return root(&x) != 0;
}

/* appends s percent-encoded where a URL can't take it as it is */
static void enc(CTUI_WM_BUF *b, const char *s) {
  for (; *s; s++) {
    unsigned char c = (unsigned char)*s;
    if (c > ' ' && c < 0x7f && !strchr("\"#%&+<>\\^`|", c)) {
      ctui_wm_buf_add(b, s, 1);
    } else {
      ctui_wm_buf_printf(b, "%%%02X", c);
    }
  }
}

int ctui_wm_opensearch_template(const char *t, char *out, size_t cap) {
  static const struct {
    const char *name, *value;
  } fill[] = {{"inputEncoding", "UTF-8"}, {"outputEncoding", "UTF-8"},
              {"language", "*"},          {"count", "20"},
              {"startIndex", "1"},        {"startPage", "1"}};
  CTUI_WM_BUF b = {0};
  int ok = 1, query = 0;
  for (const char *p = t; *p && ok;) {
    if (!strncmp(p, "{{{s}}}", 7) || !strncmp(p, "%s", 2)) {
      ctui_wm_buf_add(&b, "{q}", 3);
      p += p[0] == '%' ? 2 : 7;
      query = 1;
      continue;
    }
    if (*p != '{') {
      ctui_wm_buf_add(&b, p++, 1);
      continue;
    }
    const char *end = strchr(p, '}');
    if (!end) {
      ctui_wm_buf_add(&b, p++, 1);
      continue;
    }
    char name[64];
    size_t len = (size_t)(end - p - 1);
    snprintf(name, sizeof name, "%.*s", (int)(len < 63 ? len : 63), p + 1);
    p = end + 1;
    if (!strcmp(name, "searchTerms") || !strcmp(name, "q")) {
      ctui_wm_buf_add(&b, "{q}", 3);
      query = 1;
      continue;
    }
    if (len && name[strlen(name) - 1] == '?') {
      continue; /* optional: left empty */
    }
    const char *colon = strchr(name, ':');
    const char *local = colon ? colon + 1 : name;
    size_t i = 0;
    while (i < sizeof fill / sizeof *fill && strcmp(local, fill[i].name)) {
      i++;
    }
    ok = i < sizeof fill / sizeof *fill;
    if (ok) {
      ctui_wm_buf_add(&b, fill[i].value, strlen(fill[i].value));
    }
  }
  ok = ok && query && b.s && b.len < cap;
  snprintf(out, cap, "%s", ok ? b.s : "");
  free(b.s);
  return ok ? 0 : -1;
}

/* a <Url> (and, Mozilla's, its <Param>s) as a sites.h template into out:
 * 0, or -1 (a POST, a parameter it can't fill) */
static int url_of(CTUI_WM_XML *x, int moz, char *out, size_t cap) {
  char method[16], tmpl[2048];
  attr(x, "method", method, sizeof method);
  attr(x, "template", tmpl, sizeof tmpl);
  int self = x->self, post = method[0] && strcasecmp(method, "get");
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_add(&b, tmpl, strlen(tmpl));
  int params = strchr(tmpl, '?') != NULL;
  for (int t, depth = 0;
       !self && (t = ctui_wm_xml_next(x)) != CTUI_WM_XML_END;) {
    if (t == CTUI_WM_XML_CLOSE && local_is(x, "Url") && depth-- == 0) {
      break;
    }
    if (t != CTUI_WM_XML_OPEN) {
      continue;
    }
    if (local_is(x, "Url") && !x->self) {
      depth++;
    }
    if (!moz || !local_is(x, "Param")) {
      continue;
    }
    char name[128], value[512];
    attr(x, "name", name, sizeof name);
    attr(x, "value", value, sizeof value);
    if (!name[0]) {
      continue;
    }
    ctui_wm_buf_add(&b, params++ ? "&" : "?", 1);
    enc(&b, name);
    ctui_wm_buf_add(&b, "=", 1);
    /* the value's parameters stay {x}: the template reads them next */
    for (const char *v = value; *v;) {
      size_t lit = strcspn(v, "{");
      char part[512];
      snprintf(part, sizeof part, "%.*s", (int)lit, v);
      enc(&b, part);
      v += lit;
      if (*v) {
        size_t p = strcspn(v, "}");
        ctui_wm_buf_add(&b, v, v[p] ? p + 1 : p);
        v += v[p] ? p + 1 : p;
      }
    }
  }
  int rc = post || !tmpl[0] ||
                   ctui_wm_opensearch_template(b.s ? b.s : "", out, cap) != 0
               ? -1
               : 0;
  free(b.s);
  return rc;
}

int ctui_wm_opensearch_parse(const char *s, size_t n, CTUI_WM_OPENSEARCH *o,
                             char *err, size_t err_cap) {
  *o = (CTUI_WM_OPENSEARCH){0};
  CTUI_WM_XML x;
  ctui_wm_xml_init(&x, s, n);
  int kind = root(&x);
  if (!kind) {
    snprintf(err, err_cap, "not an OpenSearch description");
    return -1;
  }
  int moz = kind == 2;
  for (int t; (t = ctui_wm_xml_next(&x)) != CTUI_WM_XML_END;) {
    if (t != CTUI_WM_XML_OPEN) {
      continue;
    }
    if (local_is(&x, "ShortName")) {
      text(&x, o->name, sizeof o->name);
    } else if (local_is(&x, "InputEncoding")) {
      text(&x, o->charset, sizeof o->charset);
    } else if (local_is(&x, "SearchForm")) {
      text(&x, o->form, sizeof o->form);
    } else if (local_is(&x, "Url")) {
      char type[128], rel[64], t2[2048];
      attr(&x, "type", type, sizeof type);
      attr(&x, "rel", rel, sizeof rel);
      if (url_of(&x, moz, t2, sizeof t2) != 0) {
        continue;
      }
      char *dst = NULL;
      size_t cap = 0;
      if (!strncasecmp(type, "application/x-suggestions+json", 30)) {
        dst = o->suggest, cap = sizeof o->suggest;
      } else if (!strncasecmp(type, "application/rss+xml", 19) ||
                 !strncasecmp(type, "application/atom+xml", 20)) {
        dst = o->feed, cap = sizeof o->feed;
      } else if ((!type[0] || !strncasecmp(type, "text/html", 9)) &&
                 (!rel[0] || strstr(rel, "results"))) {
        dst = o->url, cap = sizeof o->url;
      }
      if (dst && !dst[0]) {
        snprintf(dst, cap, "%s", t2);
      }
    }
  }
  if (!strcasecmp(o->charset, "UTF-8") || !strcasecmp(o->charset, "UTF8")) {
    o->charset[0] = '\0';
  }
  if (!o->url[0]) {
    snprintf(err, err_cap,
             "no results page it can open (a GET text/html "
             "<Url>)");
    return -1;
  }
  if (!o->name[0]) {
    snprintf(o->name, sizeof o->name, "search");
  }
  return 0;
}
