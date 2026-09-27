/* ctui-settings' dialog, and the boxes over a page: a form in a box (a
 * rule, a zone's settings) (settings_internal.h) */
#define _GNU_SOURCE /* PATH_MAX (appshell.h) */

#include "settings_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

/* --- the dialog --- */

/* the dialog: one question at a time; done(pick) gets the button picked,
 * -1 for Esc */
CTUI_DIALOG g_dlg;
char g_dlg_text[1024];
void (*g_dlg_done)(int pick);

/* opens the dialog; buttons NULL-terminated, focus the one Enter picks */
void ctui_wm_settings_dialog_open(const char *title, void (*done)(int),
                                  int focus, ...) {
  g_dlg.title = title;
  g_dlg.text = g_dlg_text;
  g_dlg.entry = NULL;
  g_dlg.progress = -1;
  g_dlg.style = &g_sh.style;
  g_dlg.button_count = 0;
  va_list ap;
  va_start(ap, focus);
  const char *b;
  while ((b = va_arg(ap, const char *)) &&
         g_dlg.button_count < CTUI_DIALOG_MAX_BUTTONS) {
    g_dlg.buttons[g_dlg.button_count++] = b;
  }
  va_end(ap);
  g_dlg.focus = focus;
  g_dlg.open = 1;
  g_dlg_done = done;
}

void ctui_wm_settings_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (g_dlg.open) {
    ctui_dialog_render(self, comp);
  }
}

void ctui_wm_settings_dlg_result(int what) {
  if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
    void (*done)(int) = g_dlg_done;
    g_dlg_done = NULL;
    if (done) {
      done(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
  }
}

/* turning a section off takes what's in it along: asked first when
 * there's something */
static struct {
  PAGE *page;
  int row;
} g_off;

static void section_off_done(int pick) {
  if (pick == 0) {
    g_off.page->rows[g_off.row].value = 0;
    ctui_wm_settings_changed(g_off.page, g_off.row);
  }
}

/* 1 if row i of p (a SECTION just switched off) waits for the question */
int ctui_wm_settings_section_off_ask(PAGE *p, int i) {
  const CTUI_WM_SETTING *s = &p->def->settings[i];
  char err[256];
  char *text = ctui_wm_jsonedit_load(g_sh.config, err, sizeof err);
  CTUI_WM_JSON *doc = text ? ctui_wm_json_parse(text, NULL, 0) : NULL;
  int n = ctui_wm_settings_members(doc, s);
  ctui_wm_json_free(doc);
  free(text);
  if (n == 0) {
    return 0;
  }
  p->rows[i].value = 1; /* until the answer */
  g_off.page = p;
  g_off.row = i;
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "\"%s\" has %d setting%s in the config; turning it off takes "
           "%s out with it (config.json.bak keeps the file as it was, until "
           "the next save).",
           s->path[0], n, n == 1 ? "" : "s", n == 1 ? "it" : "them");
  ctui_wm_settings_dialog_open("Turn it off?", section_off_done, 1, "Turn off",
                               "Keep it", DLG_END);
  return 1;
}

/* --- a box over the page (the picker, the rule editor) --- */

void ctui_wm_settings_draw_box(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int x,
                               int y, int w, int h, const char *title) {
  const CTUI_STYLE *st = &g_sh.style;
  for (int r = 0; r < h; r++) {
    for (int c = 0; c < w; c++) {
      int top = r == 0, bot = r == h - 1, lft = c == 0, rgt = c == w - 1;
      uint32_t ch = top && lft   ? 0x256d /* ╭ */
                    : top && rgt ? 0x256e
                    : bot && lft ? 0x2570
                    : bot && rgt ? 0x256f
                    : top || bot ? 0x2500
                    : lft || rgt ? 0x2502
                                 : ' ';
      ctui_widget_putc(self, comp, y + r, x + c, ch, st->title_fg, st->bg);
    }
  }
  ctui_widget_puts_cut(self, comp, y, x + 2, title, w - 4, st->title_fg,
                       st->bg);
}

/* the dialog's entry, for a question that takes a text */
char g_dlg_buf[256];
CTUI_ENTRY g_dlg_entry;

/* --- a form in a box over the page (a rule, a zone's settings) --- */

BOX g_box;
CTUI_WIDGET g_box_w, g_box_form_w;

void ctui_wm_settings_box_open(const char *title, CTUI_FORM_ROW *rows,
                               int count, int save_row, void (*save)(void),
                               void (*hints)(void)) {
  g_box.title = title;
  g_box.form = (CTUI_FORM){.rows = rows, .count = count, .drag = -1,
                           .style = &g_sh.style};
  g_box.save_row = save_row;
  g_box.save = save;
  g_box.hints = hints;
  ctui_form_focus(&g_box.form, 0);
  g_box.open = 1;
}

static void box_result(int what) {
  if (what == CTUI_FORM_PRESSED) {
    if (g_box.form.focus == g_box.save_row + 1) {
      g_box.open = 0;
    } else {
      g_box.save();
    }
  }
  if (g_box.open && g_box.hints) {
    g_box.hints();
  }
}

int ctui_wm_settings_box_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC) {
    g_box.open = 0;
    return 1;
  }
  box_result(ctui_form_key(&g_box.form, kp));
  return 1;
}

int ctui_wm_settings_box_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  int inside = m->col >= g_box.x && m->col < g_box.x + g_box.w &&
               m->row >= g_box.y && m->row < g_box.y + g_box.h;
  if (inside) { /* a click beside it doesn't lose the edits */
    box_result(ctui_form_mouse(&g_box.form, &g_box_form_w, m));
  }
  return 1;
}

void ctui_wm_settings_box_form_layout(CTUI_WIDGET *self,
                                      CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_box.x + 2;
  self->y = g_box.y + 2;
  self->w = g_box.w - 4;
  self->h = g_box.h - 3;
}

void ctui_wm_settings_box_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (!g_box.open) {
    return;
  }
  g_box.w = self->w - 8 > 72 ? 72 : self->w - 8;
  g_box.h = g_box.form.count + 4;
  g_box.x = (self->w - g_box.w) / 2;
  g_box.y = self->h > g_box.h + 4 ? 3 : 0;
  if (g_box.w < 30 || g_box.h > self->h) {
    return;
  }
  if (g_box.hints) {
    g_box.hints();
  }
  ctui_wm_settings_draw_box(self, comp, g_box.x, g_box.y, g_box.w, g_box.h,
                            g_box.title);
  ctui_widget_puts_cut(self, comp, g_box.y + g_box.h - 1, g_box.x + 2,
                       " enter on save · esc: cancel ", g_box.w - 4,
                       g_sh.style.dim_fg, g_sh.style.bg);
  ctui_widget_init(&g_box_form_w, comp);
  ctui_widget_dispatch_render(&g_box_form_w, comp);
}
