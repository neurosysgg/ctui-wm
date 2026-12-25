/* strndup, strncasecmp are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "web/feed.h"

#include "base/charset.h"
#include "markup/markup.h"
#include "json/json.h"
#include "json/xml.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* --- dates --- */

/* days from 1970-01-01 to y-m-d (proleptic Gregorian) */
static long long days_from_civil(long long y, int count, int mday) {
  y -= count <= 2;
  long long era = (y >= 0 ? y : y - 399) / 400;
  long long yoe = y - era * 400;
  long long doy = (153 * (count + (count > 2 ? -3 : 9)) + 2) / 5 + mday - 1;
  long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;

  return era * 146097 + doe - 719468;
}

static long long stamp(int y, int month, int mday, int h, int middle, int sec,
                       int off) {
  if (y < 1900 || y > 9999 || month < 1 || month > 12 || mday < 1 ||
      mday > 31 || h < 0 || h > 24 || middle < 0 || middle > 59 || sec < 0 ||
      sec > 60) {
    return 0;
  }

  long long when = days_from_civil(y, month, mday) * 86400 + h * 3600 +
                   middle * 60 + sec - off * 60;
  return when > 0 ? when : 0;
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
    int zone_digits[4];
    int count = 0;

    for (const char *c = z + 1; *c && count < 4; c++) {
      if (isdigit((unsigned char)*c)) {
        zone_digits[count++] = *c - '0';
      }

      else if (*c != ':') {
        break;
      }
    }

    if (count < 2) {
      return 0;
    }

    int off = (zone_digits[0] * 10 + zone_digits[1]) * 60 +
              (count == 4 ? zone_digits[2] * 10 + zone_digits[3] : 0);
    return *z == '-' ? -off : off;
  }

  for (size_t i = 0; i < sizeof zones / sizeof *zones; i++) {
    if (!strcasecmp(z, zones[i].name)) {
      return zones[i].off;
    }
  }

  return 0;
}

static long long date822(const char *text) {
  static const char months[] = "janfebmaraprmayjunjulaugsepoctnovdec";
  while (isspace((unsigned char)*text)) {
    text++;
  }

  /* the day's name, if any */
  if (isalpha((unsigned char)*text)) {
    while (isalpha((unsigned char)*text)) {
      text++;
    }

    text += *text == ',';
  }

  int mday;
  int y;
  int h = 0;
  int middle = 0;
  int sec = 0;
  int used = 0;
  int time_used = 0;
  char mon[16];
  char zone[16] = "";

  if (sscanf(text, " %d %15[A-Za-z] %d%n", &mday, mon, &y, &used) != 3) {
    return 0;
  }

  const char *cur = text + used;
  /* the time and zone, if any: a date alone is its midnight UTC */
  if (sscanf(cur, " %2d:%2d%n", &h, &middle, &time_used) == 2) {
    cur += time_used;
    if (*cur == ':') {
      char *end;
      sec = (int)strtol(cur + 1, &end, 10);
      cur = end;
    }

    sscanf(cur, " %15s", zone);
  }

  if (strlen(mon) < 3) {
    return 0;
  }

  int month_at = 0;
  for (int i = 0; i < 12 && !month_at; i++) {
    if (!strncasecmp(mon, months + i * 3, 3)) {
      month_at = i + 1;
    }
  }

  if (y < 100) {
    y += y < 50 ? 2000 : 1900;
  }

  return month_at ? stamp(y, month_at, mday, h, middle, sec, zone822(zone)) : 0;
}

static long long date3339(const char *text) {
  int y;
  int month;
  int mday;
  int h = 0;
  int middle = 0;
  int sec = 0;
  int used = 0;

  while (isspace((unsigned char)*text)) {
    text++;
  }

  if (sscanf(text, "%4d-%2d-%2d%n", &y, &month, &mday, &used) != 3 ||
      used != 10) {
    return 0;
  }

  const char *cur = text + used;
  int off = 0;

  if (*cur == 'T' || *cur == 't' || *cur == ' ') {
    int time_used = 0;
    if (sscanf(cur + 1, "%2d:%2d%n", &h, &middle, &time_used) != 2) {
      return 0;
    }

    cur += 1 + time_used;
    if (*cur == ':') {
      char *end;
      sec = (int)strtol(cur + 1, &end, 10);
      cur = end;
    }

    if (*cur == '.' || *cur == ',') {
      cur++;
      while (isdigit((unsigned char)*cur)) {
        cur++;
      }
    }

    off = zone822(*cur == 'Z' || *cur == 'z' ? "Z" : cur);
  }

  return stamp(y, month, mday, h, middle, sec, off);
}

long long ctui_wm_feed_date(const char *text) {
  if (!text) {
    return 0;
  }

  long long when = date3339(text);
  return when ? when : date822(text);
}

/* --- building the model --- */

static char *dup_n(const char *text, size_t len) {
  char *buf = malloc(len + 1);
  if (buf) {
    memcpy(buf, text, len);
    buf[len] = '\0';
  }

  return buf;
}

/* b's text trimmed, as a new string (b freed): NULL if it's empty */
static char *take(CTUI_BUF *buf) {
  char *text = buf->s;
  size_t size = buf->len;

  buf->s = NULL;
  buf->len = buf->cap = 0;

  if (!text) {
    return NULL;
  }

  size_t lists = 0;
  while (lists < size && isspace((unsigned char)text[lists])) {
    lists++;
  }

  while (size > lists && isspace((unsigned char)text[size - 1])) {
    size--;
  }

  char *rest = size > lists ? dup_n(text + lists, size - lists) : NULL;
  free(text);
  return rest;
}

/* plain text as HTML: escaped, its line breaks kept */
static char *text_html(char *text) {
  if (!text) {
    return NULL;
  }

  CTUI_BUF buf = {0};
  for (const char *c = text; *c; c++) {
    const char *end = *c == '&'    ? "&amp;"
                      : *c == '<'  ? "&lt;"
                      : *c == '>'  ? "&gt;"
                      : *c == '\n' ? "<br>"
                                   : NULL;
    ctui_buf_add(&buf, end ? end : c, end ? strlen(end) : 1);
  }

  free(text);
  return take(&buf);
}

/* HTML's text alone (a title given as HTML) */
static char *html_text(char *html) {
  if (!html) {
    return NULL;
  }

  CTUI_XML x;
  CTUI_BUF buf = {0};

  ctui_xml_init(&x, html, strlen(html));
  x.entity = cmarkup_entity;

  for (int token; (token = ctui_xml_next(&x)) != CTUI_XML_END;) {
    if (token == CTUI_XML_TEXT) {
      ctui_xml_unescape(x.text, x.text_len, cmarkup_entity, &buf);
    }

    else if (token == CTUI_XML_CDATA) {
      ctui_buf_add(&buf, x.text, x.text_len);
    }
  }

  free(html);
  return take(&buf);
}

static char *elem_text(CTUI_XML *x) {
  CTUI_BUF buf = {0};
  ctui_xml_content(x, 0, &buf);
  return take(&buf);
}

static char *attr(const CTUI_XML *x, const char *name) {
  const char *value;
  size_t len;

  if (!ctui_xml_attr(x, name, &value, &len)) {
    return NULL;
  }

  CTUI_BUF buf = {0};
  ctui_xml_unescape(value, len, cmarkup_entity, &buf);
  return take(&buf);
}

static int attr_is(const CTUI_XML *x, const char *name, const char *val) {
  char *value = attr(x, name);
  int item_count = value && !strcasecmp(value, val);

  free(value);
  return item_count;
}

/* an Atom text construct (type text, html or xhtml) as HTML */
static char *atom_html(CTUI_XML *x) {
  char *type = attr(x, "type");
  int html = type && strstr(type, "html");
  int xhtml = type && !strcasecmp(type, "xhtml");

  free(type);
  if (xhtml) {
    CTUI_BUF buf = {0};
    ctui_xml_content(x, 1, &buf);
    return take(&buf);
  }

  char *text = elem_text(x);
  return html ? text : text_html(text);
}

static char *atom_text(CTUI_XML *x) {
  char *type = attr(x, "type");
  int html = type && strstr(type, "html");

  free(type);
  if (html) {
    return html_text(atom_html(x));
  }

  return elem_text(x);
}

/* set *dst to `value` unless it's set already (`value` freed then) */
static void keep(char **dst, char *value) {
  if (*dst || !value) {
    free(value);
  }

  else {
    *dst = value;
  }
}

static int add_enc(CTUI_WM_FEED_ITEM *item, char *url, char *type,
                   long long length) {
  if (!url) {
    free(type);
    return 0;
  }

  for (int i = 0; i < item->nenc; i++) {
    if (!strcmp(item->enc[i].url, url)) {
      free(url);
      free(type);
      return 0;
    }
  }

  CTUI_WM_FEED_ENCLOSURE *enclosure =
      realloc(item->enc, (size_t)(item->nenc + 1) * sizeof *enclosure);
  if (!enclosure) {
    free(url);
    free(type);
    return -1;
  }

  item->enc = enclosure;
  enclosure[item->nenc++] = (CTUI_WM_FEED_ENCLOSURE){url, type, length};
  return 0;
}

static long long num(const char *text) {
  long long number = text ? strtoll(text, NULL, 10) : 0;
  return number > 0 ? number : 0;
}

static CTUI_WM_FEED_ITEM *add_item(CTUI_WM_FEED *feed) {
  CTUI_WM_FEED_ITEM *items =
      realloc(feed->items, (size_t)(feed->nitems + 1) * sizeof *items);
  if (!items) {
    return NULL;
  }

  feed->items = items;
  memset(&items[feed->nitems], 0, sizeof *items);
  return &items[feed->nitems++];
}

static void item_free(CTUI_WM_FEED_ITEM *item) {
  free(item->id);
  free(item->title);
  free(item->link);
  free(item->author);
  free(item->summary);
  free(item->content);
  free(item->thumb);

  for (int k = 0; k < item->nenc; k++) {
    free(item->enc[k].url);
    free(item->enc[k].type);
  }

  free(item->enc);
}

/* more than max items (0: no limit): the oldest one dropped -- the least
 * date, of equal ones the last in the document (feeds put the newest
 * first) -- so a 20 MB podcast feed's 3000 items never all sit in memory */
static void keep_newest(CTUI_WM_FEED *feed, int max) {
  if (max <= 0 || feed->nitems <= max) {
    return;
  }

  int old = feed->nitems - 1;
  for (int i = feed->nitems - 2; i >= 0; i--) {
    if (feed->items[i].date < feed->items[old].date) {
      old = i;
    }
  }

  item_free(&feed->items[old]);
  memmove(&feed->items[old], &feed->items[old + 1],
          (size_t)(feed->nitems - old - 1) * sizeof *feed->items);
  feed->nitems--;
}

/* an item's id when the feed gave none: its link, else its title */
static int finish_item(CTUI_WM_FEED_ITEM *item, long long updated) {
  if (!item->date) {
    item->date = updated;
  }

  if (!item->id) {
    const char *from = item->link ? item->link : item->title ? item->title : "";
    item->id = strdup(from);
  }

  return item->id ? 0 : -1;
}

/* --- XML: RSS, RDF, Atom --- */

/* the element's name as matched here: an "atom:" prefix dropped (RSS
 * borrows atom:link; an Atom feed may prefix everything), others kept */
static int is(const CTUI_XML *x, const char *name) {
  if (x->name_len > 5 && !strncasecmp(x->name, "atom:", 5)) {
    size_t len = strlen(name);
    return x->name_len - 5 == len && !strncasecmp(x->name + 5, name, len);
  }

  return ctui_xml_is(x, name);
}

/* a <link>: RSS's text, or Atom's href by its rel (an enclosure one
 * added to it). Returns the page link, or NULL */
static char *link_elem(CTUI_XML *x, CTUI_WM_FEED_ITEM *item) {
  char *href = attr(x, "href");
  if (!href) {
    return elem_text(x);
  }

  char *rel = attr(x, "rel");
  int page = !rel || !strcasecmp(rel, "alternate");

  if (item && rel && !strcasecmp(rel, "enclosure")) {
    char *len = attr(x, "length");
    add_enc(item, href, attr(x, "type"), num(len));
    free(len);
    href = NULL;
  }

  free(rel);
  if (!x->self) {
    ctui_xml_skip(x);
  }

  if (!page) {
    free(href);
    return NULL;
  }

  return href;
}

static void item_elem(CTUI_XML *x, CTUI_WM_FEED *feed, CTUI_WM_FEED_ITEM *item,
                      int *in_author, long long *updated) {
  int atom = feed->kind == CTUI_WM_FEED_ATOM;
  if (is(x, "title")) {
    keep(&item->title, atom ? atom_text(x) : html_text(elem_text(x)));
  }

  else if (is(x, "link")) {
    keep(&item->link, link_elem(x, item));
  }

  else if (is(x, "guid") || is(x, "id")) {
    keep(&item->id, elem_text(x));
  }

  else if (is(x, "description")) {
    keep(&item->summary, elem_text(x));
  }

  else if (is(x, "summary")) {
    keep(&item->summary, atom ? atom_html(x) : elem_text(x));
  }

  else if (ctui_xml_is(x, "content:encoded")) {
    keep(&item->content, elem_text(x));
  }

  else if (is(x, "content")) {
    if (attr_is(x, "type", "text") || !atom) {
      keep(&item->content, text_html(elem_text(x)));
    }

    else {
      keep(&item->content, atom_html(x));
    }
  }

  else if (ctui_xml_is(x, "media:description")) {
    keep(&item->summary, text_html(elem_text(x)));
  }

  else if (is(x, "pubDate") || is(x, "published") || is(x, "issued") ||
           ctui_xml_is(x, "dc:date")) {
    char *text = elem_text(x);
    if (!item->date) {
      item->date = ctui_wm_feed_date(text);
    }

    free(text);
  }

  else if (is(x, "updated") || is(x, "modified")) {
    char *elem_value = elem_text(x);
    *updated = ctui_wm_feed_date(elem_value);
    free(elem_value);
  }

  else if (is(x, "author") && atom) {
    *in_author = !x->self;
  }

  else if (is(x, "name") && *in_author) {
    keep(&item->author, elem_text(x));
  }

  else if (is(x, "author") || ctui_xml_is(x, "dc:creator") ||
           ctui_xml_is(x, "itunes:author")) {
    keep(&item->author, elem_text(x));
  }

  else if (is(x, "enclosure")) {
    char *len = attr(x, "length");
    add_enc(item, attr(x, "url"), attr(x, "type"), num(len));
    free(len);
    ctui_xml_skip(x);
  }

  else if (ctui_xml_is(x, "media:content")) {
    char *type = attr(x, "type");
    char *medium = attr(x, "medium");
    int media = (type && (!strncasecmp(type, "audio/", 6) ||
                          !strncasecmp(type, "video/", 6))) ||
                (medium && (!strcasecmp(medium, "audio") ||
                            !strcasecmp(medium, "video")));

    free(medium);
    if (media) {
      char *len = attr(x, "fileSize");
      add_enc(item, attr(x, "url"), type, num(len));
      free(len);
    }

    else {
      free(type);
    }
    /* not skipped: media:content may hold a thumbnail or description */
  }

  else if (ctui_xml_is(x, "media:thumbnail")) {
    keep(&item->thumb, attr(x, "url"));
    ctui_xml_skip(x);
  }

  else if (ctui_xml_is(x, "itunes:image")) {
    keep(&item->thumb, attr(x, "href"));
    ctui_xml_skip(x);
  }

  else if (is(x, "source") || is(x, "category") || is(x, "comments")) {
    ctui_xml_skip(x);
  }
}

static void channel_elem(CTUI_XML *x, CTUI_WM_FEED *feed) {
  if (is(x, "title")) {
    keep(&feed->title, feed->kind == CTUI_WM_FEED_ATOM
                           ? atom_text(x)
                           : html_text(elem_text(x)));
  }

  else if (is(x, "link")) {
    keep(&feed->link, link_elem(x, NULL));
  }

  else if (is(x, "description") || is(x, "subtitle") || is(x, "tagline")) {
    keep(&feed->desc, html_text(elem_text(x)));
  }

  else if (is(x, "image") || is(x, "textinput") || is(x, "author") ||
           is(x, "entry") || is(x, "item")) {
    /* an image's or author's title/link isn't the feed's */
    ctui_xml_skip(x);
  }
}

static int parse_xml(CTUI_WM_FEED *feed, const char *text, size_t len,
                     int max) {
  CTUI_XML x;
  ctui_xml_init(&x, text, len);
  x.entity = cmarkup_entity;
  int item = -1;
  int in_author = 0;
  long long updated = 0;

  for (int token; (token = ctui_xml_next(&x)) != CTUI_XML_END;) {
    if (token == CTUI_XML_CLOSE) {
      if (item >= 0 && (is(&x, "item") || is(&x, "entry"))) {
        if (finish_item(&feed->items[item], updated) != 0) {
          return -1;
        }

        item = -1;
        keep_newest(feed, max);
      }

      else if (is(&x, "author")) {
        in_author = 0;
      }

      continue;
    }

    if (token != CTUI_XML_OPEN) {
      continue;
    }

    if (!feed->kind) {
      feed->kind = is(&x, "rss")                ? CTUI_WM_FEED_RSS
                   : is(&x, "feed")             ? CTUI_WM_FEED_ATOM
                   : ctui_xml_is(&x, "rdf:RDF") ? CTUI_WM_FEED_RDF
                                                : 0;
      if (!feed->kind) {
        return 0; /* the first element says: not a feed */
      }

      continue;
    }

    if (item < 0 && !x.self && (is(&x, "item") || is(&x, "entry"))) {
      CTUI_WM_FEED_ITEM *feed_item = add_item(feed);
      if (!feed_item) {
        return -1;
      }

      feed_item->id = attr(&x, "rdf:about");
      item = feed->nitems - 1;
      in_author = 0;
      updated = 0;
      continue;
    }

    if (item >= 0) {
      item_elem(&x, feed, &feed->items[item], &in_author, &updated);
    }

    else {
      channel_elem(&x, feed);
    }
  }

  /* an item the document ended in */
  if (item >= 0 && finish_item(&feed->items[item], updated) != 0) {
    return -1;
  }

  keep_newest(feed, max);
  return 0;
}

/* --- JSON Feed --- */

static char *jstr(const CTUI_JSON *value, const char *key) {
  const char *text = ctui_json_str(ctui_json_get(value, key), NULL);
  return text && *text ? strdup(text) : NULL;
}

static int parse_json(CTUI_WM_FEED *feed, const char *text, int max) {
  char err[128];
  CTUI_JSON *json = ctui_json_parse(text, err, sizeof err);
  const char *version = ctui_json_str(ctui_json_get(json, "version"), "");

  if (!json || !strstr(version, "jsonfeed.org")) {
    ctui_json_free(json);
    return 0;
  }

  feed->kind = CTUI_WM_FEED_JSON;
  feed->title = jstr(json, "title");
  feed->link = jstr(json, "home_page_url");
  feed->desc = jstr(json, "description");
  const CTUI_JSON *items = ctui_json_get(json, "items");
  int rc = 0;

  for (int i = 0;
       items && items->type == CTUI_JSON_ARRAY && i < items->count && rc == 0;
       i++) {
    const CTUI_JSON *value = &items->items[i];
    CTUI_WM_FEED_ITEM *item = add_item(feed);

    if (!item) {
      rc = -1;
      break;
    }

    const CTUI_JSON *id = ctui_json_get(value, "id");
    if (id && id->type == CTUI_JSON_NUMBER) {
      char id_text[32];
      snprintf(id_text, sizeof id_text, "%.0f", id->number);
      item->id = strdup(id_text);
    }

    else {
      item->id = jstr(value, "id");
    }

    item->title = jstr(value, "title");
    item->link = jstr(value, "url");
    item->content = jstr(value, "content_html");

    if (!item->content) {
      item->content = text_html(jstr(value, "content_text"));
    }

    item->summary = text_html(jstr(value, "summary"));
    item->thumb = jstr(value, "image");
    char *date_text = jstr(value, "date_published");

    if (!date_text) {
      date_text = jstr(value, "date_modified");
    }

    item->date = ctui_wm_feed_date(date_text);
    free(date_text);
    const CTUI_JSON *authors = ctui_json_get(value, "authors");
    const CTUI_JSON *author =
        authors && authors->type == CTUI_JSON_ARRAY && authors->count > 0
            ? &authors->items[0]
            : ctui_json_get(value, "author");
    item->author = jstr(author, "name");
    const CTUI_JSON *att = ctui_json_get(value, "attachments");

    for (int k = 0; att && att->type == CTUI_JSON_ARRAY && k < att->count;
         k++) {
      const CTUI_JSON *attachment = &att->items[k];
      add_enc(item, jstr(attachment, "url"), jstr(attachment, "mime_type"),
              ctui_json_llong(ctui_json_get(attachment, "size_in_bytes"), 0));
    }

    rc = finish_item(item, 0);
    keep_newest(feed, max);
  }

  ctui_json_free(json);
  return rc;
}

/* --- the whole --- */

void ctui_wm_feed_free(CTUI_WM_FEED *feed) {
  if (!feed) {
    return;
  }

  for (int i = 0; i < feed->nitems; i++) {
    item_free(&feed->items[i]);
  }

  free(feed->items);
  free(feed->title);
  free(feed->link);
  free(feed->desc);
  free(feed);
}

CTUI_WM_FEED *ctui_wm_feed_parse(const char *text, size_t len,
                                 const char *charset, char *err,
                                 size_t err_cap) {
  return ctui_wm_feed_parse_max(text, len, charset, 0, err, err_cap);
}

CTUI_WM_FEED *ctui_wm_feed_parse_max(const char *str, size_t text_len,
                                     const char *charset, int max, char *err,
                                     size_t err_cap) {
  char own[48];
  if (ctui_wm_charset_sniff(str, text_len, own, sizeof own)) {
    charset = own;
  }

  CTUI_BUF text = {0};
  ctui_wm_charset_utf8(charset, str, text_len, &text);
  CTUI_WM_FEED *feed = calloc(1, sizeof *feed);

  if (!feed || !text.s) {
    free(feed);
    free(text.s);
    snprintf(err, err_cap, "out of memory");

    return NULL;
  }

  const char *cur = text.s;
  while (isspace((unsigned char)*cur)) {
    cur++;
  }

  int rc = *cur == '{' ? parse_json(feed, text.s, max)
                       : parse_xml(feed, text.s, text.len, max);
  free(text.s);

  if (rc != 0 || !feed->kind) {
    snprintf(err, err_cap, rc ? "out of memory" : "not a feed");
    ctui_wm_feed_free(feed);
    return NULL;
  }

  return feed;
}

/* --- discovery --- */

/* rel's space-separated words have "alternate" */
/* rel (a space-separated list) has the token want */
static int has_rel(const char *rel, const char *want) {
  size_t len = strlen(want);
  for (const char *w = rel; w && *w;) {
    while (*w == ' ') {
      w++;
    }

    size_t text_len = strcspn(w, " ");
    if (text_len == len && !strncasecmp(w, want, len)) {
      return 1;
    }

    w += text_len;
  }

  return 0;
}

int ctui_wm_feed_head_links(const char *html, size_t len, const char *rel,
                            const char *const *types, char **urls, int max) {
  CTUI_XML x;
  ctui_xml_init(&x, html, len);
  x.entity = cmarkup_entity;
  int got = 0;

  for (int token; got < max && (token = ctui_xml_next(&x)) != CTUI_XML_END;) {
    if (token != CTUI_XML_OPEN) {
      continue;
    }

    if (ctui_xml_is(&x, "body")) {
      break;
    }

    if (!ctui_xml_is(&x, "link")) {
      continue;
    }

    char *rest = attr(&x, "rel");
    char *type = attr(&x, "type");
    int want = rest && has_rel(rest, rel) && type;

    for (size_t i = 0; want && types[i]; i++) {
      if (!strncasecmp(type, types[i], strlen(types[i]))) {
        char *href = attr(&x, "href");
        if (href) {
          urls[got++] = href;
        }

        break;
      }
    }

    free(rest);
    free(type);
  }

  return got;
}

int ctui_wm_feed_links(const char *html, size_t len, char **urls, int max) {
  static const char *const types[] = {"application/rss+xml",
                                      "application/atom+xml",
                                      "application/feed+json", NULL};
  return ctui_wm_feed_head_links(html, len, "alternate", types, urls, max);
}
