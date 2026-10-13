/* Filter lists (filter.h): uBlock Origin's / Adblock Plus's network
 * rules read from a list's lines; the index and matching are
 * filter_match.c's. */
#define _POSIX_C_SOURCE 200809L

#include "web/filter_internal.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

const char CTUI_WM_FILTER_DEFAULT[] =
    "! ctui-web's built-in filters: analytics and beacons a site runs as\n"
    "! its own (another site's scripts and requests are refused anyway)\n"
    "! hosts named for it, on any site\n"
    "||analytics.$script,xhr,ping,image\n"
    "||plausible.$script,xhr,ping\n"
    "||matomo.$script,xhr,ping,image\n"
    "||piwik.$script,xhr,ping,image\n"
    "||umami.$script,xhr,ping\n"
    "! the services' own hosts (third parties: for privacy-v1's pictures)\n"
    "||plausible.io^\n"
    "||google-analytics.com^\n"
    "||googletagmanager.com^\n"
    "||analytics.google.com^\n"
    "||doubleclick.net^\n"
    "||cloudflareinsights.com^\n"
    "||usefathom.com^\n"
    "||simpleanalyticscdn.com^\n"
    "||gc.zgo.at^\n"
    "||stats.wp.com^\n"
    "||clarity.ms^\n"
    "||hotjar.com^\n"
    "||segment.io^\n"
    "||mixpanel.com^\n"
    "||nr-data.net^\n"
    "! their scripts and endpoints on a site's own paths\n"
    "/js/plausible.$script\n"
    "/api/event^$xhr,ping\n"
    "/matomo.js$script\n"
    "/matomo.php\n"
    "/piwik.js$script\n"
    "/piwik.php\n"
    "/umami.js$script\n"
    "/gtag/js$script\n"
    "/gtm.js$script\n"
    "/analytics.js$script\n"
    "/cdn-cgi/rum$xhr,ping\n"
    "/beacon.min.js$script\n"
    "! tracking parameters taken off the addresses gone to\n"
    "$removeparam=/^utm_[a-z_]+=/\n"
    "$removeparam=fbclid\n"
    "$removeparam=gclid\n"
    "$removeparam=gclsrc\n"
    "$removeparam=dclid\n"
    "$removeparam=gbraid\n"
    "$removeparam=wbraid\n"
    "$removeparam=msclkid\n"
    "$removeparam=yclid\n"
    "$removeparam=twclid\n"
    "$removeparam=ttclid\n"
    "$removeparam=igshid\n"
    "$removeparam=mc_cid\n"
    "$removeparam=mc_eid\n"
    "$removeparam=_hsenc\n"
    "$removeparam=_hsmi\n"
    "$removeparam=mkt_tok\n"
    "$removeparam=oly_anon_id\n"
    "$removeparam=oly_enc_id\n"
    "$removeparam=vero_id\n"
    "$removeparam=wickedid\n";

/* the rules' strings: in chunks of this much (a longer one its own) */
#define CHUNK (64u << 10)

struct FILTER_CHUNK {
  FILTER_CHUNK *next;
  size_t used, cap;
  char data[];
};

/* n bytes held (aligned: a struct's), NULL without memory */
static void *hold(CTUI_WM_FILTER *f, size_t n, size_t align) {
  FILTER_CHUNK *c = f->chunks;
  size_t at = c ? (c->used + align - 1) / align * align : 0;
  if (!c || at > c->cap || c->cap - at < n) {
    size_t cap = n > CHUNK ? n : CHUNK;
    if (!(c = malloc(sizeof *c + cap))) {
      return NULL;
    }
    c->used = 0;
    c->cap = cap;
    c->next = f->chunks;
    f->chunks = c;
    at = 0;
  }
  c->used = at + n;
  return c->data + at;
}

char *ctui_wm_filter_keep(CTUI_WM_FILTER *f, const char *s, size_t n) {
  char *d = hold(f, n + 1, 1);
  if (d) {
    memcpy(d, s, n);
    d[n] = '\0';
  }
  return d;
}

CTUI_WM_FILTER *ctui_wm_filter_new(void) {
  CTUI_WM_FILTER *f = calloc(1, sizeof(CTUI_WM_FILTER));
  for (int t = 0; f && t < FILTER_TABLES; t++) {
    f->index[t].any = -1;
  }
  if (f) {
    f->hides.any = -1;
    f->rp_other = -1;
    atomic_init(&f->refs, 1);
  }
  return f;
}

CTUI_WM_FILTER *ctui_wm_filter_ref(const CTUI_WM_FILTER *f) {
  CTUI_WM_FILTER *m = (CTUI_WM_FILTER *)f;
  if (m) {
    atomic_fetch_add_explicit(&m->refs, 1, memory_order_relaxed);
  }
  return m;
}

static void regex_free(regex_t *re) {
  if (re) {
    regfree(re);
    free(re);
  }
}

void ctui_wm_filter_free(CTUI_WM_FILTER *f) {
  if (!f || atomic_fetch_sub_explicit(&f->refs, 1, memory_order_acq_rel) > 1) {
    return;
  }
  for (int i = 0; i < f->n; i++) {
    regex_free(FILTER_RE(&f->rules[i]));
    regex_free(FILTER_ARGRE(&f->rules[i]));
  }
  ctui_wm_filter_index_free(f);
  ctui_wm_filter_hide_free(f);
  while (f->chunks) {
    FILTER_CHUNK *c = f->chunks;
    f->chunks = c->next;
    free(c);
  }
  for (int i = 0; i < f->nsources; i++) {
    free(f->sources[i]);
  }
  for (int i = 0; i < f->nbad; i++) {
    free(f->bad[i]);
  }
  free(f->rules);
  free(f->sources);
  free(f->bad);
  free(f);
}

int ctui_wm_filter_count(const CTUI_WM_FILTER *f) { return f ? f->n : 0; }

static const struct {
  const char *word;
  int type;
} TYPES[] = {
    {"script", CTUI_WM_FILTER_SCRIPT},
    {"xhr", CTUI_WM_FILTER_XHR},
    {"xmlhttprequest", CTUI_WM_FILTER_XHR},
    {"image", CTUI_WM_FILTER_IMAGE},
    {"stylesheet", CTUI_WM_FILTER_STYLESHEET},
    {"css", CTUI_WM_FILTER_STYLESHEET},
    {"subdocument", CTUI_WM_FILTER_SUBDOCUMENT},
    {"frame", CTUI_WM_FILTER_SUBDOCUMENT},
    {"ping", CTUI_WM_FILTER_PING},
    {"beacon", CTUI_WM_FILTER_PING},
    {"other", CTUI_WM_FILTER_OTHER},
    {"media", CTUI_WM_FILTER_MEDIA},
    {"font", CTUI_WM_FILTER_FONT},
    {"websocket", CTUI_WM_FILTER_WEBSOCKET},
    {"object", CTUI_WM_FILTER_OBJECT},
    {"document", CTUI_WM_FILTER_DOCUMENT},
    {"doc", CTUI_WM_FILTER_DOCUMENT},
    {"popup", CTUI_WM_FILTER_POPUP},
    {"popunder", CTUI_WM_FILTER_POPUP},
};

int ctui_wm_filter_type(const char *word) {
  for (size_t i = 0; i < sizeof TYPES / sizeof *TYPES; i++) {
    if (!strcasecmp(word, TYPES[i].word)) {
      return TYPES[i].type;
    }
  }
  return 0;
}

/* a host's characters (a plain host line's) */
static int host_char(char c) {
  return isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_';
}

/* a|~b (v, n bytes) kept as names, NUL after each, an empty one at the
 * end, lower case; deny: each as ~ (denyallow=). NULL: not one (a
 * regex's, an empty name, no memory) */
static char *names(CTUI_WM_FILTER *f, const char *v, size_t n, int deny) {
  char buf[4096];
  size_t o = 0;
  for (size_t i = 0; i < n;) {
    size_t k = i;
    while (k < n && v[k] != '|') {
      k++;
    }
    if (k == i || v[i] == '/' || o + (k - i) + 3 >= sizeof buf ||
        (deny && v[i] == '~')) {
      return NULL;
    }
    if (deny) {
      buf[o++] = '~';
    }
    for (size_t j = i; j < k; j++) {
      buf[o++] = (char)tolower((unsigned char)v[j]);
    }
    buf[o++] = '\0';
    i = k + 1;
  }
  if (!o) {
    return NULL;
  }
  buf[o] = '\0';
  return ctui_wm_filter_keep(f, buf, o);
}

/* option value v (n bytes) kept; "" for none */
static char *value(CTUI_WM_FILTER *f, const char *v, size_t n) {
  return ctui_wm_filter_keep(f, v ? v : "", v ? n : 0);
}

/* the options s (n bytes, after the $) into r (*types: the ones said,
 * 0 none; *bad: a $badfilter): 0, or -1 (one not known) */
static int options(CTUI_WM_FILTER *f, FILTER_RULE *r, FILTER_MORE *m,
                   const char *s, size_t n, int *types, int *bad) {
  int plus = 0, minus = 0, redirect = 0, removeparam = 0;
  for (size_t i = 0; i < n;) {
    size_t k = i;
    while (k < n && s[k] != ',') {
      k++;
    }
    const char *o = s + i;
    size_t len = k - i;
    i = k + 1;
    if (len == 0) {
      return -1;
    }
    int neg = o[0] == '~';
    o += neg;
    len -= (size_t)neg;
    const char *eq = memchr(o, '=', len);
    size_t wn = eq ? (size_t)(eq - o) : len;
    const char *v = eq ? eq + 1 : NULL;
    size_t vn = eq ? len - wn - 1 : 0;
    char w[32];
    if (wn == 0 || wn >= sizeof w) {
      return -1;
    }
    memcpy(w, o, wn);
    w[wn] = '\0';
    int t = v ? 0 : ctui_wm_filter_type(w);
    if (t) {
      *(neg ? &minus : &plus) |= t;
    } else if (!v && !neg && !strcasecmp(w, "all")) {
      plus |= CTUI_WM_FILTER_ALL;
    } else if (!v && (!strcasecmp(w, "third-party") || !strcmp(w, "3p"))) {
      r->party |= neg ? FILTER_1P : FILTER_3P;
    } else if (!v && (!strcasecmp(w, "first-party") || !strcmp(w, "1p"))) {
      r->party |= neg ? FILTER_3P : FILTER_1P;
    } else if (!v && !neg && !strcmp(w, "strict3p")) {
      r->party |= FILTER_S3P;
    } else if (!v && !neg && !strcmp(w, "strict1p")) {
      r->party |= FILTER_S1P;
    } else if (!v && !neg && !strcasecmp(w, "match-case")) {
      r->matchcase = 1;
    } else if (!v && !neg && !strcasecmp(w, "important")) {
      r->important = 1;
    } else if (!v && !neg && !strcasecmp(w, "badfilter")) {
      *bad = 1;
    } else if (!neg && v && (!strcasecmp(w, "domain") || !strcmp(w, "from"))) {
      if (m->domains || !(m->domains = names(f, v, vn, 0))) {
        return -1;
      }
    } else if (!neg && v && (!strcmp(w, "to") || !strcmp(w, "denyallow"))) {
      if (m->to || !(m->to = names(f, v, vn, w[0] == 'd'))) {
        return -1;
      }
    } else if (!neg && v && !strcmp(w, "reason")) {
      /* said to the user by uBlock Origin; nothing to do */
    } else if (!neg && !v && strspn(w, "_") == wn) {
      /* ___: a list's no-op */
    } else if (!neg &&
               (!strcmp(w, "redirect") || !strcmp(w, "redirect-rule"))) {
      if (!v || !vn || redirect) {
        return -1;
      }
      redirect = w[8] ? 2 : 1;
      m->arg = value(f, v, vn);
    } else if (!neg && !v && (!strcmp(w, "empty") || !strcmp(w, "mp4"))) {
      redirect = 1; /* the old words for two of the stand-ins */
      m->arg =
          value(f, w[0] == 'e' ? "empty" : "noopmp4-1s", w[0] == 'e' ? 5 : 10);
    } else if (!neg && !strcmp(w, "removeparam")) {
      removeparam = 1;
      m->arg = value(f, v, vn);
    } else if (!neg && !v &&
               (!strcmp(w, "generichide") || !strcmp(w, "ghide"))) {
      r->hide |= FILTER_HIDE_GENERIC;
    } else if (!neg && !v &&
               (!strcmp(w, "specifichide") || !strcmp(w, "shide"))) {
      r->hide |= FILTER_HIDE_SPECIFIC;
    } else if (!neg && !v && (!strcmp(w, "elemhide") || !strcmp(w, "ehide"))) {
      r->hide |= FILTER_HIDE_ALL;
    } else {
      return -1;
    }
  }
  if (redirect && removeparam) {
    return -1; /* both at once */
  }
  if ((r->hide && !r->exception) || (r->hide && (redirect || removeparam)) ||
      (redirect || removeparam ? !m->arg : 0)) {
    return -1;
  }
  r->table = r->hide         ? FILTER_HIDE
             : removeparam   ? FILTER_REMOVEPARAM
             : redirect == 2 ? FILTER_REDIRECT
             : r->exception  ? FILTER_ALLOW
                             : FILTER_BLOCK;
  *types = plus;
  r->types = (plus ? plus
                   : CTUI_WM_FILTER_ALL &
                         ~(CTUI_WM_FILTER_DOCUMENT | CTUI_WM_FILTER_POPUP)) &
             ~minus;
  if (removeparam && !plus) {
    r->types |= CTUI_WM_FILTER_DOCUMENT; /* addresses gone to, above all */
  }
  return r->types || r->hide ? 0 : -1;
}

/* a JavaScript regex (s, n bytes, between its slashes) said in POSIX's
 * extended ones into out: 0, or -1 (what POSIX hasn't: lookarounds,
 * backreferences, \b, \x / \u escapes) */
static int js_regex(const char *s, size_t n, char *out, size_t cap) {
  size_t o = 0;
#define PUT(str)                                                               \
  do {                                                                         \
    size_t l_ = strlen(str);                                                   \
    if (o + l_ >= cap) {                                                       \
      return -1;                                                               \
    }                                                                          \
    memcpy(out + o, str, l_);                                                  \
    o += l_;                                                                   \
  } while (0)
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (c == '\\' && i + 1 < n) {
      char e = s[++i];
      char lit[3] = {'\\', e, '\0'};
      switch (e) {
      case 'd':
        PUT("[0-9]");
        break;
      case 'D':
        PUT("[^0-9]");
        break;
      case 'w':
        PUT("[A-Za-z0-9_]");
        break;
      case 'W':
        PUT("[^A-Za-z0-9_]");
        break;
      case 's':
        PUT("[[:space:]]");
        break;
      case 'S':
        PUT("[^[:space:]]");
        break;
      case 't':
        PUT("\t");
        break;
      case 'n':
        PUT("\n");
        break;
      default:
        if (isalnum((unsigned char)e)) {
          return -1; /* \b, \x41, A, \1, ... */
        }
        if (!strchr(".[]()*+?{}|^$\\", e)) {
          lit[0] = e; /* \/ \- \: ...: the character itself */
          lit[1] = '\0';
        }
        PUT(lit);
      }
    } else if (c == '[') {
      /* a class: its escapes said as members, - and ] where POSIX wants
       * them (] first, - last) */
      char set[512];
      size_t sn = 0;
      int neg = 0, close = 0, dash = 0;
      i++;
      if (i < n && s[i] == '^') {
        neg = 1;
        i++;
      }
      for (; i < n && s[i] != ']'; i++) {
        const char *add = NULL;
        char one[2] = {s[i], '\0'};
        if (s[i] == '\\' && i + 1 < n) {
          char e = s[++i];
          one[0] = e;
          add = e == 'd'   ? "0-9"
                : e == 'w' ? "A-Za-z0-9_"
                : e == 's' ? "[:space:]"
                : e == 't' ? "\t"
                : e == 'n' ? "\n"
                           : NULL;
          if (!add && isalnum((unsigned char)e)) {
            return -1;
          }
          if (!add && e == ']') {
            close = 1;
            continue;
          }
          if (!add && e == '-') {
            dash = 1;
            continue;
          }
        } else if (s[i] == '[' && i + 1 < n && s[i + 1] == ':') {
          return -1; /* not JavaScript's */
        }
        if (!add) {
          add = one;
        }
        size_t an = strlen(add);
        if (sn + an + 4 >= sizeof set) {
          return -1;
        }
        memcpy(set + sn, add, an);
        sn += an;
      }
      if (i >= n || (sn == 0 && !close && !dash)) {
        return -1; /* not closed; [] (never matches) */
      }
      set[sn] = '\0';
      PUT(neg ? "[^" : "[");
      PUT(close ? "]" : "");
      PUT(set);
      PUT(dash ? "-" : "");
      PUT("]");
    } else if (c == '(' && i + 1 < n && s[i + 1] == '?') {
      if (i + 2 < n && s[i + 2] == ':') {
        PUT("(");
        i += 2;
      } else {
        return -1; /* a lookaround, a named group */
      }
    } else if (c == '?' && i > 0 && strchr("*+?}", s[i - 1]) &&
               !(i > 1 && s[i - 2] == '\\')) {
      /* lazy: the same matches, only shorter -- nothing to say */
    } else {
      char one[2] = {c, '\0'};
      PUT(one);
    }
  }
  out[o] = '\0';
  return 0;
#undef PUT
}

/* past a quantifier at s[i] (and a lazy ? after it): the index after */
static size_t quantifier(const char *s, size_t n, size_t i) {
  if (i < n && strchr("*+?", s[i])) {
    i++;
  } else if (i < n && s[i] == '{') {
    while (i < n && s[i] != '}') {
      i++;
    }
    i += i < n;
  } else {
    return i;
  }
  return i + (i < n && s[i] == '?');
}

/* the longest run of characters a JavaScript regex (s, n bytes) can't
 * match without -- outside its groups and classes, not optional -- into
 * out (lower case unless case): its length, 0 none (an alternation at
 * the top) */
static size_t regex_literal(const char *s, size_t n, int matchcase, char *out,
                            size_t cap) {
  char run[256];
  size_t rn = 0, best = 0;
  for (size_t i = 0; i <= n;) {
    int ch = -1;
    if (i < n && s[i] == '|') {
      return 0;
    }
    if (i < n && s[i] == '\\' && i + 1 < n &&
        !isalnum((unsigned char)s[i + 1])) {
      ch = (unsigned char)s[i + 1];
      i += 2;
    } else if (i < n && !strchr("\\()[].^$*+?{}", s[i])) {
      ch = (unsigned char)s[i];
      i++;
    } else if (i < n && (s[i] == '(' || s[i] == '[')) {
      /* a group or a class: past it (its insides not said here) */
      int depth = 0, cls = s[i] == '[';
      for (; i < n; i++) {
        if (s[i] == '\\') {
          i++;
        } else if (cls ? s[i] == ']' : s[i] == ')' && --depth == 0) {
          break;
        } else if (!cls && s[i] == '(') {
          depth++;
        } else if (!cls && s[i] == '[') {
          for (i++; i < n && s[i] != ']'; i++) {
            i += s[i] == '\\';
          }
        }
      }
      i = quantifier(s, n, i + 1);
    } else if (i < n) {
      /* ., an anchor, \d and the like */
      i = quantifier(s, n, i + (s[i] == '\\' ? 2 : 1));
    }
    /* a character a quantifier follows: ?, * and {0 make it optional;
     * the run ends after it either way */
    int q = ch >= 0 && i < n && strchr("*+?{", s[i]);
    int optional =
        q && (s[i] != '+' && (s[i] != '{' || (i + 1 < n && s[i + 1] == '0')));
    if (ch >= 0 && !optional && rn < sizeof run) {
      run[rn++] = matchcase ? (char)ch : (char)tolower(ch);
    }
    if (ch < 0 || q) {
      i = q ? quantifier(s, n, i) : i + (i == n);
      if (rn > best && rn < cap) {
        memcpy(out, run, rn);
        best = rn;
      }
      rn = 0;
    }
  }
  out[best] = '\0';
  return best;
}

typedef enum { TAKEN, COMMENT, COSMETIC, SKIPPED, BADFILTER } KIND;

/* the pattern (p, pn bytes: no @@, no options) a host's own -- ||host^
 * or ||host and nothing more -- for the document too */
static int own_host(const FILTER_RULE *r) {
  if (!r->host || FILTER_RE(r)) {
    return 0;
  }
  size_t i = strspn(r->pat, "abcdefghijklmnopqrstuvwxyz0123456789.-_");
  return i && (!r->pat[i] || !strcmp(r->pat + i, "^"));
}

/* the rule's text without its $badfilter (s, n bytes: the line), into
 * out: 0, or -1 */
static int unbad(const char *s, size_t n, char *out, size_t cap) {
  if (n >= cap) {
    return -1;
  }
  memcpy(out, s, n);
  out[n] = '\0';
  char *d = strrchr(out, '$');
  for (char *o = d; o && *o;) {
    char *e = o + 1 + strcspn(o + 1, ",");
    if ((size_t)(e - o - 1) == 9 && !strncasecmp(o + 1, "badfilter", 9)) {
      /* $badfilter alone: the $ goes; ,badfilter / $badfilter,: one
       * comma does */
      if (*o == '$' && !*e) {
        *o = '\0';
      } else if (*o == '$') {
        memmove(o + 1, e + 1, strlen(e + 1) + 1);
      } else {
        memmove(o, e, strlen(e) + 1);
      }
      return 0;
    }
    o = *e ? e : NULL;
  }
  return -1;
}

/* one line (n bytes, trimmed) as a rule into r, what few have into m */
static KIND parse_into(CTUI_WM_FILTER *f, const char *s, size_t n,
                       FILTER_RULE *r, FILTER_MORE *m, char *bad,
                       size_t badcap) {
  if (n == 0 || s[0] == '!' || s[0] == '[') {
    return COMMENT;
  }
  /* a hosts file's line: "0.0.0.0 host" (its own comments: #) */
  if (s[0] == '#' &&
      (n < 2 ||
       (s[1] != '#' && !(n > 2 && strchr("@?$%", s[1]) &&
                         (s[2] == '#' || s[2] == '?' || s[2] == '$'))))) {
    return COMMENT;
  }
  for (size_t i = 0; i + 1 < n; i++) {
    if (s[i] == '#' &&
        (s[i + 1] == '#' ||
         (i + 2 < n && strchr("@?$%", s[i + 1]) && s[i + 2] == '#'))) {
      return COSMETIC;
    }
  }
  const char *p = s;
  size_t pn = n;
  char hostbuf[512];
  if ((n > 8 && !strncmp(s, "0.0.0.0 ", 8)) ||
      (n > 10 && !strncmp(s, "127.0.0.1 ", 10))) {
    const char *h = memchr(s, ' ', n);
    while (h < s + n && (*h == ' ' || *h == '\t')) {
      h++;
    }
    size_t hn = (size_t)(s + n - h);
    while (hn && (h[hn - 1] == ' ' || h[hn - 1] == '\t')) {
      hn--;
    }
    for (size_t i = 0; i < hn; i++) {
      if (!host_char(h[i])) {
        return SKIPPED;
      }
    }
    if (!hn || !memchr(h, '.', hn) || hn + 3 >= sizeof hostbuf) {
      return COMMENT; /* "0.0.0.0 localhost" and the like */
    }
    snprintf(hostbuf, sizeof hostbuf, "||%.*s^", (int)hn, h);
    p = hostbuf;
    pn = strlen(hostbuf);
  }
  if (pn >= 2 && p[0] == '@' && p[1] == '@') {
    r->exception = 1;
    p += 2;
    pn -= 2;
  }
  /* the options: after the last $ -- a regex's after its closing /, as
   * one may end in $ */
  const char *dollar = NULL;
  int regex = 0;
  for (size_t i = pn; i-- > 0;) {
    if (p[i] == '$' && (p[0] != '/' || (i >= 2 && p[i - 1] == '/'))) {
      dollar = p + i;
      break;
    }
  }
  size_t body = dollar ? (size_t)(dollar - p) : pn;
  regex = body >= 2 && p[0] == '/' && p[body - 1] == '/';
  if (!regex && pn && p[0] == '/' && !dollar) {
    /* /path/x$script: the last $ after all */
    for (size_t i = pn; i-- > 0;) {
      if (p[i] == '$') {
        dollar = p + i;
        body = i;
        break;
      }
    }
  }
  int types = 0, badf = 0, exception = r->exception;
  /* options that don't read: an earlier $ may start them ($removeparam=
   * /x$/ holds one) */
  while (dollar && options(f, r, m, dollar + 1, (size_t)(p + pn - dollar - 1),
                           &types, &badf) != 0) {
    const char *earlier = NULL;
    for (const char *q = dollar; !regex && q-- > p;) {
      if (*q == '$') {
        earlier = q;
        break;
      }
    }
    if (!earlier) {
      return SKIPPED;
    }
    memset(r, 0, sizeof *r);
    memset(m, 0, sizeof *m);
    r->exception = (unsigned)exception;
    types = badf = 0;
    dollar = earlier;
    body = (size_t)(dollar - p);
    regex = body >= 2 && p[0] == '/' && p[body - 1] == '/';
  }
  if (!dollar) {
    options(f, r, m, "", 0, &types, &badf);
  }
  pn = body;
  if (badf) {
    return unbad(s, n, bad, badcap) == 0 ? BADFILTER : SKIPPED;
  }
  if (r->table == FILTER_REMOVEPARAM && m->arg && m->arg[0] == '/') {
    /* $removeparam=/regex/i: on each "name=value" */
    const char *end = strrchr(m->arg, '/');
    char ere[4096];
    if (end == m->arg ||
        js_regex(m->arg + 1, (size_t)(end - m->arg - 1), ere, sizeof ere) !=
            0 ||
        !(m->argre = malloc(sizeof *m->argre))) {
      return SKIPPED;
    }
    if (regcomp(m->argre, ere,
                REG_EXTENDED | REG_NOSUB |
                    (strchr(end, 'i') ? REG_ICASE : 0))) {
      free(m->argre);
      m->argre = NULL;
      return SKIPPED;
    }
  }
  if (regex) {
    char ere[4096];
    if (js_regex(p + 1, pn - 2, ere, sizeof ere) != 0 ||
        !(m->re = malloc(sizeof *m->re))) {
      return SKIPPED;
    }
    if (regcomp(m->re, ere,
                REG_EXTENDED | REG_NOSUB | (r->matchcase ? 0 : REG_ICASE))) {
      free(m->re);
      m->re = NULL;
      return SKIPPED;
    }
    /* pat: what the address must hold (looked for before the regex is
     * run; its tokens index it) */
    char lit[256];
    size_t ln = regex_literal(p + 1, pn - 2, r->matchcase, lit, sizeof lit);
    if (!(r->text = ctui_wm_filter_keep(f, s, n)) ||
        !(r->pat = ctui_wm_filter_keep(f, lit, ln))) {
      regex_free(m->re);
      m->re = NULL;
      return SKIPPED;
    }
    return TAKEN;
  }
  /* a plain host: the host and those under it */
  int plain = pn > 0 && memchr(p, '.', pn) != NULL;
  for (size_t i = 0; plain && i < pn; i++) {
    plain = host_char(p[i]);
  }
  if (pn >= 2 && p[0] == '|' && p[1] == '|') {
    r->host = 1;
    p += 2;
    pn -= 2;
  } else if (pn >= 1 && p[0] == '|') {
    r->start = 1;
    p++;
    pn--;
  } else if (plain) {
    r->host = 1;
  }
  if (pn >= 1 && p[pn - 1] == '|') {
    r->end = 1;
    pn--;
  }
  /* everything (nothing, or only stars): only when it's narrowed */
  size_t stars = 0;
  while (stars < pn && p[stars] == '*') {
    stars++;
  }
  if (stars == pn && !m->domains && !m->to && !types &&
      r->table != FILTER_REMOVEPARAM && !r->hide) {
    return SKIPPED;
  }
  char pat[4096];
  if (pn + 2 > sizeof pat) {
    return SKIPPED;
  }
  for (size_t i = 0; i < pn; i++) {
    pat[i] = r->matchcase ? p[i] : (char)tolower((unsigned char)p[i]);
  }
  /* example.org: up to its end ("example.org.evil" isn't it) */
  if (plain && r->host && pn && pat[pn - 1] != '^') {
    pat[pn++] = '^';
  }
  /* the pattern as the text ends (||host^, /path/x): the text's bytes */
  if (!(r->text = ctui_wm_filter_keep(f, s, n)) ||
      !(r->pat = pn <= n && !memcmp(r->text + n - pn, pat, pn)
                     ? r->text + n - pn
                     : ctui_wm_filter_keep(f, pat, pn))) {
    return SKIPPED;
  }
  if (!types && r->table == FILTER_BLOCK && own_host(r)) {
    r->types |= CTUI_WM_FILTER_DOCUMENT;
  }
  return TAKEN;
}

/* one line (n bytes, trimmed) as a rule into r (bad: a $badfilter's
 * rule, BADFILTER) */
static KIND parse(CTUI_WM_FILTER *f, const char *s, size_t n, FILTER_RULE *r,
                  char *bad, size_t badcap) {
  FILTER_MORE m = {0};
  memset(r, 0, sizeof *r);
  KIND k = parse_into(f, s, n, r, &m, bad, badcap);
  if (k == TAKEN && (m.domains || m.to || m.arg || m.re || m.argre)) {
    if (!(r->more = hold(f, sizeof m, _Alignof(FILTER_MORE)))) {
      regex_free(m.re);
      regex_free(m.argre);
      return SKIPPED;
    }
    *r->more = m;
  } else {
    regex_free(m.argre);
  }
  return k;
}

/* rule text t named by a $badfilter */
static int badfiltered(const CTUI_WM_FILTER *f, const char *t) {
  for (int i = 0; i < f->nbad; i++) {
    if (!strcmp(f->bad[i], t)) {
      return 1;
    }
  }
  return 0;
}

/* --- uBlock Origin's !#if: what this browser is --- */

/* one of an !#if's operands (s at it): its value, *s past it. Nothing
 * here is one of the environments or capabilities named (env_mobile,
 * env_firefox, cap_html_filtering, ext_ubol, ...): all false */
static int if_or(const char **s, const char *e, int depth);

static int if_one(const char **s, const char *e, int depth) {
  while (*s < e && isspace((unsigned char)**s)) {
    (*s)++;
  }
  if (*s < e && **s == '!') {
    (*s)++;
    return !if_one(s, e, depth);
  }
  if (*s < e && **s == '(' && depth < 8) {
    (*s)++;
    int v = if_or(s, e, depth + 1);
    while (*s < e && isspace((unsigned char)**s)) {
      (*s)++;
    }
    *s += *s < e && **s == ')';
    return v;
  }
  while (*s < e && (isalnum((unsigned char)**s) || **s == '_')) {
    (*s)++;
  }
  return 0;
}

static int if_and(const char **s, const char *e, int depth) {
  int v = if_one(s, e, depth);
  for (;;) {
    while (*s < e && isspace((unsigned char)**s)) {
      (*s)++;
    }
    if (*s + 1 < e && (*s)[0] == '&' && (*s)[1] == '&') {
      *s += 2;
      v = if_one(s, e, depth) && v;
    } else {
      return v;
    }
  }
}

static int if_or(const char **s, const char *e, int depth) {
  int v = if_and(s, e, depth);
  for (;;) {
    while (*s < e && isspace((unsigned char)**s)) {
      (*s)++;
    }
    if (*s + 1 < e && (*s)[0] == '|' && (*s)[1] == '|') {
      *s += 2;
      v = if_and(s, e, depth) || v;
    } else {
      return v;
    }
  }
}

int ctui_wm_filter_ifs_line(FILTER_IFS *ifs, const char *s, size_t n) {
  if (n < 3 || strncmp(s, "!#", 2)) {
    return 0;
  }
  int on = ctui_wm_filter_ifs_on(ifs);
  if (n >= 5 && !strncmp(s, "!#if ", 5)) {
    const char *x = s + 5;
    int v = if_or(&x, s + n, 0);
    if (ifs->depth < (int)sizeof ifs->live) {
      ifs->live[ifs->depth] = (unsigned char)(on && v);
      ifs->parent[ifs->depth] = (unsigned char)on;
    }
    ifs->depth++;
    return 1;
  }
  if (n >= 6 && !strncmp(s, "!#else", 6)) {
    int d = ifs->depth - 1;
    if (d >= 0 && d < (int)sizeof ifs->live) {
      ifs->live[d] = (unsigned char)(ifs->parent[d] && !ifs->live[d]);
    }
    return 1;
  }
  if (n >= 7 && !strncmp(s, "!#endif", 7)) {
    ifs->depth -= ifs->depth > 0;
    return 1;
  }
  return 0;
}

int ctui_wm_filter_ifs_on(const FILTER_IFS *ifs) {
  int d = ifs->depth - 1;
  return d < 0 || (d < (int)sizeof ifs->live && ifs->live[d]);
}

int ctui_wm_filter_add(CTUI_WM_FILTER *f, const char *text, size_t n,
                       const char *source, CTUI_WM_FILTER_COUNTS *c) {
  CTUI_WM_FILTER_COUNTS k = {0};
  char **sv = realloc(f->sources, sizeof *sv * (size_t)(f->nsources + 1));
  if (!sv) {
    return -1;
  }
  f->sources = sv;
  if (!(sv[f->nsources] = strdup(source ? source : "?"))) {
    return -1;
  }
  int src = f->nsources++, rc = 0;
  FILTER_IFS ifs = {0};
  for (size_t i = 0; i < n;) {
    size_t e = i;
    while (e < n && text[e] != '\n' && text[e] != '\r') {
      e++;
    }
    size_t a = i, b = e;
    while (a < b && isspace((unsigned char)text[a])) {
      a++;
    }
    while (b > a && isspace((unsigned char)text[b - 1])) {
      b--;
    }
    i = e + 1;
    if (ctui_wm_filter_ifs_line(&ifs, text + a, b - a) ||
        !ctui_wm_filter_ifs_on(&ifs)) {
      continue; /* !#if's, and what a false one holds */
    }
    FILTER_RULE r;
    char bad[4096];
    KIND kind = parse(f, text + a, b - a, &r, bad, sizeof bad);
    if (kind == COSMETIC) {
      int h = ctui_wm_filter_hide_add(f, text + a, b - a);
      if (h < 0) {
        rc = -1;
        break;
      }
      *(h ? &k.skipped : &k.cosmetic) += 1;
    } else if (kind == SKIPPED) {
      k.skipped++;
    } else if (kind == BADFILTER) {
      char **x = realloc(f->bad, sizeof *x * (size_t)(f->nbad + 1));
      if (!x || !(x[f->nbad] = strdup(bad))) {
        f->bad = x ? x : f->bad;
        rc = -1;
        break;
      }
      f->bad = x;
      f->nbad++;
      for (int j = 0; j < f->n; j++) {
        if (!strcmp(f->rules[j].text, bad)) {
          f->rules[j].off = 1;
        }
      }
    } else if (kind == TAKEN) {
      if (f->n == f->cap) {
        int cap = f->cap ? f->cap * 2 : 32;
        FILTER_RULE *x = realloc(f->rules, sizeof *x * (size_t)cap);
        if (!x) {
          regex_free(FILTER_RE(&r));
          regex_free(FILTER_ARGRE(&r));
          rc = -1;
          break;
        }
        f->rules = x;
        f->cap = cap;
      }
      r.source = src;
      r.off = badfiltered(f, r.text);
      f->rules[f->n] = r;
      if (ctui_wm_filter_index(f, f->n) != 0) {
        regex_free(FILTER_RE(&r));
        regex_free(FILTER_ARGRE(&r));
        rc = -1;
        break;
      }
      f->n++;
      k.rules++;
    }
  }
  if (c) {
    *c = k;
  }
  return rc;
}

/* --- the app's --- */

#define LISTS_MAX CTUI_WM_FILTER_LISTS_MAX

/* path's bytes (malloc'd, NUL-terminated), NULL: none */
static char *slurp(const char *path, size_t *n) {
  FILE *fp = path ? fopen(path, "rb") : NULL;
  if (!fp) {
    return NULL;
  }
  char *buf = NULL;
  size_t len = 0, cap = 0;
  for (;;) {
    if (len + 4096 + 1 > cap) {
      cap = cap ? cap * 2 : 8192;
      char *x = cap <= (64u << 20) ? realloc(buf, cap) : NULL;
      if (!x) {
        free(buf);
        fclose(fp);
        return NULL;
      }
      buf = x;
    }
    size_t want = cap - len - 1, got = fread(buf + len, 1, want, fp);
    len += got;
    if (got < want) {
      break; /* its end (or an error: what came is kept) */
    }
  }
  fclose(fp);
  buf[len] = '\0';
  *n = len;
  return buf;
}

/* a "! default: off" line (the user's word on the built-in list) */
static int default_line(const char *s, size_t n) {
  static const char W[] = "! default:";
  if (n < sizeof W - 1 || strncasecmp(s, W, sizeof W - 1)) {
    return 0;
  }
  s += sizeof W - 1;
  n -= sizeof W - 1;
  while (n && isspace((unsigned char)*s)) {
    s++;
    n--;
  }
  return n >= 3 && !strncasecmp(s, "off", 3)  ? -1
         : n >= 2 && !strncasecmp(s, "on", 2) ? 1
                                              : 0;
}

/* the built-in list's word in text: 1 on, 0 off */
static int default_on(const char *text, size_t n) {
  int on = 1;
  for (size_t i = 0; i < n;) {
    size_t e = i;
    while (e < n && text[e] != '\n') {
      e++;
    }
    int d = default_line(text + i, e - i);
    on = d < 0 ? 0 : d > 0 ? 1 : on;
    i = e + 1;
  }
  return on;
}

int ctui_wm_filter_open(CTUI_WM_FILTER_APP *a, const char *path) {
  ctui_wm_filter_close(a);
  a->f = ctui_wm_filter_new();
  if (!a->f) {
    return -1;
  }
  size_t n = 0;
  char *text = slurp(path, &n);
  a->def = text ? default_on(text, n) : 1;
  int rc = 0;
  if (a->def) {
    rc |= ctui_wm_filter_add(a->f, CTUI_WM_FILTER_DEFAULT,
                             sizeof CTUI_WM_FILTER_DEFAULT - 1, "default",
                             &a->cdef);
  }
  /* the subscribed lists' kept copies, from the file's folder */
  char dir[4096];
  const char *sl = path ? strrchr(path, '/') : NULL;
  CTUI_WM_FILTER_LIST *l = NULL;
  int nl = sl && snprintf(dir, sizeof dir, "%.*s", (int)(sl - path), path) <
                       (int)sizeof dir
               ? ctui_wm_filter_lists_read(dir, &l)
               : 0;
  for (int i = 0; i < nl; i++) {
    char kept[4096];
    size_t kn = 0;
    ctui_wm_filter_list_path(dir, l[i].url, kept, sizeof kept);
    char *k = l[i].fetched ? slurp(kept, &kn) : NULL;
    CTUI_WM_FILTER_COUNTS c = {0};
    if (k) {
      rc |= ctui_wm_filter_add(a->f, k, kn, l[i].title, &c);
    }
    if (a->nlists < LISTS_MAX) {
      a->clists[a->nlists++] = c;
    }
    free(k);
  }
  ctui_wm_filter_lists_free(l, nl);
  if (text) {
    rc |= ctui_wm_filter_add(a->f, text, n, "filters", &a->cuser);
  }
  free(text);
  return rc;
}

void ctui_wm_filter_close(CTUI_WM_FILTER_APP *a) {
  ctui_wm_filter_free(a->f);
  memset(a, 0, sizeof *a);
}

const CTUI_WM_FILTER *ctui_wm_filter_app(const CTUI_WM_FILTER_APP *a) {
  return a ? a->f : NULL;
}

int ctui_wm_filter_app_default(const CTUI_WM_FILTER_APP *a) {
  return a->f && a->def;
}

void ctui_wm_filter_app_counts(const CTUI_WM_FILTER_APP *a,
                               CTUI_WM_FILTER_COUNTS *def,
                               CTUI_WM_FILTER_COUNTS *user) {
  *def = a->cdef;
  *user = a->cuser;
}

int ctui_wm_filter_app_list(const CTUI_WM_FILTER_APP *a, int i,
                            CTUI_WM_FILTER_COUNTS *c) {
  if (i < 0 || i >= a->nlists) {
    return -1;
  }
  *c = a->clists[i];
  return 0;
}

/* path's folders made (its state folder and ctui-web's) */
static void folders(const char *path) {
  char d[4096];
  snprintf(d, sizeof d, "%s", path);
  for (char *s = d + 1; *s; s++) {
    if (*s == '/') {
      *s = '\0';
      if (mkdir(d, 0700) != 0 && errno != EEXIST) {
        return;
      }
      *s = '/';
    }
  }
}

/* the user's trust in site: its line in their file */
static void trust_line(const char *site, char *out, size_t cap) {
  snprintf(out, cap, "@@||%s^$document", site);
}

int ctui_wm_filter_trust_list(const char *path, int i, char *out, size_t cap) {
  size_t n = 0;
  char *s = slurp(path, &n);
  int found = 0;
  for (size_t at = 0; s && at < n && !found;) {
    size_t e = at;
    while (e < n && s[e] != '\n') {
      e++;
    }
    const char *l = s + at;
    size_t len = e - at, tail = strlen("^$document");
    while (len && (l[len - 1] == '\r' || l[len - 1] == ' ')) {
      len--;
    }
    if (len > 4 + tail && !strncmp(l, "@@||", 4) &&
        !strncmp(l + len - tail, "^$document", tail) &&
        !memchr(l + 4, '^', len - 4 - tail) && len - 4 - tail < cap &&
        i-- == 0) {
      snprintf(out, cap, "%.*s", (int)(len - 4 - tail), l + 4);
      found = 1;
    }
    at = e + 1;
  }
  free(s);
  return found;
}

int ctui_wm_filter_trust(const char *path, const char *site, int on) {
  char line[300];
  trust_line(site, line, sizeof line);
  size_t n = 0;
  char *old = slurp(path, &n);
  int had = 0;
  for (size_t i = 0; old && i < n;) {
    size_t e = i;
    while (e < n && old[e] != '\n') {
      e++;
    }
    had |= e - i == strlen(line) && !strncmp(old + i, line, e - i);
    i = e + 1;
  }
  if (had == on) {
    free(old);
    return 0;
  }
  char tmp[4096];
  if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) {
    free(old);
    return -1;
  }
  folders(path);
  FILE *fp = fopen(tmp, "w");
  if (!fp) {
    free(old);
    return -1;
  }
  for (size_t i = 0; old && i < n;) {
    size_t e = i;
    while (e < n && old[e] != '\n') {
      e++;
    }
    if (on || e - i != strlen(line) || strncmp(old + i, line, e - i)) {
      fwrite(old + i, 1, e - i, fp);
      fputc('\n', fp);
    }
    i = e + 1;
  }
  if (on) {
    fprintf(fp, "%s\n", line);
  }
  free(old);
  int bad = ferror(fp);
  bad |= fclose(fp) != 0;
  if (bad || rename(tmp, path) != 0) {
    remove(tmp);
    return -1;
  }
  return 0;
}

int ctui_wm_filter_set_default(const char *path, int on) {
  static const char HEAD[] =
      "! ctui-web's filters: yours, beside the built-in list (`ctui-web\n"
      "! filters` shows it). uBlock Origin's network rules, a subset:\n"
      "!   ||host.example^     a host and those under it\n"
      "!   /path/part$script   anywhere in an address; $script, xhr, image,\n"
      "!                       ping, 1p / 3p, domain=a.example|~b.example\n"
      "!   @@||host.example^   an exception: never blocked\n";
  size_t n = 0;
  char *old = slurp(path, &n);
  char tmp[4096];
  if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) {
    free(old);
    return -1;
  }
  folders(path);
  FILE *fp = fopen(tmp, "w");
  if (!fp) {
    free(old);
    return -1;
  }
  if (!old) {
    fputs(HEAD, fp);
  }
  if (!on) {
    fputs("! default: off\n", fp);
  }
  for (size_t i = 0; old && i < n;) {
    size_t e = i;
    while (e < n && old[e] != '\n') {
      e++;
    }
    if (!default_line(old + i, e - i)) {
      fwrite(old + i, 1, e - i, fp);
      fputc('\n', fp);
    }
    i = e + 1;
  }
  free(old);
  int bad = ferror(fp);
  bad |= fclose(fp) != 0;
  if (bad || rename(tmp, path) != 0) {
    remove(tmp);
    return -1;
  }
  return 0;
}
