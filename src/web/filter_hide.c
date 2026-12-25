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
static int css_selector(const char *text, size_t len) {
  if (!len || *text == '+' || *text == '^') {
    return 0; /* ##+js(...) scriptlets, ##^ HTML filtering */
  }

  /* balanced: an open quote or bracket would swallow the rules after
   * it in the sheet */
  char quote = 0;
  int round = 0;
  int square = 0;

  for (size_t i = 0; i < len; i++) {
    unsigned char ch = (unsigned char)text[i];
    if (ch < 0x20 || ch == 0x7f || strchr("{};", ch) ||
        (ch == '/' && i + 1 < len && text[i + 1] == '*')) {
      return 0;
    }

    if (ch == '\\') {
      if (++i >= len || (unsigned char)text[i] < 0x20) {
        return 0;
      }
    }

    else if (quote) {
      quote = ch == (unsigned char)quote ? 0 : quote;
    }

    else if (ch == '"' || ch == '\'') {
      quote = (char)ch;
    }

    else {
      round += (ch == '(') - (ch == ')');
      square += (ch == '[') - (ch == ']');

      if (round < 0 || square < 0) {
        return 0;
      }
    }
  }

  if (quote || round || square) {
    return 0;
  }

  for (size_t k = 0; k < sizeof PROCEDURAL / sizeof *PROCEDURAL; k++) {
    size_t text_len = strlen(PROCEDURAL[k]);
    for (size_t i = 0; i + text_len <= len; i++) {
      if (!strncmp(text + i, PROCEDURAL[k], text_len)) {
        return 0;
      }
    }
  }

  return 1;
}

/* the generic selector's leading .class / #id -- one any element it hides
 * has, the selector holding no top-level comma -- its length (0 none) */
static size_t leading(const char *text, size_t len) {
  if (len < 2 || (text[0] != '.' && text[0] != '#')) {
    return 0;
  }

  size_t i = 1;
  while (i < len && (isalnum((unsigned char)text[i]) || text[i] == '-' ||
                     text[i] == '_')) {
    i++;
  }

  if (i == 1 || (i < len && !strchr(" >+~:[.#", text[i]))) {
    return 0;
  }

  int depth = 0;
  for (size_t k = i; k < len; k++) {
    depth += text[k] == '(' || text[k] == '[';
    depth -= text[k] == ')' || text[k] == ']';

    if (text[k] == ',' && depth == 0) {
      return 0;
    }
  }

  return i;
}

/* a,~b,c.* (`len` bytes) kept as names (filter_internal.h's lists), *any_in:
 * one isn't excluded. NULL: a regex's, an empty one, no memory */
static char *domains(CTUI_WM_FILTER *filter, const char *value, size_t len,
                     int *any_in) {
  char buf[8192];
  size_t off = 0;

  *any_in = 0;
  for (size_t i = 0; i < len;) {
    size_t slot = i;
    while (slot < len && value[slot] != ',') {
      slot++;
    }

    size_t name_from = i;
    size_t name_to = slot;

    while (name_from < name_to && value[name_from] == ' ') {
      name_from++;
    }

    while (name_to > name_from && value[name_to - 1] == ' ') {
      name_to--;
    }

    if (name_from == name_to || value[name_from] == '/' ||
        off + (name_to - name_from) + 2 >= sizeof buf) {
      return NULL;
    }

    *any_in |= value[name_from] != '~';
    for (size_t j = name_from; j < name_to; j++) {
      buf[off++] = (char)tolower((unsigned char)value[j]);
    }

    buf[off++] = '\0';
    i = slot + 1;
  }

  buf[off] = '\0';
  return off ? ctui_wm_filter_keep(filter, buf, off) : NULL;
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

int ctui_wm_filter_hide_add(CTUI_WM_FILTER *filter, const char *text,
                            size_t len) {
  /* the marker: ## or #@#; the rest of the # kinds (#?#, #$#, #%#, their
   * @ ones) left out */
  size_t mark_len = 0;
  while (mark_len < len && text[mark_len] != '#') {
    mark_len++;
  }

  int exception = 0;
  size_t sel;

  if (mark_len + 1 < len && text[mark_len + 1] == '#') {
    sel = mark_len + 2;
  }

  else if (mark_len + 2 < len && text[mark_len + 1] == '@' &&
           text[mark_len + 2] == '#') {
    exception = 1;
    sel = mark_len + 3;
  }

  else {
    return 1;
  }

  const char *x = text + sel;
  size_t sel_len = len - sel;

  while (sel_len && *x == ' ') {
    x++;
    sel_len--;
  }

  if (!css_selector(x, sel_len)) {
    return 1;
  }

  FILTER_HIDES *h = &filter->hides;
  FILTER_HIDE_RULE rule = {.exception = (unsigned)exception};
  int any_in = 0;

  if (mark_len && !(rule.domains = domains(filter, text, mark_len, &any_in))) {
    return 1;
  }

  if (!(rule.sel = ctui_wm_filter_keep(filter, x, sel_len))) {
    return -1;
  }

  if (h->n == h->cap) {
    int cap = h->cap ? h->cap * 2 : 256;
    FILTER_HIDE_RULE *hide_rule =
        realloc(h->rules, sizeof *hide_rule * (size_t)cap);

    if (!hide_rule) {
      return -1;
    }

    h->rules = hide_rule;
    h->cap = cap;
  }

  int i = h->n;
  h->rules[h->n++] = rule;
  int rc = 0;

  if (any_in) {
    /* a site's own (exceptions too): by each site it names */
    for (const char *domain_at = rule.domains; !rc && *domain_at;
         domain_at += strlen(domain_at) + 1) {
      if (*domain_at != '~') {
        rc = link(
            h,
            ctui_wm_filter_slot(
                &h->sites, ctui_wm_filter_hash(domain_at, strlen(domain_at))),
            i);
      }
    }
  }

  else if (exception) {
    rc = link(
        h, ctui_wm_filter_slot(&h->except, ctui_wm_filter_hash(x, sel_len)), i);
  }

  else {
    size_t key_len = leading(x, sel_len);
    rc = link(
        h,
        key_len ? ctui_wm_filter_slot(&h->keys, ctui_wm_filter_hash(x, key_len))
                : &h->any,
        i);
  }

  return rc;
}

void ctui_wm_filter_hide_free(CTUI_WM_FILTER *filter) {
  FILTER_HIDES *h = &filter->hides;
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

/* key put in `set`: 1 new, 0 there already (or no memory) */
static int set_add(SET *set, uint64_t key) {
  if ((set->n + 1) * 2 > set->cap) {
    size_t cap = set->cap ? set->cap * 2 : 64;
    uint64_t *new_keys = calloc(cap, sizeof *new_keys);

    if (!new_keys) {
      return 0;
    }

    for (size_t i = 0; i < set->cap; i++) {
      if (set->k[i]) {
        size_t j = set->k[i] & (cap - 1);
        while (new_keys[j]) {
          j = (j + 1) & (cap - 1);
        }

        new_keys[j] = set->k[i];
      }
    }

    free(set->k);
    set->k = new_keys;
    set->cap = cap;
  }

  size_t j = key & (set->cap - 1);
  while (set->k[j]) {
    if (set->k[j] == key) {
      return 0;
    }

    j = (j + 1) & (set->cap - 1);
  }

  set->k[j] = key;
  set->n++;
  return 1;
}

static int set_has(const SET *set, uint64_t key) {
  if (!set->cap) {
    return 0;
  }

  for (size_t j = key & (set->cap - 1); set->k[j];
       j = (j + 1) & (set->cap - 1)) {
    if (set->k[j] == key) {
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
static void hide(PAGE *page, int i) {
  const FILTER_HIDE_RULE *hide_rule = &page->f->hides.rules[i];
  if (hide_rule->exception ||
      !ctui_wm_filter_listed(hide_rule->domains, page->host, page->hn,
                             page->site)) {
    return;
  }

  uint64_t h = sel_hash(hide_rule->sel);
  if (set_has(&page->except, h)) {
    return;
  }

  /* a generic exception for the selector, where it holds */
  const FILTER_HIDES *filter_hides = &page->f->hides;
  for (int link_at = ctui_wm_filter_get(&filter_hides->except, h); link_at >= 0;
       link_at = filter_hides->links[link_at].next) {
    const FILTER_HIDE_RULE *except_rule =
        &filter_hides->rules[filter_hides->links[link_at].rule];
    if (!strcmp(except_rule->sel, hide_rule->sel) &&
        ctui_wm_filter_listed(except_rule->domains, page->host, page->hn,
                              page->site)) {
      return;
    }
  }

  if (set_add(&page->done, h)) {
    ctui_buf_printf(page->css, "%s{display:none!important}\n", hide_rule->sel);
    page->count++;
  }
}

static void site_key(void *ctx, uint64_t key) {
  PAGE *page = ctx;
  const FILTER_HIDES *filter_hides = &page->f->hides;

  for (int link_at = ctui_wm_filter_get(&filter_hides->sites, key);
       link_at >= 0; link_at = filter_hides->links[link_at].next) {
    int i = filter_hides->links[link_at].rule;
    const FILTER_HIDE_RULE *hide_rule = &filter_hides->rules[i];

    if (page->pass == 0) {
      if (hide_rule->exception &&
          ctui_wm_filter_listed(hide_rule->domains, page->host, page->hn,
                                page->site)) {
        set_add(&page->except, sel_hash(hide_rule->sel));
      }
    }

    else if (page->specific) {
      hide(page, i);
    }
  }
}

int ctui_wm_filter_hide(const CTUI_WM_FILTER *filter, const char *page,
                        const char *const *names, int total, CTUI_BUF *css) {
  if (!filter || !page || !filter->hides.n ||
      ctui_wm_filter_trusted(filter, page)) {
    return 0;
  }

  char host[256];
  char site[128] = "";
  const char *h = strstr(page, "://");
  size_t len = h ? strcspn(h + 3, "/?#:") : 0;

  if (!len || len >= sizeof host) {
    return 0;
  }

  for (size_t i = 0; i < len; i++) {
    host[i] = (char)tolower((unsigned char)h[3 + i]);
  }

  host[len] = '\0';
  ctui_wm_cookies_url_site(page, site, sizeof site);
  int off = ctui_wm_filter_hide_bits(filter, page);
  PAGE web_page = {.f = filter,
                   .host = host,
                   .site = site,
                   .hn = len,
                   .specific = !(off & FILTER_HIDE_SPECIFIC),
                   .css = css};

  ctui_wm_filter_page_keys(host, len, site, site_key, &web_page);
  web_page.pass = 1;
  ctui_wm_filter_page_keys(host, len, site, site_key, &web_page);

  if (!(off & FILTER_HIDE_GENERIC)) {
    const FILTER_HIDES *filter_hides = &filter->hides;
    for (int k = 0; k < total; k++) {
      for (int link_at = ctui_wm_filter_get(
               &filter_hides->keys,
               ctui_wm_filter_hash(names[k], strlen(names[k])));
           link_at >= 0; link_at = filter_hides->links[link_at].next) {
        hide(&web_page, filter_hides->links[link_at].rule);
      }
    }

    for (int link_at = filter_hides->any; link_at >= 0;
         link_at = filter_hides->links[link_at].next) {
      hide(&web_page, filter_hides->links[link_at].rule);
    }
  }

  free(web_page.except.k);
  free(web_page.done.k);
  return web_page.count;
}
