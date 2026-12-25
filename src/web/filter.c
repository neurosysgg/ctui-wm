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

/* `count` bytes held (aligned: a struct's), NULL without memory */
static void *hold(CTUI_WM_FILTER *filter, size_t count, size_t align) {
  FILTER_CHUNK *chunk = filter->chunks;
  size_t at = chunk ? (chunk->used + align - 1) / align * align : 0;

  if (!chunk || at > chunk->cap || chunk->cap - at < count) {
    size_t cap = count > CHUNK ? count : CHUNK;
    if (!(chunk = malloc(sizeof *chunk + cap))) {
      return NULL;
    }

    chunk->used = 0;
    chunk->cap = cap;
    chunk->next = filter->chunks;
    filter->chunks = chunk;
    at = 0;
  }

  chunk->used = at + count;
  return chunk->data + at;
}

char *ctui_wm_filter_keep(CTUI_WM_FILTER *filter, const char *text,
                          size_t len) {
  char *kept_text = hold(filter, len + 1, 1);
  if (kept_text) {
    memcpy(kept_text, text, len);
    kept_text[len] = '\0';
  }

  return kept_text;
}

CTUI_WM_FILTER *ctui_wm_filter_new(void) {
  CTUI_WM_FILTER *filter = calloc(1, sizeof(CTUI_WM_FILTER));
  for (int table_at = 0; filter && table_at < FILTER_TABLES; table_at++) {
    filter->index[table_at].any = -1;
  }

  if (filter) {
    filter->hides.any = -1;
    filter->rp_other = -1;
    atomic_init(&filter->refs, 1);
  }

  return filter;
}

CTUI_WM_FILTER *ctui_wm_filter_ref(const CTUI_WM_FILTER *filter) {
  CTUI_WM_FILTER *mutable_filter = (CTUI_WM_FILTER *)filter;
  if (mutable_filter) {
    atomic_fetch_add_explicit(&mutable_filter->refs, 1, memory_order_relaxed);
  }

  return mutable_filter;
}

static void regex_free(regex_t *regex) {
  if (regex) {
    regfree(regex);
    free(regex);
  }
}

void ctui_wm_filter_free(CTUI_WM_FILTER *filter) {
  if (!filter ||
      atomic_fetch_sub_explicit(&filter->refs, 1, memory_order_acq_rel) > 1) {
    return;
  }

  for (int i = 0; i < filter->n; i++) {
    regex_free(FILTER_RE(&filter->rules[i]));
    regex_free(FILTER_ARGRE(&filter->rules[i]));
  }

  ctui_wm_filter_index_free(filter);
  ctui_wm_filter_hide_free(filter);

  while (filter->chunks) {
    FILTER_CHUNK *chunk = filter->chunks;
    filter->chunks = chunk->next;
    free(chunk);
  }

  for (int i = 0; i < filter->nsources; i++) {
    free(filter->sources[i]);
  }

  for (int i = 0; i < filter->nbad; i++) {
    free(filter->bad[i]);
  }

  free(filter->rules);
  free(filter->sources);
  free(filter->bad);
  free(filter);
}

int ctui_wm_filter_count(const CTUI_WM_FILTER *filter) {
  return filter ? filter->n : 0;
}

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
static int host_char(char ch) {
  return isalnum((unsigned char)ch) || ch == '.' || ch == '-' || ch == '_';
}

/* a|~b (`val`, `len` bytes) kept as names, NUL after each, an empty one at the
 * end, lower case; deny: each as ~ (denyallow=). NULL: not one (a
 * regex's, an empty name, no memory) */
static char *names(CTUI_WM_FILTER *filter, const char *val, size_t len,
                   int deny) {
  char buf[4096];
  size_t off = 0;

  for (size_t i = 0; i < len;) {
    size_t slot = i;
    while (slot < len && val[slot] != '|') {
      slot++;
    }

    if (slot == i || val[i] == '/' || off + (slot - i) + 3 >= sizeof buf ||
        (deny && val[i] == '~')) {
      return NULL;
    }

    if (deny) {
      buf[off++] = '~';
    }

    for (size_t j = i; j < slot; j++) {
      buf[off++] = (char)tolower((unsigned char)val[j]);
    }

    buf[off++] = '\0';
    i = slot + 1;
  }

  if (!off) {
    return NULL;
  }

  buf[off] = '\0';
  return ctui_wm_filter_keep(filter, buf, off);
}

/* option value `val` (`len` bytes) kept; "" for none */
static char *value(CTUI_WM_FILTER *filter, const char *val, size_t len) {
  return ctui_wm_filter_keep(filter, val ? val : "", val ? len : 0);
}

/* the options `text` (`text_len` bytes, after the $) into `rule` (*types: the
 * ones said, 0 none; *bad: a $badfilter): 0, or -1 (one not known) */
static int options(CTUI_WM_FILTER *filter, FILTER_RULE *rule, FILTER_MORE *more,
                   const char *text, size_t text_len, int *types, int *bad) {
  int plus = 0;
  int minus = 0;
  int redirect = 0;
  int removeparam = 0;

  for (size_t i = 0; i < text_len;) {
    size_t slot = i;
    while (slot < text_len && text[slot] != ',') {
      slot++;
    }

    const char *out = text + i;
    size_t len = slot - i;

    i = slot + 1;
    if (len == 0) {
      return -1;
    }

    int neg = out[0] == '~';
    out += neg;
    len -= (size_t)neg;
    const char *equals = memchr(out, '=', len);
    size_t word_len = equals ? (size_t)(equals - out) : len;
    const char *val = equals ? equals + 1 : NULL;
    size_t value_len = equals ? len - word_len - 1 : 0;
    char w[32];

    if (word_len == 0 || word_len >= sizeof w) {
      return -1;
    }

    memcpy(w, out, word_len);
    w[word_len] = '\0';
    int type_bit = val ? 0 : ctui_wm_filter_type(w);

    if (type_bit) {
      *(neg ? &minus : &plus) |= type_bit;
    }

    else if (!val && !neg && !strcasecmp(w, "all")) {
      plus |= CTUI_WM_FILTER_ALL;
    }

    else if (!val && (!strcasecmp(w, "third-party") || !strcmp(w, "3p"))) {
      rule->party |= neg ? FILTER_1P : FILTER_3P;
    }

    else if (!val && (!strcasecmp(w, "first-party") || !strcmp(w, "1p"))) {
      rule->party |= neg ? FILTER_3P : FILTER_1P;
    }

    else if (!val && !neg && !strcmp(w, "strict3p")) {
      rule->party |= FILTER_S3P;
    }

    else if (!val && !neg && !strcmp(w, "strict1p")) {
      rule->party |= FILTER_S1P;
    }

    else if (!val && !neg && !strcasecmp(w, "match-case")) {
      rule->matchcase = 1;
    }

    else if (!val && !neg && !strcasecmp(w, "important")) {
      rule->important = 1;
    }

    else if (!val && !neg && !strcasecmp(w, "badfilter")) {
      *bad = 1;
    }

    else if (!neg && val && (!strcasecmp(w, "domain") || !strcmp(w, "from"))) {
      if (more->domains ||
          !(more->domains = names(filter, val, value_len, 0))) {
        return -1;
      }
    }

    else if (!neg && val && (!strcmp(w, "to") || !strcmp(w, "denyallow"))) {
      if (more->to ||
          !(more->to = names(filter, val, value_len, w[0] == 'd'))) {
        return -1;
      }
    }

    else if (!neg && val && !strcmp(w, "reason")) {
      /* said to the user by uBlock Origin; nothing to do */
    }

    else if (!neg && !val && strspn(w, "_") == word_len) {
      /* ___: a list's no-op */
    }

    else if (!neg && (!strcmp(w, "redirect") || !strcmp(w, "redirect-rule"))) {
      if (!val || !value_len || redirect) {
        return -1;
      }

      redirect = w[8] ? 2 : 1;
      more->arg = value(filter, val, value_len);
    }

    else if (!neg && !val && (!strcmp(w, "empty") || !strcmp(w, "mp4"))) {
      redirect = 1; /* the old words for two of the stand-ins */
      more->arg = value(filter, w[0] == 'e' ? "empty" : "noopmp4-1s",
                        w[0] == 'e' ? 5 : 10);
    }

    else if (!neg && !strcmp(w, "removeparam")) {
      removeparam = 1;
      more->arg = value(filter, val, value_len);
    }

    else if (!neg && !val &&
             (!strcmp(w, "generichide") || !strcmp(w, "ghide"))) {
      rule->hide |= FILTER_HIDE_GENERIC;
    }

    else if (!neg && !val &&
             (!strcmp(w, "specifichide") || !strcmp(w, "shide"))) {
      rule->hide |= FILTER_HIDE_SPECIFIC;
    }

    else if (!neg && !val && (!strcmp(w, "elemhide") || !strcmp(w, "ehide"))) {
      rule->hide |= FILTER_HIDE_ALL;
    }

    else {
      return -1;
    }
  }

  if (redirect && removeparam) {
    return -1; /* both at once */
  }

  if ((rule->hide && !rule->exception) ||
      (rule->hide && (redirect || removeparam)) ||
      (redirect || removeparam ? !more->arg : 0)) {
    return -1;
  }

  rule->table = rule->hide        ? FILTER_HIDE
                : removeparam     ? FILTER_REMOVEPARAM
                : redirect == 2   ? FILTER_REDIRECT
                : rule->exception ? FILTER_ALLOW
                                  : FILTER_BLOCK;
  *types = plus;
  rule->types = (plus ? plus
                      : CTUI_WM_FILTER_ALL &
                            ~(CTUI_WM_FILTER_DOCUMENT | CTUI_WM_FILTER_POPUP)) &
                ~minus;

  if (removeparam && !plus) {
    rule->types |= CTUI_WM_FILTER_DOCUMENT; /* addresses gone to, above all */
  }

  return rule->types || rule->hide ? 0 : -1;
}

/* a JavaScript regex (`text`, `len` bytes, between its slashes) said in POSIX's
 * extended ones into out: 0, or -1 (what POSIX hasn't: lookarounds,
 * backreferences, \b, \x / \u escapes) */
static int js_regex(const char *text, size_t len, char *out, size_t cap) {
  size_t off = 0;
#define PUT(str)                                                               \
  do {                                                                         \
    size_t str_len_ = strlen(str);                                             \
    if (off + str_len_ >= cap) {                                               \
      return -1;                                                               \
    }                                                                          \
    memcpy(out + off, str, str_len_);                                          \
    off += str_len_;                                                           \
  } while (0)
  for (size_t i = 0; i < len; i++) {
    char ch = text[i];
    if (ch == '\\' && i + 1 < len) {
      char escaped = text[++i];
      char lit[3] = {'\\', escaped, '\0'};

      switch (escaped) {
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
        if (isalnum((unsigned char)escaped)) {
          return -1; /* \b, \x41, A, \1, ... */
        }

        if (!strchr(".[]()*+?{}|^$\\", escaped)) {
          lit[0] = escaped; /* \/ \- \: ...: the character itself */
          lit[1] = '\0';
        }

        PUT(lit);
      }
    }

    else if (ch == '[') {
      /* a class: its escapes said as members, - and ] where POSIX wants
       * them (] first, - last) */
      char set[512];
      size_t set_len = 0;
      int neg = 0;
      int close = 0;
      int dash = 0;

      i++;
      if (i < len && text[i] == '^') {
        neg = 1;
        i++;
      }

      for (; i < len && text[i] != ']'; i++) {
        const char *add = NULL;
        char one[2] = {text[i], '\0'};

        if (text[i] == '\\' && i + 1 < len) {
          char escaped = text[++i];
          one[0] = escaped;
          add = escaped == 'd'   ? "0-9"
                : escaped == 'w' ? "A-Za-z0-9_"
                : escaped == 's' ? "[:space:]"
                : escaped == 't' ? "\t"
                : escaped == 'n' ? "\n"
                                 : NULL;

          if (!add && isalnum((unsigned char)escaped)) {
            return -1;
          }

          if (!add && escaped == ']') {
            close = 1;
            continue;
          }

          if (!add && escaped == '-') {
            dash = 1;
            continue;
          }
        }

        else if (text[i] == '[' && i + 1 < len && text[i + 1] == ':') {
          return -1; /* not JavaScript's */
        }

        if (!add) {
          add = one;
        }

        size_t arg_len = strlen(add);
        if (set_len + arg_len + 4 >= sizeof set) {
          return -1;
        }

        memcpy(set + set_len, add, arg_len);
        set_len += arg_len;
      }

      if (i >= len || (set_len == 0 && !close && !dash)) {
        return -1; /* not closed; [] (never matches) */
      }

      set[set_len] = '\0';
      PUT(neg ? "[^" : "[");
      PUT(close ? "]" : "");
      PUT(set);
      PUT(dash ? "-" : "");
      PUT("]");
    }

    else if (ch == '(' && i + 1 < len && text[i + 1] == '?') {
      if (i + 2 < len && text[i + 2] == ':') {
        PUT("(");
        i += 2;
      }

      else {
        return -1; /* a lookaround, a named group */
      }
    }

    else if (ch == '?' && i > 0 && strchr("*+?}", text[i - 1]) &&
             !(i > 1 && text[i - 2] == '\\')) {
      /* lazy: the same matches, only shorter -- nothing to say */
    }

    else {
      char one[2] = {ch, '\0'};
      PUT(one);
    }
  }

  out[off] = '\0';
  return 0;
#undef PUT
}

/* past a quantifier at text[i] (and a lazy ? after it): the index after */
static size_t quantifier(const char *text, size_t len, size_t i) {
  if (i < len && strchr("*+?", text[i])) {
    i++;
  }

  else if (i < len && text[i] == '{') {
    while (i < len && text[i] != '}') {
      i++;
    }

    i += i < len;
  }

  else {
    return i;
  }

  return i + (i < len && text[i] == '?');
}

/* the longest run of characters a JavaScript regex (`text`, `len` bytes) can't
 * match without -- outside its groups and classes, not optional -- into
 * out (lower case unless case): its length, 0 none (an alternation at
 * the top) */
static size_t regex_literal(const char *text, size_t len, int matchcase,
                            char *out, size_t cap) {
  char run[256];
  size_t run_len = 0;
  size_t best = 0;

  for (size_t i = 0; i <= len;) {
    int ch = -1;
    if (i < len && text[i] == '|') {
      return 0;
    }

    if (i < len && text[i] == '\\' && i + 1 < len &&
        !isalnum((unsigned char)text[i + 1])) {
      ch = (unsigned char)text[i + 1];
      i += 2;
    }

    else if (i < len && !strchr("\\()[].^$*+?{}", text[i])) {
      ch = (unsigned char)text[i];
      i++;
    }

    else if (i < len && (text[i] == '(' || text[i] == '[')) {
      /* a group or a class: past it (its insides not said here) */
      int depth = 0;
      int cls = text[i] == '[';

      for (; i < len; i++) {
        if (text[i] == '\\') {
          i++;
        }

        else if (cls ? text[i] == ']' : text[i] == ')' && --depth == 0) {
          break;
        }

        else if (!cls && text[i] == '(') {
          depth++;
        }

        else if (!cls && text[i] == '[') {
          for (i++; i < len && text[i] != ']'; i++) {
            i += text[i] == '\\';
          }
        }
      }

      i = quantifier(text, len, i + 1);
    }

    else if (i < len) {
      /* ., an anchor, \d and the like */
      i = quantifier(text, len, i + (text[i] == '\\' ? 2 : 1));
    }

    /* a character a quantifier follows: ?, * and {0 make it optional;
     * the run ends after it either way */
    int is_repeat = ch >= 0 && i < len && strchr("*+?{", text[i]);
    int optional =
        is_repeat && (text[i] != '+' &&
                      (text[i] != '{' || (i + 1 < len && text[i + 1] == '0')));

    if (ch >= 0 && !optional && run_len < sizeof run) {
      run[run_len++] = matchcase ? (char)ch : (char)tolower(ch);
    }

    if (ch < 0 || is_repeat) {
      i = is_repeat ? quantifier(text, len, i) : i + (i == len);
      if (run_len > best && run_len < cap) {
        memcpy(out, run, run_len);
        best = run_len;
      }

      run_len = 0;
    }
  }

  out[best] = '\0';
  return best;
}

typedef enum { TAKEN, COMMENT, COSMETIC, SKIPPED, BADFILTER } KIND;

/* the pattern (p, pn bytes: no @@, no options) a host's own -- ||host^
 * or ||host and nothing more -- for the document too */
static int own_host(const FILTER_RULE *rule) {
  if (!rule->host || FILTER_RE(rule)) {
    return 0;
  }

  size_t i = strspn(rule->pat, "abcdefghijklmnopqrstuvwxyz0123456789.-_");
  return i && (!rule->pat[i] || !strcmp(rule->pat + i, "^"));
}

/* the rule's text without its $badfilter (`text`, `len` bytes: the line), into
 * out: 0, or -1 */
static int unbad(const char *text, size_t len, char *out, size_t cap) {
  if (len >= cap) {
    return -1;
  }

  memcpy(out, text, len);
  out[len] = '\0';
  char *found = strrchr(out, '$');

  for (char *out_at = found; out_at && *out_at;) {
    char *end = out_at + 1 + strcspn(out_at + 1, ",");
    if ((size_t)(end - out_at - 1) == 9 &&
        !strncasecmp(out_at + 1, "badfilter", 9)) {
      /* $badfilter alone: the $ goes; ,badfilter / $badfilter,: one
       * comma does */
      if (*out_at == '$' && !*end) {
        *out_at = '\0';
      }

      else if (*out_at == '$') {
        memmove(out_at + 1, end + 1, strlen(end + 1) + 1);
      }

      else {
        memmove(out_at, end, strlen(end) + 1);
      }

      return 0;
    }

    out_at = *end ? end : NULL;
  }

  return -1;
}

/* one line (`len` bytes, trimmed) as a rule into `rule`, what few have into
 * `more` */
static KIND parse_into(CTUI_WM_FILTER *filter, const char *text, size_t len,
                       FILTER_RULE *rule, FILTER_MORE *more, char *bad,
                       size_t badcap) {
  if (len == 0 || text[0] == '!' || text[0] == '[') {
    return COMMENT;
  }

  /* a hosts file's line: "0.0.0.0 host" (its own comments: #) */
  if (text[0] == '#' &&
      (len < 2 || (text[1] != '#' &&
                   !(len > 2 && strchr("@?$%", text[1]) &&
                     (text[2] == '#' || text[2] == '?' || text[2] == '$'))))) {
    return COMMENT;
  }

  for (size_t i = 0; i + 1 < len; i++) {
    if (text[i] == '#' &&
        (text[i + 1] == '#' ||
         (i + 2 < len && strchr("@?$%", text[i + 1]) && text[i + 2] == '#'))) {
      return COSMETIC;
    }
  }

  const char *cur = text;
  size_t part_len = len;
  char hostbuf[512];

  if ((len > 8 && !strncmp(text, "0.0.0.0 ", 8)) ||
      (len > 10 && !strncmp(text, "127.0.0.1 ", 10))) {
    const char *h = memchr(text, ' ', len);
    while (h < text + len && (*h == ' ' || *h == '\t')) {
      h++;
    }

    size_t head_len = (size_t)(text + len - h);
    while (head_len && (h[head_len - 1] == ' ' || h[head_len - 1] == '\t')) {
      head_len--;
    }

    for (size_t i = 0; i < head_len; i++) {
      if (!host_char(h[i])) {
        return SKIPPED;
      }
    }

    if (!head_len || !memchr(h, '.', head_len) ||
        head_len + 3 >= sizeof hostbuf) {
      return COMMENT; /* "0.0.0.0 localhost" and the like */
    }

    snprintf(hostbuf, sizeof hostbuf, "||%.*s^", (int)head_len, h);
    cur = hostbuf;
    part_len = strlen(hostbuf);
  }

  if (part_len >= 2 && cur[0] == '@' && cur[1] == '@') {
    rule->exception = 1;
    cur += 2;
    part_len -= 2;
  }

  /* the options: after the last $ -- a regex's after its closing /, as
   * one may end in $ */
  const char *dollar = NULL;
  int regex = 0;

  for (size_t i = part_len; i-- > 0;) {
    if (cur[i] == '$' && (cur[0] != '/' || (i >= 2 && cur[i - 1] == '/'))) {
      dollar = cur + i;
      break;
    }
  }

  size_t body = dollar ? (size_t)(dollar - cur) : part_len;
  regex = body >= 2 && cur[0] == '/' && cur[body - 1] == '/';

  if (!regex && part_len && cur[0] == '/' && !dollar) {
    /* /path/x$script: the last $ after all */
    for (size_t i = part_len; i-- > 0;) {
      if (cur[i] == '$') {
        dollar = cur + i;
        body = i;
        break;
      }
    }
  }

  int types = 0;
  int badf = 0;
  int exception = rule->exception;

  /* options that don't read: an earlier $ may start them ($removeparam=
   * /x$/ holds one) */
  while (dollar &&
         options(filter, rule, more, dollar + 1,
                 (size_t)(cur + part_len - dollar - 1), &types, &badf) != 0) {
    const char *earlier = NULL;
    for (const char *query = dollar; !regex && query-- > cur;) {
      if (*query == '$') {
        earlier = query;
        break;
      }
    }

    if (!earlier) {
      return SKIPPED;
    }

    memset(rule, 0, sizeof *rule);
    memset(more, 0, sizeof *more);
    rule->exception = (unsigned)exception;
    types = badf = 0;
    dollar = earlier;
    body = (size_t)(dollar - cur);
    regex = body >= 2 && cur[0] == '/' && cur[body - 1] == '/';
  }

  if (!dollar) {
    options(filter, rule, more, "", 0, &types, &badf);
  }

  part_len = body;
  if (badf) {
    return unbad(text, len, bad, badcap) == 0 ? BADFILTER : SKIPPED;
  }

  if (rule->table == FILTER_REMOVEPARAM && more->arg && more->arg[0] == '/') {
    /* $removeparam=/regex/i: on each "name=value" */
    const char *end = strrchr(more->arg, '/');
    char ere[4096];

    if (end == more->arg ||
        js_regex(more->arg + 1, (size_t)(end - more->arg - 1), ere,
                 sizeof ere) != 0 ||
        !(more->argre = malloc(sizeof *more->argre))) {
      return SKIPPED;
    }

    if (regcomp(more->argre, ere,
                REG_EXTENDED | REG_NOSUB |
                    (strchr(end, 'i') ? REG_ICASE : 0))) {
      free(more->argre);
      more->argre = NULL;
      return SKIPPED;
    }
  }

  if (regex) {
    char ere[4096];
    if (js_regex(cur + 1, part_len - 2, ere, sizeof ere) != 0 ||
        !(more->re = malloc(sizeof *more->re))) {
      return SKIPPED;
    }

    if (regcomp(more->re, ere,
                REG_EXTENDED | REG_NOSUB | (rule->matchcase ? 0 : REG_ICASE))) {
      free(more->re);
      more->re = NULL;
      return SKIPPED;
    }

    /* pat: what the address must hold (looked for before the regex is
     * run; its tokens index it) */
    char lit[256];
    size_t line_len =
        regex_literal(cur + 1, part_len - 2, rule->matchcase, lit, sizeof lit);

    if (!(rule->text = ctui_wm_filter_keep(filter, text, len)) ||
        !(rule->pat = ctui_wm_filter_keep(filter, lit, line_len))) {
      regex_free(more->re);
      more->re = NULL;
      return SKIPPED;
    }

    return TAKEN;
  }

  /* a plain host: the host and those under it */
  int plain = part_len > 0 && memchr(cur, '.', part_len) != NULL;
  for (size_t i = 0; plain && i < part_len; i++) {
    plain = host_char(cur[i]);
  }

  if (part_len >= 2 && cur[0] == '|' && cur[1] == '|') {
    rule->host = 1;
    cur += 2;
    part_len -= 2;
  }

  else if (part_len >= 1 && cur[0] == '|') {
    rule->start = 1;
    cur++;
    part_len--;
  }

  else if (plain) {
    rule->host = 1;
  }

  if (part_len >= 1 && cur[part_len - 1] == '|') {
    rule->end = 1;
    part_len--;
  }

  /* everything (nothing, or only stars): only when it's narrowed */
  size_t stars = 0;
  while (stars < part_len && cur[stars] == '*') {
    stars++;
  }

  if (stars == part_len && !more->domains && !more->to && !types &&
      rule->table != FILTER_REMOVEPARAM && !rule->hide) {
    return SKIPPED;
  }

  char pat[4096];
  if (part_len + 2 > sizeof pat) {
    return SKIPPED;
  }

  for (size_t i = 0; i < part_len; i++) {
    pat[i] = rule->matchcase ? cur[i] : (char)tolower((unsigned char)cur[i]);
  }

  /* example.org: up to its end ("example.org.evil" isn't it) */
  if (plain && rule->host && part_len && pat[part_len - 1] != '^') {
    pat[part_len++] = '^';
  }

  /* the pattern as the text ends (||host^, /path/x): the text's bytes */
  if (!(rule->text = ctui_wm_filter_keep(filter, text, len)) ||
      !(rule->pat = part_len <= len &&
                            !memcmp(rule->text + len - part_len, pat, part_len)
                        ? rule->text + len - part_len
                        : ctui_wm_filter_keep(filter, pat, part_len))) {
    return SKIPPED;
  }

  if (!types && rule->table == FILTER_BLOCK && own_host(rule)) {
    rule->types |= CTUI_WM_FILTER_DOCUMENT;
  }

  return TAKEN;
}

/* one line (`len` bytes, trimmed) as a rule into `rule` (bad: a $badfilter's
 * rule, BADFILTER) */
static KIND parse(CTUI_WM_FILTER *filter, const char *text, size_t len,
                  FILTER_RULE *rule, char *bad, size_t badcap) {
  FILTER_MORE filter_more = {0};
  memset(rule, 0, sizeof *rule);
  KIND kind = parse_into(filter, text, len, rule, &filter_more, bad, badcap);

  if (kind == TAKEN &&
      (filter_more.domains || filter_more.to || filter_more.arg ||
       filter_more.re || filter_more.argre)) {
    if (!(rule->more =
              hold(filter, sizeof filter_more, _Alignof(FILTER_MORE)))) {
      regex_free(filter_more.re);
      regex_free(filter_more.argre);
      return SKIPPED;
    }

    *rule->more = filter_more;
  }

  else {
    regex_free(filter_more.argre);
  }

  return kind;
}

/* rule `text` named by a $badfilter */
static int badfiltered(const CTUI_WM_FILTER *filter, const char *text) {
  for (int i = 0; i < filter->nbad; i++) {
    if (!strcmp(filter->bad[i], text)) {
      return 1;
    }
  }

  return 0;
}

/* --- uBlock Origin's !#if: what this browser is --- */

/* one of an !#if's operands (`text_at` at it): its value, *text_at past it.
 * Nothing here is one of the environments or capabilities named (env_mobile,
 * env_firefox, cap_html_filtering, ext_ubol, ...): all false */
static int if_or(const char **text_at, const char *end, int depth);

static int if_one(const char **text_at, const char *end, int depth) {
  while (*text_at < end && isspace((unsigned char)**text_at)) {
    (*text_at)++;
  }

  if (*text_at < end && **text_at == '!') {
    (*text_at)++;
    return !if_one(text_at, end, depth);
  }

  if (*text_at < end && **text_at == '(' && depth < 8) {
    (*text_at)++;
    int number = if_or(text_at, end, depth + 1);

    while (*text_at < end && isspace((unsigned char)**text_at)) {
      (*text_at)++;
    }

    *text_at += *text_at < end && **text_at == ')';
    return number;
  }

  while (*text_at < end &&
         (isalnum((unsigned char)**text_at) || **text_at == '_')) {
    (*text_at)++;
  }

  return 0;
}

static int if_and(const char **text_at, const char *end, int depth) {
  int number = if_one(text_at, end, depth);
  for (;;) {
    while (*text_at < end && isspace((unsigned char)**text_at)) {
      (*text_at)++;
    }

    if (*text_at + 1 < end && (*text_at)[0] == '&' && (*text_at)[1] == '&') {
      *text_at += 2;
      number = if_one(text_at, end, depth) && number;
    }

    else {
      return number;
    }
  }
}

static int if_or(const char **text_at, const char *end, int depth) {
  int number = if_and(text_at, end, depth);
  for (;;) {
    while (*text_at < end && isspace((unsigned char)**text_at)) {
      (*text_at)++;
    }

    if (*text_at + 1 < end && (*text_at)[0] == '|' && (*text_at)[1] == '|') {
      *text_at += 2;
      number = if_and(text_at, end, depth) || number;
    }

    else {
      return number;
    }
  }
}

int ctui_wm_filter_ifs_line(FILTER_IFS *ifs, const char *text, size_t len) {
  if (len < 3 || strncmp(text, "!#", 2)) {
    return 0;
  }

  int on = ctui_wm_filter_ifs_on(ifs);
  if (len >= 5 && !strncmp(text, "!#if ", 5)) {
    const char *x = text + 5;
    int number = if_or(&x, text + len, 0);

    if (ifs->depth < (int)sizeof ifs->live) {
      ifs->live[ifs->depth] = (unsigned char)(on && number);
      ifs->parent[ifs->depth] = (unsigned char)on;
    }

    ifs->depth++;
    return 1;
  }

  if (len >= 6 && !strncmp(text, "!#else", 6)) {
    int delta = ifs->depth - 1;
    if (delta >= 0 && delta < (int)sizeof ifs->live) {
      ifs->live[delta] =
          (unsigned char)(ifs->parent[delta] && !ifs->live[delta]);
    }

    return 1;
  }

  if (len >= 7 && !strncmp(text, "!#endif", 7)) {
    ifs->depth -= ifs->depth > 0;
    return 1;
  }

  return 0;
}

int ctui_wm_filter_ifs_on(const FILTER_IFS *ifs) {
  int delta = ifs->depth - 1;
  return delta < 0 || (delta < (int)sizeof ifs->live && ifs->live[delta]);
}

int ctui_wm_filter_add(CTUI_WM_FILTER *filter, const char *text, size_t len,
                       const char *source, CTUI_WM_FILTER_COUNTS *counts) {
  CTUI_WM_FILTER_COUNTS filter_counts = {0};
  char **grown =
      realloc(filter->sources, sizeof *grown * (size_t)(filter->nsources + 1));

  if (!grown) {
    return -1;
  }

  filter->sources = grown;
  if (!(grown[filter->nsources] = strdup(source ? source : "?"))) {
    return -1;
  }

  int src = filter->nsources++;
  int rc = 0;
  FILTER_IFS ifs = {0};

  for (size_t i = 0; i < len;) {
    size_t end = i;
    while (end < len && text[end] != '\n' && text[end] != '\r') {
      end++;
    }

    size_t line_from = i;
    size_t line_to = end;

    while (line_from < line_to && isspace((unsigned char)text[line_from])) {
      line_from++;
    }

    while (line_to > line_from && isspace((unsigned char)text[line_to - 1])) {
      line_to--;
    }

    i = end + 1;
    if (ctui_wm_filter_ifs_line(&ifs, text + line_from, line_to - line_from) ||
        !ctui_wm_filter_ifs_on(&ifs)) {
      continue; /* !#if's, and what a false one holds */
    }

    FILTER_RULE rule;
    char bad[4096];
    KIND kind = parse(filter, text + line_from, line_to - line_from, &rule, bad,
                      sizeof bad);

    if (kind == COSMETIC) {
      int h = ctui_wm_filter_hide_add(filter, text + line_from,
                                      line_to - line_from);
      if (h < 0) {
        rc = -1;
        break;
      }

      *(h ? &filter_counts.skipped : &filter_counts.cosmetic) += 1;
    }

    else if (kind == SKIPPED) {
      filter_counts.skipped++;
    }

    else if (kind == BADFILTER) {
      char **x = realloc(filter->bad, sizeof *x * (size_t)(filter->nbad + 1));
      if (!x || !(x[filter->nbad] = strdup(bad))) {
        filter->bad = x ? x : filter->bad;
        rc = -1;
        break;
      }

      filter->bad = x;
      filter->nbad++;

      for (int j = 0; j < filter->n; j++) {
        if (!strcmp(filter->rules[j].text, bad)) {
          filter->rules[j].off = 1;
        }
      }
    }

    else if (kind == TAKEN) {
      if (filter->n == filter->cap) {
        int cap = filter->cap ? filter->cap * 2 : 32;
        FILTER_RULE *x = realloc(filter->rules, sizeof *x * (size_t)cap);

        if (!x) {
          regex_free(FILTER_RE(&rule));
          regex_free(FILTER_ARGRE(&rule));
          rc = -1;
          break;
        }

        filter->rules = x;
        filter->cap = cap;
      }

      rule.source = src;
      rule.off = badfiltered(filter, rule.text);
      filter->rules[filter->n] = rule;

      if (ctui_wm_filter_index(filter, filter->n) != 0) {
        regex_free(FILTER_RE(&rule));
        regex_free(FILTER_ARGRE(&rule));
        rc = -1;
        break;
      }

      filter->n++;
      filter_counts.rules++;
    }
  }

  if (counts) {
    *counts = filter_counts;
  }

  return rc;
}

/* --- the app's --- */

#define LISTS_MAX CTUI_WM_FILTER_LISTS_MAX

/* path's bytes (malloc'd, NUL-terminated), NULL: none */
static char *slurp(const char *path, size_t *size) {
  FILE *file = path ? fopen(path, "rb") : NULL;
  if (!file) {
    return NULL;
  }

  char *buf = NULL;
  size_t len = 0;
  size_t cap = 0;

  for (;;) {
    if (len + 4096 + 1 > cap) {
      cap = cap ? cap * 2 : 8192;
      char *x = cap <= (64u << 20) ? realloc(buf, cap) : NULL;

      if (!x) {
        free(buf);
        fclose(file);
        return NULL;
      }

      buf = x;
    }

    size_t want = cap - len - 1;
    size_t got = fread(buf + len, 1, want, file);

    len += got;
    if (got < want) {
      break; /* its end (or an error: what came is kept) */
    }
  }

  fclose(file);
  buf[len] = '\0';
  *size = len;

  return buf;
}

/* a "! default: off" line (the user's word on the built-in list) */
static int default_line(const char *text, size_t len) {
  static const char MARK[] = "! default:";
  if (len < sizeof MARK - 1 || strncasecmp(text, MARK, sizeof MARK - 1)) {
    return 0;
  }

  text += sizeof MARK - 1;
  len -= sizeof MARK - 1;

  while (len && isspace((unsigned char)*text)) {
    text++;
    len--;
  }

  return len >= 3 && !strncasecmp(text, "off", 3)  ? -1
         : len >= 2 && !strncasecmp(text, "on", 2) ? 1
                                                   : 0;
}

/* the built-in list's word in text: 1 on, 0 off */
static int default_on(const char *text, size_t len) {
  int on = 1;
  for (size_t i = 0; i < len;) {
    size_t end = i;
    while (end < len && text[end] != '\n') {
      end++;
    }

    int default_state = default_line(text + i, end - i);
    on = default_state < 0 ? 0 : default_state > 0 ? 1 : on;
    i = end + 1;
  }

  return on;
}

int ctui_wm_filter_open(CTUI_WM_FILTER_APP *app, const char *path) {
  ctui_wm_filter_close(app);
  app->f = ctui_wm_filter_new();

  if (!app->f) {
    return -1;
  }

  size_t len = 0;
  char *text = slurp(path, &len);
  app->def = text ? default_on(text, len) : 1;
  int rc = 0;

  if (app->def) {
    rc |= ctui_wm_filter_add(app->f, CTUI_WM_FILTER_DEFAULT,
                             sizeof CTUI_WM_FILTER_DEFAULT - 1, "default",
                             &app->cdef);
  }

  /* the subscribed lists' kept copies, from the file's folder */
  char dir[4096];
  const char *found = path ? strrchr(path, '/') : NULL;
  CTUI_WM_FILTER_LIST *list = NULL;
  int nl = found && snprintf(dir, sizeof dir, "%.*s", (int)(found - path),
                             path) < (int)sizeof dir
               ? ctui_wm_filter_lists_read(dir, &list)
               : 0;

  for (int i = 0; i < nl; i++) {
    char kept[4096];
    size_t known_len = 0;
    ctui_wm_filter_list_path(dir, list[i].url, kept, sizeof kept);
    char *key = list[i].fetched ? slurp(kept, &known_len) : NULL;
    CTUI_WM_FILTER_COUNTS counts = {0};

    if (key) {
      rc |= ctui_wm_filter_add(app->f, key, known_len, list[i].title, &counts);
    }

    if (app->nlists < LISTS_MAX) {
      app->clists[app->nlists++] = counts;
    }

    free(key);
  }

  ctui_wm_filter_lists_free(list, nl);
  if (text) {
    rc |= ctui_wm_filter_add(app->f, text, len, "filters", &app->cuser);
  }

  free(text);
  return rc;
}

void ctui_wm_filter_close(CTUI_WM_FILTER_APP *app) {
  ctui_wm_filter_free(app->f);
  memset(app, 0, sizeof *app);
}

const CTUI_WM_FILTER *ctui_wm_filter_app(const CTUI_WM_FILTER_APP *app) {
  return app ? app->f : NULL;
}

int ctui_wm_filter_app_default(const CTUI_WM_FILTER_APP *app) {
  return app->f && app->def;
}

void ctui_wm_filter_app_counts(const CTUI_WM_FILTER_APP *app,
                               CTUI_WM_FILTER_COUNTS *def,
                               CTUI_WM_FILTER_COUNTS *user) {
  *def = app->cdef;
  *user = app->cuser;
}

int ctui_wm_filter_app_list(const CTUI_WM_FILTER_APP *app, int i,
                            CTUI_WM_FILTER_COUNTS *counts) {
  if (i < 0 || i >= app->nlists) {
    return -1;
  }

  *counts = app->clists[i];
  return 0;
}

/* path's folders made (its state folder and ctui-web's) */
static void folders(const char *path) {
  char file_path[4096];
  snprintf(file_path, sizeof file_path, "%s", path);

  for (char *text = file_path + 1; *text; text++) {
    if (*text == '/') {
      *text = '\0';
      if (mkdir(file_path, 0700) != 0 && errno != EEXIST) {
        return;
      }

      *text = '/';
    }
  }
}

/* the user's trust in site: its line in their file */
static void trust_line(const char *site, char *out, size_t cap) {
  snprintf(out, cap, "@@||%s^$document", site);
}

int ctui_wm_filter_trust_list(const char *path, int i, char *out, size_t cap) {
  size_t size = 0;
  char *text = slurp(path, &size);
  int found = 0;

  for (size_t at = 0; text && at < size && !found;) {
    size_t end = at;
    while (end < size && text[end] != '\n') {
      end++;
    }

    const char *line = text + at;
    size_t len = end - at;
    size_t tail = strlen("^$document");

    while (len && (line[len - 1] == '\r' || line[len - 1] == ' ')) {
      len--;
    }

    if (len > 4 + tail && !strncmp(line, "@@||", 4) &&
        !strncmp(line + len - tail, "^$document", tail) &&
        !memchr(line + 4, '^', len - 4 - tail) && len - 4 - tail < cap &&
        i-- == 0) {
      snprintf(out, cap, "%.*s", (int)(len - 4 - tail), line + 4);
      found = 1;
    }

    at = end + 1;
  }

  free(text);
  return found;
}

int ctui_wm_filter_trust(const char *path, const char *site, int on) {
  char line[300];
  trust_line(site, line, sizeof line);
  size_t len = 0;
  char *old = slurp(path, &len);
  int had = 0;

  for (size_t i = 0; old && i < len;) {
    size_t end = i;
    while (end < len && old[end] != '\n') {
      end++;
    }

    had |= end - i == strlen(line) && !strncmp(old + i, line, end - i);
    i = end + 1;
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
  FILE *file = fopen(tmp, "w");

  if (!file) {
    free(old);
    return -1;
  }

  for (size_t i = 0; old && i < len;) {
    size_t stop = i;
    while (stop < len && old[stop] != '\n') {
      stop++;
    }

    if (on || stop - i != strlen(line) || strncmp(old + i, line, stop - i)) {
      fwrite(old + i, 1, stop - i, file);
      fputc('\n', file);
    }

    i = stop + 1;
  }

  if (on) {
    fprintf(file, "%s\n", line);
  }

  free(old);
  int bad = ferror(file);

  bad |= fclose(file) != 0;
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
  size_t len = 0;
  char *old = slurp(path, &len);
  char tmp[4096];

  if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) {
    free(old);
    return -1;
  }

  folders(path);
  FILE *file = fopen(tmp, "w");

  if (!file) {
    free(old);
    return -1;
  }

  if (!old) {
    fputs(HEAD, file);
  }

  if (!on) {
    fputs("! default: off\n", file);
  }

  for (size_t i = 0; old && i < len;) {
    size_t end = i;
    while (end < len && old[end] != '\n') {
      end++;
    }

    if (!default_line(old + i, end - i)) {
      fwrite(old + i, 1, end - i, file);
      fputc('\n', file);
    }

    i = end + 1;
  }

  free(old);
  int bad = ferror(file);

  bad |= fclose(file) != 0;
  if (bad || rename(tmp, path) != 0) {
    remove(tmp);
    return -1;
  }

  return 0;
}
