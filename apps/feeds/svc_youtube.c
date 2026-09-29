/* YouTube (svc.h): a channel's URL, @handle or id -> its videos' feed (a
 * handle's through its page, which names the channel's id), a playlist's
 * -> its feed; the subscriptions through Google Takeout's
 * subscriptions.csv (YouTube lists them only to a login): a list whose
 * account is the file, synced by reading it again -- a newer export saved
 * over it is the new list. */
#define _POSIX_C_SOURCE 200809L

#include "svc.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define FEED "https://www.youtube.com/feeds/videos.xml?"
/* "reject all" in the consent dialog, so the EU's redirect to
 * consent.youtube.com doesn't come first */
#define CONSENT "Cookie: SOCS=CAI"

static const CTUI_WM_FEEDS_SVC_KIND KINDS[] = {
    {"subscriptions", "Subscriptions, from Google Takeout's subscriptions.csv",
     NULL},
};

static const CTUI_WM_FEEDS_SVC_KIND SINGLES[] = {
    {"channel", "A channel's videos", "channel: @handle, its URL or its id"},
    {"playlist", "A playlist's videos", "playlist: its URL or its id"},
};

/* s[0..n) is a channel id: UC and 22 of [A-Za-z0-9_-] */
static int channel_id(const char *s, size_t n) {
  if (n != 24 || s[0] != 'U' || s[1] != 'C') {
    return 0;
  }
  for (size_t i = 2; i < n; i++) {
    if (!isalnum((unsigned char)s[i]) && s[i] != '_' && s[i] != '-') {
      return 0;
    }
  }
  return 1;
}

/* s[0..n) is a playlist id: 10 to 64 of [A-Za-z0-9_-] */
static int playlist_id(const char *s, size_t n) {
  if (n < 10 || n > 64) {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    if (!isalnum((unsigned char)s[i]) && s[i] != '_' && s[i] != '-') {
      return 0;
    }
  }
  return 1;
}

/* s[0..n) is a handle or a legacy name: letters (any script), digits,
 * . _ - */
static int handle_ok(const char *s, size_t n) {
  if (n == 0 || n > 100) {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (!isalnum(c) && c != '.' && c != '_' && c != '-' && c < 0x80) {
      return 0;
    }
  }
  return 1;
}

/* the page of pre (the path so far: "@", "c/", "user/") + name[0..n),
 * a handle's letters beyond ASCII percent-encoded, into out */
static void page_url(char *out, size_t cap, const char *pre, const char *name,
                     size_t n) {
  int w = snprintf(out, cap, "https://www.youtube.com/%s", pre);
  size_t o = w > 0 ? (size_t)w : 0;
  for (size_t i = 0; i < n && o + 4 < cap; i++) {
    unsigned char c = (unsigned char)name[i];
    if (c < 0x80) {
      out[o++] = (char)c;
    } else {
      o += (size_t)snprintf(out + o, cap - o, "%%%02X", c);
    }
  }
  out[o < cap ? o : cap - 1] = '\0';
}

/* typed's path on YouTube (after the host's "/"), NULL if it isn't one */
static const char *path_of(const char *typed) {
  const char *p = typed;
  if (!strncasecmp(p, "https://", 8)) {
    p += 8;
  } else if (!strncasecmp(p, "http://", 7)) {
    p += 7;
  }
  static const char *const hosts[] = {"www.youtube.com/", "m.youtube.com/",
                                      "music.youtube.com/", "youtube.com/"};
  for (size_t i = 0; i < sizeof hosts / sizeof *hosts; i++) {
    size_t n = strlen(hosts[i]);
    if (!strncasecmp(p, hosts[i], n)) {
      return p + n;
    }
  }
  return NULL;
}

/* query's parameter name's value (up to & or #): its length, *v at it;
 * 0 if none */
static size_t param(const char *query, const char *name, const char **v) {
  size_t nl = strlen(name);
  for (const char *p = query; p && *p && *p != '#';) {
    if (!strncmp(p, name, nl) && p[nl] == '=') {
      *v = p + nl + 1;
      return strcspn(*v, "&#");
    }
    p = strchr(p, '&');
    p = p ? p + 1 : NULL;
  }
  return 0;
}

/* what typed names, the resolving to do: */
enum { NONE, FEED_KNOWN, PAGE };

/* typed as a feed (FEED_KNOWN: feed set) or a page that names it (PAGE:
 * page set), or NONE. single: the single's name it came in as, or NULL */
static int classify(const char *typed, const char *single, char *feed,
                    size_t fcap, char *page, size_t pcap) {
  const char *path = path_of(typed);
  const char *v;
  size_t n;
  if (!path) {
    /* not a URL: an id, @handle, or (a channel single) a bare handle */
    n = strlen(typed);
    int pl = single && !strcmp(single, "playlist");
    if (pl && playlist_id(typed, n)) {
      snprintf(feed, fcap, FEED "playlist_id=%s", typed);
      return FEED_KNOWN;
    }
    if (pl) {
      return NONE;
    }
    if (channel_id(typed, n)) {
      snprintf(feed, fcap, FEED "channel_id=%s", typed);
      return FEED_KNOWN;
    }
    int at = typed[0] == '@';
    if ((at || single) && handle_ok(typed + at, n - (size_t)at)) {
      page_url(page, pcap, "@", typed + at, n - (size_t)at);
      return PAGE;
    }
    return NONE;
  }
  const char *q = strchr(path, '?');
  if ((n = q ? param(q + 1, "list", &v) : 0) && playlist_id(v, n) &&
      (!strncmp(path, "playlist", 8) || !strncmp(path, "watch", 5))) {
    snprintf(feed, fcap, FEED "playlist_id=%.*s", (int)n, v);
    return FEED_KNOWN;
  }
  if (single && !strcmp(single, "playlist")) {
    return NONE;
  }
  if (!strncmp(path, "channel/", 8)) {
    n = strcspn(path + 8, "/?#");
    if (!channel_id(path + 8, n)) {
      return NONE;
    }
    snprintf(feed, fcap, FEED "channel_id=%.*s", (int)n, path + 8);
    return FEED_KNOWN;
  }
  if (path[0] == '@') {
    n = strcspn(path + 1, "/?#");
    if (!handle_ok(path + 1, n)) {
      return NONE;
    }
    page_url(page, pcap, "@", path + 1, n);
    return PAGE;
  }
  const char *legacy = !strncmp(path, "c/", 2)      ? "c/"
                       : !strncmp(path, "user/", 5) ? "user/"
                                                    : NULL;
  if (legacy) {
    size_t l = strlen(legacy);
    n = strcspn(path + l, "/?#");
    if (!handle_ok(path + l, n)) {
      return NONE;
    }
    page_url(page, pcap, legacy, path + l, n);
    return PAGE;
  }
  return NONE;
}

static int match(const char *typed) {
  char feed[512], page[512];
  return classify(typed, NULL, feed, sizeof feed, page, sizeof page) != NONE;
}

/* the channel's page: its feed and name from it */
static int from_page(CTUI_WM_FEEDS_SVC_JOB *j, const CTUI_WM_FETCHED *r) {
  if (r->status == 404) {
    snprintf(j->err, sizeof j->err, "YouTube has no channel %s", j->in);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }
  if (r->status != 200) {
    return ctui_wm_feeds_svc_failed(j, r);
  }
  const char *body = r->body ? r->body : "";
  char href[512];
  if (!ctui_wm_feeds_svc_tag(body, r->len, "link", "type",
                             "application/rss+xml", "href", href,
                             sizeof href) ||
      strncmp(href, FEED "channel_id=", strlen(FEED "channel_id=")) != 0 ||
      !channel_id(href + strlen(FEED "channel_id="),
                  strlen(href + strlen(FEED "channel_id=")))) {
    snprintf(j->err, sizeof j->err, "YouTube's page names no channel: %s",
             j->in);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }
  snprintf(j->feed, sizeof j->feed, "%s", href);
  if (!ctui_wm_feeds_svc_tag(body, r->len, "meta", "property", "og:title",
                             "content", j->title, sizeof j->title)) {
    j->title[0] = '\0';
  }
  return CTUI_WM_FEEDS_SVC_DONE;
}

/* --- Takeout's subscriptions.csv --- */

/* a CSV field from *p (quoted or not) into out; *p past it and its comma.
 * 1 if the line goes on after it */
static int field(const char **p, const char *end, char *out, size_t cap) {
  const char *s = *p;
  size_t o = 0;
  int quoted = s < end && *s == '"';
  s += quoted;
  while (s < end) {
    char c = *s;
    if (quoted && c == '"') {
      if (s + 1 < end && s[1] == '"') {
        s++;
      } else {
        quoted = 0;
        s++;
        continue;
      }
    } else if (!quoted && (c == ',' || c == '\n' || c == '\r')) {
      break;
    }
    if (o + 1 < cap) {
      out[o++] = c;
    }
    s++;
  }
  out[o] = '\0';
  int more = s < end && *s == ',';
  *p = s + more;
  return more;
}

/* the file's channels (id, url, title by position: the header's names
 * are in the account's language) followed; lines without an id skipped */
static int takeout(CTUI_WM_FEEDS_SVC_JOB *j, const CTUI_WM_FETCHED *r) {
  if (r->status == 404) {
    snprintf(j->err, sizeof j->err,
             "no file %s (a new Takeout export saved there syncs the list)",
             j->account);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }
  if (r->status != 200) {
    return ctui_wm_feeds_svc_failed(j, r);
  }
  const char *p = r->body ? r->body : "", *end = p + r->len;
  if (r->len >= 3 && !memcmp(p, "\xef\xbb\xbf", 3)) {
    p += 3;
  }
  int lines = 0;
  while (p < end) {
    char id[64], url[512], title[256];
    title[0] = url[0] = '\0';
    if (field(&p, end, id, sizeof id) && field(&p, end, url, sizeof url)) {
      field(&p, end, title, sizeof title);
    }
    /* the rest of the line */
    while (p < end && *p != '\n') {
      p++;
    }
    p += p < end;
    lines++;
    if (!channel_id(id, strlen(id))) {
      continue;
    }
    char feed[128];
    snprintf(feed, sizeof feed, FEED "channel_id=%s", id);
    if (ctui_wm_feeds_svc_follow(j, feed, title[0] ? title : id) != 0) {
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
  }
  if (!j->nfollows && lines > 1) {
    snprintf(j->err, sizeof j->err,
             "%s: not a subscriptions.csv (no channel ids in it)", j->account);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }
  return CTUI_WM_FEEDS_SVC_DONE;
}

/* in (a path: ~/ for $HOME, relative to the working folder) made
 * absolute into out: 0, or -1 */
static int abs_path(const char *in, char *out, size_t cap) {
  const char *home = getenv("HOME");
  int w;
  if (in[0] == '/') {
    w = snprintf(out, cap, "%s", in);
  } else if (in[0] == '~' && in[1] == '/' && home && home[0]) {
    w = snprintf(out, cap, "%s%s", home, in + 1);
  } else {
    char cwd[2048];
    if (!getcwd(cwd, sizeof cwd)) {
      return -1;
    }
    w = snprintf(out, cap, "%s/%s", strcmp(cwd, "/") ? cwd : "", in);
  }
  return w > 0 && (size_t)w < cap ? 0 : -1;
}

static int step(CTUI_WM_FEEDS_SVC_JOB *j, const CTUI_WM_FETCHED *r) {
  if (j->kind) {
    if (r) {
      return takeout(j, r);
    }
    if (abs_path(j->in, j->account, sizeof j->account) != 0) {
      snprintf(j->err, sizeof j->err, "the path is too long");
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
    snprintf(j->url, sizeof j->url, "file://%s", j->account);
    return CTUI_WM_FEEDS_SVC_FETCH;
  }
  if (r) {
    return from_page(j, r);
  }
  switch (classify(j->in, j->single, j->feed, sizeof j->feed, j->scratch,
                   sizeof j->scratch)) {
  case FEED_KNOWN:
    j->title[0] = '\0'; /* the feed's own */
    return CTUI_WM_FEEDS_SVC_DONE;
  case PAGE:
    snprintf(j->url, sizeof j->url, "%s", j->scratch);
    j->header = CONSENT;
    return CTUI_WM_FEEDS_SVC_FETCH;
  default:
    snprintf(j->err, sizeof j->err, "not a YouTube %s: %s",
             j->single && !strcmp(j->single, "playlist") ? "playlist"
                                                         : "channel",
             j->in);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }
}

const CTUI_WM_FEEDS_SVC ctui_wm_feeds_svc_youtube = {
    .name = "youtube",
    .title = "YouTube",
    .account = "the path of subscriptions.csv (Google Takeout: YouTube and "
               "YouTube Music, subscriptions)",
    .kinds = KINDS,
    .nkinds = (int)(sizeof KINDS / sizeof *KINDS),
    .singles = SINGLES,
    .nsingles = (int)(sizeof SINGLES / sizeof *SINGLES),
    .site = "www.youtube.com",
    .host = NULL,
    .gap_ms = 0,
    .match = match,
    .step = step,
};
