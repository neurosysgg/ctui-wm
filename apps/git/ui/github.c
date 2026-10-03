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

CTUI_WM_GH_SEARCH g_gh;
char g_gh_query[256];
int g_gh_sort;
int g_gh_running;
int g_gh_card;

static CTUI_WM_GIT_JOB g_job = {.fd = -1, .err_fd = -1};
static int g_pages;        /* read so far */
static char g_err[512];    /* the search's failure, "" = none */
static int g_have_gh = -1; /* gh on $PATH: -1 not looked yet */
static int g_card_of = -1; /* whose card g_card holds */

static char g_query_text[256];
static CTUI_ENTRY g_query_entry = {.buf = g_query_text,
                                   .cap = sizeof g_query_text,
                                   .placeholder = "words, user:NAME, "
                                                  "language:c, stars:>100"};

static CTUI_TABLE_COLUMN g_columns[] = {
    {.title = "Repo"},
    {.title = "Stars", .width = 7, .align_right = 1},
    {.title = "Language", .width = 12},
    {.title = "Pushed", .width = 7, .align_right = 1},
    {.title = "Description"},
};

static const char *cell(void *ctx, int row, int col, char *scratch,
                        size_t cap) {
  (void)ctx;
  const CTUI_WM_GH_REPO *r = &g_gh.items[row];
  switch (col) {
  case 0:
    return r->full_name;
  case 1:
    ctui_wm_gh_count(r->stars, scratch, cap);
    return scratch;
  case 2:
    return r->language ? r->language : "";
  case 3:
    if (!r->pushed) {
      return "";
    }
    ctui_wm_git_age(r->pushed, time(NULL), scratch, cap);
    return scratch;
  case 4:
    return r->description ? r->description : "";
  }
  return "";
}

static unsigned char row_fg(void *ctx, int row) {
  (void)ctx;
  return g_gh.items[row].archived ? g_sh.style.dim_fg : 0;
}

static CTUI_TABLE g_table = {.columns = g_columns,
                             .column_count = 5,
                             .header = 1,
                             .sort_col = -1,
                             .cell = cell,
                             .row_fg = row_fg};

static const CTUI_WM_GH_REPO *selected(void) {
  return g_table.selected >= 0 && g_table.selected < g_gh.count
             ? &g_gh.items[g_table.selected]
             : NULL;
}

static int gh_on_path(void) {
  if (g_have_gh < 0) {
    const char *path = getenv("PATH");
    g_have_gh = 0;
    for (const char *p = path ? path : ""; *p && !g_have_gh;) {
      size_t n = strcspn(p, ":");
      char f[4096];
      snprintf(f, sizeof f, "%.*s/gh", (int)n, n ? p : ".");
      g_have_gh = access(f, X_OK) == 0;
      p += n + (p[n] == ':');
    }
  }
  return g_have_gh;
}

/* --- searching --- */

static void page_start(void);

static void search_done(CTUI_WM_GIT_JOB *j) {
  g_gh_running = 0;
  if (j->status != 0) {
    char msg[512];
    ctui_wm_gh_error(j->err, j->out.s, msg, sizeof msg);
    if (!msg[0]) {
      snprintf(msg, sizeof msg, "gh failed (status %d)", j->status);
    }
    if (g_gh.count) {
      ctui_wm_git_status(1, "GitHub: %s", msg); /* the rest stays */
    } else {
      snprintf(g_err, sizeof g_err, "%s", msg);
    }
    ctui_wm_git_clear(j);
    return;
  }
  char err[256];
  int added =
      ctui_wm_gh_search_parse(j->out.s ? j->out.s : "", &g_gh, err, sizeof err);
  ctui_wm_git_clear(j);
  if (added < 0) {
    snprintf(g_err, sizeof g_err, "GitHub's answer: %s", err);
    return;
  }
  g_pages++;
  if (added == 0) {
    g_gh.total = g_gh.count; /* a page with nothing new: the end */
  }
  g_table.count = g_gh.count;
  ctui_table_select(&g_table, g_table.selected);
  ctui_logf(E_DBG, "[CTUI_WM:GIT] GitHub: %d of %lld", g_gh.count, g_gh.total);
  /* a tall terminal may show more than a page: fill it */
  if (g_table.selected + AHEAD >= g_gh.count && ctui_wm_gh_search_more(&g_gh)) {
    page_start();
  }
}

static void page_start(void) {
  CTUI_WM_GH_ARGS bufs;
  const char *args[16];
  if (ctui_wm_gh_search_args(g_gh_query, g_gh_sort, g_pages + 1, PER_PAGE,
                             &bufs, args) != 0) {
    snprintf(g_err, sizeof g_err, "the query is too long");
    return;
  }
  g_job.on_done = search_done;
  g_job.out_max = 8u << 20;
  if (ctui_wm_gh_start(&g_job, args) != 0) {
    snprintf(g_err, sizeof g_err, "%s", g_job.err);
    if (strstr(g_job.err, "isn't installed")) {
      g_have_gh = 0;
    }
    return;
  }
  g_gh_running = 1;
}

void ctui_wm_git_gh_search(const char *query) {
  char q[sizeof g_gh_query];
  snprintf(q, sizeof q, "%s", query); /* query may be g_gh_query */
  ctui_wm_git_ghb_close();
  ctui_wm_git_kill(&g_job);
  ctui_wm_git_clear(&g_job);
  g_gh_running = 0;
  ctui_wm_gh_search_free(&g_gh);
  g_table.count = 0;
  g_table.selected = g_table.scroll = 0;
  g_pages = 0;
  g_err[0] = '\0';
  g_gh_card = 0;
  g_card_of = -1;
  memcpy(g_gh_query, q, sizeof q);
  if (g_gh_query[0]) {
    page_start();
  }
}

/* the next page when the cursor is near the end */
static void more(void) {
  if (!g_gh_running && !g_err[0] && g_gh_query[0] &&
      g_table.selected + AHEAD >= g_gh.count && ctui_wm_gh_search_more(&g_gh)) {
    page_start();
  }
}

void ctui_wm_git_gh_ask(void) {
  g_dlg_kind = DLG_SEARCH;
  ctui_entry_set(&g_query_entry, g_gh_query);
  g_dlg.title = "Search GitHub";
  g_dlg.text = "Repos matching GitHub's search: words (in the name, "
               "description, topics), user:NAME, org:NAME, language:c, "
               "topic:tui, stars:>100, pushed:>2026-01-01, in:readme ...";
  g_dlg.buttons[0] = "Search";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 64;
  g_dlg.entry = &g_query_entry;
  g_dlg.focus = 0;
  g_dlg.open = 1;
}

void ctui_wm_git_gh_asked(int pick) {
  if (pick == 0 && g_query_text[strspn(g_query_text, " ")]) {
    ctui_wm_git_gh_search(g_query_text);
  }
}

/* --- the card --- */

static void card_show(void) {
  const CTUI_WM_GH_REPO *r = selected();
  if (!r) {
    return;
  }
  if (g_card_of != g_table.selected) {
    CTUI_WM_BUF md = {0};
    ctui_wm_gh_card_md(r, time(NULL), &md);
    char url[512];
    snprintf(url, sizeof url, "https://github.com/%s",
             r->full_name ? r->full_name : "");
    ctui_wm_page_clear(ctui_wm_git_web_card());
    ctui_wm_page_show(ctui_wm_git_web_card(), url, md.s ? md.s : "", md.len,
                      "text/markdown; charset=utf-8");
    free(md.s);
    g_card_of = g_table.selected;
  }
  g_gh_card = 1;
}

/* the selected result's page (or a link on its card) in the browser */
void ctui_wm_git_gh_web(const char *url) {
  if (!url) {
    return;
  }
  int failed = ctui_wm_appshell_open(&g_sh, url) != 0;
  ctui_wm_git_status(failed, "%s %s", failed ? "can't open" : "opened", url);
}

/* --- drawing --- */

/* text wrapped at spaces into self's rows from row */
static void wrapped(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                    const char *text, unsigned char fg) {
  const char *p = text;
  while (*p && row < self->h && self->w > 0) {
    size_t n = ctui_utf8_prefix(p, self->w, NULL);
    if (p[n]) {
      size_t sp = n;
      while (sp > 0 && p[sp] != ' ') {
        sp--;
      }
      n = sp > 0 ? sp : n;
    }
    ctui_widget_puts_n(self, comp, row++, 0, p, n, fg, g_sh.style.bg);
    p += n;
    p += strspn(p, " ");
  }
}

void ctui_wm_git_gh_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (g_gh_browse) {
    ctui_wm_git_ghb_render(self, comp);
    return;
  }
  if (g_gh_card && selected()) {
    ctui_wm_git_web_draw(ctui_wm_git_web_card(), self, comp);
    return;
  }
  ctui_wm_git_web_hide();
  if (g_err[0] && !g_gh.count) {
    wrapped(self, comp, 1, g_err, st->error_fg);
    return;
  }
  if (!g_gh_query[0] || (!g_gh.count && !g_gh_running)) {
    const char *msg =
        !gh_on_path() ? "GitHub needs gh, GitHub's CLI (pacman -S github-cli), "
                        "logged in once: gh auth login."
        : !g_gh_query[0]
            ? "/ searches GitHub's repos (its query syntax: words, "
              "user:NAME, language:c, topic:tui, stars:>100)."
            : "Nothing found.";
    wrapped(self, comp, 1, msg, st->dim_fg);
    return;
  }
  CTUI_WIDGET t = *self;
  t.widget_data = &g_table;
  g_table.style = st;
  ctui_table_render(&t, comp);
}

const char *ctui_wm_git_gh_shown(void) {
  const CTUI_WM_GH_REPO *r = selected();
  return (g_gh_card || g_gh_browse) && r ? r->full_name : NULL;
}

void ctui_wm_git_gh_right(char *out, size_t cap) {
  if (g_gh_browse) {
    ctui_wm_git_ghb_right(out, cap);
    return;
  }
  char total[32];
  ctui_wm_gh_count(g_gh.total, total, sizeof total);
  if (!g_gh_query[0] || (g_err[0] && !g_gh.count)) {
    out[0] = '\0';
  } else if (g_gh_running && !g_gh.count) {
    snprintf(out, cap, "searching…");
  } else {
    snprintf(out, cap, "%s%d of %s%s \xc2\xb7 %s", g_gh_running ? "more… " : "",
             g_gh.count, total, g_gh.incomplete ? "+" : "",
             ctui_wm_gh_sort_name(g_gh_sort));
  }
}

const char *ctui_wm_git_gh_hint(void) {
  if (g_gh_browse) {
    return ctui_wm_git_ghb_hint();
  }
  return g_gh_card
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

static int card_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC || kp->type == CTUI_KEY_LEFT) {
    g_gh_card = 0;
    return 1;
  }
  if (kp->type == CTUI_KEY_ENTER) {
    const char *url = ctui_wm_markup_view_link(&ctui_wm_git_web_card()->view);
    if (url) {
      ctui_wm_git_gh_web(url);
    } else {
      ctui_wm_git_ghb_open(selected());
    }
    return 1;
  }
  if (kp->type == CTUI_KEY_CHAR && (kp->ch == ']' || kp->ch == '[')) {
    ctui_wm_markup_view_select(&ctui_wm_git_web_card()->view,
                               kp->ch == ']' ? 1 : -1);
    return 1;
  }
  if (kp->type == CTUI_KEY_CHAR && (kp->ch == 'n' || kp->ch == 'p')) {
    ctui_table_select(&g_table, g_table.selected + (kp->ch == 'n' ? 1 : -1));
    more();
    card_show();
    return 1;
  }
  return ctui_wm_markup_view_key(&ctui_wm_git_web_card()->view, kp);
}

int ctui_wm_git_gh_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  const CTUI_WM_GH_REPO *r = selected();
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 'c' && r) {
    ctui_wm_git_mem_clone(r);
    return 1;
  }
  if (g_gh_browse) {
    return ctui_wm_git_ghb_key(kp);
  }
  if (kp->type == CTUI_KEY_CHAR) {
    switch (kp->ch) {
    case 'b':
      if (r) {
        ctui_wm_git_ghb_open(r);
      }
      return 1;
    case '/':
      ctui_wm_git_gh_ask();
      return 1;
    case 'o':
      ctui_wm_git_gh_web(r ? r->html_url : NULL);
      return 1;
    case 'y':
      if (r && r->html_url) {
        ctui_wm_git_clip(r->html_url);
        ctui_wm_git_status(0, "copied %s", r->html_url);
      }
      return 1;
    }
  }
  if (g_gh_card && r) {
    return card_key(kp);
  }
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 's') {
    g_gh_sort = (g_gh_sort + 1) % CTUI_WM_GH_SORTS;
    ctui_wm_git_status(0, "sorted by %s", ctui_wm_gh_sort_name(g_gh_sort));
    ctui_wm_git_gh_search(g_gh_query);
    return 1;
  }
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 'r') {
    ctui_wm_git_gh_search(g_gh_query);
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC) {
    return 0; /* the app's: quits where Esc does */
  }
  int what = ctui_table_key(&g_table, kp);
  if (what == CTUI_TABLE_ACTIVATE) {
    card_show();
  }
  more();
  return what != CTUI_TABLE_NONE;
}

int ctui_wm_git_gh_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  if (g_gh_browse) {
    return ctui_wm_git_ghb_mouse(m);
  }
  if (g_gh_card && selected()) {
    if (ctui_wm_markup_view_mouse(&ctui_wm_git_web_card()->view, &g_body_w,
                                  m) == 2) {
      ctui_wm_git_gh_web(
          ctui_wm_markup_view_link(&ctui_wm_git_web_card()->view));
    }
    return 1;
  }
  if (!g_gh.count) {
    return 0;
  }
  int what = ctui_table_mouse(&g_table, &g_body_w, m);
  if (what == CTUI_TABLE_SORT) {
    g_table.sort_col = -1; /* GitHub's order: s */
  } else if (what == CTUI_TABLE_ACTIVATE) {
    card_show();
  }
  more();
  return what != CTUI_TABLE_NONE;
}

void ctui_wm_git_gh_free(void) {
  ctui_wm_git_ghb_close();
  ctui_wm_git_kill(&g_job);
  ctui_wm_git_clear(&g_job);
  ctui_wm_gh_search_free(&g_gh);
}
