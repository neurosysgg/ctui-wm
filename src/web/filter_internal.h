#ifndef CTUI_WM_WEB_FILTER_INTERNAL_H
#define CTUI_WM_WEB_FILTER_INTERNAL_H

/* The filter lists (filter.h), split by concern: filter.c (a list's
 * lines read into rules, the app's lists), filter_match.c (the index and
 * matching). What they share; private to src/web/filter*.c and the
 * tests. */

#include "web/filter.h"

#include <regex.h>
#include <stdatomic.h>
#include <stdint.h>

/* what a rule does: the table it's indexed in */
enum {
  FILTER_BLOCK,       /* blocks (a $redirect= one too: pv5 answers it) */
  FILTER_ALLOW,       /* @@: an exception */
  FILTER_REDIRECT,    /* $redirect-rule=: only where another blocks (pv5) */
  FILTER_REMOVEPARAM, /* $removeparam (pv5) */
  FILTER_HIDE,        /* @@...$generichide / elemhide (pv4) */
  FILTER_TABLES
};

/* a rule's parties (all said must hold) */
enum {
  FILTER_1P = 1,  /* the same site as the page */
  FILTER_3P = 2,  /* another site */
  FILTER_S1P = 4, /* strict1p: the same host */
  FILTER_S3P = 8, /* strict3p: another host */
};

/* $generichide / $elemhide (FILTER_HIDE's) */
enum {
  FILTER_HIDE_GENERIC = 1,  /* generichide, ghide */
  FILTER_HIDE_SPECIFIC = 2, /* specifichide, shide */
  FILTER_HIDE_ALL = 3,      /* elemhide, ehide */
};

/* what few rules have */
typedef struct {
  /* domain= (the page's) and to= / denyallow= (the address's, a
   * denyallow one as ~): names, NUL after each, an empty one at the end;
   * ~ kept before an excluded one; NULL none */
  char *domains, *to;
  char *arg;      /* $redirect='s resource, $removeparam's value (NULL none) */
  regex_t *re;    /* a /regex/ rule's */
  regex_t *argre; /* $removeparam=/regex/'s (on "name=value") */
} FILTER_MORE;

typedef struct {
  char *pat;           /* * and ^ as they are; lower case unless matchcase (a
                          regex's: what an address must hold, "" not known) */
  char *text;          /* the rule as written */
  FILTER_MORE *more;   /* NULL: none of it */
  int source;          /* in f->sources */
  unsigned types : 13, /* CTUI_WM_FILTER_* */
      table : 3,       /* FILTER_* */
      party : 4,       /* FILTER_1P ... (0: any) */
      hide : 2,        /* FILTER_HIDE_* (FILTER_HIDE's) */
      host : 1, start : 1, end : 1, matchcase : 1, important : 1,
      exception : 1, /* @@ (FILTER_ALLOW's, or an exempting one in
                        FILTER_REDIRECT / FILTER_REMOVEPARAM) */
      off : 1;       /* a $badfilter took it out */
} FILTER_RULE;

/* a rule's FILTER_MORE fields (NULL: none) */
#define FILTER_RE(rule) ((rule)->more ? (rule)->more->re : NULL)
#define FILTER_DOMAINS(rule) ((rule)->more ? (rule)->more->domains : NULL)
#define FILTER_TO(rule) ((rule)->more ? (rule)->more->to : NULL)
#define FILTER_ARG(rule) ((rule)->more ? (rule)->more->arg : NULL)
#define FILTER_ARGRE(rule) ((rule)->more ? (rule)->more->argre : NULL)

/* a bucket's chain: a rule and the next link (-1 none) */
typedef struct {
  int rule, next;
} FILTER_LINK;

/* an index bucket's head by a key's hash (open addressing, 0 = empty) */
typedef struct {
  uint64_t *keys;
  int *heads;
  size_t cap, n;
} FILTER_MAP;

/* a table's rules: by the host they name (||host^...), by a token of
 * their pattern, by the pages their domain= names (each), or none
 * (checked for every address) */
typedef struct {
  FILTER_MAP hosts, tokens, pages;
  int any; /* the head of the rules with none */
  int n;
} FILTER_INDEX;

/* the rules' strings, allocated in chunks and freed together */
typedef struct FILTER_CHUNK FILTER_CHUNK;

/* an element hiding rule (##, #@#: filter_hide.c) */
typedef struct {
  char *sel;     /* the CSS selector */
  char *domains; /* as FILTER_MORE's (comma's names), NULL: everywhere */
  unsigned exception : 1;
} FILTER_HIDE_RULE;

/* the element hiding rules: a site's by each domain it names (its
 * exceptions too), the generic ones by their leading .class / #id (keys)
 * or none (any: on every page), the generic exceptions by selector */
typedef struct {
  FILTER_HIDE_RULE *rules;
  int n, cap;
  FILTER_MAP sites, keys, except;
  int any;
  FILTER_LINK *links;
  int nlinks, caplinks;
} FILTER_HIDES;

struct CTUI_WM_FILTER {
  FILTER_RULE *rules;
  int n, cap;
  FILTER_INDEX index[FILTER_TABLES];
  /* FILTER_REMOVEPARAM's rules by the parameter they name (rp_names),
   * those naming none or a regex (rp_other: a chain's head) */
  FILTER_MAP rp_names;
  int rp_other, nrp;
  int ndoc; /* @@...$document exceptions: sites trusted */
  FILTER_LINK *links;
  int nlinks, caplinks;
  FILTER_CHUNK *chunks;
  char **sources;
  int nsources;
  char **bad; /* $badfilter rules' texts without it */
  int nbad;
  FILTER_HIDES hides;
  atomic_int refs; /* the app's and each request judged by it (fetch.h) */
};

/* uBlock Origin's !#if / !#else / !#endif, nested (an expression of
 * names, !, &&, || and parentheses; every name false here) */
typedef struct {
  unsigned char live[16], parent[16];
  int depth;
} FILTER_IFS;
/* line `text` (`len` bytes, trimmed) one of them: 1 (taken into ifs), 0 not */
int ctui_wm_filter_ifs_line(FILTER_IFS *ifs, const char *text, size_t len);
/* the lines here are read (no !#if around them is false) */
int ctui_wm_filter_ifs_on(const FILTER_IFS *ifs);

/* list (domain= / to=; NULL: any) holds host (lower case, `head_len` bytes; its
 * site for entities): one named and none excluded */
int ctui_wm_filter_listed(const char *list, const char *host, size_t head_len,
                          const char *site);
/* the keys a page (host, `head_len` bytes, lower case; its site) is found by
 * in a by-domain map: its host and each above it, each as an entity too
 * (google.*) */
void ctui_wm_filter_page_keys(const char *host, size_t head_len,
                              const char *site,
                              void (*fn)(void *ctx, uint64_t key), void *ctx);
/* the $generichide / $specifichide / $elemhide that hold on page (its
 * address): FILTER_HIDE_* */
int ctui_wm_filter_hide_bits(const CTUI_WM_FILTER *filter, const char *page);

/* `len` bytes of `text` kept with f's rules (NUL-ended; NULL without memory) */
char *ctui_wm_filter_keep(CTUI_WM_FILTER *filter, const char *text, size_t len);
/* key's chain head in `map`, made if it wasn't there (-1 empty): NULL
 * without memory; key's head in `map` (-1 none) */
int *ctui_wm_filter_slot(FILTER_MAP *map, uint64_t key);
int ctui_wm_filter_get(const FILTER_MAP *map, uint64_t key);
/* an element hiding line (`len` bytes, trimmed: DOMAINS##SEL, DOMAINS#@#SEL,
 * the rest of the # kinds) into `filter`: 0 taken, 1 left out (procedural,
 * scriptlets, HTML filtering, a selector that could break out of its
 * rule), -1 without memory */
int ctui_wm_filter_hide_add(CTUI_WM_FILTER *filter, const char *text,
                            size_t len);
void ctui_wm_filter_hide_free(CTUI_WM_FILTER *filter);

/* a string's hash for the index (never 0) */
uint64_t ctui_wm_filter_hash(const char *text, size_t len);
/* rule i (in filter->rules) put in its table's index: 0, or -1 without
 * memory (it stays out) */
int ctui_wm_filter_index(CTUI_WM_FILTER *filter, int i);
void ctui_wm_filter_index_free(CTUI_WM_FILTER *filter);
/* ctui_wm_filter_match by every rule in turn, no index: the tests' and
 * the fuzzer's measure of the index */
int ctui_wm_filter_match_all(const CTUI_WM_FILTER *filter, const char *url,
                             const char *page, int type, char *why, size_t cap);

#endif
