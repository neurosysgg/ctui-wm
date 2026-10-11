/* ctui-mail's compose screen (PLAN.md "Sending, planned", c2): From, To,
 * Cc, Bcc, Subject and the body, over the reader while open. A new mail,
 * a reply (to all), a forward; sent on a thread of its own, then its copy
 * kept in the account's Sent and the original marked answered or
 * forwarded. Kept as a draft a moment after typing stops; one left behind
 * is offered back at the next new mail. */
#define _GNU_SOURCE

#include "ui/reader_internal.h"

#include "compose.h"
#include "drafts.h"
#include "send.h"

#include "markup/markup.h"
#include "widgets/editor.h"

#include "widgets/dialog.h"
#include "widgets/entry.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#define LABEL_W 9   /* "Subject" and a gap */
#define HEAD_ROWS 5 /* From, To, Cc, Bcc, Subject */
#define SAVE_AFTER_MS 2000

enum { F_FROM, F_TO, F_CC, F_BCC, F_SUBJECT, F_BODY };
static const char *const LABEL[] = {"From", "To", "Cc", "Bcc", "Subject"};

enum { DLG_NONE, DLG_CLOSE, DLG_RECOVER, DLG_NO_SUBJECT };

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static CTUI_ENTRY *entry(MAIL_UI *ui, int field) {
  return field >= F_TO && field <= F_SUBJECT ? &ui->wr.e[field - F_TO] : NULL;
}

static int can_send(MAIL_UI *ui, int acc) {
  return acc >= 0 && acc < ui->nacc && ui->acc[acc].a->smtp.type[0];
}

/* the open message's text for quoting: its plain parts, else its HTML
 * laid out as text. A new string, or NULL */
static char *message_text(MAIL_UI *ui) {
  CTUI_BUF b = {0};
  const char *html = NULL;
  for (int i = 0; ui->text && i < ui->head.parts.n; i++) {
    const CTUI_WM_MAIL_PART *p = &ui->head.parts.p[i];
    if (!ui->text[i] || !p->show) {
      continue;
    }
    if (!strcmp(p->subtype, "plain")) {
      if (b.len) {
        ctui_buf_add(&b, "\n\n", 2);
      }
      ctui_buf_add(&b, ui->text[i], strlen(ui->text[i]));
    } else if (!strcmp(p->subtype, "html") && !html) {
      html = ui->text[i];
    }
  }
  if (b.len || !html) {
    return b.s ? b.s : strdup("");
  }
  CTUI_WM_MARKUP *doc = ctui_wm_markup_html(html, strlen(html));
  CTUI_WM_MARKUP_LINES l = {0};
  if (doc && ctui_wm_markup_layout(doc, 76, &l) == 0) {
    for (int i = 0; i < l.nlines; i++) {
      const CTUI_WM_MARKUP_LINE *ln = &l.lines[i];
      for (uint32_t r = ln->run; r < ln->run + ln->nrun; r++) {
        ctui_buf_add(&b, l.text + l.runs[r].off, l.runs[r].len);
      }
      ctui_buf_add(&b, "\n", 1);
    }
    ctui_wm_markup_lines_free(&l);
  }
  ctui_wm_markup_free(doc);
  return b.s ? b.s : strdup("");
}

/* a sender as a quote names them: "Anna Berg" from "Anna Berg <a@b>" */
static void who(const char *from, char *out, size_t cap) {
  CTUI_WM_MAIL_ADDR *v = NULL;
  int n = 0;
  char err[64];
  ctui_wm_mail_addrs(from, &v, &n, err, sizeof err);
  snprintf(out, cap, "%s", n ? (v[0].name[0] ? v[0].name : v[0].addr) : from);
  free(v);
}

static void entries_init(MAIL_UI *ui) {
  char *bufs[] = {ui->wr.to, ui->wr.cc, ui->wr.bcc, ui->wr.subject};
  size_t caps[] = {sizeof ui->wr.to, sizeof ui->wr.cc, sizeof ui->wr.bcc,
                   sizeof ui->wr.subject};
  static const char *const hint[] = {"who it goes to (a, b, Name <c@d>)", NULL,
                                     "copies nobody else sees", NULL};
  for (int i = 0; i < 4; i++) {
    ui->wr.e[i] = (CTUI_ENTRY){.buf = bufs[i],
                               .cap = caps[i],
                               .cursor = strlen(bufs[i]),
                               .placeholder = hint[i],
                               .style = &ui->sh->style};
  }
}

static void touched(MAIL_UI *ui) {
  ui->wr.dirty = 1;
  ui->wr.changed_at = now_ms();
}

static void draft_fill(MAIL_UI *ui, CTUI_WM_MAIL_UNSENT *d) {
  memset(d, 0, sizeof *d);
  snprintf(d->account, sizeof d->account, "%s", ui->acc[ui->wr.acc].a->id);
  d->to = ui->wr.to;
  d->cc = ui->wr.cc;
  d->bcc = ui->wr.bcc;
  d->subject = ui->wr.subject;
  d->body = (char *)ctui_wm_editor_text(&ui->wr.body);
  d->in_reply_to = ui->wr.in_reply_to;
  d->references = ui->wr.references;
  d->kind = ui->wr.kind;
  snprintf(d->orig_box, sizeof d->orig_box, "%s", ui->wr.orig_box);
  d->orig_uid = ui->wr.orig_uid;
}

static void draft_save(MAIL_UI *ui) {
  if (!ui->wr.dir[0] &&
      ctui_wm_mail_drafts_dir(ui->wr.dir, sizeof ui->wr.dir) != 0) {
    return;
  }
  if (!ui->wr.draft[0]) {
    ctui_wm_mail_draft_path(ui->wr.dir, ui->wr.draft, sizeof ui->wr.draft);
  }
  CTUI_WM_MAIL_UNSENT d;
  draft_fill(ui, &d);
  if (ctui_wm_mail_draft_save(ui->wr.draft, &d) == 0) {
    ui->wr.dirty = 0;
  } else {
    ctui_logf(E_WRN, "[CTUI_WM:MAIL] - %s: the draft wasn't saved\n",
              ui->wr.draft);
  }
}

static int on_timer(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  MAIL_UI *ui = self->widget_data;
  (void)ev;
  if (ui->writing && ui->wr.dirty && !ui->wr.sending &&
      now_ms() - ui->wr.changed_at >= SAVE_AFTER_MS) {
    draft_save(ui);
  }
  return 0;
}

static void writer_close(MAIL_UI *ui, int keep_draft) {
  if (ui->wr.timer) {
    ctui_timer_cancel(ui->wr.timer);
    ui->wr.timer = NULL;
  }
  if (keep_draft && ui->wr.dirty) {
    draft_save(ui);
  } else if (!keep_draft && ui->wr.draft[0]) {
    unlink(ui->wr.draft);
  }
  ctui_wm_editor_free(&ui->wr.body);
  free(ui->wr.in_reply_to);
  free(ui->wr.references);
  ctui_wm_mail_built_free(&ui->wr.built);
  memset(&ui->wr, 0, sizeof ui->wr);
  ui->writing = 0;
  ui->dlg.open = 0;
  ctui_wm_mail_rd_title(ui);
}

/* the screen set up for kind, with what's filled in */
static void writer_open(MAIL_UI *ui, int kind, int acc, const char *to,
                        const char *cc, const char *subject, const char *body,
                        size_t cursor) {
  memset(&ui->wr, 0, sizeof ui->wr);
  ui->wr.kind = kind;
  ui->wr.acc = acc;
  ui->wr.orig_acc = -1;
  snprintf(ui->wr.to, sizeof ui->wr.to, "%s", to ? to : "");
  snprintf(ui->wr.cc, sizeof ui->wr.cc, "%s", cc ? cc : "");
  snprintf(ui->wr.subject, sizeof ui->wr.subject, "%s", subject ? subject : "");
  entries_init(ui);
  ctui_wm_editor_init(&ui->wr.body, &ui->sh->style);
  ui->wr.body.placeholder = "Write here; ctrl+Enter sends";
  ctui_wm_editor_set(&ui->wr.body, body ? body : "", cursor);
  ui->wr.body.changed = 0;
  ui->wr.focus = ui->wr.to[0] ? F_BODY : F_TO;
  ui->wr.timer = ctui_timer_register(1000, &ui->write_w, on_timer);
  ui->writing = 1;
  ctui_wm_appshell_title(kind == CTUI_WM_MAIL_DRAFT_REPLY     ? "Mail · Reply"
                         : kind == CTUI_WM_MAIL_DRAFT_FORWARD ? "Mail · Forward"
                                                              : "Mail · New");
}

static int account_by_id(MAIL_UI *ui, const char *id) {
  for (int i = 0; i < ui->nacc; i++) {
    if (!strcmp(ui->acc[i].a->id, id)) {
      return i;
    }
  }
  return -1;
}

static void recover(MAIL_UI *ui) {
  CTUI_WM_MAIL_UNSENT d;
  if (ctui_wm_mail_draft_load(ui->wr.recover, &d) != 0) {
    ctui_wm_mail_rd_status(ui, 1, "the draft can't be read");
    return;
  }
  int acc = account_by_id(ui, d.account);
  acc = can_send(ui, acc) ? acc : ui->wr.acc;
  char path[4200];
  snprintf(path, sizeof path, "%s", ui->wr.recover);
  writer_close(ui, 1);
  writer_open(ui, d.kind, acc, d.to, d.cc, d.subject, d.body, 0);
  snprintf(ui->wr.bcc, sizeof ui->wr.bcc, "%s", d.bcc);
  ui->wr.e[2].cursor = strlen(ui->wr.bcc);
  ui->wr.in_reply_to = d.in_reply_to[0] ? strdup(d.in_reply_to) : NULL;
  ui->wr.references = d.references[0] ? strdup(d.references) : NULL;
  snprintf(ui->wr.orig_box, sizeof ui->wr.orig_box, "%s", d.orig_box);
  ui->wr.orig_uid = d.orig_uid;
  ui->wr.orig_acc = d.orig_uid ? acc : -1;
  snprintf(ui->wr.draft, sizeof ui->wr.draft, "%s",
           path); /* saved over from now */
  ctui_wm_mail_draft_free(&d);
  ctui_wm_mail_rd_status(ui, 0, "the draft is back");
}

static void dialog(MAIL_UI *ui, int which, const char *title, const char *text,
                   const char *b0, const char *b1, const char *b2) {
  ui->wr.dlg = which;
  snprintf(ui->wr.dlg_text, sizeof ui->wr.dlg_text, "%s", text);
  ui->dlg = (CTUI_DIALOG){.open = 1,
                          .title = title,
                          .text = ui->wr.dlg_text,
                          .buttons = {b0, b1, b2},
                          .button_count = b2 ? 3 : 2,
                          .progress = -1,
                          .width = 52,
                          .style = &ui->sh->style};
}

void ctui_wm_mail_wr_start(MAIL_UI *ui, int kind) {
  if (ui->writing) {
    return;
  }
  int acc = can_send(ui, ui->cur) ? ui->cur : -1;
  for (int i = 0; acc < 0 && i < ui->nacc; i++) {
    acc = can_send(ui, i) ? i : -1;
  }
  if (acc < 0) {
    ctui_wm_mail_rd_status(ui, 1, "no account has an outgoing server");
    return;
  }
  if (kind == WR_NEW) {
    writer_open(ui, CTUI_WM_MAIL_DRAFT_NEW, acc, NULL, NULL, NULL, NULL, 0);
    char dir[4096], newest[4200];
    if (ctui_wm_mail_drafts_dir(dir, sizeof dir) == 0 &&
        ctui_wm_mail_drafts_newest(dir, newest, sizeof newest) > 0) {
      CTUI_WM_MAIL_UNSENT d;
      if (ctui_wm_mail_draft_load(newest, &d) == 0) {
        char text[600], when[32];
        time_t t = (time_t)d.saved;
        struct tm tm;
        localtime_r(&t, &tm);
        strftime(when, sizeof when, "%a %d %b, %H:%M", &tm);
        snprintf(text, sizeof text,
                 "A mail you were writing (%s%s%s, %s) "
                 "was left. Go on with it?",
                 d.subject[0] ? "\"" : "",
                 d.subject[0] ? d.subject
                              : "no "
                                "subject",
                 d.subject[0] ? "\"" : "", when);
        snprintf(ui->wr.recover, sizeof ui->wr.recover, "%s", newest);
        dialog(ui, DLG_RECOVER, "A draft", text, "Go on with it",
               "Throw it away", "Later");
        ctui_wm_mail_draft_free(&d);
      }
    }
    return;
  }
  if (!ui->view || !ui->head_have || ui->body_loading) {
    ctui_wm_mail_rd_status(ui, 0,
                           ui->view ? "still reading it"
                                    : "open a mail "
                                      "first");
    return;
  }
  char *text = message_text(ui);
  char subject[1024];
  int fwd = kind == WR_FORWARD;
  ctui_wm_mail_re_subject(ui->head.subject, fwd, subject, sizeof subject);
  char *body;
  CTUI_BUF to = {0}, cc = {0};
  if (fwd) {
    body = ctui_wm_mail_forward_body(&ui->head, text);
  } else {
    char name[256];
    who(ui->head.from, name, sizeof name);
    body = ctui_wm_mail_quote(text, name, ui->head.date);
    ctui_wm_mail_reply_to(&ui->head, ui->acc[acc].a->email,
                          kind == WR_REPLY_ALL, &to, &cc);
  }
  writer_open(ui, fwd ? CTUI_WM_MAIL_DRAFT_FORWARD : CTUI_WM_MAIL_DRAFT_REPLY,
              acc, to.s, cc.s, subject, body ? body : "", 0);
  if (fwd) {
    ui->wr.focus = F_TO;
  }
  if (!fwd && ui->head.message_id && ui->head.message_id[0]) {
    ui->wr.in_reply_to = strdup(ui->head.message_id);
  }
  ui->wr.orig_acc = ui->cur;
  snprintf(ui->wr.orig_box, sizeof ui->wr.orig_box, "%s", ui->box);
  ui->wr.orig_uid = ui->head.uid;
  free(to.s);
  free(cc.s);
  free(body);
  free(text);
}

/* --- sending --- */

static void *send_thread(void *arg) {
  MAIL_UI *ui = arg;
  ctui_wm_mail_send(&ui->wr.job);
  (void)!write(ui->sent_pipe[1], "s", 1);
  return NULL;
}

/* where a sent mail's copy goes: the account's Sent folder, or "" when
 * the server files it itself (Gmail, Outlook) or the identity says not to */
static void sent_folder(const ACCT *a, char *out, size_t cap) {
  static const char *const SELF[] = {"gmail.com", "googlemail.com",
                                     "office365.com", "outlook.com",
                                     "hotmail.com"};
  out[0] = '\0';
  if (!a->a->fcc) {
    return;
  }
  const char *h = a->a->smtp.host;
  for (size_t i = 0; i < sizeof SELF / sizeof *SELF; i++) {
    size_t hl = strlen(h), sl = strlen(SELF[i]);
    if (hl >= sl && !strcasecmp(h + hl - sl, SELF[i]) &&
        (hl == sl || h[hl - sl - 1] == '.')) {
      return;
    }
  }
  for (int i = 0; i < a->nfolders; i++) {
    if (a->folders[i].special == CTUI_WM_MAIL_F_SENT) {
      snprintf(out, cap, "%s", a->folders[i].name);
      return;
    }
  }
  snprintf(out, cap, "%s", a->a->fcc_folder[0] ? a->a->fcc_folder : "Sent");
}

static void send_now(MAIL_UI *ui) {
  ACCT *a = &ui->acc[ui->wr.acc];
  if (a->a->smtp.auth != CTUI_WM_MAIL_AUTH_NONE && !a->smtp_secret) {
    ctui_wm_mail_rd_status(ui, 1, "%s can't send: %s", a->a->name,
                           a->smtp_err[0] ? a->smtp_err : "no secret");
    return;
  }
  CTUI_WM_MAIL_OUT o = {.from_name = a->a->full_name,
                        .from_addr = a->a->email,
                        .to = ui->wr.to,
                        .cc = ui->wr.cc,
                        .bcc = ui->wr.bcc,
                        .subject = ui->wr.subject,
                        .body = ctui_wm_editor_text(&ui->wr.body),
                        .in_reply_to = ui->wr.in_reply_to,
                        .references = ui->wr.references};
  char err[512];
  ctui_wm_mail_built_free(&ui->wr.built);
  if (ctui_wm_mail_build(&o, &ui->wr.built, err, sizeof err) != 0) {
    ctui_wm_mail_rd_status(ui, 1, "%s", err);
    return;
  }
  if (ui->wr.dirty) {
    draft_save(ui); /* whatever happens to the sending */
  }
  ui->wr.job = (CTUI_WM_MAIL_SEND){.a = a->a,
                                   .secret = a->smtp_secret,
                                   .scope = a->smtp_scope,
                                   .b = &ui->wr.built};
  if (pthread_create(&ui->wr.thread, NULL, send_thread, ui) != 0) {
    ctui_wm_mail_rd_status(ui, 1, "no thread to send on");
    return;
  }
  ui->wr.thread_live = 1;
  ui->wr.sending = 1;
  ctui_wm_mail_rd_status(ui, 0, "sending through %s…", a->a->smtp.host);
}

static int on_sent(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  MAIL_UI *ui = self->widget_data;
  (void)ev;
  char b[16];
  while (read(ui->sent_pipe[0], b, sizeof b) > 0) {
  }
  if (!ui->wr.thread_live) {
    return 0;
  }
  pthread_join(ui->wr.thread, NULL);
  ui->wr.thread_live = 0;
  ui->wr.sending = 0;
  if (!ui->wr.job.ok) {
    ctui_wm_mail_rd_status(ui, 1, "not sent: %s", ui->wr.job.err);
    return 1;
  }
  ACCT *a = &ui->acc[ui->wr.acc];
  int n = ui->wr.built.nrcpt;
  char box[512];
  sent_folder(a, box, sizeof box);
  if (box[0] && a->started) {
    CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_APPEND, .id = -2};
    snprintf(q.mailbox, sizeof q.mailbox, "%s", box);
    snprintf(q.flags, sizeof q.flags, "\\Seen");
    q.data = ui->wr.built.msg; /* the session's now */
    q.len = ui->wr.built.len;
    ui->wr.built.msg = NULL;
    ctui_wm_mail_session_ask(&a->s, &q);
  }
  /* the original's flag: only where the reader's session has it open */
  if (ui->wr.orig_acc >= 0 && ui->wr.orig_acc == ui->cur && ui->wr.orig_uid &&
      !strcmp(ui->wr.orig_box, ui->box) && ui->acc[ui->cur].started) {
    CTUI_WM_MAIL_REQ s = {.kind = CTUI_WM_MAIL_REQ_STORE,
                          .id = -2,
                          .uid = ui->wr.orig_uid,
                          .add = 1};
    snprintf(s.flags, sizeof s.flags, "%s",
             ui->wr.kind == CTUI_WM_MAIL_DRAFT_FORWARD ? "$Forwarded"
                                                       : "\\Answered");
    snprintf(s.mailbox, sizeof s.mailbox, "%s", ui->box);
    ctui_wm_mail_session_ask(&ui->acc[ui->cur].s, &s);
  }
  ctui_wm_mail_rd_status(ui, 0, "sent to %d recipient%s (%s)%s", n,
                         n == 1 ? "" : "s", ui->wr.job.reply,
                         box[0] ? "; a copy goes to Sent" : "");
  writer_close(ui, 0);
  return 1;
}

static void try_send(MAIL_UI *ui, int confirmed) {
  if (ui->wr.sending) {
    return;
  }
  if (!confirmed && !ui->wr.subject[0]) {
    dialog(ui, DLG_NO_SUBJECT, "No subject", "Send it without a subject?",
           "Send", "Back", NULL);
    return;
  }
  send_now(ui);
}

/* --- keys and the mouse --- */

static void focus(MAIL_UI *ui, int f) {
  ui->wr.focus = f < F_FROM ? F_FROM : f > F_BODY ? F_BODY : f;
}

static void copy_out(const char *s, size_t n) {
  size_t bl = ctui_util_base64_len(n);
  char *b = malloc(bl + 1);
  if (!b) {
    return;
  }
  ctui_util_base64_encode((const unsigned char *)s, n, b, bl + 1);
  printf("\x1b]52;c;%s\x07", b);
  fflush(stdout);
  free(b);
}

/* ctrl+c / ctrl+x: the body's selection to the clipboard (the terminal's,
 * OSC 52); pasting is the terminal's too (ctrl+shift+v types it in) */
static int clip(MAIL_UI *ui, int cut) {
  size_t n = 0;
  char *s = ui->wr.focus == F_BODY ? ctui_wm_editor_selection(&ui->wr.body, &n)
                                   : NULL;
  if (!s) {
    ctui_wm_mail_rd_status(ui, 0,
                           "select text in the body first (shift+arrows "
                           "or a drag)");
    return 1;
  }
  copy_out(s, n);
  free(s);
  if (cut) {
    ctui_wm_editor_delete_selection(&ui->wr.body);
    touched(ui);
  }
  ctui_wm_mail_rd_status(ui, 0, "%s", cut ? "cut" : "copied");
  return 1;
}

static void dialog_done(MAIL_UI *ui, int what) {
  int which = ui->wr.dlg;
  int pick = what == CTUI_DIALOG_CHOSEN ? ui->dlg.focus : -1;
  ui->wr.dlg = DLG_NONE;
  switch (which) {
  case DLG_CLOSE:
    if (pick == 0) {
      ui->wr.dirty = 1;
      writer_close(ui, 1);
      ctui_wm_mail_rd_status(ui, 0, "kept as a draft (c brings it back)");
    } else if (pick == 1) {
      writer_close(ui, 0);
      ctui_wm_mail_rd_status(ui, 0, "thrown away");
    }
    break;
  case DLG_RECOVER:
    if (pick == 0) {
      recover(ui);
    } else if (pick == 1) {
      unlink(ui->wr.recover);
      ctui_wm_mail_rd_status(ui, 0, "the old draft is gone");
    }
    break;
  case DLG_NO_SUBJECT:
    if (pick == 0) {
      try_send(ui, 1);
    }
    break;
  }
}

static int empty(MAIL_UI *ui) {
  return !ui->wr.to[0] && !ui->wr.cc[0] && !ui->wr.bcc[0] &&
         !ui->wr.subject[0] &&
         (ui->wr.kind != CTUI_WM_MAIL_DRAFT_NEW || !ui->wr.body.len);
}

int ctui_wm_mail_wr_key(MAIL_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (ui->dlg.open) {
    int r = ctui_dialog_key(&ui->dlg, kp);
    if (r == CTUI_DIALOG_CHOSEN || r == CTUI_DIALOG_CANCEL) {
      dialog_done(ui, r);
    }
    return 1;
  }
  if (ui->wr.sending) {
    return 0;
  }
  int ctrl = kp->mods & CTUI_MOD_CTRL;
  if (kp->type == CTUI_KEY_ESC) {
    if (empty(ui) && !ui->wr.body.changed) {
      writer_close(ui, 0);
    } else {
      dialog(ui, DLG_CLOSE, "Close this mail?",
             "It can wait as a draft; the next new mail (c) offers it back.",
             "Keep as draft", "Throw away", "Go on writing");
    }
    return 1;
  }
  if (kp->type == CTUI_KEY_ENTER && (ctrl || (kp->mods & CTUI_MOD_ALT))) {
    try_send(ui, 0);
    return 1;
  }
  if (kp->type == CTUI_KEY_CHAR && (kp->ch == 0x03 || kp->ch == 0x18)) {
    return clip(ui, kp->ch == 0x18);
  }
  if (kp->type == CTUI_KEY_BACKTAB) {
    focus(ui, ui->wr.focus - 1);
    return 1;
  }
  if (kp->type == CTUI_KEY_TAB) {
    if (ui->wr.focus == F_BODY) { /* a tab typed (or pasted) in the text */
      ctui_wm_editor_insert(&ui->wr.body, "    ", 4);
      touched(ui);
    } else {
      focus(ui, ui->wr.focus + 1);
    }
    return 1;
  }
  if (ui->wr.focus == F_BODY) {
    int row, col;
    ctui_wm_editor_where(&ui->wr.body, &row, &col);
    if (kp->type == CTUI_KEY_UP && row == 0 && !(kp->mods & CTUI_MOD_SHIFT)) {
      focus(ui, F_SUBJECT);
      return 1;
    }
    int r = ctui_wm_editor_key(&ui->wr.body, kp);
    if (ui->wr.body.changed) {
      ui->wr.body.changed = 0;
      touched(ui);
    }
    return r;
  }
  if (ui->wr.focus == F_FROM) {
    if (kp->type == CTUI_KEY_LEFT || kp->type == CTUI_KEY_RIGHT ||
        (kp->type == CTUI_KEY_CHAR && kp->ch == ' ')) {
      int step = kp->type == CTUI_KEY_LEFT ? -1 : 1;
      for (int i = 1; i <= ui->nacc; i++) {
        int a = ((ui->wr.acc + step * i) % ui->nacc + ui->nacc) % ui->nacc;
        if (can_send(ui, a)) {
          ui->wr.acc = a;
          touched(ui);
          break;
        }
      }
      return 1;
    }
  }
  if (kp->type == CTUI_KEY_UP) {
    focus(ui, ui->wr.focus - 1);
    return 1;
  }
  if (kp->type == CTUI_KEY_DOWN || kp->type == CTUI_KEY_ENTER) {
    focus(ui, ui->wr.focus + 1);
    return 1;
  }
  CTUI_ENTRY *e = entry(ui, ui->wr.focus);
  if (e && ctui_entry_key(e, kp)) {
    touched(ui);
    return 1;
  }
  return 0;
}

int ctui_wm_mail_wr_hover(MAIL_UI *ui, const CTUI_MOUSE_EVENT_DATA *m) {
  if (ui->dlg.open) {
    return ctui_dialog_mouse(&ui->dlg, m) != CTUI_DIALOG_NONE;
  }
  if (ui->wr.body_w.w > 0 &&
      ctui_widget_contains(&ui->wr.body_w, m->row, m->col)) {
    return ctui_wm_editor_mouse(&ui->wr.body, &ui->wr.body_w, m);
  }
  if (ctui_widget_contains(&ui->write_w, m->row, m->col) &&
      m->row - ui->write_w.y < HEAD_ROWS && m->col - ui->write_w.x > LABEL_W) {
    ctui_pointer_shape("text"); /* From, To, Cc, Bcc, Subject */
  }
  return 0;
}

int ctui_wm_mail_wr_mouse(MAIL_UI *ui, const CTUI_MOUSE_EVENT_DATA *m) {
  if (ui->dlg.open) {
    int r = ctui_dialog_mouse(&ui->dlg, m);
    if (r == CTUI_DIALOG_CHOSEN || r == CTUI_DIALOG_CANCEL) {
      dialog_done(ui, r);
    }
    return r != CTUI_DIALOG_NONE;
  }
  if (ui->wr.sending) {
    return 0;
  }
  if (ui->wr.body_w.w > 0 &&
      (ui->wr.body.dragging || ctui_scrollbar_held(m) ||
       ctui_widget_contains(&ui->wr.body_w, m->row, m->col))) {
    if (m->action == CTUI_MOUSE_PRESS) {
      ui->wr.focus = F_BODY;
    }
    return ctui_wm_editor_mouse(&ui->wr.body, &ui->wr.body_w, m);
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0 ||
      !ctui_widget_contains(&ui->write_w, m->row, m->col)) {
    return 0;
  }
  int row = m->row - ui->write_w.y;
  if (row < HEAD_ROWS) {
    focus(ui, row);
    CTUI_ENTRY *e = entry(ui, ui->wr.focus);
    if (e) {
      ctui_entry_click(e, m->col - ui->write_w.x - LABEL_W - 1);
    }
    return 1;
  }
  return 0;
}

/* --- drawing --- */

void ctui_wm_mail_wr_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 1;
  self->w = comp->cols;
  self->h = comp->rows > 2 ? comp->rows - 2 : 1;
}

void ctui_wm_mail_wr_dialog_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

void ctui_wm_mail_wr_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  MAIL_UI *ui = self->widget_data;
  ui->wr.body_w = (CTUI_WIDGET){0};
  if (!ui->writing) {
    return;
  }
  const CTUI_STYLE *st = &ui->sh->style;
  for (int r = 0; r < self->h; r++) {
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc(self, comp, r, c, ' ', st->fg, st->bg);
    }
  }
  int w = self->w - LABEL_W - 2;
  for (int f = F_FROM; f <= F_SUBJECT && f < self->h; f++) {
    int on = ui->wr.focus == f;
    ctui_widget_puts(self, comp, f, 1, LABEL[f], on ? st->title_fg : st->dim_fg,
                     st->bg);
    if (f == F_FROM) {
      const ACCT *a = &ui->acc[ui->wr.acc];
      /* in the look a drop-down's field (its ▾ button: the focus shows
       * in it), else ‹ › round it on the selection */
      CTUI_CONTROL choice = {.kind = CTUI_CONTROL_CHOICE, .focused = on};
      int drawn = ctui_wm_appshell_control(ui->sh, self, comp, f, LABEL_W + 1,
                                           w, &choice, st->bg);
      int mark = on && !drawn;
      char from[900];
      snprintf(from, sizeof from, "%s%s%s<%s>  \xc2\xb7 %s%s",
               mark    ? "\xe2\x80\xb9 "
               : drawn ? " "
                       : "",
               a->a->full_name, a->a->full_name[0] ? " " : "", a->a->email,
               a->a->name, mark ? " \xe2\x80\xba" : "");
      ctui_widget_puts_cut(self, comp, f, LABEL_W + 1, from, drawn ? w - 3 : w,
                           mark ? st->sel_fg : st->fg,
                           mark ? st->sel_bg : st->bg);
      continue;
    }
    ctui_entry_draw(self, comp, f, LABEL_W + 1, w, entry(ui, f),
                    on && !ui->wr.sending);
  }
  if (HEAD_ROWS < self->h &&
      !ctui_wm_appshell_groove(self, HEAD_ROWS, 0, self->w)) {
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc(self, comp, HEAD_ROWS, c, 0x2500,
                       ui->wr.focus == F_BODY ? st->title_fg : st->dim_fg,
                       st->bg);
    }
  }
  int top = HEAD_ROWS + 1;
  if (top >= self->h) {
    return;
  }
  CTUI_WIDGET b = *self;
  b.x += 1;
  b.y += top;
  b.w -= 2;
  b.h -= top;
  if (b.buf) {
    b.buf += (size_t)top * (size_t)comp->cols + 1;
  }
  b.widget_data = &ui->wr.body;
  ui->wr.body.focused = ui->wr.focus == F_BODY && !ui->wr.sending;
  ctui_wm_editor_render(&b, comp);
  ui->wr.body_w = b;
}

const char *ctui_wm_mail_wr_hint(MAIL_UI *ui) {
  if (ui->wr.sending) {
    return "sending…";
  }
  switch (ui->wr.focus) {
  case F_FROM:
    return "\xe2\x86\x90/\xe2\x86\x92 another account \xc2\xb7 ctrl+Enter "
           "sends \xc2\xb7 Tab next \xc2\xb7 Esc closes";
  case F_BODY:
    return "ctrl+Enter sends \xc2\xb7 shift+arrows select, ctrl+c/x copy/cut, "
           "ctrl+shift+v pastes \xc2\xb7 ctrl+z undo \xc2\xb7 shift+Tab the "
           "fields \xc2\xb7 Esc closes";
  default:
    return "ctrl+Enter sends \xc2\xb7 Tab / Enter next \xc2\xb7 shift+Tab back "
           "\xc2\xb7 Esc closes (a draft is kept)";
  }
}

const char *ctui_wm_mail_wr_title(MAIL_UI *ui) {
  return ui->wr.kind == CTUI_WM_MAIL_DRAFT_REPLY     ? "Reply"
         : ui->wr.kind == CTUI_WM_MAIL_DRAFT_FORWARD ? "Forward"
                                                     : "New mail";
}

int ctui_wm_mail_wr_init(MAIL_UI *ui) {
  if (pipe2(ui->sent_pipe, O_CLOEXEC | O_NONBLOCK) != 0) {
    return -1;
  }
  ctui_io_watch(ui->sent_pipe[0], CTUI_IO_READ, &ui->write_w, on_sent);
  return 0;
}

void ctui_wm_mail_wr_quit(MAIL_UI *ui) {
  if (ui->wr.thread_live) { /* a mail on its way: let it finish */
    pthread_join(ui->wr.thread, NULL);
    ui->wr.thread_live = 0;
    if (ui->wr.job.ok) {
      writer_close(ui, 0); /* sent: no draft to offer back */
      return;
    }
  }
  if (ui->writing) {
    writer_close(ui, 1);
  }
}
