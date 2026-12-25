#ifndef CTUI_WM_CHOOSER_H
#define CTUI_WM_CHOOSER_H

#include "base/bus.h"

/* The file chooser portal's backend (org.freedesktop.impl.portal
 * .FileChooser): what xdg-desktop-portal calls when an app asks for "Open"
 * or "Save as" (browsers' uploads and downloads, GTK/Qt apps through the
 * portal). Each call becomes a request handed to start() -- the
 * supervisor shows ctui-files in chooser mode -- and is answered later with
 * ctui_wm_chooser_answer() or _cancel(). Owned while the config's "files"
 * "chooser" is on; ~/.local/share/xdg-desktop-portal/portals/ctui-wm.portal
 * names it, portals.conf picks it (docs/files.md). */

#define CTUI_WM_CHOOSER_NAME "org.freedesktop.impl.portal.desktop.ctuiwm"
#define CTUI_WM_CHOOSER_PATH "/org/freedesktop/portal/desktop"

#define CTUI_WM_CHOOSER_FILTERS 16

enum { CTUI_WM_CHOOSER_OPEN, CTUI_WM_CHOOSER_SAVE, CTUI_WM_CHOOSER_SAVE_FILES };

/* portal responses */
enum {
  CTUI_WM_CHOOSER_OK = 0,
  CTUI_WM_CHOOSER_CANCELLED = 1, /* the user said no */
  CTUI_WM_CHOOSER_ENDED = 2,     /* anything else: closed, failed */
};

typedef struct CTUI_WM_CHOOSER CTUI_WM_CHOOSER;

typedef struct {
  unsigned id;
  int kind; /* CTUI_WM_CHOOSER_OPEN / _SAVE / _SAVE_FILES */
  int multiple, directory;
  char *app_id, *title, *accept;
  char *name;   /* current_name: a save's suggested name */
  char *folder; /* current_folder: where to start */
  char *file;   /* current_file: a save's existing file */
  char **files; /* SaveFiles: the names to save into the chosen folder */
  int nfiles;
  /* each "NAME\tglob:*.png\tmime:image/png" (glob or MIME patterns) */
  char *filters[CTUI_WM_CHOOSER_FILTERS];
  int nfilters;
  int current_filter; /* index into filters, -1 = none picked */
  /* the supervisor's */
  long started_ms;
  int seen;   /* the chooser said hello */
  int closed; /* the portal closed it: ended at the next reap */
  /* internal */
  CTUI_WM_CHOOSER *ch;
  sd_bus_message *call;
  sd_bus_slot *request; /* the Request object at the call's handle */
} CTUI_WM_CHOOSER_REQ;

struct CTUI_WM_CHOOSER {
  /* show a chooser for `req`: 0, or -1 (then it's ended) */
  int (*start)(CTUI_WM_CHOOSER *chooser, CTUI_WM_CHOOSER_REQ *req,
               void *userdata);
  /* the portal closed `req` (Request.Close): take its chooser down */
  void (*close)(CTUI_WM_CHOOSER *chooser, CTUI_WM_CHOOSER_REQ *req,
                void *userdata);
  void *userdata;
  /* internal */
  sd_bus *bus;
  sd_bus_slot *slot;
  CTUI_WM_CHOOSER_REQ **reqs;
  int count;
  unsigned next_id;
};

/* exports the backend and asks for its name: 0, or -1 (logged) */
int ctui_wm_chooser_bus(CTUI_WM_CHOOSER *ch, sd_bus *bus);

/* ends every request (ENDED) and gives the name back */
void ctui_wm_chooser_free(CTUI_WM_CHOOSER *ch);

CTUI_WM_CHOOSER_REQ *ctui_wm_chooser_find(CTUI_WM_CHOOSER *ch, unsigned id);

/* request id picked paths (absolute): for SaveFiles one folder, the
 * files' names go into it. Replies and forgets the request. */
void ctui_wm_chooser_answer(CTUI_WM_CHOOSER *ch, unsigned id,
                            const char *const *paths, int total);

/* request id ended without paths (a CTUI_WM_CHOOSER_* response) */
void ctui_wm_chooser_cancel(CTUI_WM_CHOOSER *ch, unsigned id, int response);

/* ends the requests the portal closed (call it from the loop, outside
 * any bus callback) */
void ctui_wm_chooser_reap(CTUI_WM_CHOOSER *ch);

#endif
