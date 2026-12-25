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

/* text[0..len) is a SoundCloud name: letters, digits, - _ */
static int name_ok(const char *text, size_t len) {
  if (len == 0 || len > 100) {
    return 0;
  }

  for (size_t i = 0; i < len; i++) {
    unsigned char ch = (unsigned char)text[i];
    if (!isalnum(ch) && ch != '-' && ch != '_') {
      return 0;
    }
  }

  for (size_t i = 0; i < sizeof RESERVED / sizeof *RESERVED; i++) {
    if (strlen(RESERVED[i]) == len && !strncasecmp(RESERVED[i], text, len)) {
      return 0;
    }
  }

  return 1;
}

/* typed's path on soundcloud.com, NULL if it isn't one */
static const char *path_of(const char *typed) {
  const char *cur = typed;
  if (!strncasecmp(cur, "https://", 8)) {
    cur += 8;
  }

  else if (!strncasecmp(cur, "http://", 7)) {
    cur += 7;
  }

  if (!strncasecmp(cur, "www.", 4)) {
    cur += 4;
  }

  else if (!strncasecmp(cur, "m.", 2)) {
    cur += 2;
  }

  return strncasecmp(cur, "soundcloud.com/", 15) ? NULL : cur + 15;
}

/* the artist in (their page's URL; bare = 1: a name too) into out: 0, or
 * -1 */
static int artist(const char *in, int bare, char *out, size_t cap) {
  const char *path = path_of(in);
  if (!path && !bare) {
    return -1;
  }

  if (!path) {
    path = in[0] == '@' ? in + 1 : in;
  }

  size_t len = strcspn(path, "/?#");
  if (!name_ok(path, len) || len >= cap) {
    return -1;
  }

  memcpy(out, path, len);
  out[len] = '\0';
  return 0;
}

static int match(const char *typed) {
  char name[128];
  return artist(typed, 0, name, sizeof name) == 0;
}

/* the user number an artist's page names ("soundcloud://users:N" in its
 * app links): > 0, or 0 */
static long long user_id(const char *body, size_t len) {
  char value[128];
  if (!ctui_wm_feeds_svc_tag(body, len, "meta", "property", "al:android:url",
                             "content", value, sizeof value) ||
      strncmp(value, "soundcloud://users:", 19) != 0 ||
      !isdigit((unsigned char)value[19]) || strlen(value + 19) > 18) {
    return 0;
  }

  for (const char *digits = value + 19; *digits; digits++) {
    if (!isdigit((unsigned char)*digits)) {
      return 0;
    }
  }

  return strtoll(value + 19, NULL, 10);
}

static void feed_of(long long id, char *out, size_t cap) {
  snprintf(out, cap,
           "https://feeds.soundcloud.com/users/soundcloud:users:%lld/"
           "sounds.rss",
           id);
}

static int page_failed(CTUI_WM_FEEDS_SVC_JOB *job,
                       const CTUI_WM_FETCHED *fetched, const char *name) {
  if (fetched->status == 404) {
    snprintf(job->err, sizeof job->err, "SoundCloud has no artist %s", name);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }

  return ctui_wm_feeds_svc_failed(job, fetched);
}

/* --- the following list --- */

static int ask_followings(CTUI_WM_FEEDS_SVC_JOB *job, const char *next) {
  const char *id = ctui_wm_feeds_svc_memo(job->memo, MEMO);
  if (next) {
    snprintf(job->url, sizeof job->url, "%s%sclient_id=%s", next,
             strchr(next, '?') ? "&" : "?", id);
  }

  else {
    snprintf(job->url, sizeof job->url,
             API "/users/%lld/followings?limit=200&client_id=%s", job->n, id);
  }

  job->accept = "application/json";
  job->stage = (job->stage & RETRIED) | FOLLOWINGS;
  return CTUI_WM_FEEDS_SVC_FETCH;
}

/* the last script left in scratch (one per line) asked for, taken off:
 * FETCH, or FAIL if none is left */
static int ask_asset(CTUI_WM_FEEDS_SVC_JOB *job) {
  size_t len = strlen(job->scratch);
  while (len && job->scratch[len - 1] == '\n') {
    job->scratch[--len] = '\0';
  }

  if (!len) {
    snprintf(job->err, sizeof job->err,
             "no client id in SoundCloud's scripts (its web app changed?)");
    return CTUI_WM_FEEDS_SVC_FAIL;
  }

  char *last = strrchr(job->scratch, '\n');
  last = last ? last + 1 : job->scratch;
  snprintf(job->url, sizeof job->url, "%s", last);
  *last = '\0';
  job->stage = (job->stage & RETRIED) | ASSET;

  return CTUI_WM_FEEDS_SVC_FETCH;
}

/* the web app's scripts on the page, one per line into scratch */
static void assets(CTUI_WM_FEEDS_SVC_JOB *job, const char *body, size_t len) {
  CTUI_XML x;
  ctui_xml_init(&x, body, len);
  x.entity = cmarkup_entity;
  size_t off = 0;

  job->scratch[0] = '\0';
  for (int token; (token = ctui_xml_next(&x)) != CTUI_XML_END;) {
    const char *value;
    size_t size;

    if (token != CTUI_XML_OPEN || !ctui_xml_is(&x, "script") ||
        !ctui_xml_attr(&x, "src", &value, &size) || size <= strlen(ASSETS) ||
        strncmp(value, ASSETS, strlen(ASSETS)) != 0 ||
        size - strlen(ASSETS) !=
            strspn(value + strlen(ASSETS),
                   "abcdefghijklmnopqrstuvwxyz"
                   "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_."
                   "/") ||
        off + size + 2 > sizeof job->scratch) {
      continue;
    }

    memcpy(job->scratch + off, value, size);
    off += size;
    job->scratch[off++] = '\n';
    job->scratch[off] = '\0';
  }
}

/* a script's client id (`client_id:"..."`) kept: 1, or 0 */
static int client_id(CTUI_WM_FEEDS_MEMO *memo, const char *body, size_t len) {
  static const char key[] = "client_id:\"";
  for (const char *cur = body, *end = body + len; cur < end;) {
    const char *found = memchr(cur, 'c', (size_t)(end - cur));
    if (!found) {
      break;
    }

    cur = found + 1;
    if ((size_t)(end - found) < sizeof key - 1 ||
        memcmp(found, key, sizeof key - 1) != 0) {
      continue;
    }

    const char *value = found + sizeof key - 1;
    size_t count = 0;

    while (value + count < end && isalnum((unsigned char)value[count])) {
      count++;
    }

    if (count >= 16 && count < 64 && value + count < end &&
        value[count] == '"') {
      char id[64];
      memcpy(id, value, count);
      id[count] = '\0';
      ctui_wm_feeds_svc_memo_set(memo, MEMO, id);

      return 1;
    }
  }

  return 0;
}

/* a page of the people followed: each one's tracks followed; FETCH (the
 * next page, or the client id scraped again), DONE, FAIL */
static int followings(CTUI_WM_FEEDS_SVC_JOB *job,
                      const CTUI_WM_FETCHED *fetched) {
  if ((fetched->status == 401 || fetched->status == 403) &&
      !(job->stage & RETRIED)) {
    /* the client id's gone stale: the profile's scripts again */
    ctui_wm_feeds_svc_memo_set(job->memo, MEMO, NULL);
    job->stage = RETRIED | PROFILE;
    snprintf(job->url, sizeof job->url, "https://soundcloud.com/%s",
             job->account);

    return CTUI_WM_FEEDS_SVC_FETCH;
  }

  if (fetched->status != 200) {
    if (fetched->status == 0) {
      return ctui_wm_feeds_svc_failed(job, fetched);
    }

    snprintf(job->err, sizeof job->err, UNOFFICIAL ": HTTP %d%s",
             fetched->status,
             fetched->status == 401 || fetched->status == 403
                 ? ", its client id refused"
                 : "");
    return CTUI_WM_FEEDS_SVC_FAIL;
  }

  CTUI_JSON *value =
      ctui_json_parse(fetched->body ? fetched->body : "", NULL, 0);
  const CTUI_JSON *child = ctui_json_get(value, "collection");

  if (!child || child->type != CTUI_JSON_ARRAY) {
    snprintf(job->err, sizeof job->err, UNOFFICIAL ": not its answer");
    ctui_json_free(value);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }

  for (int i = 0; i < child->count; i++) {
    const CTUI_JSON *item = &child->items[i];
    long long id = ctui_json_llong(ctui_json_get(item, "id"), 0);
    const char *name = ctui_json_str(ctui_json_get(item, "username"), NULL);

    if (id <= 0) {
      continue;
    }

    char feed[160];
    feed_of(id, feed, sizeof feed);

    if (ctui_wm_feeds_svc_follow(job, feed, name && name[0] ? name : feed) !=
        0) {
      ctui_json_free(value);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
  }

  const char *next = ctui_json_str(ctui_json_get(value, "next_href"), NULL);
  int more = next && child->count > 0 &&
             !strncmp(next, API "/", strlen(API) + 1) &&
             strlen(next) < sizeof job->url - 128 && !strpbrk(next, " \r\n");
  int rc = more ? ask_followings(job, next) : CTUI_WM_FEEDS_SVC_DONE;

  ctui_json_free(value);
  return rc;
}

static int list_step(CTUI_WM_FEEDS_SVC_JOB *job,
                     const CTUI_WM_FETCHED *fetched) {
  if (!fetched) {
    if (artist(job->in, 1, job->account, sizeof job->account) != 0) {
      snprintf(job->err, sizeof job->err, "not a SoundCloud user: %s", job->in);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }

    snprintf(job->url, sizeof job->url, "https://soundcloud.com/%s",
             job->account);
    job->stage = PROFILE;
    return CTUI_WM_FEEDS_SVC_FETCH;
  }

  switch (job->stage & ~RETRIED) {
  case PROFILE: {
    if (fetched->status != 200) {
      return page_failed(job, fetched, job->account);
    }

    const char *body = fetched->body ? fetched->body : "";
    if (!job->n && !(job->n = user_id(body, fetched->len))) {
      snprintf(job->err, sizeof job->err, "SoundCloud's page names no user: %s",
               job->account);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }

    if (ctui_wm_feeds_svc_memo(job->memo, MEMO)) {
      return ask_followings(job, NULL);
    }

    assets(job, body, fetched->len);
    return ask_asset(job);
  }

  case ASSET:
    if (fetched->status == 200 && fetched->body &&
        client_id(job->memo, fetched->body, fetched->len)) {
      return ask_followings(job, NULL);
    }

    return ask_asset(job);
  case FOLLOWINGS:
    return followings(job, fetched);
  default:
    snprintf(job->err, sizeof job->err, "SoundCloud: lost its way");
    return CTUI_WM_FEEDS_SVC_FAIL;
  }
}

static int step(CTUI_WM_FEEDS_SVC_JOB *job, const CTUI_WM_FETCHED *fetched) {
  if (job->kind) {
    return list_step(job, fetched);
  }

  if (!fetched) {
    if (artist(job->in, job->single != NULL, job->scratch,
               sizeof job->scratch) != 0) {
      snprintf(job->err, sizeof job->err, "not a SoundCloud artist: %s",
               job->in);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }

    snprintf(job->url, sizeof job->url, "https://soundcloud.com/%s",
             job->scratch);
    return CTUI_WM_FEEDS_SVC_FETCH;
  }

  if (fetched->status != 200) {
    return page_failed(job, fetched, job->scratch);
  }

  const char *body = fetched->body ? fetched->body : "";
  long long id = user_id(body, fetched->len);

  if (!id) {
    snprintf(job->err, sizeof job->err, "SoundCloud's page names no artist: %s",
             job->scratch);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }

  feed_of(id, job->feed, sizeof job->feed);
  if (!ctui_wm_feeds_svc_tag(body, fetched->len, "meta", "property", "og:title",
                             "content", job->title, sizeof job->title)) {
    snprintf(job->title, sizeof job->title, "%s", job->scratch);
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
