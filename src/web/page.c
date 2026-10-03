/* strdup, strncasecmp are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "web/page.h"

#include "base/charset.h"
#include "base/json.h"
#include "web/cookies.h"
#include "web/url.h"

#include "ctui.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* the bytes of this many pages behind or ahead are kept; older ones are
 * fetched again (the cache usually answers) */
#define KEEP_BODIES 8
#define KEEP_BYTES (16u << 20)
#define TIMEOUT_MS 20000
#define MAX_PAGE (16u << 20)
/* linked style sheets: each at most, all kept at most, how many kept */
#define MAX_SHEET (4u << 20)
#define KEEP_SHEET_BYTES (12u << 20)
#define KEEP_SHEETS 64
#define SHEET_TIMEOUT_MS 10000
/* pictures: each at most (as it comes), all kept at most (decoded), how
 * many kept, how many of a page's are fetched */
#define MAX_PIC (8u << 20)
#define KEEP_PIC_BYTES (96u << 20)
#define KEEP_PICS 160
#define PICS_ASKED 200
#define PIC_TIMEOUT_MS 20000
/* an animation: its frames' size at most, how many, their bytes at most
 * (the animation cut there) */
#define ANIM_MAX 640
#define ANIM_FRAMES 200
#define ANIM_BYTES (32u << 20)

static void pic_frames_free(CTUI_WM_PAGE_PIC *c);

static long long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* --- the dev console's logs --- */

static void logs_clear(CTUI_WM_PAGE *p) {
  for (int i = 0; i < p->nreqs; i++) {
    free(p->reqs[i].url);
  }
  p->nreqs = p->nmsgs = 0;
}

/* a request started (job 0: failed at once) */
static void req_start(CTUI_WM_PAGE *p, char kind, const char *url,
                      unsigned job) {
  if (p->nreqs == CTUI_WM_PAGE_LOG_MAX) {
    free(p->reqs[0].url);
    memmove(p->reqs, p->reqs + 1, sizeof *p->reqs * (size_t)(p->nreqs - 1));
    p->nreqs--;
  }
  if (p->nreqs == p->capreqs) {
    int c = p->capreqs ? p->capreqs * 2 : 32;
    CTUI_WM_PAGE_REQ *g = realloc(p->reqs, sizeof *g * (size_t)c);
    if (!g) {
      return;
    }
    p->reqs = g;
    p->capreqs = c;
  }
  p->reqs[p->nreqs++] = (CTUI_WM_PAGE_REQ){.url = strdup(url),
                                           .job = job,
                                           .kind = kind,
                                           .t0 = now_ms(),
                                           .done = !job};
}

/* a request's answer (r before it's freed) */
static void req_done(CTUI_WM_PAGE *p, const CTUI_WM_FETCHED *r) {
  for (int i = p->nreqs - 1; i >= 0; i--) {
    CTUI_WM_PAGE_REQ *q = &p->reqs[i];
    if (q->job == r->id && !q->done) {
      q->job = 0;
      q->done = 1;
      q->status = r->status;
      q->from = r->from;
      q->len = r->body ? r->len : 0;
      q->ms = now_ms() - q->t0;
      snprintf(q->type, sizeof q->type, "%s", r->type);
      return;
    }
  }
}

void ctui_wm_page_msg(CTUI_WM_PAGE *p, int level, const char *fmt, ...) {
  char text[sizeof p->msgs->text];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(text, sizeof text, fmt, ap);
  va_end(ap);
  ctui_logf(level == CTUI_WM_PAGE_ERROR  ? E_WRN
            : level == CTUI_WM_PAGE_WARN ? E_INF
                                         : E_DBG,
            "[CTUI_WM:WEB] - %s\n", text);
  if (p->nmsgs == CTUI_WM_PAGE_LOG_MAX) {
    memmove(p->msgs, p->msgs + 1, sizeof *p->msgs * (size_t)(p->nmsgs - 1));
    p->nmsgs--;
  }
  if (p->nmsgs == p->capmsgs) {
    int c = p->capmsgs ? p->capmsgs * 2 : 32;
    CTUI_WM_PAGE_MSG *g = realloc(p->msgs, sizeof *g * (size_t)c);
    if (!g) {
      return;
    }
    p->msgs = g;
    p->capmsgs = c;
  }
  CTUI_WM_PAGE_MSG *m = &p->msgs[p->nmsgs++];
  m->level = level;
  memcpy(m->text, text, sizeof text);
}

static int is_web(const char *url) {
  return !strncasecmp(url, "https://", 8) || !strncasecmp(url, "http://", 7);
}

static int is_file(const char *url) { return !strncasecmp(url, "file:///", 8); }

int ctui_wm_page_may_fetch(const CTUI_WM_PAGE *p, const char *url) {
  if (is_web(url)) {
    return 1;
  }
  /* a local file only for a page of one's own: a file, the home page */
  const char *u = p->cur.url ? p->cur.url : p->want;
  return is_file(url) && u && (is_file(u) || !strncasecmp(u, "about:", 6));
}

int ctui_wm_page_may_load(CTUI_WM_PAGE *p, const char *url) {
  if (!ctui_wm_page_may_fetch(p, url)) {
    return 0;
  }
  if (p->may && !p->may(p->may_ctx, url)) {
    p->blocked += p->counting;
    return 0;
  }
  return 1;
}

/* the site a page's sheets and pictures are fetched for (cookies.h): the
 * page's party when the app gave it one (a frame's: its top page's),
 * else the shown page's own site; NULL (no cookies) when there's none */
static const char *sub_party(const CTUI_WM_PAGE *p, char *buf) {
  if (p->party[0]) {
    return p->party;
  }
  const char *u = p->cur.url ? p->cur.url : p->want;
  return u && ctui_wm_cookies_url_site(u, buf, 256) == 0 ? buf : NULL;
}

/* url's length without its fragment */
static size_t no_frag(const char *url) { return strcspn(url, "#"); }

static const char *frag_of(const char *url) {
  const char *h = strchr(url, '#');
  return h ? h + 1 : NULL;
}

/* the same document (fragments aside) */
static int same_doc(const char *a, const char *b) {
  if (!a || !b) {
    return 0;
  }
  size_t n = no_frag(a);
  return n == no_frag(b) && !strncmp(a, b, n);
}

static void stop_free(CTUI_WM_PAGE_STOP *s) {
  free(s->url);
  free(s->body);
  memset(s, 0, sizeof *s);
}

static void stack_clear(CTUI_WM_PAGE_STOP *st, int *n) {
  for (int i = 0; i < *n; i++) {
    stop_free(&st[i]);
  }
  *n = 0;
}

/* the view's question: a link as written followed before */
static int link_visited(void *ctx, const char *ref) {
  const CTUI_WM_PAGE *p = ctx;
  char url[4096];
  return p->visited && ctui_wm_page_resolve(p, ref, url, sizeof url) == 0 &&
         ctui_wm_visited_has(p->visited, url);
}

/* url (and the document it's in, when it has a fragment) visited */
static void visit(CTUI_WM_PAGE *p, const char *url) {
  if (!p->visited || !url) {
    return;
  }
  long long now = (long long)time(NULL);
  int fresh = ctui_wm_visited_add(p->visited, url, now) > 0;
  size_t n = no_frag(url);
  if (url[n]) {
    char doc[4096];
    snprintf(doc, sizeof doc, "%.*s", (int)n, url);
    fresh |= ctui_wm_visited_add(p->visited, doc, now) > 0;
  }
  if (fresh) {
    ctui_wm_markup_view_revisit(&p->view);
  }
}

void ctui_wm_page_init(CTUI_WM_PAGE *p, CTUI_WM_FETCH *fx) {
  memset(p, 0, sizeof *p);
  p->fx = fx;
  p->reader = 1;
  p->field = -1;
  p->view.sel = -1;
  p->view.visited = link_visited;
  p->view.visited_ctx = p;
}

void ctui_wm_page_free(CTUI_WM_PAGE *p) {
  ctui_wm_page_stop(p);
  ctui_wm_page_post_drop(p);
  for (int i = 0; i < p->nsheets; i++) {
    if (p->sheets[i].job) {
      ctui_wm_fetch_cancel(p->fx, p->sheets[i].job);
    }
    free(p->sheets[i].url);
    free(p->sheets[i].body);
  }
  free(p->sheets);
  p->sheets = NULL;
  p->nsheets = p->capsheets = 0;
  for (int i = 0; i < p->npics; i++) {
    if (p->pics[i].job) {
      ctui_wm_fetch_cancel(p->fx, p->pics[i].job);
    }
    free(p->pics[i].url);
    free(p->pics[i].rgba);
    pic_frames_free(&p->pics[i]);
  }
  free(p->pics);
  p->pics = NULL;
  p->npics = p->cappics = 0;
  logs_clear(p);
  free(p->reqs);
  free(p->msgs);
  p->reqs = NULL;
  p->msgs = NULL;
  p->capreqs = p->capmsgs = 0;
  ctui_wm_markup_view_free(&p->view);
  ctui_wm_markup_state_clear(&p->form);
  stop_free(&p->cur);
  stack_clear(p->back, &p->nback);
  stack_clear(p->fwd, &p->nfwd);
  free(p->back);
  free(p->fwd);
  p->back = p->fwd = NULL;
  p->capback = p->capfwd = 0;
}

void ctui_wm_page_clear(CTUI_WM_PAGE *p) {
  ctui_wm_page_stop(p);
  ctui_wm_page_post_drop(p);
  /* the app's own pictures are its document's (a mail's cid: parts): the
   * next one's may have the same names */
  for (int i = p->npics - 1; i >= 0; i--) {
    CTUI_WM_PAGE_PIC *c = &p->pics[i];
    if (!is_web(c->url) && strncasecmp(c->url, "data:", 5) && !c->job) {
      free(c->url);
      free(c->rgba);
      pic_frames_free(c);
      p->pics[i] = p->pics[--p->npics];
    }
  }
  logs_clear(p);
  ctui_wm_markup_view_set(&p->view, NULL);
  ctui_wm_markup_state_clear(&p->form);
  p->form_body = NULL;
  p->field = -1;
  stop_free(&p->cur);
  stack_clear(p->back, &p->nback);
  stack_clear(p->fwd, &p->nfwd);
  p->title[0] = p->base[0] = p->target[0] = p->err[0] = '\0';
  p->outside[0] = '\0';
  p->source = p->refreshes = p->blocked = 0;
}

/* the bodies kept past the newest few (either way) or the byte budget
 * dropped: those are fetched again */
static void trim(CTUI_WM_PAGE *p) {
  size_t bytes = p->cur.len;
  int kept = 0;
  int far = p->nback > p->nfwd ? p->nback : p->nfwd;
  for (int k = 0; k < 2 * far; k++) {
    /* nearest first, alternating behind and ahead */
    int behind = k % 2 == 0;
    int i = k / 2;
    CTUI_WM_PAGE_STOP *s =
        behind ? (i < p->nback ? &p->back[p->nback - 1 - i] : NULL)
               : (i < p->nfwd ? &p->fwd[p->nfwd - 1 - i] : NULL);
    if (!s || !s->body) {
      continue;
    }
    if (kept >= KEEP_BODIES || bytes + s->len > KEEP_BYTES) {
      free(s->body);
      s->body = NULL;
      s->len = 0;
    } else {
      kept++;
      bytes += s->len;
    }
  }
}

static int push(CTUI_WM_PAGE_STOP **st, int *n, int *cap,
                CTUI_WM_PAGE_STOP *s) {
  if (*n == *cap) {
    int c = *cap ? *cap * 2 : 16;
    CTUI_WM_PAGE_STOP *g = realloc(*st, (size_t)c * sizeof *g);
    if (!g) {
      return -1;
    }
    *st = g;
    *cap = c;
  }
  (*st)[(*n)++] = *s;
  memset(s, 0, sizeof *s);
  return 0;
}

/* the shown page, its place noted, moved into s (cur left empty) */
static void leave(CTUI_WM_PAGE *p, CTUI_WM_PAGE_STOP *s) {
  *s = p->cur;
  s->top = p->view.top;
  s->sel = p->view.sel;
  snprintf(s->title, sizeof s->title, "%s", p->title);
  memset(&p->cur, 0, sizeof p->cur);
}

/* --- showing --- */

static int type_is(const char *type, const char *what) {
  size_t n = strlen(what);
  return !strncasecmp(type, what, n) &&
         (type[n] == '\0' || type[n] == ';' || type[n] == ' ');
}

/* the body into UTF-8 (the type's charset, else what it says itself) */
static void utf8(const CTUI_WM_PAGE_STOP *s, CTUI_WM_BUF *u) {
  char cs[64] = "";
  if (!ctui_wm_charset_of_type(s->type, cs, sizeof cs)) {
    ctui_wm_charset_sniff(s->body, s->len < 4096 ? s->len : 4096, cs,
                          sizeof cs);
  }
  if (ctui_wm_charset_utf8(cs, s->body, s->len, u) != 0 || !u->s) {
    free(u->s);
    *u = (CTUI_WM_BUF){0};
    ctui_wm_buf_add(u, s->body, s->len);
  }
}

/* what the path ends in, lower case ("md"), "" if nothing */
static void ext_of(const char *url, char *out, size_t cap) {
  size_t n = strcspn(url, "?#");
  size_t dot = n;
  while (dot > 0 && url[dot - 1] != '.' && url[dot - 1] != '/') {
    dot--;
  }
  out[0] = '\0';
  if (dot == 0 || url[dot - 1] != '.' || n - dot >= cap) {
    return;
  }
  for (size_t i = 0; i < n - dot; i++) {
    char c = url[dot + i];
    out[i] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
  }
  out[n - dot] = '\0';
}

/* --- linked style sheets --- */

/* the sheets past the budget dropped, those the shown page didn't ask for
 * first (the oldest of them first); a running one stays */
static void sheets_trim(CTUI_WM_PAGE *p) {
  for (;;) {
    size_t bytes = 0;
    int victim = -1;
    for (int i = 0; i < p->nsheets; i++) {
      const CTUI_WM_PAGE_SHEET *h = &p->sheets[i];
      bytes += h->len;
      if (!h->job && h->used != p->shows &&
          (victim < 0 || h->used < p->sheets[victim].used)) {
        victim = i;
      }
    }
    if (victim < 0 ||
        (p->nsheets <= KEEP_SHEETS && bytes <= KEEP_SHEET_BYTES)) {
      return;
    }
    free(p->sheets[victim].url);
    free(p->sheets[victim].body);
    p->sheets[victim] = p->sheets[--p->nsheets];
  }
}

/* url's sheet kept, or a new one fetched (NULL: no memory, no fetch) */
static CTUI_WM_PAGE_SHEET *sheet_get(CTUI_WM_PAGE *p, const char *url) {
  for (int i = 0; i < p->nsheets; i++) {
    if (!strcmp(p->sheets[i].url, url)) {
      return &p->sheets[i];
    }
  }
  if (p->nsheets == p->capsheets) {
    int c = p->capsheets ? p->capsheets * 2 : 16;
    CTUI_WM_PAGE_SHEET *g = realloc(p->sheets, (size_t)c * sizeof *g);
    if (!g) {
      return NULL;
    }
    p->sheets = g;
    p->capsheets = c;
  }
  CTUI_WM_PAGE_SHEET h = {.url = strdup(url)};
  CTUI_WM_HTTP_REQ req = {
      .url = url, .timeout_ms = SHEET_TIMEOUT_MS, .max = MAX_SHEET};
  char party[256];
  if (!h.url ||
      !(h.job = ctui_wm_fetch_as(p->fx, &req, 1, sub_party(p, party), p))) {
    free(h.url);
    return NULL;
  }
  req_start(p, 's', url, h.job);
  p->sheets[p->nsheets] = h;
  return &p->sheets[p->nsheets++];
}

/* what the markup asks for a sheet by: the page shown and what it says */
typedef struct {
  CTUI_WM_PAGE *p;
  const CTUI_WM_MARKUP_PAGE *info;
} LINKED;

static const char *linked_get(void *ctx, const char *from, const char *href,
                              size_t *len, const char **where) {
  LINKED *l = ctx;
  CTUI_WM_PAGE *p = l->p;
  char base[4096], url[4096];
  /* an @import is relative to its sheet */
  if (from) {
    snprintf(base, sizeof base, "%s", from);
  } else if (!l->info->base[0] || ctui_wm_url_join(p->cur.url, l->info->base,
                                                   base, sizeof base) != 0) {
    snprintf(base, sizeof base, "%s", p->cur.url);
  }
  if (ctui_wm_url_join(base, href, url, sizeof url) != 0 ||
      !ctui_wm_page_may_load(p, url)) {
    return NULL;
  }
  url[no_frag(url)] = '\0';
  CTUI_WM_PAGE_SHEET *h = sheet_get(p, url);
  if (!h) {
    return NULL;
  }
  h->used = p->shows;
  *len = h->len;
  *where = h->url;
  return h->body;
}

/* a sheet the shown page asked for still coming */
static int sheets_waiting(const CTUI_WM_PAGE *p) {
  for (int i = 0; i < p->nsheets; i++) {
    if (p->sheets[i].job && p->sheets[i].used == p->shows) {
      return 1;
    }
  }
  return 0;
}

/* cur parsed by its type into the view; the place kept is where the view
 * starts (top < 0: its fragment, else the top). 1 if a meta refresh wants
 * another URL (in p->outside) */
/* the shown document's pictures (below) */
static int pics_ask(CTUI_WM_PAGE *p);
static void pics_trim(CTUI_WM_PAGE *p);

static int show(CTUI_WM_PAGE *p, int top, int sel) {
  CTUI_WM_PAGE_STOP *s = &p->cur;
  const char *type = s->type;
  p->shows++;
  p->sheets_came = 0;
  p->blocked = 0;
  p->counting = 1;
  p->shown_top = top;
  p->shown_sel = sel;
  char ext[8];
  ext_of(s->url, ext, sizeof ext);
  CTUI_WM_BUF u = {0};
  utf8(s, &u);
  CTUI_WM_MARKUP_PAGE info = {0};
  CTUI_WM_MARKUP *doc;
  int md = type_is(type, "text/markdown") || type_is(type, "text/x-markdown") ||
           (type_is(type, "text/plain") &&
            (!strcmp(ext, "md") || !strcmp(ext, "markdown")));
  int css = type_is(type, "text/css") ||
            (type_is(type, "text/plain") && !strcmp(ext, "css"));
  int html = !md && !css && !type_is(type, "text/plain") &&
             !type_is(type, "text/x-diff") && !type_is(type, "text/csv");
  if (p->source || css) {
    /* a stylesheet shown is its source */
    doc = ctui_wm_markup_source(u.s, u.len,
                                css    ? CTUI_WM_MARKUP_SOURCE_CSS
                                : html ? CTUI_WM_MARKUP_SOURCE_HTML
                                       : CTUI_WM_MARKUP_SOURCE_PLAIN);
  } else if (md) {
    doc = ctui_wm_markup_md(u.s, u.len);
  } else if (!html) {
    doc = ctui_wm_markup_text(u.s, u.len);
  } else {
    LINKED l = {.p = p, .info = &info};
    /* the app's own pages (about:) are shown whole: their forms are the
     * point */
    int reader = p->reader && strncasecmp(s->url, "about:", 6);
    if (p->form_body != s->body || p->form_reader != reader) {
      /* another document: its controls as it has them */
      ctui_wm_markup_state_clear(&p->form);
      p->form_body = s->body;
      p->form_reader = reader;
      p->field = -1;
    }
    doc = ctui_wm_markup_page_as(
        u.s, u.len, reader, &info,
        &(CTUI_WM_CSS_LINKED){.get = linked_get, .ctx = &l}, &p->form);
  }
  free(u.s);
  const CTUI_WM_MARKUP_IMAGE *im;
  int nim = doc && !p->iframes ? ctui_wm_markup_images(doc, &im) : 0;
  for (int i = 0; i < nim; i++) {
    /* iframes the app doesn't draw: their link lines */
    ctui_wm_markup_iframe_text(doc, i);
  }
  ctui_wm_markup_view_set(&p->view, doc);
  snprintf(p->title, sizeof p->title, "%s",
           info.title[0] ? info.title : s->url);
  snprintf(p->target, sizeof p->target, "%s", info.target);
  if (!info.base[0] ||
      ctui_wm_url_join(s->url, info.base, p->base, sizeof p->base) != 0) {
    snprintf(p->base, sizeof p->base, "%s", s->url);
  }
  const char *frag = frag_of(s->url);
  if (top >= 0) {
    ctui_wm_markup_view_place(&p->view, top, sel);
  } else if (frag && frag[0]) {
    ctui_wm_markup_view_anchor(&p->view, frag);
  }
  p->placed_top = p->view.top;
  p->placed_sel = p->view.sel;
  sheets_trim(p);
  pics_ask(p);
  pics_trim(p);
  p->counting = 0;
  if (info.refresh[0] && p->refreshes < 3 &&
      ctui_wm_url_join(p->base, info.refresh, p->outside, sizeof p->outside) ==
          0 &&
      !same_doc(p->outside, s->url)) {
    return 1;
  }
  return 0;
}

/* --- pictures --- */

/* the pictures past the budget dropped, those the shown page didn't ask
 * for first (the oldest of them first); a coming one stays */
static void pics_trim(CTUI_WM_PAGE *p) {
  for (;;) {
    size_t bytes = 0;
    int victim = -1;
    for (int i = 0; i < p->npics; i++) {
      const CTUI_WM_PAGE_PIC *c = &p->pics[i];
      bytes += c->rgba ? (size_t)c->w * (size_t)c->h * 4 * (1u + c->nmore) : 0;
      if (!c->job && c->used != p->shows &&
          (victim < 0 || c->used < p->pics[victim].used)) {
        victim = i;
      }
    }
    if (victim < 0 || (p->npics <= KEEP_PICS && bytes <= KEEP_PIC_BYTES)) {
      return;
    }
    free(p->pics[victim].url);
    free(p->pics[victim].rgba);
    pic_frames_free(&p->pics[victim]);
    p->pics[victim] = p->pics[--p->npics];
  }
}

static int b64(int c) {
  return c >= 'A' && c <= 'Z'   ? c - 'A'
         : c >= 'a' && c <= 'z' ? c - 'a' + 26
         : c >= '0' && c <= '9' ? c - '0' + 52
         : c == '+' || c == '-' ? 62
         : c == '/' || c == '_' ? 63
                                : -1;
}

static int hex(int c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}

/* a data: URI's bytes into out -- base64, or percent-encoded (an SVG's
 * text often is): 0, or -1 (none) */
static int data_uri(const char *u, CTUI_WM_BUF *out) {
  const char *comma = strchr(u, ',');
  if (!comma) {
    return -1;
  }
  if (comma - u < 12 || strncasecmp(comma - 7, ";base64", 7)) {
    for (const char *s = comma + 1; *s; s++) {
      int hi = s[0] == '%' ? hex((unsigned char)s[1]) : -1;
      int lo = hi >= 0 ? hex((unsigned char)s[2]) : -1;
      char ch = lo >= 0 ? (char)(hi << 4 | lo) : *s;
      s += lo >= 0 ? 2 : 0;
      ctui_wm_buf_add(out, &ch, 1);
    }
    return out->s ? 0 : -1;
  }
  unsigned acc = 0;
  int bits = 0;
  for (const char *s = comma + 1; *s && *s != '='; s++) {
    int v = b64((unsigned char)*s);
    if (v < 0) {
      continue; /* blanks, %0A */
    }
    acc = acc << 6 | (unsigned)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      char ch = (char)(acc >> bits & 0xff);
      ctui_wm_buf_add(out, &ch, 1);
    }
  }
  return out->s ? 0 : -1;
}

/* whether body is an SVG's text: what comes before its <svg> is an XML
 * declaration, comments, a doctype, blanks -- not an HTML page */
static int svg_like(const char *b, size_t n) {
  size_t i = n >= 3 && !memcmp(b, "\xef\xbb\xbf", 3) ? 3 : 0;
  n = n > 4096 ? 4096 : n;
  while (i < n) {
    if (b[i] == ' ' || b[i] == '\t' || b[i] == '\n' || b[i] == '\r') {
      i++;
      continue;
    }
    if (b[i] != '<' || i + 4 >= n) {
      return 0;
    }
    if (!memcmp(b + i, "<svg", 4)) {
      char c = b[i + 4];
      return c == ' ' || c == '>' || c == '\t' || c == '\n' || c == '\r';
    }
    if (b[i + 1] != '?' && b[i + 1] != '!') {
      return 0; /* another element first: <html> */
    }
    if (!strncasecmp(b + i, "<!doctype html", 14)) {
      return 0;
    }
    /* past the comment's "-->", the declaration's '>' */
    const char *end = NULL;
    if (!memcmp(b + i, "<!--", 4)) {
      for (size_t k = i + 4; k + 2 < n && !end; k++) {
        end = memcmp(b + k, "-->", 3) ? NULL : b + k + 2;
      }
    } else {
      end = memchr(b + i, '>', n - i);
    }
    if (!end) {
      return 0;
    }
    i = (size_t)(end - b) + 1;
  }
  return 0;
}

/* c's frames after its first freed */
static void pic_frames_free(CTUI_WM_PAGE_PIC *c) {
  for (int i = 0; i < c->nmore; i++) {
    free(c->more[i].rgba);
  }
  free(c->more);
  c->more = NULL;
  c->nmore = 0;
}

/* body (len bytes) decoded into c, or c failed */
static void pic_decode(CTUI_WM_PAGE *p, CTUI_WM_PAGE_PIC *c, const char *body,
                       size_t len) {
  char err[256];
  const CTUI_WM_IMAGE_OPS *ops = p->img;
  if (svg_like(body, len) && !(ops = p->svg ? p->svg() : NULL)) {
    c->failed = 1;
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN,
                     "picture %.200s: an SVG, no decoder for it", c->url);
    return;
  }
  /* an animation: its frames, smaller (a still GIF decoded as one) */
  int kind = ops->kind ? ops->kind(body, len) : 0;
  CTUI_WM_IMAGE_FRAME *fr = NULL;
  int n = 0;
  if (ops->frames && (kind == 'g' || kind == 'w') &&
      ops->frames(body, len, ANIM_MAX, ANIM_FRAMES, ANIM_BYTES, &fr, &n, &c->w,
                  &c->h, &c->nw, &c->nh, err, sizeof err) == 0 &&
      n > 1) {
    c->rgba = fr[0].rgba;
    c->gap0 = fr[0].gap_ms;
    c->nmore = n - 1;
    c->more = malloc((size_t)c->nmore * sizeof *c->more);
    if (c->more) {
      memcpy(c->more, fr + 1, (size_t)c->nmore * sizeof *c->more);
    } else {
      for (int i = 1; i < n; i++) {
        free(fr[i].rgba);
      }
      c->nmore = 0;
    }
    free(fr);
    return;
  }
  for (int i = 0; i < n; i++) {
    free(fr[i].rgba);
  }
  free(fr);
  if (ops->decode(body, len, CTUI_WM_PAGE_PIC_MAX, &c->rgba, &c->w, &c->h,
                  &c->nw, &c->nh, err, sizeof err) != 0) {
    c->rgba = NULL;
    c->failed = 1;
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN, "picture %.200s: %s", c->url, err);
  }
}

/* url's picture kept, or a new one (decoded at once from a data: URI or
 * the app's own bytes, else fetched); NULL: no memory, or the app said
 * no (not kept: asked again once it may say yes) */
static CTUI_WM_PAGE_PIC *pic_get(CTUI_WM_PAGE *p, const char *url) {
  for (int i = 0; i < p->npics; i++) {
    if (!strcmp(p->pics[i].url, url)) {
      return &p->pics[i];
    }
  }
  const char *own = NULL;
  size_t olen = 0;
  int is_own = strncasecmp(url, "data:", 5) && p->bytes &&
               p->bytes(p->bytes_ctx, url, &own, &olen) == 0;
  if (!is_own && strncasecmp(url, "data:", 5) &&
      ctui_wm_page_may_fetch(p, url) && !ctui_wm_page_may_load(p, url)) {
    return NULL;
  }
  if (p->npics == p->cappics) {
    int n = p->cappics ? p->cappics * 2 : 16;
    CTUI_WM_PAGE_PIC *g = realloc(p->pics, (size_t)n * sizeof *g);
    if (!g) {
      return NULL;
    }
    p->pics = g;
    p->cappics = n;
  }
  CTUI_WM_PAGE_PIC c = {.url = strdup(url)};
  if (!c.url) {
    return NULL;
  }
  if (is_own) {
    pic_decode(p, &c, own, olen);
  } else if (!strncasecmp(url, "data:", 5)) {
    CTUI_WM_BUF b = {0};
    if (data_uri(url, &b) == 0) {
      pic_decode(p, &c, b.s, b.len);
    } else {
      c.failed = 1;
    }
    free(b.s);
  } else {
    CTUI_WM_HTTP_REQ req = {
        .url = url, .timeout_ms = PIC_TIMEOUT_MS, .max = MAX_PIC};
    char party[256];
    if (!ctui_wm_page_may_fetch(p, url) ||
        !(c.job = ctui_wm_fetch_as(p->fx, &req, 1, sub_party(p, party), p))) {
      c.failed = 1;
      ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN, "picture %.200s: not fetched",
                       url);
    } else {
      req_start(p, 'p', url, c.job);
    }
  }
  p->pics[p->npics] = c;
  return &p->pics[p->npics++];
}

/* the shown document's picture img: its URL into out (0), or -1 */
static int pic_url(const CTUI_WM_PAGE *p, int img, char *out, size_t cap) {
  const CTUI_WM_MARKUP_IMAGE *im;
  int n = p->view.doc ? ctui_wm_markup_images(p->view.doc, &im) : 0;
  if (img < 0 || img >= n || img >= PICS_ASKED || !im[img].src[0] ||
      im[img].iframe) {
    return -1; /* an iframe is a page, not a picture */
  }
  if (!strncasecmp(im[img].src, "data:", 5)) {
    return snprintf(out, cap, "%s", im[img].src) < (int)cap ? 0 : -1;
  }
  if (ctui_wm_page_resolve(p, im[img].src, out, cap) != 0) {
    return -1;
  }
  out[no_frag(out)] = '\0';
  return 0;
}

static const CTUI_WM_PAGE_PIC *pic_find(const CTUI_WM_PAGE *p,
                                        const char *url) {
  for (int i = 0; i < p->npics; i++) {
    if (!strcmp(p->pics[i].url, url)) {
      return &p->pics[i];
    }
  }
  return NULL;
}

const CTUI_WM_PAGE_PIC *ctui_wm_page_picture(const CTUI_WM_PAGE *p, int img) {
  /* a data: URI can be long: the room for one */
  static char url[1 << 16];
  if (!p->img || pic_url(p, img, url, sizeof url) != 0) {
    return NULL;
  }
  const CTUI_WM_PAGE_PIC *c = pic_find(p, url);
  return c && c->rgba ? c : NULL;
}

/* the shown document's pictures: those kept give it their sizes, the
 * rest are fetched. 1 if a size was given */
static int pics_ask(CTUI_WM_PAGE *p) {
  static char url[1 << 16];
  const CTUI_WM_MARKUP_IMAGE *im;
  int n = p->img && p->view.doc ? ctui_wm_markup_images(p->view.doc, &im) : 0;
  int sized = 0;
  for (int i = 0; i < n && i < PICS_ASKED; i++) {
    if (pic_url(p, i, url, sizeof url) != 0) {
      continue;
    }
    CTUI_WM_PAGE_PIC *c = pic_get(p, url);
    if (!c) {
      continue;
    }
    c->used = p->shows;
    if ((c->rgba && (im[i].nw != c->nw || im[i].nh != c->nh)) ||
        (c->failed && !im[i].failed)) {
      ctui_wm_markup_image_size(p->view.doc, i, c->rgba ? c->nw : 0,
                                c->rgba ? c->nh : 0);
      sized = 1;
    }
  }
  return sized;
}

/* a picture's fetch result: decoded and kept, the shown page laid out
 * again with its size. 1 if it was one */
static int pic_take(CTUI_WM_PAGE *p, CTUI_WM_FETCHED *r) {
  CTUI_WM_PAGE_PIC *c = NULL;
  for (int i = 0; r->id && i < p->npics && !c; i++) {
    c = p->pics[i].job == r->id ? &p->pics[i] : NULL;
  }
  if (!c) {
    return 0;
  }
  c->job = 0;
  req_done(p, r);
  if (r->status == 200 && r->body) {
    pic_decode(p, c, r->body, r->len);
  } else {
    c->failed = 1;
    char why[200];
    if (r->status) {
      snprintf(why, sizeof why, "HTTP %d", r->status);
    } else {
      snprintf(why, sizeof why, "%s", r->err[0] ? r->err : "failed");
    }
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN, "picture %.200s: %s", c->url, why);
  }
  ctui_wm_fetched_free(r);
  if (c->used == p->shows && pics_ask(p)) {
    ctui_wm_markup_view_relayout(&p->view);
  }
  pics_trim(p);
  return 1;
}

/* --- fetching --- */

static int fetch_doc(CTUI_WM_PAGE *p, const char *url, int push_cur, int cache,
                     const char *body, size_t len, const char *type);

/* url one of the app's own (p->local): shown now, as fetch_doc() would
 * once it came -- 0, or -1 (not the app's, no memory) */
static int local_doc(CTUI_WM_PAGE *p, const char *url, int push_cur,
                     int depth) {
  CTUI_WM_BUF html = {0};
  char to[4096];
  int r = p->local(p->local_ctx, url, &html, to, sizeof to);
  if (r == 1) {
    free(html.s);
    /* another address instead (a search sent from the home page) */
    return depth < 4 ? (is_web(to) || is_file(to)
                            ? fetch_doc(p, to, push_cur, 1, NULL, 0, NULL)
                            : local_doc(p, to, push_cur, depth + 1))
                     : -1;
  }
  char *u = r == 0 ? strdup(url) : NULL;
  if (!u) {
    free(html.s);
    return -1;
  }
  ctui_wm_page_stop(p);
  logs_clear(p);
  int top = p->cur.top, sel = p->cur.sel;
  if (push_cur && p->cur.url) {
    CTUI_WM_PAGE_STOP here;
    leave(p, &here);
    if (push(&p->back, &p->nback, &p->capback, &here) != 0) {
      stop_free(&here);
    }
    stack_clear(p->fwd, &p->nfwd);
    top = sel = -1;
  } else if (p->cur.body) {
    /* again (reload): where it is */
    top = p->view.top;
    sel = p->view.sel;
  }
  stop_free(&p->cur);
  p->cur.url = u;
  p->cur.body = html.s ? html.s : strdup("");
  p->cur.len = html.len;
  snprintf(p->cur.type, sizeof p->cur.type, "text/html; charset=utf-8");
  p->source = 0;
  p->err[0] = '\0';
  trim(p);
  show(p, top, sel);
  return 0;
}

/* url fetched as the page (sent by POST: a form's body and type), the
 * shown one going onto the back stack when it comes (push_cur) */
static int fetch_doc(CTUI_WM_PAGE *p, const char *url, int push_cur, int cache,
                     const char *body, size_t len, const char *type) {
  if (!is_web(url) && (!is_file(url) || body)) {
    return p->local && !body ? local_doc(p, url, push_cur, 0) : -1;
  }
  /* copied first: url may be the fetch being stopped's (reload's) */
  char *want = strdup(url);
  if (!want) {
    return -1;
  }
  ctui_wm_page_stop(p);
  /* the fragment is ours: the cache and the server see the document */
  char doc[4096];
  size_t n = no_frag(want);
  if (n >= sizeof doc) {
    free(want);
    return -1;
  }
  memcpy(doc, want, n);
  doc[n] = '\0';
  char api[4096];
  int from_src =
      p->src && p->src->resolve(p->src->ctx, doc, api, sizeof api) == 1;
  CTUI_WM_HTTP_REQ req = {
      .url = from_src ? api : doc, .timeout_ms = TIMEOUT_MS, .max = MAX_PAGE};
  if (body) {
    req.method = "POST";
    req.body = body;
    req.body_len = len;
    req.content_type = type;
    cache = 0;
  }
  p->job = ctui_wm_fetch_as(p->fx, &req, cache, p->party, p);
  if (!p->job) {
    free(want);
    return -1;
  }
  /* a document asked for: the console starts again */
  logs_clear(p);
  req_start(p, 'd', req.url, p->job);
  p->want = want;
  p->want_push = push_cur;
  p->want_src = from_src;
  p->err[0] = '\0';
  return 0;
}

static int fetch(CTUI_WM_PAGE *p, const char *url, int push_cur, int cache) {
  return fetch_doc(p, url, push_cur, cache, NULL, 0, NULL);
}

void ctui_wm_page_post_drop(CTUI_WM_PAGE *p) {
  free(p->post_url);
  free(p->post_body);
  p->post_url = p->post_body = NULL;
  p->post_len = 0;
}

int ctui_wm_page_post(CTUI_WM_PAGE *p) {
  if (!p->post_url) {
    return -1;
  }
  ctui_wm_page_msg(p, CTUI_WM_PAGE_INFO, "form sent by POST: %s (%zu bytes)",
                   p->post_url, p->post_len);
  int r =
      fetch_doc(p, p->post_url, 1, 0, p->post_body, p->post_len, p->post_type);
  ctui_wm_page_post_drop(p);
  return r;
}

void ctui_wm_page_stop(CTUI_WM_PAGE *p) {
  if (p->job) {
    ctui_wm_fetch_cancel(p->fx, p->job);
  }
  p->job = 0;
  free(p->want);
  p->want = NULL;
}

void ctui_wm_page_stop_all(CTUI_WM_PAGE *p) {
  ctui_wm_page_stop(p);
  /* those still coming are forgotten: asked for again next time */
  for (int i = p->nsheets - 1; i >= 0; i--) {
    if (p->sheets[i].job) {
      ctui_wm_fetch_cancel(p->fx, p->sheets[i].job);
      free(p->sheets[i].url);
      p->sheets[i] = p->sheets[--p->nsheets];
    }
  }
  for (int i = p->npics - 1; i >= 0; i--) {
    if (p->pics[i].job) {
      ctui_wm_fetch_cancel(p->fx, p->pics[i].job);
      free(p->pics[i].url);
      p->pics[i] = p->pics[--p->npics];
    }
  }
}

int ctui_wm_page_open(CTUI_WM_PAGE *p, const char *url) {
  if (p->cur.url && same_doc(url, p->cur.url) && frag_of(url) && !p->job) {
    /* a place in this page: history, no fetch */
    CTUI_WM_PAGE_STOP s = {0};
    char *u = strdup(url);
    if (!u) {
      return -1;
    }
    s.url = strdup(p->cur.url);
    s.top = p->view.top;
    s.sel = p->view.sel;
    if (!s.url || push(&p->back, &p->nback, &p->capback, &s) != 0) {
      free(s.url);
      free(u);
      return -1;
    }
    stack_clear(p->fwd, &p->nfwd);
    free(p->cur.url);
    p->cur.url = u;
    ctui_wm_markup_view_anchor(&p->view, frag_of(url));
    visit(p, url);
    return 0;
  }
  if (!is_web(url) && !is_file(url) && !p->local) {
    return -1;
  }
  p->refreshes = 0;
  p->source = 0; /* another page: itself, not its source */
  return fetch(p, url, 1, 1);
}

int ctui_wm_page_reload(CTUI_WM_PAGE *p) {
  /* the sheets come again too (through the cache, which asks the server
   * when they're stale) */
  int kept = 0;
  for (int i = 0; i < p->nsheets; i++) {
    if (p->sheets[i].job) {
      p->sheets[kept++] = p->sheets[i];
    } else {
      free(p->sheets[i].url);
      free(p->sheets[i].body);
    }
  }
  p->nsheets = kept;
  if (!p->cur.url) {
    return p->want ? fetch(p, p->want, p->want_push, 0) : -1;
  }
  char *url = strdup(p->cur.url);
  if (!url) {
    return -1;
  }
  int rc = fetch(p, url, 0, 0);
  free(url);
  return rc;
}

/* s (a stop from either stack) shown: its bytes if kept, else fetched */
static void go_to(CTUI_WM_PAGE *p, CTUI_WM_PAGE_STOP *s) {
  ctui_wm_page_stop(p);
  p->err[0] = '\0';
  p->source = 0;
  if (s->body || (p->cur.url && same_doc(s->url, p->cur.url) && p->cur.body)) {
    if (!s->body) {
      /* a place in the same page: its bytes are the shown ones */
      s->body = p->cur.body;
      s->len = p->cur.len;
      memcpy(s->type, p->cur.type, sizeof s->type);
      p->cur.body = NULL;
    }
    stop_free(&p->cur);
    p->cur = *s;
    memset(s, 0, sizeof *s);
    show(p, p->cur.top, p->cur.sel);
    return;
  }
  /* dropped: fetched again, the place put back when it comes */
  stop_free(&p->cur);
  p->cur = *s;
  memset(s, 0, sizeof *s);
  char *url = strdup(p->cur.url);
  if (url) {
    fetch(p, url, 0, 1);
    free(url);
  }
}

static int step(CTUI_WM_PAGE *p, CTUI_WM_PAGE_STOP *from, int *nfrom,
                CTUI_WM_PAGE_STOP **to, int *nto, int *capto) {
  if (*nfrom == 0) {
    return 0;
  }
  CTUI_WM_PAGE_STOP here;
  leave(p, &here);
  if (here.url && push(to, nto, capto, &here) != 0) {
    stop_free(&here);
  }
  CTUI_WM_PAGE_STOP s = from[--*nfrom];
  /* the same document on both sides: its bytes go along */
  if (!s.body && *nto && same_doc(s.url, (*to)[*nto - 1].url) &&
      (*to)[*nto - 1].body) {
    CTUI_WM_PAGE_STOP *t = &(*to)[*nto - 1];
    s.body = malloc(t->len ? t->len : 1);
    if (s.body) {
      memcpy(s.body, t->body, t->len);
      s.len = t->len;
      memcpy(s.type, t->type, sizeof s.type);
    }
  }
  go_to(p, &s);
  stop_free(&s);
  trim(p);
  return 1;
}

int ctui_wm_page_go(CTUI_WM_PAGE *p, int delta) {
  CTUI_WM_PAGE_STOP *from = delta < 0 ? p->back : p->fwd;
  int *nfrom = delta < 0 ? &p->nback : &p->nfwd;
  CTUI_WM_PAGE_STOP **to = delta < 0 ? &p->fwd : &p->back;
  int *nto = delta < 0 ? &p->nfwd : &p->nback;
  int *capto = delta < 0 ? &p->capfwd : &p->capback;
  int n = delta < 0 ? -delta : delta;
  if (n == 0 || n > *nfrom) {
    return 0;
  }
  /* those passed over go to the other side, nearest last (on top) */
  CTUI_WM_PAGE_STOP here;
  leave(p, &here);
  if (here.url && push(to, nto, capto, &here) != 0) {
    stop_free(&here);
  }
  for (int i = 1; i < n; i++) {
    CTUI_WM_PAGE_STOP s = from[--*nfrom];
    if (push(to, nto, capto, &s) != 0) {
      stop_free(&s);
    }
  }
  CTUI_WM_PAGE_STOP s = from[--*nfrom];
  go_to(p, &s);
  stop_free(&s);
  trim(p);
  return 1;
}

int ctui_wm_page_back(CTUI_WM_PAGE *p) {
  return step(p, p->back, &p->nback, &p->fwd, &p->nfwd, &p->capfwd);
}

int ctui_wm_page_forward(CTUI_WM_PAGE *p) {
  return step(p, p->fwd, &p->nfwd, &p->back, &p->nback, &p->capback);
}

int ctui_wm_page_show_html(CTUI_WM_PAGE *p, const char *url, const char *html) {
  return ctui_wm_page_show(p, url, html, strlen(html),
                           "text/html; charset=utf-8");
}

int ctui_wm_page_show(CTUI_WM_PAGE *p, const char *url, const char *body,
                      size_t len, const char *type) {
  char *u = strdup(url), *b = malloc(len + 1);
  if (b) {
    memcpy(b, body, len);
    b[len] = '\0';
  }
  if (!u || !b) {
    free(u);
    free(b);
    return -1;
  }
  ctui_wm_page_stop(p);
  if (p->cur.url) {
    CTUI_WM_PAGE_STOP here;
    leave(p, &here);
    if (push(&p->back, &p->nback, &p->capback, &here) != 0) {
      stop_free(&here);
    }
    stack_clear(p->fwd, &p->nfwd);
  }
  stop_free(&p->cur);
  p->cur.url = u;
  p->cur.body = b;
  p->cur.len = len;
  snprintf(p->cur.type, sizeof p->cur.type, "%s", type);
  p->source = 0;
  p->err[0] = '\0';
  trim(p);
  show(p, -1, -1);
  return 0;
}

void ctui_wm_page_set_source(CTUI_WM_PAGE *p, int on) {
  p->source = on != 0;
  if (p->cur.body) {
    show(p, -1, -1);
  }
}

void ctui_wm_page_set_reader(CTUI_WM_PAGE *p, int on) {
  p->reader = on != 0;
  if (p->cur.body) {
    show(p, -1, -1);
  }
}

int ctui_wm_page_loading(const CTUI_WM_PAGE *p, long long *got,
                         long long *total) {
  int n = 0;
  *got = *total = 0;
  for (int i = -1; i < p->nsheets + p->npics; i++) {
    unsigned id = i < 0 ? p->job
                  : i < p->nsheets
                      ? (p->sheets[i].used == p->shows ? p->sheets[i].job : 0)
                  : p->pics[i - p->nsheets].used == p->shows
                      ? p->pics[i - p->nsheets].job
                      : 0;
    long long g, t;
    n += id != 0;
    /* a result waiting to be taken has no progress, but is still awaited */
    if (id && ctui_wm_fetch_progress(p->fx, id, &g, &t)) {
      *got += g;
      *total += t > 0 ? t : g;
    }
  }
  return n;
}

/* a linked sheet's fetch result: kept, and the shown page parsed again
 * once the last one it waits for is here. 1 if it was one */
static int sheet_take(CTUI_WM_PAGE *p, CTUI_WM_FETCHED *r) {
  CTUI_WM_PAGE_SHEET *h = NULL;
  for (int i = 0; r->id && i < p->nsheets && !h; i++) {
    h = p->sheets[i].job == r->id ? &p->sheets[i] : NULL;
  }
  if (!h) {
    return 0;
  }
  h->job = 0;
  req_done(p, r);
  /* a missing sheet's error page isn't CSS */
  if (r->status == 200 && r->body && !type_is(r->type, "text/html")) {
    h->body = r->body;
    h->len = r->len;
    r->body = NULL;
  } else if (r->status == 200) {
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN,
                     "stylesheet %.200s: an HTML page, not CSS", h->url);
  } else if (r->status) {
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN, "stylesheet %.200s: HTTP %d", h->url,
                     r->status);
  } else {
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN, "stylesheet %.200s: %s", h->url,
                     r->err[0] ? r->err : "failed");
  }
  ctui_wm_fetched_free(r);
  if (h->used == p->shows && h->body) {
    p->sheets_came = 1;
  }
  if (p->sheets_came && !sheets_waiting(p) && p->cur.body) {
    /* where it was put, unless the reader has moved since */
    int moved = p->view.top != p->placed_top || p->view.sel != p->placed_sel;
    int refreshes = p->refreshes;
    show(p, moved ? p->view.top : p->shown_top,
         moved ? p->view.sel : p->shown_sel);
    p->refreshes = refreshes;
  }
  return 1;
}

int ctui_wm_page_take(CTUI_WM_PAGE *p, CTUI_WM_FETCHED *r) {
  if (sheet_take(p, r) || pic_take(p, r)) {
    return 1;
  }
  if (!p->job || r->id != p->job) {
    return 0;
  }
  p->job = 0;
  req_done(p, r);
  char *want = p->want;
  p->want = NULL;
  if (r->status != 200 || !r->body) {
    if (r->status) {
      snprintf(p->err, sizeof p->err, "%s: HTTP %d", want, r->status);
    } else {
      snprintf(p->err, sizeof p->err, "%s: %s", want,
               r->err[0] ? r->err : "failed");
    }
    ctui_wm_page_msg(p, CTUI_WM_PAGE_ERROR, "%s", p->err);
    ctui_wm_fetched_free(r);
    free(want);
    return 1;
  }
  if (p->want_src) {
    /* the app's page: made from what came, shown under the URL asked for */
    CTUI_WM_BUF html = {0};
    char doc[4096];
    snprintf(doc, sizeof doc, "%.*s", (int)no_frag(want), want);
    int rc = p->src->convert(p->src->ctx, doc, r->body, r->len, r->type, &html,
                             p->err, sizeof p->err);
    if (rc < 0 || (rc == 0 && !html.s)) {
      if (!p->err[0]) {
        snprintf(p->err, sizeof p->err, "%s: nothing to show", want);
      }
      free(html.s);
      ctui_wm_fetched_free(r);
      free(want);
      return 1;
    }
    if (rc == 0) {
      free(r->body);
      r->body = html.s;
      r->len = html.len;
      snprintf(r->type, sizeof r->type, "text/html; charset=utf-8");
    }
    free(r->url);
    r->url = NULL;
  }
  const char *type = r->type;
  if (type[0] && !type_is(type, "text/html") &&
      !type_is(type, "application/xhtml+xml") &&
      strncasecmp(type, "text/", 5)) {
    /* an image, a PDF, a feed: not ours to show */
    snprintf(p->err, sizeof p->err, "%.60s: not a page (o opens it)", type);
    snprintf(p->outside, sizeof p->outside, "%s", want);
    ctui_wm_fetched_free(r);
    free(want);
    return 1;
  }
  /* the URL shown: where redirects led, the fragment asked for kept */
  char url[4096];
  const char *frag = frag_of(want);
  if (r->url) {
    snprintf(url, sizeof url, "%.*s%s%s", (int)no_frag(r->url), r->url,
             frag ? "#" : "", frag ? frag : "");
  } else {
    snprintf(url, sizeof url, "%s", want);
  }
  int keep_place = !p->want_push && p->cur.url && same_doc(p->cur.url, url);
  int top = keep_place ? (p->cur.body ? p->view.top : p->cur.top) : -1;
  int sel = keep_place ? (p->cur.body ? p->view.sel : p->cur.sel) : -1;
  if (p->want_push && p->cur.url) {
    CTUI_WM_PAGE_STOP here;
    leave(p, &here);
    if (push(&p->back, &p->nback, &p->capback, &here) != 0) {
      stop_free(&here);
    }
    stack_clear(p->fwd, &p->nfwd);
  }
  visit(p, want);
  visit(p, url);
  stop_free(&p->cur);
  p->cur.url = strdup(url);
  p->cur.body = r->body;
  p->cur.len = r->len;
  snprintf(p->cur.type, sizeof p->cur.type, "%s", r->type);
  r->body = NULL;
  ctui_wm_fetched_free(r);
  free(want);
  if (!p->cur.url) {
    stop_free(&p->cur);
    snprintf(p->err, sizeof p->err, "out of memory");
    return 1;
  }
  trim(p);
  if (show(p, top, sel)) {
    /* moved by a meta refresh: that page instead, in this one's place */
    p->refreshes++;
    char next[sizeof p->outside];
    memcpy(next, p->outside, sizeof next);
    if (ctui_wm_page_may_fetch(p, next)) {
      fetch(p, next, 0, 1);
    }
  }
  return 1;
}

int ctui_wm_page_resolve(const CTUI_WM_PAGE *p, const char *ref, char *out,
                         size_t cap) {
  const char *base = p->base[0] ? p->base : p->cur.url;
  if (ref[0] == '#' && p->cur.url) {
    /* a fragment belongs to the page, whatever <base> says */
    base = p->cur.url;
  }
  if (!base) {
    return ctui_wm_url_has_scheme(ref) &&
                   snprintf(out, cap, "%s", ref) < (int)cap
               ? 0
               : -1;
  }
  return ctui_wm_url_join(base, ref, out, cap);
}

int ctui_wm_page_link(const CTUI_WM_PAGE *p, char *out, size_t cap) {
  const char *l = ctui_wm_markup_view_link(&p->view);
  if (l) {
    return ctui_wm_page_resolve(p, l, out, cap);
  }
  const char *u = p->cur.url ? p->cur.url : p->want;
  return u && snprintf(out, cap, "%s", u) < (int)cap ? 0 : -1;
}

int ctui_wm_page_follow(CTUI_WM_PAGE *p) {
  int what = ctui_wm_page_control(p, p->view.sel);
  if (what != CTUI_WM_PAGE_NONE) {
    return what;
  }
  const char *l = ctui_wm_markup_view_link(&p->view);
  const char *t = ctui_wm_markup_view_link_target(&p->view, p->view.sel);
  t = t ? t : p->target;
  /* a link aimed at another frame: the app's, if it takes it */
  if (l && p->aim && t[0] && strcasecmp(t, "_self") && l[0] != '#' &&
      ctui_wm_page_resolve(p, l, p->outside, sizeof p->outside) == 0 &&
      ctui_wm_page_may_fetch(p, p->outside) &&
      p->aim(p->aim_ctx, p->outside, t)) {
    return CTUI_WM_PAGE_DONE;
  }
  return ctui_wm_page_follow_url(p, l);
}

/* what a control did (CTUI_WM_MARKUP_DO_*) made the page's */
static int control_did(CTUI_WM_PAGE *p, int what, CTUI_WM_MARKUP_DID *did) {
  int r = CTUI_WM_PAGE_DONE;
  switch (what) {
  case CTUI_WM_MARKUP_DO_CHANGED:
    /* parsed again where it is: the same view, the same link selected */
    show(p, p->view.top, p->view.sel);
    break;
  case CTUI_WM_MARKUP_DO_TEXT:
    p->field = did->node;
    r = CTUI_WM_PAGE_FIELD;
    break;
  case CTUI_WM_MARKUP_DO_GET:
    ctui_wm_page_msg(p, CTUI_WM_PAGE_INFO, "form sent: %s", did->url.s);
    r = ctui_wm_page_follow_url(p, did->url.s);
    break;
  case CTUI_WM_MARKUP_DO_POST:
    /* the app's to send (or ask about first) */
    ctui_wm_page_post_drop(p);
    if (ctui_wm_page_resolve(p, did->url.s, p->outside, sizeof p->outside) !=
            0 ||
        !is_web(p->outside)) {
      ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN, "a form sent to %s: not sent",
                       did->url.s);
      break;
    }
    p->post_url = strdup(p->outside);
    p->post_body = did->body.s ? did->body.s : strdup("");
    did->body.s = NULL;
    p->post_len = did->body.len;
    snprintf(p->post_type, sizeof p->post_type, "%s", did->type);
    if (!p->post_url || !p->post_body) {
      ctui_wm_page_post_drop(p);
      break;
    }
    r = CTUI_WM_PAGE_POST;
    break;
  default: /* nothing; a select's menu is the app's to show */
    break;
  }
  free(did->url.s);
  free(did->body.s);
  return r;
}

int ctui_wm_page_control(CTUI_WM_PAGE *p, int link) {
  const CTUI_WM_MARKUP *m = p->view.doc;
  if (!m || ctui_wm_markup_control(m, link) < 0) {
    return CTUI_WM_PAGE_NONE;
  }
  CTUI_WM_MARKUP_DID did = {0};
  /* one that does nothing still isn't a link to follow: DONE */
  return control_did(p, ctui_wm_markup_control_do(m, link, &p->form, &did),
                     &did);
}

int ctui_wm_page_field_text(CTUI_WM_PAGE *p, const char *text) {
  const CTUI_WM_MARKUP *m = p->view.doc;
  if (!m || p->field < 0) {
    return CTUI_WM_PAGE_NONE;
  }
  CTUI_WM_MARKUP_DID did = {0};
  int what = ctui_wm_markup_control_text(m, p->field, text, &p->form, &did);
  p->field = -1;
  return control_did(p, what, &did);
}

int ctui_wm_page_pick(CTUI_WM_PAGE *p, int link, int item) {
  const CTUI_WM_MARKUP *m = p->view.doc;
  if (!m || ctui_wm_markup_control_pick(m, link, item, &p->form) !=
                CTUI_WM_MARKUP_DO_CHANGED) {
    return CTUI_WM_PAGE_NONE;
  }
  show(p, p->view.top, link);
  return CTUI_WM_PAGE_DONE;
}

int ctui_wm_page_follow_url(CTUI_WM_PAGE *p, const char *l) {
  if (!l) {
    return CTUI_WM_PAGE_NONE;
  }
  if (ctui_wm_page_resolve(p, l, p->outside, sizeof p->outside) != 0) {
    snprintf(p->outside, sizeof p->outside, "%s", l);
    return CTUI_WM_PAGE_OUTSIDE;
  }
  if (is_file(p->outside) && !ctui_wm_page_may_fetch(p, p->outside)) {
    /* a web page's link to a file here: not followed, as browsers don't */
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN, "a link to %.200s: not followed",
                     p->outside);
    return CTUI_WM_PAGE_OUTSIDE;
  }
  if (ctui_wm_page_open(p, p->outside) == 0) {
    return CTUI_WM_PAGE_DONE;
  }
  return CTUI_WM_PAGE_OUTSIDE;
}

static int is_backspace(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  return kp->type == CTUI_KEY_CHAR && (kp->ch == 0x7F || kp->ch == 0x08) &&
         !(kp->mods & CTUI_MOD_ALT);
}

int ctui_wm_page_key(CTUI_WM_PAGE *p, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int alt = (kp->mods & CTUI_MOD_ALT) != 0;
  if (is_backspace(kp) || (alt && kp->type == CTUI_KEY_LEFT)) {
    if (p->job && !p->cur.url) {
      ctui_wm_page_stop(p);
      return CTUI_WM_PAGE_START;
    }
    return ctui_wm_page_back(p) ? CTUI_WM_PAGE_DONE : CTUI_WM_PAGE_START;
  }
  if (alt && kp->type == CTUI_KEY_RIGHT) {
    ctui_wm_page_forward(p);
    return CTUI_WM_PAGE_DONE;
  }
  if (kp->type == CTUI_KEY_F5 ||
      (kp->type == CTUI_KEY_CHAR && (kp->mods & CTUI_MOD_CTRL) &&
       (kp->ch == 'r' || kp->ch == 'R' || kp->ch == 0x12))) {
    ctui_wm_page_reload(p);
    return CTUI_WM_PAGE_DONE;
  }
  long long got, total;
  if (kp->type == CTUI_KEY_ESC && ctui_wm_page_loading(p, &got, &total)) {
    ctui_wm_page_stop_all(p);
    return CTUI_WM_PAGE_DONE;
  }
  if (kp->type == CTUI_KEY_ENTER && !kp->mods) {
    return ctui_wm_page_follow(p);
  }
  if (alt || (kp->mods & CTUI_MOD_CTRL)) {
    return CTUI_WM_PAGE_NONE;
  }
  return ctui_wm_markup_view_key(&p->view, kp) ? CTUI_WM_PAGE_DONE
                                               : CTUI_WM_PAGE_NONE;
}

int ctui_wm_page_mouse(CTUI_WM_PAGE *p, const CTUI_WIDGET *self,
                       const CTUI_MOUSE_EVENT_DATA *m) {
  int r = ctui_wm_markup_view_mouse(&p->view, self, m);
  if (r == 2) {
    return ctui_wm_page_follow(p);
  }
  return r ? CTUI_WM_PAGE_DONE : CTUI_WM_PAGE_NONE;
}

/* --- the dev console's styles --- */

/* a sheet the shown page links to, if it's kept (none fetched) */
static const char *kept_get(void *ctx, const char *from, const char *href,
                            size_t *len, const char **where) {
  LINKED *l = ctx;
  CTUI_WM_PAGE *p = l->p;
  char base[4096], url[4096];
  if (from) {
    snprintf(base, sizeof base, "%s", from);
  } else {
    snprintf(base, sizeof base, "%s", p->base);
  }
  if (ctui_wm_url_join(base, href, url, sizeof url) != 0) {
    return NULL;
  }
  url[no_frag(url)] = '\0';
  for (int i = 0; i < p->nsheets; i++) {
    if (!strcmp(p->sheets[i].url, url) && p->sheets[i].body) {
      *len = p->sheets[i].len;
      *where = p->sheets[i].url;
      return p->sheets[i].body;
    }
  }
  return NULL;
}

int ctui_wm_page_explain(CTUI_WM_PAGE *p, int node, CTUI_WM_BUF *out) {
  const CTUI_WM_DOM *d = p->view.doc ? ctui_wm_markup_dom(p->view.doc) : NULL;
  if (!d) {
    return -1;
  }
  CTUI_WM_MARKUP_PAGE info = {0};
  LINKED l = {.p = p, .info = &info};
  CTUI_WM_CSS_LINKED linked = {.get = kept_get, .ctx = &l};
  CTUI_WM_CSS_MEDIA media = ctui_wm_markup_media();
  CTUI_WM_CSS_SHEET **sheets = NULL;
  int n = ctui_wm_css_page_sheets(d, &media, &linked, &sheets);
  if (n < 0) {
    return -1;
  }
  int rc = ctui_wm_css_explain(d, sheets, n, &media, node, out);
  ctui_wm_css_sheets_free(sheets, n);
  return rc;
}
