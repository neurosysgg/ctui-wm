/* plasma.c's press logic: which of plasmashell's shortcuts are ours, and
 * a double Meta (KWin's activateLauncherMenu plus kglobalaccel's shortcut)
 * counting once. The bus side (the name dance around plasmashell's unit,
 * kglobalaccel registration) is covered live -- see HISTORY.md. */
#include "services/plasma.h"

#include "ctui.h"
#include "ctui_test.h"

int main(void) {
  ctui_log_init(E_ALL);

  CTUI_WM_PLASMA p;
  ctui_wm_plasma_init(&p);
  CTUI_TEST_ASSERT(ctui_wm_plasma_pressed(&p, "plasmashell",
                                          CTUI_WM_PLASMA_LAUNCHER_ACTION,
                                          1000) == CTUI_WM_PLASMA_NONE,
                   "nothing taken over: a press is someone else's");

  ctui_wm_plasma_set(&p, 1, 1); /* no bus: only the flags */
  CTUI_TEST_ASSERT(ctui_wm_plasma_pressed(&p, "plasmashell",
                                          CTUI_WM_PLASMA_LAUNCHER_ACTION,
                                          1000) == CTUI_WM_PLASMA_LAUNCHER,
                   "the launcher's shortcut toggles the launcher");
  CTUI_TEST_ASSERT(ctui_wm_plasma_pressed(&p, "plasmashell",
                                          CTUI_WM_PLASMA_LAUNCHER_ACTION,
                                          1000 + CTUI_WM_PLASMA_REPEAT_MS -
                                              1) == CTUI_WM_PLASMA_NONE,
                   "the same Meta arriving a second way is dropped");
  CTUI_TEST_ASSERT(ctui_wm_plasma_pressed(&p, "plasmashell",
                                          CTUI_WM_PLASMA_CLIPBOARD_ACTION,
                                          1100) == CTUI_WM_PLASMA_CLIPBOARD,
                   "Meta+V right after isn't a repeat of Meta");
  CTUI_TEST_ASSERT(ctui_wm_plasma_pressed(&p, "plasmashell",
                                          CTUI_WM_PLASMA_LAUNCHER_ACTION,
                                          1000 + CTUI_WM_PLASMA_REPEAT_MS) ==
                       CTUI_WM_PLASMA_LAUNCHER,
                   "a real second Meta toggles it again");
  CTUI_TEST_ASSERT(ctui_wm_plasma_pressed(&p, "kwin", "Window Close",
                                          5000) == CTUI_WM_PLASMA_NONE,
                   "another component's shortcut isn't ours");
  CTUI_TEST_ASSERT(ctui_wm_plasma_pressed(&p, "plasmashell", "manage activities",
                                          5000) == CTUI_WM_PLASMA_NONE,
                   "nor is another plasmashell action");

  ctui_wm_plasma_set(&p, 1, 0);
  CTUI_TEST_ASSERT(ctui_wm_plasma_pressed(&p, "plasmashell",
                                          CTUI_WM_PLASMA_CLIPBOARD_ACTION,
                                          9000) == CTUI_WM_PLASMA_NONE,
                   "clipboard off: Meta+V isn't taken over");

  ctui_wm_plasma_free(&p);
  ctui_log_shutdown();
  return ctui_test_summary();
}
