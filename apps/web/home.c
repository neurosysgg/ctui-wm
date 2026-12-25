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
  const char *xdg = getenv("XDG_CONFIG_HOME");
  const char *home = getenv("HOME");
  int written = xdg && xdg[0] == '/'
                    ? snprintf(out, cap, "%s/ctui-web/%s", xdg, name)
                : home && home[0]
                    ? snprintf(out, cap, "%s/.config/ctui-web/%s", home, name)
                    : -1;

  return written > 0 && (size_t)written < cap ? 0 : -1;
}

/* --- HTML out --- */

static void esc(CTUI_BUF *buf, const char *text) {
  for (; text && *text; text++) {
    switch (*text) {
    case '&':
      ctui_buf_add(buf, "&amp;", 5);
      break;
    case '<':
      ctui_buf_add(buf, "&lt;", 4);
      break;
    case '>':
      ctui_buf_add(buf, "&gt;", 4);
      break;
    case '"':
      ctui_buf_add(buf, "&quot;", 6);
      break;
    default:
      ctui_buf_add(buf, text, 1);
    }
  }
}

/* --- a tag's attributes --- */

typedef struct {
  const char *name, *val; /* val NULL: none given */
  size_t nlen, vlen;
} ATTR;

/* the attributes of the tag text[0..len) (after its name) into a: how many */
static int attrs(const char *text, size_t len, ATTR *attr_list, int cap) {
  int attr_count = 0;
  size_t i = 0;

  while (i < len && attr_count < cap) {
    while (i < len && (isspace((unsigned char)text[i]) || text[i] == '/')) {
      i++;
    }

    size_t start = i;
    while (i < len && !isspace((unsigned char)text[i]) && text[i] != '=' &&
           text[i] != '/') {
      i++;
    }

    if (i == start) {
      break;
    }

    ATTR at = {.name = text + start, .nlen = i - start};
    while (i < len && isspace((unsigned char)text[i])) {
      i++;
    }

    if (i < len && text[i] == '=') {
      i++;
      while (i < len && isspace((unsigned char)text[i])) {
        i++;
      }

      if (i < len && (text[i] == '"' || text[i] == '\'')) {
        char quote = text[i++];
        const char *end = memchr(text + i, quote, len - i);
        size_t value_len = end ? (size_t)(end - (text + i)) : len - i;

        at.val = text + i;
        at.vlen = value_len;
        i += value_len + (end != NULL);
      }

      else {
        size_t value_start = i;
        while (i < len && !isspace((unsigned char)text[i])) {
          i++;
        }

        at.val = text + value_start;
        at.vlen = i - value_start;
      }
    }

    attr_list[attr_count++] = at;
  }

  return attr_count;
}

static const ATTR *attr(const ATTR *attr_list, int count, const char *name) {
  for (int i = 0; i < count; i++) {
    if (attr_list[i].nlen == strlen(name) &&
        !strncasecmp(attr_list[i].name, name, attr_list[i].nlen)) {
      return &attr_list[i];
    }
  }

  return NULL;
}

/* an attribute's value as a string (entities left as written) */
static void val(const ATTR *attr_in, char *out, size_t cap) {
  snprintf(out, cap, "%.*s", attr_in && attr_in->val ? (int)attr_in->vlen : 0,
           attr_in && attr_in->val ? attr_in->val : "");
}

static long num(const ATTR *attr_in, int def, int lo, int hi) {
  char value[16];
  val(attr_in, value, sizeof value);
  long x = value[0] ? strtol(value, NULL, 10) : def;

  return x < lo ? lo : x > hi ? hi : x;
}

/* --- the elements --- */

static void search(CTUI_BUF *buf, const CTUI_WM_WEB_HOME *h,
                   const ATTR *attr_list, int arg_count) {
  char want[64];
  char size[8];

  val(attr(attr_list, arg_count, "site"), want, sizeof want);
  snprintf(size, sizeof size, "%ld",
           num(attr(attr_list, arg_count, "size"), 30, 4, 200));
  const CTUI_WM_SITES *sites = h->sites;
  const char *chosen = want[0] ? want : sites && sites->def ? sites->def : "";

  ctui_buf_printf(buf, "<form class=ctui-search action=\"about:search\" "
                       "method=get><select name=site>");
  for (int i = 0; sites && i < sites->n; i++) {
    const CTUI_WM_SITE *site = &sites->sites[i];
    ctui_buf_add(buf, "<option value=\"", 15);
    esc(buf, site->key);
    ctui_buf_printf(buf, "\"%s>",
                    !strcasecmp(site->key, chosen) ? " selected" : "");
    esc(buf, site->name);
    ctui_buf_add(buf, "</option>", 9);
  }

  ctui_buf_printf(buf,
                  "</select> <input name=q size=%s "
                  "placeholder=\"Search\"> <input type=submit "
                  "value=\"Search\"></form>",
                  size);
}

static void bookmarks(CTUI_BUF *buf, const CTUI_WM_WEB_HOME *h,
                      const ATTR *attr_list, int arg_count) {
  char folder[256];
  val(attr(attr_list, arg_count, "folder"), folder, sizeof folder);
  int from = 0;
  int to = h->nbookmarks;
  int base = 0;

  if (folder[0]) {
    from = to = 0;
    for (int i = 0; i < h->nbookmarks; i++) {
      const CTUI_WM_BOOKMARK *bookmark = &h->bookmarks[i];
      if (!bookmark->url && bookmark->title &&
          !strcmp(bookmark->title, folder)) {
        base = bookmark->depth + 1;
        from = to = i + 1;

        while (to < h->nbookmarks && h->bookmarks[to].depth >= base) {
          to++;
        }

        break;
      }
    }
  }

  if (from == to) {
    ctui_buf_printf(buf, "<p class=ctui-bookmarks>No bookmarks yet: "
                         "Ctrl+D bookmarks the page shown.</p>");
    return;
  }

  ctui_buf_printf(buf, "<ul class=ctui-bookmarks>");
  int depth = base;

  for (int i = from; i < to; i++) {
    const CTUI_WM_BOOKMARK *bookmark = &h->bookmarks[i];
    /* back out of the folders it isn't in (deeper than the folder
     * before it allows: as deep as that) */
    int level = bookmark->depth < base ? base : bookmark->depth;

    while (depth > level) {
      ctui_buf_printf(buf, "</ul></li>");
      depth--;
    }

    if (bookmark->url) {
      ctui_buf_add(buf, "<li><a href=\"", 13);
      esc(buf, bookmark->url);
      ctui_buf_add(buf, "\">", 2);
      esc(buf, bookmark->title && *bookmark->title ? bookmark->title
                                                   : bookmark->url);
      ctui_buf_add(buf, "</a></li>", 9);
    }

    else {
      ctui_buf_add(buf, "<li class=folder><b>", 20);
      esc(buf, bookmark->title ? bookmark->title : "");
      ctui_buf_add(buf, "</b><ul>", 8);
      /* its items one deeper: closed when one comes as shallow */
      depth++;
      int next = i + 1 < to ? h->bookmarks[i + 1].depth : base;

      if (next < depth) {
        ctui_buf_add(buf, "<li><i>(empty)</i></li>", 23);
      }
    }
  }

  while (depth > base) {
    ctui_buf_printf(buf, "</ul></li>");
    depth--;
  }

  ctui_buf_printf(buf, "</ul>");
}

/* how long ago, short */
static void ago(CTUI_BUF *buf, long long secs) {
  if (secs < 60) {
    ctui_buf_printf(buf, "just now");
  }

  else if (secs < 3600) {
    ctui_buf_printf(buf, "%lld min ago", secs / 60);
  }

  else if (secs < 86400) {
    ctui_buf_printf(buf, "%lld h ago", secs / 3600);
  }

  else {
    long long days = secs / 86400;
    ctui_buf_printf(buf, "%lld day%s ago", days, days == 1 ? "" : "s");
  }
}

static void recent(CTUI_BUF *buf, const CTUI_WM_WEB_HOME *h,
                   const ATTR *attr_list, int arg_count) {
  int want =
      (int)num(attr(attr_list, arg_count, "n"), 10, 1, CTUI_WM_WEB_RECENT_MAX);
  const CTUI_WM_WEB_RECENT *web_recent = h->recent;
  int shown = 0;

  for (int i = 0; web_recent && i < web_recent->n && shown < want; i++) {
    const CTUI_WM_WEB_RECENT_PAGE *page = &web_recent->p[i];
    if (strncasecmp(page->url, "http", 4)) {
      continue;
    }

    if (!shown++) {
      ctui_buf_printf(buf, "<ol class=ctui-recent>");
    }

    ctui_buf_add(buf, "<li><a href=\"", 13);
    esc(buf, page->url);
    ctui_buf_add(buf, "\">", 2);
    esc(buf, page->title);
    ctui_buf_add(buf, "</a> <span class=ctui-when>", 27);
    const char *host = strstr(page->url, "://");

    if (host) {
      host += 3;
      size_t len = strcspn(host, "/?#");
      char host_text[256];

      snprintf(host_text, sizeof host_text, "%.*s",
               (int)(len < 255 ? len : 255), host);
      esc(buf, host_text);
      ctui_buf_add(buf, " \xc2\xb7 ", 4);
    }

    ago(buf, h->now - page->when);
    ctui_buf_add(buf, "</span></li>", 12);
  }

  ctui_buf_printf(buf, shown ? "</ol>"
                             : "<p class=ctui-recent>Nothing yet: the pages "
                               "you visit show up here.</p>");
}

static void counter(CTUI_BUF *buf, const CTUI_WM_WEB_HOME *h,
                    const ATTR *attr_list, int arg_count) {
  int digits = (int)num(attr(attr_list, arg_count, "digits"), 6, 1, 18);
  long long number =
      h->hits_path ? ctui_wm_web_home_hit(h->hits_path) : h->hits;

  ctui_buf_printf(buf, "<span class=ctui-counter>%0*lld</span>", digits,
                  number);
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

  FILE *file = fopen(path, "rb");
  if (!file) {
    return NULL;
  }

  char *buf = malloc(INLINE_MAX + 1);
  size_t got = buf ? fread(buf, 1, INLINE_MAX + 1, file) : 0;

  fclose(file);
  if (!buf || got > INLINE_MAX) {
    free(buf);
    return NULL;
  }

  buf[got] = '\0';
  *len = got;
  return buf;
}

static const char *mime_of(const char *name) {
  static const struct {
    const char *ext, *type;
  } TYPES[] = {{".png", "image/png"},   {".gif", "image/gif"},
               {".jpg", "image/jpeg"},  {".jpeg", "image/jpeg"},
               {".webp", "image/webp"}, {".svg", "image/svg+xml"}};
  size_t nl = strlen(name);

  for (size_t i = 0; i < sizeof TYPES / sizeof *TYPES; i++) {
    size_t len = strlen(TYPES[i].ext);
    if (nl > len && !strcasecmp(name + nl - len, TYPES[i].ext)) {
      return TYPES[i].type;
    }
  }

  return NULL;
}

/* <link rel=stylesheet href=NAME> of the page's own: its sheet as a
 * <style>; 0 if it isn't one (the tag goes as it is) */
static int own_sheet(CTUI_BUF *buf, const CTUI_WM_WEB_HOME *h,
                     const ATTR *attr_list, int arg_count) {
  char rel[64];
  char href[512];

  val(attr(attr_list, arg_count, "rel"), rel, sizeof rel);
  val(attr(attr_list, arg_count, "href"), href, sizeof href);
  size_t len;
  char *css = strcasecmp(rel, "stylesheet") ? NULL : own_file(h, href, &len);

  if (!css) {
    return 0;
  }

  if (strstr(css, "</")) {
    free(css);
    return 0;
  }

  ctui_buf_add(buf, "<style>", 7);
  ctui_buf_add(buf, css, len);
  ctui_buf_add(buf, "</style>", 8);
  free(css);

  return 1;
}

/* <img src=NAME ...> of the page's own: the tag again, its src a data:
 * URI; 0 if it isn't one */
static int own_img(CTUI_BUF *buf, const CTUI_WM_WEB_HOME *h, const char *tag,
                   size_t text_len, const ATTR *attr_list, int arg_count) {
  const ATTR *src = attr(attr_list, arg_count, "src");
  char name[512];
  val(src, name, sizeof name);
  const char *type = mime_of(name);
  size_t len;
  char *data = type && src && src->val ? own_file(h, name, &len) : NULL;

  if (!data) {
    return 0;
  }

  size_t base64_len = ctui_util_base64_len(len);
  char *b64 = malloc(base64_len + 1);

  if (!b64 || ctui_util_base64_encode((const unsigned char *)data, len, b64,
                                      base64_len + 1) != base64_len) {
    free(data);
    free(b64);
    return 0;
  }

  /* the tag up to the value, the URI, the rest after it (its quote) */
  ctui_buf_add(buf, tag, (size_t)(src->val - tag));
  ctui_buf_printf(buf, "data:%s;base64,", type);
  ctui_buf_add(buf, b64, base64_len);
  const char *after = src->val + src->vlen;

  ctui_buf_add(buf, after, text_len - (size_t)(after - tag));
  free(data);
  free(b64);

  return 1;
}

/* --- expansion --- */

static int is_name(const char *text, size_t len, const char *name) {
  size_t text_len = strlen(name);
  return len >= text_len && !strncasecmp(text, name, text_len) &&
         (len == text_len || isspace((unsigned char)text[text_len]) ||
          text[text_len] == '/' || text[text_len] == '>');
}

/* 1 if html[0..len) has a <base> of its own */
static int has_base(const char *html, size_t len) {
  for (const char *text = html;
       (text = memchr(text, '<', len - (size_t)(text - html))); text++) {
    if (is_name(text + 1, len - (size_t)(text + 1 - html), "base")) {
      return 1;
    }
  }

  return 0;
}

void ctui_wm_web_home_expand(const char *html, size_t len,
                             const CTUI_WM_WEB_HOME *h, CTUI_BUF *out) {
  size_t i = 0;
  char base[4096];

  if (h->dir && !has_base(html, len) &&
      ctui_wm_url_of_path(h->dir, NULL, NULL, base, sizeof base - 1) == 0) {
    /* its links go from its folder: the pages of one's own beside it */
    ctui_buf_printf(out, "<base href=\"%s%s\">", base,
                    base[strlen(base) - 1] == '/' ? "" : "/");
  }

  while (i < len) {
    const char *found = memchr(html + i, '<', len - i);
    if (!found) {
      ctui_buf_add(out, html + i, len - i);
      break;
    }

    size_t at = (size_t)(found - html);
    ctui_buf_add(out, html + i, at - i);

    if (len - at >= 4 && !strncmp(found, "<!--", 4)) {
      /* a comment as it is: nothing in it expanded */
      const char *stop = NULL;
      for (size_t k = at + 4; k + 3 <= len && !stop; k++) {
        stop = !strncmp(html + k, "-->", 3) ? html + k + 3 : NULL;
      }

      size_t end = stop ? (size_t)(stop - html) : len;
      ctui_buf_add(out, found, end - at);
      i = end;
      continue;
    }

    const char *greater = memchr(found, '>', len - at);
    if (!greater) {
      ctui_buf_add(out, found, len - at);
      break;
    }

    size_t text_len = (size_t)(greater - found) + 1;
    const char *name = found + 1;
    size_t nl = text_len - 2;
    /* the tag's name, its attributes after it */
    static const char *const OURS[] = {"ctui-search", "ctui-bookmarks",
                                       "ctui-recent", "ctui-counter",
                                       "link",        "img"};
    int which = -1;
    int closing = nl && name[0] == '/';

    for (int k = 0; k < 6 && which < 0; k++) {
      which = is_name(name + closing, nl - closing, OURS[k]) ? k : -1;
    }

    ATTR attr_list[24];
    int arg_count = 0;
    int done = 1;

    if (which >= 0 && !closing) {
      size_t skip = strlen(OURS[which]);
      arg_count = attrs(name + skip, nl - skip, attr_list, 24);
    }

    if (which < 0 || (closing && which >= 4)) {
      done = 0;
    }

    else if (closing) {
      /* closing tags of ours: nothing */
    }

    else if (which == 0) {
      search(out, h, attr_list, arg_count);
    }

    else if (which == 1) {
      bookmarks(out, h, attr_list, arg_count);
    }

    else if (which == 2) {
      recent(out, h, attr_list, arg_count);
    }

    else if (which == 3) {
      counter(out, h, attr_list, arg_count);
    }

    else if (which == 4) {
      done = own_sheet(out, h, attr_list, arg_count);
    }

    else {
      done = own_img(out, h, found, text_len, attr_list, arg_count);
    }

    if (!done) {
      ctui_buf_add(out, found, text_len);
    }

    i = at + text_len;
  }

  ctui_buf_add(out, "", 0);
}

/* --- about:search --- */

/* text[0..len) urlencoded ('+' a space, %XX) into out */
static void unquote(const char *text, size_t len, char *out, size_t cap) {
  size_t slot = 0;
  for (size_t i = 0; i < len && slot + 1 < cap; i++) {
    if (text[i] == '+') {
      out[slot++] = ' ';
    }

    else if (text[i] == '%' && i + 2 < len &&
             isxdigit((unsigned char)text[i + 1]) &&
             isxdigit((unsigned char)text[i + 2])) {
      char hex_pair[3] = {text[i + 1], text[i + 2], 0};
      out[slot++] = (char)strtol(hex_pair, NULL, 16);
      i += 2;
    }

    else {
      out[slot++] = text[i];
    }
  }

  out[slot] = '\0';
}

int ctui_wm_web_home_search(const char *url, const CTUI_WM_SITES *sites,
                            char *out, size_t cap) {
  if (strncasecmp(url, "about:search", 12) || (url[12] && url[12] != '?')) {
    return -1;
  }

  char key[64] = "";
  char query[2048] = "";

  for (const char *cur = url[12] ? url + 13 : url + 12; *cur;) {
    size_t len = strcspn(cur, "&#");
    const char *equals = memchr(cur, '=', len);

    if (equals) {
      size_t key_len = (size_t)(equals - cur);
      if (key_len == 4 && !strncmp(cur, "site", 4)) {
        unquote(equals + 1, len - key_len - 1, key, sizeof key);
      }

      else if (key_len == 1 && *cur == 'q') {
        unquote(equals + 1, len - key_len - 1, query, sizeof query);
      }
    }

    cur += len;
    if (*cur != '&') {
      break;
    }

    cur++;
  }

  const CTUI_WM_SITE *site =
      key[0] ? ctui_wm_sites_find(sites, key, strlen(key)) : NULL;
  site = site ? site : ctui_wm_sites_default(sites);
  return site ? ctui_wm_sites_url(site, query, out, cap) : -1;
}

long long ctui_wm_web_home_hit(const char *path) {
  long long count = 0;
  FILE *file = fopen(path, "r");

  if (file) {
    if (fscanf(file, "%lld", &count) != 1 || count < 0) {
      count = 0;
    }

    fclose(file);
  }

  count++;
  file = fopen(path, "w");

  if (file) {
    fprintf(file, "%lld\n", count);
    fclose(file);
  }

  return count;
}
