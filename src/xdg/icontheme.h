#ifndef CTUI_WM_ICONTHEME_H
#define CTUI_WM_ICONTHEME_H

#include <stddef.h>

/* Icon names to files, per the freedesktop Icon Theme Specification --
 * what kiconfinder6 did for us on KDE, without KDE: the theme's
 * index.theme (its Directories with their Size/Type/MinSize/MaxSize/
 * Threshold, and Inherits, depth first), then hicolor (always last, even
 * when inherited earlier, as KDE does), then the bare base dirs
 * (/usr/share/pixmaps). Base dirs: ~/.icons, $XDG_DATA_HOME/icons, each
 * $XDG_DATA_DIRS/icons, /usr/share/pixmaps. A directory matching size
 * wins, else the closest one; .png before .svg before .xpm. Within each
 * theme, a name it lacks is tried without its last "-part"
 * (audio-volume-high-symbolic -> audio-volume-high -> audio-volume)
 * before the next theme, as KDE and GTK do. */

/* the path of name at size px in theme (NULL: the user's, see below) into
 * out; 0, or -1 if nothing was found */
int ctui_wm_icontheme_find(const char *theme, const char *name, int size,
                           char *out, size_t cap);

/* the user's icon theme: kdeglobals' [Icons] Theme (also Plasma's
 * kdedefaults), else GTK's settings.ini gtk-icon-theme-name (3.0, then
 * 4.0), else "hicolor". Reads $XDG_CONFIG_HOME (~/.config) */
void ctui_wm_icontheme_default(char *out, size_t cap);

#endif
