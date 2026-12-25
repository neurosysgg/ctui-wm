#ifndef CTUI_WM_MAIL_UI_WATCHER_H
#define CTUI_WM_MAIL_UI_WATCHER_H

#include "app/appshell.h"

/* `ctui-mail watch` (PLAN.md "ctui-mail" a3): every account's INBOX
 * watched (watch.h) behind one tray icon -- an org.kde.StatusNotifierItem
 * with a com.canonical.dbusmenu menu -- and a notification per new mail.
 * Passive (hidden in most trays) at 0 unread, Active with unread mail or
 * an account failing, NeedsAttention from new mail until it's clicked; a
 * click looks again now. One per session (the bus name
 * org.ctuiwm.MailWatch). Runs until SIGTERM/SIGINT or its menu's Quit:
 * the process exit code. */
int ctui_wm_mail_ui_watch(CTUI_WM_APPSHELL *shell, const char *profile_arg);

#endif
