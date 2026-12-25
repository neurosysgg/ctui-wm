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
void ctui_wm_page_pics_trim(CTUI_WM_PAGE *page) {
  for (;;) {
    size_t bytes = 0;
    int victim = -1;

    for (int i = 0; i < page->npics; i++) {
      const CTUI_WM_PAGE_PIC *pic = &page->pics[i];
      bytes += pic->rgba
                   ? (size_t)pic->w * (size_t)pic->h * 4 * (1u + pic->nmore)
                   : 0;

      if (!pic->job && pic->used != page->shows &&
          (victim < 0 || pic->used < page->pics[victim].used)) {
        victim = i;
      }
    }

    if (victim < 0 || (page->npics <= KEEP_PICS && bytes <= KEEP_PIC_BYTES)) {
      return;
    }

    free(page->pics[victim].url);
    free(page->pics[victim].rgba);
    ctui_wm_page_pic_frames_free(&page->pics[victim]);
    page->pics[victim] = page->pics[--page->npics];
  }
}

static int b64(int ch) {
  return ch >= 'A' && ch <= 'Z'   ? ch - 'A'
         : ch >= 'a' && ch <= 'z' ? ch - 'a' + 26
         : ch >= '0' && ch <= '9' ? ch - '0' + 52
         : ch == '+' || ch == '-' ? 62
         : ch == '/' || ch == '_' ? 63
                                  : -1;
}

static int hex(int ch) {
  return ch >= '0' && ch <= '9'   ? ch - '0'
         : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
         : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                  : -1;
}

/* a data: URI's bytes into out -- base64, or percent-encoded (an SVG's
 * text often is): 0, or -1 (none) */
static int data_uri(const char *url, CTUI_BUF *out) {
  const char *comma = strchr(url, ',');
  if (!comma) {
    return -1;
  }

  if (comma - url < 12 || strncasecmp(comma - 7, ";base64", 7)) {
    for (const char *text = comma + 1; *text; text++) {
      int hi = text[0] == '%' ? hex((unsigned char)text[1]) : -1;
      int lo = hi >= 0 ? hex((unsigned char)text[2]) : -1;
      char ch = lo >= 0 ? (char)(hi << 4 | lo) : *text;

      text += lo >= 0 ? 2 : 0;
      ctui_buf_add(out, &ch, 1);
    }

    return out->s ? 0 : -1;
  }

  unsigned acc = 0;
  int bits = 0;

  for (const char *text = comma + 1; *text && *text != '='; text++) {
    int value = b64((unsigned char)*text);
    if (value < 0) {
      continue; /* blanks, %0A */
    }

    acc = acc << 6 | (unsigned)value;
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
static int svg_like(const char *buf, size_t len) {
  size_t i = len >= 3 && !memcmp(buf, "\xef\xbb\xbf", 3) ? 3 : 0;
  len = len > 4096 ? 4096 : len;

  while (i < len) {
    if (buf[i] == ' ' || buf[i] == '\t' || buf[i] == '\n' || buf[i] == '\r') {
      i++;
      continue;
    }

    if (buf[i] != '<' || i + 4 >= len) {
      return 0;
    }

    if (!memcmp(buf + i, "<svg", 4)) {
      char ch = buf[i + 4];
      return ch == ' ' || ch == '>' || ch == '\t' || ch == '\n' || ch == '\r';
    }

    if (buf[i + 1] != '?' && buf[i + 1] != '!') {
      return 0; /* another element first: <html> */
    }

    if (!strncasecmp(buf + i, "<!doctype html", 14)) {
      return 0;
    }

    /* past the comment's "-->", the declaration's '>' */
    const char *end = NULL;
    if (!memcmp(buf + i, "<!--", 4)) {
      for (size_t k = i + 4; k + 2 < len && !end; k++) {
        end = memcmp(buf + k, "-->", 3) ? NULL : buf + k + 2;
      }
    }

    else {
      end = memchr(buf + i, '>', len - i);
    }

    if (!end) {
      return 0;
    }

    i = (size_t)(end - buf) + 1;
  }

  return 0;
}

/* `pic`'s frames after its first freed */
void ctui_wm_page_pic_frames_free(CTUI_WM_PAGE_PIC *pic) {
  for (int i = 0; i < pic->nmore; i++) {
    free(pic->more[i].rgba);
  }

  free(pic->more);
  pic->more = NULL;
  pic->nmore = 0;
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
  PIC_WORK *work = arg;
  free(work->body);
  free(work->rgba);

  for (int i = 0; i < work->nmore; i++) {
    free(work->more[i].rgba);
  }

  free(work->more);
  free(work);
}

/* `work` decoded (any thread: the decoders are reentrant, `work` its own) */
static void pic_work_run(void *arg) {
  PIC_WORK *work = arg;
  const CTUI_WM_IMAGE_OPS *ops = work->ops;
  CTUI_WM_IMAGE_FRAME *frame = NULL;
  int count = 0;

  if (ops->frames && (work->kind == 'g' || work->kind == 'w') &&
      ops->frames(work->body, work->len, ANIM_MAX, ANIM_FRAMES, ANIM_BYTES,
                  &frame, &count, &work->w, &work->h, &work->nw, &work->nh,
                  work->err, sizeof work->err) == 0 &&
      count > 1) {
    work->rgba = frame[0].rgba;
    work->gap0 = frame[0].gap_ms;
    work->more = malloc((size_t)(count - 1) * sizeof *work->more);

    if (work->more) {
      memcpy(work->more, frame + 1, (size_t)(count - 1) * sizeof *work->more);
      work->nmore = count - 1;
    }

    else {
      for (int i = 1; i < count; i++) {
        free(frame[i].rgba);
      }
    }

    free(frame);
    return;
  }

  for (int i = 0; i < count; i++) {
    free(frame[i].rgba);
  }

  free(frame);
  if (ops->decode(work->body, work->len, CTUI_WM_PAGE_PIC_MAX, &work->rgba,
                  &work->w, &work->h, &work->nw, &work->nh, work->err,
                  sizeof work->err) != 0) {
    work->rgba = NULL;
    work->failed = 1;
  }
}

/* `work`'s result into `pic` (`work`'s pixels taken over) */
static void pic_work_put(CTUI_WM_PAGE *page, CTUI_WM_PAGE_PIC *pic,
                         PIC_WORK *work) {
  if (work->failed) {
    pic->failed = 1;
    ctui_wm_page_msg(page, CTUI_WM_PAGE_WARN, "picture %.200s: %s", pic->url,
                     work->err);
    return;
  }

  pic->rgba = work->rgba;
  pic->w = work->w;
  pic->h = work->h;
  pic->nw = work->nw;
  pic->nh = work->nh;
  pic->gap0 = work->gap0;
  pic->more = work->more;
  pic->nmore = work->nmore;
  work->rgba = NULL;
  work->more = NULL;
  work->nmore = 0;
}

/* body (len bytes; owned: taken over) decoded into `pic` -- at once, or for
 * a big one on the fetcher's work thread (pic->job its job then) -- or `pic`
 * failed */
static void pic_decode(CTUI_WM_PAGE *page, CTUI_WM_PAGE_PIC *pic, char *body,
                       size_t len) {
  const CTUI_WM_IMAGE_OPS *ops = page->img;
  if (svg_like(body, len) &&
      !(ops = page->svg ? page->svg(page->decoders_ctx) : NULL)) {
    pic->failed = 1;
    ctui_wm_page_msg(page, CTUI_WM_PAGE_WARN,
                     "picture %.200s: an SVG, no decoder for it", pic->url);
    free(body);

    return;
  }

  /* an animation: its frames, smaller (a still GIF decoded as one) */
  int kind = ops->kind ? ops->kind(body, len) : 0;
  const CTUI_WM_IMAGE_OPS *more;

  if (!kind && ops->kind && page->more &&
      (more = page->more(page->decoders_ctx)) && more->kind(body, len)) {
    ops = more; /* TIFF, PSD, JPEG XL, RAW, ...: no frames */
  }

  PIC_WORK *work = calloc(1, sizeof *work);
  if (!work) {
    pic->failed = 1;
    free(body);
    return;
  }

  *work = (PIC_WORK){.ops = ops, .kind = kind, .body = body, .len = len};
  if (len > PIC_AT_ONCE && page->fx &&
      (pic->job = ctui_wm_fetch_work(page->fx, pic_work_run, pic_work_free,
                                     work, page))) {
    return;
  }

  pic_work_run(work);
  pic_work_put(page, pic, work);
  pic_work_free(work);
}

/* url's picture kept, or a new one (decoded at once from a data: URI or
 * the app's own bytes, else fetched; one the filter lists block kept as
 * such, its stand-in drawn); NULL: no memory, or the app said no (not
 * kept: asked again once it may say yes) */
static CTUI_WM_PAGE_PIC *pic_get(CTUI_WM_PAGE *page, const char *url) {
  char rule[256] = "";
  for (int i = 0; i < page->npics; i++) {
    CTUI_WM_PAGE_PIC *pic = &page->pics[i];
    if (strcmp(pic->url, url)) {
      continue;
    }

    /* blocked for the page it was asked for: this one may let it in (an
     * exception of its own, the site trusted since) */
    if (pic->blocked != 1 || pic->job ||
        (!ctui_wm_page_may_load_why(page, url, CTUI_WM_FILTER_IMAGE, rule,
                                    sizeof rule) &&
         rule[0])) {
      return pic;
    }

    free(pic->url);
    free(pic->rgba);
    ctui_wm_page_pic_frames_free(pic);
    page->pics[i] = page->pics[--page->npics];
    break;
  }

  const char *own = NULL;
  size_t olen = 0;
  int is_own = strncasecmp(url, "data:", 5) && page->bytes &&
               page->bytes(page->bytes_ctx, url, &own, &olen) == 0;

  rule[0] = '\0';
  if (!is_own && strncasecmp(url, "data:", 5) &&
      ctui_wm_page_may_fetch(page, url) &&
      !ctui_wm_page_may_load_why(page, url, CTUI_WM_FILTER_IMAGE, rule,
                                 sizeof rule) &&
      !rule[0]) {
    return NULL;
  }

  if (page->npics == page->cappics) {
    int count = page->cappics ? page->cappics * 2 : 16;
    CTUI_WM_PAGE_PIC *page_pic =
        realloc(page->pics, (size_t)count * sizeof *page_pic);

    if (!page_pic) {
      return NULL;
    }

    page->pics = page_pic;
    page->cappics = count;
  }

  CTUI_WM_PAGE_PIC pic = {.url = strdup(url)};
  if (!pic.url) {
    return NULL;
  }

  if (rule[0]) {
    pic.blocked = 1;
  }

  else if (is_own) {
    char *mine = malloc(olen ? olen : 1);
    if (mine) {
      memcpy(mine, own, olen);
      pic_decode(page, &pic, mine, olen);
    }

    else {
      pic.failed = 1;
    }
  }

  else if (!strncasecmp(url, "data:", 5)) {
    CTUI_BUF buf = {0};
    if (data_uri(url, &buf) == 0) {
      pic_decode(page, &pic, buf.s, buf.len);
    }

    else {
      pic.failed = 1;
      free(buf.s);
    }
  }

  else {
    CSERVE_HTTP_REQ req = {
        .url = url, .timeout_ms = PIC_TIMEOUT_MS, .max = MAX_PIC};
    char party[256];

    if (!ctui_wm_page_may_fetch(page, url) ||
        !(pic.job = ctui_wm_page_fetch(page, &req, 1,
                                       ctui_wm_page_sub_party(page, party),
                                       CTUI_WM_FILTER_IMAGE))) {
      pic.failed = 1;
      ctui_wm_page_msg(page, CTUI_WM_PAGE_WARN, "picture %.200s: not fetched",
                       url);
    }

    else {
      ctui_wm_page_req_start(page, 'p', url, pic.job);
    }
  }

  page->pics[page->npics] = pic;
  return &page->pics[page->npics++];
}

/* the shown document's picture img: its URL into out (0), or -1 */
static int pic_url(const CTUI_WM_PAGE *page, int img, char *out, size_t cap) {
  const CMARKUP_IMAGE *image;
  int count = page->view.doc ? cmarkup_images(page->view.doc, &image) : 0;

  if (img < 0 || img >= count || img >= PICS_ASKED || !image[img].src[0] ||
      image[img].iframe) {
    return -1; /* an iframe is a page, not a picture */
  }

  if (!strncasecmp(image[img].src, "data:", 5)) {
    return snprintf(out, cap, "%s", image[img].src) < (int)cap ? 0 : -1;
  }

  if (ctui_wm_page_resolve(page, image[img].src, out, cap) != 0) {
    return -1;
  }

  out[ctui_wm_page_no_frag(out)] = '\0';
  return 0;
}

static const CTUI_WM_PAGE_PIC *pic_find(const CTUI_WM_PAGE *page,
                                        const char *url) {
  for (int i = 0; i < page->npics; i++) {
    if (!strcmp(page->pics[i].url, url)) {
      return &page->pics[i];
    }
  }

  return NULL;
}

const CTUI_WM_PAGE_PIC *ctui_wm_page_picture(const CTUI_WM_PAGE *page,
                                             int img) {
  /* a data: URI can be long: the room for one */
  enum { CAP = 1 << 16 };
  char *url = page->img ? malloc(CAP) : NULL;

  if (!url || pic_url(page, img, url, CAP) != 0) {
    free(url);
    return NULL;
  }

  const CTUI_WM_PAGE_PIC *pic = pic_find(page, url);
  free(url);
  return pic && pic->rgba && !pic->blocked ? pic : NULL;
}

/* a stand-in's grey, opaque: the web filter cuts alpha to a mask */
static void standin_dot(unsigned char *px, int px_w, int x, int y) {
  unsigned char *data = px + ((size_t)y * (size_t)px_w + (size_t)x) * 4;
  data[0] = data[1] = data[2] = 0x99;
  data[3] = 0xff;
}

/* a blocked picture's stand-in at `px_w` x `px_h`: a frame, sparse hatching, a
 * circle with a stroke through it in the middle (a "no" sign); the rest
 * clear, the page showing through */
static unsigned char *standin_draw(int px_w, int px_h) {
  unsigned char *px = calloc((size_t)px_w * (size_t)px_h, 4);
  if (!px) {
    return NULL;
  }

  int radius = (px_w < px_h ? px_w : px_h) / 4;
  radius = radius > 12 ? 12 : radius;
  int cx = px_w / 2;
  int cy = px_h / 2;

  for (int y = 0; y < px_h; y++) {
    for (int x = 0; x < px_w; x++) {
      int dx = x - cx;
      int dy = y - cy;
      int dist_sq = dx * dx + dy * dy;
      int edge = !x || !y || x == px_w - 1 || y == px_h - 1;
      int hatch = (x + y) % 16 == 0;
      int ring = radius >= 4 && dist_sq <= radius * radius &&
                 dist_sq >= (radius - 2) * (radius - 2);
      int stroke =
          radius >= 4 && dist_sq < radius * radius && abs(dx + dy) <= 1;
      int inside = radius >= 4 && dist_sq < (radius + 3) * (radius + 3);

      if (edge || ring || stroke || (hatch && !inside)) {
        standin_dot(px, px_w, x, y);
      }
    }
  }

  return px;
}

const CTUI_WM_PAGE_PIC *ctui_wm_page_standin(CTUI_WM_PAGE *page, int img,
                                             int px_w, int px_h) {
  enum { CAP = 1 << 16 };
  if (px_w <= 0 || px_h <= 0 || px_w > 4096 || px_h > 4096 || !page->img) {
    return NULL;
  }

  char *url = malloc(CAP);
  CTUI_WM_PAGE_PIC *pic = NULL;

  if (url && pic_url(page, img, url, CAP) == 0) {
    for (int i = 0; i < page->npics && !pic; i++) {
      pic = !strcmp(page->pics[i].url, url) ? &page->pics[i] : NULL;
    }
  }

  free(url);
  if (!pic || !pic->blocked) {
    return NULL;
  }

  if (!pic->rgba || pic->w != px_w || pic->h != px_h) {
    unsigned char *px = standin_draw(px_w, px_h);
    if (!px) {
      return NULL;
    }

    free(pic->rgba);
    pic->rgba = px;
    pic->w = px_w;
    pic->h = px_h;
  }

  return pic;
}

/* the shown document's pictures: those kept give it their sizes, the
 * rest are fetched. 1 if a size was given */
int ctui_wm_page_pics_ask(CTUI_WM_PAGE *page) {
  enum { CAP = 1 << 16 };
  const CMARKUP_IMAGE *image;
  int count =
      page->img && page->view.doc ? cmarkup_images(page->view.doc, &image) : 0;
  char *url = count ? malloc(CAP) : NULL;

  if (!url) {
    return 0;
  }

  int sized = 0;
  for (int i = 0; i < count && i < PICS_ASKED; i++) {
    if (pic_url(page, i, url, CAP) != 0) {
      continue;
    }

    CTUI_WM_PAGE_PIC *pic = pic_get(page, url);
    if (!pic) {
      continue;
    }

    pic->used = page->shows;
    if ((pic->rgba && (image[i].nw != pic->nw || image[i].nh != pic->nh)) ||
        (pic->failed && !image[i].failed)) {
      cmarkup_image_size(page->view.doc, i, pic->rgba ? pic->nw : 0,
                         pic->rgba ? pic->nh : 0);
      sized = 1;
    }
  }

  free(url);
  return sized;
}

/* a picture's fetch result: decoded and kept (or on its way: its
 * decoding's result comes the same way), the shown page laid out again
 * with its size. 1 if it was one */
int ctui_wm_page_pic_take(CTUI_WM_PAGE *page, CTUI_WM_FETCHED *fetched) {
  CTUI_WM_PAGE_PIC *pic = NULL;
  for (int i = 0; fetched->id && i < page->npics && !pic; i++) {
    pic = page->pics[i].job == fetched->id ? &page->pics[i] : NULL;
  }

  if (!pic) {
    return 0;
  }

  pic->job = 0;
  if (fetched->work) {
    pic_work_put(page, pic, fetched->work);
  }

  else {
    ctui_wm_page_req_done(page, fetched);
    if (fetched->status == 200 && fetched->body) {
      char *body = fetched->body;
      fetched->body = NULL;
      pic_decode(page, pic, body, fetched->len);
    }

    else if (fetched->blocked) {
      pic->blocked = 2; /* a redirect of it: logged by req_done() */
    }

    else {
      pic->failed = 1;
      char why[200];

      if (fetched->status) {
        snprintf(why, sizeof why, "HTTP %d", fetched->status);
      }

      else {
        snprintf(why, sizeof why, "%s",
                 fetched->err[0] ? fetched->err : "failed");
      }

      ctui_wm_page_msg(page, CTUI_WM_PAGE_WARN, "picture %.200s: %s", pic->url,
                       why);
    }
  }

  ctui_wm_fetched_free(fetched);
  if (pic->job) {
    return 1; /* decoding */
  }

  if (pic->used == page->shows && ctui_wm_page_pics_ask(page)) {
    ctui_wm_markup_view_relayout(&page->view);
  }

  ctui_wm_page_pics_trim(page);
  return 1;
}
