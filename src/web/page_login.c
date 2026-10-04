/* A page's login form (page.h): found among the controls shown, filled
 * from a password store the way typing would. */
#include "web/page.h"
#include "web/url.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

static int is_input(const CTUI_WM_DOM *d, int e, const char *type) {
  const char *t = ctui_wm_dom_attr(d, e, "type");
  return !strcmp(ctui_wm_dom_name(d, e), "input") &&
         !strcasecmp(t ? t : "text", type);
}

/* a field a user name is typed into: a text, e-mail or phone input */
static int is_user(const CTUI_WM_DOM *d, int e) {
  return ctui_wm_markup_is_field(d, e) &&
         (is_input(d, e, "text") || is_input(d, e, "email") ||
          is_input(d, e, "tel"));
}

static int usable(const CTUI_WM_DOM *d, int e) {
  return !ctui_wm_dom_attr(d, e, "disabled") &&
         !ctui_wm_dom_attr(d, e, "readonly");
}

int ctui_wm_page_login_form(const CTUI_WM_PAGE *p, CTUI_WM_PAGE_LOGIN *f) {
  memset(f, 0, sizeof *f);
  f->pass = f->user = f->form = -1;
  const CTUI_WM_MARKUP *m = p->view.doc;
  const CTUI_WM_DOM *d = m ? ctui_wm_markup_dom(m) : NULL;
  if (!d || p->source || !p->cur.url ||
      ctui_wm_url_origin(p->cur.url, f->origin, sizeof f->origin) != 0) {
    return 0;
  }
  /* the controls shown (laid out on a line), in the order they're
   * drawn: the user name field is the last one before the password field
   * in its form */
  const CTUI_WM_MARKUP_LINES *l = &p->view.lines;
  int last = -1;
  for (int link = 0; link < l->nlinks && f->pass < 0; link++) {
    int e = l->link_line[link] >= 0 ? ctui_wm_markup_control(m, link) : -1;
    if (e <= 0 || !usable(d, e)) {
      continue;
    }
    if (is_input(d, e, "password")) {
      f->pass = e;
      f->form = ctui_wm_markup_form_of(d, e);
    } else if (is_user(d, e)) {
      last = e;
    }
  }
  if (f->pass < 0) {
    return 0;
  }
  if (last >= 0 && ctui_wm_markup_form_of(d, last) == f->form) {
    f->user = last;
  }
  f->trees = p->trees;
  const char *action =
      f->form >= 0 ? ctui_wm_dom_attr(d, f->form, "action") : NULL;
  char url[4096];
  if (!action || !*action ||
      ctui_wm_page_resolve(p, action, url, sizeof url) != 0 ||
      ctui_wm_url_origin(url, f->action, sizeof f->action) != 0) {
    snprintf(f->action, sizeof f->action, "%s", f->origin);
  }
  const char *method =
      f->form >= 0 ? ctui_wm_dom_attr(d, f->form, "method") : NULL;
  f->get = f->form >= 0 && !(method && !strcasecmp(method, "post"));
  return 1;
}

/* the field named name (its name=, else id=) in f's form, -1 none */
static int named(const CTUI_WM_DOM *d, const CTUI_WM_PAGE_LOGIN *f,
                 const char *name) {
  if (!name || !*name) {
    return -1;
  }
  for (int e = 0; (e = ctui_wm_dom_next(d, e, 0, 0)) >= 0;) {
    const char *n = ctui_wm_dom_attr(d, e, "name");
    const char *id = ctui_wm_dom_attr(d, e, "id");
    if (((n && !strcmp(n, name)) || (id && !strcmp(id, name))) &&
        is_user(d, e) && usable(d, e) &&
        ctui_wm_markup_form_of(d, e) == f->form) {
      return e;
    }
  }
  return -1;
}

int ctui_wm_page_login_fill(CTUI_WM_PAGE *p, const CTUI_WM_PAGE_LOGIN *f,
                            const char *user_field, const char *user,
                            const char *pass) {
  const CTUI_WM_DOM *d = p->view.doc ? ctui_wm_markup_dom(p->view.doc) : NULL;
  if (!d || f->trees != p->trees || f->pass <= 0 || f->pass >= d->nnodes) {
    return -1;
  }
  int u = named(d, f, user_field);
  if (u < 0) {
    u = f->user;
  }
  if (user && u > 0) {
    if (ctui_wm_markup_state_set(&p->form, d, u, "value", user) != 0) {
      return -1;
    }
    ctui_wm_page_fire(p, "input", u, NULL);
    ctui_wm_page_fire(p, "change", u, NULL);
  }
  if (ctui_wm_markup_state_set(&p->form, d, f->pass, "value", pass) != 0) {
    return -1;
  }
  ctui_wm_page_fire(p, "input", f->pass, NULL);
  ctui_wm_page_fire(p, "change", f->pass, NULL);
  ctui_wm_page_restyle(p);
  return 0;
}
