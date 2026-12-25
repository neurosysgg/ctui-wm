#ifndef CTUI_WM_FILEMANAGER_H
#define CTUI_WM_FILEMANAGER_H

#include "base/bus.h"

/* org.freedesktop.FileManager1, the name nautilus and dolphin own: how
 * browsers and other apps ask for "show in folder". Owned (queued, like
 * the notification server) while the config's "files" "manager" is on;
 * each call ends in show() once per local path: a folder to open, or an
 * item whose folder opens with it selected. */

#define CTUI_WM_FILEMANAGER_NAME "org.freedesktop.FileManager1"
#define CTUI_WM_FILEMANAGER_PATH "/org/freedesktop/FileManager1"

/* at most this many paths per call are shown (a tab each) */
#define CTUI_WM_FILEMANAGER_MAX 8

typedef struct CTUI_WM_FILEMANAGER CTUI_WM_FILEMANAGER;
struct CTUI_WM_FILEMANAGER {
  /* path: absolute; select: 0 = open the folder path, 1 = open path's
   * folder with path selected */
  void (*show)(CTUI_WM_FILEMANAGER *filemanager, const char *path, int select,
               void *userdata);
  void *userdata;
  /* internal */
  sd_bus *bus;
  sd_bus_slot *slot;
};

/* exports the object and asks for the name: 0, or -1 (logged) */
int ctui_wm_filemanager_bus(CTUI_WM_FILEMANAGER *filemanager, sd_bus *bus);

/* gives the name back */
void ctui_wm_filemanager_free(CTUI_WM_FILEMANAGER *filemanager);

/* a file:// URI's path, %XX decoded (malloc'd), or a path as it is;
 * NULL for another scheme, a remote host or a decoded NUL */
char *ctui_wm_uri_path(const char *uri);

/* an absolute path as a file:// URI, reserved bytes %XX-escaped
 * (malloc'd) */
char *ctui_wm_uri_from_path(const char *path);

#endif
