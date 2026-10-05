/* ctui-web's own pages: a site's results and a wiki's articles
 * (results.h). */
/* memmem, strncasecmp: not C11 */
#define _GNU_SOURCE

#include "results.h"

#include "base/charset.h"
#include "web/feed.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* results asked of an API, and a text's length in a list */
#define RESULTS "30"
#define TEXT_MAX 400

/* --- matching a URL to a template --- */

static int hexval(char c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}

int ctui_wm_results_match(const char *tmpl, const char *mark,
                          const char *charset, const char *url, char *out,
                          size_t cap) {
  const char *m = strstr(tmpl, mark);
  if (!m || !cap) {
    return 0;
  }
  size_t pre = (size_t)(m - tmpl);
  const char *post = m + strlen(mark);
  size_t ul = strlen(url), pl = strlen(post);
  if (strstr(post, mark) || ul <= pre + pl || strncmp(url, tmpl, pre) != 0 ||
      strcmp(url + ul - pl, post) != 0) {
    return 0;
  }
  int in_query = memchr(tmpl, '?', pre) != NULL;
  const char *v = url + pre;
  size_t vn = ul - pre - pl;
  char *raw = malloc(vn + 1);
  if (!raw) {
    return 0;
  }
  size_t k = 0;
  for (size_t i = 0; i < vn; i++) {
    char c = v[i];
    if (c == '#' || (in_query ? c == '&' : c == '?')) {
      free(raw);
      return 0;
    }
    if (c == '%' && i + 2 < vn && hexval(v[i + 1]) >= 0 &&
        hexval(v[i + 2]) >= 0) {
      raw[k++] = (char)(hexval(v[i + 1]) * 16 + hexval(v[i + 2]));
      i += 2;
    } else {
      raw[k++] = in_query && c == '+' ? ' ' : c;
    }
  }
  CTUI_WM_BUF u = {0};
  if (charset && ctui_wm_charset_utf8(charset, raw, k, &u) == 0 && u.s) {
    free(raw);
    raw = u.s;
    k = u.len;
  } else {
    free(u.s);
  }
  int fits = k < cap && memchr(raw, '\0', k) == NULL;
  if (fits) {
    memcpy(out, raw, k);
    out[k] = '\0';
  }
  free(raw);
  return fits;
}

/* --- a result's fields --- */

static const CTUI_WM_JSON *path_get(const CTUI_WM_JSON *v, const char *path,
                                    size_t n) {
  while (v && n) {
    size_t seg = 0;
    while (seg < n && path[seg] != '.') {
      seg++;
    }
    char key[128];
    if (seg >= sizeof key) {
      return NULL;
    }
    memcpy(key, path, seg);
    key[seg] = '\0';
    if (v->type == CTUI_WM_JSON_ARRAY) {
      char *end;
      long i = strtol(key, &end, 10);
      v = seg && !*end && i >= 0 && i < v->count ? &v->items[i] : NULL;
    } else {
      v = ctui_wm_json_get(v, key);
    }
    path += seg;
    n -= seg;
    if (n) {
      path++;
      n--;
    }
  }
  return v;
}

static void scalar(const CTUI_WM_JSON *v, CTUI_WM_BUF *out) {
  if (v->type == CTUI_WM_JSON_STRING) {
    ctui_wm_buf_add(out, v->string, strlen(v->string));
  } else if (v->type == CTUI_WM_JSON_NUMBER) {
    double d = v->number;
    if (d == (double)(long long)d && d > -1e15 && d < 1e15) {
      ctui_wm_buf_printf(out, "%lld", (long long)d);
    } else {
      ctui_wm_buf_printf(out, "%g", d);
    }
  } else if (v->type == CTUI_WM_JSON_BOOL) {
    ctui_wm_buf_printf(out, "%s", v->boolean ? "yes" : "no");
  }
}

/* a value as text: a list's scalars joined by ", ", objects nothing */
static void value(const CTUI_WM_JSON *v, CTUI_WM_BUF *out) {
  if (!v) {
    return;
  }
  if (v->type != CTUI_WM_JSON_ARRAY) {
    scalar(v, out);
    return;
  }
  for (int i = 0; i < v->count; i++) {
    size_t before = out->len;
    if (before && i) {
      ctui_wm_buf_add(out, ", ", 2);
    }
    size_t mark = out->len;
    scalar(&v->items[i], out);
    if (out->len == mark) {
      out->len = before; /* nothing of it: its comma goes too */
      if (out->s) {
        out->s[before] = '\0';
      }
    }
  }
}

/* s into a URL: what can't stand in one escaped, the rest as it is */
static void url_escape(CTUI_WM_BUF *out, const char *s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c <= ' ' || c >= 0x7f || strchr("\"<>\\^`{|}", c)) {
      ctui_wm_buf_printf(out, "%%%02X", c);
    } else {
      ctui_wm_buf_add(out, (const char *)&c, 1);
    }
  }
}

void ctui_wm_results_field(const CTUI_WM_JSON *item, const char *field,
                           int escape, CTUI_WM_BUF *out) {
  if (!field || !*field) {
    return;
  }
  if (!strchr(field, '{')) {
    value(path_get(item, field, strlen(field)), out);
    return;
  }
  size_t start = out->len;
  for (const char *p = field; *p;) {
    const char *close = *p == '{' ? strchr(p, '}') : NULL;
    if (!close) {
      ctui_wm_buf_add(out, p, 1);
      p++;
      continue;
    }
    CTUI_WM_BUF v = {0};
    value(path_get(item, p + 1, (size_t)(close - p - 1)), &v);
    if (!v.len) {
      /* a value missing: the whole template is */
      free(v.s);
      out->len = start;
      if (out->s) {
        out->s[start] = '\0';
      }
      return;
    }
    if (escape) {
      url_escape(out, v.s, v.len);
    } else {
      ctui_wm_buf_add(out, v.s, v.len);
    }
    free(v.s);
    p = close + 1;
  }
}

/* --- the page written --- */

static void esc(CTUI_WM_BUF *b, const char *s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    const char *r = s[i] == '&'   ? "&amp;"
                    : s[i] == '<' ? "&lt;"
                    : s[i] == '>' ? "&gt;"
                    : s[i] == '"' ? "&quot;"
                                  : NULL;
    if (r) {
      ctui_wm_buf_add(b, r, strlen(r));
    } else {
      ctui_wm_buf_add(b, s + i, 1);
    }
  }
}

static void esc_s(CTUI_WM_BUF *b, const char *s) { esc(b, s, strlen(s)); }

/* a snippet's HTML kept as text and its highlights (searchmatch spans,
 * em, b, strong) as bold; every other tag dropped, entities left as they
 * are; cut near max bytes of text */
static void snippet(CTUI_WM_BUF *b, const char *s, size_t max) {
  int in_mark = 0;
  size_t text = 0;
  for (const char *p = s; *p && text < max;) {
    if (*p != '<') {
      size_t n = strcspn(p, "<");
      if (text + n > max) {
        n = max - text;
      }
      for (size_t i = 0; i < n; i++) {
        /* a bare '>' or '"' escaped, a line break a space */
        char c = p[i] == '\n' ? ' ' : p[i];
        if (c == '>') {
          ctui_wm_buf_add(b, "&gt;", 4);
        } else if (c == '"') {
          ctui_wm_buf_add(b, "&quot;", 6);
        } else {
          ctui_wm_buf_add(b, &c, 1);
        }
      }
      text += n;
      p += n;
      continue;
    }
    const char *end = strchr(p, '>');
    if (!end) {
      break;
    }
    int close = p[1] == '/';
    const char *nm = p + 1 + close;
    int hl = !strncasecmp(nm, "em>", 3) || !strncasecmp(nm, "b>", 2) ||
             !strncasecmp(nm, "strong>", 7) ||
             (!close && !strncasecmp(nm, "span", 4) &&
              memmem(p, (size_t)(end - p), "searchmatch", 11));
    if (!close && hl && !in_mark) {
      ctui_wm_buf_add(b, "<b>", 3);
      in_mark = 1;
    } else if (close && in_mark && (hl || !strncasecmp(nm, "span>", 5))) {
      ctui_wm_buf_add(b, "</b>", 4);
      in_mark = 0;
    }
    p = end + 1;
  }
  if (in_mark) {
    ctui_wm_buf_add(b, "</b>", 4);
  }
  if (text >= max) {
    ctui_wm_buf_add(b, "…", strlen("…"));
  }
}

static void head(CTUI_WM_BUF *b, const char *title) {
  ctui_wm_buf_printf(b, "<!doctype html><html><head><meta charset=\"utf-8\">"
                        "<title>");
  esc_s(b, title);
  ctui_wm_buf_printf(b, "</title></head><body><article><h1>");
  esc_s(b, title);
  ctui_wm_buf_printf(b, "</h1>\n");
}

static void tail(CTUI_WM_BUF *b) {
  ctui_wm_buf_printf(b, "</article></body></html>\n");
}

/* one result: its title as the link, the link's host and path small, the
 * text, the extras small */
static void result(CTUI_WM_BUF *b, const char *title, const char *link,
                   const char *text, int html, const char *extra) {
  if (!*title) {
    title = *link ? link : "(untitled)";
  }
  ctui_wm_buf_printf(b, "<p>");
  if (*link) {
    ctui_wm_buf_printf(b, "<a href=\"");
    esc_s(b, link);
    ctui_wm_buf_printf(b, "\">");
    esc_s(b, title);
    ctui_wm_buf_printf(b, "</a><br><small>");
    const char *shown = strstr(link, "://");
    shown = shown ? shown + 3 : link;
    size_t n = strcspn(shown, "?#");
    esc(b, shown, n > 90 ? 90 : n);
    ctui_wm_buf_printf(b, "%s</small>", n > 90 ? "…" : "");
  } else {
    ctui_wm_buf_printf(b, "<b>");
    esc_s(b, title);
    ctui_wm_buf_printf(b, "</b>");
  }
  if (*text) {
    ctui_wm_buf_printf(b, "<br>");
    if (html) {
      snippet(b, text, TEXT_MAX);
    } else {
      size_t n = strlen(text);
      esc(b, text, n > TEXT_MAX ? TEXT_MAX : n);
      if (n > TEXT_MAX) {
        ctui_wm_buf_add(b, "…", strlen("…"));
      }
    }
  }
  if (*extra) {
    ctui_wm_buf_printf(b, "<br><small>");
    esc_s(b, extra);
    ctui_wm_buf_printf(b, "</small>");
  }
  ctui_wm_buf_printf(b, "</p>\n");
}

static void count_line(CTUI_WM_BUF *b, int shown, long long total) {
  ctui_wm_buf_printf(b, "<p><small>");
  if (total > shown) {
    ctui_wm_buf_printf(b, "the first %d of %lld results", shown, total);
  } else {
    ctui_wm_buf_printf(b, "%d result%s", shown, shown == 1 ? "" : "s");
  }
  ctui_wm_buf_printf(b, " · o opens the site's own page</small></p>\n");
}

/* --- which page a URL is --- */

enum { K_NONE, K_WIKI_PAGE, K_WIKI_SEARCH, K_RESULTS, K_FEED };

static int kind_of(const CTUI_WM_SITES *s, const char *url,
                   const CTUI_WM_SITE **site, char *val, size_t cap) {
  for (int i = 0; s && i < s->n; i++) {
    const CTUI_WM_SITE *e = &s->sites[i];
    *site = e;
    if (e->wiki_page &&
        ctui_wm_results_match(e->wiki_page, "{t}", NULL, url, val, cap)) {
      return K_WIKI_PAGE;
    }
    if (!e->wiki_api && !e->results && !e->feed) {
      continue;
    }
    if (ctui_wm_results_match(e->url, "{q}", e->charset, url, val, cap)) {
      return e->wiki_api ? K_WIKI_SEARCH : e->results ? K_RESULTS : K_FEED;
    }
  }
  return K_NONE;
}

/* value percent-encoded as a query parameter */
static int enc(const char *value, char *out, size_t cap) {
  return ctui_wm_sites_fill("{q}", NULL, value, out, cap);
}

int ctui_wm_results_resolve(void *sites, const char *url, char *out,
                            size_t cap) {
  const CTUI_WM_SITE *e = NULL;
  char val[1024], q[3200];
  int k = kind_of(sites, url, &e, val, sizeof val);
  if (k == K_NONE || enc(val, q, sizeof q) != 0) {
    return 0;
  }
  int n;
  switch (k) {
  case K_WIKI_PAGE:
    n = snprintf(out, cap,
                 "%s?action=parse&page=%s&prop=text&format=json&"
                 "formatversion=2&redirects=1&disableeditsection=1&"
                 "disabletoc=1",
                 e->wiki_api, q);
    break;
  case K_WIKI_SEARCH:
    n = snprintf(out, cap,
                 "%s?action=query&list=search&srsearch=%s&srlimit=" RESULTS
                 "&srprop=snippet%%7Cwordcount&format=json&formatversion=2",
                 e->wiki_api, q);
    break;
  case K_RESULTS:
    return ctui_wm_sites_fill(e->results->url, NULL, val, out, cap) == 0;
  default:
    return ctui_wm_sites_fill(e->feed, e->charset, val, out, cap) == 0;
  }
  return n > 0 && (size_t)n < cap;
}

/* --- the pages made --- */

static CTUI_WM_JSON *answer(const char *body, char *err, size_t err_cap) {
  char perr[128];
  CTUI_WM_JSON *doc = ctui_wm_json_parse(body, perr, sizeof perr);
  if (!doc) {
    snprintf(err, err_cap, "the answer isn't JSON (%s)", perr);
    return NULL;
  }
  /* MediaWiki's {"error": {"info": ...}}, GitHub's {"message": ...} */
  const char *why = ctui_wm_json_str(
      ctui_wm_json_get(ctui_wm_json_get(doc, "error"), "info"), NULL);
  if (why) {
    snprintf(err, err_cap, "%s", why);
    ctui_wm_json_free(doc);
    return NULL;
  }
  return doc;
}

/* a wiki's article URL for title (its spaces as '_') */
static void wiki_link(const CTUI_WM_SITE *e, const char *title,
                      CTUI_WM_BUF *out) {
  const char *t = strstr(e->wiki_page, "{t}");
  ctui_wm_buf_add(out, e->wiki_page, (size_t)(t - e->wiki_page));
  for (const char *p = title; *p; p++) {
    if (*p == ' ') {
      ctui_wm_buf_add(out, "_", 1);
    } else if (strchr("?#&%+", *p)) {
      ctui_wm_buf_printf(out, "%%%02X", (unsigned char)*p);
    } else {
      url_escape(out, p, 1);
    }
  }
  ctui_wm_buf_add(out, t + 3, strlen(t + 3));
}

/* the end of the table opening at t (past its "</table>", nested ones
 * counted), NULL if it doesn't close */
static const char *table_end(const char *t) {
  int depth = 0;
  for (const char *p = t; (p = strchr(p, '<')); p++) {
    if (!strncasecmp(p, "<table", 6)) {
      depth++;
    } else if (!strncasecmp(p, "</table>", 8) && --depth == 0) {
      return p + 8;
    }
  }
  return NULL;
}

/* an article's HTML into out, an infobox before the lead moved after the
 * lead's first paragraph: the article opens on its text, not a screen of
 * table (the user's pick, session 115) */
static void article(const char *text, CTUI_WM_BUF *out) {
  const char *box = NULL, *box_end = NULL;
  for (const char *p = text; (p = strstr(p, "<table")); p += 6) {
    const char *gt = strchr(p, '>');
    if (!gt) {
      break;
    }
    if (memmem(p, (size_t)(gt - p), "infobox", 7)) {
      box = p;
      box_end = table_end(p);
      break;
    }
  }
  /* the first paragraph with something in it, before the box's text */
  const char *lead = NULL;
  for (const char *p = text; box_end && (p = strstr(p, "<p")); p += 2) {
    const char *gt = strchr(p, '>');
    if (!gt) {
      break;
    }
    if ((p[2] == '>' || p[2] == ' ') &&
        !memmem(p, (size_t)(gt - p), "mw-empty-elt", 12) &&
        (p < box || p >= box_end)) {
      lead = p;
      break;
    }
  }
  const char *lead_end = lead ? strstr(lead, "</p>") : NULL;
  if (!lead_end || lead < box) {
    ctui_wm_buf_add(out, text, strlen(text));
    return;
  }
  lead_end += 4;
  ctui_wm_buf_add(out, text, (size_t)(box - text));
  ctui_wm_buf_add(out, box_end, (size_t)(lead_end - box_end));
  ctui_wm_buf_add(out, box, (size_t)(box_end - box));
  ctui_wm_buf_add(out, lead_end, strlen(lead_end));
}

static int wiki_page(const CTUI_WM_SITE *e, const char *body, CTUI_WM_BUF *out,
                     char *err, size_t err_cap) {
  (void)e;
  CTUI_WM_JSON *doc = answer(body, err, err_cap);
  if (!doc) {
    return -1;
  }
  const CTUI_WM_JSON *parse = ctui_wm_json_get(doc, "parse");
  const char *title = ctui_wm_json_str(ctui_wm_json_get(parse, "title"), "");
  const char *text = ctui_wm_json_str(ctui_wm_json_get(parse, "text"), NULL);
  if (!text) {
    snprintf(err, err_cap, "the wiki sent no article");
    ctui_wm_json_free(doc);
    return -1;
  }
  head(out, title);
  article(text, out);
  tail(out);
  ctui_wm_json_free(doc);
  return 0;
}

static int wiki_search(const CTUI_WM_SITE *e, const char *q, const char *body,
                       CTUI_WM_BUF *out, char *err, size_t err_cap) {
  CTUI_WM_JSON *doc = answer(body, err, err_cap);
  if (!doc) {
    return -1;
  }
  const CTUI_WM_JSON *query = ctui_wm_json_get(doc, "query");
  const CTUI_WM_JSON *list = ctui_wm_json_get(query, "search");
  if (!list || list->type != CTUI_WM_JSON_ARRAY) {
    snprintf(err, err_cap, "the wiki sent no results");
    ctui_wm_json_free(doc);
    return -1;
  }
  char title[1200];
  snprintf(title, sizeof title, "%s: %s", e->name, q);
  head(out, title);
  const CTUI_WM_JSON *info = ctui_wm_json_get(query, "searchinfo");
  const char *better =
      ctui_wm_json_str(ctui_wm_json_get(info, "suggestion"), NULL);
  char url[4096];
  if (better && ctui_wm_sites_url(e, better, url, sizeof url) == 0) {
    ctui_wm_buf_printf(out, "<p>Did you mean <a href=\"");
    esc_s(out, url);
    ctui_wm_buf_printf(out, "\">");
    esc_s(out, better);
    ctui_wm_buf_printf(out, "</a>?</p>\n");
  }
  count_line(out, list->count,
             ctui_wm_json_llong(ctui_wm_json_get(info, "totalhits"), 0));
  for (int i = 0; i < list->count; i++) {
    const CTUI_WM_JSON *it = &list->items[i];
    const char *t = ctui_wm_json_str(ctui_wm_json_get(it, "title"), "");
    if (!*t) {
      continue;
    }
    CTUI_WM_BUF link = {0}, extra = {0};
    wiki_link(e, t, &link);
    ctui_wm_results_field(it, "{wordcount} words", 0, &extra);
    result(out, t, link.s,
           ctui_wm_json_str(ctui_wm_json_get(it, "snippet"), ""), 1,
           extra.s ? extra.s : "");
    free(link.s);
    free(extra.s);
  }
  if (!list->count) {
    ctui_wm_buf_printf(out, "<p>Nothing found.</p>\n");
  }
  tail(out);
  ctui_wm_json_free(doc);
  return 0;
}

static int json_results(const CTUI_WM_SITE *e, const char *q, const char *body,
                        CTUI_WM_BUF *out, char *err, size_t err_cap) {
  const CTUI_WM_SITE_RESULTS *r = e->results;
  CTUI_WM_JSON *doc = answer(body, err, err_cap);
  if (!doc) {
    return -1;
  }
  const CTUI_WM_JSON *list = path_get(doc, r->list, strlen(r->list));
  if (!list || list->type != CTUI_WM_JSON_ARRAY) {
    const char *msg = ctui_wm_json_str(ctui_wm_json_get(doc, "message"), NULL);
    if (msg) {
      snprintf(err, err_cap, "%s: %s", e->name, msg);
    } else {
      snprintf(err, err_cap, "%s's answer has no \"%s\" list", e->name,
               r->list);
    }
    ctui_wm_json_free(doc);
    return -1;
  }
  char title[1200];
  snprintf(title, sizeof title, "%s: %s", e->name, q);
  head(out, title);
  count_line(out, list->count, 0);
  for (int i = 0; i < list->count; i++) {
    const CTUI_WM_JSON *it = &list->items[i];
    CTUI_WM_BUF t = {0}, link = {0}, text = {0}, extra = {0};
    ctui_wm_results_field(it, r->title, 0, &t);
    for (int k = 0; k < r->nlink && !link.len; k++) {
      ctui_wm_results_field(it, r->link[k], 1, &link);
    }
    ctui_wm_results_field(it, r->text, 0, &text);
    for (int k = 0; k < r->nextra; k++) {
      size_t before = extra.len;
      if (before) {
        ctui_wm_buf_add(&extra, " · ", strlen(" · "));
      }
      size_t mark = extra.len;
      ctui_wm_results_field(it, r->extra[k], 0, &extra);
      if (extra.len == mark) {
        extra.len = before;
        if (extra.s) {
          extra.s[before] = '\0';
        }
      }
    }
    /* a link must be one: http(s), else it's dropped */
    const char *l = link.s ? link.s : "";
    if (strncasecmp(l, "https://", 8) && strncasecmp(l, "http://", 7)) {
      l = "";
    }
    if (t.len || *l) {
      result(out, t.s ? t.s : "", l, text.s ? text.s : "", r->html,
             extra.s ? extra.s : "");
    }
    free(t.s);
    free(link.s);
    free(text.s);
    free(extra.s);
  }
  if (!list->count) {
    ctui_wm_buf_printf(out, "<p>Nothing found.</p>\n");
  }
  tail(out);
  ctui_wm_json_free(doc);
  return 0;
}

static int feed_results(const CTUI_WM_SITE *e, const char *q, const char *body,
                        size_t len, const char *type, CTUI_WM_BUF *out,
                        char *err, size_t err_cap) {
  char cs[64];
  int has_cs = ctui_wm_charset_of_type(type, cs, sizeof cs);
  CTUI_WM_FEED *f =
      ctui_wm_feed_parse(body, len, has_cs ? cs : NULL, err, err_cap);
  if (!f) {
    return -1;
  }
  char title[1200];
  snprintf(title, sizeof title, "%s: %s", e->name, q);
  head(out, title);
  count_line(out, f->nitems, 0);
  for (int i = 0; i < f->nitems; i++) {
    const CTUI_WM_FEED_ITEM *it = &f->items[i];
    const char *l = it->link ? it->link : "";
    if (strncasecmp(l, "https://", 8) && strncasecmp(l, "http://", 7)) {
      l = "";
    }
    result(out, it->title ? it->title : "", l, it->summary ? it->summary : "",
           1, it->author ? it->author : "");
  }
  if (!f->nitems) {
    ctui_wm_buf_printf(out, "<p>Nothing found.</p>\n");
  }
  tail(out);
  ctui_wm_feed_free(f);
  return 0;
}

int ctui_wm_results_article(void *sites, const char *url) {
  const CTUI_WM_SITE *e = NULL;
  char val[1024];
  return kind_of(sites, url, &e, val, sizeof val) == K_WIKI_PAGE;
}

int ctui_wm_results_convert(void *sites, const char *url, const char *body,
                            size_t len, const char *type, CTUI_WM_BUF *out,
                            char *err, size_t err_cap) {
  err[0] = '\0';
  const CTUI_WM_SITE *e = NULL;
  char val[1024];
  switch (kind_of(sites, url, &e, val, sizeof val)) {
  case K_WIKI_PAGE:
    return wiki_page(e, body, out, err, err_cap);
  case K_WIKI_SEARCH:
    return wiki_search(e, val, body, out, err, err_cap);
  case K_RESULTS:
    /* no list: the url was a plainer page, shown as it is */
    return e->results->list ? json_results(e, val, body, out, err, err_cap) : 1;
  case K_FEED:
    return feed_results(e, val, body, len, type, out, err, err_cap);
  default:
    return 1;
  }
}
