/* A page's login form (page.h): found among the controls shown, filled
 * from a password store the way typing would. */
#include "web/page.h"
#include "web/url.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

static int is_input(const CMARKUP_DOM *dom, int elem, const char *type) {
  const char *text = cmarkup_dom_attr(dom, elem, "type");
  return !strcmp(cmarkup_dom_name(dom, elem), "input") &&
         !strcasecmp(text ? text : "text", type);
}

/* a field a user name is typed into: a text, e-mail or phone input */
static int is_user(const CMARKUP_DOM *dom, int elem) {
  return cmarkup_is_field(dom, elem) &&
         (is_input(dom, elem, "text") || is_input(dom, elem, "email") ||
          is_input(dom, elem, "tel"));
}

static int usable(const CMARKUP_DOM *dom, int elem) {
  return !cmarkup_dom_attr(dom, elem, "disabled") &&
         !cmarkup_dom_attr(dom, elem, "readonly");
}

int ctui_wm_page_login_form(const CTUI_WM_PAGE *page,
                            CTUI_WM_PAGE_LOGIN *login) {
  memset(login, 0, sizeof *login);
  login->pass = login->user = login->form = -1;
  const CMARKUP_MARKUP *markup = page->view.doc;
  const CMARKUP_DOM *dom = markup ? cmarkup_dom(markup) : NULL;

  if (!dom || page->source || !page->cur.url ||
      ctui_wm_url_origin(page->cur.url, login->origin, sizeof login->origin) !=
          0) {
    return 0;
  }

  /* the controls shown (laid out on a line), in the order they're
   * drawn: the user name field is the last one before the password field
   * in its form */
  const CMARKUP_LINES *lines = &page->view.lines;
  int last = -1;

  for (int link = 0; link < lines->nlinks && login->pass < 0; link++) {
    int elem = lines->link_line[link] >= 0 ? cmarkup_control(markup, link) : -1;
    if (elem <= 0 || !usable(dom, elem)) {
      continue;
    }

    if (is_input(dom, elem, "password")) {
      login->pass = elem;
      login->form = cmarkup_form_of(dom, elem);
    }

    else if (is_user(dom, elem)) {
      last = elem;
    }
  }

  if (login->pass < 0) {
    return 0;
  }

  if (last >= 0 && cmarkup_form_of(dom, last) == login->form) {
    login->user = last;
  }

  login->trees = page->trees;
  const char *action =
      login->form >= 0 ? cmarkup_dom_attr(dom, login->form, "action") : NULL;
  char url[4096];

  if (!action || !*action ||
      ctui_wm_page_resolve(page, action, url, sizeof url) != 0 ||
      ctui_wm_url_origin(url, login->action, sizeof login->action) != 0) {
    snprintf(login->action, sizeof login->action, "%s", login->origin);
  }

  const char *method =
      login->form >= 0 ? cmarkup_dom_attr(dom, login->form, "method") : NULL;
  login->get = login->form >= 0 && !(method && !strcasecmp(method, "post"));
  return 1;
}

/* the field named name (its name=, else id=) in `login`'s form, -1 none */
static int named(const CMARKUP_DOM *dom, const CTUI_WM_PAGE_LOGIN *login,
                 const char *name) {
  if (!name || !*name) {
    return -1;
  }

  for (int elem = 0; (elem = cmarkup_dom_next(dom, elem, 0, 0)) >= 0;) {
    const char *attr_name = cmarkup_dom_attr(dom, elem, "name");
    const char *id = cmarkup_dom_attr(dom, elem, "id");

    if (((attr_name && !strcmp(attr_name, name)) ||
         (id && !strcmp(id, name))) &&
        is_user(dom, elem) && usable(dom, elem) &&
        cmarkup_form_of(dom, elem) == login->form) {
      return elem;
    }
  }

  return -1;
}

int ctui_wm_page_login_fill(CTUI_WM_PAGE *page, const CTUI_WM_PAGE_LOGIN *login,
                            const char *user_field, const char *user,
                            const char *pass) {
  const CMARKUP_DOM *dom = page->view.doc ? cmarkup_dom(page->view.doc) : NULL;
  if (!dom || login->trees != page->trees || login->pass <= 0 ||
      login->pass >= dom->nnodes) {
    return -1;
  }

  int user_elem = named(dom, login, user_field);
  if (user_elem < 0) {
    user_elem = login->user;
  }

  if (user && user_elem > 0) {
    if (cmarkup_state_set(&page->form, dom, user_elem, "value", user) != 0) {
      return -1;
    }

    ctui_wm_page_fire(page, "input", user_elem, NULL);
    ctui_wm_page_fire(page, "change", user_elem, NULL);
  }

  if (cmarkup_state_set(&page->form, dom, login->pass, "value", pass) != 0) {
    return -1;
  }

  ctui_wm_page_fire(page, "input", login->pass, NULL);
  ctui_wm_page_fire(page, "change", login->pass, NULL);
  ctui_wm_page_restyle(page);

  return 0;
}
