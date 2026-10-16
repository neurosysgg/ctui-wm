/* tools/vkbd: keys in a headless or nested compositor, for testing what
 * only a key reaches (a WM's bindings): `vkbd ARG...`, each ARG
 *   super+shift+Left   a chord: its modifiers down, the key pressed and
 *                      released, the modifiers up (xkb keysym names)
 *   hold:alt           modifiers down until the end (or "--")
 *   down:s, up:s       a key pressed, let go (a held note: down:a
 *                      sleep:800 up:a)
 *   sleep:MS           a pause
 *   -- CMD...          runs CMD with what's held down, then lets go
 *                      (`vkbd hold:super -- vptr ...`: a Super+drag)
 * A virtual keyboard of its own (zwp_virtual_keyboard_v1: wlroots
 * compositors), with the "us" layout. */
#define _GNU_SOURCE

#include "virtual-keyboard-unstable-v1-client-protocol.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

static struct wl_seat *seat;
static struct zwp_virtual_keyboard_manager_v1 *mgr;
static void reg(void *d, struct wl_registry *r, uint32_t name,
                const char *iface, uint32_t v) {
  (void)d;
  (void)v;
  if (!strcmp(iface, wl_seat_interface.name))
    seat = wl_registry_bind(r, name, &wl_seat_interface, 1);
  if (!strcmp(iface, zwp_virtual_keyboard_manager_v1_interface.name))
    mgr = wl_registry_bind(r, name, &zwp_virtual_keyboard_manager_v1_interface,
                           1);
}
static void unreg(void *d, struct wl_registry *r, uint32_t n) {
  (void)d;
  (void)r;
  (void)n;
}
static const struct wl_registry_listener RL = {reg, unreg};

static struct wl_display *dpy;
static struct zwp_virtual_keyboard_v1 *kb;
static struct xkb_keymap *keymap;
static struct xkb_state *state;

static uint32_t now(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}
static void nap(int ms) {
  struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
  nanosleep(&ts, NULL);
}

/* the keycode (xkb's) whose first level is sym, 0 if none */
static xkb_keycode_t code_of(xkb_keysym_t sym) {
  for (xkb_keycode_t k = xkb_keymap_min_keycode(keymap);
       k <= xkb_keymap_max_keycode(keymap); k++) {
    const xkb_keysym_t *syms;
    int n = xkb_keymap_key_get_syms_by_level(keymap, k, 0, 0, &syms);
    for (int i = 0; i < n; i++) {
      if (syms[i] == sym) {
        return k;
      }
    }
  }
  return 0;
}

/* the key pressed (down) or released, the modifiers it changes after */
static void key(xkb_keycode_t code, int down) {
  zwp_virtual_keyboard_v1_key(kb, now(), code - 8,
                              down ? WL_KEYBOARD_KEY_STATE_PRESSED
                                   : WL_KEYBOARD_KEY_STATE_RELEASED);
  xkb_state_update_key(state, code, down ? XKB_KEY_DOWN : XKB_KEY_UP);
  zwp_virtual_keyboard_v1_modifiers(
      kb, xkb_state_serialize_mods(state, XKB_STATE_MODS_DEPRESSED),
      xkb_state_serialize_mods(state, XKB_STATE_MODS_LATCHED),
      xkb_state_serialize_mods(state, XKB_STATE_MODS_LOCKED),
      xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE));
  wl_display_roundtrip(dpy);
  nap(30);
}

/* a modifier's name as a key */
static xkb_keycode_t mod_code(const char *name, size_t n) {
  static const struct {
    const char *name;
    xkb_keysym_t sym;
  } MODS[] = {{"super", XKB_KEY_Super_L},
              {"alt", XKB_KEY_Alt_L},
              {"shift", XKB_KEY_Shift_L},
              {"ctrl", XKB_KEY_Control_L},
              {"control", XKB_KEY_Control_L}};
  for (size_t i = 0; i < sizeof MODS / sizeof *MODS; i++) {
    if (strlen(MODS[i].name) == n && !strncmp(MODS[i].name, name, n)) {
      return code_of(MODS[i].sym);
    }
  }
  return 0;
}

#define MAX_HELD 8

/* "mod+mod+Key": the modifiers into mods (n of them), the key's code into
 * *code (0 for none: "hold:alt"); -1 if a name isn't known */
static int parse(const char *spec, xkb_keycode_t *mods, int *n,
                 xkb_keycode_t *code, int want_key) {
  *n = 0;
  *code = 0;
  for (const char *p = spec; *p;) {
    size_t len = strcspn(p, "+");
    if (!len) { /* "ctrl++": the plus key */
      len = 1;
    }
    int last = p[len] == '\0';
    if (last && want_key) {
      char name[64];
      snprintf(name, sizeof name, "%.*s", (int)len, p);
      xkb_keysym_t sym = xkb_keysym_from_name(name, XKB_KEYSYM_NO_FLAGS);
      if (sym == XKB_KEY_NoSymbol) {
        sym = xkb_keysym_from_name(name, XKB_KEYSYM_CASE_INSENSITIVE);
      }
      *code = sym == XKB_KEY_NoSymbol ? 0 : code_of(sym);
      if (!*code) {
        fprintf(stderr, "vkbd: no key \"%s\"\n", name);
        return -1;
      }
    } else {
      xkb_keycode_t m = mod_code(p, len);
      if (!m || *n == MAX_HELD) {
        fprintf(stderr, "vkbd: no modifier \"%.*s\"\n", (int)len, p);
        return -1;
      }
      mods[(*n)++] = m;
    }
    p += len + (p[len] == '+');
  }
  return 0;
}

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr,
            "usage: vkbd [CHORD | hold:MODS | down:KEY | up:KEY | sleep:MS]... "
            "[-- CMD...]\n");
    return 2;
  }
  dpy = wl_display_connect(NULL);
  if (!dpy) {
    fprintf(stderr, "no display\n");
    return 1;
  }
  struct wl_registry *r = wl_display_get_registry(dpy);
  wl_registry_add_listener(r, &RL, NULL);
  wl_display_roundtrip(dpy);
  if (!mgr || !seat) {
    fprintf(stderr, "no virtual keyboard manager\n");
    return 1;
  }
  struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
  struct xkb_rule_names names = {.rules = "evdev", .layout = "us"};
  keymap = xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
  if (!keymap) {
    fprintf(stderr, "vkbd: no keymap\n");
    return 1;
  }
  state = xkb_state_new(keymap);
  char *text = xkb_keymap_get_as_string(keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
  size_t size = strlen(text) + 1;
  int fd = memfd_create("vkbd-keymap", MFD_CLOEXEC);
  if (fd < 0 || write(fd, text, size) != (ssize_t)size) {
    fprintf(stderr, "vkbd: can't hand over the keymap\n");
    return 1;
  }
  kb = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(mgr, seat);
  zwp_virtual_keyboard_v1_keymap(kb, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd,
                                 (uint32_t)size);
  wl_display_roundtrip(dpy);
  nap(100);

  xkb_keycode_t held[MAX_HELD];
  int nheld = 0, rc = 0;
  for (int i = 1; i < argc && rc == 0; i++) {
    xkb_keycode_t mods[MAX_HELD], code;
    int n;
    if (!strcmp(argv[i], "--")) {
      fflush(NULL);
      pid_t pid = fork();
      if (pid == 0) {
        execvp(argv[i + 1], argv + i + 1);
        _exit(127);
      }
      int status = 0;
      waitpid(pid, &status, 0);
      rc = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
      break;
    } else if (!strncmp(argv[i], "sleep:", 6)) {
      nap(atoi(argv[i] + 6));
    } else if (!strncmp(argv[i], "down:", 5) || !strncmp(argv[i], "up:", 3)) {
      int down = argv[i][0] == 'd';
      if (parse(argv[i] + (down ? 5 : 3), mods, &n, &code, 1) != 0 || n) {
        rc = 2;
        break;
      }
      key(code, down);
    } else if (!strncmp(argv[i], "hold:", 5)) {
      if (parse(argv[i] + 5, mods, &n, &code, 0) != 0) {
        rc = 2;
        break;
      }
      for (int k = 0; k < n && nheld < MAX_HELD; k++) {
        key(mods[k], 1);
        held[nheld++] = mods[k];
      }
    } else {
      if (parse(argv[i], mods, &n, &code, 1) != 0) {
        rc = 2;
        break;
      }
      for (int k = 0; k < n; k++) {
        key(mods[k], 1);
      }
      key(code, 1);
      key(code, 0);
      for (int k = n - 1; k >= 0; k--) {
        key(mods[k], 0);
      }
    }
  }
  while (nheld > 0) {
    key(held[--nheld], 0);
  }
  nap(100);
  wl_display_roundtrip(dpy);
  zwp_virtual_keyboard_v1_destroy(kb);
  wl_display_disconnect(dpy);
  free(text);
  return rc;
}
