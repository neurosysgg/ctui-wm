/* filemanager.c: the URIs FileManager1 callers send, as paths. (The bus
 * side is checked end to end: HISTORY.md, session 59.) */
#include "services/filemanager.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdlib.h>
#include <string.h>

static int is(const char *uri, const char *want) {
  char *got = ctui_wm_uri_path(uri);
  int ok = want ? got && !strcmp(got, want) : !got;
  free(got);
  return ok;
}

int main(void) {
  ctui_log_init(E_ALL);
  CTUI_TEST_ASSERT(is("file:///home/me/obs%20recs/a.mkv",
                      "/home/me/obs recs/a.mkv"),
                   "a file URI, %%20 decoded");
  CTUI_TEST_ASSERT(is("file://localhost/etc/hosts", "/etc/hosts"),
                   "localhost is local");
  CTUI_TEST_ASSERT(is("file:///tmp/%C3%BC", "/tmp/\xc3\xbc"), "UTF-8 bytes");
  CTUI_TEST_ASSERT(is("/plain/path", "/plain/path"), "a plain path");
  CTUI_TEST_ASSERT(is("file:///a/b?x=1#frag", "/a/b"),
                   "no query or fragment");
  CTUI_TEST_ASSERT(is("file:///a%2", "/a%2"), "a cut escape stays as is");
  CTUI_TEST_ASSERT(is("file://host/x", NULL) && is("sftp:///x", NULL) &&
                       is("file:///a%00b", NULL),
                   "remote hosts, other schemes, %%00: none");
  char *u = ctui_wm_uri_from_path("/home/me/obs recs/ü#1.txt");
  CTUI_TEST_ASSERT(!strcmp(u, "file:///home/me/obs%20recs/%C3%BC%231.txt"),
                   "a path as a URI: %s", u);
  CTUI_TEST_ASSERT(is(u, "/home/me/obs recs/ü#1.txt"), "and back");
  free(u);
  return ctui_test_summary();
}
