#ifndef CTUI_WM_SETTINGS_LOOK_H
#define CTUI_WM_SETTINGS_LOOK_H

#include <stddef.h>

/* ctui-settings' Appearance page: what apps look like, where they look
 * for it -- GNOME's interface settings (gsettings: GTK 4, libadwaita,
 * the portal's color-scheme that browsers follow), GTK's settings.ini
 * (GTK 3 outside GNOME), and river's cursor (the config's "wm"). */

typedef enum {
  CTUI_WM_LOOK_GTK,     /* themes/NAME with a gtk-3.0 or gtk-4.0 */
  CTUI_WM_LOOK_ICONS,   /* icons/NAME with an index.theme listing icons */
  CTUI_WM_LOOK_CURSORS, /* icons/NAME with cursors/ */
} CTUI_WM_LOOK_KIND;

/* the installed themes of kind (~/.themes or ~/.icons, the XDG data
 * dirs'), sorted, each once: a NULL-terminated array (free with
 * ctui_wm_look_free) */
char **ctui_wm_look_themes(CTUI_WM_LOOK_KIND kind);
void ctui_wm_look_free(char **names);

/* `text` as a GVariant string ('it''s' -> 'it\'s') into out */
void ctui_wm_look_quote(const char *text, char *out, size_t cap);
/* `gsettings get`'s output ('Adwaita'\n, 24\n) as plain text into out */
void ctui_wm_look_unquote(const char *text, char *out, size_t cap);

/* GTK's settings.ini keys for the gsettings ones this page writes
 * ("gtk-theme" -> "gtk-theme-name"), NULL for none */
const char *ctui_wm_look_ini_key(const char *key);

#endif
