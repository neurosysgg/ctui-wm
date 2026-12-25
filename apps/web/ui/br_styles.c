/* ctui-web's page view: your own styles (web/userstyles.h) -- the shown
 * site's file edited in $VISUAL / $EDITOR in this terminal (U, Edit >
 * Style for This Site...), all of them off and on for a look at the page
 * without them (u, View > Your Styles) (browser_internal.h). */
#define _GNU_SOURCE

#include "browser_internal.h"

#include "styleedit.h"

#include <stdio.h>

/* the shown page, its panes and iframes restyled with the sheets as they
 * are now */
static void restyle_all(WEB_UI *ui) {
  ctui_wm_userstyles_refresh(&ui->styles);
  ctui_wm_page_restyle(&ui->wv->page);
  ctui_wm_panes_restyle(&ui->wv->panes);
  ctui_wm_iframes_restyle(&ui->wv->iframes);
}

void ctui_wm_web_br_style_edit(WEB_UI *ui) {
  const char *page_url = ctui_wm_web_br_pg(ui)->cur.url;
  char dir[4096];
  char path[4400];

  if (!page_url || ctui_wm_userstyles_path(dir, sizeof dir) != 0) {
    ctui_wm_web_br_status(ui, 1, "no page shown to style");
    return;
  }

  if (ctui_wm_web_style_file(dir, page_url, path, sizeof path) != 0) {
    ctui_wm_web_br_status(ui, 1, "this page has no site to style (%s)", dir);
    return;
  }

  /* $EDITOR may hold arguments ("code -w"): the shell splits it */
  char *const argv[] = {"/bin/sh", "-c", "exec ${VISUAL:-${EDITOR:-vi}} \"$1\"",
                        "sh",      path, NULL};
  int rc = ctui_wm_appshell_run_here(dir, argv);

  ctui_wm_userstyles_set_on(&ui->styles, 1);
  restyle_all(ui);

  if (rc != 0) {
    ctui_wm_web_br_status(ui, 1, "the editor ended with %d (%s)", rc, path);
  }

  else {
    ctui_wm_web_br_status(ui, 0, "%s: your style applied", path);
  }
}

void ctui_wm_web_br_styles_toggle(WEB_UI *ui) {
  int on = !ctui_wm_userstyles_on(&ui->styles);
  ctui_wm_userstyles_set_on(&ui->styles, on);
  restyle_all(ui);
  int count = ctui_wm_userstyles_count(&ui->styles);

  ctui_wm_web_br_status(ui, 0,
                        on ? "your styles on (%d sheet%s)"
                           : "your styles off for now (u turns them on)",
                        count, count == 1 ? "" : "s");
}
