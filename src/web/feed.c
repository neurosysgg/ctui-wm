/* strndup, strncasecmp are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "web/feed.h"

#include "base/charset.h"
#include "base/json.h"
#include "markup/xml.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* --- dates --- */

/* days from 1970-01-01 to y-m-d (proleptic Gregorian) */
static long long days_from_civil(long long y, int m, int d) {
  y -= m <= 2;
  long long era = (y >= 0 ? y : y - 399) / 400;
  long long yoe = y - era * 400;
  long long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

static long long stamp(int y, int mo, int d, int h, int mi, int s, int off) {
  if (y < 1900 || y > 9999 || mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 ||
      h > 24 || mi < 0 || mi > 59 || s < 0 || s > 60) {
    return 0;
  }
  long long t =
      days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + s - off * 60;
  return t > 0 ? t : 0;
}

/* a zone after an RFC 822 time: minutes east of UTC */
static int zone822(const char *z) {
  static const struct {
    const char *name;
    int off;
  } zones[] = {{"GMT", 0},       {"UT", 0},        {"UTC", 0},
               {"Z", 0},         {"EST", -5 * 60}, {"EDT", -4 * 60},
               {"CST", -6 * 60}, {"CDT", -5 * 60}, {"MST", -7 * 60},
               {"MDT", -6 * 60}, {"PST", -8 * 60}, {"PDT", -7 * 60},
               {"CET", 60},      {"CEST", 120}};
  if (*z == '+' || *z == '-') {
    int v[4], k = 0;
    for (const char *c = z + 1; *c && k < 4; c++) {
      if (isdigit((unsigned char)*c)) {
        v[k++] = *c - '0';
      } else if (*c != ':') {
        break;
      }
    }
    if (k < 2) {
      return 0;
    }
    int off = (v[0] * 10 + v[1]) * 60 + (k == 4 ? v[2] * 10 + v[3] : 0);
    return *z == '-' ? -off : off;
  }
  for (size_t i = 0; i < sizeof zones / sizeof *zones; i++) {
    if (!strcasecmp(z, zones[i].name)) {
      return zones[i].off;
    }
  }
  return 0;
}

static long long date822(const char *s) {
  static const char months[] = "janfebmaraprmayjunjulaugsepoctnovdec";
  while (isspace((unsigned char)*s)) {
    s++;
  }
  /* the day's name, if any */
  if (isalpha((unsigned char)*s)) {
    while (isalpha((unsigned char)*s)) {
      s++;
    }
    s += *s == ',';
  }
  int d, y, h = 0, mi = 0, sec = 0, used = 0, tu = 0;
  char mon[16], zone[16] = "";
  if (sscanf(s, " %d %15[A-Za-z] %d%n", &d, mon, &y, &used) != 3) {
    return 0;
  }
  const char *p = s + used;
  /* the time and zone, if any: a date alone is its midnight UTC */
  if (sscanf(p, " %2d:%2d%n", &h, &mi, &tu) == 2) {
    p += tu;
    if (*p == ':') {
      char *e;
      sec = (int)strtol(p + 1, &e, 10);
      p = e;
    }
    sscanf(p, " %15s", zone);
  }
  if (strlen(mon) < 3) {
    return 0;
  }
  int m = 0;
  for (int i = 0; i < 12 && !m; i++) {
    if (!strncasecmp(mon, months + i * 3, 3)) {
      m = i + 1;
    }
  }
  if (y < 100) {
    y += y < 50 ? 2000 : 1900;
  }
  return m ? stamp(y, m, d, h, mi, sec, zone822(zone)) : 0;
}

static long long date3339(const char *s) {
  int y, mo, d, h = 0, mi = 0, sec = 0, used = 0;
  while (isspace((unsigned char)*s)) {
    s++;
  }
  if (sscanf(s, "%4d-%2d-%2d%n", &y, &mo, &d, &used) != 3 || used != 10) {
    return 0;
  }
  const char *p = s + used;
  int off = 0;
  if (*p == 'T' || *p == 't' || *p == ' ') {
    int u2 = 0;
    if (sscanf(p + 1, "%2d:%2d%n", &h, &mi, &u2) != 2) {
      return 0;
    }
    p += 1 + u2;
    if (*p == ':') {
      char *e;
      sec = (int)strtol(p + 1, &e, 10);
      p = e;
    }
    if (*p == '.' || *p == ',') {
      p++;
      while (isdigit((unsigned char)*p)) {
        p++;
      }
    }
    off = zone822(*p == 'Z' || *p == 'z' ? "Z" : p);
  }
  return stamp(y, mo, d, h, mi, sec, off);
}

long long ctui_wm_feed_date(const char *s) {
  if (!s) {
    return 0;
  }
  long long t = date3339(s);
  return t ? t : date822(s);
}

/* --- building the model --- */

static char *dup_n(const char *s, size_t n) {
  char *d = malloc(n + 1);
  if (d) {
    memcpy(d, s, n);
    d[n] = '\0';
  }
  return d;
}

/* b's text trimmed, as a new string (b freed): NULL if it's empty */
static char *take(CTUI_WM_BUF *b) {
  char *s = b->s;
  size_t n = b->len;
  b->s = NULL;
  b->len = b->cap = 0;
  if (!s) {
    return NULL;
  }
  size_t a = 0;
  while (a < n && isspace((unsigned char)s[a])) {
    a++;
  }
  while (n > a && isspace((unsigned char)s[n - 1])) {
    n--;
  }
  char *r = n > a ? dup_n(s + a, n - a) : NULL;
  free(s);
  return r;
}

/* plain text as HTML: escaped, its line breaks kept */
static char *text_html(char *text) {
  if (!text) {
    return NULL;
  }
  CTUI_WM_BUF b = {0};
  for (const char *c = text; *c; c++) {
    const char *e = *c == '&'    ? "&amp;"
                    : *c == '<'  ? "&lt;"
                    : *c == '>'  ? "&gt;"
                    : *c == '\n' ? "<br>"
                                 : NULL;
    ctui_wm_buf_add(&b, e ? e : c, e ? strlen(e) : 1);
  }
  free(text);
  return take(&b);
}

/* HTML's text alone (a title given as HTML) */
static char *html_text(char *html) {
  if (!html) {
    return NULL;
  }
  CTUI_WM_XML x;
  CTUI_WM_BUF b = {0};
  ctui_wm_xml_init(&x, html, strlen(html));
  for (int t; (t = ctui_wm_xml_next(&x)) != CTUI_WM_XML_END;) {
    if (t == CTUI_WM_XML_TEXT) {
      ctui_wm_xml_unescape(x.text, x.text_len, &b);
    } else if (t == CTUI_WM_XML_CDATA) {
      ctui_wm_buf_add(&b, x.text, x.text_len);
    }
  }
  free(html);
  return take(&b);
}

static char *elem_text(CTUI_WM_XML *x) {
  CTUI_WM_BUF b = {0};
  ctui_wm_xml_content(x, 0, &b);
  return take(&b);
}

static char *attr(const CTUI_WM_XML *x, const char *name) {
  const char *v;
  size_t len;
  if (!ctui_wm_xml_attr(x, name, &v, &len)) {
    return NULL;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_xml_unescape(v, len, &b);
  return take(&b);
}

static int attr_is(const CTUI_WM_XML *x, const char *name, const char *val) {
  char *v = attr(x, name);
  int is = v && !strcasecmp(v, val);
  free(v);
  return is;
}

/* an Atom text construct (type text, html or xhtml) as HTML */
static char *atom_html(CTUI_WM_XML *x) {
  char *type = attr(x, "type");
  int html = type && strstr(type, "html");
  int xhtml = type && !strcasecmp(type, "xhtml");
  free(type);
  if (xhtml) {
    CTUI_WM_BUF b = {0};
    ctui_wm_xml_content(x, 1, &b);
    return take(&b);
  }
  char *t = elem_text(x);
  return html ? t : text_html(t);
}

static char *atom_text(CTUI_WM_XML *x) {
  char *type = attr(x, "type");
  int html = type && strstr(type, "html");
  free(type);
  if (html) {
    return html_text(atom_html(x));
  }
  return elem_text(x);
}

/* set *dst to v unless it's set already (v freed then) */
static void keep(char **dst, char *v) {
  if (*dst || !v) {
    free(v);
  } else {
    *dst = v;
  }
}

static int add_enc(CTUI_WM_FEED_ITEM *it, char *url, char *type,
                   long long length) {
  if (!url) {
    free(type);
    return 0;
  }
  for (int i = 0; i < it->nenc; i++) {
    if (!strcmp(it->enc[i].url, url)) {
      free(url);
      free(type);
      return 0;
    }
  }
  CTUI_WM_FEED_ENCLOSURE *e =
      realloc(it->enc, (size_t)(it->nenc + 1) * sizeof *e);
  if (!e) {
    free(url);
    free(type);
    return -1;
  }
  it->enc = e;
  e[it->nenc++] = (CTUI_WM_FEED_ENCLOSURE){url, type, length};
  return 0;
}

static long long num(const char *s) {
  long long v = s ? strtoll(s, NULL, 10) : 0;
  return v > 0 ? v : 0;
}

static CTUI_WM_FEED_ITEM *add_item(CTUI_WM_FEED *f) {
  CTUI_WM_FEED_ITEM *items =
      realloc(f->items, (size_t)(f->nitems + 1) * sizeof *items);
  if (!items) {
    return NULL;
  }
  f->items = items;
  memset(&items[f->nitems], 0, sizeof *items);
  return &items[f->nitems++];
}

static void item_free(CTUI_WM_FEED_ITEM *it) {
  free(it->id);
  free(it->title);
  free(it->link);
  free(it->author);
  free(it->summary);
  free(it->content);
  free(it->thumb);
  for (int k = 0; k < it->nenc; k++) {
    free(it->enc[k].url);
    free(it->enc[k].type);
  }
  free(it->enc);
}

/* more than max items (0: no limit): the oldest one dropped -- the least
 * date, of equal ones the last in the document (feeds put the newest
 * first) -- so a 20 MB podcast feed's 3000 items never all sit in memory */
static void keep_newest(CTUI_WM_FEED *f, int max) {
  if (max <= 0 || f->nitems <= max) {
    return;
  }
  int old = f->nitems - 1;
  for (int i = f->nitems - 2; i >= 0; i--) {
    if (f->items[i].date < f->items[old].date) {
      old = i;
    }
  }
  item_free(&f->items[old]);
  memmove(&f->items[old], &f->items[old + 1],
          (size_t)(f->nitems - old - 1) * sizeof *f->items);
  f->nitems--;
}

/* an item's id when the feed gave none: its link, else its title */
static int finish_item(CTUI_WM_FEED_ITEM *it, long long updated) {
  if (!it->date) {
    it->date = updated;
  }
  if (!it->id) {
    const char *from = it->link ? it->link : it->title ? it->title : "";
    it->id = strdup(from);
  }
  return it->id ? 0 : -1;
}

/* --- XML: RSS, RDF, Atom --- */

/* the element's name as matched here: an "atom:" prefix dropped (RSS
 * borrows atom:link; an Atom feed may prefix everything), others kept */
static int is(const CTUI_WM_XML *x, const char *name) {
  if (x->name_len > 5 && !strncasecmp(x->name, "atom:", 5)) {
    size_t l = strlen(name);
    return x->name_len - 5 == l && !strncasecmp(x->name + 5, name, l);
  }
  return ctui_wm_xml_is(x, name);
}

/* a <link>: RSS's text, or Atom's href by its rel (an enclosure one
 * added to it). Returns the page link, or NULL */
static char *link_elem(CTUI_WM_XML *x, CTUI_WM_FEED_ITEM *it) {
  char *href = attr(x, "href");
  if (!href) {
    return elem_text(x);
  }
  char *rel = attr(x, "rel");
  int page = !rel || !strcasecmp(rel, "alternate");
  if (it && rel && !strcasecmp(rel, "enclosure")) {
    char *len = attr(x, "length");
    add_enc(it, href, attr(x, "type"), num(len));
    free(len);
    href = NULL;
  }
  free(rel);
  if (!x->self) {
    ctui_wm_xml_skip(x);
  }
  if (!page) {
    free(href);
    return NULL;
  }
  return href;
}

static void item_elem(CTUI_WM_XML *x, CTUI_WM_FEED *f, CTUI_WM_FEED_ITEM *it,
                      int *in_author, long long *updated) {
  int atom = f->kind == CTUI_WM_FEED_ATOM;
  if (is(x, "title")) {
    keep(&it->title, atom ? atom_text(x) : html_text(elem_text(x)));
  } else if (is(x, "link")) {
    keep(&it->link, link_elem(x, it));
  } else if (is(x, "guid") || is(x, "id")) {
    keep(&it->id, elem_text(x));
  } else if (is(x, "description")) {
    keep(&it->summary, elem_text(x));
  } else if (is(x, "summary")) {
    keep(&it->summary, atom ? atom_html(x) : elem_text(x));
  } else if (ctui_wm_xml_is(x, "content:encoded")) {
    keep(&it->content, elem_text(x));
  } else if (is(x, "content")) {
    if (attr_is(x, "type", "text") || !atom) {
      keep(&it->content, text_html(elem_text(x)));
    } else {
      keep(&it->content, atom_html(x));
    }
  } else if (ctui_wm_xml_is(x, "media:description")) {
    keep(&it->summary, text_html(elem_text(x)));
  } else if (is(x, "pubDate") || is(x, "published") || is(x, "issued") ||
             ctui_wm_xml_is(x, "dc:date")) {
    char *t = elem_text(x);
    if (!it->date) {
      it->date = ctui_wm_feed_date(t);
    }
    free(t);
  } else if (is(x, "updated") || is(x, "modified")) {
    char *t = elem_text(x);
    *updated = ctui_wm_feed_date(t);
    free(t);
  } else if (is(x, "author") && atom) {
    *in_author = !x->self;
  } else if (is(x, "name") && *in_author) {
    keep(&it->author, elem_text(x));
  } else if (is(x, "author") || ctui_wm_xml_is(x, "dc:creator") ||
             ctui_wm_xml_is(x, "itunes:author")) {
    keep(&it->author, elem_text(x));
  } else if (is(x, "enclosure")) {
    char *len = attr(x, "length");
    add_enc(it, attr(x, "url"), attr(x, "type"), num(len));
    free(len);
    ctui_wm_xml_skip(x);
  } else if (ctui_wm_xml_is(x, "media:content")) {
    char *type = attr(x, "type"), *medium = attr(x, "medium");
    int media = (type && (!strncasecmp(type, "audio/", 6) ||
                          !strncasecmp(type, "video/", 6))) ||
                (medium && (!strcasecmp(medium, "audio") ||
                            !strcasecmp(medium, "video")));
    free(medium);
    if (media) {
      char *len = attr(x, "fileSize");
      add_enc(it, attr(x, "url"), type, num(len));
      free(len);
    } else {
      free(type);
    }
    /* not skipped: media:content may hold a thumbnail or description */
  } else if (ctui_wm_xml_is(x, "media:thumbnail")) {
    keep(&it->thumb, attr(x, "url"));
    ctui_wm_xml_skip(x);
  } else if (ctui_wm_xml_is(x, "itunes:image")) {
    keep(&it->thumb, attr(x, "href"));
    ctui_wm_xml_skip(x);
  } else if (is(x, "source") || is(x, "category") || is(x, "comments")) {
    ctui_wm_xml_skip(x);
  }
}

static void channel_elem(CTUI_WM_XML *x, CTUI_WM_FEED *f) {
  if (is(x, "title")) {
    keep(&f->title,
         f->kind == CTUI_WM_FEED_ATOM ? atom_text(x) : html_text(elem_text(x)));
  } else if (is(x, "link")) {
    keep(&f->link, link_elem(x, NULL));
  } else if (is(x, "description") || is(x, "subtitle") || is(x, "tagline")) {
    keep(&f->desc, html_text(elem_text(x)));
  } else if (is(x, "image") || is(x, "textinput") || is(x, "author") ||
             is(x, "entry") || is(x, "item")) {
    /* an image's or author's title/link isn't the feed's */
    ctui_wm_xml_skip(x);
  }
}

static int parse_xml(CTUI_WM_FEED *f, const char *s, size_t n, int max) {
  CTUI_WM_XML x;
  ctui_wm_xml_init(&x, s, n);
  int item = -1, in_author = 0;
  long long updated = 0;
  for (int t; (t = ctui_wm_xml_next(&x)) != CTUI_WM_XML_END;) {
    if (t == CTUI_WM_XML_CLOSE) {
      if (item >= 0 && (is(&x, "item") || is(&x, "entry"))) {
        if (finish_item(&f->items[item], updated) != 0) {
          return -1;
        }
        item = -1;
        keep_newest(f, max);
      } else if (is(&x, "author")) {
        in_author = 0;
      }
      continue;
    }
    if (t != CTUI_WM_XML_OPEN) {
      continue;
    }
    if (!f->kind) {
      f->kind = is(&x, "rss")                   ? CTUI_WM_FEED_RSS
                : is(&x, "feed")                ? CTUI_WM_FEED_ATOM
                : ctui_wm_xml_is(&x, "rdf:RDF") ? CTUI_WM_FEED_RDF
                                                : 0;
      if (!f->kind) {
        return 0; /* the first element says: not a feed */
      }
      continue;
    }
    if (item < 0 && !x.self && (is(&x, "item") || is(&x, "entry"))) {
      CTUI_WM_FEED_ITEM *it = add_item(f);
      if (!it) {
        return -1;
      }
      it->id = attr(&x, "rdf:about");
      item = f->nitems - 1;
      in_author = 0;
      updated = 0;
      continue;
    }
    if (item >= 0) {
      item_elem(&x, f, &f->items[item], &in_author, &updated);
    } else {
      channel_elem(&x, f);
    }
  }
  /* an item the document ended in */
  if (item >= 0 && finish_item(&f->items[item], updated) != 0) {
    return -1;
  }
  keep_newest(f, max);
  return 0;
}

/* --- JSON Feed --- */

static char *jstr(const CTUI_WM_JSON *v, const char *key) {
  const char *s = ctui_wm_json_str(ctui_wm_json_get(v, key), NULL);
  return s && *s ? strdup(s) : NULL;
}

static int parse_json(CTUI_WM_FEED *f, const char *s, int max) {
  char err[128];
  CTUI_WM_JSON *j = ctui_wm_json_parse(s, err, sizeof err);
  const char *version = ctui_wm_json_str(ctui_wm_json_get(j, "version"), "");
  if (!j || !strstr(version, "jsonfeed.org")) {
    ctui_wm_json_free(j);
    return 0;
  }
  f->kind = CTUI_WM_FEED_JSON;
  f->title = jstr(j, "title");
  f->link = jstr(j, "home_page_url");
  f->desc = jstr(j, "description");
  const CTUI_WM_JSON *items = ctui_wm_json_get(j, "items");
  int rc = 0;
  for (int i = 0; items && items->type == CTUI_WM_JSON_ARRAY &&
                  i < items->count && rc == 0;
       i++) {
    const CTUI_WM_JSON *v = &items->items[i];
    CTUI_WM_FEED_ITEM *it = add_item(f);
    if (!it) {
      rc = -1;
      break;
    }
    const CTUI_WM_JSON *id = ctui_wm_json_get(v, "id");
    if (id && id->type == CTUI_WM_JSON_NUMBER) {
      char b[32];
      snprintf(b, sizeof b, "%.0f", id->number);
      it->id = strdup(b);
    } else {
      it->id = jstr(v, "id");
    }
    it->title = jstr(v, "title");
    it->link = jstr(v, "url");
    it->content = jstr(v, "content_html");
    if (!it->content) {
      it->content = text_html(jstr(v, "content_text"));
    }
    it->summary = text_html(jstr(v, "summary"));
    it->thumb = jstr(v, "image");
    char *d = jstr(v, "date_published");
    if (!d) {
      d = jstr(v, "date_modified");
    }
    it->date = ctui_wm_feed_date(d);
    free(d);
    const CTUI_WM_JSON *authors = ctui_wm_json_get(v, "authors");
    const CTUI_WM_JSON *author =
        authors && authors->type == CTUI_WM_JSON_ARRAY && authors->count > 0
            ? &authors->items[0]
            : ctui_wm_json_get(v, "author");
    it->author = jstr(author, "name");
    const CTUI_WM_JSON *att = ctui_wm_json_get(v, "attachments");
    for (int k = 0; att && att->type == CTUI_WM_JSON_ARRAY && k < att->count;
         k++) {
      const CTUI_WM_JSON *a = &att->items[k];
      add_enc(it, jstr(a, "url"), jstr(a, "mime_type"),
              ctui_wm_json_llong(ctui_wm_json_get(a, "size_in_bytes"), 0));
    }
    rc = finish_item(it, 0);
    keep_newest(f, max);
  }
  ctui_wm_json_free(j);
  return rc;
}

/* --- the whole --- */

void ctui_wm_feed_free(CTUI_WM_FEED *f) {
  if (!f) {
    return;
  }
  for (int i = 0; i < f->nitems; i++) {
    item_free(&f->items[i]);
  }
  free(f->items);
  free(f->title);
  free(f->link);
  free(f->desc);
  free(f);
}

CTUI_WM_FEED *ctui_wm_feed_parse(const char *s, size_t n, const char *charset,
                                 char *err, size_t err_cap) {
  return ctui_wm_feed_parse_max(s, n, charset, 0, err, err_cap);
}

CTUI_WM_FEED *ctui_wm_feed_parse_max(const char *s, size_t n,
                                     const char *charset, int max, char *err,
                                     size_t err_cap) {
  char own[48];
  if (ctui_wm_charset_sniff(s, n, own, sizeof own)) {
    charset = own;
  }
  CTUI_WM_BUF text = {0};
  ctui_wm_charset_utf8(charset, s, n, &text);
  CTUI_WM_FEED *f = calloc(1, sizeof *f);
  if (!f || !text.s) {
    free(f);
    free(text.s);
    snprintf(err, err_cap, "out of memory");
    return NULL;
  }
  const char *p = text.s;
  while (isspace((unsigned char)*p)) {
    p++;
  }
  int rc = *p == '{' ? parse_json(f, text.s, max)
                     : parse_xml(f, text.s, text.len, max);
  free(text.s);
  if (rc != 0 || !f->kind) {
    snprintf(err, err_cap, rc ? "out of memory" : "not a feed");
    ctui_wm_feed_free(f);
    return NULL;
  }
  return f;
}

/* --- discovery --- */

/* rel's space-separated words have "alternate" */
/* rel (a space-separated list) has the token want */
static int has_rel(const char *rel, const char *want) {
  size_t n = strlen(want);
  for (const char *w = rel; w && *w;) {
    while (*w == ' ') {
      w++;
    }
    size_t l = strcspn(w, " ");
    if (l == n && !strncasecmp(w, want, n)) {
      return 1;
    }
    w += l;
  }
  return 0;
}

int ctui_wm_feed_head_links(const char *html, size_t n, const char *rel,
                            const char *const *types, char **urls, int max) {
  CTUI_WM_XML x;
  ctui_wm_xml_init(&x, html, n);
  int got = 0;
  for (int t; got < max && (t = ctui_wm_xml_next(&x)) != CTUI_WM_XML_END;) {
    if (t != CTUI_WM_XML_OPEN) {
      continue;
    }
    if (ctui_wm_xml_is(&x, "body")) {
      break;
    }
    if (!ctui_wm_xml_is(&x, "link")) {
      continue;
    }
    char *r = attr(&x, "rel"), *type = attr(&x, "type");
    int want = r && has_rel(r, rel) && type;
    for (size_t i = 0; want && types[i]; i++) {
      if (!strncasecmp(type, types[i], strlen(types[i]))) {
        char *href = attr(&x, "href");
        if (href) {
          urls[got++] = href;
        }
        break;
      }
    }
    free(r);
    free(type);
  }
  return got;
}

int ctui_wm_feed_links(const char *html, size_t n, char **urls, int max) {
  static const char *const types[] = {"application/rss+xml",
                                      "application/atom+xml",
                                      "application/feed+json", NULL};
  return ctui_wm_feed_head_links(html, n, "alternate", types, urls, max);
}
