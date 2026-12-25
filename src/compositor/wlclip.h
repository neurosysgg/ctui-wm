#ifndef CTUI_WM_WLCLIP_H
#define CTUI_WM_WLCLIP_H

#include <poll.h>
#include <stddef.h>

/* The Wayland side of the clipboard history (clipboard.h): a client of
 * the compositor's ext-data-control-v1 (the privileged "clipboard
 * manager" protocol KWin offers; klipper uses the same), run on the
 * supervisor's poll() like the buses.
 *
 * It follows the seat's selection (not the primary selection) and reads
 * every new one that offers text, asynchronously through a pipe
 * (bounded in size and time). Offers carrying KDE's password-manager hint
 * (x-kde-passwordManagerHint, set by KeePassXC & co) aren't read. It can
 * also become the selection's owner with a text of its own and serves it
 * to whoever pastes; its offers carry a private MIME type so it can tell
 * its own selection from others'. */

#define CTUI_WM_WLCLIP_MAX_WRITES 8
#define CTUI_WM_WLCLIP_EMPTY_MS 500

typedef struct CTUI_WM_WLCLIP CTUI_WM_WLCLIP;
struct CTUI_WM_WLCLIP {
  /* a new selection: its text, or NULL if it isn't text (an image, a
   * password) */
  void (*got)(CTUI_WM_WLCLIP *wlclip, const char *text, size_t len,
              void *userdata);
  /* the selection went empty (its owner exited or cleared it) and stayed
   * so for CTUI_WM_WLCLIP_EMPTY_MS -- apps clear it right before setting
   * new content, and that isn't worth reacting to. Not called when we
   * emptied it ourselves. */
  void (*emptied)(CTUI_WM_WLCLIP *wlclip, void *userdata);
  void *userdata;

  /* internal */
  struct wl_display *display;
  struct wl_registry *registry;
  struct wl_seat *seat;
  struct ext_data_control_manager_v1 *manager;
  struct ext_data_control_device_v1 *device;
  struct OFFER *pending;   /* introduced, not yet the selection */
  struct OFFER *selection; /* the current selection's offer */
  struct OFFER *primary;   /* the primary selection's (never read) */
  int self_cleared;        /* we set an empty selection: its event is ours */
  long empty_at;           /* when an empty selection counts as emptied */
  /* reading the selection */
  int read_fd;
  char *in;
  size_t in_len, in_cap;
  long read_deadline;
  /* our own selection and the pastes of it being written */
  struct ext_data_control_source_v1 *source;
  char *text;
  size_t len;
  struct {
    int fd;
    char *data;
    size_t len, off;
  } writes[CTUI_WM_WLCLIP_MAX_WRITES];
  int nwrites;
  int reading_events; /* prepare() did wl_display_prepare_read() */
};

/* connects to $WAYLAND_DISPLAY and binds the seat and the data-control
 * manager. 0 on success; -1 (logged) with no compositor or no protocol,
 * and `clip` closed. */
int ctui_wm_wlclip_open(CTUI_WM_WLCLIP *clip);
void ctui_wm_wlclip_close(CTUI_WM_WLCLIP *clip);
int ctui_wm_wlclip_connected(const CTUI_WM_WLCLIP *clip);

/* makes text the selection (we serve it from then on); NULL empties the
 * selection */
void ctui_wm_wlclip_set(CTUI_WM_WLCLIP *clip, const char *text, size_t len);
/* ... or any `text` under one MIME type ("image/png": a screenshot) */
void ctui_wm_wlclip_set_data(CTUI_WM_WLCLIP *clip, const char *text, size_t len,
                             const char *mime);

/* fills up to cap pollfds (the display, a read in flight, pastes being
 * written); returns how many. Every prepare() needs its dispatch(). */
int ctui_wm_wlclip_prepare(CTUI_WM_WLCLIP *clip, struct pollfd *pfds, int cap);
/* handles what poll() reported (call it even if poll() failed) */
void ctui_wm_wlclip_dispatch(CTUI_WM_WLCLIP *clip, const struct pollfd *pfds,
                             int count, long now_ms);
/* ms until a read in flight times out or an empty selection counts
 * (-1 none), and taking those steps */
long ctui_wm_wlclip_next_ms(const CTUI_WM_WLCLIP *clip, long now_ms);
void ctui_wm_wlclip_tick(CTUI_WM_WLCLIP *clip, long now_ms);

/* which of an offer's MIME types to read text as: the index into mimes of
 * the best text type, -1 if none is text. Prefers UTF-8. */
int ctui_wm_wlclip_text_mime(const char *const *mimes, int count);

#endif
