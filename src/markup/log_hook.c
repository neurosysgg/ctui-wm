/* c-markup's log lines into ctui's log, as they read before it was split
 * out: tagged [CTUI_WM:MARKUP], a parse's line with the tick it ran at.
 * Every program that links the library links this beside it (APP_LIB,
 * the tests, the fuzzers), so it's set before main() rather than by
 * each app, its watchers and every suite. */
#include "markup/log.h"

#include "ctui.h"

static void to_ctui(CMARKUP_LOG_LEVEL level, const char *line, void *ctx) {
  (void)ctx;
  if (level == CMARKUP_LOG_DEBUG) {
    ctui_logf(E_DBG, "[CTUI_WM:MARKUP] - %s @ tick %d\n", line,
              ctui_tick_advance());
  }

  else {
    ctui_logf(E_INF, "[CTUI_WM:MARKUP] - %s\n", line);
  }
}

__attribute__((constructor)) static void hook(void) {
  cmarkup_log_set(to_ctui, NULL);
}
