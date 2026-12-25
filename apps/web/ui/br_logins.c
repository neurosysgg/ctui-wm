/* ctui-web's page view: a saved login filled into the page's login form
 * (notes/password-manager.md, pw2): the store the user named
 * (passwords.h) through the moz plugin's `pass` slot, opened the first
 * time a login form shows; a hint when the page's site has logins, `p`
 * fills one (a menu of user names when there are more), the primary
 * password asked for once. Nothing is filled without the key, nothing
 * sent. */
#define _GNU_SOURCE

#include "browser_internal.h"
#include "passwords.h"

#include "base/jsonedit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* the store: not tried yet (0), open (1), none (-1: not set, or it
 * failed -- why says) */

/* the form the menu fills, on its page (still the one with the keys and
 * the same tree when an item is picked), and the logins it offers */

/* the document last looked at for the hint, and its count */

/* the primary password's box */

/* the store open: 1, or 0 (lg.why says why not) */
static int store(WEB_UI *ui) {
  if (ui->lg.state) {
    return ui->lg.state > 0;
  }

  ui->lg.state = -1;
  char path[4096];
  char from[4096];
  char used[4096];
  char err[512];
  struct stat file_info;
  char *text =
      ctui_wm_web_home_path("passwords.json", path, sizeof path) == 0 &&
              stat(path, &file_info) == 0
          ? ctui_wm_jsonedit_load(path, err, sizeof err)
          : NULL;
  int on = ctui_wm_web_pass_from(text, from, sizeof from);

  free(text);
  if (!on) {
    snprintf(ui->lg.why, sizeof ui->lg.why,
             "no saved logins: `ctui-web passwords zen` reads Zen's");
    return 0;
  }

  const CTUI_WM_PLUGIN *moz = ctui_wm_plugin_load("moz", NULL, err, sizeof err);
  ui->lg.pass = moz ? moz->pass : NULL;

  if (!ui->lg.pass) {
    snprintf(ui->lg.why, sizeof ui->lg.why, "can't read saved logins: %s",
             moz ? "the moz plugin has no pass slot" : err);
    return 0;
  }

  if (ctui_wm_web_pass_open(ui->lg.pass, from, getenv("HOME"), used,
                            sizeof used, err, sizeof err) != 0) {
    snprintf(ui->lg.why, sizeof ui->lg.why, "saved logins (%s): %s", from, err);
    return 0;
  }

  ui->lg.state = 1;
  return 1;
}

/* origin without its scheme, to say */
static const char *host_of(const char *origin) {
  const char *h = strstr(origin, "://");
  return h ? h + 3 : origin;
}

int ctui_wm_web_br_logins_tick(WEB_UI *ui) {
  CTUI_WM_PAGE *page = ctui_wm_web_br_pg(ui);
  int links = page->view.lines.nlinks;

  if (page == ui->lg.seen && page->trees == ui->lg.seen_trees &&
      links == ui->lg.seen_links) {
    return 0;
  }

  ui->lg.seen = page;
  ui->lg.seen_trees = page->trees;
  ui->lg.seen_links = links;
  ui->lg.count = 0;
  CTUI_WM_PAGE_LOGIN login;

  if (!ctui_wm_page_login_form(page, &login) || !store(ui)) {
    return 0;
  }

  ui->lg.count = ui->lg.pass->count(login.origin);
  if (!ui->lg.count || ui->editing || ui->dlg.open) {
    return 0;
  }

  ctui_wm_web_br_status(ui, 0, "%d saved login%s for %s: p fills %s",
                        ui->lg.count, ui->lg.count == 1 ? "" : "s",
                        host_of(login.origin),
                        ui->lg.count == 1 ? "it" : "one");
  return 1;
}

int ctui_wm_web_br_logins_count(WEB_UI *ui) { return ui->lg.count; }

/* --- the primary password --- */

/* asked for in a box (the run loop run until it's answered) and given
 * to the store: 1 unlocked, 0 not (said) */
static int unlock(WEB_UI *ui) {
  char err[256];
  const char *wrong = NULL;
  char *text = ui->lg.text;

  for (;;) {
    snprintf(text, sizeof ui->lg.text,
             "%s%sThe primary password of the browser's "
             "saved logins:",
             wrong ? wrong : "", wrong ? ". " : "");
    ctui_entry_clear(&ui->lg.pw);
    ui->dlg = (CTUI_DIALOG){.title = "Saved logins",
                            .text = text,
                            .buttons = {"Unlock", "Cancel"},
                            .button_count = 2,
                            .progress = -1,
                            .entry = &ui->lg.pw,
                            .width = 56,
                            .style = &ui->sh->style,
                            .open = 1};
    ui->lg.asking = 1;
    ui->lg.answered = 0;
    ui->lg.button = -1;
    int ok = ctui_app_run_until(&ui->app, ui->screen, 0, &ui->lg.answered);

    ui->lg.asking = 0;
    ui->dlg.open = 0;

    if (!ok || ui->lg.button != 0) {
      ctui_entry_clear(&ui->lg.pw);
      ctui_wm_web_br_status(ui, 0, "not unlocked: nothing filled");
      return 0;
    }

    int rc = ui->lg.pass->unlock(ui->lg.pw_text, err, sizeof err);
    ctui_entry_clear(&ui->lg.pw);

    if (rc == 0) {
      return 1;
    }

    wrong = "Wrong";
  }
}

int ctui_wm_web_br_logins_dlg_done(WEB_UI *ui, int button) {
  if (!ui->lg.asking) {
    return 0;
  }

  ui->lg.button = button;
  ui->lg.answered = 1;
  return 1;
}

/* --- filling --- */

static void drop_found(WEB_UI *ui) {
  if (ui->lg.pass) {
    ui->lg.pass->logins_free(ui->lg.found, ui->lg.nfound);
  }

  ui->lg.found = NULL;
  ui->lg.nfound = 0;
}

/* lg.found's login i into lg.form */
static void fill(WEB_UI *ui, int i) {
  CTUI_WM_PAGE *page = ui->lg.form_page;
  char err[256];

  if (i < 0 || i >= ui->lg.nfound || page != ctui_wm_web_br_pg(ui)) {
    return;
  }

  const CTUI_WM_PASS_LOGIN *login = &ui->lg.found[i];
  char *secret = ui->lg.pass->secret(login->id, err, sizeof err);

  if (!secret) {
    ctui_wm_web_br_status(ui, 1, "%s's password: %s", login->user, err);
    return;
  }

  int rc = ctui_wm_page_login_fill(page, &ui->lg.form, login->user_field,
                                   *login->user ? login->user : NULL, secret);
  explicit_bzero(secret, strlen(secret));
  free(secret);

  if (rc != 0) {
    ctui_wm_web_br_status(ui, 1, "the page changed: nothing filled");
    return;
  }

  ctui_wm_web_br_status(ui, 0, "%s filled: Enter sends it%s",
                        *login->user ? login->user : "the password",
                        strncmp(ui->lg.form.origin, "http://", 7)
                            ? ""
                            : " (plain http: readable on the way)");
}

void ctui_wm_web_br_logins_pick(WEB_UI *ui, int item) {
  fill(ui, item);
  drop_found(ui);
}

/* the password field's link, -1 not shown */
static int pass_link(const CTUI_WM_PAGE *page, int pass) {
  for (int i = 0; i < page->view.lines.nlinks; i++) {
    if (page->view.lines.link_line[i] >= 0 &&
        cmarkup_control(page->view.doc, i) == pass) {
      return i;
    }
  }

  return -1;
}

void ctui_wm_web_br_logins(WEB_UI *ui) {
  CTUI_WM_PAGE *page = ctui_wm_web_br_pg(ui);
  CTUI_WM_PAGE_LOGIN login;
  char top[512];
  char err[512];

  if (!ctui_wm_page_login_form(page, &login)) {
    ctui_wm_web_br_status(ui, 1, "no login form on this page");
    return;
  }

  if (page != &ui->wv->page &&
      (!ui->wv->page.cur.url ||
       ctui_wm_url_origin(ui->wv->page.cur.url, top, sizeof top) != 0 ||
       strcmp(top, login.origin) != 0)) {
    ctui_wm_web_br_status(ui, 1, "a frame from another site (%s): not filled",
                          host_of(login.origin));
    return;
  }

  if (login.get) {
    ctui_wm_web_br_status(ui, 1,
                          "a GET form: the password would be in its "
                          "address, not filled");
    return;
  }

  if (!store(ui)) {
    ctui_wm_web_br_status(ui, 1, "%s", ui->lg.why);
    return;
  }

  drop_found(ui);
  int rc;

  while ((rc = ui->lg.pass->find(login.origin, login.action, &ui->lg.found,
                                 &ui->lg.nfound, err, sizeof err)) == 1) {
    if (!unlock(ui)) {
      return;
    }
  }

  if (rc != 0) {
    ctui_wm_web_br_status(ui, 1, "saved logins: %s", err);
    return;
  }

  ui->lg.form = login;
  ui->lg.form_page = page;

  if (!ui->lg.nfound) {
    ctui_wm_web_br_status(
        ui, 1,
        ui->lg.pass->count(login.origin)
            ? "%s's saved logins are for a form sending elsewhere, not to %s"
            : "no saved login for %s",
        host_of(login.origin), host_of(login.action));
    return;
  }

  if (ui->lg.nfound == 1) {
    ctui_wm_web_br_logins_pick(ui, 0);
    return;
  }

  /* which one: a menu under the password field */
  char (*labels)[160] = ui->lg.labels;
  const char *label_list[CTUI_WM_WEB_ITEMS] = {0};
  int total =
      ui->lg.nfound < CTUI_WM_WEB_ITEMS ? ui->lg.nfound : CTUI_WM_WEB_ITEMS;

  for (int i = 0; i < total; i++) {
    const CTUI_WM_PASS_LOGIN *pass_login = &ui->lg.found[i];
    snprintf(labels[i], sizeof labels[i], "%s%s",
             *pass_login->user ? pass_login->user : "(no user name)",
             strcmp(pass_login->origin, login.origin) ? "  (saved for http)"
                                                      : "");
    label_list[i] = labels[i];
  }

  if (!ctui_wm_web_br_logins_menu(ui, pass_link(page, login.pass), label_list,
                                  total)) {
    ctui_wm_web_br_logins_pick(ui, 0);
  }
}

void ctui_wm_web_br_logins_free(WEB_UI *ui) {
  drop_found(ui);
  if (ui->lg.pass) {
    ui->lg.pass->close();
  }
}
