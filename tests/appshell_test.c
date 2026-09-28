/* The built-in apps' shell (app/appshell.h): its flags, the "apps"
 * colours from the config (and a config that doesn't load), the log in
 * the state dir, the hub messages for opening a file and a tab; plus the
 * "apps" section's validation in config.c. */
#define _GNU_SOURCE

#include "app/appshell.h"
#include "base/config.h"

#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *CONFIG =
    "{ \"screens\": { \"DP-1\": { \"zones\": { \"top\": {\n"
    "    \"rect\": { \"edge\": \"top\", \"height\": 28 },\n"
    "    \"content\": { \"widget\": \"clock\" } } } } },\n"
    "  // the apps' colours\n"
    "  \"apps\": { \"sel_bg\": \"magenta\", \"dim_fg\": \"white\" } }\n";

static void write_file(const char *path, const char *text) {
  FILE *f = fopen(path, "w");
  fputs(text, f);
  fclose(f);
}

int main(void) {
  ctui_log_init(E_ALL);
  char dir[] = "/tmp/ctui-wm-appshell-XXXXXX";
  CTUI_TEST_ASSERT(mkdtemp(dir) != NULL, "a scratch dir");
  char cfg_path[256], state[256], run[256], arg[300];
  snprintf(cfg_path, sizeof cfg_path, "%s/config.json", dir);
  snprintf(state, sizeof state, "%s/state", dir);
  snprintf(run, sizeof run, "%s/run", dir);
  write_file(cfg_path, CONFIG);
  setenv("XDG_STATE_HOME", state, 1);
  setenv("XDG_RUNTIME_DIR", run, 1); /* no hub there */

  /* --- flags --- */
  snprintf(arg, sizeof arg, "--config=%s", cfg_path);
  char *argv[] = {"ctui-files", "--popup", "/etc", arg, "--", "--popup", NULL};
  int argc = 6;
  CTUI_WM_APPSHELL sh;
  int rc = ctui_wm_appshell_init(&sh, "files", &argc, argv);
  CTUI_TEST_ASSERT(rc == 0 && sh.popup && !strcmp(sh.config, cfg_path),
                   "--popup and --config= are the shell's");
  CTUI_TEST_ASSERT(argc == 4 && !strcmp(argv[1], "/etc") &&
                       !strcmp(argv[2], "--") && !strcmp(argv[3], "--popup") &&
                       !argv[4],
                   "the rest is the app's, and nothing after --");
  CTUI_TEST_ASSERT(ctui_wm_appshell_esc_quits(&sh), "Esc quits a popup");
  CTUI_TEST_ASSERT(!sh.hub, "no supervisor in a scratch runtime dir");

  /* --- choosing a file: ctui-files' chooser, the picks into a file --- */
  const char *filters[] = {"Sounds\tglob:*.wav", "All\tglob:*", NULL};
  char **ca = ctui_wm_appshell_choose_argv(&sh, "save", "/music", "a b.flac",
                                           "Save it", filters, "/run/x");
  int cn = 0;
  while (ca && ca[cn]) {
    cn++;
  }
  char want_cfg[4200];
  snprintf(want_cfg, sizeof want_cfg, "--config=%s", cfg_path);
  CTUI_TEST_ASSERT(ca && cn == 10 && strstr(ca[0], "ctui-files") &&
                       !strcmp(ca[1], "--chooser=save") &&
                       !strcmp(ca[2], "--chooser-out=/run/x") &&
                       !strcmp(ca[3], want_cfg) &&
                       !strcmp(ca[4], "--title=Save it") &&
                       !strcmp(ca[5], "--name=a b.flac") &&
                       !strcmp(ca[6], "--filter=Sounds\tglob:*.wav") &&
                       !strcmp(ca[7], "--filter=All\tglob:*") &&
                       !strcmp(ca[8], "--") && !strcmp(ca[9], "/music"),
                   "choose: ctui-files --chooser=save with the picks' file, "
                   "config, title, name, filters, then the dir");
  free(ca);
  ca = ctui_wm_appshell_choose_argv(NULL, "open", NULL, NULL, NULL, NULL,
                                    "/run/y");
  cn = 0;
  while (ca && ca[cn]) {
    cn++;
  }
  CTUI_TEST_ASSERT(ca && cn == 5 && !strcmp(ca[1], "--chooser=open") &&
                       !strcmp(ca[4], "."),
                   "choose: bare, it starts in the cwd");
  free(ca);

  /* --- colours --- */
  CTUI_TEST_ASSERT(sh.style.sel_bg == CTUI_COLOR_MAGENTA &&
                       sh.style.dim_fg == CTUI_COLOR_WHITE &&
                       sh.style.sel_fg == ctui_style_default.sel_fg,
                   "the config's \"apps\" colours over the defaults");
  CTUI_TEST_ASSERT(!sh.log_note[0], "nothing to note");

  /* --- the log --- */
  char want[512];
  snprintf(want, sizeof want, "%s/ctui-wm/apps/files.log", state);
  CTUI_TEST_ASSERT(!strcmp(sh.log, want), "the log in the state dir (%s)",
                   sh.log);
  snprintf(want, sizeof want, "%s/ctui-wm/apps", state);
  CTUI_TEST_ASSERT(access(want, W_OK) == 0, "its directory made");

  /* a config that doesn't load: defaults, and a note for the log */
  write_file(cfg_path, "{ \"apps\": { \"sel_bg\": \"mauve\" } }");
  char *argv2[] = {"ctui-files", arg, NULL};
  argc = 2;
  ctui_wm_appshell_init(&sh, "files", &argc, argv2);
  CTUI_TEST_ASSERT(sh.style.sel_bg == ctui_style_default.sel_bg && !sh.popup &&
                       strstr(sh.log_note, "default colours"),
                   "a broken config: default colours, noted (%s)", sh.log_note);
  char *argv3[] = {"ctui-files", "--config=", NULL};
  argc = 2;
  CTUI_TEST_ASSERT(ctui_wm_appshell_init(&sh, "files", &argc, argv3) == -1,
                   "--config= wants a path");

  /* --- "apps" in the config --- */
  char err[256] = "";
  CTUI_WM_CONFIG *cfg = ctui_wm_config_parse(
      "{ \"screens\": {}, \"apps\": { \"sel_bg\": \"mauve\" } }", "t", err,
      sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "colour name"),
                   "an unknown colour is an error: %s", err);
  cfg = ctui_wm_config_parse("{ \"screens\": {}, \"apps\": { \"bold\": 1 } }",
                             "t", err, sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "unknown key \"bold\""),
                   "so is an unknown key: %s", err);
  cfg = ctui_wm_config_parse("{ \"screens\": {}, \"apps\": [] }", "t", err,
                             sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "must be an object"),
                   "\"apps\" is an object: %s", err);

  /* --- the hub messages --- */
  CTUI_WM_BUF b = {0};
  ctui_wm_appshell_open_msg("/tmp/a \"b\".txt", &b);
  CTUI_TEST_ASSERT(!strcmp(b.s, "{\"cmd\":\"app\",\"action\":\"open\","
                                "\"path\":\"/tmp/a \\\"b\\\".txt\"}"),
                   "open: %s", b.s);
  free(b.s);
  b = (CTUI_WM_BUF){0};
  char cwd[4096], expect[4200];
  CTUI_TEST_ASSERT(getcwd(cwd, sizeof cwd) != NULL, "the cwd");
  ctui_wm_appshell_open_msg("notes.md", &b);
  snprintf(expect, sizeof expect,
           "{\"cmd\":\"app\",\"action\":\"open\",\"path\":\"%s/notes.md\"}",
           cwd);
  CTUI_TEST_ASSERT(!strcmp(b.s, expect), "a relative path made absolute");
  free(b.s);
  b = (CTUI_WM_BUF){0};
  char *cmd[] = {"nvim", "a b.c", NULL};
  ctui_wm_appshell_tab_msg("/home/x", cmd, &b);
  CTUI_TEST_ASSERT(!strcmp(b.s, "{\"cmd\":\"app\",\"action\":\"tab\","
                                "\"cwd\":\"/home/x\",\"argv\":[\"nvim\","
                                "\"a b.c\"]}"),
                   "tab: %s", b.s);
  free(b.s);
  b = (CTUI_WM_BUF){0};
  ctui_wm_appshell_tab_msg(NULL, cmd, &b);
  snprintf(expect, sizeof expect, "\"cwd\":\"%s\"", cwd);
  CTUI_TEST_ASSERT(strstr(b.s, expect) != NULL, "no cwd: the app's");
  free(b.s);

  sh.hub = 0;
  CTUI_TEST_ASSERT(ctui_wm_appshell_tab(&sh, NULL, cmd) == -1,
                   "no hub: a tab is the caller's to run");

  char rm[512];
  snprintf(rm, sizeof rm, "rm -rf '%s'", dir);
  CTUI_TEST_ASSERT(system(rm) == 0, "cleaned up");
  return ctui_test_summary();
}
