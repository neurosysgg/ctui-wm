#ifndef CTUI_WM_WEB_FEED_H
#define CTUI_WM_WEB_FEED_H

#include <stddef.h>

/* Feeds: RSS 2.0, RSS 1.0 (RDF), Atom and JSON Feed read into one model,
 * whatever charset they came in. Lenient the way readers are: missing
 * parts stay NULL, an item without an id gets its link (or title) as
 * one, unknown elements are looked into (YouTube's media:group) or
 * skipped. The text an item carries (summary, content) is HTML whatever
 * the feed had -- plain text arrives escaped -- for src/markup to show.
 * Pure: the tests and the fuzzer take it as is. */

typedef struct {
  char *url;
  char *type;       /* "audio/mpeg", ...; NULL if not given */
  long long length; /* bytes, 0 if not given */
} CTUI_WM_FEED_ENCLOSURE;

typedef struct {
  char *id; /* never NULL */
  char *title, *link, *author;
  /* the published date (else the updated one), Unix seconds; 0 if none
   * could be read */
  long long date;
  char *summary, *content; /* HTML */
  char *thumb;             /* an image's URL */
  CTUI_WM_FEED_ENCLOSURE *enc;
  int nenc;
} CTUI_WM_FEED_ITEM;

enum {
  CTUI_WM_FEED_RSS = 1,
  CTUI_WM_FEED_RDF,
  CTUI_WM_FEED_ATOM,
  CTUI_WM_FEED_JSON,
};

typedef struct {
  int kind;                  /* CTUI_WM_FEED_* */
  char *title, *link, *desc; /* the feed's own; desc is text */
  CTUI_WM_FEED_ITEM *items;  /* in the feed's order */
  int nitems;
} CTUI_WM_FEED;

/* text[0..len) (as fetched: charset is the Content-Type's, or NULL; the
 * document's own declaration or byte order mark is honoured either
 * way) read as a feed, or NULL with why in err ("not a feed", "out of
 * memory") */
CTUI_WM_FEED *ctui_wm_feed_parse(const char *text, size_t len,
                                 const char *charset, char *err,
                                 size_t err_cap);
/* the same, keeping only the newest max items (by date; of equal dates
 * the first in the document; 0 = all): the others are let go while
 * parsing, so a huge feed's model stays small */
CTUI_WM_FEED *ctui_wm_feed_parse_max(const char *str, size_t text_len,
                                     const char *charset, int max, char *err,
                                     size_t err_cap);
void ctui_wm_feed_free(CTUI_WM_FEED *feed);

/* an RFC 822 date ("Tue, 22 Sep 2026 09:09:27 GMT", zones by name or
 * offset, two-digit years) or RFC 3339 ("2026-09-22T09:09:27.5+02:00",
 * a date alone) as Unix seconds, 0 if it's neither */
long long ctui_wm_feed_date(const char *text);

/* the feeds an HTML page names (<link rel="alternate" type="application/
 * rss+xml|atom+xml|feed+json" href=...>): up to max hrefs as written
 * (relative ones too; entities decoded) into urls, malloc'd: how many */
int ctui_wm_feed_links(const char *html, size_t len, char **urls, int max);
/* the same for any <link>: rel one of its rel tokens, its type starting
 * with one of types (NULL-terminated): OpenSearch's rel="search"
 * type="application/opensearchdescription+xml" */
int ctui_wm_feed_head_links(const char *html, size_t len, const char *rel,
                            const char *const *types, char **urls, int max);

#endif
