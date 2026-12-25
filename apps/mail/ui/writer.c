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
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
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
  CTUI_BUF buf = {0};
  const char *html = NULL;

  for (int i = 0; ui->text && i < ui->head.parts.n; i++) {
    const CTUI_WM_MAIL_PART *part = &ui->head.parts.p[i];
    if (!ui->text[i] || !part->show) {
      continue;
    }

    if (!strcmp(part->subtype, "plain")) {
      if (buf.len) {
        ctui_buf_add(&buf, "\n\n", 2);
      }

      ctui_buf_add(&buf, ui->text[i], strlen(ui->text[i]));
    }

    else if (!strcmp(part->subtype, "html") && !html) {
      html = ui->text[i];
    }
  }

  if (buf.len || !html) {
    return buf.s ? buf.s : strdup("");
  }

  CMARKUP_MARKUP *doc = cmarkup_html(html, strlen(html));
  CMARKUP_LINES lines = {0};

  if (doc && cmarkup_layout(doc, 76, &lines) == 0) {
    for (int i = 0; i < lines.nlines; i++) {
      const CMARKUP_LINE *line = &lines.lines[i];
      for (uint32_t r = line->run; r < line->run + line->nrun; r++) {
        ctui_buf_add(&buf, lines.text + lines.runs[r].off, lines.runs[r].len);
      }

      ctui_buf_add(&buf, "\n", 1);
    }

    cmarkup_lines_free(&lines);
  }

  cmarkup_free(doc);
  return buf.s ? buf.s : strdup("");
}

/* a sender as a quote names them: "Anna Berg" from "Anna Berg <a@b>" */
static void who(const char *from, char *out, size_t cap) {
  CTUI_WM_MAIL_ADDR *mail_addr = NULL;
  int count = 0;
  char err[64];

  ctui_wm_mail_addrs(from, &mail_addr, &count, err, sizeof err);
  snprintf(out, cap, "%s",
           count
               ? (mail_addr[0].name[0] ? mail_addr[0].name : mail_addr[0].addr)
               : from);
  free(mail_addr);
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

static void draft_fill(MAIL_UI *ui, CTUI_WM_MAIL_UNSENT *unsent) {
  memset(unsent, 0, sizeof *unsent);
  snprintf(unsent->account, sizeof unsent->account, "%s",
           ui->acc[ui->wr.acc].a->id);
  unsent->to = ui->wr.to;
  unsent->cc = ui->wr.cc;
  unsent->bcc = ui->wr.bcc;
  unsent->subject = ui->wr.subject;
  unsent->body = (char *)ctui_wm_editor_text(&ui->wr.body);
  unsent->in_reply_to = ui->wr.in_reply_to;
  unsent->references = ui->wr.references;
  unsent->kind = ui->wr.kind;
  snprintf(unsent->orig_box, sizeof unsent->orig_box, "%s", ui->wr.orig_box);
  unsent->orig_uid = ui->wr.orig_uid;
}

static void draft_save(MAIL_UI *ui) {
  if (!ui->wr.dir[0] &&
      ctui_wm_mail_drafts_dir(ui->wr.dir, sizeof ui->wr.dir) != 0) {
    return;
  }

  if (!ui->wr.draft[0]) {
    ctui_wm_mail_draft_path(ui->wr.dir, ui->wr.draft, sizeof ui->wr.draft);
  }

  CTUI_WM_MAIL_UNSENT unsent;
  draft_fill(ui, &unsent);

  if (ctui_wm_mail_draft_save(ui->wr.draft, &unsent) == 0) {
    ui->wr.dirty = 0;
  }

  else {
    ctui_logf(E_WRN, "[CTUI_WM:MAIL] - %s: the draft wasn't saved\n",
              ui->wr.draft);
  }
}

static int on_timer(CTUI_WIDGET *self, CTUI_EVENT *event) {
  MAIL_UI *ui = self->widget_data;
  (void)event;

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
  }

  else if (!keep_draft && ui->wr.draft[0]) {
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
  CTUI_WM_MAIL_UNSENT unsent;
  if (ctui_wm_mail_draft_load(ui->wr.recover, &unsent) != 0) {
    ctui_wm_mail_rd_status(ui, 1, "the draft can't be read");
    return;
  }

  int acc = account_by_id(ui, unsent.account);
  acc = can_send(ui, acc) ? acc : ui->wr.acc;
  char path[4200];

  snprintf(path, sizeof path, "%s", ui->wr.recover);
  writer_close(ui, 1);
  writer_open(ui, unsent.kind, acc, unsent.to, unsent.cc, unsent.subject,
              unsent.body, 0);
  snprintf(ui->wr.bcc, sizeof ui->wr.bcc, "%s", unsent.bcc);
  ui->wr.e[2].cursor = strlen(ui->wr.bcc);
  ui->wr.in_reply_to =
      unsent.in_reply_to[0] ? strdup(unsent.in_reply_to) : NULL;
  ui->wr.references = unsent.references[0] ? strdup(unsent.references) : NULL;
  snprintf(ui->wr.orig_box, sizeof ui->wr.orig_box, "%s", unsent.orig_box);
  ui->wr.orig_uid = unsent.orig_uid;
  ui->wr.orig_acc = unsent.orig_uid ? acc : -1;
  snprintf(ui->wr.draft, sizeof ui->wr.draft, "%s",
           path); /* saved over from now */
  ctui_wm_mail_draft_free(&unsent);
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
    char dir[4096];
    char newest[4200];

    if (ctui_wm_mail_drafts_dir(dir, sizeof dir) == 0 &&
        ctui_wm_mail_drafts_newest(dir, newest, sizeof newest) > 0) {
      CTUI_WM_MAIL_UNSENT unsent;
      if (ctui_wm_mail_draft_load(newest, &unsent) == 0) {
        char text[600];
        char when[32];
        time_t now_time = (time_t)unsent.saved;
        struct tm tm;
        localtime_r(&now_time, &tm);
        strftime(when, sizeof when, "%a %d %b, %H:%M", &tm);
        snprintf(text, sizeof text,
                 "A mail you were writing (%s%s%s, %s) "
                 "was left. Go on with it?",
                 unsent.subject[0] ? "\"" : "",
                 unsent.subject[0] ? unsent.subject
                                   : "no "
                                     "subject",
                 unsent.subject[0] ? "\"" : "", when);
        snprintf(ui->wr.recover, sizeof ui->wr.recover, "%s", newest);
        dialog(ui, DLG_RECOVER, "A draft", text, "Go on with it",
               "Throw it away", "Later");
        ctui_wm_mail_draft_free(&unsent);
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
  CTUI_BUF to = {0};
  CTUI_BUF copies = {0};

  if (fwd) {
    body = ctui_wm_mail_forward_body(&ui->head, text);
  }

  else {
    char name[256];
    who(ui->head.from, name, sizeof name);
    body = ctui_wm_mail_quote(text, name, ui->head.date);
    ctui_wm_mail_reply_to(&ui->head, ui->acc[acc].a->email,
                          kind == WR_REPLY_ALL, &to, &copies);
  }

  writer_open(ui, fwd ? CTUI_WM_MAIL_DRAFT_FORWARD : CTUI_WM_MAIL_DRAFT_REPLY,
              acc, to.s, copies.s, subject, body ? body : "", 0);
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
  free(copies.s);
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
static void sent_folder(const ACCT *account, char *out, size_t cap) {
  static const char *const SELF[] = {"gmail.com", "googlemail.com",
                                     "office365.com", "outlook.com",
                                     "hotmail.com"};
  out[0] = '\0';

  if (!account->a->fcc) {
    return;
  }

  const char *h = account->a->smtp.host;
  for (size_t i = 0; i < sizeof SELF / sizeof *SELF; i++) {
    size_t len = strlen(h);
    size_t text_len = strlen(SELF[i]);

    if (len >= text_len && !strcasecmp(h + len - text_len, SELF[i]) &&
        (len == text_len || h[len - text_len - 1] == '.')) {
      return;
    }
  }

  for (int i = 0; i < account->nfolders; i++) {
    if (account->folders[i].special == CTUI_WM_MAIL_F_SENT) {
      snprintf(out, cap, "%s", account->folders[i].name);
      return;
    }
  }

  snprintf(out, cap, "%s",
           account->a->fcc_folder[0] ? account->a->fcc_folder : "Sent");
}

static void send_now(MAIL_UI *ui) {
  ACCT *account = &ui->acc[ui->wr.acc];
  if (account->a->smtp.auth != CTUI_WM_MAIL_AUTH_NONE &&
      !account->smtp_secret) {
    ctui_wm_mail_rd_status(ui, 1, "%s can't send: %s", account->a->name,
                           account->smtp_err[0] ? account->smtp_err
                                                : "no secret");
    return;
  }

  CTUI_WM_MAIL_OUT out = {.from_name = account->a->full_name,
                          .from_addr = account->a->email,
                          .to = ui->wr.to,
                          .cc = ui->wr.cc,
                          .bcc = ui->wr.bcc,
                          .subject = ui->wr.subject,
                          .body = ctui_wm_editor_text(&ui->wr.body),
                          .in_reply_to = ui->wr.in_reply_to,
                          .references = ui->wr.references};
  char err[512];

  ctui_wm_mail_built_free(&ui->wr.built);
  if (ctui_wm_mail_build(&out, &ui->wr.built, err, sizeof err) != 0) {
    ctui_wm_mail_rd_status(ui, 1, "%s", err);
    return;
  }

  if (ui->wr.dirty) {
    draft_save(ui); /* whatever happens to the sending */
  }

  ui->wr.job = (CTUI_WM_MAIL_SEND){.a = account->a,
                                   .secret = account->smtp_secret,
                                   .scope = account->smtp_scope,
                                   .b = &ui->wr.built};
  if (pthread_create(&ui->wr.thread, NULL, send_thread, ui) != 0) {
    ctui_wm_mail_rd_status(ui, 1, "no thread to send on");
    return;
  }

  ui->wr.thread_live = 1;
  ui->wr.sending = 1;
  ctui_wm_mail_rd_status(ui, 0, "sending through %s…", account->a->smtp.host);
}

static int on_sent(CTUI_WIDGET *self, CTUI_EVENT *event) {
  MAIL_UI *ui = self->widget_data;
  (void)event;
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
  int count = ui->wr.built.nrcpt;
  char box[512];

  sent_folder(a, box, sizeof box);
  if (box[0] && a->started) {
    CTUI_WM_MAIL_REQ request = {.kind = CTUI_WM_MAIL_REQ_APPEND, .id = -2};
    snprintf(request.mailbox, sizeof request.mailbox, "%s", box);
    snprintf(request.flags, sizeof request.flags, "\\Seen");
    request.data = ui->wr.built.msg; /* the session's now */
    request.len = ui->wr.built.len;
    ui->wr.built.msg = NULL;
    ctui_wm_mail_session_ask(&a->s, &request);
  }

  /* the original's flag: only where the reader's session has it open */
  if (ui->wr.orig_acc >= 0 && ui->wr.orig_acc == ui->cur && ui->wr.orig_uid &&
      !strcmp(ui->wr.orig_box, ui->box) && ui->acc[ui->cur].started) {
    CTUI_WM_MAIL_REQ req = {.kind = CTUI_WM_MAIL_REQ_STORE,
                            .id = -2,
                            .uid = ui->wr.orig_uid,
                            .add = 1};
    snprintf(req.flags, sizeof req.flags, "%s",
             ui->wr.kind == CTUI_WM_MAIL_DRAFT_FORWARD ? "$Forwarded"
                                                       : "\\Answered");
    snprintf(req.mailbox, sizeof req.mailbox, "%s", ui->box);
    ctui_wm_mail_session_ask(&ui->acc[ui->cur].s, &req);
  }

  ctui_wm_mail_rd_status(ui, 0, "sent to %d recipient%s (%s)%s", count,
                         count == 1 ? "" : "s", ui->wr.job.reply,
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

static void focus(MAIL_UI *ui, int field) {
  ui->wr.focus = field < F_FROM ? F_FROM : field > F_BODY ? F_BODY : field;
}

static void copy_out(const char *text, size_t len) {
  ctui_wm_appshell_copy(text, len);
}

/* ctrl+c / ctrl+x: the body's selection to the clipboard (the terminal's,
 * OSC 52); pasting is the terminal's too (ctrl+shift+v types it in) */
static int clip(MAIL_UI *ui, int cut) {
  size_t len = 0;
  char *text = ui->wr.focus == F_BODY
                   ? ctui_wm_editor_selection(&ui->wr.body, &len)
                   : NULL;

  if (!text) {
    ctui_wm_mail_rd_status(ui, 0,
                           "select text in the body first (shift+arrows "
                           "or a drag)");
    return 1;
  }

  copy_out(text, len);
  free(text);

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
    }

    else if (pick == 1) {
      writer_close(ui, 0);
      ctui_wm_mail_rd_status(ui, 0, "thrown away");
    }

    break;
  case DLG_RECOVER:
    if (pick == 0) {
      recover(ui);
    }

    else if (pick == 1) {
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

int ctui_wm_mail_wr_key(MAIL_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (ui->dlg.open) {
    int result = ctui_dialog_key(&ui->dlg, keypress);
    if (result == CTUI_DIALOG_CHOSEN || result == CTUI_DIALOG_CANCEL) {
      dialog_done(ui, result);
    }

    return 1;
  }

  if (ui->wr.sending) {
    return 0;
  }

  int ctrl = keypress->mods & CTUI_MOD_CTRL;
  if (keypress->type == CTUI_KEY_ESC) {
    if (empty(ui) && !ui->wr.body.changed) {
      writer_close(ui, 0);
    }

    else {
      dialog(ui, DLG_CLOSE, "Close this mail?",
             "It can wait as a draft; the next new mail (c) offers it back.",
             "Keep as draft", "Throw away", "Go on writing");
    }

    return 1;
  }

  if (keypress->type == CTUI_KEY_ENTER &&
      (ctrl || (keypress->mods & CTUI_MOD_ALT))) {
    try_send(ui, 0);
    return 1;
  }

  if (keypress->type == CTUI_KEY_CHAR &&
      (keypress->ch == 0x03 || keypress->ch == 0x18)) {
    return clip(ui, keypress->ch == 0x18);
  }

  if (keypress->type == CTUI_KEY_BACKTAB) {
    focus(ui, ui->wr.focus - 1);
    return 1;
  }

  if (keypress->type == CTUI_KEY_TAB) {
    if (ui->wr.focus == F_BODY) {
      /* a tab typed (or pasted) in the text */
      ctui_wm_editor_insert(&ui->wr.body, "    ", 4);
      touched(ui);
    }

    else {
      focus(ui, ui->wr.focus + 1);
    }

    return 1;
  }

  if (ui->wr.focus == F_BODY) {
    int row;
    int col;
    ctui_wm_editor_where(&ui->wr.body, &row, &col);

    if (keypress->type == CTUI_KEY_UP && row == 0 &&
        !(keypress->mods & CTUI_MOD_SHIFT)) {
      focus(ui, F_SUBJECT);
      return 1;
    }

    int rc = ctui_wm_editor_key(&ui->wr.body, keypress);
    if (ui->wr.body.changed) {
      ui->wr.body.changed = 0;
      touched(ui);
    }

    return rc;
  }

  if (ui->wr.focus == F_FROM) {
    if (keypress->type == CTUI_KEY_LEFT || keypress->type == CTUI_KEY_RIGHT ||
        (keypress->type == CTUI_KEY_CHAR && keypress->ch == ' ')) {
      int step = keypress->type == CTUI_KEY_LEFT ? -1 : 1;
      for (int i = 1; i <= ui->nacc; i++) {
        int account =
            ((ui->wr.acc + step * i) % ui->nacc + ui->nacc) % ui->nacc;
        if (can_send(ui, account)) {
          ui->wr.acc = account;
          touched(ui);
          break;
        }
      }

      return 1;
    }
  }

  if (keypress->type == CTUI_KEY_UP) {
    focus(ui, ui->wr.focus - 1);
    return 1;
  }

  if (keypress->type == CTUI_KEY_DOWN || keypress->type == CTUI_KEY_ENTER) {
    focus(ui, ui->wr.focus + 1);
    return 1;
  }

  CTUI_ENTRY *dir_entry = entry(ui, ui->wr.focus);
  if (dir_entry && ctui_entry_key(dir_entry, keypress)) {
    touched(ui);
    return 1;
  }

  return 0;
}

int ctui_wm_mail_wr_hover(MAIL_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (ui->dlg.open) {
    return ctui_dialog_mouse(&ui->dlg, mouse) != CTUI_DIALOG_NONE;
  }

  if (ui->wr.body_w.w > 0 &&
      ctui_widget_contains(&ui->wr.body_w, mouse->row, mouse->col)) {
    return ctui_wm_editor_mouse(&ui->wr.body, &ui->wr.body_w, mouse);
  }

  if (ctui_widget_contains(&ui->write_w, mouse->row, mouse->col) &&
      mouse->row - ui->write_w.y < HEAD_ROWS &&
      mouse->col - ui->write_w.x > LABEL_W) {
    ctui_pointer_shape("text"); /* From, To, Cc, Bcc, Subject */
  }

  return 0;
}

int ctui_wm_mail_wr_mouse(MAIL_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (ui->dlg.open) {
    int result = ctui_dialog_mouse(&ui->dlg, mouse);
    if (result == CTUI_DIALOG_CHOSEN || result == CTUI_DIALOG_CANCEL) {
      dialog_done(ui, result);
    }

    return result != CTUI_DIALOG_NONE;
  }

  if (ui->wr.sending) {
    return 0;
  }

  if (ui->wr.body_w.w > 0 &&
      (ui->wr.body.dragging || ctui_scrollbar_held(mouse) ||
       ctui_widget_contains(&ui->wr.body_w, mouse->row, mouse->col))) {
    if (mouse->action == CTUI_MOUSE_PRESS) {
      ui->wr.focus = F_BODY;
    }

    return ctui_wm_editor_mouse(&ui->wr.body, &ui->wr.body_w, mouse);
  }

  if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0 ||
      !ctui_widget_contains(&ui->write_w, mouse->row, mouse->col)) {
    return 0;
  }

  int row = mouse->row - ui->write_w.y;
  if (row < HEAD_ROWS) {
    focus(ui, row);
    CTUI_ENTRY *dir_entry = entry(ui, ui->wr.focus);

    if (dir_entry) {
      ctui_entry_click(dir_entry, mouse->col - ui->write_w.x - LABEL_W - 1);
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

  const CTUI_STYLE *style = &ui->sh->style;
  for (int r = 0; r < self->h; r++) {
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc(self, comp, r, c, ' ', style->fg, style->bg);
    }
  }

  int w = self->w - LABEL_W - 2;
  for (int field = F_FROM; field <= F_SUBJECT && field < self->h; field++) {
    int on = ui->wr.focus == field;
    ctui_widget_puts(self, comp, field, 1, LABEL[field],
                     on ? style->title_fg : style->dim_fg, style->bg);

    if (field == F_FROM) {
      const ACCT *a = &ui->acc[ui->wr.acc];
      /* in the look a drop-down's field (its ▾ button: the focus shows
       * in it), else ‹ › round it on the selection */
      CTUI_CONTROL choice = {.kind = CTUI_CONTROL_CHOICE, .focused = on};
      int drawn = ctui_wm_appshell_control(ui->sh, self, comp, field,
                                           LABEL_W + 1, w, &choice, style->bg);
      int mark = on && !drawn;
      char from[900];

      snprintf(from, sizeof from, "%s%s%s<%s>  \xc2\xb7 %s%s",
               mark    ? "\xe2\x80\xb9 "
               : drawn ? " "
                       : "",
               a->a->full_name, a->a->full_name[0] ? " " : "", a->a->email,
               a->a->name, mark ? " \xe2\x80\xba" : "");
      ctui_widget_puts_cut(self, comp, field, LABEL_W + 1, from,
                           drawn ? w - 3 : w, mark ? style->sel_fg : style->fg,
                           mark ? style->sel_bg : style->bg);
      continue;
    }

    ctui_entry_draw(self, comp, field, LABEL_W + 1, w, entry(ui, field),
                    on && !ui->wr.sending);
  }

  if (HEAD_ROWS < self->h &&
      !ctui_wm_appshell_groove(self, HEAD_ROWS, 0, self->w)) {
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc(self, comp, HEAD_ROWS, c, 0x2500,
                       ui->wr.focus == F_BODY ? style->title_fg : style->dim_fg,
                       style->bg);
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
  if (ui->wr.thread_live) {
    /* a mail on its way: let it finish */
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
