/* ctui-feeds' services (svc.h): the table and what drives a job */
#define _POSIX_C_SOURCE 200809L

#include "svc.h"

#include "refresh.h"

#include "markup/markup.h"
#include "json/xml.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_FETCHES 60
#define TIMEOUT_MS 30000

static const CTUI_WM_FEEDS_SVC *const SVCS[] = {
    &ctui_wm_feeds_svc_github,
    &ctui_wm_feeds_svc_youtube,
    &ctui_wm_feeds_svc_soundcloud,
};
#define NSVCS ((int)(sizeof SVCS / sizeof *SVCS))

const CTUI_WM_FEEDS_SVC *const *ctui_wm_feeds_svcs(int *count) {
  *count = NSVCS;
  return SVCS;
}

const CTUI_WM_FEEDS_SVC *ctui_wm_feeds_svc_find(const char *name) {
  for (int i = 0; name && i < NSVCS; i++) {
    if (!strcmp(SVCS[i]->name, name)) {
      return SVCS[i];
    }
  }

  return NULL;
}

const CTUI_WM_FEEDS_SVC_KIND *
ctui_wm_feeds_svc_kind(const CTUI_WM_FEEDS_SVC *service, const char *kind) {
  for (int i = 0; service && kind && i < service->nkinds; i++) {
    if (!strcmp(service->kinds[i].name, kind)) {
      return &service->kinds[i];
    }
  }

  return NULL;
}

const CTUI_WM_FEEDS_SVC *ctui_wm_feeds_svc_match(const char *typed) {
  for (int i = 0; i < NSVCS; i++) {
    if (SVCS[i]->match(typed)) {
      return SVCS[i];
    }
  }

  return NULL;
}

int ctui_wm_feeds_svc_begin(CTUI_WM_FEEDS_SVC_JOB *job,
                            const CTUI_WM_FEEDS_SVC *service, const char *kind,
                            const char *in, CTUI_WM_FEEDS_MEMO *memo) {
  memset(job, 0, sizeof *job);
  job->svc = service;
  job->memo = memo;
  const CTUI_WM_FEEDS_SVC_KIND *svc_kind =
      kind ? ctui_wm_feeds_svc_kind(service, kind) : NULL;

  for (int i = 0; kind && !svc_kind && i < service->nsingles; i++) {
    if (!strcmp(service->singles[i].name, kind)) {
      job->single = service->singles[i].name;
      kind = NULL;
    }
  }

  if (kind && !svc_kind) {
    snprintf(job->err, sizeof job->err, "%s has no list \"%s\"", service->title,
             kind);
    return -1;
  }

  job->kind = svc_kind ? svc_kind->name : NULL;
  /* trimmed */
  while (*in == ' ' || *in == '\t') {
    in++;
  }

  size_t len = strlen(in);
  while (len &&
         (in[len - 1] == ' ' || in[len - 1] == '\t' || in[len - 1] == '\n')) {
    len--;
  }

  if (!len || len >= sizeof job->in) {
    snprintf(job->err, sizeof job->err, len ? "too long" : "nothing given");
    return -1;
  }

  memcpy(job->in, in, len);
  job->in[len] = '\0';
  return 0;
}

int ctui_wm_feeds_svc_step(CTUI_WM_FEEDS_SVC_JOB *job,
                           const CTUI_WM_FETCHED *fetched) {
  if (!job->svc) {
    snprintf(job->err, sizeof job->err, "no service");
    return CTUI_WM_FEEDS_SVC_FAIL;
  }

  job->url[0] = '\0';
  job->accept = NULL;
  job->header = NULL;
  int rc = job->svc->step(job, fetched);

  if (rc == CTUI_WM_FEEDS_SVC_FETCH) {
    if (!job->url[0]) {
      snprintf(job->err, sizeof job->err, "%s: nothing to fetch",
               job->svc->title);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }

    if (++job->fetches > MAX_FETCHES) {
      snprintf(job->err, sizeof job->err, "%s: more than %d pages, stopped",
               job->svc->title, MAX_FETCHES);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
  }

  if (rc == CTUI_WM_FEEDS_SVC_FAIL && !job->err[0]) {
    snprintf(job->err, sizeof job->err, "%s: failed", job->svc->title);
  }

  return rc;
}

unsigned ctui_wm_feeds_svc_ask(CTUI_WM_FETCH *fetch,
                               const CTUI_WM_FEEDS_SVC_JOB *job, void *ctx) {
  char accept[256];
  const char *headers[] = {accept, job->header, NULL};
  snprintf(accept, sizeof accept, "Accept: %s",
           job->accept ? job->accept : "*/*");
  CSERVE_HTTP_REQ req = {.url = job->url,
                         .headers = headers,
                         .timeout_ms = TIMEOUT_MS,
                         .max = 8u << 20};

  return ctui_wm_fetch_get(fetch, &req, 1, ctx);
}

int ctui_wm_feeds_svc_run(CTUI_WM_FEEDS_SVC_JOB *job, CTUI_WM_FETCH *fetch) {
  int rc = ctui_wm_feeds_svc_step(job, NULL);
  while (rc == CTUI_WM_FEEDS_SVC_FETCH) {
    unsigned id = ctui_wm_feeds_svc_ask(fetch, job, NULL);
    CTUI_WM_FETCHED fetched;

    if (!id || !ctui_wm_feeds_wait(fetch, id, TIMEOUT_MS + 5000, &fetched)) {
      snprintf(job->err, sizeof job->err, "%s: no answer", job->url);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }

    rc = ctui_wm_feeds_svc_step(job, &fetched);
    ctui_wm_fetched_free(&fetched);
  }

  return rc;
}

void ctui_wm_feeds_svc_pace(CTUI_WM_FETCH *fetch) {
  for (int i = 0; i < NSVCS; i++) {
    if (SVCS[i]->host) {
      ctui_wm_fetch_pace(fetch, SVCS[i]->host, SVCS[i]->gap_ms);
    }
  }
}

void ctui_wm_feeds_svc_job_free(CTUI_WM_FEEDS_SVC_JOB *job) {
  for (int i = 0; i < job->nfollows; i++) {
    free(job->follows[i].url);
    free(job->follows[i].title);
  }

  free(job->follows);
  job->follows = NULL;
  job->nfollows = job->capfollows = 0;
}

int ctui_wm_feeds_svc_follow(CTUI_WM_FEEDS_SVC_JOB *job, const char *url,
                             const char *title) {
  for (int i = 0; i < job->nfollows; i++) {
    if (!strcmp(job->follows[i].url, url)) {
      return 0;
    }
  }

  if (job->nfollows == job->capfollows) {
    int cap = job->capfollows ? job->capfollows * 2 : 64;
    CTUI_WM_FEEDS_FOLLOW *follow =
        realloc(job->follows, (size_t)cap * sizeof *follow);

    if (!follow) {
      snprintf(job->err, sizeof job->err, "out of memory");
      return -1;
    }

    job->follows = follow;
    job->capfollows = cap;
  }

  CTUI_WM_FEEDS_FOLLOW *feeds_follow = &job->follows[job->nfollows];
  feeds_follow->url = strdup(url);
  feeds_follow->title = strdup(title ? title : "");

  if (!feeds_follow->url || !feeds_follow->title) {
    free(feeds_follow->url);
    free(feeds_follow->title);
    snprintf(job->err, sizeof job->err, "out of memory");

    return -1;
  }

  job->nfollows++;
  return 0;
}

int ctui_wm_feeds_svc_failed(CTUI_WM_FEEDS_SVC_JOB *job,
                             const CTUI_WM_FETCHED *fetched) {
  if (fetched->status == 0) {
    snprintf(job->err, sizeof job->err, "%s",
             fetched->err[0] ? fetched->err : "failed");
  }

  else {
    snprintf(job->err, sizeof job->err, "HTTP %d", fetched->status);
  }

  return CTUI_WM_FEEDS_SVC_FAIL;
}

int ctui_wm_feeds_svc_tag(const char *html, size_t text_len, const char *tag,
                          const char *key, const char *val, const char *want,
                          char *out, size_t cap) {
  CTUI_XML x;
  ctui_xml_init(&x, html, text_len);
  x.entity = cmarkup_entity;
  size_t value_len = strlen(val);

  for (int token; (token = ctui_xml_next(&x)) != CTUI_XML_END;) {
    const char *value;
    const char *w;
    size_t len;
    size_t wlen;

    if (token != CTUI_XML_OPEN || !ctui_xml_is(&x, tag) ||
        !ctui_xml_attr(&x, key, &value, &len) || len != value_len ||
        strncasecmp(value, val, value_len) != 0 ||
        !ctui_xml_attr(&x, want, &w, &wlen)) {
      continue;
    }

    CTUI_BUF buf = {0};
    ctui_xml_unescape(w, wlen, cmarkup_entity, &buf);
    int ok = buf.s && buf.len < cap;

    if (ok) {
      memcpy(out, buf.s, buf.len + 1);
    }

    free(buf.s);
    return ok;
  }

  return 0;
}

/* --- the memo --- */

#define MEMOS CTUI_WM_FEEDS_MEMOS

static void memo_write(const CTUI_WM_FEEDS_MEMO *memo) {
  if (!memo->path[0]) {
    return;
  }

  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "{", 1);

  for (int i = 0, first = 1; i < MEMOS; i++) {
    if (memo->e[i].key[0]) {
      ctui_buf_printf(&buf, "%s\n  ", first ? "" : ",");
      ctui_json_quote(&buf, memo->e[i].key);
      ctui_buf_add(&buf, ": ", 2);
      ctui_json_quote(&buf, memo->e[i].val);
      first = 0;
    }
  }

  ctui_buf_add(&buf, "\n}\n", 3);
  char tmp[4200];
  snprintf(tmp, sizeof tmp, "%s.tmp", memo->path);
  FILE *file = buf.s ? fopen(tmp, "w") : NULL;
  int ok = file && fwrite(buf.s, 1, buf.len, file) == buf.len;

  if (file && fclose(file) != 0) {
    ok = 0;
  }

  if (!ok || rename(tmp, memo->path) != 0) {
    remove(tmp);
  }

  free(buf.s);
}

void ctui_wm_feeds_svc_memo_at(CTUI_WM_FEEDS_MEMO *memo, const char *dir) {
  memset(memo, 0, sizeof *memo);
  snprintf(memo->path, sizeof memo->path, "%s/services.json", dir);
  FILE *file = fopen(memo->path, "rb");

  if (!file) {
    return;
  }

  char buf[16384];
  size_t got = fread(buf, 1, sizeof buf - 1, file);

  fclose(file);
  buf[got] = '\0';
  CTUI_JSON *value = ctui_json_parse(buf, NULL, 0);

  for (int i = 0, k = 0; value && value->type == CTUI_JSON_OBJECT &&
                         i < value->count && k < MEMOS;
       i++) {
    const char *val = ctui_json_str(&value->items[i], NULL);
    if (val && value->keys[i] &&
        strlen(value->keys[i]) < sizeof memo->e[k].key &&
        strlen(val) < sizeof memo->e[k].val) {
      snprintf(memo->e[k].key, sizeof memo->e[k].key, "%s", value->keys[i]);
      snprintf(memo->e[k].val, sizeof memo->e[k].val, "%s", val);
      k++;
    }
  }

  ctui_json_free(value);
}

const char *ctui_wm_feeds_svc_memo(const CTUI_WM_FEEDS_MEMO *memo,
                                   const char *key) {
  if (!memo) {
    return NULL;
  }

  for (int i = 0; i < MEMOS; i++) {
    if (memo->e[i].key[0] && !strcmp(memo->e[i].key, key)) {
      return memo->e[i].val;
    }
  }

  return NULL;
}

void ctui_wm_feeds_svc_memo_set(CTUI_WM_FEEDS_MEMO *memo, const char *key,
                                const char *val) {
  if (!memo) {
    return;
  }

  if (strlen(key) >= sizeof memo->e[0].key ||
      (val && strlen(val) >= sizeof memo->e[0].val)) {
    return;
  }

  int at = -1;
  for (int i = 0; i < MEMOS; i++) {
    if (memo->e[i].key[0] && !strcmp(memo->e[i].key, key)) {
      at = i;
      break;
    }

    if (at < 0 && !memo->e[i].key[0]) {
      at = i;
    }
  }

  if (at < 0) {
    return;
  }

  if (val) {
    snprintf(memo->e[at].key, sizeof memo->e[at].key, "%s", key);
    snprintf(memo->e[at].val, sizeof memo->e[at].val, "%s", val);
  }

  else if (!strcmp(memo->e[at].key, key)) {
    memset(&memo->e[at], 0, sizeof memo->e[at]);
  }

  memo_write(memo);
}
