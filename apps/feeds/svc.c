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

const CTUI_WM_FEEDS_SVC *const *ctui_wm_feeds_svcs(int *n) {
  *n = NSVCS;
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
ctui_wm_feeds_svc_kind(const CTUI_WM_FEEDS_SVC *svc, const char *kind) {
  for (int i = 0; svc && kind && i < svc->nkinds; i++) {
    if (!strcmp(svc->kinds[i].name, kind)) {
      return &svc->kinds[i];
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

int ctui_wm_feeds_svc_begin(CTUI_WM_FEEDS_SVC_JOB *j,
                            const CTUI_WM_FEEDS_SVC *svc, const char *kind,
                            const char *in, CTUI_WM_FEEDS_MEMO *memo) {
  memset(j, 0, sizeof *j);
  j->svc = svc;
  j->memo = memo;
  const CTUI_WM_FEEDS_SVC_KIND *k =
      kind ? ctui_wm_feeds_svc_kind(svc, kind) : NULL;
  for (int i = 0; kind && !k && i < svc->nsingles; i++) {
    if (!strcmp(svc->singles[i].name, kind)) {
      j->single = svc->singles[i].name;
      kind = NULL;
    }
  }
  if (kind && !k) {
    snprintf(j->err, sizeof j->err, "%s has no list \"%s\"", svc->title, kind);
    return -1;
  }
  j->kind = k ? k->name : NULL;
  /* trimmed */
  while (*in == ' ' || *in == '\t') {
    in++;
  }
  size_t n = strlen(in);
  while (n && (in[n - 1] == ' ' || in[n - 1] == '\t' || in[n - 1] == '\n')) {
    n--;
  }
  if (!n || n >= sizeof j->in) {
    snprintf(j->err, sizeof j->err, n ? "too long" : "nothing given");
    return -1;
  }
  memcpy(j->in, in, n);
  j->in[n] = '\0';
  return 0;
}

int ctui_wm_feeds_svc_step(CTUI_WM_FEEDS_SVC_JOB *j, const CTUI_WM_FETCHED *r) {
  if (!j->svc) {
    snprintf(j->err, sizeof j->err, "no service");
    return CTUI_WM_FEEDS_SVC_FAIL;
  }
  j->url[0] = '\0';
  j->accept = NULL;
  j->header = NULL;
  int rc = j->svc->step(j, r);
  if (rc == CTUI_WM_FEEDS_SVC_FETCH) {
    if (!j->url[0]) {
      snprintf(j->err, sizeof j->err, "%s: nothing to fetch", j->svc->title);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
    if (++j->fetches > MAX_FETCHES) {
      snprintf(j->err, sizeof j->err, "%s: more than %d pages, stopped",
               j->svc->title, MAX_FETCHES);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
  }
  if (rc == CTUI_WM_FEEDS_SVC_FAIL && !j->err[0]) {
    snprintf(j->err, sizeof j->err, "%s: failed", j->svc->title);
  }
  return rc;
}

unsigned ctui_wm_feeds_svc_ask(CTUI_WM_FETCH *fx,
                               const CTUI_WM_FEEDS_SVC_JOB *j, void *ctx) {
  char accept[256];
  const char *hs[] = {accept, j->header, NULL};
  snprintf(accept, sizeof accept, "Accept: %s", j->accept ? j->accept : "*/*");
  CTUI_WM_HTTP_REQ req = {
      .url = j->url, .headers = hs, .timeout_ms = TIMEOUT_MS, .max = 8u << 20};
  return ctui_wm_fetch_get(fx, &req, 1, ctx);
}

int ctui_wm_feeds_svc_run(CTUI_WM_FEEDS_SVC_JOB *j, CTUI_WM_FETCH *fx) {
  int rc = ctui_wm_feeds_svc_step(j, NULL);
  while (rc == CTUI_WM_FEEDS_SVC_FETCH) {
    unsigned id = ctui_wm_feeds_svc_ask(fx, j, NULL);
    CTUI_WM_FETCHED r;
    if (!id || !ctui_wm_feeds_wait(fx, id, TIMEOUT_MS + 5000, &r)) {
      snprintf(j->err, sizeof j->err, "%s: no answer", j->url);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
    rc = ctui_wm_feeds_svc_step(j, &r);
    ctui_wm_fetched_free(&r);
  }
  return rc;
}

void ctui_wm_feeds_svc_pace(CTUI_WM_FETCH *fx) {
  for (int i = 0; i < NSVCS; i++) {
    if (SVCS[i]->host) {
      ctui_wm_fetch_pace(fx, SVCS[i]->host, SVCS[i]->gap_ms);
    }
  }
}

void ctui_wm_feeds_svc_job_free(CTUI_WM_FEEDS_SVC_JOB *j) {
  for (int i = 0; i < j->nfollows; i++) {
    free(j->follows[i].url);
    free(j->follows[i].title);
  }
  free(j->follows);
  j->follows = NULL;
  j->nfollows = j->capfollows = 0;
}

int ctui_wm_feeds_svc_follow(CTUI_WM_FEEDS_SVC_JOB *j, const char *url,
                             const char *title) {
  for (int i = 0; i < j->nfollows; i++) {
    if (!strcmp(j->follows[i].url, url)) {
      return 0;
    }
  }
  if (j->nfollows == j->capfollows) {
    int cap = j->capfollows ? j->capfollows * 2 : 64;
    CTUI_WM_FEEDS_FOLLOW *n = realloc(j->follows, (size_t)cap * sizeof *n);
    if (!n) {
      snprintf(j->err, sizeof j->err, "out of memory");
      return -1;
    }
    j->follows = n;
    j->capfollows = cap;
  }
  CTUI_WM_FEEDS_FOLLOW *f = &j->follows[j->nfollows];
  f->url = strdup(url);
  f->title = strdup(title ? title : "");
  if (!f->url || !f->title) {
    free(f->url);
    free(f->title);
    snprintf(j->err, sizeof j->err, "out of memory");
    return -1;
  }
  j->nfollows++;
  return 0;
}

int ctui_wm_feeds_svc_failed(CTUI_WM_FEEDS_SVC_JOB *j,
                             const CTUI_WM_FETCHED *r) {
  if (r->status == 0) {
    snprintf(j->err, sizeof j->err, "%s", r->err[0] ? r->err : "failed");
  } else {
    snprintf(j->err, sizeof j->err, "HTTP %d", r->status);
  }
  return CTUI_WM_FEEDS_SVC_FAIL;
}

int ctui_wm_feeds_svc_tag(const char *html, size_t n, const char *tag,
                          const char *key, const char *val, const char *want,
                          char *out, size_t cap) {
  CTUI_XML x;
  ctui_xml_init(&x, html, n);
  x.entity = ctui_wm_markup_entity;
  size_t vn = strlen(val);
  for (int t; (t = ctui_xml_next(&x)) != CTUI_XML_END;) {
    const char *v, *w;
    size_t len, wlen;
    if (t != CTUI_XML_OPEN || !ctui_xml_is(&x, tag) ||
        !ctui_xml_attr(&x, key, &v, &len) || len != vn ||
        strncasecmp(v, val, vn) != 0 || !ctui_xml_attr(&x, want, &w, &wlen)) {
      continue;
    }
    CTUI_BUF b = {0};
    ctui_xml_unescape(w, wlen, ctui_wm_markup_entity, &b);
    int ok = b.s && b.len < cap;
    if (ok) {
      memcpy(out, b.s, b.len + 1);
    }
    free(b.s);
    return ok;
  }
  return 0;
}

/* --- the memo --- */

#define MEMOS CTUI_WM_FEEDS_MEMOS

static void memo_write(const CTUI_WM_FEEDS_MEMO *m) {
  if (!m->path[0]) {
    return;
  }
  CTUI_BUF b = {0};
  ctui_buf_add(&b, "{", 1);
  for (int i = 0, first = 1; i < MEMOS; i++) {
    if (m->e[i].key[0]) {
      ctui_buf_printf(&b, "%s\n  ", first ? "" : ",");
      ctui_json_quote(&b, m->e[i].key);
      ctui_buf_add(&b, ": ", 2);
      ctui_json_quote(&b, m->e[i].val);
      first = 0;
    }
  }
  ctui_buf_add(&b, "\n}\n", 3);
  char tmp[4200];
  snprintf(tmp, sizeof tmp, "%s.tmp", m->path);
  FILE *f = b.s ? fopen(tmp, "w") : NULL;
  int ok = f && fwrite(b.s, 1, b.len, f) == b.len;
  if (f && fclose(f) != 0) {
    ok = 0;
  }
  if (!ok || rename(tmp, m->path) != 0) {
    remove(tmp);
  }
  free(b.s);
}

void ctui_wm_feeds_svc_memo_at(CTUI_WM_FEEDS_MEMO *m, const char *dir) {
  memset(m, 0, sizeof *m);
  snprintf(m->path, sizeof m->path, "%s/services.json", dir);
  FILE *f = fopen(m->path, "rb");
  if (!f) {
    return;
  }
  char buf[16384];
  size_t n = fread(buf, 1, sizeof buf - 1, f);
  fclose(f);
  buf[n] = '\0';
  CTUI_JSON *v = ctui_json_parse(buf, NULL, 0);
  for (int i = 0, k = 0;
       v && v->type == CTUI_JSON_OBJECT && i < v->count && k < MEMOS; i++) {
    const char *val = ctui_json_str(&v->items[i], NULL);
    if (val && v->keys[i] && strlen(v->keys[i]) < sizeof m->e[k].key &&
        strlen(val) < sizeof m->e[k].val) {
      snprintf(m->e[k].key, sizeof m->e[k].key, "%s", v->keys[i]);
      snprintf(m->e[k].val, sizeof m->e[k].val, "%s", val);
      k++;
    }
  }
  ctui_json_free(v);
}

const char *ctui_wm_feeds_svc_memo(const CTUI_WM_FEEDS_MEMO *m,
                                   const char *key) {
  if (!m) {
    return NULL;
  }
  for (int i = 0; i < MEMOS; i++) {
    if (m->e[i].key[0] && !strcmp(m->e[i].key, key)) {
      return m->e[i].val;
    }
  }
  return NULL;
}

void ctui_wm_feeds_svc_memo_set(CTUI_WM_FEEDS_MEMO *m, const char *key,
                                const char *val) {
  if (!m) {
    return;
  }
  if (strlen(key) >= sizeof m->e[0].key ||
      (val && strlen(val) >= sizeof m->e[0].val)) {
    return;
  }
  int at = -1;
  for (int i = 0; i < MEMOS; i++) {
    if (m->e[i].key[0] && !strcmp(m->e[i].key, key)) {
      at = i;
      break;
    }
    if (at < 0 && !m->e[i].key[0]) {
      at = i;
    }
  }
  if (at < 0) {
    return;
  }
  if (val) {
    snprintf(m->e[at].key, sizeof m->e[at].key, "%s", key);
    snprintf(m->e[at].val, sizeof m->e[at].val, "%s", val);
  } else if (!strcmp(m->e[at].key, key)) {
    memset(&m->e[at], 0, sizeof m->e[at]);
  }
  memo_write(m);
}
