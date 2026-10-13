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

static CTUI_WM_WEB_OPENTABS g_t;

static void parse(const CTUI_BUF *b) {
  ctui_wm_web_opentabs_parse(&g_t, b->s ? b->s : "", b->len);
}

static void test_round_trip(void) {
  CTUI_BUF b = {0};
  ctui_wm_web_opentabs_begin(&b);
  ctui_wm_web_opentabs_tab(&b, 0, "");
  ctui_wm_web_opentabs_page(&b, 0, "about:home", "", -1, -1);
  ctui_wm_web_opentabs_tab(&b, 1, "help\twin");
  ctui_wm_web_opentabs_page(&b, -1, "https://a.example/", "A", 0, 3);
  ctui_wm_web_opentabs_page(&b, -1, "https://b.example/", "B\nline", 7, -1);
  ctui_wm_web_opentabs_page(&b, 0, "https://c.example/#x", "C", 42, 5);
  ctui_wm_web_opentabs_page(&b, 1, "https://d.example/", "D", -1, -1);
  parse(&b);
  CTUI_TEST_ASSERT(g_t.n == 2 && g_t.shown == 1 && g_t.tabs[0].n == 1 &&
                       g_t.tabs[0].here == 0 &&
                       !strcmp(g_t.tabs[0].pages[0].url, "about:home"),
                   "two tabs, the second shown (%d %d)", g_t.n, g_t.shown);
  const CTUI_WM_WEB_OPENTAB *t = &g_t.tabs[1];
  CTUI_TEST_ASSERT(t->n == 4 && t->here == 2 &&
                       !strcmp(t->pages[0].url, "https://a.example/") &&
                       t->pages[0].sel == 3 &&
                       !strcmp(t->pages[2].url, "https://c.example/#x") &&
                       t->pages[2].top == 42 && t->pages[2].sel == 5 &&
                       !strcmp(t->pages[3].title, "D") && t->pages[3].top == -1,
                   "its pages back, shown and forward, their places");
  CTUI_TEST_ASSERT(!strcmp(t->name, "help win") &&
                       !strcmp(t->pages[1].title, "B line"),
                   "a field's tabs and line breaks as spaces ('%s' '%s')",
                   t->name, t->pages[1].title);
  free(b.s);
}

static void test_broken(void) {
  static const char s[] =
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
  ctui_wm_web_opentabs_parse(&g_t, s, sizeof s - 1);
  CTUI_TEST_ASSERT(
      g_t.n == 1 && g_t.shown == 0 && g_t.tabs[0].n == 1 &&
          !strcmp(g_t.tabs[0].pages[0].url, "https://ok.example/") &&
          g_t.tabs[0].pages[0].top == 3,
      "broken lines and tabs showing nothing skipped (%d tabs)", g_t.n);
  static const char v2[] = "ctui-web tabs 2\ntab\t1\t\n"
                           "here\t0\t0\thttps://a.example/\tA\n";
  ctui_wm_web_opentabs_parse(&g_t, v2, sizeof v2 - 1);
  CTUI_TEST_ASSERT(g_t.n == 0, "another version's file: none");
  ctui_wm_web_opentabs_parse(&g_t, "", 0);
  CTUI_TEST_ASSERT(g_t.n == 0, "an empty file: none");
}

static void test_most(void) {
  CTUI_BUF b = {0};
  char url[64];
  ctui_wm_web_opentabs_begin(&b);
  for (int i = 0; i < CTUI_WM_WEB_OPENTABS_MAX + 3; i++) {
    ctui_wm_web_opentabs_tab(&b, 0, "");
    for (int k = 0; k < CTUI_WM_WEB_OPENTABS_STOPS + 5; k++) {
      snprintf(url, sizeof url, "https://x.example/%d/back%d", i, k);
      ctui_wm_web_opentabs_page(&b, -1, url, "", -1, -1);
    }
    snprintf(url, sizeof url, "https://x.example/%d", i);
    ctui_wm_web_opentabs_page(&b, 0, url, "", -1, -1);
    for (int k = 0; k < CTUI_WM_WEB_OPENTABS_STOPS + 5; k++) {
      snprintf(url, sizeof url, "https://x.example/%d/fwd%d", i, k);
      ctui_wm_web_opentabs_page(&b, 1, url, "", -1, -1);
    }
  }
  parse(&b);
  const CTUI_WM_WEB_OPENTAB *t = &g_t.tabs[0];
  CTUI_TEST_ASSERT(
      g_t.n == CTUI_WM_WEB_OPENTABS_MAX &&
          t->n == 2 * CTUI_WM_WEB_OPENTABS_STOPS + 1 &&
          t->here == CTUI_WM_WEB_OPENTABS_STOPS &&
          !strcmp(t->pages[0].url, "https://x.example/0/back5") &&
          !strcmp(t->pages[t->n - 1].url, "https://x.example/0/fwd49"),
      "the most tabs, the nearest pages each way (%d %d)", g_t.n, t->n);
  free(b.s);
}

static void test_file(void) {
  char dir[] = "/tmp/ctui-opentabs-XXXXXX";
  if (!mkdtemp(dir)) {
    CTUI_TEST_ASSERT(0, "a scratch folder");
    return;
  }
  char path[128];
  snprintf(path, sizeof path, "%s/s/tabs", dir);
  CTUI_BUF b = {0};
  ctui_wm_web_opentabs_begin(&b);
  ctui_wm_web_opentabs_tab(&b, 1, "");
  ctui_wm_web_opentabs_page(&b, 0, "https://a.example/", "A", -1, -1);
  struct stat st;
  CTUI_TEST_ASSERT(ctui_wm_web_opentabs_save(path, b.s, b.len) == 0 &&
                       stat(path, &st) == 0 && (st.st_mode & 0777) == 0600,
                   "written, the user's alone");
  ctui_wm_web_opentabs_free(&g_t);
  ctui_wm_web_opentabs_load(&g_t, path);
  CTUI_TEST_ASSERT(g_t.n == 1 && !strcmp(g_t.tabs[0].pages[0].title, "A"),
                   "read back");
  unlink(path);
  ctui_wm_web_opentabs_load(&g_t, path);
  CTUI_TEST_ASSERT(g_t.n == 0, "no file: no tabs");
  free(b.s);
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
  ctui_wm_web_opentabs_free(&g_t);
  return ctui_test_summary();
}
