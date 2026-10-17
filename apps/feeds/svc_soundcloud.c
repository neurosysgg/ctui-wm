/* SoundCloud (svc.h): an artist's page -> their tracks' feed
 * (feeds.soundcloud.com's, by the user number the page names; it carries
 * what the artist let into it: some have none there); the people a user
 * follows through api-v2, SoundCloud's web app's API. That one is
 * unofficial: it wants the client id the web app's scripts carry, which
 * changes now and then -- scraped from them, kept in services.json, and
 * scraped again once when the API refuses it. Allowed to break; its
 * errors say so. */
#define _POSIX_C_SOURCE 200809L

#include "svc.h"

#include "markup/markup.h"
#include "json/json.h"
#include "json/xml.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define API "https://api-v2.soundcloud.com"
#define ASSETS "https://a-v2.sndcdn.com/assets/"
#define MEMO "soundcloud.client_id"
#define UNOFFICIAL "SoundCloud's web API (unofficial, may break)"

static const CTUI_WM_FEEDS_SVC_KIND KINDS[] = {
    {"following", "People followed: their tracks", NULL},
};

static const CTUI_WM_FEEDS_SVC_KIND SINGLES[] = {
    {"artist", "An artist's tracks", "artist: their name, or their page's URL"},
};

/* the first path segments that are SoundCloud's own pages */
static const char *const RESERVED[] = {
    "artists", "charts",      "connect",      "creators",      "discover",
    "feed",    "for-artists", "go",           "imprint",       "jobs",
    "logout",  "messages",    "mobile",       "notifications", "oembed",
    "pages",   "people",      "player",       "popular",       "premieres",
    "press",   "search",      "settings",     "signin",        "stations",
    "stream",  "tags",        "terms-of-use", "upload",        "you",
};

/* a job's stages (j->stage), RETRIED or'ed in once the client id was
 * scraped again after a refusal */
enum { PROFILE = 1, ASSET, FOLLOWINGS, RETRIED = 0x100 };

/* s[0..n) is a SoundCloud name: letters, digits, - _ */
static int name_ok(const char *s, size_t n) {
  if (n == 0 || n > 100) {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (!isalnum(c) && c != '-' && c != '_') {
      return 0;
    }
  }
  for (size_t i = 0; i < sizeof RESERVED / sizeof *RESERVED; i++) {
    if (strlen(RESERVED[i]) == n && !strncasecmp(RESERVED[i], s, n)) {
      return 0;
    }
  }
  return 1;
}

/* typed's path on soundcloud.com, NULL if it isn't one */
static const char *path_of(const char *typed) {
  const char *p = typed;
  if (!strncasecmp(p, "https://", 8)) {
    p += 8;
  } else if (!strncasecmp(p, "http://", 7)) {
    p += 7;
  }
  if (!strncasecmp(p, "www.", 4)) {
    p += 4;
  } else if (!strncasecmp(p, "m.", 2)) {
    p += 2;
  }
  return strncasecmp(p, "soundcloud.com/", 15) ? NULL : p + 15;
}

/* the artist in (their page's URL; bare = 1: a name too) into out: 0, or
 * -1 */
static int artist(const char *in, int bare, char *out, size_t cap) {
  const char *p = path_of(in);
  if (!p && !bare) {
    return -1;
  }
  if (!p) {
    p = in[0] == '@' ? in + 1 : in;
  }
  size_t n = strcspn(p, "/?#");
  if (!name_ok(p, n) || n >= cap) {
    return -1;
  }
  memcpy(out, p, n);
  out[n] = '\0';
  return 0;
}

static int match(const char *typed) {
  char name[128];
  return artist(typed, 0, name, sizeof name) == 0;
}

/* the user number an artist's page names ("soundcloud://users:N" in its
 * app links): > 0, or 0 */
static long long user_id(const char *body, size_t len) {
  char v[128];
  if (!ctui_wm_feeds_svc_tag(body, len, "meta", "property", "al:android:url",
                             "content", v, sizeof v) ||
      strncmp(v, "soundcloud://users:", 19) != 0 ||
      !isdigit((unsigned char)v[19]) || strlen(v + 19) > 18) {
    return 0;
  }
  for (const char *d = v + 19; *d; d++) {
    if (!isdigit((unsigned char)*d)) {
      return 0;
    }
  }
  return strtoll(v + 19, NULL, 10);
}

static void feed_of(long long id, char *out, size_t cap) {
  snprintf(out, cap,
           "https://feeds.soundcloud.com/users/soundcloud:users:%lld/"
           "sounds.rss",
           id);
}

static int page_failed(CTUI_WM_FEEDS_SVC_JOB *j, const CTUI_WM_FETCHED *r,
                       const char *name) {
  if (r->status == 404) {
    snprintf(j->err, sizeof j->err, "SoundCloud has no artist %s", name);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }
  return ctui_wm_feeds_svc_failed(j, r);
}

/* --- the following list --- */

static int ask_followings(CTUI_WM_FEEDS_SVC_JOB *j, const char *next) {
  const char *id = ctui_wm_feeds_svc_memo(j->memo, MEMO);
  if (next) {
    snprintf(j->url, sizeof j->url, "%s%sclient_id=%s", next,
             strchr(next, '?') ? "&" : "?", id);
  } else {
    snprintf(j->url, sizeof j->url,
             API "/users/%lld/followings?limit=200&client_id=%s", j->n, id);
  }
  j->accept = "application/json";
  j->stage = (j->stage & RETRIED) | FOLLOWINGS;
  return CTUI_WM_FEEDS_SVC_FETCH;
}

/* the last script left in scratch (one per line) asked for, taken off:
 * FETCH, or FAIL if none is left */
static int ask_asset(CTUI_WM_FEEDS_SVC_JOB *j) {
  size_t n = strlen(j->scratch);
  while (n && j->scratch[n - 1] == '\n') {
    j->scratch[--n] = '\0';
  }
  if (!n) {
    snprintf(j->err, sizeof j->err,
             "no client id in SoundCloud's scripts (its web app changed?)");
    return CTUI_WM_FEEDS_SVC_FAIL;
  }
  char *last = strrchr(j->scratch, '\n');
  last = last ? last + 1 : j->scratch;
  snprintf(j->url, sizeof j->url, "%s", last);
  *last = '\0';
  j->stage = (j->stage & RETRIED) | ASSET;
  return CTUI_WM_FEEDS_SVC_FETCH;
}

/* the web app's scripts on the page, one per line into scratch */
static void assets(CTUI_WM_FEEDS_SVC_JOB *j, const char *body, size_t len) {
  CTUI_XML x;
  ctui_xml_init(&x, body, len);
  x.entity = ctui_wm_markup_entity;
  size_t o = 0;
  j->scratch[0] = '\0';
  for (int t; (t = ctui_xml_next(&x)) != CTUI_XML_END;) {
    const char *v;
    size_t n;
    if (t != CTUI_XML_OPEN || !ctui_xml_is(&x, "script") ||
        !ctui_xml_attr(&x, "src", &v, &n) || n <= strlen(ASSETS) ||
        strncmp(v, ASSETS, strlen(ASSETS)) != 0 ||
        n - strlen(ASSETS) != strspn(v + strlen(ASSETS),
                                     "abcdefghijklmnopqrstuvwxyz"
                                     "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_."
                                     "/") ||
        o + n + 2 > sizeof j->scratch) {
      continue;
    }
    memcpy(j->scratch + o, v, n);
    o += n;
    j->scratch[o++] = '\n';
    j->scratch[o] = '\0';
  }
}

/* a script's client id (`client_id:"..."`) kept: 1, or 0 */
static int client_id(CTUI_WM_FEEDS_MEMO *memo, const char *body, size_t len) {
  static const char key[] = "client_id:\"";
  for (const char *p = body, *end = body + len; p < end;) {
    const char *k = memchr(p, 'c', (size_t)(end - p));
    if (!k) {
      break;
    }
    p = k + 1;
    if ((size_t)(end - k) < sizeof key - 1 ||
        memcmp(k, key, sizeof key - 1) != 0) {
      continue;
    }
    const char *v = k + sizeof key - 1;
    size_t n = 0;
    while (v + n < end && isalnum((unsigned char)v[n])) {
      n++;
    }
    if (n >= 16 && n < 64 && v + n < end && v[n] == '"') {
      char id[64];
      memcpy(id, v, n);
      id[n] = '\0';
      ctui_wm_feeds_svc_memo_set(memo, MEMO, id);
      return 1;
    }
  }
  return 0;
}

/* a page of the people followed: each one's tracks followed; FETCH (the
 * next page, or the client id scraped again), DONE, FAIL */
static int followings(CTUI_WM_FEEDS_SVC_JOB *j, const CTUI_WM_FETCHED *r) {
  if ((r->status == 401 || r->status == 403) && !(j->stage & RETRIED)) {
    /* the client id's gone stale: the profile's scripts again */
    ctui_wm_feeds_svc_memo_set(j->memo, MEMO, NULL);
    j->stage = RETRIED | PROFILE;
    snprintf(j->url, sizeof j->url, "https://soundcloud.com/%s", j->account);
    return CTUI_WM_FEEDS_SVC_FETCH;
  }
  if (r->status != 200) {
    if (r->status == 0) {
      return ctui_wm_feeds_svc_failed(j, r);
    }
    snprintf(j->err, sizeof j->err, UNOFFICIAL ": HTTP %d%s", r->status,
             r->status == 401 || r->status == 403 ? ", its client id refused"
                                                  : "");
    return CTUI_WM_FEEDS_SVC_FAIL;
  }
  CTUI_JSON *v = ctui_json_parse(r->body ? r->body : "", NULL, 0);
  const CTUI_JSON *c = ctui_json_get(v, "collection");
  if (!c || c->type != CTUI_JSON_ARRAY) {
    snprintf(j->err, sizeof j->err, UNOFFICIAL ": not its answer");
    ctui_json_free(v);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }
  for (int i = 0; i < c->count; i++) {
    const CTUI_JSON *u = &c->items[i];
    long long id = ctui_json_llong(ctui_json_get(u, "id"), 0);
    const char *name = ctui_json_str(ctui_json_get(u, "username"), NULL);
    if (id <= 0) {
      continue;
    }
    char feed[160];
    feed_of(id, feed, sizeof feed);
    if (ctui_wm_feeds_svc_follow(j, feed, name && name[0] ? name : feed) != 0) {
      ctui_json_free(v);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
  }
  const char *next = ctui_json_str(ctui_json_get(v, "next_href"), NULL);
  int more = next && c->count > 0 && !strncmp(next, API "/", strlen(API) + 1) &&
             strlen(next) < sizeof j->url - 128 && !strpbrk(next, " \r\n");
  int rc = more ? ask_followings(j, next) : CTUI_WM_FEEDS_SVC_DONE;
  ctui_json_free(v);
  return rc;
}

static int list_step(CTUI_WM_FEEDS_SVC_JOB *j, const CTUI_WM_FETCHED *r) {
  if (!r) {
    if (artist(j->in, 1, j->account, sizeof j->account) != 0) {
      snprintf(j->err, sizeof j->err, "not a SoundCloud user: %s", j->in);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
    snprintf(j->url, sizeof j->url, "https://soundcloud.com/%s", j->account);
    j->stage = PROFILE;
    return CTUI_WM_FEEDS_SVC_FETCH;
  }
  switch (j->stage & ~RETRIED) {
  case PROFILE: {
    if (r->status != 200) {
      return page_failed(j, r, j->account);
    }
    const char *body = r->body ? r->body : "";
    if (!j->n && !(j->n = user_id(body, r->len))) {
      snprintf(j->err, sizeof j->err, "SoundCloud's page names no user: %s",
               j->account);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
    if (ctui_wm_feeds_svc_memo(j->memo, MEMO)) {
      return ask_followings(j, NULL);
    }
    assets(j, body, r->len);
    return ask_asset(j);
  }
  case ASSET:
    if (r->status == 200 && r->body && client_id(j->memo, r->body, r->len)) {
      return ask_followings(j, NULL);
    }
    return ask_asset(j);
  case FOLLOWINGS:
    return followings(j, r);
  default:
    snprintf(j->err, sizeof j->err, "SoundCloud: lost its way");
    return CTUI_WM_FEEDS_SVC_FAIL;
  }
}

static int step(CTUI_WM_FEEDS_SVC_JOB *j, const CTUI_WM_FETCHED *r) {
  if (j->kind) {
    return list_step(j, r);
  }
  if (!r) {
    if (artist(j->in, j->single != NULL, j->scratch, sizeof j->scratch) != 0) {
      snprintf(j->err, sizeof j->err, "not a SoundCloud artist: %s", j->in);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
    snprintf(j->url, sizeof j->url, "https://soundcloud.com/%s", j->scratch);
    return CTUI_WM_FEEDS_SVC_FETCH;
  }
  if (r->status != 200) {
    return page_failed(j, r, j->scratch);
  }
  const char *body = r->body ? r->body : "";
  long long id = user_id(body, r->len);
  if (!id) {
    snprintf(j->err, sizeof j->err, "SoundCloud's page names no artist: %s",
             j->scratch);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }
  feed_of(id, j->feed, sizeof j->feed);
  if (!ctui_wm_feeds_svc_tag(body, r->len, "meta", "property", "og:title",
                             "content", j->title, sizeof j->title)) {
    snprintf(j->title, sizeof j->title, "%s", j->scratch);
  }
  return CTUI_WM_FEEDS_SVC_DONE;
}

const CTUI_WM_FEEDS_SVC ctui_wm_feeds_svc_soundcloud = {
    .name = "soundcloud",
    .title = "SoundCloud",
    .account = "a SoundCloud user name (or their page's URL)",
    .kinds = KINDS,
    .nkinds = (int)(sizeof KINDS / sizeof *KINDS),
    .singles = SINGLES,
    .nsingles = (int)(sizeof SINGLES / sizeof *SINGLES),
    .site = "feeds.soundcloud.com",
    .host = "api-v2.soundcloud.com",
    .gap_ms = 500,
    .match = match,
    .step = step,
};
