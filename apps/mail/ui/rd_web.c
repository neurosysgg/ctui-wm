/* ctui-mail's reader: the open message's body as a web page (webview/webview.h)
 * -- drawn as ctui-web draws a page, its inline (cid:) pictures from the
 * message's own parts, its remote content (pictures, style sheets on the
 * web) only once the reader says so (remote.h). */
#define _GNU_SOURCE

#include "remote.h"
#include "ui/reader_internal.h"

#include "http.h"
#include "net.h"
#include "web/cache.h"
#include "webview/webview.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

CTUI_WM_WEBVIEW g_wv;

static const CTUI_WM_NET_OPS NET = {.http = ctui_wm_net_http,
                                    .header = ctui_wm_http_reply_header,
                                    .http_stream = ctui_wm_net_http_stream};

static CTUI_WM_FETCH *g_fx;
static CTUI_WM_MAIL_REMOTE g_senders; /* those said yes to, always */
static int g_allowed;                 /* the shown message's said yes to */
static int g_said;                    /* its blocked content mentioned */
/* the body shown, kept to show again once its remote content may come */
static char *g_body;
static size_t g_len;
static int g_body_html;
/* the message's inline pictures: a part's bytes (decoded) by its index in
 * g_head.parts, NULL none */
static CTUI_WM_BUF *g_res;
static int g_nres;
/* the box: this message, its sender always, not now */
static int g_asking;
static char g_ask_text[512];

static int remote_ok(void *ctx, const char *url) {
  (void)ctx;
  (void)url;
  return g_allowed || ctui_wm_mail_remote_has(&g_senders, g_head.from);
}

static int hexv(int c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}

/* cid:NAME: the message's part with that Content-ID */
static int own_bytes(void *ctx, const char *url, const char **body,
                     size_t *len) {
  (void)ctx;
  if (strncasecmp(url, "cid:", 4)) {
    return -1;
  }
  /* RFC 2392: percent-encoded */
  char cid[256];
  size_t n = 0;
  for (const char *s = url + 4; *s && n + 1 < sizeof cid; s++) {
    int hi = *s == '%' ? hexv(s[1]) : -1, lo = hi >= 0 ? hexv(s[2]) : -1;
    if (lo >= 0) {
      cid[n++] = (char)(hi << 4 | lo);
      s += 2;
    } else {
      cid[n++] = *s;
    }
  }
  cid[n] = '\0';
  for (int i = 0; i < g_nres && i < g_head.parts.n; i++) {
    if (g_res[i].s && !strcmp(g_head.parts.p[i].cid, cid)) {
      *body = g_res[i].s;
      *len = g_res[i].len;
      return 0;
    }
  }
  return -1;
}

static int on_fetch(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  CTUI_WM_FETCHED r;
  while (ctui_wm_fetch_take(g_fx, &r)) {
    if (!ctui_wm_webview_take(&g_wv, &r)) {
      ctui_wm_fetched_free(&r);
    }
  }
  return 1;
}

int ctui_wm_mail_web_init(void) {
  char dir[4096], path[4096];
  g_fx = ctui_wm_fetch_new(
      &NET, 4, ctui_wm_cache_dir(dir, sizeof dir) == 0 ? dir : NULL);
  if (!g_fx) {
    return -1;
  }
  ctui_wm_mail_remote_load(
      &g_senders,
      ctui_wm_mail_remote_path(path, sizeof path) == 0 ? path : NULL);
  ctui_wm_webview_init(&g_wv, &g_sh, g_fx, 0);
  /* a mail is shown whole, its remote content only when allowed */
  g_wv.page.reader = 0;
  g_wv.page.may = remote_ok;
  g_wv.page.bytes = own_bytes;
  return 0;
}

void ctui_wm_mail_web_start(int cols, int rows) {
  ctui_wm_webview_start(&g_wv, cols, rows);
  ctui_io_watch(ctui_wm_fetch_fd(g_fx), CTUI_IO_READ, &g_status_w, on_fetch);
}

static void res_free(void) {
  for (int i = 0; i < g_nres; i++) {
    free(g_res[i].s);
  }
  free(g_res);
  g_res = NULL;
  g_nres = 0;
}

void ctui_wm_mail_web_free(void) {
  res_free();
  free(g_body);
  g_body = NULL;
  ctui_wm_webview_free(&g_wv);
  ctui_wm_fetch_free(g_fx);
  g_fx = NULL;
  ctui_wm_mail_remote_free(&g_senders);
}

void ctui_wm_mail_web_resource(int part, char *bytes, size_t len) {
  if (part < 0 || part >= g_head.parts.n) {
    free(bytes);
    return;
  }
  if (g_nres < g_head.parts.n) {
    CTUI_WM_BUF *g = realloc(g_res, (size_t)g_head.parts.n * sizeof *g);
    if (!g) {
      free(bytes);
      return;
    }
    memset(g + g_nres, 0, (size_t)(g_head.parts.n - g_nres) * sizeof *g);
    g_res = g;
    g_nres = g_head.parts.n;
  }
  free(g_res[part].s);
  g_res[part] = (CTUI_WM_BUF){.s = bytes, .len = len, .cap = len};
}

/* the message's address for its page: mid: (RFC 2392) and its Message-ID
 * -- not the web, not a file: its links and pictures resolve only when
 * they're absolute */
static void page_url(char *out, size_t cap) {
  const char *id = g_head.message_id ? g_head.message_id : "";
  while (*id == '<' || *id == ' ') {
    id++;
  }
  size_t n = strcspn(id, "> ");
  snprintf(out, cap, "mid:%.*s", (int)(n ? n : 8), n ? id : "ctui-mail");
}

static void show(void) {
  char url[512];
  page_url(url, sizeof url);
  ctui_wm_page_clear(&g_wv.page);
  if (g_body) {
    ctui_wm_page_show(&g_wv.page, url, g_body, g_len,
                      g_body_html ? "text/html; charset=utf-8"
                                  : "text/plain; charset=utf-8");
  }
  if (g_wv.page.blocked && !g_said) {
    g_said = 1;
    ctui_wm_mail_rd_status(0,
                           "remote content blocked (%d): L loads it, for this "
                           "mail or always from its sender",
                           g_wv.page.blocked);
  }
}

void ctui_wm_mail_web_show(const char *body, size_t len, int html) {
  char *b = malloc(len + 1);
  if (!b) {
    ctui_wm_mail_rd_status(1, "out of memory");
    return;
  }
  memcpy(b, body, len);
  b[len] = '\0';
  free(g_body);
  g_body = b;
  g_len = len;
  g_body_html = html;
  show();
}

void ctui_wm_mail_web_clear(void) {
  free(g_body);
  g_body = NULL;
  g_len = 0;
  g_allowed = g_said = 0;
  res_free();
  ctui_wm_webview_stop(&g_wv);
  ctui_wm_page_clear(&g_wv.page);
  ctui_wm_webview_hide(&g_wv);
}

void ctui_wm_mail_web_draw(CTUI_WIDGET *body, CTUI_COMPOSITOR *comp) {
  ctui_wm_webview_layout(&g_wv);
  ctui_wm_webview_draw(&g_wv, body, comp);
}

void ctui_wm_mail_web_hide(void) { ctui_wm_webview_hide(&g_wv); }

/* --- L: the remote content box --- */

void ctui_wm_mail_web_ask(void) {
  if (!g_body || !g_body_html) {
    ctui_wm_mail_rd_status(0, "no message with remote content open");
    return;
  }
  if (remote_ok(NULL, NULL)) {
    ctui_wm_mail_rd_status(0, "its remote content loads already");
    return;
  }
  if (!g_wv.page.blocked) {
    /* pictures are only fetched where they're drawn (a look, in kitty) */
    ctui_wm_mail_rd_status(0, "nothing on the web to load here");
    return;
  }
  char addr[320];
  int has = ctui_wm_mail_remote_addr(g_head.from, addr, sizeof addr) == 0;
  snprintf(g_ask_text, sizeof g_ask_text,
           "This mail has %d picture%s or style sheet%s on the web. Fetching "
           "them tells %s when and where it was read.",
           g_wv.page.blocked, g_wv.page.blocked == 1 ? "" : "s",
           g_wv.page.blocked == 1 ? "" : "s", has ? addr : "its sender");
  g_asking = 1;
  g_dlg =
      (CTUI_DIALOG){.open = 1,
                    .title = "Remote content",
                    .text = g_ask_text,
                    .buttons = {"This mail", "Always from sender", "Not now"},
                    .button_count = has ? 3 : 2,
                    .focus = 0,
                    .progress = -1,
                    .width = 56,
                    .style = &g_sh.style};
  if (!has) {
    g_dlg.buttons[1] = "Not now";
  }
}

static void ask_done(int button) {
  g_asking = 0;
  int always = g_dlg.button_count == 3 && button == 1;
  if (button != 0 && !always) {
    return;
  }
  if (always && ctui_wm_mail_remote_add(&g_senders, g_head.from) != 0) {
    ctui_wm_mail_rd_status(1, "can't keep the sender: %s",
                           g_senders.path[0] ? g_senders.path : "no file");
  } else if (always) {
    char addr[320];
    ctui_wm_mail_remote_addr(g_head.from, addr, sizeof addr);
    ctui_wm_mail_rd_status(0, "remote content loads from %s from now on", addr);
  } else {
    ctui_wm_mail_rd_status(0, "loading this mail's remote content");
  }
  g_allowed = 1;
  /* shown again, its place kept: what was blocked is asked for now */
  int top = g_wv.page.view.top, sel = g_wv.page.view.sel;
  show();
  ctui_wm_markup_view_place(&g_wv.page.view, top, sel);
}

int ctui_wm_mail_web_busy(void) { return g_asking; }

int ctui_wm_mail_web_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int r = ctui_dialog_key(&g_dlg, kp);
  if (r == CTUI_DIALOG_CHOSEN || r == CTUI_DIALOG_CANCEL) {
    ask_done(r == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
  }
  return 1;
}

int ctui_wm_mail_web_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  int r = ctui_dialog_mouse(&g_dlg, m);
  if (r == CTUI_DIALOG_CHOSEN || r == CTUI_DIALOG_CANCEL) {
    ask_done(r == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
  }
  return 1;
}
