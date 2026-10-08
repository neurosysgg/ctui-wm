/* Filter lists (filter.h): element hiding -- uBlock Origin's ##
 * (cosmetic) rules read and, for a page, made a sheet: its site's own,
 * the generic ones whose leading .class / #id the page has (uBlock
 * Origin's way: thousands of them, a few on any page) and those with
 * none, less the exceptions (#@#) and what $generichide / $specifichide
 * / $elemhide turn off. */
#define _POSIX_C_SOURCE 200809L

#include "web/filter_internal.h"

#include "web/cookies.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* uBlock Origin's own pseudo-classes and actions: not CSS, left out */
static const char *const PROCEDURAL[] = {
    ":has-text(",     ":-abp-",        ":upward(",       ":xpath(",
    ":remove(",       ":style(",       ":matches-css",   ":min-text-length(",
    ":watch-attr(",   ":others(",      ":matches-path(", ":matches-attr(",
    ":matches-prop(", ":remove-attr(", ":remove-class(", ":matches-media(",
    ":contains(",     ":if(",          ":if-not(",       ":nth-ancestor(",
    ":spath("};

/* a selector that's CSS this can put in a rule of its own: nothing that
 * would end the rule or open another, none of uBlock Origin's own */
static int css_selector(const char *s, size_t n) {
  if (!n || *s == '+' || *s == '^') {
    return 0; /* ##+js(...) scriptlets, ##^ HTML filtering */
  }
  /* balanced: an open quote or bracket would swallow the rules after
   * it in the sheet */
  char quote = 0;
  int round = 0, square = 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x20 || c == 0x7f || strchr("{};", c) ||
        (c == '/' && i + 1 < n && s[i + 1] == '*')) {
      return 0;
    }
    if (c == '\\') {
      if (++i >= n || (unsigned char)s[i] < 0x20) {
        return 0;
      }
    } else if (quote) {
      quote = c == (unsigned char)quote ? 0 : quote;
    } else if (c == '"' || c == '\'') {
      quote = (char)c;
    } else {
      round += (c == '(') - (c == ')');
      square += (c == '[') - (c == ']');
      if (round < 0 || square < 0) {
        return 0;
      }
    }
  }
  if (quote || round || square) {
    return 0;
  }
  for (size_t k = 0; k < sizeof PROCEDURAL / sizeof *PROCEDURAL; k++) {
    size_t pn = strlen(PROCEDURAL[k]);
    for (size_t i = 0; i + pn <= n; i++) {
      if (!strncmp(s + i, PROCEDURAL[k], pn)) {
        return 0;
      }
    }
  }
  return 1;
}

/* the generic selector's leading .class / #id -- one any element it hides
 * has, the selector holding no top-level comma -- its length (0 none) */
static size_t leading(const char *s, size_t n) {
  if (n < 2 || (s[0] != '.' && s[0] != '#')) {
    return 0;
  }
  size_t i = 1;
  while (i < n &&
         (isalnum((unsigned char)s[i]) || s[i] == '-' || s[i] == '_')) {
    i++;
  }
  if (i == 1 || (i < n && !strchr(" >+~:[.#", s[i]))) {
    return 0;
  }
  int depth = 0;
  for (size_t k = i; k < n; k++) {
    depth += s[k] == '(' || s[k] == '[';
    depth -= s[k] == ')' || s[k] == ']';
    if (s[k] == ',' && depth == 0) {
      return 0;
    }
  }
  return i;
}

/* a,~b,c.* (n bytes) kept as names (filter_internal.h's lists), *any_in:
 * one isn't excluded. NULL: a regex's, an empty one, no memory */
static char *domains(CTUI_WM_FILTER *f, const char *v, size_t n, int *any_in) {
  char buf[8192];
  size_t o = 0;
  *any_in = 0;
  for (size_t i = 0; i < n;) {
    size_t k = i;
    while (k < n && v[k] != ',') {
      k++;
    }
    size_t a = i, b = k;
    while (a < b && v[a] == ' ') {
      a++;
    }
    while (b > a && v[b - 1] == ' ') {
      b--;
    }
    if (a == b || v[a] == '/' || o + (b - a) + 2 >= sizeof buf) {
      return NULL;
    }
    *any_in |= v[a] != '~';
    for (size_t j = a; j < b; j++) {
      buf[o++] = (char)tolower((unsigned char)v[j]);
    }
    buf[o++] = '\0';
    i = k + 1;
  }
  buf[o] = '\0';
  return o ? ctui_wm_filter_keep(f, buf, o) : NULL;
}

/* rule i first in the chain at *head: 0, or -1 */
static int link(FILTER_HIDES *h, int *head, int i) {
  if (!head) {
    return -1;
  }
  if (h->nlinks == h->caplinks) {
    int cap = h->caplinks ? h->caplinks * 2 : 256;
    FILTER_LINK *x = realloc(h->links, sizeof *x * (size_t)cap);
    if (!x) {
      return -1;
    }
    h->links = x;
    h->caplinks = cap;
  }
  h->links[h->nlinks] = (FILTER_LINK){i, *head};
  *head = h->nlinks++;
  return 0;
}

int ctui_wm_filter_hide_add(CTUI_WM_FILTER *f, const char *s, size_t n) {
  /* the marker: ## or #@#; the rest of the # kinds (#?#, #$#, #%#, their
   * @ ones) left out */
  size_t m = 0;
  while (m < n && s[m] != '#') {
    m++;
  }
  int exception = 0;
  size_t sel;
  if (m + 1 < n && s[m + 1] == '#') {
    sel = m + 2;
  } else if (m + 2 < n && s[m + 1] == '@' && s[m + 2] == '#') {
    exception = 1;
    sel = m + 3;
  } else {
    return 1;
  }
  const char *x = s + sel;
  size_t xn = n - sel;
  while (xn && *x == ' ') {
    x++;
    xn--;
  }
  if (!css_selector(x, xn)) {
    return 1;
  }
  FILTER_HIDES *h = &f->hides;
  FILTER_HIDE_RULE r = {.exception = (unsigned)exception};
  int any_in = 0;
  if (m && !(r.domains = domains(f, s, m, &any_in))) {
    return 1;
  }
  if (!(r.sel = ctui_wm_filter_keep(f, x, xn))) {
    return -1;
  }
  if (h->n == h->cap) {
    int cap = h->cap ? h->cap * 2 : 256;
    FILTER_HIDE_RULE *g = realloc(h->rules, sizeof *g * (size_t)cap);
    if (!g) {
      return -1;
    }
    h->rules = g;
    h->cap = cap;
  }
  int i = h->n;
  h->rules[h->n++] = r;
  int rc = 0;
  if (any_in) {
    /* a site's own (exceptions too): by each site it names */
    for (const char *d = r.domains; !rc && *d; d += strlen(d) + 1) {
      if (*d != '~') {
        rc = link(
            h,
            ctui_wm_filter_slot(&h->sites, ctui_wm_filter_hash(d, strlen(d))),
            i);
      }
    }
  } else if (exception) {
    rc =
        link(h, ctui_wm_filter_slot(&h->except, ctui_wm_filter_hash(x, xn)), i);
  } else {
    size_t k = leading(x, xn);
    rc = link(h,
              k ? ctui_wm_filter_slot(&h->keys, ctui_wm_filter_hash(x, k))
                : &h->any,
              i);
  }
  return rc;
}

void ctui_wm_filter_hide_free(CTUI_WM_FILTER *f) {
  FILTER_HIDES *h = &f->hides;
  free(h->rules);
  free(h->links);
  free(h->sites.keys);
  free(h->sites.heads);
  free(h->keys.keys);
  free(h->keys.heads);
  free(h->except.keys);
  free(h->except.heads);
}

/* --- a page's sheet --- */

/* a set of selector hashes (open addressing, 0 empty) */
typedef struct {
  uint64_t *k;
  size_t cap, n;
} SET;

/* key put in s: 1 new, 0 there already (or no memory) */
static int set_add(SET *s, uint64_t key) {
  if ((s->n + 1) * 2 > s->cap) {
    size_t cap = s->cap ? s->cap * 2 : 64;
    uint64_t *k = calloc(cap, sizeof *k);
    if (!k) {
      return 0;
    }
    for (size_t i = 0; i < s->cap; i++) {
      if (s->k[i]) {
        size_t j = s->k[i] & (cap - 1);
        while (k[j]) {
          j = (j + 1) & (cap - 1);
        }
        k[j] = s->k[i];
      }
    }
    free(s->k);
    s->k = k;
    s->cap = cap;
  }
  size_t j = key & (s->cap - 1);
  while (s->k[j]) {
    if (s->k[j] == key) {
      return 0;
    }
    j = (j + 1) & (s->cap - 1);
  }
  s->k[j] = key;
  s->n++;
  return 1;
}

static int set_has(const SET *s, uint64_t key) {
  if (!s->cap) {
    return 0;
  }
  for (size_t j = key & (s->cap - 1); s->k[j]; j = (j + 1) & (s->cap - 1)) {
    if (s->k[j] == key) {
      return 1;
    }
  }
  return 0;
}

typedef struct {
  const CTUI_WM_FILTER *f;
  const char *host, *site;
  size_t hn;
  int specific; /* the site's own hidings wanted */
  int pass;     /* 0 the exceptions gathered, 1 the hidings */
  SET except, done;
  CTUI_BUF *css;
  int count;
} PAGE;

static uint64_t sel_hash(const char *sel) {
  return ctui_wm_filter_hash(sel, strlen(sel));
}

/* rule i put in the sheet when it holds on the page and nothing excepts
 * it */
static void hide(PAGE *p, int i) {
  const FILTER_HIDE_RULE *r = &p->f->hides.rules[i];
  if (r->exception ||
      !ctui_wm_filter_listed(r->domains, p->host, p->hn, p->site)) {
    return;
  }
  uint64_t h = sel_hash(r->sel);
  if (set_has(&p->except, h)) {
    return;
  }
  /* a generic exception for the selector, where it holds */
  const FILTER_HIDES *hs = &p->f->hides;
  for (int l = ctui_wm_filter_get(&hs->except, h); l >= 0;
       l = hs->links[l].next) {
    const FILTER_HIDE_RULE *e = &hs->rules[hs->links[l].rule];
    if (!strcmp(e->sel, r->sel) &&
        ctui_wm_filter_listed(e->domains, p->host, p->hn, p->site)) {
      return;
    }
  }
  if (set_add(&p->done, h)) {
    ctui_buf_printf(p->css, "%s{display:none!important}\n", r->sel);
    p->count++;
  }
}

static void site_key(void *ctx, uint64_t key) {
  PAGE *p = ctx;
  const FILTER_HIDES *hs = &p->f->hides;
  for (int l = ctui_wm_filter_get(&hs->sites, key); l >= 0;
       l = hs->links[l].next) {
    int i = hs->links[l].rule;
    const FILTER_HIDE_RULE *r = &hs->rules[i];
    if (p->pass == 0) {
      if (r->exception &&
          ctui_wm_filter_listed(r->domains, p->host, p->hn, p->site)) {
        set_add(&p->except, sel_hash(r->sel));
      }
    } else if (p->specific) {
      hide(p, i);
    }
  }
}

int ctui_wm_filter_hide(const CTUI_WM_FILTER *f, const char *page,
                        const char *const *names, int n, CTUI_BUF *css) {
  if (!f || !page || !f->hides.n || ctui_wm_filter_trusted(f, page)) {
    return 0;
  }
  char host[256], site[128] = "";
  const char *h = strstr(page, "://");
  size_t hn = h ? strcspn(h + 3, "/?#:") : 0;
  if (!hn || hn >= sizeof host) {
    return 0;
  }
  for (size_t i = 0; i < hn; i++) {
    host[i] = (char)tolower((unsigned char)h[3 + i]);
  }
  host[hn] = '\0';
  ctui_wm_cookies_url_site(page, site, sizeof site);
  int off = ctui_wm_filter_hide_bits(f, page);
  PAGE p = {.f = f,
            .host = host,
            .site = site,
            .hn = hn,
            .specific = !(off & FILTER_HIDE_SPECIFIC),
            .css = css};
  ctui_wm_filter_page_keys(host, hn, site, site_key, &p);
  p.pass = 1;
  ctui_wm_filter_page_keys(host, hn, site, site_key, &p);
  if (!(off & FILTER_HIDE_GENERIC)) {
    const FILTER_HIDES *hs = &f->hides;
    for (int k = 0; k < n; k++) {
      for (int l = ctui_wm_filter_get(
               &hs->keys, ctui_wm_filter_hash(names[k], strlen(names[k])));
           l >= 0; l = hs->links[l].next) {
        hide(&p, hs->links[l].rule);
      }
    }
    for (int l = hs->any; l >= 0; l = hs->links[l].next) {
      hide(&p, hs->links[l].rule);
    }
  }
  free(p.except.k);
  free(p.done.k);
  return p.count;
}
