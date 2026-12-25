#ifndef CTUI_WM_APPS_H
#define CTUI_WM_APPS_H

/* The desktop-entry index: every application .desktop file in the XDG data
 * dirs ($XDG_DATA_HOME/applications first, then each of $XDG_DATA_DIRS),
 * keyed by desktop id (the path under applications/, '/' as '-'). The
 * first file with an id wins, so a user's copy overrides the system one,
 * and a Hidden=true copy deletes it. Name/GenericName/Keywords follow the
 * locale ($LC_ALL, $LC_MESSAGES, $LANG: Name[ll_CC], then Name[ll], then
 * Name). Used by the launcher (launcher.h) to offer apps and by the
 * supervisor to start them and to show pinned apps in the tasks row. */

/* a [Desktop Action NAME] group: "New Private Window", "Compose" */
typedef struct {
  char *id;          /* NAME */
  char *name, *exec; /* Name (localized), Exec */
  char *icon;        /* "" if none */
} CTUI_WM_APP_ACTION;

typedef struct {
  char *id;                        /* "org.gnome.Nautilus.desktop" */
  char *path;                      /* the file */
  char *name, *generic, *keywords; /* keywords ';'-separated, "" if none */
  char *exec, *icon, *wmclass;     /* "" if none */
  char *mimetypes;                 /* MimeType=, ';'-separated, "" if none */
  int terminal;
  /* NoDisplay, not shown in $XDG_CURRENT_DESKTOP (OnlyShowIn/NotShowIn),
   * or TryExec not installed: the launcher doesn't offer it, but it can
   * still be started (and pinned) by id */
  int hidden;
  /* the actions listed in Actions=, in its order; one without Name or
   * Exec is left out */
  CTUI_WM_APP_ACTION *actions;
  int action_count;
} CTUI_WM_APP;

typedef struct {
  CTUI_WM_APP *apps; /* sorted by name, case-insensitively */
  int count, cap;
} CTUI_WM_APPS;

/* (re)reads the index from dirs (NULL-terminated applications dirs in
 * precedence order; NULL = the XDG ones above) */
void ctui_wm_apps_scan(CTUI_WM_APPS *apps, const char *const *dirs);
/* the same, but only the files of these ids (with or without
 * ".desktop"), looked up directly at each dir's top: a few entries known
 * by id before the full scan (the dial's pinned apps for its first
 * frame), not every file read */
void ctui_wm_apps_scan_ids(CTUI_WM_APPS *apps, const char *const *dirs,
                           const char *const *ids, int id_count);
void ctui_wm_apps_free(CTUI_WM_APPS *apps);

/* parses one file's text into app (id and path are the caller's to set).
 * lang like "en_GB" ("" = unlocalized), desktops like "KDE" or
 * "ubuntu:GNOME" (the $XDG_CURRENT_DESKTOP list). 0 = an application, -1 =
 * not one (other Type, no Exec, no [Desktop Entry]); 1 = Hidden=true, a
 * deleted entry. */
int ctui_wm_apps_parse(CTUI_WM_APP *app, const char *text, const char *lang,
                       const char *desktops);
void ctui_wm_app_free(CTUI_WM_APP *app);

/* by desktop id, with or without ".desktop"; NULL if absent */
const CTUI_WM_APP *ctui_wm_apps_find(const CTUI_WM_APPS *apps, const char *id);

/* the Exec line as argv (NULL-terminated, free with
 * ctui_wm_apps_argv_free()), quoting undone and field codes applied with
 * no files: %f %F %u %U dropped, %i = --icon <Icon>, %c = the name, %k =
 * the file. NULL for an Exec that doesn't parse (an open quote). */
char **ctui_wm_apps_argv(const CTUI_WM_APP *app);

/* the same, opening target (a path or a URL): the first of %f %F %u %U
 * becomes target (as it's given: mime.h passes paths for file: URLs), or,
 * without one, target is added as the last argument */
char **ctui_wm_apps_argv_for(const CTUI_WM_APP *app, const char *target);
void ctui_wm_apps_argv_free(char **argv);

/* action i's Exec as argv, like ctui_wm_apps_argv() (%i, %c, %k are the
 * app's); NULL for a bad index or an Exec that doesn't parse */
char **ctui_wm_apps_action_argv(const CTUI_WM_APP *app, int i);

/* whether a KWin window (its desktopFileName, resourceClass) belongs to
 * app: the file name matches the id, or the class matches StartupWMClass
 * or the id (case-insensitive, without ".desktop") */
int ctui_wm_apps_owns(const CTUI_WM_APP *app, const char *win_app,
                      const char *cls);
/* the first app that owns such a window, or NULL */
const CTUI_WM_APP *ctui_wm_apps_owner(const CTUI_WM_APPS *apps,
                                      const char *win_app, const char *cls);

#endif
