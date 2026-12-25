/* ctui-web's open tabs kept for the next start (apps/web/opentabs.c): the
 * file made a line at a time and read back the same -- the tab shown, the
 * window names, each tab's pages back, shown and forward with their
 * places --, a field's tabs and line breaks as spaces, the pages each way
 * cut to the most, broken lines and a tab showing nothing skipped,
 * another version's file read as none, written the user's alone. */
#define _POSIX_C_SOURCE 200809L

#include "web/opentabs.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static CTUI_WM_WEB_OPENTABS g_tabs;

static void parse(const CTUI_BUF *buf) {
  ctui_wm_web_opentabs_parse(&g_tabs, buf->s ? buf->s : "", buf->len);
}

static void test_round_trip(void) {
  CTUI_BUF buf = {0};
  ctui_wm_web_opentabs_begin(&buf);
  ctui_wm_web_opentabs_tab(&buf, 0, "");
  ctui_wm_web_opentabs_page(&buf, 0, "about:home", "", -1, -1);
  ctui_wm_web_opentabs_tab(&buf, 1, "help\twin");
  ctui_wm_web_opentabs_page(&buf, -1, "https://a.example/", "A", 0, 3);
  ctui_wm_web_opentabs_page(&buf, -1, "https://b.example/", "B\nline", 7, -1);
  ctui_wm_web_opentabs_page(&buf, 0, "https://c.example/#x", "C", 42, 5);
  ctui_wm_web_opentabs_page(&buf, 1, "https://d.example/", "D", -1, -1);
  parse(&buf);
  CTUI_TEST_ASSERT(g_tabs.n == 2 && g_tabs.shown == 1 &&
                       g_tabs.tabs[0].n == 1 && g_tabs.tabs[0].here == 0 &&
                       !strcmp(g_tabs.tabs[0].pages[0].url, "about:home"),
                   "two tabs, the second shown (%d %d)", g_tabs.n,
                   g_tabs.shown);
  const CTUI_WM_WEB_OPENTAB *tab = &g_tabs.tabs[1];

  CTUI_TEST_ASSERT(tab->n == 4 && tab->here == 2 &&
                       !strcmp(tab->pages[0].url, "https://a.example/") &&
                       tab->pages[0].sel == 3 &&
                       !strcmp(tab->pages[2].url, "https://c.example/#x") &&
                       tab->pages[2].top == 42 && tab->pages[2].sel == 5 &&
                       !strcmp(tab->pages[3].title, "D") &&
                       tab->pages[3].top == -1,
                   "its pages back, shown and forward, their places");
  CTUI_TEST_ASSERT(!strcmp(tab->name, "help win") &&
                       !strcmp(tab->pages[1].title, "B line"),
                   "a field's tabs and line breaks as spaces ('%s' '%s')",
                   tab->name, tab->pages[1].title);
  free(buf.s);
}

static void test_broken(void) {
  static const char text[] =
      "ctui-web tabs 1\n"
      "back\t0\t0\thttps://orphan.example/\tno tab yet\n"
      "tab\t0\t\n"
      "fwd\t0\t0\thttps://early.example/\tforward before shown\n"
      "here\tx\t0\thttps://bad.example/\tbad number\n"
      "here\t0\t0\t\tno url\n"
      "what\t0\t0\thttps://w.example/\t\n"
      "tab\t1\tempty\n"
      "tab\t0\n"
      "here\t3\t-1\thttps://ok.example/\tOK\n"
      "here\t3\t-1\thttps://twice.example/\tsecond shown\n"
      "back\t0\t0\thttps://late.example/\tback after shown\n";
  ctui_wm_web_opentabs_parse(&g_tabs, text, sizeof text - 1);
  CTUI_TEST_ASSERT(
      g_tabs.n == 1 && g_tabs.shown == 0 && g_tabs.tabs[0].n == 1 &&
          !strcmp(g_tabs.tabs[0].pages[0].url, "https://ok.example/") &&
          g_tabs.tabs[0].pages[0].top == 3,
      "broken lines and tabs showing nothing skipped (%d tabs)", g_tabs.n);
  static const char VERSION2[] = "ctui-web tabs 2\ntab\t1\t\n"
                                 "here\t0\t0\thttps://a.example/\tA\n";

  ctui_wm_web_opentabs_parse(&g_tabs, VERSION2, sizeof VERSION2 - 1);
  CTUI_TEST_ASSERT(g_tabs.n == 0, "another version's file: none");
  ctui_wm_web_opentabs_parse(&g_tabs, "", 0);
  CTUI_TEST_ASSERT(g_tabs.n == 0, "an empty file: none");
}

static void test_most(void) {
  CTUI_BUF buf = {0};
  char url[64];

  ctui_wm_web_opentabs_begin(&buf);
  for (int i = 0; i < CTUI_WM_WEB_OPENTABS_MAX + 3; i++) {
    ctui_wm_web_opentabs_tab(&buf, 0, "");
    for (int k = 0; k < CTUI_WM_WEB_OPENTABS_STOPS + 5; k++) {
      snprintf(url, sizeof url, "https://x.example/%d/back%d", i, k);
      ctui_wm_web_opentabs_page(&buf, -1, url, "", -1, -1);
    }

    snprintf(url, sizeof url, "https://x.example/%d", i);
    ctui_wm_web_opentabs_page(&buf, 0, url, "", -1, -1);

    for (int k = 0; k < CTUI_WM_WEB_OPENTABS_STOPS + 5; k++) {
      snprintf(url, sizeof url, "https://x.example/%d/fwd%d", i, k);
      ctui_wm_web_opentabs_page(&buf, 1, url, "", -1, -1);
    }
  }

  parse(&buf);
  const CTUI_WM_WEB_OPENTAB *tab = &g_tabs.tabs[0];

  CTUI_TEST_ASSERT(
      g_tabs.n == CTUI_WM_WEB_OPENTABS_MAX &&
          tab->n == 2 * CTUI_WM_WEB_OPENTABS_STOPS + 1 &&
          tab->here == CTUI_WM_WEB_OPENTABS_STOPS &&
          !strcmp(tab->pages[0].url, "https://x.example/0/back5") &&
          !strcmp(tab->pages[tab->n - 1].url, "https://x.example/0/fwd49"),
      "the most tabs, the nearest pages each way (%d %d)", g_tabs.n, tab->n);
  free(buf.s);
}

static void test_file(void) {
  char dir[] = "/tmp/ctui-opentabs-XXXXXX";
  if (!mkdtemp(dir)) {
    CTUI_TEST_ASSERT(0, "a scratch folder");
    return;
  }

  char path[128];
  snprintf(path, sizeof path, "%s/s/tabs", dir);
  CTUI_BUF buf = {0};

  ctui_wm_web_opentabs_begin(&buf);
  ctui_wm_web_opentabs_tab(&buf, 1, "");
  ctui_wm_web_opentabs_page(&buf, 0, "https://a.example/", "A", -1, -1);
  struct stat file_info;
  CTUI_TEST_ASSERT(ctui_wm_web_opentabs_save(path, buf.s, buf.len) == 0 &&
                       stat(path, &file_info) == 0 &&
                       (file_info.st_mode & 0777) == 0600,
                   "written, the user's alone");
  ctui_wm_web_opentabs_free(&g_tabs);
  ctui_wm_web_opentabs_load(&g_tabs, path);
  CTUI_TEST_ASSERT(g_tabs.n == 1 && !strcmp(g_tabs.tabs[0].pages[0].title, "A"),
                   "read back");
  unlink(path);
  ctui_wm_web_opentabs_load(&g_tabs, path);
  CTUI_TEST_ASSERT(g_tabs.n == 0, "no file: no tabs");
  free(buf.s);
  snprintf(path, sizeof path, "%s/s", dir);
  rmdir(path);
  rmdir(dir);
}

int main(void) {
  ctui_log_init(E_ERR);
  test_round_trip();
  test_broken();
  test_most();
  test_file();
  ctui_wm_web_opentabs_free(&g_tabs);

  return ctui_test_summary();
}
