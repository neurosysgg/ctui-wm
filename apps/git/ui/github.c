/* ctui-git's GitHub page: a search through gh (GitHub's query syntax), its
 * results a page at a time as the cursor nears the end, a result's card
 * (gh.h makes it markdown, the markup view shows it), its repo browsed
 * (ghbrowse.c). Nothing is kept: the results live as long as the page
 * shows them. */
#define _GNU_SOURCE

#include "git_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define PER_PAGE 50 /* a search call's results (30 calls a minute) */
#define AHEAD 10    /* the next page is asked for this near the end */

static const CTUI_TABLE_COLUMN COLUMNS[] = {
    {.title = "Repo"},
    {.title = "Stars", .width = 7, .align_right = 1},
    {.title = "Language", .width = 12},
    {.title = "Pushed", .width = 7, .align_right = 1},
    {.title = "Description"},
};

static const char *cell(void *ctx, int row, int col, char *scratch,
                        size_t cap) {
  GIT_UI *ui = ctx;
  const CTUI_WM_GH_REPO *item = &ui->gh.items[row];

  switch (col) {
  case 0:
    return item->full_name;
  case 1:
    ctui_wm_gh_count(item->stars, scratch, cap);
    return scratch;
  case 2:
    return item->language ? item->language : "";
  case 3:
    if (!item->pushed) {
      return "";
    }

    ctui_wm_git_age(item->pushed, time(NULL), scratch, cap);
    return scratch;
  case 4:
    return item->description ? item->description : "";
  }

  return "";
}

static unsigned char row_fg(void *ctx, int row) {
  GIT_UI *ui = ctx;
  return ui->gh.items[row].archived ? ui->sh.style.dim_fg : 0;
}

/* the state's starting values (main.c's ui_init()) */
void ctui_wm_git_gh_init(GIT_UI *ui) {
  ui->gh_job = (CTUI_WM_GIT_JOB){.fd = -1, .err_fd = -1};
  ui->have_gh = ui->card_of = -1;
  ui->query_entry =
      (CTUI_ENTRY){.buf = ui->query_text,
                   .cap = sizeof ui->query_text,
                   .placeholder = "words, user:NAME, language:c, stars:>100"};
  ui->gh_table = (CTUI_TABLE){.columns = COLUMNS,
                              .column_count = 5,
                              .header = 1,
                              .sort_col = -1,
                              .cell = cell,
                              .row_fg = row_fg,
                              .ctx = ui};
}

static const CTUI_WM_GH_REPO *selected(GIT_UI *ui) {
  return ui->gh_table.selected >= 0 && ui->gh_table.selected < ui->gh.count
             ? &ui->gh.items[ui->gh_table.selected]
             : NULL;
}

static int gh_on_path(GIT_UI *ui) {
  if (ui->have_gh < 0) {
    const char *path = getenv("PATH");
    ui->have_gh = 0;

    for (const char *cur = path ? path : ""; *cur && !ui->have_gh;) {
      size_t len = strcspn(cur, ":");
      char file_path[4096];

      snprintf(file_path, sizeof file_path, "%.*s/gh", (int)len,
               len ? cur : ".");
      ui->have_gh = access(file_path, X_OK) == 0;
      cur += len + (cur[len] == ':');
    }
  }

  return ui->have_gh;
}

/* --- searching --- */

static void page_start(GIT_UI *ui);

static void search_done(CTUI_WM_GIT_JOB *job) {
  GIT_UI *ui = job->ctx;
  ui->gh_running = 0;

  if (job->status != 0) {
    char msg[512];
    ctui_wm_gh_error(job->err, job->out.s, msg, sizeof msg);

    if (!msg[0]) {
      snprintf(msg, sizeof msg, "gh failed (status %d)", job->status);
    }

    if (ui->gh.count) {
      ctui_wm_git_status(ui, 1, "GitHub: %s", msg); /* the rest stays */
    }

    else {
      snprintf(ui->gh_err, sizeof ui->gh_err, "%s", msg);
    }

    ctui_wm_git_clear(job);
    return;
  }

  char err[256];
  int added = ctui_wm_gh_search_parse(job->out.s ? job->out.s : "", &ui->gh,
                                      err, sizeof err);

  ctui_wm_git_clear(job);
  if (added < 0) {
    snprintf(ui->gh_err, sizeof ui->gh_err, "GitHub's answer: %s", err);
    return;
  }

  ui->gh_pages++;
  if (added == 0) {
    ui->gh.total = ui->gh.count; /* a page with nothing new: the end */
  }

  ui->gh_table.count = ui->gh.count;
  ctui_table_select(&ui->gh_table, ui->gh_table.selected);
  ctui_logf(E_DBG, "[CTUI_WM:GIT] GitHub: %d of %lld", ui->gh.count,
            ui->gh.total);

  /* a tall terminal may show more than a page: fill it */
  if (ui->gh_table.selected + AHEAD >= ui->gh.count &&
      ctui_wm_gh_search_more(&ui->gh)) {
    page_start(ui);
  }
}

static void page_start(GIT_UI *ui) {
  CTUI_WM_GH_ARGS bufs;
  const char *args[16];

  if (ctui_wm_gh_search_args(ui->gh_query, ui->gh_sort, ui->gh_pages + 1,
                             PER_PAGE, &bufs, args) != 0) {
    snprintf(ui->gh_err, sizeof ui->gh_err, "the query is too long");
    return;
  }

  ui->gh_job.on_done = search_done;
  ui->gh_job.ctx = ui;
  ui->gh_job.out_max = 8u << 20;

  if (ctui_wm_gh_start(&ui->gh_job, args) != 0) {
    snprintf(ui->gh_err, sizeof ui->gh_err, "%s", ui->gh_job.err);
    if (strstr(ui->gh_job.err, "isn't installed")) {
      ui->have_gh = 0;
    }

    return;
  }

  ui->gh_running = 1;
}

void ctui_wm_git_gh_search(GIT_UI *ui, const char *query) {
  char quote[sizeof ui->gh_query];
  snprintf(quote, sizeof quote, "%s", query); /* query may be ui->gh_query */
  ctui_wm_git_ghb_close(ui);
  ctui_wm_git_kill(&ui->gh_job);
  ctui_wm_git_clear(&ui->gh_job);
  ui->gh_running = 0;
  ctui_wm_gh_search_free(&ui->gh);
  ui->gh_table.count = 0;
  ui->gh_table.selected = ui->gh_table.scroll = 0;
  ui->gh_pages = 0;
  ui->gh_err[0] = '\0';
  ui->gh_card = 0;
  ui->card_of = -1;
  memcpy(ui->gh_query, quote, sizeof quote);

  if (ui->gh_query[0]) {
    page_start(ui);
  }
}

/* the next page when the cursor is near the end */
static void more(GIT_UI *ui) {
  if (!ui->gh_running && !ui->gh_err[0] && ui->gh_query[0] &&
      ui->gh_table.selected + AHEAD >= ui->gh.count &&
      ctui_wm_gh_search_more(&ui->gh)) {
    page_start(ui);
  }
}

void ctui_wm_git_gh_ask(GIT_UI *ui) {
  ui->dlg_kind = DLG_SEARCH;
  ctui_entry_set(&ui->query_entry, ui->gh_query);
  ui->dlg.title = "Search GitHub";
  ui->dlg.text = "Repos matching GitHub's search: words (in the name, "
                 "description, topics), user:NAME, org:NAME, language:c, "
                 "topic:tui, stars:>100, pushed:>2026-01-01, in:readme ...";
  ui->dlg.buttons[0] = "Search";
  ui->dlg.buttons[1] = "Cancel";
  ui->dlg.button_count = 2;
  ui->dlg.width = 64;
  ui->dlg.entry = &ui->query_entry;
  ui->dlg.focus = 0;
  ui->dlg.open = 1;
}

void ctui_wm_git_gh_asked(GIT_UI *ui, int pick) {
  if (pick == 0 && ui->query_text[strspn(ui->query_text, " ")]) {
    ctui_wm_git_gh_search(ui, ui->query_text);
  }
}

/* --- the card --- */

static void card_show(GIT_UI *ui) {
  const CTUI_WM_GH_REPO *repo = selected(ui);
  if (!repo) {
    return;
  }

  if (ui->card_of != ui->gh_table.selected) {
    CTUI_BUF markdown = {0};
    ctui_wm_gh_card_md(repo, time(NULL), &markdown);
    char url[512];

    snprintf(url, sizeof url, "https://github.com/%s",
             repo->full_name ? repo->full_name : "");
    ctui_wm_page_clear(ctui_wm_git_web_card(ui));
    ctui_wm_page_show(ctui_wm_git_web_card(ui), url,
                      markdown.s ? markdown.s : "", markdown.len,
                      "text/markdown; charset=utf-8");
    free(markdown.s);
    ui->card_of = ui->gh_table.selected;
  }

  ui->gh_card = 1;
}

/* the selected result's page (or a link on its card) in the browser */
void ctui_wm_git_gh_web(GIT_UI *ui, const char *url) {
  if (!url) {
    return;
  }

  int failed = ctui_wm_appshell_open(&ui->sh, url) != 0;
  ctui_wm_git_status(ui, failed, "%s %s", failed ? "can't open" : "opened",
                     url);
}

/* --- drawing --- */

/* text wrapped at spaces into self's rows from row */
static void wrapped(GIT_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    int row, const char *text, unsigned char fg) {
  const char *cur = text;
  while (*cur && row < self->h && self->w > 0) {
    size_t cut = ctui_utf8_prefix(cur, self->w, NULL);
    if (cur[cut]) {
      size_t space_at = cut;
      while (space_at > 0 && cur[space_at] != ' ') {
        space_at--;
      }

      cut = space_at > 0 ? space_at : cut;
    }

    ctui_widget_puts_n(self, comp, row++, 0, cur, cut, fg, ui->sh.style.bg);
    cur += cut;
    cur += strspn(cur, " ");
  }
}

void ctui_wm_git_gh_render(GIT_UI *ui, CTUI_WIDGET *self,
                           CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  if (ui->gh_browse) {
    ctui_wm_git_ghb_render(ui, self, comp);
    return;
  }

  if (ui->gh_card && selected(ui)) {
    ctui_wm_git_web_draw(ui, ctui_wm_git_web_card(ui), self, comp);
    return;
  }

  ctui_wm_git_web_hide(ui);
  if (ui->gh_err[0] && !ui->gh.count) {
    wrapped(ui, self, comp, 1, ui->gh_err, style->error_fg);
    return;
  }

  if (!ui->gh_query[0] || (!ui->gh.count && !ui->gh_running)) {
    const char *msg =
        !gh_on_path(ui)
            ? "GitHub needs gh, GitHub's CLI (pacman -S github-cli), "
              "logged in once: gh auth login."
        : !ui->gh_query[0]
            ? "/ searches GitHub's repos (its query syntax: words, "
              "user:NAME, language:c, topic:tui, stars:>100)."
            : "Nothing found.";
    wrapped(ui, self, comp, 1, msg, style->dim_fg);
    return;
  }

  CTUI_WIDGET widget = *self;
  widget.widget_data = &ui->gh_table;
  ui->gh_table.style = style;
  ctui_table_render(&widget, comp);
}

const char *ctui_wm_git_gh_shown(GIT_UI *ui) {
  const CTUI_WM_GH_REPO *repo = selected(ui);
  return (ui->gh_card || ui->gh_browse) && repo ? repo->full_name : NULL;
}

void ctui_wm_git_gh_right(GIT_UI *ui, char *out, size_t cap) {
  if (ui->gh_browse) {
    ctui_wm_git_ghb_right(ui, out, cap);
    return;
  }

  char total[32];
  ctui_wm_gh_count(ui->gh.total, total, sizeof total);

  if (!ui->gh_query[0] || (ui->gh_err[0] && !ui->gh.count)) {
    out[0] = '\0';
  }

  else if (ui->gh_running && !ui->gh.count) {
    snprintf(out, cap, "searching…");
  }

  else {
    snprintf(out, cap, "%s%d of %s%s \xc2\xb7 %s",
             ui->gh_running ? "more… " : "", ui->gh.count, total,
             ui->gh.incomplete ? "+" : "", ctui_wm_gh_sort_name(ui->gh_sort));
  }
}

const char *ctui_wm_git_gh_hint(GIT_UI *ui) {
  if (ui->gh_browse) {
    return ctui_wm_git_ghb_hint(ui);
  }

  return ui->gh_card
             ? "Enter browse \xc2\xb7 c clone \xc2\xb7 \xe2\x86\x91\xe2\x86\x93 "
               "scroll \xc2\xb7 "
               "n/p result \xc2\xb7 [ ] link (Enter opens it) \xc2\xb7 o web "
               "\xc2\xb7 y copy URL \xc2\xb7 Esc back"
             : "/ search \xc2\xb7 Enter card \xc2\xb7 b browse \xc2\xb7 c clone "
               "\xc2\xb7 s sort "
               "\xc2\xb7 o web \xc2\xb7 y copy URL \xc2\xb7 r again \xc2\xb7 "
               "Tab page \xc2\xb7 q quit";
}

/* --- keys and mouse --- */

static int card_key(GIT_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (keypress->type == CTUI_KEY_ESC || keypress->type == CTUI_KEY_LEFT) {
    ui->gh_card = 0;
    return 1;
  }

  if (keypress->type == CTUI_KEY_ENTER) {
    const char *url = ctui_wm_markup_view_link(&ctui_wm_git_web_card(ui)->view);
    if (url) {
      ctui_wm_git_gh_web(ui, url);
    }

    else {
      ctui_wm_git_ghb_open(ui, selected(ui));
    }

    return 1;
  }

  if (keypress->type == CTUI_KEY_CHAR &&
      (keypress->ch == ']' || keypress->ch == '[')) {
    ctui_wm_markup_view_select(&ctui_wm_git_web_card(ui)->view,
                               keypress->ch == ']' ? 1 : -1);
    return 1;
  }

  if (keypress->type == CTUI_KEY_CHAR &&
      (keypress->ch == 'n' || keypress->ch == 'p')) {
    ctui_table_select(&ui->gh_table,
                      ui->gh_table.selected + (keypress->ch == 'n' ? 1 : -1));
    more(ui);
    card_show(ui);

    return 1;
  }

  return ctui_wm_markup_view_key(&ctui_wm_git_web_card(ui)->view, keypress);
}

int ctui_wm_git_gh_key(GIT_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  const CTUI_WM_GH_REPO *repo = selected(ui);
  if (keypress->type == CTUI_KEY_CHAR && keypress->ch == 'c' && repo) {
    ctui_wm_git_mem_clone(ui, repo);
    return 1;
  }

  if (ui->gh_browse) {
    return ctui_wm_git_ghb_key(ui, keypress);
  }

  if (keypress->type == CTUI_KEY_CHAR) {
    switch (keypress->ch) {
    case 'b':
      if (repo) {
        ctui_wm_git_ghb_open(ui, repo);
      }

      return 1;
    case '/':
      ctui_wm_git_gh_ask(ui);
      return 1;
    case 'o':
      ctui_wm_git_gh_web(ui, repo ? repo->html_url : NULL);
      return 1;
    case 'y':
      if (repo && repo->html_url) {
        ctui_wm_git_clip(repo->html_url);
        ctui_wm_git_status(ui, 0, "copied %s", repo->html_url);
      }

      return 1;
    }
  }

  if (ui->gh_card && repo) {
    return card_key(ui, keypress);
  }

  if (keypress->type == CTUI_KEY_CHAR && keypress->ch == 's') {
    ui->gh_sort = (ui->gh_sort + 1) % CTUI_WM_GH_SORTS;
    ctui_wm_git_status(ui, 0, "sorted by %s",
                       ctui_wm_gh_sort_name(ui->gh_sort));
    ctui_wm_git_gh_search(ui, ui->gh_query);

    return 1;
  }

  if (keypress->type == CTUI_KEY_CHAR && keypress->ch == 'r') {
    ctui_wm_git_gh_search(ui, ui->gh_query);
    return 1;
  }

  if (keypress->type == CTUI_KEY_ESC) {
    return 0; /* the app's: quits where Esc does */
  }

  int what = ctui_table_key(&ui->gh_table, keypress);
  if (what == CTUI_TABLE_ACTIVATE) {
    card_show(ui);
  }

  more(ui);
  return what != CTUI_TABLE_NONE;
}

int ctui_wm_git_gh_hover(GIT_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (ui->gh_browse) {
    ctui_wm_git_ghb_hover(ui, mouse);
    return 0;
  }

  if (ui->gh_card && selected(ui)) {
    if (ctui_widget_contains(&ui->body_w, mouse->row, mouse->col) &&
        ctui_wm_markup_view_link_at(&ctui_wm_git_web_card(ui)->view,
                                    &ui->body_w, mouse->row, mouse->col) >= 0) {
      ctui_pointer_shape("pointer");
    }

    return 0;
  }

  return ui->gh.count && ctui_table_mouse(&ui->gh_table, &ui->body_w, mouse) ==
                             CTUI_TABLE_HOVER;
}

int ctui_wm_git_gh_mouse(GIT_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (ui->gh_browse) {
    return ctui_wm_git_ghb_mouse(ui, mouse);
  }

  if (ui->gh_card && selected(ui)) {
    if (ctui_wm_markup_view_mouse(&ctui_wm_git_web_card(ui)->view, &ui->body_w,
                                  mouse) == 2) {
      ctui_wm_git_gh_web(
          ui, ctui_wm_markup_view_link(&ctui_wm_git_web_card(ui)->view));
    }

    return 1;
  }

  if (!ui->gh.count) {
    return 0;
  }

  int what = ctui_table_mouse(&ui->gh_table, &ui->body_w, mouse);
  if (what == CTUI_TABLE_SORT) {
    ui->gh_table.sort_col = -1; /* GitHub's order: s */
  }

  else if (what == CTUI_TABLE_ACTIVATE) {
    card_show(ui);
  }

  more(ui);
  return what != CTUI_TABLE_NONE;
}

void ctui_wm_git_gh_free(GIT_UI *ui) {
  ctui_wm_git_ghb_close(ui);
  ctui_wm_git_kill(&ui->gh_job);
  ctui_wm_git_clear(&ui->gh_job);
  ctui_wm_gh_search_free(&ui->gh);
}
