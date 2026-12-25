#ifndef CTUI_WM_SETTINGS_SYSTEM_H
#define CTUI_WM_SETTINGS_SYSTEM_H

#include "xdg/apps.h"

#include <limits.h>
#include <stddef.h>

/* ctui-settings' System pages: default apps (the XDG mimeapps.list),
 * what starts with the session (XDG autostart) and the date and time
 * (systemd-timedated, through timedatectl). */

/* --- default apps --- */

typedef struct {
  const char *label;        /* "Web browser" */
  const char *const *types; /* NULL-terminated; the first decides */
} CTUI_WM_DEFAULT_KIND;

extern const CTUI_WM_DEFAULT_KIND ctui_wm_default_kinds[];
extern const int ctui_wm_default_kind_count;

/* the installed apps that open k's first type, into out (at most max):
 * the current default first, then by name; the count */
int ctui_wm_defaults_candidates(const CTUI_WM_APPS *apps,
                                const CTUI_WM_DEFAULT_KIND *kind,
                                const CTUI_WM_APP **out, int max);

/* mimeapps.list's text with id the default for every type of `kind`: a new
 * string */
char *ctui_wm_defaults_write(const char *text, const CTUI_WM_DEFAULT_KIND *kind,
                             const char *id);

/* $XDG_CONFIG_HOME/mimeapps.list into out */
void ctui_wm_defaults_path(char *out, size_t cap);

/* --- autostart --- */

typedef struct {
  char file[256];      /* "nm-applet.desktop" */
  char name[256];      /* its Name, else the file's */
  char path[PATH_MAX]; /* the entry in effect (the user's over the system's) */
  int user;            /* the user's directory has one */
  int system;          /* a system directory has one */
  int enabled;         /* not Hidden, not X-GNOME-Autostart-enabled=false */
  int here;            /* OnlyShowIn / NotShowIn let it start in this desktop */
} CTUI_WM_AUTOSTART;

/* the autostart entries (user dir, then $XDG_CONFIG_DIRS'), by name: an
 * array (free()) and its count in *count */
CTUI_WM_AUTOSTART *ctui_wm_autostart_list(int *count);

/* a on or off: the user's copy gets Hidden (a system one is copied
 * there first). 0, or -1 */
int ctui_wm_autostart_set(const CTUI_WM_AUTOSTART *autostart, int enabled);

/* --- date and time --- */

typedef struct {
  char zone[64];
  int ntp, can_ntp, synced, local_rtc;
} CTUI_WM_TIMEINFO;

/* `timedatectl show`'s output into out: 0, or -1 if it says nothing */
int ctui_wm_time_parse(const char *text, CTUI_WM_TIMEINFO *out);

#endif
