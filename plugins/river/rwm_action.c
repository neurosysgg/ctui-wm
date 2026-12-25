/* The river window manager: key actions, Alt+Tab */

#include "rwm_internal.h"
#include "json/json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

/* --- Alt+Tab --- */

static void esc_pressed(void *ctx, struct river_xkb_binding_v1 *binding) {
  (void)binding;
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - switch: esc\n");
  ((SEAT *)ctx)->sw_end = 2;
}
static void esc_other(void *ctx, struct river_xkb_binding_v1 *binding) {
  (void)ctx, (void)binding;
}
static const struct river_xkb_binding_v1_listener SWITCH_ESC = {
    .pressed = esc_pressed,
    .released = esc_other,
    .stop_repeat = esc_other,
};

/* the terminal zone's id in the switcher's list (windows.h) */
#define TERMINAL_ID "terminal"

/* the terminal zone gets the keyboard: the supervisor does that */
static void focus_terminal(RWM *rwm) {
  ctui_wm_rwm_hub_send(rwm, "{\"cmd\":\"window\",\"action\":\"activate\","
                            "\"id\":\"" TERMINAL_ID "\"}");
}

/* an entry of a switch list: a window, or NULL for the terminal zone */
static void focus_entry(SEAT *seat, WIN *win) {
  if (win) {
    win->minimized = 0;
    win->dirty = 1;
    ctui_wm_rwm_seat_focus(seat, win);
  }

  else {
    focus_terminal(seat->rwm);
  }
}

/* {"cmd":"switcher","action",...} to the supervisor, which shows the list */
void ctui_wm_rwm_switch_send(RWM *rwm, SEAT *seat, const char *action) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"cmd\":\"switcher\",\"action\":\"%s\"", action);

  if (seat->sw_count) {
    ctui_buf_printf(&buf, ",\"sel\":%d,\"ids\":[", seat->sw_sel);
    for (int i = 0; i < seat->sw_count; i++) {
      ctui_buf_add(&buf, ",", i ? 1 : 0);
      ctui_json_quote(&buf, seat->sw[i] ? seat->sw[i]->ident : TERMINAL_ID);
    }

    OUT *out = seat->focused && seat->focused->out
                   ? seat->focused->out
                   : ctui_wm_rwm_out_at(rwm, seat->px, seat->py);
    ctui_buf_printf(&buf, "],\"output\":");
    ctui_json_quote(&buf, out ? out->name : "");
  }

  ctui_buf_add(&buf, "}", 1);
  ctui_wm_rwm_hub_send(rwm, buf.s);
  free(buf.s);
}

/* focus = the selection gets the focus (unminimized); else it's cancelled */
void ctui_wm_rwm_switch_end(SEAT *seat, int focus) {
  int picked = focus && seat->sw_sel >= 0 && seat->sw_sel < seat->sw_count;
  WIN *target = picked ? seat->sw[seat->sw_sel] : NULL;

  river_xkb_bindings_seat_v1_modifiers_watch(seat->xkb_seat, 0);
  if (seat->sw_esc) {
    river_xkb_binding_v1_destroy(seat->sw_esc);
    seat->sw_esc = NULL;
  }

  free(seat->sw);
  seat->sw = NULL;
  seat->sw_count = seat->sw_sel = seat->sw_end = seat->sw_dirty = 0;
  ctui_wm_rwm_switch_send(seat->rwm, seat, "hide");
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - switch ends on %s\n",
            target   ? target->ident
            : picked ? TERMINAL_ID
                     : "-");

  if (picked) {
    focus_entry(seat, target);
  }
}

/* a press of the switch key (dir 1, -1 for switch-prev): the first starts
 * a switch through the windows, most recent first (the stack: focusing
 * raises), selecting the one after the focused; later ones move on. It
 * ends when the key's modifiers are all released */
static void switch_key(SEAT *seat, const CTUI_WM_RWM_KEY *key, int dir) {
  RWM *rwm = seat->rwm;
  if (seat->sw_count) {
    seat->sw_sel = ((seat->sw_sel + dir) % seat->sw_count + seat->sw_count) %
                   seat->sw_count;
    ctui_wm_rwm_switch_send(rwm, seat, "select");
    return;
  }

  uint32_t mods = key->mods & ~CTUI_WM_RWM_SHIFT;
  WIN **list = calloc((size_t)rwm->win_count + 1, sizeof *list);
  int count = 0;
  int term_at = 0;

  for (int i = rwm->win_count - 1; list && i >= 0; i--) {
    WIN *win = rwm->wins[i];
    if (!win->closed && !win->is_new && !win->parent && win->ident) {
      /* the terminal goes after the windows focused since it was */
      term_at += win->focus_seq > rwm->term_seq;
      list[count++] = win;
    }
  }

  if (list && rwm->term[0]) {
    /* first while it has the keyboard, else never before the window
     * that has it (the stamps can be stale: a restarted WM) */
    term_at = rwm->term_focused ? 0 : term_at > 0 ? term_at : count > 0;
    memmove(&list[term_at + 1], &list[term_at],
            (size_t)(count - term_at) * sizeof *list);
    list[term_at] = NULL;
    count++;
  }

  if (!seat->xkb_seat || !mods || count < 2) {
    /* nothing to hold on to: straight to the next one */
    if (count >= 2) {
      focus_entry(seat, list[dir > 0 ? 1 : count - 1]);
    }

    free(list);
    return;
  }

  seat->sw = list;
  seat->sw_count = count;
  seat->sw_sel = dir > 0 ? 1 : count - 1;
  seat->sw_mods = mods;
  river_xkb_bindings_seat_v1_modifiers_watch(seat->xkb_seat, mods);
  seat->sw_esc = river_xkb_bindings_v1_get_xkb_binding(rwm->xkb, seat->obj,
                                                       XKB_KEY_Escape, mods);
  river_xkb_binding_v1_add_listener(seat->sw_esc, &SWITCH_ESC, seat);
  river_xkb_binding_v1_enable(seat->sw_esc);
  ctui_logf(E_DBG,
            "[CTUI_WM:RIVER] - switch starts, %d entries (terminal \"%s\"%s "
            "at %d)\n",
            count, rwm->term, rwm->term_focused ? ", focused," : "", term_at);
  ctui_wm_rwm_switch_send(rwm, seat, "show");
}

void ctui_wm_rwm_seat_action(SEAT *seat, const CTUI_WM_RWM_KEY *key) {
  RWM *rwm = seat->rwm;
  WIN *win = seat->focused;

  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - key: action %d%s%s on %s\n",
            (int)key->action, key->arg ? " " : "", key->arg ? key->arg : "",
            win && win->ident ? win->ident : "-");
  switch (key->action) {
  case CTUI_WM_RWM_NONE:
    break;
  case CTUI_WM_RWM_LAUNCHER:
    ctui_wm_rwm_hub_send(rwm, "{\"cmd\":\"launcher\",\"action\":\"popup\"}");
    break;
  case CTUI_WM_RWM_CLIPBOARD:
    ctui_wm_rwm_hub_send(rwm, "{\"cmd\":\"clipboard\",\"action\":\"popup\"}");
    break;
  case CTUI_WM_RWM_SPAWN:
    ctui_wm_rwm_spawn(rwm, key->arg);
    break;
  case CTUI_WM_RWM_CLOSE:
    if (win) {
      river_window_v1_close(win->obj);
    }

    break;
  case CTUI_WM_RWM_FOCUS_NEXT:
    for (int i = 0; i < rwm->win_count; i++) {
      if (ctui_wm_rwm_win_visible(rwm->wins[i]) && rwm->wins[i] != win) {
        ctui_wm_rwm_seat_focus(seat, rwm->wins[i]);
        break;
      }
    }

    break;
  case CTUI_WM_RWM_FOCUS_PREV:
    if (win) {
      ctui_wm_rwm_win_lower(rwm, win);
      seat->focused = NULL; /* focus the new top below */
    }

    break;
  case CTUI_WM_RWM_FULLSCREEN:
    if (win && win->mode == MODE_FULLSCREEN) {
      ctui_wm_rwm_win_exit_fullscreen(rwm, win);
    }

    else if (win) {
      ctui_wm_rwm_win_fullscreen(win, NULL);
    }

    break;
  case CTUI_WM_RWM_MAXIMIZE:
    if (win && win->mode == MODE_TILE) {
      ctui_wm_rwm_win_float(rwm, win);
    }

    else if (win && win->mode == MODE_FLOAT) {
      ctui_wm_rwm_win_tile(win, NULL);
    }

    break;
  case CTUI_WM_RWM_MINIMIZE:
    if (win) {
      win->minimized = 1;
      win->dirty = 1;
      seat->focused = NULL;
    }

    break;
  case CTUI_WM_RWM_ZONE:
    if (win && win->out) {
      CTUI_WM_RWM_BOX rwm_box;
      if (ctui_wm_rwm_zone_box(rwm->cfg, win->out->name, key->arg,
                               win->out->box, &rwm_box) == 0) {
        ctui_wm_rwm_win_exit_fullscreen(rwm, win);
        ctui_wm_rwm_win_tile(win, key->arg);
      }
    }

    break;
  case CTUI_WM_RWM_OUTPUT:
    if (win && win->out) {
      ctui_wm_rwm_win_to_output(rwm, win,
                                ctui_wm_rwm_next_output(rwm, win->out));
    }

    break;
  case CTUI_WM_RWM_EXIT:
    river_window_manager_v1_exit_session(rwm->wm);
    break;
  case CTUI_WM_RWM_LAYOUT:
    ctui_wm_rwm_hub_send(rwm, "{\"cmd\":\"layout\",\"action\":\"toggle\"}");
    break;
  case CTUI_WM_RWM_SCREENSHOT:
    ctui_wm_rwm_hub_send(rwm, "{\"cmd\":\"screenshot\",\"action\":\"take\"}");
    break;
  case CTUI_WM_RWM_SESSION:
  case CTUI_WM_RWM_START: {
    /* on the monitor the focus (else the pointer) is on */
    OUT *out = win && win->out ? win->out
                               : ctui_wm_rwm_out_at(rwm, seat->px, seat->py);
    CTUI_BUF buf = {0};

    ctui_buf_printf(&buf, key->action == CTUI_WM_RWM_START
                              ? "{\"cmd\":\"start\",\"output\":"
                              : "{\"cmd\":\"session\",\"action\":\"menu\","
                                "\"output\":");
    ctui_json_quote(&buf, out ? out->name : "");
    ctui_buf_add(&buf, "}", 1);
    ctui_wm_rwm_hub_send(rwm, buf.s);
    free(buf.s);
    break;
  }

  case CTUI_WM_RWM_LOCK:
    ctui_wm_rwm_hub_send(rwm, "{\"cmd\":\"session\",\"action\":\"lock\"}");
    break;
  case CTUI_WM_RWM_MEDIA: {
    CTUI_BUF buf = {0};
    ctui_buf_printf(&buf, "{\"cmd\":\"media\",\"action\":");
    ctui_json_quote(&buf, key->arg);
    ctui_buf_add(&buf, "}", 1);
    ctui_wm_rwm_hub_send(rwm, buf.s);
    free(buf.s);
    break;
  }

  case CTUI_WM_RWM_SWITCH:
  case CTUI_WM_RWM_SWITCH_PREV:
    switch_key(seat, key, key->action == CTUI_WM_RWM_SWITCH ? 1 : -1);
    break;
  case CTUI_WM_RWM_MOVE: {
    int dx = 0;
    int dy = 0;

    ctui_wm_rwm_move_dir(key->arg, &dx, &dy);
    if (rwm->term_focused || rwm->panes_focused) {
      /* the terminal has the keyboard: its panes, the supervisor's */
      CTUI_BUF buf = {0};
      ctui_buf_printf(&buf,
                      "{\"cmd\":\"tab\",\"action\":\"move-pane\","
                      "\"dir\":\"%s\"}",
                      dx < 0   ? "left"
                      : dx > 0 ? "right"
                      : dy < 0 ? "top"
                               : "bottom");
      ctui_wm_rwm_hub_send(rwm, buf.s);
      free(buf.s);
    }

    else if (win && win->out) {
      ctui_wm_rwm_win_to_output(
          rwm, win, ctui_wm_rwm_output_toward(rwm, win->out, dx, dy));
    }

    break;
  }

  case CTUI_WM_RWM_WINDOW_MENU:
    if (win && win->out) {
      /* at the pointer while it's on the window (its frame too), else
       * over the window's middle */
      int top;
      int side;
      ctui_wm_rwm_win_extents(rwm, win, &top, &side);

      CTUI_WM_RWM_BOX outer = {win->placed_x - side, win->placed_y - top,
                               win->w + 2 * side, win->h + top + side};
      int in = seat->px >= outer.x && seat->px < outer.x + outer.w &&
               seat->py >= outer.y && seat->py < outer.y + outer.h;

      ctui_wm_rwm_win_menu(rwm, win, in ? seat->px : outer.x + outer.w / 2,
                           in ? seat->py : outer.y + outer.h / 2);
    }

    break;
  }
}
