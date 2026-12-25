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

uint64_t ctui_wm_filter_hash(const char *text, size_t len) {
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < len; i++) {
    h = (h ^ (unsigned char)text[i]) * 1099511628211ull;
  }

  return h ? h : 1;
}

/* --- the index --- */

int *ctui_wm_filter_slot(FILTER_MAP *map, uint64_t key) {
  if ((map->n + 1) * 2 > map->cap) {
    size_t cap = map->cap ? map->cap * 2 : 64;
    uint64_t *keys = calloc(cap, sizeof *keys);
    int *heads = malloc(cap * sizeof *heads);

    if (!keys || !heads) {
      free(keys);
      free(heads);
      return NULL;
    }

    for (size_t i = 0; i < map->cap; i++) {
      if (map->keys[i]) {
        size_t j = map->keys[i] & (cap - 1);
        while (keys[j]) {
          j = (j + 1) & (cap - 1);
        }

        keys[j] = map->keys[i];
        heads[j] = map->heads[i];
      }
    }

    free(map->keys);
    free(map->heads);
    map->keys = keys;
    map->heads = heads;
    map->cap = cap;
  }

  size_t j = key & (map->cap - 1);
  while (map->keys[j] && map->keys[j] != key) {
    j = (j + 1) & (map->cap - 1);
  }

  if (!map->keys[j]) {
    map->keys[j] = key;
    map->heads[j] = -1;
    map->n++;
  }

  return &map->heads[j];
}

int ctui_wm_filter_get(const FILTER_MAP *map, uint64_t key) {
  if (!map->cap) {
    return -1;
  }

  size_t j = key & (map->cap - 1);
  while (map->keys[j]) {
    if (map->keys[j] == key) {
      return map->heads[j];
    }

    j = (j + 1) & (map->cap - 1);
  }

  return -1;
}

static int token_char(char ch) {
  return isalnum((unsigned char)ch) || ch == '%';
}

/* a host's characters (lower case) */
static int host_char(char ch) {
  return islower((unsigned char)ch) || isdigit((unsigned char)ch) ||
         ch == '.' || ch == '-' || ch == '_';
}

/* the host `rule` names (||host^, ||host/..., ||host:port, ||host|): its
 * key into *key, 1; 0 not one */
static int rule_host(const FILTER_RULE *rule, uint64_t *key) {
  if (!rule->host || FILTER_RE(rule)) {
    return 0;
  }

  char h[256];
  size_t i = 0;

  for (; rule->pat[i] && i < sizeof h; i++) {
    h[i] = (char)tolower((unsigned char)rule->pat[i]);
    if (!host_char(h[i])) {
      break;
    }
  }

  char ch = rule->pat[i];
  if (!i || i >= sizeof h ||
      !(ch == '^' || ch == '/' || ch == ':' || (ch == '\0' && rule->end))) {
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

static int common(const char *text, size_t len) {
  for (size_t i = 0; i < sizeof COMMON / sizeof *COMMON; i++) {
    if (strlen(COMMON[i]) == len && !strncmp(COMMON[i], text, len)) {
      return 1;
    }
  }

  return 0;
}

/* the best token of `rule`'s pattern -- whole in any address it matches: not
 * next to a *, at the pattern's start only when it's anchored there, at
 * its end only when it ends there -- into *key, 1; 0 none */
static int rule_token(const FILTER_RULE *rule, uint64_t *key) {
  const char *cur = rule->pat;
  size_t len = strlen(cur);
  long best = 0;

  for (size_t i = 0; i < len;) {
    if (!token_char(cur[i])) {
      i++;
      continue;
    }

    size_t token_from = i;
    while (i < len && token_char(cur[i])) {
      i++;
    }

    int left =
        token_from ? cur[token_from - 1] != '*' : rule->host || rule->start;
    int right = i < len ? cur[i] != '*' : rule->end;
    char text[256] = "";
    size_t type_len = i - token_from;

    if (!left || !right || type_len >= sizeof text) {
      continue;
    }

    for (size_t k = 0; k < type_len; k++) {
      text[k] = (char)tolower((unsigned char)cur[token_from + k]);
    }

    long score = (long)type_len + (common(text, type_len) ? 0
                                   : type_len > 1         ? 1000
                                                          : 100);
    if (score > best) {
      best = score;
      *key = ctui_wm_filter_hash(text, type_len);
    }
  }

  return best > 0;
}

/* rule i put first in the chain at *head: 0, or -1 without memory */
static int link(CTUI_WM_FILTER *filter, int *head, int i) {
  if (!head) {
    return -1;
  }

  if (filter->nlinks == filter->caplinks) {
    int cap = filter->caplinks ? filter->caplinks * 2 : 256;
    FILTER_LINK *x = realloc(filter->links, sizeof *x * (size_t)cap);

    if (!x) {
      return -1;
    }

    filter->links = x;
    filter->caplinks = cap;
  }

  filter->links[filter->nlinks] = (FILTER_LINK){i, *head};
  *head = filter->nlinks++;
  return 0;
}

/* `rule`'s domain= names every page it's for (none excluded alone) */
static int pages_named(const FILTER_RULE *rule) {
  const char *list = FILTER_DOMAINS(rule);
  if (!list || !*list) {
    return 0;
  }

  for (const char *domain_at = list; *domain_at;
       domain_at += strlen(domain_at) + 1) {
    if (*domain_at == '~') {
      return 0;
    }
  }

  return 1;
}

int ctui_wm_filter_index(CTUI_WM_FILTER *filter, int i) {
  FILTER_RULE *rule = &filter->rules[i];
  FILTER_INDEX *x = &filter->index[rule->table];
  uint64_t key;
  int rc = 0;

  if (rule->table == FILTER_REMOVEPARAM) {
    /* by the parameter it names: an address's are looked up */
    const char *arg = FILTER_ARG(rule);
    rc = arg && *arg && !FILTER_ARGRE(rule)
             ? link(filter,
                    ctui_wm_filter_slot(&filter->rp_names,
                                        ctui_wm_filter_hash(arg, strlen(arg))),
                    i)
             : link(filter, &filter->rp_other, i);
    filter->nrp += rc == 0;

    return rc;
  }

  filter->ndoc +=
      rule->table == FILTER_ALLOW && (rule->types & CTUI_WM_FILTER_DOCUMENT);
  if (rule_host(rule, &key)) {
    rc = link(filter, ctui_wm_filter_slot(&x->hosts, key), i);
  }

  else if (rule_token(rule, &key)) {
    rc = link(filter, ctui_wm_filter_slot(&x->tokens, key), i);
  }

  else if (pages_named(rule)) {
    for (const char *domains = FILTER_DOMAINS(rule); !rc && *domains;
         domains += strlen(domains) + 1) {
      rc = link(filter,
                ctui_wm_filter_slot(
                    &x->pages, ctui_wm_filter_hash(domains, strlen(domains))),
                i);
    }
  }

  else {
    rc = link(filter, &x->any, i);
  }

  x->n += rc == 0;
  return rc;
}

void ctui_wm_filter_index_free(CTUI_WM_FILTER *filter) {
  for (int table_at = 0; table_at < FILTER_TABLES; table_at++) {
    free(filter->index[table_at].hosts.keys);
    free(filter->index[table_at].hosts.heads);
    free(filter->index[table_at].tokens.keys);
    free(filter->index[table_at].tokens.heads);
    free(filter->index[table_at].pages.keys);
    free(filter->index[table_at].pages.heads);
  }

  free(filter->rp_names.keys);
  free(filter->rp_names.heads);
  free(filter->links);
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
static int sep(char ch) {
  return !(isalnum((unsigned char)ch) || ch == '_' || ch == '-' || ch == '.' ||
           ch == '%');
}

/* `cur` (with * and ^) matches all of `text`; lead: or anywhere from its start
 * on (as if `cur` began with *), tail: or only its start (as if `cur` ended in
 * *). One star remembered: O(|`cur`| |`text`|) at worst */
static int glob(const char *cur, const char *text, int lead, int tail) {
  const char *space = lead ? cur : NULL;
  const char *ss = text;

  while (*text) {
    if (!*cur && tail) {
      return 1;
    }

    if (*cur == '*') {
      space = ++cur;
      ss = text;
      continue;
    }

    if (*cur && (*cur == '^' ? sep(*text) : *cur == *text)) {
      cur++;
      text++;
      continue;
    }

    if (space) {
      cur = space;
      text = ++ss;
      continue;
    }

    return 0;
  }

  while (*cur == '*' || *cur == '^') {
    cur++; /* ^ at the end matches the end */
  }

  return !*cur;
}

/* the host of url: its start and its length (0: none) */
static size_t host_of(const char *url, const char **h) {
  const char *text = strstr(url, "://");
  if (!text) {
    *h = url;
    return 0;
  }

  text += 3;
  size_t len = strcspn(text, "/?#");
  const char *at = memchr(text, '@', len);

  if (at) {
    len -= (size_t)(at + 1 - text);
    text = at + 1;
  }

  size_t port = 0;
  while (port < len && text[port] != ':') {
    port++;
  }

  *h = text;
  return port;
}

/* url's host into out (lower case, "" none): its length */
static size_t lower_host(const char *url, char *out, size_t cap) {
  const char *h;
  size_t head_len = url ? host_of(url, &h) : 0;

  if (head_len >= cap) {
    head_len = 0;
  }

  for (size_t i = 0; i < head_len; i++) {
    out[i] = (char)tolower((unsigned char)h[i]);
  }

  out[head_len] = '\0';
  return head_len;
}

static int pattern(const FILTER_RULE *rule, const CTX *ctx) {
  if (FILTER_RE(rule)) {
    return (ctx->all || !*rule->pat ||
            strstr(rule->matchcase ? ctx->url : ctx->lower, rule->pat)) &&
           regexec(rule->more->re, ctx->url, 0, NULL, 0) == 0;
  }

  const char *url_text = rule->matchcase ? ctx->url : ctx->lower;
  if (rule->host) {
    const char *h;
    size_t head_len = host_of(url_text, &h);

    for (size_t i = 0; i < head_len; i++) {
      if ((i == 0 || h[i - 1] == '.') &&
          glob(rule->pat, h + i, 0, !rule->end)) {
        return 1;
      }
    }

    return 0;
  }

  return glob(rule->pat, url_text, !rule->start, !rule->end);
}

/* host (lower case, `head_len` bytes) is `dir` or under it */
static int under(const char *host, size_t head_len, const char *dir,
                 size_t dir_len) {
  return dir_len && head_len >= dir_len &&
         !strncmp(host + head_len - dir_len, dir, dir_len) &&
         (head_len == dir_len || host[head_len - dir_len - 1] == '.');
}

/* host is under `domain`: `domain` itself, or an entity (google.*: google.com,
 * www.google.co.uk, ... by the site's public suffix) */
static int names_host(const char *host, size_t head_len, const char *site,
                      const char *domain) {
  size_t len = strlen(domain);
  if (len < 3 || strcmp(domain + len - 2, ".*")) {
    return under(host, head_len, domain, len);
  }

  const char *suffix = strchr(site, '.');
  char full[512];
  int written = suffix ? snprintf(full, sizeof full, "%.*s%s", (int)(len - 2),
                                  domain, suffix)
                       : -1;

  return written > 0 && (size_t)written < sizeof full &&
         under(host, head_len, full, (size_t)written);
}

/* (filter_internal.h) */
int ctui_wm_filter_listed(const char *list, const char *host, size_t head_len,
                          const char *site) {
  if (!list) {
    return 1;
  }

  int any_in = 0;
  int in = 0;

  for (const char *domain_at = list; *domain_at;
       domain_at += strlen(domain_at) + 1) {
    if (*domain_at == '~') {
      if (names_host(host, head_len, site, domain_at + 1)) {
        return 0;
      }
    }

    else {
      any_in = 1;
      in = in || names_host(host, head_len, site, domain_at);
    }
  }

  return !any_in || in;
}

static int parties(int party, const CTX *ctx) {
  return !((party & FILTER_1P) && ctx->third) &&
         !((party & FILTER_3P) && !ctx->third) &&
         !((party & FILTER_S1P) && ctx->sthird) &&
         !((party & FILTER_S3P) && !ctx->sthird);
}

static int applies(const FILTER_RULE *rule, const CTX *ctx) {
  return !rule->off && (rule->types & ctx->type) && parties(rule->party, ctx) &&
         ctui_wm_filter_listed(FILTER_DOMAINS(rule), ctx->phost, ctx->phn,
                               ctx->psite) &&
         ctui_wm_filter_listed(FILTER_TO(rule), ctx->host, ctx->hn,
                               ctx->site) &&
         pattern(rule, ctx);
}

/* what a scan does with each rule it finds (`rule_at` in filter->rules) */
typedef void (*VISIT)(const CTUI_WM_FILTER *filter, int rule_at, const CTX *ctx,
                      void *acc);

/* the earliest that holds, an important one apart (BEST) */
typedef struct {
  int best, imp;
} BEST;

static void earliest(const CTUI_WM_FILTER *filter, int j, const CTX *ctx,
                     void *acc) {
  BEST *best = acc;
  const FILTER_RULE *rule = &filter->rules[j];

  if (j < (rule->important ? best->imp : best->best) && applies(rule, ctx)) {
    *(rule->important ? &best->imp : &best->best) = j;
  }
}

static void chain(const CTUI_WM_FILTER *filter, int head, const CTX *ctx,
                  VISIT visit, void *acc) {
  for (int link_at = head; link_at >= 0;
       link_at = filter->links[link_at].next) {
    visit(filter, filter->links[link_at].rule, ctx, acc);
  }
}

void ctui_wm_filter_page_keys(const char *host, size_t head_len,
                              const char *site,
                              void (*fn)(void *ctx, uint64_t key), void *ctx) {
  const char *found = strchr(site, '.');
  size_t len = found ? strlen(found) : 0;

  for (size_t i = 0; i < head_len; i++) {
    if (i && host[i - 1] != '.') {
      continue;
    }

    const char *h = host + i;
    size_t size = head_len - i;

    fn(ctx, ctui_wm_filter_hash(h, size));
    if (len && size > len && !strncmp(h + size - len, found, len)) {
      char end[260];
      size_t entity_len = size - len;

      if (entity_len + 2 <= sizeof end) {
        memcpy(end, h, entity_len);
        memcpy(end + entity_len, ".*", 2);
        fn(ctx, ctui_wm_filter_hash(end, entity_len + 2));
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
  PAGES *pages = ctx;
  chain(pages->f, ctui_wm_filter_get(pages->m, key), pages->c, pages->v,
        pages->acc);
}

/* table `table_at`'s rules that may hold for `ctx`, each visited (some more
 * than once) */
static void scan(const CTUI_WM_FILTER *filter, int table_at, const CTX *ctx,
                 VISIT visit, void *acc) {
  const FILTER_INDEX *x = &filter->index[table_at];
  if (!x->n) {
    return;
  }

  /* the host from each label on, to its end -- or to a separator in
   * it, as a rule's ^ / : would match there (a real host has none) */
  for (size_t i = 0; x->hosts.n && i < ctx->hn; i++) {
    for (size_t j = i + 1; (i == 0 || ctx->host[i - 1] == '.') && j <= ctx->hn;
         j++) {
      if (j == ctx->hn || sep(ctx->host[j])) {
        chain(filter,
              ctui_wm_filter_get(&x->hosts,
                                 ctui_wm_filter_hash(ctx->host + i, j - i)),
              ctx, visit, acc);
      }
    }
  }

  const char *url = ctx->lower;
  for (size_t i = 0; x->tokens.n && url[i] && i < TOKENS_MAX;) {
    if (!token_char(url[i])) {
      i++;
      continue;
    }

    size_t token_from = i;
    while (url[i] && token_char(url[i])) {
      i++;
    }

    chain(filter,
          ctui_wm_filter_get(&x->tokens, ctui_wm_filter_hash(url + token_from,
                                                             i - token_from)),
          ctx, visit, acc);
  }

  /* the page's host and those above it, each as an entity too (its
   * public suffix as .*) */
  if (x->pages.n) {
    PAGES pages_ctx = {filter, &x->pages, ctx, visit, acc};
    ctui_wm_filter_page_keys(ctx->phost, ctx->phn, ctx->psite, page_key,
                             &pages_ctx);
  }

  chain(filter, x->any, ctx, visit, acc);
}

/* `ctx` made for url, page, type (lower: url's lower-case copy) */
static void context(CTX *ctx, const char *url, const char *lower,
                    const char *page, int type) {
  memset(ctx, 0, sizeof *ctx);
  ctx->url = url;
  ctx->lower = lower;
  ctx->type = type;
  ctx->hn = host_of(lower, &ctx->host);
  ctx->phn = lower_host(page, ctx->phost, sizeof ctx->phost);
  int has_page_site = ctx->phn && ctui_wm_cookies_url_site(
                                      page, ctx->psite, sizeof ctx->psite) == 0;
  int has_site =
      ctui_wm_cookies_url_site(url, ctx->site, sizeof ctx->site) == 0;

  if (!has_page_site) {
    ctx->psite[0] = '\0';
  }

  if (!has_site) {
    ctx->site[0] = '\0';
  }

  ctx->third = has_page_site && (!has_site || strcmp(ctx->psite, ctx->site));
  ctx->sthird = ctx->phn && (ctx->phn != ctx->hn ||
                             strncmp(ctx->phost, ctx->host, ctx->hn));
}

/* url (`len` bytes) in lower case: stack's when it fits, else malloc'd
 * (NULL without memory) */
static char *lowered(const char *url, size_t len, char *stack, size_t cap) {
  char *lower = len < cap ? stack : malloc(len + 1);
  if (lower) {
    for (size_t i = 0; i <= len; i++) {
      lower[i] = (char)tolower((unsigned char)url[i]);
    }
  }

  return lower;
}

static int named(const CTUI_WM_FILTER *filter, int hit, char *why, size_t cap) {
  if (hit != INT_MAX && why && cap) {
    snprintf(why, cap, "%s (%s)", filter->rules[hit].text,
             filter->sources[filter->rules[hit].source]);
  }

  return hit != INT_MAX;
}

int ctui_wm_filter_trusted(const CTUI_WM_FILTER *filter, const char *page) {
  if (!filter || !filter->ndoc || !page || !*page) {
    return 0;
  }

  size_t len = strlen(page);
  char stack[2048];
  char *lower = lowered(page, len, stack, sizeof stack);

  if (!lower) {
    return 0;
  }

  CTX ctx;
  context(&ctx, page, lower, page, CTUI_WM_FILTER_DOCUMENT);

  BEST best = {INT_MAX, INT_MAX};
  scan(filter, FILTER_ALLOW, &ctx, earliest, &best);

  if (lower != stack) {
    free(lower);
  }

  return best.best != INT_MAX || best.imp != INT_MAX;
}

int ctui_wm_filter_match(const CTUI_WM_FILTER *filter, const char *url,
                         const char *page, int type, char *why, size_t cap) {
  if (!filter || !filter->n || !url || ctui_wm_filter_trusted(filter, page)) {
    return 0;
  }

  size_t len = strlen(url);
  char stack[2048];
  char *lower = lowered(url, len, stack, sizeof stack);

  if (!lower) {
    return 0;
  }

  CTX ctx;
  context(&ctx, url, lower, page, type);

  BEST best = {INT_MAX, INT_MAX};
  scan(filter, FILTER_BLOCK, &ctx, earliest, &best);
  int hit = best.imp != INT_MAX ? best.imp : best.best;

  if (hit != INT_MAX && best.imp == INT_MAX) {
    BEST allowed = {INT_MAX, INT_MAX};
    scan(filter, FILTER_ALLOW, &ctx, earliest, &allowed);

    if (allowed.best != INT_MAX || allowed.imp != INT_MAX) {
      hit = INT_MAX;
    }
  }

  if (lower != stack) {
    free(lower);
  }

  return named(filter, hit, why, cap);
}

int ctui_wm_filter_match_all(const CTUI_WM_FILTER *filter, const char *url,
                             const char *page, int type, char *why,
                             size_t cap) {
  if (!filter || !filter->n || !url || ctui_wm_filter_trusted(filter, page)) {
    return 0;
  }

  size_t len = strlen(url);
  char stack[2048];
  char *lower = lowered(url, len, stack, sizeof stack);

  if (!lower) {
    return 0;
  }

  CTX ctx;
  context(&ctx, url, lower, page, type);
  ctx.all = 1;
  int best = INT_MAX;
  int imp = INT_MAX;
  int allowed = 0;

  for (int i = 0; i < filter->n; i++) {
    const FILTER_RULE *rule = &filter->rules[i];
    if ((rule->table == FILTER_BLOCK || rule->table == FILTER_ALLOW) &&
        applies(rule, &ctx)) {
      if (rule->table == FILTER_ALLOW) {
        allowed = 1;
      }

      else if (rule->important) {
        imp = imp < i ? imp : i;
      }

      else {
        best = best < i ? best : i;
      }
    }
  }

  if (lower != stack) {
    free(lower);
  }

  int hit = imp != INT_MAX ? imp : allowed ? INT_MAX : best;
  return named(filter, hit, why, cap);
}

/* the $generichide / $elemhide switches that hold on a page */
static void switches(const CTUI_WM_FILTER *filter, int j, const CTX *ctx,
                     void *acc) {
  const FILTER_RULE *rule = &filter->rules[j];
  if (applies(rule, ctx)) {
    *(int *)acc |= rule->hide;
  }
}

int ctui_wm_filter_hide_bits(const CTUI_WM_FILTER *filter, const char *page) {
  if (!filter || !page || !filter->index[FILTER_HIDE].n) {
    return 0;
  }

  size_t len = strlen(page);
  char stack[2048];
  char *lower = lowered(page, len, stack, sizeof stack);

  if (!lower) {
    return 0;
  }

  CTX ctx;
  context(&ctx, page, lower, page, CTUI_WM_FILTER_OTHER);

  int bits = 0;
  scan(filter, FILTER_HIDE, &ctx, switches, &bits);

  if (lower != stack) {
    free(lower);
  }

  return bits;
}

/* --- $removeparam, $redirect --- */

/* param ("name=value", `len` bytes) removed by `rule` */
static int removes(const FILTER_RULE *rule, const char *param, size_t len) {
  const char *arg = FILTER_ARG(rule);
  if (!arg || !*arg) {
    return 1;
  }

  if (FILTER_ARGRE(rule)) {
    char one[2048];
    if (len >= sizeof one) {
      return 0;
    }

    memcpy(one, param, len);
    one[len] = '\0';
    return regexec(FILTER_ARGRE(rule), one, 0, NULL, 0) == 0;
  }

  size_t text_len = strlen(arg);
  const char *equals = memchr(param, '=', len);
  size_t name = equals ? (size_t)(equals - param) : len;

  return name == text_len && !strncmp(param, arg, text_len);
}

/* what the chain at head says of param: *gone (a rule removes it), *kept
 * (an exception for it holds) */
static void param_chain(const CTUI_WM_FILTER *filter, int head, const CTX *ctx,
                        const char *param, size_t len, int *gone, int *kept) {
  for (int link_at = head; link_at >= 0;
       link_at = filter->links[link_at].next) {
    const FILTER_RULE *filter_rule =
        &filter->rules[filter->links[link_at].rule];
    int *to = filter_rule->exception ? kept : gone;

    if (!*to && removes(filter_rule, param, len) && applies(filter_rule, ctx)) {
      *to = 1;
    }
  }
}

int ctui_wm_filter_clean(const CTUI_WM_FILTER *filter, const char *url,
                         const char *page, int type, char *out, size_t cap,
                         char *said, size_t saidcap) {
  if (said && saidcap) {
    said[0] = '\0';
  }

  const char *found = url ? strchr(url, '?') : NULL;
  if (!filter || !found || !filter->nrp ||
      ctui_wm_filter_trusted(filter, page ? page : url)) {
    return 0;
  }

  size_t len = strlen(url);
  char stack[2048];
  char *lower = lowered(url, len, stack, sizeof stack);
  char *to = malloc(cap);
  size_t off = (size_t)(found - url);

  if (!lower || !to || off + 1 >= cap) {
    if (lower != stack) {
      free(lower);
    }

    free(to);
    return 0;
  }

  CTX ctx;
  context(&ctx, url, lower, page, type);

  /* the query taken apart, what no rule removes put back (into a copy:
   * out stays as it was when nothing goes) */
  size_t frag = strcspn(found, "#");
  memcpy(to, url, off);
  int removed = 0;
  int first = 1;
  int fits = 1;

  for (size_t i = 1; i < frag && fits;) {
    size_t end = i;
    while (end < frag && found[end] != '&') {
      end++;
    }

    const char *equals = memchr(found + i, '=', end - i);
    size_t name = (size_t)((equals ? equals : found + end) - (found + i));
    int gone = 0;
    int kept = 0;

    if (end > i) {
      param_chain(filter,
                  ctui_wm_filter_get(&filter->rp_names,
                                     ctui_wm_filter_hash(found + i, name)),
                  &ctx, found + i, end - i, &gone, &kept);
      param_chain(filter, filter->rp_other, &ctx, found + i, end - i, &gone,
                  &kept);
    }

    if (gone && !kept) {
      if (said && removed < 8) {
        size_t text_len = strlen(said);
        snprintf(said + text_len, saidcap - text_len, "%s%.*s",
                 removed ? ", " : "", (int)name, found + i);
      }

      removed++;
    }

    else if (end > i) {
      fits = off + (end - i) + 2 < cap;
      if (fits) {
        to[off++] = first ? '?' : '&';
        memcpy(to + off, found + i, end - i);
        off += end - i;
        first = 0;
      }
    }

    i = end + 1;
  }

  size_t fn = strlen(found + frag);
  if (removed && fits && off + fn + 1 <= cap) {
    memcpy(to + off, found + frag, fn + 1);
    memcpy(out, to, off + fn + 1);
  }

  else {
    removed = 0;
  }

  if (lower != stack) {
    free(lower);
  }

  free(to);
  return removed;
}

const char *ctui_wm_filter_redirect(const CTUI_WM_FILTER *filter,
                                    const char *url, const char *page, int type,
                                    char *why, size_t cap) {
  if (!filter || !filter->n || !url || ctui_wm_filter_trusted(filter, page)) {
    return NULL;
  }

  size_t len = strlen(url);
  char stack[2048];
  char *lower = lowered(url, len, stack, sizeof stack);

  if (!lower) {
    return NULL;
  }

  CTX ctx;
  context(&ctx, url, lower, page, type);

  BEST best = {INT_MAX, INT_MAX};
  scan(filter, FILTER_BLOCK, &ctx, earliest, &best);
  int hit = best.imp != INT_MAX ? best.imp : best.best;

  if (hit != INT_MAX && best.imp == INT_MAX) {
    BEST allowed = {INT_MAX, INT_MAX};
    scan(filter, FILTER_ALLOW, &ctx, earliest, &allowed);
    hit = allowed.best != INT_MAX || allowed.imp != INT_MAX ? INT_MAX : hit;
  }

  int by = hit;
  if (hit != INT_MAX && !FILTER_ARG(&filter->rules[hit])) {
    /* blocked: a $redirect-rule= that holds says what instead */
    BEST best_redirect = {INT_MAX, INT_MAX};
    scan(filter, FILTER_REDIRECT, &ctx, earliest, &best_redirect);
    by = best_redirect.imp != INT_MAX ? best_redirect.imp : best_redirect.best;
  }

  if (lower != stack) {
    free(lower);
  }

  if (hit == INT_MAX || by == INT_MAX) {
    return NULL;
  }

  named(filter, by, why, cap);
  return FILTER_ARG(&filter->rules[by]);
}
