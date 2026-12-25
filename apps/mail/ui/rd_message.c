/* ctui-mail's open message (reader_internal.h): its parts fetched as
 * shown, marked read, plain or HTML; its attachments saved through
 * ctui-files' chooser, or opened from a private temporary dir; its links
 * opened outside. */
#define _GNU_SOURCE

#include "ui/reader_internal.h"

#include "mime.h"

#include "base/charset.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define BODY_MAX (8ll << 20) /* a shown part's bytes fetched, at most */
#define PIC_MAX (4ll << 20)  /* an inline picture's (encoded) */

static void texts_free(MAIL_UI *ui) {
  for (int i = 0; ui->text && i < ui->head.parts.n; i++) {
    free(ui->text[i]);
  }

  free(ui->text);
  ui->text = NULL;
}

void ctui_wm_mail_rd_message_close(MAIL_UI *ui) {
  ui->view = 0;
  ui->vgen++;
  texts_free(ui);
  ctui_wm_mail_head_free(&ui->head);
  ui->head_have = 0;
  ui->body_loading = 0;
  ui->view_err[0] = '\0';
  free(ui->atts);
  ui->atts = NULL;
  ui->natts = 0;
  ui->att_sel = -1;
  ctui_wm_mail_web_clear(ui);
}

void ctui_wm_mail_rd_message_open(MAIL_UI *ui, int row) {
  const CTUI_WM_MAIL_SUMMARY *summary = ctui_wm_mail_rd_row(ui, row);
  if (!summary) {
    return;
  }

  unsigned uid = summary->uid;
  unsigned flags = summary->flags;
  char box[sizeof ui->view_box];

  snprintf(box, sizeof box, "%s", ctui_wm_mail_rd_row_box(ui, row));
  ctui_wm_mail_rd_message_close(ui);
  ui->view = 1;
  ui->view_row = row;
  ui->view_uid = uid;
  snprintf(ui->view_box, sizeof ui->view_box, "%s", box);
  ctui_table_select(&ui->list, row);
  CTUI_WM_MAIL_REQ request = {
      .kind = CTUI_WM_MAIL_REQ_HEAD, .id = ui->vgen, .uid = uid};

  snprintf(request.mailbox, sizeof request.mailbox, "%s", box);
  ctui_wm_mail_rd_ask(ui, ui->cur, &request);

  if (!(flags & CTUI_WM_MAIL_SEEN)) {
    CTUI_WM_MAIL_REQ req = {
        .kind = CTUI_WM_MAIL_REQ_STORE, .id = ui->gen, .uid = uid, .add = 1};
    snprintf(req.flags, sizeof req.flags, "\\Seen");
    snprintf(req.mailbox, sizeof req.mailbox, "%s", box);
    ctui_wm_mail_rd_ask(ui, ui->cur, &req);
    ctui_wm_mail_rd_set_flags(ui, box, uid, flags | CTUI_WM_MAIL_SEEN);
  }
}

static void html_escape(const char *text, CTUI_BUF *out) {
  for (; *text; text++) {
    switch (*text) {
    case '<':
      ctui_buf_add(out, "&lt;", 4);
      break;
    case '>':
      ctui_buf_add(out, "&gt;", 4);
      break;
    case '&':
      ctui_buf_add(out, "&amp;", 5);
      break;
    case '\n':
      ctui_buf_add(out, "<br>", 4);
      break;
    default:
      ctui_buf_add(out, text, 1);
    }
  }
}

/* the parts shown in the mode wanted, as one document */
static void body_show(MAIL_UI *ui) {
  if (!ui->text) {
    return;
  }

  int bit = ui->html ? CTUI_WM_MAIL_SHOW_HTML : CTUI_WM_MAIL_SHOW_PLAIN;
  int html = 0;
  int any = 0;

  for (int i = 0; i < ui->head.parts.n; i++) {
    const CTUI_WM_MAIL_PART *part = &ui->head.parts.p[i];
    if ((part->show & bit) && ui->text[i]) {
      any = 1;
      html |= !strcmp(part->subtype, "html");
    }
  }

  CTUI_BUF buf = {0};
  for (int i = 0; i < ui->head.parts.n; i++) {
    const CTUI_WM_MAIL_PART *mail_part = &ui->head.parts.p[i];
    if (!(mail_part->show & bit) || !ui->text[i]) {
      continue;
    }

    if (!html) {
      if (buf.len) {
        ctui_buf_add(&buf, "\n\n", 2);
      }

      ctui_buf_add(&buf, ui->text[i], strlen(ui->text[i]));
    }

    else if (!strcmp(mail_part->subtype, "html")) {
      ctui_buf_add(&buf, ui->text[i], strlen(ui->text[i]));
    }

    else {
      ctui_buf_add(&buf, "<p>", 3);
      html_escape(ui->text[i], &buf);
      ctui_buf_add(&buf, "</p>", 4);
    }
  }

  const char *text = buf.s ? buf.s : "";
  ctui_wm_mail_web_show(ui, text, any ? buf.len : 0, any && html);
  free(buf.s);
}

void ctui_wm_mail_rd_switch_body(MAIL_UI *ui) {
  if (!ui->view || !ui->text) {
    return;
  }

  int has_plain = 0;
  int has_html = 0;

  for (int i = 0; i < ui->head.parts.n; i++) {
    has_plain |= (ui->head.parts.p[i].show & CTUI_WM_MAIL_SHOW_PLAIN) &&
                 !strcmp(ui->head.parts.p[i].subtype, "plain");
    has_html |= (ui->head.parts.p[i].show & CTUI_WM_MAIL_SHOW_HTML) &&
                !strcmp(ui->head.parts.p[i].subtype, "html");
  }

  if (!has_plain || !has_html) {
    ctui_wm_mail_rd_status(ui, 0, "this mail comes only as %s",
                           has_html ? "HTML" : "plain text");
    return;
  }

  ui->html = !ui->html;
  body_show(ui);
  ctui_wm_mail_rd_status(ui, 0, "showing its %s",
                         ui->html ? "HTML" : "plain text");
}

/* the head came: the parts to show asked for, the attachments listed */
void ctui_wm_mail_rd_head_came(MAIL_UI *ui, CTUI_WM_MAIL_EV *event) {
  ui->head = event->head;
  memset(&event->head, 0, sizeof event->head);
  ui->head_have = 1;
  ui->text = calloc((size_t)ui->head.parts.n, sizeof *ui->text);
  ui->atts = calloc((size_t)ui->head.parts.n, sizeof *ui->atts);

  if (!ui->text || !ui->atts) {
    snprintf(ui->view_err, sizeof ui->view_err, "out of memory");
    return;
  }

  CTUI_WM_MAIL_REQ request = {.kind = CTUI_WM_MAIL_REQ_SECTIONS,
                              .id = ui->vgen,
                              .uid = ui->head.uid,
                              .max = BODY_MAX};
  snprintf(request.mailbox, sizeof request.mailbox, "%s", ui->view_box);
  ui->nsecpart = 0;

  for (int i = 0; i < ui->head.parts.n; i++) {
    const CTUI_WM_MAIL_PART *part = &ui->head.parts.p[i];
    if (part->listed) {
      ui->atts[ui->natts++] = i;
    }

    if (part->show && request.nsecs < CTUI_WM_MAIL_SECS) {
      ui->secpart[ui->nsecpart++] = i;
      snprintf(request.secs[request.nsecs++], sizeof request.secs[0], "%s",
               part->section);
    }
  }

  /* the pictures the HTML may name by cid: in the room left (an inline
   * one, or one also listed as an attachment) */
  for (int i = 0; i < ui->head.parts.n && request.nsecs < CTUI_WM_MAIL_SECS;
       i++) {
    const CTUI_WM_MAIL_PART *mail_part = &ui->head.parts.p[i];
    if (!mail_part->show && mail_part->cid[0] &&
        !strcmp(mail_part->type, "image") && mail_part->size <= PIC_MAX) {
      ui->secpart[ui->nsecpart++] = i;
      snprintf(request.secs[request.nsecs++], sizeof request.secs[0], "%s",
               mail_part->section);
    }
  }

  ui->att_sel = ui->natts ? 0 : -1;
  if (request.nsecs) {
    ui->body_loading = 1;
    ctui_wm_mail_rd_ask(ui, ui->cur, &request);
  }

  else {
    body_show(ui);
  }
}

void ctui_wm_mail_rd_sections_came(MAIL_UI *ui, CTUI_WM_MAIL_EV *event) {
  ui->body_loading = 0;
  for (int k = 0; k < event->n && k < ui->nsecpart; k++) {
    int i = ui->secpart[k];
    const CTUI_WM_MAIL_PART *part = &ui->head.parts.p[i];
    const CTUI_BUF *raw = &event->secs[k];

    if (!part->show) {
      /* an inline picture: its bytes */
      CTUI_BUF pic = {0};
      if (raw->s) {
        ctui_wm_mail_decode(part->encoding, raw->s, raw->len, &pic);
      }

      ctui_wm_mail_web_resource(ui, i, pic.s, pic.len);
      continue;
    }

    CTUI_BUF out = {0};
    char charset[64];

    snprintf(charset, sizeof charset, "%s", part->charset);
    if (!charset[0] && !strcmp(part->subtype, "html") && raw->s) {
      /* no charset said: the page's own <meta>, else UTF-8 */
      CTUI_BUF dec = {0};
      ctui_wm_mail_decode(part->encoding, raw->s, raw->len, &dec);

      if (dec.s) {
        ctui_wm_charset_sniff(dec.s, dec.len < 4096 ? dec.len : 4096, charset,
                              sizeof charset);
      }

      free(dec.s);
    }

    ctui_wm_mail_text(part->encoding, charset, part->flowed, part->delsp,
                      raw->s ? raw->s : "", raw->len, &out);
    ui->text[i] = out.s;
  }

  body_show(ui);
}

/* a name for a part's file: no path in it, not hidden */
static void file_name(const CTUI_WM_MAIL_PART *part, char *out, size_t cap) {
  if (part->name[0]) {
    snprintf(out, cap, "%s", part->name);
  }

  else if (!strcmp(part->type, "message")) {
    snprintf(out, cap, "message-%s.eml", part->section);
  }

  else {
    snprintf(out, cap, "part-%s.%s", part->section,
             part->subtype[0] ? part->subtype : "bin");
  }

  for (char *c = out; *c; c++) {
    if (*c == '/' || *c == '\\') {
      *c = '_';
    }
  }

  if (out[0] == '.' || !out[0]) {
    out[0] = '_';
  }
}

static int tmp_dir(MAIL_UI *ui) {
  if (ui->tmp[0]) {
    return 0;
  }

  const char *value = getenv("XDG_RUNTIME_DIR");
  char base[4096];

  if (value && value[0] == '/') {
    snprintf(base, sizeof base, "%s/ctui-mail", value);
  }

  else {
    snprintf(base, sizeof base, "/tmp/ctui-mail-%u", (unsigned)getuid());
  }

  if (mkdir(base, 0700) != 0 && errno != EEXIST) {
    return -1;
  }

  snprintf(ui->tmp, sizeof ui->tmp, "%s/%d", base, (int)getpid());
  if (mkdir(ui->tmp, 0700) != 0 && errno != EEXIST) {
    ui->tmp[0] = '\0';
    return -1;
  }

  return 0;
}

void ctui_wm_mail_rd_tmp_remove(MAIL_UI *ui) {
  if (!ui->tmp[0]) {
    return;
  }

  DIR *folder = opendir(ui->tmp);
  struct dirent *entry;

  while (folder && (entry = readdir(folder)) != NULL) {
    if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0) {
      char path[8400];
      snprintf(path, sizeof path, "%s/%s", ui->tmp, entry->d_name);
      unlink(path);
    }
  }

  if (folder) {
    closedir(folder);
  }

  rmdir(ui->tmp);
}

void ctui_wm_mail_rd_attachment(MAIL_UI *ui, int open) {
  if (!ui->view || ui->att_sel < 0 || ui->att_sel >= ui->natts) {
    ctui_wm_mail_rd_status(ui, 0, "no attachment here");
    return;
  }

  if (ui->att_op.active) {
    ctui_wm_mail_rd_status(ui, 0, "one attachment at a time: wait for it");
    return;
  }

  const CTUI_WM_MAIL_PART *part = &ui->head.parts.p[ui->atts[ui->att_sel]];
  char name[300];

  file_name(part, name, sizeof name);
  if (open) {
    if (tmp_dir(ui) != 0) {
      ctui_wm_mail_rd_status(ui, 1, "can't make a temporary dir");
      return;
    }

    snprintf(ui->att_op.path, sizeof ui->att_op.path, "%s/%s", ui->tmp, name);
  }

  else {
    char dir[4096] = "";
    const char *home = getenv("HOME");
    struct stat file_info;

    if (home) {
      snprintf(dir, sizeof dir, "%s/Downloads", home);
      if (stat(dir, &file_info) != 0 || !S_ISDIR(file_info.st_mode)) {
        snprintf(dir, sizeof dir, "%s", home);
      }
    }

    int rc = ctui_wm_appshell_choose(ui->sh, "save", dir[0] ? dir : NULL, name,
                                     "Save the attachment", NULL,
                                     ui->att_op.path, sizeof ui->att_op.path);
    if (rc <= 0) {
      ctui_wm_mail_rd_status(ui, rc < 0, "%s",
                             rc < 0 ? "ctui-files couldn't be run"
                                    : "not saved");
      return;
    }
  }

  ui->att_op.active = 1;
  ui->att_op.open = open;
  ui->att_op.id = -(++ui->agen);
  snprintf(ui->att_op.enc, sizeof ui->att_op.enc, "%s", part->encoding);
  CTUI_WM_MAIL_REQ request = {.kind = CTUI_WM_MAIL_REQ_SECTIONS,
                              .id = ui->att_op.id,
                              .uid = ui->head.uid,
                              .nsecs = 1};

  snprintf(request.secs[0], sizeof request.secs[0], "%s", part->section);
  snprintf(request.mailbox, sizeof request.mailbox, "%s", ui->view_box);
  ctui_wm_mail_rd_ask(ui, ui->cur, &request);
  ctui_wm_mail_rd_status(ui, 0, "fetching %s…", name);
}

void ctui_wm_mail_rd_attachment_came(MAIL_UI *ui, CTUI_WM_MAIL_EV *event) {
  ui->att_op.active = 0;
  CTUI_BUF out = {0};
  ctui_wm_mail_decode(ui->att_op.enc, event->secs[0].s ? event->secs[0].s : "",
                      event->secs[0].len, &out);
  int fd = open(ui->att_op.path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
                ui->att_op.open ? 0600 : 0644);
  size_t done = 0;

  while (fd >= 0 && done < out.len) {
    ssize_t w = write(fd, out.s + done, out.len - done);
    if (w <= 0) {
      break;
    }

    done += (size_t)w;
  }

  int ok = fd >= 0 && done == out.len && close(fd) == 0;
  if (!ok && fd >= 0) {
    close(fd);
  }

  free(out.s);
  if (!ok) {
    ctui_wm_mail_rd_status(ui, 1, "%s: %s", ui->att_op.path, strerror(errno));
    return;
  }

  if (ui->att_op.open) {
    int failed = ctui_wm_appshell_open(ui->sh, ui->att_op.path) != 0;
    ctui_wm_mail_rd_status(ui, failed, "%s %s",
                           failed ? "can't open" : "opened",
                           strrchr(ui->att_op.path, '/') + 1);
  }

  else {
    ctui_wm_mail_rd_status(ui, 0, "saved %s", ui->att_op.path);
  }
}

void ctui_wm_mail_rd_link(MAIL_UI *ui, const char *url) {
  if (!url) {
    return;
  }

  if (strncasecmp(url, "https://", 8) != 0 &&
      strncasecmp(url, "http://", 7) != 0) {
    ctui_wm_mail_rd_status(ui, 0, "%s: only web links open from here", url);
    return;
  }

  int failed = ctui_wm_appshell_open(ui->sh, url) != 0;
  ctui_wm_mail_rd_status(ui, failed, "%s %s", failed ? "can't open" : "opened",
                         url);
}
