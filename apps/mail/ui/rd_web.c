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

static const CTUI_WM_NET_OPS NET = {.http = cserve_net_http,
                                    .header = cserve_http_reply_header,
                                    .http_stream = cserve_net_http_stream};

/* the body shown, kept to show again once its remote content may come */
/* the message's inline pictures: a part's bytes (decoded) by its index in
 * g_head.parts, NULL none */
/* the box: this message, its sender always, not now */

static int remote_ok(void *ctx, const char *url) {
  MAIL_UI *ui = ctx;
  (void)url;
  return ui->web.allowed ||
         ctui_wm_mail_remote_has(&ui->web.senders, ui->head.from);
}

static int hexv(int ch) {
  return ch >= '0' && ch <= '9'   ? ch - '0'
         : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
         : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                  : -1;
}

/* cid:NAME: the message's part with that Content-ID */
static int own_bytes(void *ctx, const char *url, const char **body,
                     size_t *len) {
  MAIL_UI *ui = ctx;
  if (strncasecmp(url, "cid:", 4)) {
    return -1;
  }

  /* RFC 2392: percent-encoded */
  char cid[256];
  size_t count = 0;

  for (const char *text = url + 4; *text && count + 1 < sizeof cid; text++) {
    int hi = *text == '%' ? hexv(text[1]) : -1;
    int lo = hi >= 0 ? hexv(text[2]) : -1;

    if (lo >= 0) {
      cid[count++] = (char)(hi << 4 | lo);
      text += 2;
    }

    else {
      cid[count++] = *text;
    }
  }

  cid[count] = '\0';
  for (int i = 0; i < ui->web.nres && i < ui->head.parts.n; i++) {
    if (ui->web.res[i].s && !strcmp(ui->head.parts.p[i].cid, cid)) {
      *body = ui->web.res[i].s;
      *len = ui->web.res[i].len;
      return 0;
    }
  }

  return -1;
}

static int on_fetch(CTUI_WIDGET *self, CTUI_EVENT *event) {
  MAIL_UI *ui = self->widget_data;
  (void)event;
  CTUI_WM_FETCHED fetched;

  while (ctui_wm_fetch_take(ui->web.fx, &fetched)) {
    if (!ctui_wm_webview_take(&ui->wv, &fetched)) {
      ctui_wm_fetched_free(&fetched);
    }
  }

  return 1;
}

int ctui_wm_mail_web_init(MAIL_UI *ui) {
  char dir[4096];
  char path[4096];

  ui->web.fx = ctui_wm_fetch_new(
      &NET, 4, ctui_wm_cache_dir(dir, sizeof dir) == 0 ? dir : NULL);
  if (!ui->web.fx) {
    return -1;
  }

  ctui_wm_mail_remote_load(
      &ui->web.senders,
      ctui_wm_mail_remote_path(path, sizeof path) == 0 ? path : NULL);
  ctui_wm_webview_init(&ui->wv, &ui->views, ui->sh, ui->web.fx, 0);
  /* a mail is shown whole, its remote content only when allowed */
  ui->wv.page.reader = 0;
  ui->wv.page.may = remote_ok;
  ui->wv.page.may_ctx = ui;
  ui->wv.page.bytes = own_bytes;
  ui->wv.page.bytes_ctx = ui;

  return 0;
}

void ctui_wm_mail_web_start(MAIL_UI *ui, int cols, int rows) {
  ctui_wm_webview_start(&ui->wv, cols, rows);
  ctui_io_watch(ctui_wm_fetch_fd(ui->web.fx), CTUI_IO_READ, &ui->status_w,
                on_fetch);
}

static void res_free(MAIL_UI *ui) {
  for (int i = 0; i < ui->web.nres; i++) {
    free(ui->web.res[i].s);
  }

  free(ui->web.res);
  ui->web.res = NULL;
  ui->web.nres = 0;
}

void ctui_wm_mail_web_free(MAIL_UI *ui) {
  res_free(ui);
  free(ui->web.body);
  ui->web.body = NULL;
  ctui_wm_webview_free(&ui->wv);
  ctui_wm_fetch_free(ui->web.fx);
  ui->web.fx = NULL;
  ctui_wm_mail_remote_free(&ui->web.senders);
}

void ctui_wm_mail_web_resource(MAIL_UI *ui, int part, char *bytes, size_t len) {
  if (part < 0 || part >= ui->head.parts.n) {
    free(bytes);
    return;
  }

  if (ui->web.nres < ui->head.parts.n) {
    CTUI_BUF *buf =
        realloc(ui->web.res, (size_t)ui->head.parts.n * sizeof *buf);
    if (!buf) {
      free(bytes);
      return;
    }

    memset(buf + ui->web.nres, 0,
           (size_t)(ui->head.parts.n - ui->web.nres) * sizeof *buf);
    ui->web.res = buf;
    ui->web.nres = ui->head.parts.n;
  }

  free(ui->web.res[part].s);
  ui->web.res[part] = (CTUI_BUF){.s = bytes, .len = len, .cap = len};
}

/* the message's address for its page: mid: (RFC 2392) and its Message-ID
 * -- not the web, not a file: its links and pictures resolve only when
 * they're absolute */
static void page_url(MAIL_UI *ui, char *out, size_t cap) {
  const char *id = ui->head.message_id ? ui->head.message_id : "";
  while (*id == '<' || *id == ' ') {
    id++;
  }

  size_t len = strcspn(id, "> ");
  snprintf(out, cap, "mid:%.*s", (int)(len ? len : 8), len ? id : "ctui-mail");
}

static void show(MAIL_UI *ui) {
  char url[512];
  page_url(ui, url, sizeof url);
  ctui_wm_page_clear(&ui->wv.page);

  if (ui->web.body) {
    ctui_wm_page_show(&ui->wv.page, url, ui->web.body, ui->web.len,
                      ui->web.body_html ? "text/html; charset=utf-8"
                                        : "text/plain; charset=utf-8");
  }

  if (ui->wv.page.blocked && !ui->web.said) {
    ui->web.said = 1;
    ctui_wm_mail_rd_status(ui, 0,
                           "remote content blocked (%d): L loads it, for this "
                           "mail or always from its sender",
                           ui->wv.page.blocked);
  }
}

void ctui_wm_mail_web_show(MAIL_UI *ui, const char *body, size_t len,
                           int html) {
  char *buf = malloc(len + 1);
  if (!buf) {
    ctui_wm_mail_rd_status(ui, 1, "out of memory");
    return;
  }

  memcpy(buf, body, len);
  buf[len] = '\0';
  free(ui->web.body);
  ui->web.body = buf;
  ui->web.len = len;
  ui->web.body_html = html;
  show(ui);
}

void ctui_wm_mail_web_clear(MAIL_UI *ui) {
  free(ui->web.body);
  ui->web.body = NULL;
  ui->web.len = 0;
  ui->web.allowed = ui->web.said = 0;
  res_free(ui);
  ctui_wm_webview_stop(&ui->wv);
  ctui_wm_page_clear(&ui->wv.page);
  ctui_wm_webview_hide(&ui->wv);
}

void ctui_wm_mail_web_draw(MAIL_UI *ui, CTUI_WIDGET *body,
                           CTUI_COMPOSITOR *comp) {
  ctui_wm_webview_layout(&ui->wv);
  ctui_wm_webview_draw(&ui->wv, body, comp);
}

void ctui_wm_mail_web_hide(MAIL_UI *ui) { ctui_wm_webview_hide(&ui->wv); }

/* --- L: the remote content box --- */

void ctui_wm_mail_web_ask(MAIL_UI *ui) {
  if (!ui->web.body || !ui->web.body_html) {
    ctui_wm_mail_rd_status(ui, 0, "no message with remote content open");
    return;
  }

  if (remote_ok(ui, NULL)) {
    ctui_wm_mail_rd_status(ui, 0, "its remote content loads already");
    return;
  }

  if (!ui->wv.page.blocked) {
    /* pictures are only fetched where they're drawn (a look, in kitty) */
    ctui_wm_mail_rd_status(ui, 0, "nothing on the web to load here");
    return;
  }

  char addr[320];
  int has = ctui_wm_mail_remote_addr(ui->head.from, addr, sizeof addr) == 0;

  snprintf(ui->web.ask_text, sizeof ui->web.ask_text,
           "This mail has %d picture%s or style sheet%s on the web. Fetching "
           "them tells %s when and where it was read.",
           ui->wv.page.blocked, ui->wv.page.blocked == 1 ? "" : "s",
           ui->wv.page.blocked == 1 ? "" : "s", has ? addr : "its sender");
  ui->web.asking = 1;
  ui->dlg =
      (CTUI_DIALOG){.open = 1,
                    .title = "Remote content",
                    .text = ui->web.ask_text,
                    .buttons = {"This mail", "Always from sender", "Not now"},
                    .button_count = has ? 3 : 2,
                    .focus = 0,
                    .progress = -1,
                    .width = 56,
                    .style = &ui->sh->style};

  if (!has) {
    ui->dlg.buttons[1] = "Not now";
  }
}

static void ask_done(MAIL_UI *ui, int button) {
  ui->web.asking = 0;
  int always = ui->dlg.button_count == 3 && button == 1;

  if (button != 0 && !always) {
    return;
  }

  if (always && ctui_wm_mail_remote_add(&ui->web.senders, ui->head.from) != 0) {
    ctui_wm_mail_rd_status(ui, 1, "can't keep the sender: %s",
                           ui->web.senders.path[0] ? ui->web.senders.path
                                                   : "no file");
  }

  else if (always) {
    char addr[320];
    ctui_wm_mail_remote_addr(ui->head.from, addr, sizeof addr);
    ctui_wm_mail_rd_status(ui, 0, "remote content loads from %s from now on",
                           addr);
  }

  else {
    ctui_wm_mail_rd_status(ui, 0, "loading this mail's remote content");
  }

  ui->web.allowed = 1;
  /* shown again, its place kept: what was blocked is asked for now */
  int top = ui->wv.page.view.top;
  int sel = ui->wv.page.view.sel;

  show(ui);
  ctui_wm_markup_view_place(&ui->wv.page.view, top, sel);
}

int ctui_wm_mail_web_busy(MAIL_UI *ui) { return ui->web.asking; }

int ctui_wm_mail_web_key(MAIL_UI *ui,
                         const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  int result = ctui_dialog_key(&ui->dlg, keypress);
  if (result == CTUI_DIALOG_CHOSEN || result == CTUI_DIALOG_CANCEL) {
    ask_done(ui, result == CTUI_DIALOG_CHOSEN ? ui->dlg.focus : -1);
  }

  return 1;
}

int ctui_wm_mail_web_mouse(MAIL_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  int result = ctui_dialog_mouse(&ui->dlg, mouse);
  if (result == CTUI_DIALOG_CHOSEN || result == CTUI_DIALOG_CANCEL) {
    ask_done(ui, result == CTUI_DIALOG_CHOSEN ? ui->dlg.focus : -1);
  }

  return 1;
}
