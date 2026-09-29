/* The river window manager: key actions, Alt+Tab */

#include "base/json.h"
#include "rwm_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

/* --- Alt+Tab --- */

static void esc_pressed(void *d, struct river_xkb_binding_v1 *o) {
  (void)o;
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - switch: esc\n");
  ((SEAT *)d)->sw_end = 2;
}
static void esc_other(void *d, struct river_xkb_binding_v1 *o) {
  (void)d, (void)o;
}
static const struct river_xkb_binding_v1_listener SWITCH_ESC = {
    .pressed = esc_pressed,
    .released = esc_other,
    .stop_repeat = esc_other,
};

/* the terminal zone's id in the switcher's list (windows.h) */
#define TERMINAL_ID "terminal"

/* the terminal zone gets the keyboard: the supervisor does that */
static void focus_terminal(RWM *r) {
  ctui_wm_rwm_hub_send(r, "{\"cmd\":\"window\",\"action\":\"activate\","
                          "\"id\":\"" TERMINAL_ID "\"}");
}

/* an entry of a switch list: a window, or NULL for the terminal zone */
static void focus_entry(SEAT *s, WIN *w) {
  if (w) {
    w->minimized = 0;
    w->dirty = 1;
    ctui_wm_rwm_seat_focus(s, w);
  } else {
    focus_terminal(s->rwm);
  }
}

/* {"cmd":"switcher","action",...} to the supervisor, which shows the list */
void ctui_wm_rwm_switch_send(RWM *r, SEAT *s, const char *action) {
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "{\"cmd\":\"switcher\",\"action\":\"%s\"", action);
  if (s->sw_count) {
    ctui_wm_buf_printf(&b, ",\"sel\":%d,\"ids\":[", s->sw_sel);
    for (int i = 0; i < s->sw_count; i++) {
      ctui_wm_buf_add(&b, ",", i ? 1 : 0);
      ctui_wm_json_quote(&b, s->sw[i] ? s->sw[i]->ident : TERMINAL_ID);
    }
    OUT *out = s->focused && s->focused->out
                   ? s->focused->out
                   : ctui_wm_rwm_out_at(r, s->px, s->py);
    ctui_wm_buf_printf(&b, "],\"output\":");
    ctui_wm_json_quote(&b, out ? out->name : "");
  }
  ctui_wm_buf_add(&b, "}", 1);
  ctui_wm_rwm_hub_send(r, b.s);
  free(b.s);
}

/* focus = the selection gets the focus (unminimized); else it's cancelled */
void ctui_wm_rwm_switch_end(SEAT *s, int focus) {
  int picked = focus && s->sw_sel >= 0 && s->sw_sel < s->sw_count;
  WIN *target = picked ? s->sw[s->sw_sel] : NULL;
  river_xkb_bindings_seat_v1_modifiers_watch(s->xkb_seat, 0);
  if (s->sw_esc) {
    river_xkb_binding_v1_destroy(s->sw_esc);
    s->sw_esc = NULL;
  }
  free(s->sw);
  s->sw = NULL;
  s->sw_count = s->sw_sel = s->sw_end = s->sw_dirty = 0;
  ctui_wm_rwm_switch_send(s->rwm, s, "hide");
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - switch ends on %s\n",
            target   ? target->ident
            : picked ? TERMINAL_ID
                     : "-");
  if (picked) {
    focus_entry(s, target);
  }
}

/* a press of the switch key (dir 1, -1 for switch-prev): the first starts
 * a switch through the windows, most recent first (the stack: focusing
 * raises), selecting the one after the focused; later ones move on. It
 * ends when the key's modifiers are all released */
static void switch_key(SEAT *s, const CTUI_WM_RWM_KEY *k, int dir) {
  RWM *r = s->rwm;
  if (s->sw_count) {
    s->sw_sel = ((s->sw_sel + dir) % s->sw_count + s->sw_count) % s->sw_count;
    ctui_wm_rwm_switch_send(r, s, "select");
    return;
  }
  uint32_t mods = k->mods & ~CTUI_WM_RWM_SHIFT;
  WIN **list = calloc((size_t)r->win_count + 1, sizeof *list);
  int n = 0, term_at = 0;
  for (int i = r->win_count - 1; list && i >= 0; i--) {
    WIN *w = r->wins[i];
    if (!w->closed && !w->is_new && !w->parent && w->ident) {
      /* the terminal goes after the windows focused since it was */
      term_at += w->focus_seq > r->term_seq;
      list[n++] = w;
    }
  }
  if (list && r->term[0]) {
    /* first while it has the keyboard, else never before the window
     * that has it (the stamps can be stale: a restarted WM) */
    term_at = r->term_focused ? 0 : term_at > 0 ? term_at : n > 0;
    memmove(&list[term_at + 1], &list[term_at],
            (size_t)(n - term_at) * sizeof *list);
    list[term_at] = NULL;
    n++;
  }
  if (!s->xkb_seat || !mods || n < 2) {
    /* nothing to hold on to: straight to the next one */
    if (n >= 2) {
      focus_entry(s, list[dir > 0 ? 1 : n - 1]);
    }
    free(list);
    return;
  }
  s->sw = list;
  s->sw_count = n;
  s->sw_sel = dir > 0 ? 1 : n - 1;
  s->sw_mods = mods;
  river_xkb_bindings_seat_v1_modifiers_watch(s->xkb_seat, mods);
  s->sw_esc = river_xkb_bindings_v1_get_xkb_binding(r->xkb, s->obj,
                                                    XKB_KEY_Escape, mods);
  river_xkb_binding_v1_add_listener(s->sw_esc, &SWITCH_ESC, s);
  river_xkb_binding_v1_enable(s->sw_esc);
  ctui_logf(E_DBG,
            "[CTUI_WM:RIVER] - switch starts, %d entries (terminal \"%s\"%s "
            "at %d)\n",
            n, r->term, r->term_focused ? ", focused," : "", term_at);
  ctui_wm_rwm_switch_send(r, s, "show");
}

void ctui_wm_rwm_seat_action(SEAT *s, const CTUI_WM_RWM_KEY *k) {
  RWM *r = s->rwm;
  WIN *f = s->focused;
  ctui_logf(E_DBG, "[CTUI_WM:RIVER] - key: action %d%s%s on %s\n",
            (int)k->action, k->arg ? " " : "", k->arg ? k->arg : "",
            f && f->ident ? f->ident : "-");
  switch (k->action) {
  case CTUI_WM_RWM_NONE:
    break;
  case CTUI_WM_RWM_LAUNCHER:
    ctui_wm_rwm_hub_send(r, "{\"cmd\":\"launcher\",\"action\":\"popup\"}");
    break;
  case CTUI_WM_RWM_CLIPBOARD:
    ctui_wm_rwm_hub_send(r, "{\"cmd\":\"clipboard\",\"action\":\"popup\"}");
    break;
  case CTUI_WM_RWM_SPAWN:
    ctui_wm_rwm_spawn(r, k->arg);
    break;
  case CTUI_WM_RWM_CLOSE:
    if (f) {
      river_window_v1_close(f->obj);
    }
    break;
  case CTUI_WM_RWM_FOCUS_NEXT:
    for (int i = 0; i < r->win_count; i++) {
      if (ctui_wm_rwm_win_visible(r->wins[i]) && r->wins[i] != f) {
        ctui_wm_rwm_seat_focus(s, r->wins[i]);
        break;
      }
    }
    break;
  case CTUI_WM_RWM_FOCUS_PREV:
    if (f) {
      ctui_wm_rwm_win_lower(r, f);
      s->focused = NULL; /* focus the new top below */
    }
    break;
  case CTUI_WM_RWM_FULLSCREEN:
    if (f && f->mode == MODE_FULLSCREEN) {
      ctui_wm_rwm_win_exit_fullscreen(r, f);
    } else if (f) {
      ctui_wm_rwm_win_fullscreen(f, NULL);
    }
    break;
  case CTUI_WM_RWM_MAXIMIZE:
    if (f && f->mode == MODE_TILE) {
      ctui_wm_rwm_win_float(r, f);
    } else if (f && f->mode == MODE_FLOAT) {
      ctui_wm_rwm_win_tile(f, NULL);
    }
    break;
  case CTUI_WM_RWM_MINIMIZE:
    if (f) {
      f->minimized = 1;
      f->dirty = 1;
      s->focused = NULL;
    }
    break;
  case CTUI_WM_RWM_ZONE:
    if (f && f->out) {
      CTUI_WM_RWM_BOX b;
      if (ctui_wm_rwm_zone_box(r->cfg, f->out->name, k->arg, f->out->box, &b) ==
          0) {
        ctui_wm_rwm_win_exit_fullscreen(r, f);
        ctui_wm_rwm_win_tile(f, k->arg);
      }
    }
    break;
  case CTUI_WM_RWM_OUTPUT:
    if (f && f->out) {
      ctui_wm_rwm_win_to_output(r, f, ctui_wm_rwm_next_output(r, f->out));
    }
    break;
  case CTUI_WM_RWM_EXIT:
    river_window_manager_v1_exit_session(r->wm);
    break;
  case CTUI_WM_RWM_LAYOUT:
    ctui_wm_rwm_hub_send(r, "{\"cmd\":\"layout\",\"action\":\"toggle\"}");
    break;
  case CTUI_WM_RWM_SCREENSHOT:
    ctui_wm_rwm_hub_send(r, "{\"cmd\":\"screenshot\",\"action\":\"take\"}");
    break;
  case CTUI_WM_RWM_SESSION:
  case CTUI_WM_RWM_START: {
    /* on the monitor the focus (else the pointer) is on */
    OUT *out = f && f->out ? f->out : ctui_wm_rwm_out_at(r, s->px, s->py);
    CTUI_WM_BUF b = {0};
    ctui_wm_buf_printf(&b, k->action == CTUI_WM_RWM_START
                               ? "{\"cmd\":\"start\",\"output\":"
                               : "{\"cmd\":\"session\",\"action\":\"menu\","
                                 "\"output\":");
    ctui_wm_json_quote(&b, out ? out->name : "");
    ctui_wm_buf_add(&b, "}", 1);
    ctui_wm_rwm_hub_send(r, b.s);
    free(b.s);
    break;
  }
  case CTUI_WM_RWM_LOCK:
    ctui_wm_rwm_hub_send(r, "{\"cmd\":\"session\",\"action\":\"lock\"}");
    break;
  case CTUI_WM_RWM_MEDIA: {
    CTUI_WM_BUF b = {0};
    ctui_wm_buf_printf(&b, "{\"cmd\":\"media\",\"action\":");
    ctui_wm_json_quote(&b, k->arg);
    ctui_wm_buf_add(&b, "}", 1);
    ctui_wm_rwm_hub_send(r, b.s);
    free(b.s);
    break;
  }
  case CTUI_WM_RWM_SWITCH:
  case CTUI_WM_RWM_SWITCH_PREV:
    switch_key(s, k, k->action == CTUI_WM_RWM_SWITCH ? 1 : -1);
    break;
  case CTUI_WM_RWM_MOVE: {
    int dx = 0, dy = 0;
    ctui_wm_rwm_move_dir(k->arg, &dx, &dy);
    if (r->term_focused) {
      /* the terminal has the keyboard: its panes, the supervisor's */
      CTUI_WM_BUF b = {0};
      ctui_wm_buf_printf(&b,
                         "{\"cmd\":\"tab\",\"action\":\"move-pane\","
                         "\"dir\":\"%s\"}",
                         dx < 0   ? "left"
                         : dx > 0 ? "right"
                         : dy < 0 ? "top"
                                  : "bottom");
      ctui_wm_rwm_hub_send(r, b.s);
      free(b.s);
    } else if (f && f->out) {
      ctui_wm_rwm_win_to_output(r, f,
                                ctui_wm_rwm_output_toward(r, f->out, dx, dy));
    }
    break;
  }
  case CTUI_WM_RWM_WINDOW_MENU:
    if (f && f->out) {
      /* at the pointer while it's on the window (its frame too), else
       * over the window's middle */
      int top, side;
      ctui_wm_rwm_win_extents(r, f, &top, &side);
      CTUI_WM_RWM_BOX b = {f->placed_x - side, f->placed_y - top,
                           f->w + 2 * side, f->h + top + side};
      int in = s->px >= b.x && s->px < b.x + b.w && s->py >= b.y &&
               s->py < b.y + b.h;
      ctui_wm_rwm_win_menu(r, f, in ? s->px : b.x + b.w / 2,
                           in ? s->py : b.y + b.h / 2);
    }
    break;
  }
}
