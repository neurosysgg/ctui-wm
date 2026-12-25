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

static int hexval(char ch) {
  return ch >= '0' && ch <= '9'   ? ch - '0'
         : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
         : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                  : -1;
}

int ctui_wm_results_match(const char *tmpl, const char *mark,
                          const char *charset, const char *url, char *out,
                          size_t cap) {
  const char *msg = strstr(tmpl, mark);
  if (!msg || !cap) {
    return 0;
  }

  size_t pre = (size_t)(msg - tmpl);
  const char *post = msg + strlen(mark);
  size_t text_len = strlen(url);
  size_t prefix_len = strlen(post);

  if (strstr(post, mark) || text_len <= pre + prefix_len ||
      strncmp(url, tmpl, pre) != 0 ||
      strcmp(url + text_len - prefix_len, post) != 0) {
    return 0;
  }

  int in_query = memchr(tmpl, '?', pre) != NULL;
  const char *val = url + pre;
  size_t value_len = text_len - pre - prefix_len;
  char *raw = malloc(value_len + 1);

  if (!raw) {
    return 0;
  }

  size_t slot = 0;
  for (size_t i = 0; i < value_len; i++) {
    char ch = val[i];
    if (ch == '#' || (in_query ? ch == '&' : ch == '?')) {
      free(raw);
      return 0;
    }

    if (ch == '%' && i + 2 < value_len && hexval(val[i + 1]) >= 0 &&
        hexval(val[i + 2]) >= 0) {
      raw[slot++] = (char)(hexval(val[i + 1]) * 16 + hexval(val[i + 2]));
      i += 2;
    }

    else {
      raw[slot++] = in_query && ch == '+' ? ' ' : ch;
    }
  }

  CTUI_BUF buf = {0};
  if (charset && ctui_wm_charset_utf8(charset, raw, slot, &buf) == 0 && buf.s) {
    free(raw);
    raw = buf.s;
    slot = buf.len;
  }

  else {
    free(buf.s);
  }

  int fits = slot < cap && memchr(raw, '\0', slot) == NULL;
  if (fits) {
    memcpy(out, raw, slot);
    out[slot] = '\0';
  }

  free(raw);
  return fits;
}

/* --- a result's fields --- */

static const CTUI_JSON *path_get(const CTUI_JSON *value, const char *path,
                                 size_t len) {
  while (value && len) {
    size_t seg = 0;
    while (seg < len && path[seg] != '.') {
      seg++;
    }

    char key[128];
    if (seg >= sizeof key) {
      return NULL;
    }

    memcpy(key, path, seg);
    key[seg] = '\0';

    if (value->type == CTUI_JSON_ARRAY) {
      char *end;
      long i = strtol(key, &end, 10);

      value =
          seg && !*end && i >= 0 && i < value->count ? &value->items[i] : NULL;
    }

    else {
      value = ctui_json_get(value, key);
    }

    path += seg;
    len -= seg;

    if (len) {
      path++;
      len--;
    }
  }

  return value;
}

static void scalar(const CTUI_JSON *value, CTUI_BUF *out) {
  if (value->type == CTUI_JSON_STRING) {
    ctui_buf_add(out, value->string, strlen(value->string));
  }

  else if (value->type == CTUI_JSON_NUMBER) {
    double number = value->number;
    if (number == (double)(long long)number && number > -1e15 &&
        number < 1e15) {
      ctui_buf_printf(out, "%lld", (long long)number);
    }

    else {
      ctui_buf_printf(out, "%g", number);
    }
  }

  else if (value->type == CTUI_JSON_BOOL) {
    ctui_buf_printf(out, "%s", value->boolean ? "yes" : "no");
  }
}

/* a value as text: a list's scalars joined by ", ", objects nothing */
static void value(const CTUI_JSON *value, CTUI_BUF *out) {
  if (!value) {
    return;
  }

  if (value->type != CTUI_JSON_ARRAY) {
    scalar(value, out);
    return;
  }

  for (int i = 0; i < value->count; i++) {
    size_t before = out->len;
    if (before && i) {
      ctui_buf_add(out, ", ", 2);
    }

    size_t mark = out->len;
    scalar(&value->items[i], out);

    if (out->len == mark) {
      out->len = before; /* nothing of it: its comma goes too */
      if (out->s) {
        out->s[before] = '\0';
      }
    }
  }
}

/* `text` into a URL: what can't stand in one escaped, the rest as it is */
static void url_escape(CTUI_BUF *out, const char *text, size_t len) {
  for (size_t i = 0; i < len; i++) {
    unsigned char ch = (unsigned char)text[i];
    if (ch <= ' ' || ch >= 0x7f || strchr("\"<>\\^`{|}", ch)) {
      ctui_buf_printf(out, "%%%02X", ch);
    }

    else {
      ctui_buf_add(out, (const char *)&ch, 1);
    }
  }
}

void ctui_wm_results_field(const CTUI_JSON *item, const char *field, int escape,
                           CTUI_BUF *out) {
  if (!field || !*field) {
    return;
  }

  if (!strchr(field, '{')) {
    value(path_get(item, field, strlen(field)), out);
    return;
  }

  size_t start = out->len;
  for (const char *cur = field; *cur;) {
    const char *close = *cur == '{' ? strchr(cur, '}') : NULL;
    if (!close) {
      ctui_buf_add(out, cur, 1);
      cur++;
      continue;
    }

    CTUI_BUF buf = {0};
    value(path_get(item, cur + 1, (size_t)(close - cur - 1)), &buf);

    if (!buf.len) {
      /* a value missing: the whole template is */
      free(buf.s);
      out->len = start;

      if (out->s) {
        out->s[start] = '\0';
      }

      return;
    }

    if (escape) {
      url_escape(out, buf.s, buf.len);
    }

    else {
      ctui_buf_add(out, buf.s, buf.len);
    }

    free(buf.s);
    cur = close + 1;
  }
}

/* --- the page written --- */

static void esc(CTUI_BUF *buf, const char *text, size_t len) {
  for (size_t i = 0; i < len; i++) {
    const char *rest = text[i] == '&'   ? "&amp;"
                       : text[i] == '<' ? "&lt;"
                       : text[i] == '>' ? "&gt;"
                       : text[i] == '"' ? "&quot;"
                                        : NULL;
    if (rest) {
      ctui_buf_add(buf, rest, strlen(rest));
    }

    else {
      ctui_buf_add(buf, text + i, 1);
    }
  }
}

static void esc_s(CTUI_BUF *buf, const char *text) {
  esc(buf, text, strlen(text));
}

/* a snippet's HTML kept as text and its highlights (searchmatch spans,
 * em, b, strong) as bold; every other tag dropped, entities left as they
 * are; cut near max bytes of text */
static void snippet(CTUI_BUF *buf, const char *str, size_t max) {
  int in_mark = 0;
  size_t text = 0;

  for (const char *cur = str; *cur && text < max;) {
    if (*cur != '<') {
      size_t len = strcspn(cur, "<");
      if (text + len > max) {
        len = max - text;
      }

      for (size_t i = 0; i < len; i++) {
        /* a bare '>' or '"' escaped, a line break a space */
        char ch = cur[i] == '\n' ? ' ' : cur[i];
        if (ch == '>') {
          ctui_buf_add(buf, "&gt;", 4);
        }

        else if (ch == '"') {
          ctui_buf_add(buf, "&quot;", 6);
        }

        else {
          ctui_buf_add(buf, &ch, 1);
        }
      }

      text += len;
      cur += len;
      continue;
    }

    const char *end = strchr(cur, '>');
    if (!end) {
      break;
    }

    int close = cur[1] == '/';
    const char *name = cur + 1 + close;
    int is_mark = !strncasecmp(name, "em>", 3) || !strncasecmp(name, "b>", 2) ||
                  !strncasecmp(name, "strong>", 7) ||
                  (!close && !strncasecmp(name, "span", 4) &&
                   memmem(cur, (size_t)(end - cur), "searchmatch", 11));

    if (!close && is_mark && !in_mark) {
      ctui_buf_add(buf, "<b>", 3);
      in_mark = 1;
    }

    else if (close && in_mark && (is_mark || !strncasecmp(name, "span>", 5))) {
      ctui_buf_add(buf, "</b>", 4);
      in_mark = 0;
    }

    cur = end + 1;
  }

  if (in_mark) {
    ctui_buf_add(buf, "</b>", 4);
  }

  if (text >= max) {
    ctui_buf_add(buf, "…", strlen("…"));
  }
}

static void head(CTUI_BUF *buf, const char *title) {
  ctui_buf_printf(buf, "<!doctype html><html><head><meta charset=\"utf-8\">"
                       "<title>");
  esc_s(buf, title);
  ctui_buf_printf(buf, "</title></head><body><article><h1>");
  esc_s(buf, title);
  ctui_buf_printf(buf, "</h1>\n");
}

static void tail(CTUI_BUF *buf) {
  ctui_buf_printf(buf, "</article></body></html>\n");
}

/* one result: its title as the link, the link's host and path small, the
 * text, the extras small */
static void result(CTUI_BUF *buf, const char *title, const char *link,
                   const char *text, int html, const char *extra) {
  if (!*title) {
    title = *link ? link : "(untitled)";
  }

  ctui_buf_printf(buf, "<p>");
  if (*link) {
    ctui_buf_printf(buf, "<a href=\"");
    esc_s(buf, link);
    ctui_buf_printf(buf, "\">");
    esc_s(buf, title);
    ctui_buf_printf(buf, "</a><br><small>");
    const char *shown = strstr(link, "://");
    shown = shown ? shown + 3 : link;
    size_t len = strcspn(shown, "?#");

    esc(buf, shown, len > 90 ? 90 : len);
    ctui_buf_printf(buf, "%s</small>", len > 90 ? "…" : "");
  }

  else {
    ctui_buf_printf(buf, "<b>");
    esc_s(buf, title);
    ctui_buf_printf(buf, "</b>");
  }

  if (*text) {
    ctui_buf_printf(buf, "<br>");
    if (html) {
      snippet(buf, text, TEXT_MAX);
    }

    else {
      size_t text_len = strlen(text);
      esc(buf, text, text_len > TEXT_MAX ? TEXT_MAX : text_len);

      if (text_len > TEXT_MAX) {
        ctui_buf_add(buf, "…", strlen("…"));
      }
    }
  }

  if (*extra) {
    ctui_buf_printf(buf, "<br><small>");
    esc_s(buf, extra);
    ctui_buf_printf(buf, "</small>");
  }

  ctui_buf_printf(buf, "</p>\n");
}

static void count_line(CTUI_BUF *buf, int shown, long long total) {
  ctui_buf_printf(buf, "<p><small>");
  if (total > shown) {
    ctui_buf_printf(buf, "the first %d of %lld results", shown, total);
  }

  else {
    ctui_buf_printf(buf, "%d result%s", shown, shown == 1 ? "" : "s");
  }

  ctui_buf_printf(buf, " · o opens the site's own page</small></p>\n");
}

/* --- which page a URL is --- */

enum { K_NONE, K_WIKI_PAGE, K_WIKI_SEARCH, K_RESULTS, K_FEED };

static int kind_of(const CTUI_WM_SITES *sites, const char *url,
                   const CTUI_WM_SITE **site, char *val, size_t cap) {
  for (int i = 0; sites && i < sites->n; i++) {
    const CTUI_WM_SITE *found_site = &sites->sites[i];
    *site = found_site;

    if (found_site->wiki_page &&
        ctui_wm_results_match(found_site->wiki_page, "{t}", NULL, url, val,
                              cap)) {
      return K_WIKI_PAGE;
    }

    if (!found_site->wiki_api && !found_site->results && !found_site->feed) {
      continue;
    }

    if (ctui_wm_results_match(found_site->url, "{q}", found_site->charset, url,
                              val, cap)) {
      return found_site->wiki_api  ? K_WIKI_SEARCH
             : found_site->results ? K_RESULTS
                                   : K_FEED;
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
  const CTUI_WM_SITE *site = NULL;
  char val[1024];
  char query[3200];
  int result_kind = kind_of(sites, url, &site, val, sizeof val);

  if (result_kind == K_NONE || enc(val, query, sizeof query) != 0) {
    return 0;
  }

  int count;
  switch (result_kind) {
  case K_WIKI_PAGE:
    count = snprintf(out, cap,
                     "%s?action=parse&page=%s&prop=text&format=json&"
                     "formatversion=2&redirects=1&disableeditsection=1&"
                     "disabletoc=1",
                     site->wiki_api, query);
    break;
  case K_WIKI_SEARCH:
    count = snprintf(out, cap,
                     "%s?action=query&list=search&srsearch=%s&srlimit=" RESULTS
                     "&srprop=snippet%%7Cwordcount&format=json&formatversion=2",
                     site->wiki_api, query);
    break;
  case K_RESULTS:
    return ctui_wm_sites_fill(site->results->url, NULL, val, out, cap) == 0;
  default:
    return ctui_wm_sites_fill(site->feed, site->charset, val, out, cap) == 0;
  }

  return count > 0 && (size_t)count < cap;
}

/* --- the pages made --- */

static CTUI_JSON *answer(const char *body, char *err, size_t err_cap) {
  char perr[128];
  CTUI_JSON *doc = ctui_json_parse(body, perr, sizeof perr);

  if (!doc) {
    snprintf(err, err_cap, "the answer isn't JSON (%s)", perr);
    return NULL;
  }

  /* MediaWiki's {"error": {"info": ...}}, GitHub's {"message": ...} */
  const char *why =
      ctui_json_str(ctui_json_get(ctui_json_get(doc, "error"), "info"), NULL);
  if (why) {
    snprintf(err, err_cap, "%s", why);
    ctui_json_free(doc);
    return NULL;
  }

  return doc;
}

/* a wiki's article URL for title (its spaces as '_') */
static void wiki_link(const CTUI_WM_SITE *site, const char *title,
                      CTUI_BUF *out) {
  const char *text = strstr(site->wiki_page, "{t}");
  ctui_buf_add(out, site->wiki_page, (size_t)(text - site->wiki_page));

  for (const char *cur = title; *cur; cur++) {
    if (*cur == ' ') {
      ctui_buf_add(out, "_", 1);
    }

    else if (strchr("?#&%+", *cur)) {
      ctui_buf_printf(out, "%%%02X", (unsigned char)*cur);
    }

    else {
      url_escape(out, cur, 1);
    }
  }

  ctui_buf_add(out, text + 3, strlen(text + 3));
}

/* the end of the table opening at `text` (past its "</table>", nested ones
 * counted), NULL if it doesn't close */
static const char *table_end(const char *text) {
  int depth = 0;
  for (const char *cur = text; (cur = strchr(cur, '<')); cur++) {
    if (!strncasecmp(cur, "<table", 6)) {
      depth++;
    }

    else if (!strncasecmp(cur, "</table>", 8) && --depth == 0) {
      return cur + 8;
    }
  }

  return NULL;
}

/* an article's HTML into out, an infobox before the lead moved after the
 * lead's first paragraph: the article opens on its text, not a screen of
 * table (the user's pick, session 115) */
static void article(const char *text, CTUI_BUF *out) {
  const char *box = NULL;
  const char *box_end = NULL;

  for (const char *cur = text; (cur = strstr(cur, "<table")); cur += 6) {
    const char *greater = strchr(cur, '>');
    if (!greater) {
      break;
    }

    if (memmem(cur, (size_t)(greater - cur), "infobox", 7)) {
      box = cur;
      box_end = table_end(cur);
      break;
    }
  }

  /* the first paragraph with something in it, before the box's text */
  const char *lead = NULL;
  for (const char *at = text; box_end && (at = strstr(at, "<p")); at += 2) {
    const char *greater = strchr(at, '>');
    if (!greater) {
      break;
    }

    if ((at[2] == '>' || at[2] == ' ') &&
        !memmem(at, (size_t)(greater - at), "mw-empty-elt", 12) &&
        (at < box || at >= box_end)) {
      lead = at;
      break;
    }
  }

  const char *lead_end = lead ? strstr(lead, "</p>") : NULL;
  if (!lead_end || lead < box) {
    ctui_buf_add(out, text, strlen(text));
    return;
  }

  lead_end += 4;
  ctui_buf_add(out, text, (size_t)(box - text));
  ctui_buf_add(out, box_end, (size_t)(lead_end - box_end));
  ctui_buf_add(out, box, (size_t)(box_end - box));
  ctui_buf_add(out, lead_end, strlen(lead_end));
}

static int wiki_page(const CTUI_WM_SITE *site, const char *body, CTUI_BUF *out,
                     char *err, size_t err_cap) {
  (void)site;
  CTUI_JSON *doc = answer(body, err, err_cap);

  if (!doc) {
    return -1;
  }

  const CTUI_JSON *parse = ctui_json_get(doc, "parse");
  const char *title = ctui_json_str(ctui_json_get(parse, "title"), "");
  const char *text = ctui_json_str(ctui_json_get(parse, "text"), NULL);

  if (!text) {
    snprintf(err, err_cap, "the wiki sent no article");
    ctui_json_free(doc);
    return -1;
  }

  head(out, title);
  article(text, out);
  tail(out);
  ctui_json_free(doc);

  return 0;
}

static int wiki_search(const CTUI_WM_SITE *site, const char *quote,
                       const char *body, CTUI_BUF *out, char *err,
                       size_t err_cap) {
  CTUI_JSON *doc = answer(body, err, err_cap);
  if (!doc) {
    return -1;
  }

  const CTUI_JSON *query = ctui_json_get(doc, "query");
  const CTUI_JSON *list = ctui_json_get(query, "search");

  if (!list || list->type != CTUI_JSON_ARRAY) {
    snprintf(err, err_cap, "the wiki sent no results");
    ctui_json_free(doc);
    return -1;
  }

  char title[1200];
  snprintf(title, sizeof title, "%s: %s", site->name, quote);
  head(out, title);
  const CTUI_JSON *info = ctui_json_get(query, "searchinfo");
  const char *better = ctui_json_str(ctui_json_get(info, "suggestion"), NULL);
  char url[4096];

  if (better && ctui_wm_sites_url(site, better, url, sizeof url) == 0) {
    ctui_buf_printf(out, "<p>Did you mean <a href=\"");
    esc_s(out, url);
    ctui_buf_printf(out, "\">");
    esc_s(out, better);
    ctui_buf_printf(out, "</a>?</p>\n");
  }

  count_line(out, list->count,
             ctui_json_llong(ctui_json_get(info, "totalhits"), 0));
  for (int i = 0; i < list->count; i++) {
    const CTUI_JSON *item = &list->items[i];
    const char *text = ctui_json_str(ctui_json_get(item, "title"), "");

    if (!*text) {
      continue;
    }

    CTUI_BUF link = {0};
    CTUI_BUF extra = {0};

    wiki_link(site, text, &link);
    ctui_wm_results_field(item, "{wordcount} words", 0, &extra);
    result(out, text, link.s, ctui_json_str(ctui_json_get(item, "snippet"), ""),
           1, extra.s ? extra.s : "");
    free(link.s);
    free(extra.s);
  }

  if (!list->count) {
    ctui_buf_printf(out, "<p>Nothing found.</p>\n");
  }

  tail(out);
  ctui_json_free(doc);
  return 0;
}

static int json_results(const CTUI_WM_SITE *site, const char *query,
                        const char *body, CTUI_BUF *out, char *err,
                        size_t err_cap) {
  const CTUI_WM_SITE_RESULTS *site_results = site->results;
  CTUI_JSON *doc = answer(body, err, err_cap);

  if (!doc) {
    return -1;
  }

  const CTUI_JSON *list =
      path_get(doc, site_results->list, strlen(site_results->list));
  if (!list || list->type != CTUI_JSON_ARRAY) {
    const char *msg = ctui_json_str(ctui_json_get(doc, "message"), NULL);
    if (msg) {
      snprintf(err, err_cap, "%s: %s", site->name, msg);
    }

    else {
      snprintf(err, err_cap, "%s's answer has no \"%s\" list", site->name,
               site_results->list);
    }

    ctui_json_free(doc);
    return -1;
  }

  char title[1200];
  snprintf(title, sizeof title, "%s: %s", site->name, query);
  head(out, title);
  count_line(out, list->count, 0);

  for (int i = 0; i < list->count; i++) {
    const CTUI_JSON *item = &list->items[i];
    CTUI_BUF buf = {0};
    CTUI_BUF link = {0};
    CTUI_BUF text = {0};
    CTUI_BUF extra = {0};

    ctui_wm_results_field(item, site_results->title, 0, &buf);
    for (int k = 0; k < site_results->nlink && !link.len; k++) {
      ctui_wm_results_field(item, site_results->link[k], 1, &link);
    }

    ctui_wm_results_field(item, site_results->text, 0, &text);
    for (int k = 0; k < site_results->nextra; k++) {
      size_t before = extra.len;
      if (before) {
        ctui_buf_add(&extra, " · ", strlen(" · "));
      }

      size_t mark = extra.len;
      ctui_wm_results_field(item, site_results->extra[k], 0, &extra);

      if (extra.len == mark) {
        extra.len = before;
        if (extra.s) {
          extra.s[before] = '\0';
        }
      }
    }

    /* a link must be one: http(s), else `item`'s dropped */
    const char *line = link.s ? link.s : "";
    if (strncasecmp(line, "https://", 8) && strncasecmp(line, "http://", 7)) {
      line = "";
    }

    if (buf.len || *line) {
      result(out, buf.s ? buf.s : "", line, text.s ? text.s : "",
             site_results->html, extra.s ? extra.s : "");
    }

    free(buf.s);
    free(link.s);
    free(text.s);
    free(extra.s);
  }

  if (!list->count) {
    ctui_buf_printf(out, "<p>Nothing found.</p>\n");
  }

  tail(out);
  ctui_json_free(doc);
  return 0;
}

static int feed_results(const CTUI_WM_SITE *site, const char *query,
                        const char *body, size_t len, const char *type,
                        CTUI_BUF *out, char *err, size_t err_cap) {
  char charset[64];
  int has_cs = ctui_wm_charset_of_type(type, charset, sizeof charset);
  CTUI_WM_FEED *feed =
      ctui_wm_feed_parse(body, len, has_cs ? charset : NULL, err, err_cap);

  if (!feed) {
    return -1;
  }

  char title[1200];
  snprintf(title, sizeof title, "%s: %s", site->name, query);
  head(out, title);
  count_line(out, feed->nitems, 0);

  for (int i = 0; i < feed->nitems; i++) {
    const CTUI_WM_FEED_ITEM *item = &feed->items[i];
    const char *line = item->link ? item->link : "";

    if (strncasecmp(line, "https://", 8) && strncasecmp(line, "http://", 7)) {
      line = "";
    }

    result(out, item->title ? item->title : "", line,
           item->summary ? item->summary : "", 1,
           item->author ? item->author : "");
  }

  if (!feed->nitems) {
    ctui_buf_printf(out, "<p>Nothing found.</p>\n");
  }

  tail(out);
  ctui_wm_feed_free(feed);
  return 0;
}

int ctui_wm_results_article(void *sites, const char *url) {
  const CTUI_WM_SITE *site = NULL;
  char val[1024];
  return kind_of(sites, url, &site, val, sizeof val) == K_WIKI_PAGE;
}

int ctui_wm_results_convert(void *sites, const char *url, const char *body,
                            size_t len, const char *type, CTUI_BUF *out,
                            char *err, size_t err_cap) {
  err[0] = '\0';
  const CTUI_WM_SITE *site = NULL;
  char val[1024];

  switch (kind_of(sites, url, &site, val, sizeof val)) {
  case K_WIKI_PAGE:
    return wiki_page(site, body, out, err, err_cap);
  case K_WIKI_SEARCH:
    return wiki_search(site, val, body, out, err, err_cap);
  case K_RESULTS:
    /* no list: the url was a plainer page, shown as it is */
    return site->results->list
               ? json_results(site, val, body, out, err, err_cap)
               : 1;
  case K_FEED:
    return feed_results(site, val, body, len, type, out, err, err_cap);
  default:
    return 1;
  }
}
