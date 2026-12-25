/* strncasecmp is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "opensearch.h"

#include "markup/markup.h"
#include "json/buf.h"
#include "json/xml.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* the token's name without its prefix ("os:Url" -> "Url") is name */
static int local_is(const CTUI_XML *x, const char *name) {
  const char *tag_name = x->name;
  size_t len = x->name_len;
  const char *colon = memchr(tag_name, ':', len);

  if (colon) {
    len -= (size_t)(colon + 1 - tag_name);
    tag_name = colon + 1;
  }

  return strlen(name) == len && !strncasecmp(tag_name, name, len);
}

/* the OPEN token's attribute, entities decoded, into out ("" if none) */
static void attr(const CTUI_XML *x, const char *name, char *out, size_t cap) {
  const char *value;
  size_t len;

  out[0] = '\0';
  if (!ctui_xml_attr(x, name, &value, &len)) {
    return;
  }

  CTUI_BUF buf = {0};
  ctui_xml_unescape(value, len, cmarkup_entity, &buf);
  snprintf(out, cap, "%s", buf.s ? buf.s : "");
  free(buf.s);
}

/* the element's text, trimmed, into out */
static void text(CTUI_XML *x, char *out, size_t cap) {
  CTUI_BUF buf = {0};
  ctui_xml_content(x, 0, &buf);
  const char *text = buf.s ? buf.s : "";

  while (isspace((unsigned char)*text)) {
    text++;
  }

  size_t len = strlen(text);
  while (len > 0 && isspace((unsigned char)text[len - 1])) {
    len--;
  }

  snprintf(out, cap, "%.*s", (int)len, text);
  free(buf.s);
}

/* the root element: 1 = OpenSearch, 2 = Mozilla's, 0 = neither */
static int root(CTUI_XML *x) {
  for (int token; (token = ctui_xml_next(x)) != CTUI_XML_END;) {
    if (token == CTUI_XML_OPEN) {
      return local_is(x, "OpenSearchDescription") ? 1
             : local_is(x, "SearchPlugin")        ? 2
                                                  : 0;
    }
  }

  return 0;
}

int ctui_wm_opensearch_is(const char *text, size_t len) {
  CTUI_XML x;
  ctui_xml_init(&x, text, len);
  x.entity = cmarkup_entity;

  return root(&x) != 0;
}

/* appends `text` percent-encoded where a URL can't take it as it is */
static void enc(CTUI_BUF *buf, const char *text) {
  for (; *text; text++) {
    unsigned char ch = (unsigned char)*text;
    if (ch > ' ' && ch < 0x7f && !strchr("\"#%&+<>\\^`|", ch)) {
      ctui_buf_add(buf, text, 1);
    }

    else {
      ctui_buf_printf(buf, "%%%02X", ch);
    }
  }
}

int ctui_wm_opensearch_template(const char *text, char *out, size_t cap) {
  static const struct {
    const char *name, *value;
  } fill[] = {{"inputEncoding", "UTF-8"}, {"outputEncoding", "UTF-8"},
              {"language", "*"},          {"count", "20"},
              {"startIndex", "1"},        {"startPage", "1"}};
  CTUI_BUF buf = {0};
  int ok = 1;
  int query = 0;

  for (const char *cur = text; *cur && ok;) {
    if (!strncmp(cur, "{{{s}}}", 7) || !strncmp(cur, "%s", 2)) {
      ctui_buf_add(&buf, "{q}", 3);
      cur += cur[0] == '%' ? 2 : 7;
      query = 1;
      continue;
    }

    if (*cur != '{') {
      ctui_buf_add(&buf, cur++, 1);
      continue;
    }

    const char *end = strchr(cur, '}');
    if (!end) {
      ctui_buf_add(&buf, cur++, 1);
      continue;
    }

    char name[64];
    size_t len = (size_t)(end - cur - 1);

    snprintf(name, sizeof name, "%.*s", (int)(len < 63 ? len : 63), cur + 1);
    cur = end + 1;

    if (!strcmp(name, "searchTerms") || !strcmp(name, "q")) {
      ctui_buf_add(&buf, "{q}", 3);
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
      ctui_buf_add(&buf, fill[i].value, strlen(fill[i].value));
    }
  }

  ok = ok && query && buf.s && buf.len < cap;
  snprintf(out, cap, "%s", ok ? buf.s : "");
  free(buf.s);

  return ok ? 0 : -1;
}

/* a <Url> (and, Mozilla's, its <Param>s) as a sites.h template into out:
 * 0, or -1 (a POST, a parameter it can't fill) */
static int url_of(CTUI_XML *x, int moz, char *out, size_t cap) {
  char method[16];
  char tmpl[2048];

  attr(x, "method", method, sizeof method);
  attr(x, "template", tmpl, sizeof tmpl);
  int self = x->self;
  int post = method[0] && strcasecmp(method, "get");
  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, tmpl, strlen(tmpl));
  int params = strchr(tmpl, '?') != NULL;

  for (int token, depth = 0;
       !self && (token = ctui_xml_next(x)) != CTUI_XML_END;) {
    if (token == CTUI_XML_CLOSE && local_is(x, "Url") && depth-- == 0) {
      break;
    }

    if (token != CTUI_XML_OPEN) {
      continue;
    }

    if (local_is(x, "Url") && !x->self) {
      depth++;
    }

    if (!moz || !local_is(x, "Param")) {
      continue;
    }

    char name[128];
    char value[512];

    attr(x, "name", name, sizeof name);
    attr(x, "value", value, sizeof value);

    if (!name[0]) {
      continue;
    }

    ctui_buf_add(&buf, params++ ? "&" : "?", 1);
    enc(&buf, name);
    ctui_buf_add(&buf, "=", 1);

    /* the value's parameters stay {x}: the template reads them next */
    for (const char *val = value; *val;) {
      size_t lit = strcspn(val, "{");
      char part[512];

      snprintf(part, sizeof part, "%.*s", (int)lit, val);
      enc(&buf, part);
      val += lit;

      if (*val) {
        size_t len = strcspn(val, "}");
        ctui_buf_add(&buf, val, val[len] ? len + 1 : len);
        val += val[len] ? len + 1 : len;
      }
    }
  }

  int rc =
      post || !tmpl[0] ||
              ctui_wm_opensearch_template(buf.s ? buf.s : "", out, cap) != 0
          ? -1
          : 0;
  free(buf.s);
  return rc;
}

int ctui_wm_opensearch_parse(const char *str, size_t len,
                             CTUI_WM_OPENSEARCH *opensearch, char *err,
                             size_t err_cap) {
  *opensearch = (CTUI_WM_OPENSEARCH){0};
  CTUI_XML x;
  ctui_xml_init(&x, str, len);
  x.entity = cmarkup_entity;
  int kind = root(&x);

  if (!kind) {
    snprintf(err, err_cap, "not an OpenSearch description");
    return -1;
  }

  int moz = kind == 2;
  for (int token; (token = ctui_xml_next(&x)) != CTUI_XML_END;) {
    if (token != CTUI_XML_OPEN) {
      continue;
    }

    if (local_is(&x, "ShortName")) {
      text(&x, opensearch->name, sizeof opensearch->name);
    }

    else if (local_is(&x, "InputEncoding")) {
      text(&x, opensearch->charset, sizeof opensearch->charset);
    }

    else if (local_is(&x, "SearchForm")) {
      text(&x, opensearch->form, sizeof opensearch->form);
    }

    else if (local_is(&x, "Url")) {
      char type[128];
      char rel[64];
      char url_text[2048];

      attr(&x, "type", type, sizeof type);
      attr(&x, "rel", rel, sizeof rel);

      if (url_of(&x, moz, url_text, sizeof url_text) != 0) {
        continue;
      }

      char *dst = NULL;
      size_t cap = 0;

      if (!strncasecmp(type, "application/x-suggestions+json", 30)) {
        dst = opensearch->suggest;
        cap = sizeof opensearch->suggest;
      }

      else if (!strncasecmp(type, "application/rss+xml", 19) ||
               !strncasecmp(type, "application/atom+xml", 20)) {
        dst = opensearch->feed;
        cap = sizeof opensearch->feed;
      }

      else if ((!type[0] || !strncasecmp(type, "text/html", 9)) &&
               (!rel[0] || strstr(rel, "results"))) {
        dst = opensearch->url;
        cap = sizeof opensearch->url;
      }

      if (dst && !dst[0]) {
        snprintf(dst, cap, "%s", url_text);
      }
    }
  }

  if (!strcasecmp(opensearch->charset, "UTF-8") ||
      !strcasecmp(opensearch->charset, "UTF8")) {
    opensearch->charset[0] = '\0';
  }

  if (!opensearch->url[0]) {
    snprintf(err, err_cap,
             "no results page it can open (a GET text/html "
             "<Url>)");
    return -1;
  }

  if (!opensearch->name[0]) {
    snprintf(opensearch->name, sizeof opensearch->name, "search");
  }

  return 0;
}
