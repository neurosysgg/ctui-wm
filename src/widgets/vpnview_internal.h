#ifndef CTUI_WM_VPNVIEW_INTERNAL_H
#define CTUI_WM_VPNVIEW_INTERNAL_H

#include "widgets/vpnview.h"

/* what vpnview.c (Mullvad, the layout, the cursor) and vpnview_wg.c (the
 * WireGuard card) share */

/* a clickable span; at: the cursor's place for it (hover) */
void ctui_wm_vpnview_hit(CTUI_WM_VPNVIEW *view, int row, int col0, int col1,
                         CTUI_WM_VPNVIEW_WHAT what, int item, int at);
/* in a look, the text a column in from the cards' edges */
int ctui_wm_vpnview_inset(const CTUI_WIDGET *self);
/* a card over cols x rows cells from (row, 0), in a look */
void ctui_wm_vpnview_card(CTUI_WIDGET *self, CTUI_WM_VPNVIEW *view, int row,
                          int rows, int cols);
/* the cursor on cols cells of row from col: the accent bar's text colour,
 * or NULL (the cells filled in sel_bg) */
const unsigned char *ctui_wm_vpnview_cursor(CTUI_WIDGET *self,
                                            CTUI_COMPOSITOR *comp,
                                            CTUI_WM_VPNVIEW *view, int row,
                                            int col, int cols);
/* text, on the cursor (sel) or as it is; the columns it took */
int ctui_wm_vpnview_put(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                        const CTUI_WM_VPNVIEW *view, int row, int col,
                        const char *text, int width, unsigned char fg, int sel,
                        const unsigned char *rgb);
/* a row's end mark (✕ ↻ ▾ ＋) ending at right */
void ctui_wm_vpnview_chip(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          const CTUI_WM_VPNVIEW *view, int row, int right,
                          CTUI_LOOK_GLYPH glyph, const char *text,
                          unsigned char fg, int sel);
/* a button ending at end, focused with sel; its columns (0: no room) */
int ctui_wm_vpnview_button(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                           CTUI_WM_VPNVIEW *view, int row, int end,
                           const char *label, int sel);

/* --- vpnview_wg.c --- */

/* the tunnels forgotten; loaded from a snapshot's "wireguard" */
void ctui_wm_vpnview_wg_clear(CTUI_WM_VPNVIEW *view);
void ctui_wm_vpnview_wg_load(CTUI_WM_VPNVIEW *view, const CTUI_JSON *wg_json);
/* how many tunnels are up (connected), on their way (connecting) */
int ctui_wm_vpnview_wg_count(const CTUI_WM_VPNVIEW *view, const char *state);
/* the card from row: its next free row */
int ctui_wm_vpnview_wg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                              CTUI_WM_VPNVIEW *view, int row, int in);
/* the cursor's stops in the card, top down, into stops; how many */
int ctui_wm_vpnview_wg_stops(const CTUI_WM_VPNVIEW *view, int *stops, int cap);
/* what (a WG_* one, with item) does, as act(): 1 a command in out, 2 the
 * view changed */
int ctui_wm_vpnview_wg_act(CTUI_WM_VPNVIEW *view, CTUI_WM_VPNVIEW_WHAT what,
                           int item, char *out, size_t cap);
/* a key while the card has it (the path field open, a deletion asked, the
 * cursor on a tunnel): as ctui_wm_vpnview_key(), -1 not the card's */
int ctui_wm_vpnview_wg_key(CTUI_WM_VPNVIEW *view,
                           const CTUI_KEYPRESS_EVENT_DATA *keypress, char *out,
                           size_t cap);
/* the line the popup's last row shows for WireGuard ("" none): its last
 * failure, else a full tunnel up inside Mullvad's */
const char *ctui_wm_vpnview_wg_note(const CTUI_WM_VPNVIEW *view, int mullvad_up,
                                    char *buf, size_t cap);

#endif
