/* strncasecmp, strdup are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "home.h"

#include "web/url.h"

#include "core/util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

/* a page's own file read in at most this */
#define INLINE_MAX (2 << 20)

const char ctui_wm_web_home_default[] =
    "<!doctype html><html><head><meta charset=utf-8><title>Home</title>\n"
    "<style>\n"
    "body { max-width: 110ch; margin: 0 auto }\n"
    "h1 { text-align: center; margin-bottom: 0 }\n"
    ".tag { text-align: center; color: gray; margin-top: 0 }\n"
    ".ctui-search { text-align: center; margin: 1em 0 }\n"
    ".cols { display: grid; grid-template-columns: 1fr 1fr; gap: 3ch }\n"
    "h2 { border-bottom: 1px solid gray }\n"
    ".ctui-bookmarks, .ctui-recent { padding-left: 2ch }\n"
    ".ctui-when { color: gray }\n"
    ".foot { color: gray; font-size: smaller }\n"
    "</style></head><body>\n"
    "<h1>ctui-web</h1>\n"
    "<p class=tag>the web the way it was, in your terminal</p>\n"
    "<ctui-search size=40>\n"
    "<div class=cols>\n"
    "<section><h2>Bookmarks</h2><ctui-bookmarks></section>\n"
    "<section><h2>Recently visited</h2><ctui-recent n=15></section>\n"
    "</div>\n"
    "<hr><p class=foot>This is ctui-web's own home page. Make it yours: "
    "<code>ctui-web home &gt; ~/.config/ctui-web/home.html</code>, then edit "
    "it -- plain HTML and CSS, with a stylesheet and pictures beside it if "
    "you like; <code>&lt;ctui-search&gt;</code>, "
    "<code>&lt;ctui-bookmarks&gt;</code>, <code>&lt;ctui-recent "
    "n=10&gt;</code> and <code>&lt;ctui-counter&gt;</code> become the "
    "search, your bookmarks, the pages you visited and a hit counter. Or "
    "start from <a href=\"about:home-90s\">a 1997 one</a> "
    "(<code>ctui-web home --90s</code>).</p>\n"
    "</body></html>\n";

/* the stripes, as an SVG (a data: URI: the page needs no file) */
#define CONSTRUCTION                                                           \
  "data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' "              \
  "width='176' height='32'%3E%3Cdefs%3E%3Cpattern id='s' width='16' "          \
  "height='16' patternUnits='userSpaceOnUse' "                                 \
  "patternTransform='rotate(45)'%3E%3Crect width='8' height='16' "             \
  "fill='%23111'/%3E%3C/pattern%3E%3C/defs%3E%3Crect width='176' "             \
  "height='32' fill='%23fc0'/%3E%3Crect width='176' height='32' "              \
  "fill='url(%23s)'/%3E%3Crect x='14' y='7' width='148' height='18' "          \
  "fill='%23fc0'/%3E%3Ctext x='88' y='21' font-family='monospace' "            \
  "font-size='12' font-weight='bold' "                                         \
  "text-anchor='middle'%3EUNDER CONSTRUCTION%3C/text%3E%3C/svg%3E"
#define RAINBOW                                                                \
  "data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' "              \
  "width='480' height='6'%3E%3ClinearGradient id='g'%3E%3Cstop "               \
  "offset='0' stop-color='red'/%3E%3Cstop offset='.2' "                        \
  "stop-color='orange'/%3E%3Cstop offset='.4' stop-color='yellow'/%3E"         \
  "%3Cstop offset='.6' stop-color='lime'/%3E%3Cstop offset='.8' "              \
  "stop-color='blue'/%3E%3Cstop offset='1' stop-color='violet'/%3E"            \
  "%3C/linearGradient%3E%3Crect width='480' height='6' "                       \
  "fill='url(%23g)'/%3E%3C/svg%3E"

const char ctui_wm_web_home_90s[] =
    "<!doctype html><html><head><meta charset=utf-8>\n"
    "<title>~*~ My HoMePaGe ~*~</title>\n"
    "<style>\n"
    "body { background: #000; color: #ff0 }\n"
    "a { color: #0ff }\n"
    "h1 { color: #f0f; text-align: center }\n"
    "h2 { color: #0f0 }\n"
    ".box { border: 3px ridge #c0c0c0; padding: 0 1ch; margin: 1em 0 }\n"
    ".ctui-counter { background: #000; color: #0f0; border: 2px inset "
    "#c0c0c0; padding: 0 1ch; font-family: monospace }\n"
    ".ctui-when { color: #888 }\n"
    "</style></head><body>\n"
    "<center>\n"
    "<marquee>*** Welcome to my HoMePaGe on the World Wide Web!!! "
    "***</marquee>\n"
    "<h1>~*~ My HoMePaGe ~*~</h1>\n"
    "<img src=\"" CONSTRUCTION "\" alt=\"[ UNDER CONSTRUCTION ]\" "
    "width=176 height=32>\n"
    "<p>You are visitor number <ctui-counter digits=6>!!!</p>\n"
    "<p><blink>NEW!</blink> Now with a search engine!!</p>\n"
    "<ctui-search>\n"
    "<img src=\"" RAINBOW "\" alt=\"=================\" width=480 "
    "height=6>\n"
    "</center>\n"
    "<table width=\"100%\" cellpadding=4><tr>\n"
    "<td valign=top width=\"50%\"><div class=box><h2>My CoOl LiNkS</h2>"
    "<ctui-bookmarks></div></td>\n"
    "<td valign=top><div class=box><h2>Where I've been</h2>"
    "<ctui-recent n=10></div></td>\n"
    "</tr></table>\n"
    "<center>\n"
    "<img src=\"" RAINBOW "\" alt=\"=================\" width=480 "
    "height=6>\n"
    "<p><font color=\"#f0f\">This site is best viewed in ctui-web at "
    "80x24.</font></p>\n"
    "<p>[ <a href=\"about:home\">&lt;&lt; Prev</a> | <a "
    "href=\"https://www.webring.org/\">WebRing</a> | <a "
    "href=\"about:home\">Next &gt;&gt;</a> ]</p>\n"
    "<p><small>Sign my guestbook! (it's coming soon)</small></p>\n"
    "</center>\n"
    "</body></html>\n";

int ctui_wm_web_home_path(const char *name, char *out, size_t cap) {
  const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
  int n = xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-web/%s", xdg, name)
          : home && home[0]
              ? snprintf(out, cap, "%s/.config/ctui-web/%s", home, name)
              : -1;
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

/* --- HTML out --- */

static void esc(CTUI_WM_BUF *b, const char *s) {
  for (; s && *s; s++) {
    switch (*s) {
    case '&':
      ctui_wm_buf_add(b, "&amp;", 5);
      break;
    case '<':
      ctui_wm_buf_add(b, "&lt;", 4);
      break;
    case '>':
      ctui_wm_buf_add(b, "&gt;", 4);
      break;
    case '"':
      ctui_wm_buf_add(b, "&quot;", 6);
      break;
    default:
      ctui_wm_buf_add(b, s, 1);
    }
  }
}

/* --- a tag's attributes --- */

typedef struct {
  const char *name, *val; /* val NULL: none given */
  size_t nlen, vlen;
} ATTR;

/* the attributes of the tag t[0..n) (after its name) into a: how many */
static int attrs(const char *t, size_t n, ATTR *a, int cap) {
  int k = 0;
  size_t i = 0;
  while (i < n && k < cap) {
    while (i < n && (isspace((unsigned char)t[i]) || t[i] == '/')) {
      i++;
    }
    size_t s = i;
    while (i < n && !isspace((unsigned char)t[i]) && t[i] != '=' &&
           t[i] != '/') {
      i++;
    }
    if (i == s) {
      break;
    }
    ATTR at = {.name = t + s, .nlen = i - s};
    while (i < n && isspace((unsigned char)t[i])) {
      i++;
    }
    if (i < n && t[i] == '=') {
      i++;
      while (i < n && isspace((unsigned char)t[i])) {
        i++;
      }
      if (i < n && (t[i] == '"' || t[i] == '\'')) {
        char q = t[i++];
        const char *e = memchr(t + i, q, n - i);
        size_t vl = e ? (size_t)(e - (t + i)) : n - i;
        at.val = t + i;
        at.vlen = vl;
        i += vl + (e != NULL);
      } else {
        size_t vs = i;
        while (i < n && !isspace((unsigned char)t[i])) {
          i++;
        }
        at.val = t + vs;
        at.vlen = i - vs;
      }
    }
    a[k++] = at;
  }
  return k;
}

static const ATTR *attr(const ATTR *a, int n, const char *name) {
  for (int i = 0; i < n; i++) {
    if (a[i].nlen == strlen(name) && !strncasecmp(a[i].name, name, a[i].nlen)) {
      return &a[i];
    }
  }
  return NULL;
}

/* an attribute's value as a string (entities left as written) */
static void val(const ATTR *a, char *out, size_t cap) {
  snprintf(out, cap, "%.*s", a && a->val ? (int)a->vlen : 0,
           a && a->val ? a->val : "");
}

static long num(const ATTR *a, int def, int lo, int hi) {
  char v[16];
  val(a, v, sizeof v);
  long x = v[0] ? strtol(v, NULL, 10) : def;
  return x < lo ? lo : x > hi ? hi : x;
}

/* --- the elements --- */

static void search(CTUI_WM_BUF *o, const CTUI_WM_WEB_HOME *h, const ATTR *a,
                   int na) {
  char want[64], size[8];
  val(attr(a, na, "site"), want, sizeof want);
  snprintf(size, sizeof size, "%ld", num(attr(a, na, "size"), 30, 4, 200));
  const CTUI_WM_SITES *s = h->sites;
  const char *chosen = want[0] ? want : s && s->def ? s->def : "";
  ctui_wm_buf_printf(o, "<form class=ctui-search action=\"about:search\" "
                        "method=get><select name=site>");
  for (int i = 0; s && i < s->n; i++) {
    const CTUI_WM_SITE *e = &s->sites[i];
    ctui_wm_buf_add(o, "<option value=\"", 15);
    esc(o, e->key);
    ctui_wm_buf_printf(o, "\"%s>",
                       !strcasecmp(e->key, chosen) ? " selected" : "");
    esc(o, e->name);
    ctui_wm_buf_add(o, "</option>", 9);
  }
  ctui_wm_buf_printf(o,
                     "</select> <input name=q size=%s "
                     "placeholder=\"Search\"> <input type=submit "
                     "value=\"Search\"></form>",
                     size);
}

static void bookmarks(CTUI_WM_BUF *o, const CTUI_WM_WEB_HOME *h, const ATTR *a,
                      int na) {
  char folder[256];
  val(attr(a, na, "folder"), folder, sizeof folder);
  int from = 0, to = h->nbookmarks, base = 0;
  if (folder[0]) {
    from = to = 0;
    for (int i = 0; i < h->nbookmarks; i++) {
      const CTUI_WM_BOOKMARK *b = &h->bookmarks[i];
      if (!b->url && b->title && !strcmp(b->title, folder)) {
        base = b->depth + 1;
        from = to = i + 1;
        while (to < h->nbookmarks && h->bookmarks[to].depth >= base) {
          to++;
        }
        break;
      }
    }
  }
  if (from == to) {
    ctui_wm_buf_printf(o, "<p class=ctui-bookmarks>No bookmarks yet: "
                          "Ctrl+D bookmarks the page shown.</p>");
    return;
  }
  ctui_wm_buf_printf(o, "<ul class=ctui-bookmarks>");
  int depth = base;
  for (int i = from; i < to; i++) {
    const CTUI_WM_BOOKMARK *b = &h->bookmarks[i];
    /* back out of the folders it isn't in (deeper than the folder
     * before it allows: as deep as that) */
    int d = b->depth < base ? base : b->depth;
    while (depth > d) {
      ctui_wm_buf_printf(o, "</ul></li>");
      depth--;
    }
    if (b->url) {
      ctui_wm_buf_add(o, "<li><a href=\"", 13);
      esc(o, b->url);
      ctui_wm_buf_add(o, "\">", 2);
      esc(o, b->title && *b->title ? b->title : b->url);
      ctui_wm_buf_add(o, "</a></li>", 9);
    } else {
      ctui_wm_buf_add(o, "<li class=folder><b>", 20);
      esc(o, b->title ? b->title : "");
      ctui_wm_buf_add(o, "</b><ul>", 8);
      /* its items one deeper: closed when one comes as shallow */
      depth++;
      int next = i + 1 < to ? h->bookmarks[i + 1].depth : base;
      if (next < depth) {
        ctui_wm_buf_add(o, "<li><i>(empty)</i></li>", 23);
      }
    }
  }
  while (depth > base) {
    ctui_wm_buf_printf(o, "</ul></li>");
    depth--;
  }
  ctui_wm_buf_printf(o, "</ul>");
}

/* how long ago, short */
static void ago(CTUI_WM_BUF *o, long long secs) {
  if (secs < 60) {
    ctui_wm_buf_printf(o, "just now");
  } else if (secs < 3600) {
    ctui_wm_buf_printf(o, "%lld min ago", secs / 60);
  } else if (secs < 86400) {
    ctui_wm_buf_printf(o, "%lld h ago", secs / 3600);
  } else {
    long long d = secs / 86400;
    ctui_wm_buf_printf(o, "%lld day%s ago", d, d == 1 ? "" : "s");
  }
}

static void recent(CTUI_WM_BUF *o, const CTUI_WM_WEB_HOME *h, const ATTR *a,
                   int na) {
  int want = (int)num(attr(a, na, "n"), 10, 1, CTUI_WM_WEB_RECENT_MAX);
  const CTUI_WM_WEB_RECENT *r = h->recent;
  int shown = 0;
  for (int i = 0; r && i < r->n && shown < want; i++) {
    const CTUI_WM_WEB_RECENT_PAGE *p = &r->p[i];
    if (strncasecmp(p->url, "http", 4)) {
      continue;
    }
    if (!shown++) {
      ctui_wm_buf_printf(o, "<ol class=ctui-recent>");
    }
    ctui_wm_buf_add(o, "<li><a href=\"", 13);
    esc(o, p->url);
    ctui_wm_buf_add(o, "\">", 2);
    esc(o, p->title);
    ctui_wm_buf_add(o, "</a> <span class=ctui-when>", 27);
    const char *host = strstr(p->url, "://");
    if (host) {
      host += 3;
      size_t hl = strcspn(host, "/?#");
      char hb[256];
      snprintf(hb, sizeof hb, "%.*s", (int)(hl < 255 ? hl : 255), host);
      esc(o, hb);
      ctui_wm_buf_add(o, " \xc2\xb7 ", 4);
    }
    ago(o, h->now - p->when);
    ctui_wm_buf_add(o, "</span></li>", 12);
  }
  ctui_wm_buf_printf(o, shown ? "</ol>"
                              : "<p class=ctui-recent>Nothing yet: the pages "
                                "you visit show up here.</p>");
}

static void counter(CTUI_WM_BUF *o, const CTUI_WM_WEB_HOME *h, const ATTR *a,
                    int na) {
  int digits = (int)num(attr(a, na, "digits"), 6, 1, 18);
  long long n = h->hits_path ? ctui_wm_web_home_hit(h->hits_path) : h->hits;
  ctui_wm_buf_printf(o, "<span class=ctui-counter>%0*lld</span>", digits, n);
}

/* --- the page's own files --- */

/* name (relative, no "..") read from dir: malloc'd, its length; NULL */
static char *own_file(const CTUI_WM_WEB_HOME *h, const char *name,
                      size_t *len) {
  if (!h->dir || !name[0] || name[0] == '/' || strstr(name, "..") ||
      strchr(name, ':') || strchr(name, '?') || strchr(name, '#')) {
    return NULL;
  }
  char path[4096];
  if (snprintf(path, sizeof path, "%s/%s", h->dir, name) >= (int)sizeof path) {
    return NULL;
  }
  FILE *f = fopen(path, "rb");
  if (!f) {
    return NULL;
  }
  char *b = malloc(INLINE_MAX + 1);
  size_t n = b ? fread(b, 1, INLINE_MAX + 1, f) : 0;
  fclose(f);
  if (!b || n > INLINE_MAX) {
    free(b);
    return NULL;
  }
  b[n] = '\0';
  *len = n;
  return b;
}

static const char *mime_of(const char *name) {
  static const struct {
    const char *ext, *type;
  } T[] = {{".png", "image/png"},   {".gif", "image/gif"},
           {".jpg", "image/jpeg"},  {".jpeg", "image/jpeg"},
           {".webp", "image/webp"}, {".svg", "image/svg+xml"}};
  size_t nl = strlen(name);
  for (size_t i = 0; i < sizeof T / sizeof *T; i++) {
    size_t el = strlen(T[i].ext);
    if (nl > el && !strcasecmp(name + nl - el, T[i].ext)) {
      return T[i].type;
    }
  }
  return NULL;
}

/* <link rel=stylesheet href=NAME> of the page's own: its sheet as a
 * <style>; 0 if it isn't one (the tag goes as it is) */
static int own_sheet(CTUI_WM_BUF *o, const CTUI_WM_WEB_HOME *h, const ATTR *a,
                     int na) {
  char rel[64], href[512];
  val(attr(a, na, "rel"), rel, sizeof rel);
  val(attr(a, na, "href"), href, sizeof href);
  size_t len;
  char *css = strcasecmp(rel, "stylesheet") ? NULL : own_file(h, href, &len);
  if (!css) {
    return 0;
  }
  if (strstr(css, "</")) {
    free(css);
    return 0;
  }
  ctui_wm_buf_add(o, "<style>", 7);
  ctui_wm_buf_add(o, css, len);
  ctui_wm_buf_add(o, "</style>", 8);
  free(css);
  return 1;
}

/* <img src=NAME ...> of the page's own: the tag again, its src a data:
 * URI; 0 if it isn't one */
static int own_img(CTUI_WM_BUF *o, const CTUI_WM_WEB_HOME *h, const char *tag,
                   size_t tl, const ATTR *a, int na) {
  const ATTR *src = attr(a, na, "src");
  char name[512];
  val(src, name, sizeof name);
  const char *type = mime_of(name);
  size_t len;
  char *data = type && src && src->val ? own_file(h, name, &len) : NULL;
  if (!data) {
    return 0;
  }
  size_t bl = ctui_util_base64_len(len);
  char *b64 = malloc(bl + 1);
  if (!b64 || ctui_util_base64_encode((const unsigned char *)data, len, b64,
                                      bl + 1) != bl) {
    free(data);
    free(b64);
    return 0;
  }
  /* the tag up to the value, the URI, the rest after it (its quote) */
  ctui_wm_buf_add(o, tag, (size_t)(src->val - tag));
  ctui_wm_buf_printf(o, "data:%s;base64,", type);
  ctui_wm_buf_add(o, b64, bl);
  const char *after = src->val + src->vlen;
  ctui_wm_buf_add(o, after, tl - (size_t)(after - tag));
  free(data);
  free(b64);
  return 1;
}

/* --- expansion --- */

static int is_name(const char *s, size_t n, const char *name) {
  size_t k = strlen(name);
  return n >= k && !strncasecmp(s, name, k) &&
         (n == k || isspace((unsigned char)s[k]) || s[k] == '/' || s[k] == '>');
}

/* 1 if html[0..n) has a <base> of its own */
static int has_base(const char *html, size_t n) {
  for (const char *s = html; (s = memchr(s, '<', n - (size_t)(s - html)));
       s++) {
    if (is_name(s + 1, n - (size_t)(s + 1 - html), "base")) {
      return 1;
    }
  }
  return 0;
}

void ctui_wm_web_home_expand(const char *html, size_t n,
                             const CTUI_WM_WEB_HOME *h, CTUI_WM_BUF *out) {
  size_t i = 0;
  char base[4096];
  if (h->dir && !has_base(html, n) &&
      ctui_wm_url_of_path(h->dir, NULL, NULL, base, sizeof base - 1) == 0) {
    /* its links go from its folder: the pages of one's own beside it */
    ctui_wm_buf_printf(out, "<base href=\"%s%s\">", base,
                       base[strlen(base) - 1] == '/' ? "" : "/");
  }
  while (i < n) {
    const char *lt = memchr(html + i, '<', n - i);
    if (!lt) {
      ctui_wm_buf_add(out, html + i, n - i);
      break;
    }
    size_t at = (size_t)(lt - html);
    ctui_wm_buf_add(out, html + i, at - i);
    if (n - at >= 4 && !strncmp(lt, "<!--", 4)) {
      /* a comment as it is: nothing in it expanded */
      const char *e = NULL;
      for (size_t k = at + 4; k + 3 <= n && !e; k++) {
        e = !strncmp(html + k, "-->", 3) ? html + k + 3 : NULL;
      }
      size_t end = e ? (size_t)(e - html) : n;
      ctui_wm_buf_add(out, lt, end - at);
      i = end;
      continue;
    }
    const char *gt = memchr(lt, '>', n - at);
    if (!gt) {
      ctui_wm_buf_add(out, lt, n - at);
      break;
    }
    size_t tl = (size_t)(gt - lt) + 1;
    const char *nm = lt + 1;
    size_t nl = tl - 2;
    /* the tag's name, its attributes after it */
    static const char *const OURS[] = {"ctui-search", "ctui-bookmarks",
                                       "ctui-recent", "ctui-counter",
                                       "link",        "img"};
    int which = -1, closing = nl && nm[0] == '/';
    for (int k = 0; k < 6 && which < 0; k++) {
      which = is_name(nm + closing, nl - closing, OURS[k]) ? k : -1;
    }
    ATTR a[24];
    int na = 0, done = 1;
    if (which >= 0 && !closing) {
      size_t skip = strlen(OURS[which]);
      na = attrs(nm + skip, nl - skip, a, 24);
    }
    if (which < 0 || (closing && which >= 4)) {
      done = 0;
    } else if (closing) {
      /* closing tags of ours: nothing */
    } else if (which == 0) {
      search(out, h, a, na);
    } else if (which == 1) {
      bookmarks(out, h, a, na);
    } else if (which == 2) {
      recent(out, h, a, na);
    } else if (which == 3) {
      counter(out, h, a, na);
    } else if (which == 4) {
      done = own_sheet(out, h, a, na);
    } else {
      done = own_img(out, h, lt, tl, a, na);
    }
    if (!done) {
      ctui_wm_buf_add(out, lt, tl);
    }
    i = at + tl;
  }
  ctui_wm_buf_add(out, "", 0);
}

/* --- about:search --- */

/* s[0..n) urlencoded ('+' a space, %XX) into out */
static void unquote(const char *s, size_t n, char *out, size_t cap) {
  size_t k = 0;
  for (size_t i = 0; i < n && k + 1 < cap; i++) {
    if (s[i] == '+') {
      out[k++] = ' ';
    } else if (s[i] == '%' && i + 2 < n && isxdigit((unsigned char)s[i + 1]) &&
               isxdigit((unsigned char)s[i + 2])) {
      char hx[3] = {s[i + 1], s[i + 2], 0};
      out[k++] = (char)strtol(hx, NULL, 16);
      i += 2;
    } else {
      out[k++] = s[i];
    }
  }
  out[k] = '\0';
}

int ctui_wm_web_home_search(const char *url, const CTUI_WM_SITES *s, char *out,
                            size_t cap) {
  if (strncasecmp(url, "about:search", 12) || (url[12] && url[12] != '?')) {
    return -1;
  }
  char key[64] = "", q[2048] = "";
  for (const char *p = url[12] ? url + 13 : url + 12; *p;) {
    size_t l = strcspn(p, "&#");
    const char *eq = memchr(p, '=', l);
    if (eq) {
      size_t kl = (size_t)(eq - p);
      if (kl == 4 && !strncmp(p, "site", 4)) {
        unquote(eq + 1, l - kl - 1, key, sizeof key);
      } else if (kl == 1 && *p == 'q') {
        unquote(eq + 1, l - kl - 1, q, sizeof q);
      }
    }
    p += l;
    if (*p != '&') {
      break;
    }
    p++;
  }
  const CTUI_WM_SITE *e =
      key[0] ? ctui_wm_sites_find(s, key, strlen(key)) : NULL;
  e = e ? e : ctui_wm_sites_default(s);
  return e ? ctui_wm_sites_url(e, q, out, cap) : -1;
}

long long ctui_wm_web_home_hit(const char *path) {
  long long n = 0;
  FILE *f = fopen(path, "r");
  if (f) {
    if (fscanf(f, "%lld", &n) != 1 || n < 0) {
      n = 0;
    }
    fclose(f);
  }
  n++;
  f = fopen(path, "w");
  if (f) {
    fprintf(f, "%lld\n", n);
    fclose(f);
  }
  return n;
}
