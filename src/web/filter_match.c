/* Filter lists (filter.h): the rules indexed and matched. uBlock
 * Origin's way: a rule is found by the host it names (||host^ and
 * what follows a separator: the address's host and each host above it
 * are looked up) or by one token of its pattern (a run of letters,
 * digits and % that an address matching it must have whole -- a
 * regex's from the characters it can't match without: the address's
 * tokens are looked up) or by the pages its domain= names
 * (the page's host, each above it and its entity -- google.* -- are
 * looked up); the rest are tried for every address. A rule is
 * checked whole once found; the earliest that holds is the one named. */
#define _POSIX_C_SOURCE 200809L

#include "web/filter_internal.h"

#include "web/cookies.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* an address's tokens are looked up in its first this many bytes */
#define TOKENS_MAX 8192

uint64_t ctui_wm_filter_hash(const char *s, size_t n) {
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ (unsigned char)s[i]) * 1099511628211ull;
  }
  return h ? h : 1;
}

/* --- the index --- */

int *ctui_wm_filter_slot(FILTER_MAP *m, uint64_t key) {
  if ((m->n + 1) * 2 > m->cap) {
    size_t cap = m->cap ? m->cap * 2 : 64;
    uint64_t *keys = calloc(cap, sizeof *keys);
    int *heads = malloc(cap * sizeof *heads);
    if (!keys || !heads) {
      free(keys);
      free(heads);
      return NULL;
    }
    for (size_t i = 0; i < m->cap; i++) {
      if (m->keys[i]) {
        size_t j = m->keys[i] & (cap - 1);
        while (keys[j]) {
          j = (j + 1) & (cap - 1);
        }
        keys[j] = m->keys[i];
        heads[j] = m->heads[i];
      }
    }
    free(m->keys);
    free(m->heads);
    m->keys = keys;
    m->heads = heads;
    m->cap = cap;
  }
  size_t j = key & (m->cap - 1);
  while (m->keys[j] && m->keys[j] != key) {
    j = (j + 1) & (m->cap - 1);
  }
  if (!m->keys[j]) {
    m->keys[j] = key;
    m->heads[j] = -1;
    m->n++;
  }
  return &m->heads[j];
}

int ctui_wm_filter_get(const FILTER_MAP *m, uint64_t key) {
  if (!m->cap) {
    return -1;
  }
  size_t j = key & (m->cap - 1);
  while (m->keys[j]) {
    if (m->keys[j] == key) {
      return m->heads[j];
    }
    j = (j + 1) & (m->cap - 1);
  }
  return -1;
}

static int token_char(char c) { return isalnum((unsigned char)c) || c == '%'; }

/* a host's characters (lower case) */
static int host_char(char c) {
  return islower((unsigned char)c) || isdigit((unsigned char)c) || c == '.' ||
         c == '-' || c == '_';
}

/* the host r names (||host^, ||host/..., ||host:port, ||host|): its
 * key into *key, 1; 0 not one */
static int rule_host(const FILTER_RULE *r, uint64_t *key) {
  if (!r->host || FILTER_RE(r)) {
    return 0;
  }
  char h[256];
  size_t i = 0;
  for (; r->pat[i] && i < sizeof h; i++) {
    h[i] = (char)tolower((unsigned char)r->pat[i]);
    if (!host_char(h[i])) {
      break;
    }
  }
  char c = r->pat[i];
  if (!i || i >= sizeof h ||
      !(c == '^' || c == '/' || c == ':' || (c == '\0' && r->end))) {
    return 0;
  }
  *key = ctui_wm_filter_hash(h, i);
  return 1;
}

/* tokens too common to tell rules apart (each would hold thousands) */
static const char *const COMMON[] = {
    "http",   "https",  "www", "com", "net", "org", "js",  "html", "php",
    "png",    "jpg",    "gif", "css", "cdn", "api", "min", "img",  "static",
    "assets", "images", "co",  "uk",  "de",  "io",  "v1",  "v2"};

static int common(const char *t, size_t n) {
  for (size_t i = 0; i < sizeof COMMON / sizeof *COMMON; i++) {
    if (strlen(COMMON[i]) == n && !strncmp(COMMON[i], t, n)) {
      return 1;
    }
  }
  return 0;
}

/* the best token of r's pattern -- whole in any address it matches: not
 * next to a *, at the pattern's start only when it's anchored there, at
 * its end only when it ends there -- into *key, 1; 0 none */
static int rule_token(const FILTER_RULE *r, uint64_t *key) {
  const char *p = r->pat;
  size_t n = strlen(p);
  long best = 0;
  for (size_t i = 0; i < n;) {
    if (!token_char(p[i])) {
      i++;
      continue;
    }
    size_t a = i;
    while (i < n && token_char(p[i])) {
      i++;
    }
    int left = a ? p[a - 1] != '*' : r->host || r->start;
    int right = i < n ? p[i] != '*' : r->end;
    char t[256] = "";
    size_t tn = i - a;
    if (!left || !right || tn >= sizeof t) {
      continue;
    }
    for (size_t k = 0; k < tn; k++) {
      t[k] = (char)tolower((unsigned char)p[a + k]);
    }
    long score = (long)tn + (common(t, tn) ? 0 : tn > 1 ? 1000 : 100);
    if (score > best) {
      best = score;
      *key = ctui_wm_filter_hash(t, tn);
    }
  }
  return best > 0;
}

/* rule i put first in the chain at *head: 0, or -1 without memory */
static int link(CTUI_WM_FILTER *f, int *head, int i) {
  if (!head) {
    return -1;
  }
  if (f->nlinks == f->caplinks) {
    int cap = f->caplinks ? f->caplinks * 2 : 256;
    FILTER_LINK *x = realloc(f->links, sizeof *x * (size_t)cap);
    if (!x) {
      return -1;
    }
    f->links = x;
    f->caplinks = cap;
  }
  f->links[f->nlinks] = (FILTER_LINK){i, *head};
  *head = f->nlinks++;
  return 0;
}

/* r's domain= names every page it's for (none excluded alone) */
static int pages_named(const FILTER_RULE *r) {
  const char *list = FILTER_DOMAINS(r);
  if (!list || !*list) {
    return 0;
  }
  for (const char *d = list; *d; d += strlen(d) + 1) {
    if (*d == '~') {
      return 0;
    }
  }
  return 1;
}

int ctui_wm_filter_index(CTUI_WM_FILTER *f, int i) {
  FILTER_RULE *r = &f->rules[i];
  FILTER_INDEX *x = &f->index[r->table];
  uint64_t key;
  int rc = 0;
  if (r->table == FILTER_REMOVEPARAM) {
    /* by the parameter it names: an address's are looked up */
    const char *a = FILTER_ARG(r);
    rc = a && *a && !FILTER_ARGRE(r)
             ? link(f,
                    ctui_wm_filter_slot(&f->rp_names,
                                        ctui_wm_filter_hash(a, strlen(a))),
                    i)
             : link(f, &f->rp_other, i);
    f->nrp += rc == 0;
    return rc;
  }
  f->ndoc += r->table == FILTER_ALLOW && (r->types & CTUI_WM_FILTER_DOCUMENT);
  if (rule_host(r, &key)) {
    rc = link(f, ctui_wm_filter_slot(&x->hosts, key), i);
  } else if (rule_token(r, &key)) {
    rc = link(f, ctui_wm_filter_slot(&x->tokens, key), i);
  } else if (pages_named(r)) {
    for (const char *d = FILTER_DOMAINS(r); !rc && *d; d += strlen(d) + 1) {
      rc = link(
          f, ctui_wm_filter_slot(&x->pages, ctui_wm_filter_hash(d, strlen(d))),
          i);
    }
  } else {
    rc = link(f, &x->any, i);
  }
  x->n += rc == 0;
  return rc;
}

void ctui_wm_filter_index_free(CTUI_WM_FILTER *f) {
  for (int t = 0; t < FILTER_TABLES; t++) {
    free(f->index[t].hosts.keys);
    free(f->index[t].hosts.heads);
    free(f->index[t].tokens.keys);
    free(f->index[t].tokens.heads);
    free(f->index[t].pages.keys);
    free(f->index[t].pages.heads);
  }
  free(f->rp_names.keys);
  free(f->rp_names.heads);
  free(f->links);
}

/* --- matching --- */

/* what's fetched, worked out once for all the rules */
typedef struct {
  const char *url, *lower; /* lower: in lower case */
  const char *host;        /* the address's, in lower (hn bytes) */
  char site[128];
  char phost[256], psite[128]; /* the page's ("" none) */
  size_t hn, phn;
  int third, sthird; /* another site, another host */
  int type;
  int all; /* every rule in turn: a regex run without its literal first */
} CTX;

/* a separator (^): not a letter, a digit, _ - . % */
static int sep(char c) {
  return !(isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.' ||
           c == '%');
}

/* p (with * and ^) matches all of s; lead: or anywhere from its start
 * on (as if p began with *), tail: or only its start (as if p ended in
 * *). One star remembered: O(|p| |s|) at worst */
static int glob(const char *p, const char *s, int lead, int tail) {
  const char *sp = lead ? p : NULL, *ss = s;
  while (*s) {
    if (!*p && tail) {
      return 1;
    }
    if (*p == '*') {
      sp = ++p;
      ss = s;
      continue;
    }
    if (*p && (*p == '^' ? sep(*s) : *p == *s)) {
      p++;
      s++;
      continue;
    }
    if (sp) {
      p = sp;
      s = ++ss;
      continue;
    }
    return 0;
  }
  while (*p == '*' || *p == '^') {
    p++; /* ^ at the end matches the end */
  }
  return !*p;
}

/* the host of url: its start and its length (0: none) */
static size_t host_of(const char *url, const char **h) {
  const char *s = strstr(url, "://");
  if (!s) {
    *h = url;
    return 0;
  }
  s += 3;
  size_t n = strcspn(s, "/?#");
  const char *at = memchr(s, '@', n);
  if (at) {
    n -= (size_t)(at + 1 - s);
    s = at + 1;
  }
  size_t port = 0;
  while (port < n && s[port] != ':') {
    port++;
  }
  *h = s;
  return port;
}

/* url's host into out (lower case, "" none): its length */
static size_t lower_host(const char *url, char *out, size_t cap) {
  const char *h;
  size_t hn = url ? host_of(url, &h) : 0;
  if (hn >= cap) {
    hn = 0;
  }
  for (size_t i = 0; i < hn; i++) {
    out[i] = (char)tolower((unsigned char)h[i]);
  }
  out[hn] = '\0';
  return hn;
}

static int pattern(const FILTER_RULE *r, const CTX *c) {
  if (FILTER_RE(r)) {
    return (c->all || !*r->pat ||
            strstr(r->matchcase ? c->url : c->lower, r->pat)) &&
           regexec(r->more->re, c->url, 0, NULL, 0) == 0;
  }
  const char *u = r->matchcase ? c->url : c->lower;
  if (r->host) {
    const char *h;
    size_t hn = host_of(u, &h);
    for (size_t i = 0; i < hn; i++) {
      if ((i == 0 || h[i - 1] == '.') && glob(r->pat, h + i, 0, !r->end)) {
        return 1;
      }
    }
    return 0;
  }
  return glob(r->pat, u, !r->start, !r->end);
}

/* host (lower case, hn bytes) is d or under it */
static int under(const char *host, size_t hn, const char *d, size_t dn) {
  return dn && hn >= dn && !strncmp(host + hn - dn, d, dn) &&
         (hn == dn || host[hn - dn - 1] == '.');
}

/* host is under d: d itself, or an entity (google.*: google.com,
 * www.google.co.uk, ... by the site's public suffix) */
static int names_host(const char *host, size_t hn, const char *site,
                      const char *d) {
  size_t dn = strlen(d);
  if (dn < 3 || strcmp(d + dn - 2, ".*")) {
    return under(host, hn, d, dn);
  }
  const char *suffix = strchr(site, '.');
  char full[512];
  int k = suffix
              ? snprintf(full, sizeof full, "%.*s%s", (int)(dn - 2), d, suffix)
              : -1;
  return k > 0 && (size_t)k < sizeof full && under(host, hn, full, (size_t)k);
}

/* (filter_internal.h) */
int ctui_wm_filter_listed(const char *list, const char *host, size_t hn,
                          const char *site) {
  if (!list) {
    return 1;
  }
  int any_in = 0, in = 0;
  for (const char *d = list; *d; d += strlen(d) + 1) {
    if (*d == '~') {
      if (names_host(host, hn, site, d + 1)) {
        return 0;
      }
    } else {
      any_in = 1;
      in = in || names_host(host, hn, site, d);
    }
  }
  return !any_in || in;
}

static int parties(int p, const CTX *c) {
  return !((p & FILTER_1P) && c->third) && !((p & FILTER_3P) && !c->third) &&
         !((p & FILTER_S1P) && c->sthird) && !((p & FILTER_S3P) && !c->sthird);
}

static int applies(const FILTER_RULE *r, const CTX *c) {
  return !r->off && (r->types & c->type) && parties(r->party, c) &&
         ctui_wm_filter_listed(FILTER_DOMAINS(r), c->phost, c->phn, c->psite) &&
         ctui_wm_filter_listed(FILTER_TO(r), c->host, c->hn, c->site) &&
         pattern(r, c);
}

/* what a scan does with each rule it finds (j in f->rules) */
typedef void (*VISIT)(const CTUI_WM_FILTER *f, int j, const CTX *c, void *acc);

/* the earliest that holds, an important one apart (BEST) */
typedef struct {
  int best, imp;
} BEST;

static void earliest(const CTUI_WM_FILTER *f, int j, const CTX *c, void *acc) {
  BEST *b = acc;
  const FILTER_RULE *r = &f->rules[j];
  if (j < (r->important ? b->imp : b->best) && applies(r, c)) {
    *(r->important ? &b->imp : &b->best) = j;
  }
}

static void chain(const CTUI_WM_FILTER *f, int head, const CTX *c, VISIT v,
                  void *acc) {
  for (int l = head; l >= 0; l = f->links[l].next) {
    v(f, f->links[l].rule, c, acc);
  }
}

void ctui_wm_filter_page_keys(const char *host, size_t hn, const char *site,
                              void (*fn)(void *ctx, uint64_t key), void *ctx) {
  const char *ps = strchr(site, '.');
  size_t psn = ps ? strlen(ps) : 0;
  for (size_t i = 0; i < hn; i++) {
    if (i && host[i - 1] != '.') {
      continue;
    }
    const char *h = host + i;
    size_t n = hn - i;
    fn(ctx, ctui_wm_filter_hash(h, n));
    if (psn && n > psn && !strncmp(h + n - psn, ps, psn)) {
      char e[260];
      size_t en = n - psn;
      if (en + 2 <= sizeof e) {
        memcpy(e, h, en);
        memcpy(e + en, ".*", 2);
        fn(ctx, ctui_wm_filter_hash(e, en + 2));
      }
    }
  }
}

/* a scan's pages: each key's chain visited */
typedef struct {
  const CTUI_WM_FILTER *f;
  const FILTER_MAP *m;
  const CTX *c;
  VISIT v;
  void *acc;
} PAGES;

static void page_key(void *ctx, uint64_t key) {
  PAGES *p = ctx;
  chain(p->f, ctui_wm_filter_get(p->m, key), p->c, p->v, p->acc);
}

/* table t's rules that may hold for c, each visited (some more than
 * once) */
static void scan(const CTUI_WM_FILTER *f, int t, const CTX *c, VISIT v,
                 void *acc) {
  const FILTER_INDEX *x = &f->index[t];
  if (!x->n) {
    return;
  }
  /* the host from each label on, to its end -- or to a separator in
   * it, as a rule's ^ / : would match there (a real host has none) */
  for (size_t i = 0; x->hosts.n && i < c->hn; i++) {
    for (size_t j = i + 1; (i == 0 || c->host[i - 1] == '.') && j <= c->hn;
         j++) {
      if (j == c->hn || sep(c->host[j])) {
        chain(f,
              ctui_wm_filter_get(&x->hosts,
                                 ctui_wm_filter_hash(c->host + i, j - i)),
              c, v, acc);
      }
    }
  }
  const char *u = c->lower;
  for (size_t i = 0; x->tokens.n && u[i] && i < TOKENS_MAX;) {
    if (!token_char(u[i])) {
      i++;
      continue;
    }
    size_t a = i;
    while (u[i] && token_char(u[i])) {
      i++;
    }
    chain(f, ctui_wm_filter_get(&x->tokens, ctui_wm_filter_hash(u + a, i - a)),
          c, v, acc);
  }
  /* the page's host and those above it, each as an entity too (its
   * public suffix as .*) */
  if (x->pages.n) {
    PAGES p = {f, &x->pages, c, v, acc};
    ctui_wm_filter_page_keys(c->phost, c->phn, c->psite, page_key, &p);
  }
  chain(f, x->any, c, v, acc);
}

/* c made for url, page, type (lower: url's lower-case copy) */
static void context(CTX *c, const char *url, const char *lower,
                    const char *page, int type) {
  memset(c, 0, sizeof *c);
  c->url = url;
  c->lower = lower;
  c->type = type;
  c->hn = host_of(lower, &c->host);
  c->phn = lower_host(page, c->phost, sizeof c->phost);
  int a =
      c->phn && ctui_wm_cookies_url_site(page, c->psite, sizeof c->psite) == 0;
  int b = ctui_wm_cookies_url_site(url, c->site, sizeof c->site) == 0;
  if (!a) {
    c->psite[0] = '\0';
  }
  if (!b) {
    c->site[0] = '\0';
  }
  c->third = a && (!b || strcmp(c->psite, c->site));
  c->sthird = c->phn && (c->phn != c->hn || strncmp(c->phost, c->host, c->hn));
}

/* url (n bytes) in lower case: stack's when it fits, else malloc'd
 * (NULL without memory) */
static char *lowered(const char *url, size_t n, char *stack, size_t cap) {
  char *lower = n < cap ? stack : malloc(n + 1);
  if (lower) {
    for (size_t i = 0; i <= n; i++) {
      lower[i] = (char)tolower((unsigned char)url[i]);
    }
  }
  return lower;
}

static int named(const CTUI_WM_FILTER *f, int hit, char *why, size_t cap) {
  if (hit != INT_MAX && why && cap) {
    snprintf(why, cap, "%s (%s)", f->rules[hit].text,
             f->sources[f->rules[hit].source]);
  }
  return hit != INT_MAX;
}

int ctui_wm_filter_trusted(const CTUI_WM_FILTER *f, const char *page) {
  if (!f || !f->ndoc || !page || !*page) {
    return 0;
  }
  size_t n = strlen(page);
  char stack[2048];
  char *lower = lowered(page, n, stack, sizeof stack);
  if (!lower) {
    return 0;
  }
  CTX c;
  context(&c, page, lower, page, CTUI_WM_FILTER_DOCUMENT);
  BEST b = {INT_MAX, INT_MAX};
  scan(f, FILTER_ALLOW, &c, earliest, &b);
  if (lower != stack) {
    free(lower);
  }
  return b.best != INT_MAX || b.imp != INT_MAX;
}

int ctui_wm_filter_match(const CTUI_WM_FILTER *f, const char *url,
                         const char *page, int type, char *why, size_t cap) {
  if (!f || !f->n || !url || ctui_wm_filter_trusted(f, page)) {
    return 0;
  }
  size_t n = strlen(url);
  char stack[2048];
  char *lower = lowered(url, n, stack, sizeof stack);
  if (!lower) {
    return 0;
  }
  CTX c;
  context(&c, url, lower, page, type);
  BEST b = {INT_MAX, INT_MAX};
  scan(f, FILTER_BLOCK, &c, earliest, &b);
  int hit = b.imp != INT_MAX ? b.imp : b.best;
  if (hit != INT_MAX && b.imp == INT_MAX) {
    BEST a = {INT_MAX, INT_MAX};
    scan(f, FILTER_ALLOW, &c, earliest, &a);
    if (a.best != INT_MAX || a.imp != INT_MAX) {
      hit = INT_MAX;
    }
  }
  if (lower != stack) {
    free(lower);
  }
  return named(f, hit, why, cap);
}

int ctui_wm_filter_match_all(const CTUI_WM_FILTER *f, const char *url,
                             const char *page, int type, char *why,
                             size_t cap) {
  if (!f || !f->n || !url || ctui_wm_filter_trusted(f, page)) {
    return 0;
  }
  size_t n = strlen(url);
  char stack[2048];
  char *lower = lowered(url, n, stack, sizeof stack);
  if (!lower) {
    return 0;
  }
  CTX c;
  context(&c, url, lower, page, type);
  c.all = 1;
  int best = INT_MAX, imp = INT_MAX, allowed = 0;
  for (int i = 0; i < f->n; i++) {
    const FILTER_RULE *r = &f->rules[i];
    if ((r->table == FILTER_BLOCK || r->table == FILTER_ALLOW) &&
        applies(r, &c)) {
      if (r->table == FILTER_ALLOW) {
        allowed = 1;
      } else if (r->important) {
        imp = imp < i ? imp : i;
      } else {
        best = best < i ? best : i;
      }
    }
  }
  if (lower != stack) {
    free(lower);
  }
  int hit = imp != INT_MAX ? imp : allowed ? INT_MAX : best;
  return named(f, hit, why, cap);
}

/* the $generichide / $elemhide switches that hold on a page */
static void switches(const CTUI_WM_FILTER *f, int j, const CTX *c, void *acc) {
  const FILTER_RULE *r = &f->rules[j];
  if (applies(r, c)) {
    *(int *)acc |= r->hide;
  }
}

int ctui_wm_filter_hide_bits(const CTUI_WM_FILTER *f, const char *page) {
  if (!f || !page || !f->index[FILTER_HIDE].n) {
    return 0;
  }
  size_t n = strlen(page);
  char stack[2048];
  char *lower = lowered(page, n, stack, sizeof stack);
  if (!lower) {
    return 0;
  }
  CTX c;
  context(&c, page, lower, page, CTUI_WM_FILTER_OTHER);
  int bits = 0;
  scan(f, FILTER_HIDE, &c, switches, &bits);
  if (lower != stack) {
    free(lower);
  }
  return bits;
}

/* --- $removeparam, $redirect --- */

/* param ("name=value", n bytes) removed by rule r */
static int removes(const FILTER_RULE *r, const char *param, size_t n) {
  const char *arg = FILTER_ARG(r);
  if (!arg || !*arg) {
    return 1;
  }
  if (FILTER_ARGRE(r)) {
    char one[2048];
    if (n >= sizeof one) {
      return 0;
    }
    memcpy(one, param, n);
    one[n] = '\0';
    return regexec(FILTER_ARGRE(r), one, 0, NULL, 0) == 0;
  }
  size_t an = strlen(arg);
  const char *eq = memchr(param, '=', n);
  size_t name = eq ? (size_t)(eq - param) : n;
  return name == an && !strncmp(param, arg, an);
}

/* what the chain at head says of param: *gone (a rule removes it), *kept
 * (an exception for it holds) */
static void param_chain(const CTUI_WM_FILTER *f, int head, const CTX *c,
                        const char *param, size_t n, int *gone, int *kept) {
  for (int l = head; l >= 0; l = f->links[l].next) {
    const FILTER_RULE *r = &f->rules[f->links[l].rule];
    int *to = r->exception ? kept : gone;
    if (!*to && removes(r, param, n) && applies(r, c)) {
      *to = 1;
    }
  }
}

int ctui_wm_filter_clean(const CTUI_WM_FILTER *f, const char *url,
                         const char *page, int type, char *out, size_t cap,
                         char *said, size_t saidcap) {
  if (said && saidcap) {
    said[0] = '\0';
  }
  const char *q = url ? strchr(url, '?') : NULL;
  if (!f || !q || !f->nrp || ctui_wm_filter_trusted(f, page ? page : url)) {
    return 0;
  }
  size_t n = strlen(url);
  char stack[2048];
  char *lower = lowered(url, n, stack, sizeof stack);
  char *to = malloc(cap);
  size_t o = (size_t)(q - url);
  if (!lower || !to || o + 1 >= cap) {
    if (lower != stack) {
      free(lower);
    }
    free(to);
    return 0;
  }
  CTX c;
  context(&c, url, lower, page, type);
  /* the query taken apart, what no rule removes put back (into a copy:
   * out stays as it was when nothing goes) */
  size_t frag = strcspn(q, "#");
  memcpy(to, url, o);
  int removed = 0, first = 1, fits = 1;
  for (size_t i = 1; i < frag && fits;) {
    size_t e = i;
    while (e < frag && q[e] != '&') {
      e++;
    }
    const char *eq = memchr(q + i, '=', e - i);
    size_t name = (size_t)((eq ? eq : q + e) - (q + i));
    int gone = 0, kept = 0;
    if (e > i) {
      param_chain(
          f, ctui_wm_filter_get(&f->rp_names, ctui_wm_filter_hash(q + i, name)),
          &c, q + i, e - i, &gone, &kept);
      param_chain(f, f->rp_other, &c, q + i, e - i, &gone, &kept);
    }
    if (gone && !kept) {
      if (said && removed < 8) {
        size_t sl = strlen(said);
        snprintf(said + sl, saidcap - sl, "%s%.*s", removed ? ", " : "",
                 (int)name, q + i);
      }
      removed++;
    } else if (e > i) {
      fits = o + (e - i) + 2 < cap;
      if (fits) {
        to[o++] = first ? '?' : '&';
        memcpy(to + o, q + i, e - i);
        o += e - i;
        first = 0;
      }
    }
    i = e + 1;
  }
  size_t fn = strlen(q + frag);
  if (removed && fits && o + fn + 1 <= cap) {
    memcpy(to + o, q + frag, fn + 1);
    memcpy(out, to, o + fn + 1);
  } else {
    removed = 0;
  }
  if (lower != stack) {
    free(lower);
  }
  free(to);
  return removed;
}

const char *ctui_wm_filter_redirect(const CTUI_WM_FILTER *f, const char *url,
                                    const char *page, int type, char *why,
                                    size_t cap) {
  if (!f || !f->n || !url || ctui_wm_filter_trusted(f, page)) {
    return NULL;
  }
  size_t n = strlen(url);
  char stack[2048];
  char *lower = lowered(url, n, stack, sizeof stack);
  if (!lower) {
    return NULL;
  }
  CTX c;
  context(&c, url, lower, page, type);
  BEST b = {INT_MAX, INT_MAX};
  scan(f, FILTER_BLOCK, &c, earliest, &b);
  int hit = b.imp != INT_MAX ? b.imp : b.best;
  if (hit != INT_MAX && b.imp == INT_MAX) {
    BEST a = {INT_MAX, INT_MAX};
    scan(f, FILTER_ALLOW, &c, earliest, &a);
    hit = a.best != INT_MAX || a.imp != INT_MAX ? INT_MAX : hit;
  }
  int by = hit;
  if (hit != INT_MAX && !FILTER_ARG(&f->rules[hit])) {
    /* blocked: a $redirect-rule= that holds says what instead */
    BEST r = {INT_MAX, INT_MAX};
    scan(f, FILTER_REDIRECT, &c, earliest, &r);
    by = r.imp != INT_MAX ? r.imp : r.best;
  }
  if (lower != stack) {
    free(lower);
  }
  if (hit == INT_MAX || by == INT_MAX) {
    return NULL;
  }
  named(f, by, why, cap);
  return FILTER_ARG(&f->rules[by]);
}
