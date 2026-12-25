#ifndef CTUI_WM_WEB_CLI_H
#define CTUI_WM_WEB_CLI_H

/* ctui-web's words: main.c has the usage, the net they fetch over, the
 * queries and main(); cli_sites.c the site searches' words, cli_state.c
 * those for what the browser keeps. Each returns the exit status. */

#include "net.h"
#include "web/fetch.h"

#include <stdio.h>

/* a word's fetch waits this long for its answer */
#define CTUI_WM_WEB_TIMEOUT_MS 20000

void ctui_wm_web_usage(FILE *file);

/* the net plugin's client, as the browser uses it */
const CTUI_WM_NET_OPS *ctui_wm_web_net(void);
/* a fetcher for a word's requests, NULL (said) if it can't start */
CTUI_WM_FETCH *ctui_wm_web_fetcher(void);
/* url asked for (accept: the Accept header's value, NULL for none): its
 * id, 0 if it can't be */
unsigned ctui_wm_web_ask(CTUI_WM_FETCH *fetch, const char *url,
                         const char *accept);
/* url fetched, waiting for it: 0 with `fetched` filled (its status may be any),
 * -1 if it never came */
int ctui_wm_web_get(CTUI_WM_FETCH *fetch, const char *url, const char *accept,
                    CTUI_WM_FETCHED *fetched);

/* cli_sites.c: `search KEY WORDS...`, `sites ...`, `import zen|firefox
 * [PROFILE]` */
int ctui_wm_web_cli_search(int argc, char **argv);
int ctui_wm_web_cli_sites(int argc, char **argv);
int ctui_wm_web_cli_import_places(const char *browser, const char *profile);

/* cli_state.c: `filters ...`, `scripts ...`, `passwords [FROM]` */
int ctui_wm_web_cli_filters(int argc, char **argv);
int ctui_wm_web_cli_scripts(int argc, char **argv);
int ctui_wm_web_cli_passwords(const char *from);

#endif
