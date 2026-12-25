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

/* text[0..len) is a channel id: UC and 22 of [A-Za-z0-9_-] */
static int channel_id(const char *text, size_t len) {
  if (len != 24 || text[0] != 'U' || text[1] != 'C') {
    return 0;
  }

  for (size_t i = 2; i < len; i++) {
    if (!isalnum((unsigned char)text[i]) && text[i] != '_' && text[i] != '-') {
      return 0;
    }
  }

  return 1;
}

/* text[0..len) is a playlist id: 10 to 64 of [A-Za-z0-9_-] */
static int playlist_id(const char *text, size_t len) {
  if (len < 10 || len > 64) {
    return 0;
  }

  for (size_t i = 0; i < len; i++) {
    if (!isalnum((unsigned char)text[i]) && text[i] != '_' && text[i] != '-') {
      return 0;
    }
  }

  return 1;
}

/* text[0..len) is a handle or a legacy name: letters (any script), digits,
 * . _ - */
static int handle_ok(const char *text, size_t len) {
  if (len == 0 || len > 100) {
    return 0;
  }

  for (size_t i = 0; i < len; i++) {
    unsigned char ch = (unsigned char)text[i];
    if (!isalnum(ch) && ch != '.' && ch != '_' && ch != '-' && ch < 0x80) {
      return 0;
    }
  }

  return 1;
}

/* the page of pre (the path so far: "@", "c/", "user/") + name[0..len),
 * a handle's letters beyond ASCII percent-encoded, into out */
static void page_url(char *out, size_t cap, const char *pre, const char *name,
                     size_t len) {
  int w = snprintf(out, cap, "https://www.youtube.com/%s", pre);
  size_t off = w > 0 ? (size_t)w : 0;

  for (size_t i = 0; i < len && off + 4 < cap; i++) {
    unsigned char ch = (unsigned char)name[i];
    if (ch < 0x80) {
      out[off++] = (char)ch;
    }

    else {
      off += (size_t)snprintf(out + off, cap - off, "%%%02X", ch);
    }
  }

  out[off < cap ? off : cap - 1] = '\0';
}

/* typed's path on YouTube (after the host's "/"), NULL if it isn't one */
static const char *path_of(const char *typed) {
  const char *cur = typed;
  if (!strncasecmp(cur, "https://", 8)) {
    cur += 8;
  }

  else if (!strncasecmp(cur, "http://", 7)) {
    cur += 7;
  }

  static const char *const hosts[] = {"www.youtube.com/", "m.youtube.com/",
                                      "music.youtube.com/", "youtube.com/"};
  for (size_t i = 0; i < sizeof hosts / sizeof *hosts; i++) {
    size_t len = strlen(hosts[i]);
    if (!strncasecmp(cur, hosts[i], len)) {
      return cur + len;
    }
  }

  return NULL;
}

/* query's parameter name's value (up to & or #): its length, *values at it;
 * 0 if none */
static size_t param(const char *query, const char *name, const char **values) {
  size_t nl = strlen(name);
  for (const char *cur = query; cur && *cur && *cur != '#';) {
    if (!strncmp(cur, name, nl) && cur[nl] == '=') {
      *values = cur + nl + 1;
      return strcspn(*values, "&#");
    }

    cur = strchr(cur, '&');
    cur = cur ? cur + 1 : NULL;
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
  const char *value;
  size_t len;

  if (!path) {
    /* not a URL: an id, @handle, or (a channel single) a bare handle */
    len = strlen(typed);
    int is_playlist = single && !strcmp(single, "playlist");

    if (is_playlist && playlist_id(typed, len)) {
      snprintf(feed, fcap, FEED "playlist_id=%s", typed);
      return FEED_KNOWN;
    }

    if (is_playlist) {
      return NONE;
    }

    if (channel_id(typed, len)) {
      snprintf(feed, fcap, FEED "channel_id=%s", typed);
      return FEED_KNOWN;
    }

    int at = typed[0] == '@';
    if ((at || single) && handle_ok(typed + at, len - (size_t)at)) {
      page_url(page, pcap, "@", typed + at, len - (size_t)at);
      return PAGE;
    }

    return NONE;
  }

  const char *found = strchr(path, '?');
  if ((len = found ? param(found + 1, "list", &value) : 0) &&
      playlist_id(value, len) &&
      (!strncmp(path, "playlist", 8) || !strncmp(path, "watch", 5))) {
    snprintf(feed, fcap, FEED "playlist_id=%.*s", (int)len, value);
    return FEED_KNOWN;
  }

  if (single && !strcmp(single, "playlist")) {
    return NONE;
  }

  if (!strncmp(path, "channel/", 8)) {
    len = strcspn(path + 8, "/?#");
    if (!channel_id(path + 8, len)) {
      return NONE;
    }

    snprintf(feed, fcap, FEED "channel_id=%.*s", (int)len, path + 8);
    return FEED_KNOWN;
  }

  if (path[0] == '@') {
    len = strcspn(path + 1, "/?#");
    if (!handle_ok(path + 1, len)) {
      return NONE;
    }

    page_url(page, pcap, "@", path + 1, len);
    return PAGE;
  }

  const char *legacy = !strncmp(path, "c/", 2)      ? "c/"
                       : !strncmp(path, "user/", 5) ? "user/"
                                                    : NULL;
  if (legacy) {
    size_t text_len = strlen(legacy);
    len = strcspn(path + text_len, "/?#");

    if (!handle_ok(path + text_len, len)) {
      return NONE;
    }

    page_url(page, pcap, legacy, path + text_len, len);
    return PAGE;
  }

  return NONE;
}

static int match(const char *typed) {
  char feed[512];
  char page[512];
  return classify(typed, NULL, feed, sizeof feed, page, sizeof page) != NONE;
}

/* the channel's page: its feed and name from it */
static int from_page(CTUI_WM_FEEDS_SVC_JOB *job,
                     const CTUI_WM_FETCHED *fetched) {
  if (fetched->status == 404) {
    snprintf(job->err, sizeof job->err, "YouTube has no channel %s", job->in);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }

  if (fetched->status != 200) {
    return ctui_wm_feeds_svc_failed(job, fetched);
  }

  const char *body = fetched->body ? fetched->body : "";
  char href[512];

  if (!ctui_wm_feeds_svc_tag(body, fetched->len, "link", "type",
                             "application/rss+xml", "href", href,
                             sizeof href) ||
      strncmp(href, FEED "channel_id=", strlen(FEED "channel_id=")) != 0 ||
      !channel_id(href + strlen(FEED "channel_id="),
                  strlen(href + strlen(FEED "channel_id=")))) {
    snprintf(job->err, sizeof job->err, "YouTube's page names no channel: %s",
             job->in);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }

  snprintf(job->feed, sizeof job->feed, "%s", href);
  if (!ctui_wm_feeds_svc_tag(body, fetched->len, "meta", "property", "og:title",
                             "content", job->title, sizeof job->title)) {
    job->title[0] = '\0';
  }

  return CTUI_WM_FEEDS_SVC_DONE;
}

/* --- Takeout's subscriptions.csv --- */

/* a CSV field from *cur_at (quoted or not) into out; *cur_at past it and its
 * comma. 1 if the line goes on after it */
static int field(const char **cur_at, const char *end, char *out, size_t cap) {
  const char *text = *cur_at;
  size_t off = 0;
  int quoted = text < end && *text == '"';

  text += quoted;
  while (text < end) {
    char ch = *text;
    if (quoted && ch == '"') {
      if (text + 1 < end && text[1] == '"') {
        text++;
      }

      else {
        quoted = 0;
        text++;
        continue;
      }
    }

    else if (!quoted && (ch == ',' || ch == '\n' || ch == '\r')) {
      break;
    }

    if (off + 1 < cap) {
      out[off++] = ch;
    }

    text++;
  }

  out[off] = '\0';
  int more = text < end && *text == ',';

  *cur_at = text + more;
  return more;
}

/* the file's channels (id, url, title by position: the header's names
 * are in the account's language) followed; lines without an id skipped */
static int takeout(CTUI_WM_FEEDS_SVC_JOB *job, const CTUI_WM_FETCHED *fetched) {
  if (fetched->status == 404) {
    snprintf(job->err, sizeof job->err,
             "no file %s (a new Takeout export saved there syncs the list)",
             job->account);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }

  if (fetched->status != 200) {
    return ctui_wm_feeds_svc_failed(job, fetched);
  }

  const char *cur = fetched->body ? fetched->body : "";
  const char *end = cur + fetched->len;

  if (fetched->len >= 3 && !memcmp(cur, "\xef\xbb\xbf", 3)) {
    cur += 3;
  }

  int lines = 0;
  while (cur < end) {
    char id[64];
    char url[512];
    char title[256];

    title[0] = url[0] = '\0';
    if (field(&cur, end, id, sizeof id) && field(&cur, end, url, sizeof url)) {
      field(&cur, end, title, sizeof title);
    }

    /* the rest of the line */
    while (cur < end && *cur != '\n') {
      cur++;
    }

    cur += cur < end;
    lines++;

    if (!channel_id(id, strlen(id))) {
      continue;
    }

    char feed[128];
    snprintf(feed, sizeof feed, FEED "channel_id=%s", id);

    if (ctui_wm_feeds_svc_follow(job, feed, title[0] ? title : id) != 0) {
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
  }

  if (!job->nfollows && lines > 1) {
    snprintf(job->err, sizeof job->err,
             "%s: not a subscriptions.csv (no channel ids in it)",
             job->account);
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
  }

  else if (in[0] == '~' && in[1] == '/' && home && home[0]) {
    w = snprintf(out, cap, "%s%s", home, in + 1);
  }

  else {
    char cwd[2048];
    if (!getcwd(cwd, sizeof cwd)) {
      return -1;
    }

    w = snprintf(out, cap, "%s/%s", strcmp(cwd, "/") ? cwd : "", in);
  }

  return w > 0 && (size_t)w < cap ? 0 : -1;
}

static int step(CTUI_WM_FEEDS_SVC_JOB *job, const CTUI_WM_FETCHED *fetched) {
  if (job->kind) {
    if (fetched) {
      return takeout(job, fetched);
    }

    if (abs_path(job->in, job->account, sizeof job->account) != 0) {
      snprintf(job->err, sizeof job->err, "the path is too long");
      return CTUI_WM_FEEDS_SVC_FAIL;
    }

    snprintf(job->url, sizeof job->url, "file://%s", job->account);
    return CTUI_WM_FEEDS_SVC_FETCH;
  }

  if (fetched) {
    return from_page(job, fetched);
  }

  switch (classify(job->in, job->single, job->feed, sizeof job->feed,
                   job->scratch, sizeof job->scratch)) {
  case FEED_KNOWN:
    job->title[0] = '\0'; /* the feed's own */
    return CTUI_WM_FEEDS_SVC_DONE;
  case PAGE:
    snprintf(job->url, sizeof job->url, "%s", job->scratch);
    job->header = CONSENT;
    return CTUI_WM_FEEDS_SVC_FETCH;
  default:
    snprintf(job->err, sizeof job->err, "not a YouTube %s: %s",
             job->single && !strcmp(job->single, "playlist") ? "playlist"
                                                             : "channel",
             job->in);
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
