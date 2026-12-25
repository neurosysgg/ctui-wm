#ifndef CTUI_WM_HOSTMSG_H
#define CTUI_WM_HOSTMSG_H

#include <stddef.h>

/* ctui-host's control messages (apps/host/, notes/kittyless.md z5): the
 * supervisor asks the panel host for a zone's layer surface the way it
 * asks a shared kitty for an os-panel -- in `kitten panel`'s settings
 * (ctui_wm_super_panel_settings()), so both renderers place a zone from
 * the same words.
 *
 * One SOCK_SEQPACKET message each, text: a first line "OP NAME" (NAME
 * the zone's "screen/zone"), then a "key=value" line per setting. OPs:
 *   surface  a new surface for NAME, its link's socket passed with the
 *            message (SCM_RIGHTS): the zone process's other end
 *   set      NAME's settings changed (a move, a focus flip): only the
 *            lines given, on top of what it has
 *   close    NAME's surface gone (its zone stopped)
 *   attach   NAME's surface made again at these settings (all of them, as
 *            surface's) for the link it kept: a parked zone's monitor
 *            back (notes/terminal.md "Parking")
 *   park     NAME keeps its link without a surface until an attach: its
 *            monitor's gone (the compositor closed the surface; the host
 *            waits a few seconds for this before closing the link)
 *   exec     the host re-execs its own binary (a new build installed),
 *            keeping the links and sockets: NAME is ignored ("host")
 *   window   an app's window (notes/kittyless.md z8): an xdg toplevel
 *            for NAME, drawn as a surface's is, its link's socket passed
 *            as surface's; sent by the app itself (ctui's link/hostwin.h), NAME
 *            "app/..." -- the only names a window takes, and ones a
 *            surface never does. A "set" of it takes "title" (the app's
 *            own, over its link); the layer keys mean nothing to it
 * The keys are kitten panel's (output-name, focus-policy, layer, edge,
 * lines / columns in px, margin-*, override-exclusive-zone,
 * exclusive-zone), "namespace", the layer surface's (an os-panel's
 * --os-window-class), and "padding=T,R,B,L": the inset round the cells
 * in logical px (kitty's window padding, which a kitty zone sets
 * itself), "title" and "app-id" (a window's: xdg's; no newline in
 * them), "opacity=F": the default background's, 0 to 1 as kitty's
 * background_opacity (up to 3 decimals; 1, opaque, until said). An
 * unknown key, a value out of range or a line past CTUI_WM_HOSTMSG_MAX
 * refuses the whole message. The host never answers: a surface it can't
 * make closes the link, so the zone exits and comes back with its
 * backoff. */

#define CTUI_WM_HOSTMSG_MAX 4096
#define CTUI_WM_HOSTMSG_NAME 160

typedef enum {
  CTUI_WM_HOSTMSG_SURFACE,
  CTUI_WM_HOSTMSG_SET,
  CTUI_WM_HOSTMSG_CLOSE,
  CTUI_WM_HOSTMSG_WINDOW,
  CTUI_WM_HOSTMSG_ATTACH,
  CTUI_WM_HOSTMSG_PARK,
  CTUI_WM_HOSTMSG_EXEC,
} CTUI_WM_HOSTMSG_OP;

/* a window's names start with this; a surface's never do */
#define CTUI_WM_HOSTMSG_APP "app/"

/* a surface's settings, as kitten panel's */
typedef struct {
  char output[64]; /* "" the compositor's pick */
  char ns[96];
  int layer; /* 0 background, 1 bottom, 2 top, 3 overlay: layer shell's */
  int edge;  /* 0 none, 1 top, 2 bottom, 3 left, 4 right: config.h's */
  int focus; /* 0 not-allowed, 1 exclusive, 2 on-demand: layer shell's */
  int lines, columns;             /* px, or cells with *_cells; 0 not said */
  int lines_cells, columns_cells; /* said without "px": in cells */
  int margin[4];                  /* top, right, bottom, left */
  int override_excl;              /* override-exclusive-zone=yes */
  int excl;                       /* exclusive-zone (-1 unless said) */
  int pad[4]; /* padding: top, right, bottom, left, logical px */
  int alpha;  /* opacity as 0 .. 255 (255 opaque) */
  int window; /* a "window" op's: an xdg toplevel, not a layer */
  char title[256], app_id[128]; /* a window's ("" not said) */
} CTUI_WM_HOSTSET;

/* the settings as a layer surface takes them (src/wl/layer.h's values) */
typedef struct {
  unsigned anchor; /* 1 top, 2 bottom, 4 left, 8 right */
  int w, h;        /* logical px, 0 along an axis anchored at both ends */
  int margin[4];   /* top, right, bottom, left */
  int exclusive;   /* the edge it reserves, 0 none, -1 over the rest */
} CTUI_WM_HOSTLAYER;

/* the defaults a "surface" starts from: the bottom layer, on demand */
void ctui_wm_hostset_init(CTUI_WM_HOSTSET *hosts);

/* msg (`len` bytes, not NUL-terminated) split: its op, its name, and its
 * settings applied on top of `hosts` (left as it was on a refusal). 0, or -1
 * with why in err */
int ctui_wm_hostmsg_parse(const char *msg, size_t len, CTUI_WM_HOSTMSG_OP *op,
                          char name[CTUI_WM_HOSTMSG_NAME],
                          CTUI_WM_HOSTSET *hosts, char *err, size_t cap);

/* `hosts` as settings lines ("key=value\n" each) that parse back to `hosts`
 * -- the whole of it, for a host handing its surfaces to its next binary --
 * into out (cap bytes, NUL-terminated): its length, or -1 (out too small, a
 * value out of range) */
int ctui_wm_hostset_lines(const CTUI_WM_HOSTSET *hosts, char *out, size_t cap);

/* where s puts the surface, as kitty asks for it: on the background
 * layer anchored to every edge and stretched between its margins; an
 * edge zone anchored along its edge (as long as the output), reserving
 * its size unless overridden; a free one anchored top-left at its size,
 * its margins placing it, the exclusive zone as said (default -1) */
/* A size in cells is that many of the host's plus the padding, as kitty sizes
 * a panel: `cell_w` x `cell_h` device px at scale120 (120 = 1), their sum in
 * logical px rounded up -- 48 cells of 13 px at 1.5 are 416, not 48 x 9; 0: 8
 * x 16 logical px. */
void ctui_wm_hostset_layer(const CTUI_WM_HOSTSET *hosts, int cell_w, int cell_h,
                           int s120, CTUI_WM_HOSTLAYER *hostlayer);

/* "OP NAME\n" then each of settings (`count` of them) as its line into out
 * (cap bytes; settings: "key=value", ctui_wm_super_panel_settings()'s).
 * Its length, or -1 when it doesn't fit */
int ctui_wm_hostmsg_build(char *out, size_t cap, const char *op,
                          const char *name, const char *const *settings,
                          int count);

/* one message from a control socket (SOCK_SEQPACKET) into buf (cap
 * bytes) and the fd it carried into *fd (-1: none; close-on-exec): its
 * length, 0 at the peer's end, -1 on an error (EAGAIN included) or a
 * message cut short (its fd closed) */
long ctui_wm_hostmsg_recv(int sock, char *buf, size_t cap, int *fd);

/* msg (`len` bytes) to sock with fd (-1: none): 0, or -1 */
int ctui_wm_hostmsg_send(int sock, const char *msg, size_t len, int fd);

#endif
