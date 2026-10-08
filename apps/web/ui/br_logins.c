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
 * failed -- g_why says) */
static const CTUI_WM_PASS_OPS *g_pass;
static int g_state;
static char g_why[600];

/* the form the menu fills, on its page (still the one with the keys and
 * the same tree when an item is picked), and the logins it offers */
static CTUI_WM_PAGE_LOGIN g_form;
static CTUI_WM_PAGE *g_form_page;
static CTUI_WM_PASS_LOGIN *g_found;
static int g_nfound;

/* the document last looked at for the hint, and its count */
static const CTUI_WM_PAGE *g_seen;
static unsigned g_seen_trees;
static int g_seen_links = -1, g_count;

/* the primary password's box */
static char g_pw_text[256];
static CTUI_ENTRY g_pw = {
    .buf = g_pw_text, .cap = sizeof g_pw_text, .secret = 1};
static int g_asking, g_answered, g_button;

/* the store open: 1, or 0 (g_why says why not) */
static int store(void) {
  if (g_state) {
    return g_state > 0;
  }
  g_state = -1;
  char path[4096], from[4096], used[4096], err[512];
  struct stat st;
  char *text =
      ctui_wm_web_home_path("passwords.json", path, sizeof path) == 0 &&
              stat(path, &st) == 0
          ? ctui_wm_jsonedit_load(path, err, sizeof err)
          : NULL;
  int on = ctui_wm_web_pass_from(text, from, sizeof from);
  free(text);
  if (!on) {
    snprintf(g_why, sizeof g_why,
             "no saved logins: `ctui-web passwords zen` reads Zen's");
    return 0;
  }
  const CTUI_WM_PLUGIN *moz = ctui_wm_plugin_load("moz", NULL, err, sizeof err);
  g_pass = moz ? moz->pass : NULL;
  if (!g_pass) {
    snprintf(g_why, sizeof g_why, "can't read saved logins: %s",
             moz ? "the moz plugin has no pass slot" : err);
    return 0;
  }
  if (ctui_wm_web_pass_open(g_pass, from, getenv("HOME"), used, sizeof used,
                            err, sizeof err) != 0) {
    snprintf(g_why, sizeof g_why, "saved logins (%s): %s", from, err);
    return 0;
  }
  g_state = 1;
  return 1;
}

/* origin without its scheme, to say */
static const char *host_of(const char *origin) {
  const char *h = strstr(origin, "://");
  return h ? h + 3 : origin;
}

int ctui_wm_web_br_logins_tick(void) {
  CTUI_WM_PAGE *p = ctui_wm_web_br_pg();
  int links = p->view.lines.nlinks;
  if (p == g_seen && p->trees == g_seen_trees && links == g_seen_links) {
    return 0;
  }
  g_seen = p;
  g_seen_trees = p->trees;
  g_seen_links = links;
  g_count = 0;
  CTUI_WM_PAGE_LOGIN f;
  if (!ctui_wm_page_login_form(p, &f) || !store()) {
    return 0;
  }
  g_count = g_pass->count(f.origin);
  if (!g_count || g_editing || g_dlg.open) {
    return 0;
  }
  ctui_wm_web_br_status(0, "%d saved login%s for %s: p fills %s", g_count,
                        g_count == 1 ? "" : "s", host_of(f.origin),
                        g_count == 1 ? "it" : "one");
  return 1;
}

int ctui_wm_web_br_logins_count(void) { return g_count; }

/* --- the primary password --- */

/* asked for in a box (the run loop run until it's answered) and given
 * to the store: 1 unlocked, 0 not (said) */
static int unlock(void) {
  char err[256];
  const char *wrong = NULL;
  static char text[300];
  for (;;) {
    snprintf(text, sizeof text,
             "%s%sThe primary password of the browser's "
             "saved logins:",
             wrong ? wrong : "", wrong ? ". " : "");
    ctui_entry_clear(&g_pw);
    g_dlg = (CTUI_DIALOG){.title = "Saved logins",
                          .text = text,
                          .buttons = {"Unlock", "Cancel"},
                          .button_count = 2,
                          .progress = -1,
                          .entry = &g_pw,
                          .width = 56,
                          .style = &g_sh->style,
                          .open = 1};
    g_asking = 1;
    g_answered = 0;
    g_button = -1;
    int ok = ctui_app_run_until(&g_app, g_screen, 0, &g_answered);
    g_asking = 0;
    g_dlg.open = 0;
    if (!ok || g_button != 0) {
      ctui_entry_clear(&g_pw);
      ctui_wm_web_br_status(0, "not unlocked: nothing filled");
      return 0;
    }
    int rc = g_pass->unlock(g_pw_text, err, sizeof err);
    ctui_entry_clear(&g_pw);
    if (rc == 0) {
      return 1;
    }
    wrong = "Wrong";
  }
}

int ctui_wm_web_br_logins_dlg_done(int button) {
  if (!g_asking) {
    return 0;
  }
  g_button = button;
  g_answered = 1;
  return 1;
}

/* --- filling --- */

static void drop_found(void) {
  if (g_pass) {
    g_pass->logins_free(g_found, g_nfound);
  }
  g_found = NULL;
  g_nfound = 0;
}

/* g_found's login i into g_form */
static void fill(int i) {
  CTUI_WM_PAGE *p = g_form_page;
  char err[256];
  if (i < 0 || i >= g_nfound || p != ctui_wm_web_br_pg()) {
    return;
  }
  const CTUI_WM_PASS_LOGIN *l = &g_found[i];
  char *secret = g_pass->secret(l->id, err, sizeof err);
  if (!secret) {
    ctui_wm_web_br_status(1, "%s's password: %s", l->user, err);
    return;
  }
  int rc = ctui_wm_page_login_fill(p, &g_form, l->user_field,
                                   *l->user ? l->user : NULL, secret);
  explicit_bzero(secret, strlen(secret));
  free(secret);
  if (rc != 0) {
    ctui_wm_web_br_status(1, "the page changed: nothing filled");
    return;
  }
  ctui_wm_web_br_status(0, "%s filled: Enter sends it%s",
                        *l->user ? l->user : "the password",
                        strncmp(g_form.origin, "http://", 7)
                            ? ""
                            : " (plain http: readable on the way)");
}

void ctui_wm_web_br_logins_pick(int item) {
  fill(item);
  drop_found();
}

/* the password field's link, -1 not shown */
static int pass_link(const CTUI_WM_PAGE *p, int pass) {
  for (int i = 0; i < p->view.lines.nlinks; i++) {
    if (p->view.lines.link_line[i] >= 0 &&
        ctui_wm_markup_control(p->view.doc, i) == pass) {
      return i;
    }
  }
  return -1;
}

void ctui_wm_web_br_logins(void) {
  CTUI_WM_PAGE *p = ctui_wm_web_br_pg();
  CTUI_WM_PAGE_LOGIN f;
  char top[512], err[512];
  if (!ctui_wm_page_login_form(p, &f)) {
    ctui_wm_web_br_status(1, "no login form on this page");
    return;
  }
  if (p != &g_wv->page &&
      (!g_wv->page.cur.url ||
       ctui_wm_url_origin(g_wv->page.cur.url, top, sizeof top) != 0 ||
       strcmp(top, f.origin) != 0)) {
    ctui_wm_web_br_status(1, "a frame from another site (%s): not filled",
                          host_of(f.origin));
    return;
  }
  if (f.get) {
    ctui_wm_web_br_status(1, "a GET form: the password would be in its "
                             "address, not filled");
    return;
  }
  if (!store()) {
    ctui_wm_web_br_status(1, "%s", g_why);
    return;
  }
  drop_found();
  int rc;
  while ((rc = g_pass->find(f.origin, f.action, &g_found, &g_nfound, err,
                            sizeof err)) == 1) {
    if (!unlock()) {
      return;
    }
  }
  if (rc != 0) {
    ctui_wm_web_br_status(1, "saved logins: %s", err);
    return;
  }
  g_form = f;
  g_form_page = p;
  if (!g_nfound) {
    ctui_wm_web_br_status(
        1,
        g_pass->count(f.origin)
            ? "%s's saved logins are for a form sending elsewhere, not to %s"
            : "no saved login for %s",
        host_of(f.origin), host_of(f.action));
    return;
  }
  if (g_nfound == 1) {
    ctui_wm_web_br_logins_pick(0);
    return;
  }
  /* which one: a menu under the password field */
  static char labels[CTUI_WM_WEB_ITEMS][160];
  const char *ls[CTUI_WM_WEB_ITEMS] = {0};
  int n = g_nfound < CTUI_WM_WEB_ITEMS ? g_nfound : CTUI_WM_WEB_ITEMS;
  for (int i = 0; i < n; i++) {
    const CTUI_WM_PASS_LOGIN *l = &g_found[i];
    snprintf(labels[i], sizeof labels[i], "%s%s",
             *l->user ? l->user : "(no user name)",
             strcmp(l->origin, f.origin) ? "  (saved for http)" : "");
    ls[i] = labels[i];
  }
  if (!ctui_wm_web_br_logins_menu(pass_link(p, f.pass), ls, n)) {
    ctui_wm_web_br_logins_pick(0);
  }
}

void ctui_wm_web_br_logins_free(void) {
  drop_found();
  if (g_pass) {
    g_pass->close();
  }
}
