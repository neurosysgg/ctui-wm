/* a web page's pictures: fetched (data: URIs read), decoded through the
 * img / svg plugins, kept within a budget (page_internal.h) */
#define _POSIX_C_SOURCE 200809L

#include "web/page_internal.h"

#include "web/filter.h"
#include "json/buf.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* --- pictures --- */

/* the pictures past the budget dropped, those the shown page didn't ask
 * for first (the oldest of them first); a coming one stays */
void ctui_wm_page_pics_trim(CTUI_WM_PAGE *p) {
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
    ctui_wm_page_pic_frames_free(&p->pics[victim]);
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
static int data_uri(const char *u, CTUI_BUF *out) {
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
      ctui_buf_add(out, &ch, 1);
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
      ctui_buf_add(out, &ch, 1);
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
void ctui_wm_page_pic_frames_free(CTUI_WM_PAGE_PIC *c) {
  for (int i = 0; i < c->nmore; i++) {
    free(c->more[i].rgba);
  }
  free(c->more);
  c->more = NULL;
  c->nmore = 0;
}

/* a picture's decoding: what decodes it chosen on the page's thread, the
 * decoding itself on either (the fetcher's work thread for a big one),
 * its result then put in the picture */
typedef struct {
  const CTUI_WM_IMAGE_OPS *ops;
  int kind;   /* ops->kind()'s: 'g', 'w' an animation's maybe */
  char *body; /* owned */
  size_t len;
  /* the result: as CTUI_WM_PAGE_PIC's, or failed with why */
  unsigned char *rgba;
  int w, h, nw, nh, gap0, nmore;
  CTUI_WM_IMAGE_FRAME *more;
  int failed;
  char err[256];
} PIC_WORK;

/* pictures this many bytes or fewer decode at once (well under a ms: an
 * icon, a button), bigger ones on the fetcher's work thread */
#define PIC_AT_ONCE (32u << 10)

static void pic_work_free(void *arg) {
  PIC_WORK *d = arg;
  free(d->body);
  free(d->rgba);
  for (int i = 0; i < d->nmore; i++) {
    free(d->more[i].rgba);
  }
  free(d->more);
  free(d);
}

/* d decoded (any thread: the decoders are reentrant, d its own) */
static void pic_work_run(void *arg) {
  PIC_WORK *d = arg;
  const CTUI_WM_IMAGE_OPS *ops = d->ops;
  CTUI_WM_IMAGE_FRAME *fr = NULL;
  int n = 0;
  if (ops->frames && (d->kind == 'g' || d->kind == 'w') &&
      ops->frames(d->body, d->len, ANIM_MAX, ANIM_FRAMES, ANIM_BYTES, &fr, &n,
                  &d->w, &d->h, &d->nw, &d->nh, d->err, sizeof d->err) == 0 &&
      n > 1) {
    d->rgba = fr[0].rgba;
    d->gap0 = fr[0].gap_ms;
    d->more = malloc((size_t)(n - 1) * sizeof *d->more);
    if (d->more) {
      memcpy(d->more, fr + 1, (size_t)(n - 1) * sizeof *d->more);
      d->nmore = n - 1;
    } else {
      for (int i = 1; i < n; i++) {
        free(fr[i].rgba);
      }
    }
    free(fr);
    return;
  }
  for (int i = 0; i < n; i++) {
    free(fr[i].rgba);
  }
  free(fr);
  if (ops->decode(d->body, d->len, CTUI_WM_PAGE_PIC_MAX, &d->rgba, &d->w, &d->h,
                  &d->nw, &d->nh, d->err, sizeof d->err) != 0) {
    d->rgba = NULL;
    d->failed = 1;
  }
}

/* d's result into c (d's pixels taken over) */
static void pic_work_put(CTUI_WM_PAGE *p, CTUI_WM_PAGE_PIC *c, PIC_WORK *d) {
  if (d->failed) {
    c->failed = 1;
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN, "picture %.200s: %s", c->url,
                     d->err);
    return;
  }
  c->rgba = d->rgba;
  c->w = d->w;
  c->h = d->h;
  c->nw = d->nw;
  c->nh = d->nh;
  c->gap0 = d->gap0;
  c->more = d->more;
  c->nmore = d->nmore;
  d->rgba = NULL;
  d->more = NULL;
  d->nmore = 0;
}

/* body (len bytes; owned: taken over) decoded into c -- at once, or for
 * a big one on the fetcher's work thread (c->job its job then) -- or c
 * failed */
static void pic_decode(CTUI_WM_PAGE *p, CTUI_WM_PAGE_PIC *c, char *body,
                       size_t len) {
  const CTUI_WM_IMAGE_OPS *ops = p->img;
  if (svg_like(body, len) && !(ops = p->svg ? p->svg(p->decoders_ctx) : NULL)) {
    c->failed = 1;
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN,
                     "picture %.200s: an SVG, no decoder for it", c->url);
    free(body);
    return;
  }
  /* an animation: its frames, smaller (a still GIF decoded as one) */
  int kind = ops->kind ? ops->kind(body, len) : 0;
  const CTUI_WM_IMAGE_OPS *more;
  if (!kind && ops->kind && p->more && (more = p->more(p->decoders_ctx)) &&
      more->kind(body, len)) {
    ops = more; /* TIFF, PSD, JPEG XL, RAW, ...: no frames */
  }
  PIC_WORK *d = calloc(1, sizeof *d);
  if (!d) {
    c->failed = 1;
    free(body);
    return;
  }
  *d = (PIC_WORK){.ops = ops, .kind = kind, .body = body, .len = len};
  if (len > PIC_AT_ONCE && p->fx &&
      (c->job = ctui_wm_fetch_work(p->fx, pic_work_run, pic_work_free, d, p))) {
    return;
  }
  pic_work_run(d);
  pic_work_put(p, c, d);
  pic_work_free(d);
}

/* url's picture kept, or a new one (decoded at once from a data: URI or
 * the app's own bytes, else fetched; one the filter lists block kept as
 * such, its stand-in drawn); NULL: no memory, or the app said no (not
 * kept: asked again once it may say yes) */
static CTUI_WM_PAGE_PIC *pic_get(CTUI_WM_PAGE *p, const char *url) {
  char rule[256] = "";
  for (int i = 0; i < p->npics; i++) {
    CTUI_WM_PAGE_PIC *c = &p->pics[i];
    if (strcmp(c->url, url)) {
      continue;
    }
    /* blocked for the page it was asked for: this one may let it in (an
     * exception of its own, the site trusted since) */
    if (c->blocked != 1 || c->job ||
        (!ctui_wm_page_may_load_why(p, url, CTUI_WM_FILTER_IMAGE, rule,
                                    sizeof rule) &&
         rule[0])) {
      return c;
    }
    free(c->url);
    free(c->rgba);
    ctui_wm_page_pic_frames_free(c);
    p->pics[i] = p->pics[--p->npics];
    break;
  }
  const char *own = NULL;
  size_t olen = 0;
  int is_own = strncasecmp(url, "data:", 5) && p->bytes &&
               p->bytes(p->bytes_ctx, url, &own, &olen) == 0;
  rule[0] = '\0';
  if (!is_own && strncasecmp(url, "data:", 5) &&
      ctui_wm_page_may_fetch(p, url) &&
      !ctui_wm_page_may_load_why(p, url, CTUI_WM_FILTER_IMAGE, rule,
                                 sizeof rule) &&
      !rule[0]) {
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
  if (rule[0]) {
    c.blocked = 1;
  } else if (is_own) {
    char *mine = malloc(olen ? olen : 1);
    if (mine) {
      memcpy(mine, own, olen);
      pic_decode(p, &c, mine, olen);
    } else {
      c.failed = 1;
    }
  } else if (!strncasecmp(url, "data:", 5)) {
    CTUI_BUF b = {0};
    if (data_uri(url, &b) == 0) {
      pic_decode(p, &c, b.s, b.len);
    } else {
      c.failed = 1;
      free(b.s);
    }
  } else {
    CTUI_WM_HTTP_REQ req = {
        .url = url, .timeout_ms = PIC_TIMEOUT_MS, .max = MAX_PIC};
    char party[256];
    if (!ctui_wm_page_may_fetch(p, url) ||
        !(c.job =
              ctui_wm_page_fetch(p, &req, 1, ctui_wm_page_sub_party(p, party),
                                 CTUI_WM_FILTER_IMAGE))) {
      c.failed = 1;
      ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN, "picture %.200s: not fetched",
                       url);
    } else {
      ctui_wm_page_req_start(p, 'p', url, c.job);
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
  out[ctui_wm_page_no_frag(out)] = '\0';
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
  enum { CAP = 1 << 16 };
  char *url = p->img ? malloc(CAP) : NULL;
  if (!url || pic_url(p, img, url, CAP) != 0) {
    free(url);
    return NULL;
  }
  const CTUI_WM_PAGE_PIC *c = pic_find(p, url);
  free(url);
  return c && c->rgba && !c->blocked ? c : NULL;
}

/* a stand-in's grey, opaque: the web filter cuts alpha to a mask */
static void standin_dot(unsigned char *px, int pw, int x, int y) {
  unsigned char *d = px + ((size_t)y * (size_t)pw + (size_t)x) * 4;
  d[0] = d[1] = d[2] = 0x99;
  d[3] = 0xff;
}

/* a blocked picture's stand-in at pw x ph: a frame, sparse hatching, a
 * circle with a stroke through it in the middle (a "no" sign); the rest
 * clear, the page showing through */
static unsigned char *standin_draw(int pw, int ph) {
  unsigned char *px = calloc((size_t)pw * (size_t)ph, 4);
  if (!px) {
    return NULL;
  }
  int r = (pw < ph ? pw : ph) / 4;
  r = r > 12 ? 12 : r;
  int cx = pw / 2, cy = ph / 2;
  for (int y = 0; y < ph; y++) {
    for (int x = 0; x < pw; x++) {
      int dx = x - cx, dy = y - cy, d2 = dx * dx + dy * dy;
      int edge = !x || !y || x == pw - 1 || y == ph - 1;
      int hatch = (x + y) % 16 == 0;
      int ring = r >= 4 && d2 <= r * r && d2 >= (r - 2) * (r - 2);
      int stroke = r >= 4 && d2 < r * r && abs(dx + dy) <= 1;
      int inside = r >= 4 && d2 < (r + 3) * (r + 3);
      if (edge || ring || stroke || (hatch && !inside)) {
        standin_dot(px, pw, x, y);
      }
    }
  }
  return px;
}

const CTUI_WM_PAGE_PIC *ctui_wm_page_standin(CTUI_WM_PAGE *p, int img, int pw,
                                             int ph) {
  enum { CAP = 1 << 16 };
  if (pw <= 0 || ph <= 0 || pw > 4096 || ph > 4096 || !p->img) {
    return NULL;
  }
  char *url = malloc(CAP);
  CTUI_WM_PAGE_PIC *c = NULL;
  if (url && pic_url(p, img, url, CAP) == 0) {
    for (int i = 0; i < p->npics && !c; i++) {
      c = !strcmp(p->pics[i].url, url) ? &p->pics[i] : NULL;
    }
  }
  free(url);
  if (!c || !c->blocked) {
    return NULL;
  }
  if (!c->rgba || c->w != pw || c->h != ph) {
    unsigned char *px = standin_draw(pw, ph);
    if (!px) {
      return NULL;
    }
    free(c->rgba);
    c->rgba = px;
    c->w = pw;
    c->h = ph;
  }
  return c;
}

/* the shown document's pictures: those kept give it their sizes, the
 * rest are fetched. 1 if a size was given */
int ctui_wm_page_pics_ask(CTUI_WM_PAGE *p) {
  enum { CAP = 1 << 16 };
  const CTUI_WM_MARKUP_IMAGE *im;
  int n = p->img && p->view.doc ? ctui_wm_markup_images(p->view.doc, &im) : 0;
  char *url = n ? malloc(CAP) : NULL;
  if (!url) {
    return 0;
  }
  int sized = 0;
  for (int i = 0; i < n && i < PICS_ASKED; i++) {
    if (pic_url(p, i, url, CAP) != 0) {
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
  free(url);
  return sized;
}

/* a picture's fetch result: decoded and kept (or on its way: its
 * decoding's result comes the same way), the shown page laid out again
 * with its size. 1 if it was one */
int ctui_wm_page_pic_take(CTUI_WM_PAGE *p, CTUI_WM_FETCHED *r) {
  CTUI_WM_PAGE_PIC *c = NULL;
  for (int i = 0; r->id && i < p->npics && !c; i++) {
    c = p->pics[i].job == r->id ? &p->pics[i] : NULL;
  }
  if (!c) {
    return 0;
  }
  c->job = 0;
  if (r->work) {
    pic_work_put(p, c, r->work);
  } else {
    ctui_wm_page_req_done(p, r);
    if (r->status == 200 && r->body) {
      char *body = r->body;
      r->body = NULL;
      pic_decode(p, c, body, r->len);
    } else if (r->blocked) {
      c->blocked = 2; /* a redirect of it: logged by req_done() */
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
  }
  ctui_wm_fetched_free(r);
  if (c->job) {
    return 1; /* decoding */
  }
  if (c->used == p->shows && ctui_wm_page_pics_ask(p)) {
    ctui_wm_markup_view_relayout(&p->view);
  }
  ctui_wm_page_pics_trim(p);
  return 1;
}
