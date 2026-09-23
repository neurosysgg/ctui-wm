/* realpath() is XSI, not C11 */
#define _XOPEN_SOURCE 700

#include "config.h"
#include "super.h"
#include "zone.h"

#include "ctui.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(FILE *f) {
  fprintf(f,
          "usage: ctui-wm [-c CONFIG] [-v]               run the supervisor\n"
          "       ctui-wm check [-c CONFIG]              validate + print "
          "zones\n"
          "       ctui-wm zone [-c CONFIG] [-v] SCREEN/ZONE\n"
          "                                              run one zone here\n"
          "\n"
          "CONFIG defaults to $CTUI_WM_CONFIG, else "
          "$XDG_CONFIG_HOME/ctui-wm/config.json.\n"
          "The supervisor reloads its config on SIGHUP.\n");
}

int main(int argc, char **argv) {
  const char *mode = "super";
  const char *config = NULL;
  const char *target = NULL;
  int verbosity = E_WRN | E_ERR;

  int i = 1;
  if (i < argc && (strcmp(argv[i], "zone") == 0 ||
                   strcmp(argv[i], "check") == 0)) {
    mode = argv[i++];
  }
  for (; i < argc; i++) {
    if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
      usage(stdout);
      return 0;
    } else if (strcmp(argv[i], "-v") == 0) {
      verbosity = E_ALL;
    } else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
      config = argv[++i];
    } else if (strncmp(argv[i], "--config=", 9) == 0) {
      config = argv[i] + 9;
    } else if (!target && argv[i][0] != '-') {
      target = argv[i];
    } else {
      usage(stderr);
      return 2;
    }
  }
  if (!config) {
    config = ctui_wm_config_default_path();
  }
  /* the supervisor chdir()s into its state dir and hands the path to
   * every zone, so a relative path has to be pinned down now */
  static char abs_config[PATH_MAX];
  if (realpath(config, abs_config)) {
    config = abs_config;
  }

  if (strcmp(mode, "check") == 0) {
    return ctui_wm_super_check(config);
  }
  if (strcmp(mode, "super") == 0) {
    return ctui_wm_super_run(config, verbosity);
  }

  char screen[64], zone[64];
  if (!target || sscanf(target, "%63[^/]/%63s", screen, zone) != 2) {
    usage(stderr);
    return 2;
  }
  char err[512];
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(config, err, sizeof err);
  if (!cfg) {
    /* still come up, so the error is visible in the zone itself rather
     * than a panel that flashes and dies */
    static CTUI_WM_CONFIG empty;
    fprintf(stderr, "ctui-wm: %s\n", err);
    return ctui_wm_zone_run(&empty, screen, zone, verbosity);
  }
  int rc = ctui_wm_zone_run(cfg, screen, zone, verbosity);
  ctui_wm_config_free(cfg);
  return rc;
}
