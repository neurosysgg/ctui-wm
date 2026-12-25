/* ctui-web's page view: the boxes that ask -- a site's cookies kept or
 * not, a form about to go out in the clear (web/cookies.h has the rules;
 * browser_internal.h) */
#define _GNU_SOURCE

#include "browser_internal.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>

enum { DLG_POST, DLG_SITE };

/* --- cookies and forms sent (the privacy rules: web/cookies.h) --- */

static const char *const POLICY_SAYS[] = {
    "not decided: its cookies are dropped", "allowed till ctui-web closes",
    "kept signed in (on disk)", "never allowed"};

/* `page`'s form sent */
static void post_send(WEB_UI *ui, CTUI_WM_PAGE *page) {
  char site[256];
  if (ctui_wm_page_post(page) != 0) {
    ctui_wm_web_br_status(ui, 1, "the form can't be sent");
  }

  else if (ui->jar && ctui_wm_cookies_url_site(page->want ? page->want : "",
                                               site, sizeof site) == 0) {
    ctui_wm_web_br_status(ui, 0, "form sent to %s", site);
  }
}

/* `page`'s form waiting: sent at once over https to a site decided about,
 * else asked about first -- cookies for an undecided site (a sign-in
 * wants them), a plain http connection (what's typed can be read on
 * the way) */
void ctui_wm_web_br_post_ask(WEB_UI *ui, CTUI_WM_PAGE *page) {
  if (!page->post_url) {
    return;
  }

  int plain = !strncasecmp(page->post_url, "http://", 7);
  int policy = CTUI_WM_COOKIES_NEVER;

  if (ui->jar && ctui_wm_cookies_url_site(page->post_url, ui->pv.dlg_site,
                                          sizeof ui->pv.dlg_site) == 0) {
    policy = ctui_wm_cookies_policy(ui->jar, ui->pv.dlg_site);
  }

  if (!plain && policy != CTUI_WM_COOKIES_ASK) {
    post_send(ui, page);
    return;
  }

  const char *clear =
      plain ? "This form goes over a plain connection (http): what's in it, "
              "a password too, can be read on the way."
            : "";
  ui->dlg = (CTUI_DIALOG){.title = plain ? "Security Information" : "Cookies",
                          .text = ui->pv.dlg_text,
                          .progress = -1,
                          .width = 60,
                          .style = &ui->sh->style,
                          .open = 1};

  if (policy == CTUI_WM_COOKIES_ASK) {
    snprintf(ui->pv.dlg_text, sizeof ui->pv.dlg_text,
             "Sending this form to %s. If it signs you in, the site needs "
             "cookies to know you from page to page: kept signed in (on disk "
             "till you sign out), for this session, or never. %s",
             ui->pv.dlg_site, clear);
    ui->dlg.buttons[0] = "Keep me signed in";
    ui->dlg.buttons[1] = "This session";
    ui->dlg.buttons[2] = "Never";
    ui->dlg.buttons[3] = "Cancel";
    ui->dlg.button_count = 4;
    ui->dlg.focus = 1;
  }

  else {
    snprintf(ui->pv.dlg_text, sizeof ui->pv.dlg_text, "%s Send it anyway?",
             clear);
    ui->dlg.buttons[0] = "Send Anyway";
    ui->dlg.buttons[1] = "Cancel";
    ui->dlg.button_count = 2;
    ui->dlg.focus = 1;
  }

  ui->pv.dlg_kind = DLG_POST;
  ui->pv.dlg_page = page;
}

/* the shown page's site's cookies: what they are now, and a choice */
void ctui_wm_web_br_site_ask(WEB_UI *ui) {
  const char *page_url = ctui_wm_web_br_pg(ui)->cur.url;
  if (!ui->jar || !page_url ||
      ctui_wm_cookies_url_site(page_url, ui->pv.dlg_site,
                               sizeof ui->pv.dlg_site) != 0) {
    ctui_wm_web_br_status(ui, 1, "this page has no site to keep cookies for");
    return;
  }

  int policy = ctui_wm_cookies_policy(ui->jar, ui->pv.dlg_site);
  int count =
      ctui_wm_cookies_count(ui->jar, ui->pv.dlg_site, (long long)time(NULL));
  int wanted = ctui_wm_cookies_wanted(ui->jar, ui->pv.dlg_site);

  snprintf(ui->pv.dlg_text, sizeof ui->pv.dlg_text,
           "%s: %s; %d cookie%s held.%s Another site's cookies are never "
           "kept nor sent, whatever this says.",
           ui->pv.dlg_site, POLICY_SAYS[policy], count, count == 1 ? "" : "s",
           wanted ? " It has tried to set some." : "");
  ctui_wm_cookies_asked(ui->jar, ui->pv.dlg_site);
  ui->dlg = (CTUI_DIALOG){.title = "Cookies",
                          .text = ui->pv.dlg_text,
                          .buttons = {"Keep signed in", "This session", "Never",
                                      "Sign out", "Cancel"},
                          .button_count = 5,
                          .focus = 4,
                          .progress = -1,
                          .width = 60,
                          .style = &ui->sh->style,
                          .open = 1};
  ui->pv.dlg_kind = DLG_SITE;
}

/* the box answered: button (-1 cancelled) */
void ctui_wm_web_br_dlg_done(WEB_UI *ui, int button) {
  if (ctui_wm_web_br_logins_dlg_done(ui, button) ||
      ctui_wm_web_br_scripts_dlg_done(ui, button)) {
    return;
  }

  static const int POLICY[] = {CTUI_WM_COOKIES_KEEP, CTUI_WM_COOKIES_ALLOW,
                               CTUI_WM_COOKIES_NEVER};
  if (ui->pv.dlg_kind == DLG_POST) {
    CTUI_WM_PAGE *page = ui->pv.dlg_page;
    ui->pv.dlg_page = NULL;
    int cancel = button < 0 || button == ui->dlg.button_count - 1;

    if (cancel) {
      ctui_wm_page_post_drop(page);
      ctui_wm_web_br_status(ui, 0, "the form wasn't sent");
      return;
    }

    if (ui->dlg.button_count > 2 && ui->jar) {
      ctui_wm_cookies_decide(ui->jar, ui->pv.dlg_site, POLICY[button]);
    }

    post_send(ui, page);
    return;
  }

  if (button < 0 || button > 3 || !ui->jar) {
    ctui_wm_web_br_status(ui, 0, "");
    return;
  }

  if (button == 3) {
    ctui_wm_cookies_forget(ui->jar, ui->pv.dlg_site);
    ctui_wm_cookies_save(ui->jar);
    ctui_wm_web_br_status(ui, 0, "signed out of %s: its cookies dropped",
                          ui->pv.dlg_site);

    return;
  }

  int was = ctui_wm_cookies_policy(ui->jar, ui->pv.dlg_site);
  if (ctui_wm_cookies_decide(ui->jar, ui->pv.dlg_site, POLICY[button]) != 0) {
    ctui_wm_web_br_status(ui, 1,
                          "%s: decided, but the list couldn't be written",
                          ui->pv.dlg_site);
  }

  else {
    ctui_wm_web_br_status(ui, 0, "%s: %s", ui->pv.dlg_site,
                          POLICY_SAYS[POLICY[button]]);
  }

  ctui_wm_cookies_save(ui->jar);
  /* newly allowed: the page again, so the site can set them */
  if (was != CTUI_WM_COOKIES_ALLOW && was != CTUI_WM_COOKIES_KEEP &&
      POLICY[button] != CTUI_WM_COOKIES_NEVER &&
      ctui_wm_web_br_pg(ui)->cur.url) {
    ctui_wm_page_reload(ctui_wm_web_br_pg(ui));
  }
}

void ctui_wm_web_br_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WEB_UI *ui = WEB_UI_OF(self, dlg_w);
  if (ui->dlg.open) {
    ctui_dialog_render(self, comp);
  }
}

void ctui_wm_web_br_dlg_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

/* a site that tried to set cookies while undecided: said once a visit
 * to it (K's box says it too, until it's decided) */
void ctui_wm_web_br_cookie_hint(WEB_UI *ui) {
  char site[256];
  const char *page_url = ui->wv->page.cur.url;

  if (!ui->jar || !page_url ||
      ctui_wm_cookies_url_site(page_url, site, sizeof site) != 0) {
    return;
  }

  if (strcmp(site, ui->pv.said) && !ui->editing &&
      ctui_wm_cookies_wanted(ui->jar, site)) {
    snprintf(ui->pv.said, sizeof ui->pv.said, "%s", site);
    ctui_wm_web_br_status(ui, 0, "%s wants cookies: K decides", site);
  }

  else if (strcmp(site, ui->pv.said)) {
    ui->pv.said[0] = '\0';
  }
}
