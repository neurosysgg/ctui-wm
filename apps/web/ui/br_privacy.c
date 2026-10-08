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
static int g_dlg_kind;
static CTUI_WM_PAGE *g_dlg_page; /* DLG_POST's: whose form waits */
static char g_dlg_site[256], g_dlg_text[768];

/* --- cookies and forms sent (the privacy rules: web/cookies.h) --- */

static const char *const POLICY_SAYS[] = {
    "not decided: its cookies are dropped", "allowed till ctui-web closes",
    "kept signed in (on disk)", "never allowed"};

/* p's form sent */
static void post_send(CTUI_WM_PAGE *p) {
  char site[256];
  if (ctui_wm_page_post(p) != 0) {
    ctui_wm_web_br_status(1, "the form can't be sent");
  } else if (g_jar && ctui_wm_cookies_url_site(p->want ? p->want : "", site,
                                               sizeof site) == 0) {
    ctui_wm_web_br_status(0, "form sent to %s", site);
  }
}

/* p's form waiting: sent at once over https to a site decided about,
 * else asked about first -- cookies for an undecided site (a sign-in
 * wants them), a plain http connection (what's typed can be read on
 * the way) */
void ctui_wm_web_br_post_ask(CTUI_WM_PAGE *p) {
  if (!p->post_url) {
    return;
  }
  int plain = !strncasecmp(p->post_url, "http://", 7);
  int policy = CTUI_WM_COOKIES_NEVER;
  if (g_jar && ctui_wm_cookies_url_site(p->post_url, g_dlg_site,
                                        sizeof g_dlg_site) == 0) {
    policy = ctui_wm_cookies_policy(g_jar, g_dlg_site);
  }
  if (!plain && policy != CTUI_WM_COOKIES_ASK) {
    post_send(p);
    return;
  }
  const char *clear =
      plain ? "This form goes over a plain connection (http): what's in it, "
              "a password too, can be read on the way."
            : "";
  g_dlg = (CTUI_DIALOG){.title = plain ? "Security Information" : "Cookies",
                        .text = g_dlg_text,
                        .progress = -1,
                        .width = 60,
                        .style = &g_sh->style,
                        .open = 1};
  if (policy == CTUI_WM_COOKIES_ASK) {
    snprintf(g_dlg_text, sizeof g_dlg_text,
             "Sending this form to %s. If it signs you in, the site needs "
             "cookies to know you from page to page: kept signed in (on disk "
             "till you sign out), for this session, or never. %s",
             g_dlg_site, clear);
    g_dlg.buttons[0] = "Keep me signed in";
    g_dlg.buttons[1] = "This session";
    g_dlg.buttons[2] = "Never";
    g_dlg.buttons[3] = "Cancel";
    g_dlg.button_count = 4;
    g_dlg.focus = 1;
  } else {
    snprintf(g_dlg_text, sizeof g_dlg_text, "%s Send it anyway?", clear);
    g_dlg.buttons[0] = "Send Anyway";
    g_dlg.buttons[1] = "Cancel";
    g_dlg.button_count = 2;
    g_dlg.focus = 1;
  }
  g_dlg_kind = DLG_POST;
  g_dlg_page = p;
}

/* the shown page's site's cookies: what they are now, and a choice */
void ctui_wm_web_br_site_ask(void) {
  const char *u = ctui_wm_web_br_pg()->cur.url;
  if (!g_jar || !u ||
      ctui_wm_cookies_url_site(u, g_dlg_site, sizeof g_dlg_site) != 0) {
    ctui_wm_web_br_status(1, "this page has no site to keep cookies for");
    return;
  }
  int policy = ctui_wm_cookies_policy(g_jar, g_dlg_site);
  int n = ctui_wm_cookies_count(g_jar, g_dlg_site, (long long)time(NULL));
  int wanted = ctui_wm_cookies_wanted(g_jar, g_dlg_site);
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "%s: %s; %d cookie%s held.%s Another site's cookies are never "
           "kept nor sent, whatever this says.",
           g_dlg_site, POLICY_SAYS[policy], n, n == 1 ? "" : "s",
           wanted ? " It has tried to set some." : "");
  ctui_wm_cookies_asked(g_jar, g_dlg_site);
  g_dlg = (CTUI_DIALOG){.title = "Cookies",
                        .text = g_dlg_text,
                        .buttons = {"Keep signed in", "This session", "Never",
                                    "Sign out", "Cancel"},
                        .button_count = 5,
                        .focus = 4,
                        .progress = -1,
                        .width = 60,
                        .style = &g_sh->style,
                        .open = 1};
  g_dlg_kind = DLG_SITE;
}

/* the box answered: button (-1 cancelled) */
void ctui_wm_web_br_dlg_done(int button) {
  if (ctui_wm_web_br_logins_dlg_done(button) ||
      ctui_wm_web_br_scripts_dlg_done(button)) {
    return;
  }
  static const int POLICY[] = {CTUI_WM_COOKIES_KEEP, CTUI_WM_COOKIES_ALLOW,
                               CTUI_WM_COOKIES_NEVER};
  if (g_dlg_kind == DLG_POST) {
    CTUI_WM_PAGE *p = g_dlg_page;
    g_dlg_page = NULL;
    int cancel = button < 0 || button == g_dlg.button_count - 1;
    if (cancel) {
      ctui_wm_page_post_drop(p);
      ctui_wm_web_br_status(0, "the form wasn't sent");
      return;
    }
    if (g_dlg.button_count > 2 && g_jar) {
      ctui_wm_cookies_decide(g_jar, g_dlg_site, POLICY[button]);
    }
    post_send(p);
    return;
  }
  if (button < 0 || button > 3 || !g_jar) {
    ctui_wm_web_br_status(0, "");
    return;
  }
  if (button == 3) {
    ctui_wm_cookies_forget(g_jar, g_dlg_site);
    ctui_wm_cookies_save(g_jar);
    ctui_wm_web_br_status(0, "signed out of %s: its cookies dropped",
                          g_dlg_site);
    return;
  }
  int was = ctui_wm_cookies_policy(g_jar, g_dlg_site);
  if (ctui_wm_cookies_decide(g_jar, g_dlg_site, POLICY[button]) != 0) {
    ctui_wm_web_br_status(1, "%s: decided, but the list couldn't be written",
                          g_dlg_site);
  } else {
    ctui_wm_web_br_status(0, "%s: %s", g_dlg_site, POLICY_SAYS[POLICY[button]]);
  }
  ctui_wm_cookies_save(g_jar);
  /* newly allowed: the page again, so the site can set them */
  if (was != CTUI_WM_COOKIES_ALLOW && was != CTUI_WM_COOKIES_KEEP &&
      POLICY[button] != CTUI_WM_COOKIES_NEVER && ctui_wm_web_br_pg()->cur.url) {
    ctui_wm_page_reload(ctui_wm_web_br_pg());
  }
}

void ctui_wm_web_br_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (g_dlg.open) {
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
void ctui_wm_web_br_cookie_hint(void) {
  static char said[256];
  char site[256];
  const char *u = g_wv->page.cur.url;
  if (!g_jar || !u || ctui_wm_cookies_url_site(u, site, sizeof site) != 0) {
    return;
  }
  if (strcmp(site, said) && !g_editing && ctui_wm_cookies_wanted(g_jar, site)) {
    snprintf(said, sizeof said, "%s", site);
    ctui_wm_web_br_status(0, "%s wants cookies: K decides", site);
  } else if (strcmp(site, said)) {
    said[0] = '\0';
  }
}
