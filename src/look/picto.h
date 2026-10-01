#ifndef CTUI_WM_PICTO_H
#define CTUI_WM_PICTO_H

#include "look/look.h"
#include "look/paint.h"

/* Pictograms: what a drawn control can't say with a number (a speaker, a
 * mic, a mouse, ...), as 16x16 (some also 24x24) masks whose pixels are the
 * look's roles (paint.h), so a palette recolours them with the controls.
 * Original art in the 95 manner, not Microsoft's bitmaps. A few follow a state:
 * the speaker's waves, the battery's charge, a cross over a muted speaker or
 * mic. Drawn through the control kind CTUI_WM_CTL_PICTO (control.h). */

typedef enum {
  CTUI_WM_PICTO_NONE,
  CTUI_WM_PICTO_SPEAKER,    /* 🔊 value of max as 0-3 waves; off: muted */
  CTUI_WM_PICTO_MIC,        /* 🎤 off: muted */
  CTUI_WM_PICTO_BATTERY,    /* 🔋 value of max as its charge */
  CTUI_WM_PICTO_BOLT,       /* ⚡ charging */
  CTUI_WM_PICTO_BLUETOOTH,  /* ᛒ off: powered off */
  CTUI_WM_PICTO_MOUSE,      /* 🖱 */
  CTUI_WM_PICTO_KEYBOARD,   /* ⌨ */
  CTUI_WM_PICTO_HEADPHONES, /* 🎧 */
  CTUI_WM_PICTO_PHONE,      /* 📱 */
  CTUI_WM_PICTO_GAMEPAD,    /* 🎮 */
  CTUI_WM_PICTO_COMPUTER,   /* 💻 */
  CTUI_WM_PICTO_PLUG,       /* 🔌 */
  CTUI_WM_PICTO_PEN,        /* ✎ */
  CTUI_WM_PICTO_TOUCHPAD,   /* ▭ */
  CTUI_WM_PICTO_CUP,        /* ☕ sleep is blocked */
  CTUI_WM_PICTO_WIRED,      /* 🖧 a wired network */
  CTUI_WM_PICTO_TRANSFER,   /* ⇅ another connection */
  CTUI_WM_PICTO_SUN,        /* ☀ a display's brightness */
  CTUI_WM_PICTO_LAMP,       /* ● a smart light, its glass in the accent (or
                             * the control's tint: its colour); off: ○ */
  CTUI_WM_PICTO_DISK,       /* 💾 a drive */
  CTUI_WM_PICTO_DISC,       /* 💿 an optical disc */
  CTUI_WM_PICTO_LOCK,       /* 🔒 secured */
  CTUI_WM_PICTO_NOTE,       /* ♪ something playing */
  CTUI_WM_PICTO_SKY,        /* ☀ ☁ 🌧 ...: value = CTUI_WM_SKY_* parts */
  CTUI_WM_PICTO_DROP,       /* 💧 humidity */
  CTUI_WM_PICTO_LOGO,       /* ctui-wm's: a terminal window, >_ (the
                             * start button); value of max (> 0): a frame
                             * of it busy, lines printed up its screen (a
                             * browser's throbber) */
  CTUI_WM_PICTO_BACK,       /* ⇦ a browser's toolbar: back */
  CTUI_WM_PICTO_FORWARD,    /* ⇨ forward */
  CTUI_WM_PICTO_RELOAD,     /* ↻ reload */
  CTUI_WM_PICTO_HOME,       /* ⌂ home */
  CTUI_WM_PICTO_STOP,       /* ⛔ stop: a sign in the accent (a button's
                             * tint makes it red) */
  CTUI_WM_PICTO_KEY,        /* 🔑 a secure page; off: broken in two (an
                             * insecure one), in colour */
  CTUI_WM_PICTO_INFO,       /* ℹ a message box's: information (its i in
                             * the accent: tint it blue) */
  CTUI_WM_PICTO_WARNING,    /* ⚠ a warning */
  CTUI_WM_PICTO_ERROR,      /* ⛔ an error (a disc in the accent: red) */
  CTUI_WM_PICTO_IMAGE,      /* 🖼 a page's picture not (yet) there: a torn
                             * sheet, a sun and a hill (its hill in the
                             * accent: tint it green) */
  CTUI_WM_PICTOS,
} CTUI_WM_PICTO;

/* the weather pictogram's parts, layered in this order: a sun or moon
 * (PEEK: a small one behind the cloud), the cloud (up high when anything
 * falls from it), a cloudlet, then what falls */
typedef enum {
  CTUI_WM_SKY_SUN = 1,
  CTUI_WM_SKY_MOON = 2, /* instead of the sun: night */
  CTUI_WM_SKY_PEEK = 4, /* the sun / moon small, top left */
  CTUI_WM_SKY_CLOUD = 8,
  CTUI_WM_SKY_CLOUDLET = 16, /* a small cloud, bottom right */
  CTUI_WM_SKY_DRIZZLE = 32,
  CTUI_WM_SKY_RAIN = 64,
  CTUI_WM_SKY_HEAVY = 128, /* more rain */
  CTUI_WM_SKY_SNOW = 256,
  CTUI_WM_SKY_BOLT = 512,
  CTUI_WM_SKY_FOG = 1024,
  CTUI_WM_SKY_ALL = 2047,
} CTUI_WM_SKY;

/* the design grid: masks are this many px square, scaled by whole
 * factors into their box. Some (the top bar's) are drawn on a bigger grid
 * too, taken where it fills more of the box: 2 cells of 14x30 hold the
 * small one once (16 px) but the big one too (24 px). */
#define CTUI_WM_PICTO_GRID 16
#define CTUI_WM_PICTO_GRID_BIG 24

/* rewrites value/max to what p draws of them (the speaker's waves 0-3 of
 * 3, the battery's lit columns, the sky's known parts of 1); 0/0 for one
 * without a state. A muted speaker shows no waves. */
void ctui_wm_picto_snap(CTUI_WM_PICTO p, int off, int *value, int *max);

/* p into the w x h box at (x, y) showing value of max (snapped or not:
 * the same pixels), in l; off: in the disabled role (a speaker or mic
 * crossed out) */
void ctui_wm_picto_paint(CTUI_WM_CANVAS *c, int x, int y, int w, int h,
                         CTUI_WM_PICTO p, int value, int max, int off,
                         const CTUI_WM_LOOK *l);

#endif
