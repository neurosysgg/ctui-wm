/* screenshots (shot.h): the capture helper, the popup over the shot, and
 * the clipboard for it */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include <sys/stat.h>

/* how long a capture may take before another key press starts over (the
 * user may sit in slurp's selection for a while) */
#define SHOT_BUSY_MS 120000
/* the popup's least size, logical px: room for its toolbar */
#define SHOT_MIN_W 520
#define SHOT_MIN_H 48
/* a PNG bigger than this isn't put on the clipboard */
#define SHOT_MAX_BYTES (64u << 20)

static void take(SUPER *super) {
  long now = ctui_wm_super_now_ms();
  if (now < super->shot_busy_until) {
    return; /* selecting already */
  }

  /* one shot at a time: an open popup goes */
  ctui_wm_hub_broadcast(super->hub, "shot", "{\"shot_close\":true}");
  const char *argv[] = {super->self_exe, "shot-capture", "-c",
                        super->config_path, NULL};

  if (ctui_wm_super_spawn_detached(argv) > 0) {
    super->shot_busy_until = now + SHOT_BUSY_MS;
  }
}

/* the popup, exactly over the area (grown to fit its toolbar if the area
 * is smaller) */
static void show(SUPER *super, const CTUI_JSON *msg) {
  const char *file = ctui_json_str(ctui_json_get(msg, "file"), "");
  const char *output = ctui_json_str(ctui_json_get(msg, "output"), "");
  int x = ctui_json_int(ctui_json_get(msg, "x"), 0);
  int y = ctui_json_int(ctui_json_get(msg, "y"), 0);
  int w = ctui_json_int(ctui_json_get(msg, "w"), 0);
  int h = ctui_json_int(ctui_json_get(msg, "h"), 0);
  /* the popup may go to an output without zones of its own (hosted by
   * another screen's kitty), but only to one that's there */
  int known = 0;

  for (int k = 0; k < super->known_count; k++) {
    known = known || strcmp(super->known[k].name, output) == 0;
  }

  /* on the screen's ctui-host when it has one (drawn see-through there,
   * notes/kittyless.md z6b), else a kitty's */
  const CHILD *host = known ? ctui_wm_super_overlay_host(super, output) : NULL;
  if (!*file || !host) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - screenshot: nowhere to show %s\n",
              file);
    return;
  }

  w = w < SHOT_MIN_W ? SHOT_MIN_W : w;
  h = h < SHOT_MIN_H ? SHOT_MIN_H : h;
  char out[80];
  char left[32];
  char top[32];
  char cols[32];
  char lines[32];

  snprintf(out, sizeof out, "output-name=%s", output);
  snprintf(left, sizeof left, "margin-left=%d", x);
  snprintf(top, sizeof top, "margin-top=%d", y);
  snprintf(cols, sizeof cols, "columns=%dpx", w);
  snprintf(lines, sizeof lines, "lines=%dpx", h);
  const char *panel[] = {"edge=none",
                         "layer=overlay",
                         "focus-policy=on-demand",
                         out,
                         left,
                         top,
                         cols,
                         lines,
                         NULL,
                         NULL};

  /* clear from its first frame on the host (in a kitty the popup makes
   * its window so itself; kitten panel has no such setting) */
  if (host->host >= 0 && super->hosts[host->host].ctui) {
    panel[8] = "opacity=0";
  }

  ctui_wm_super_overlay_launch_target(super, host, "shot-popup", file, "dialog",
                                      panel);
}

/* the PNG at file becomes the clipboard (we serve it) */
static void copy(SUPER *super, const char *file) {
  if (!super->clip_on) {
    ctui_log(E_WRN, "[CTUI_WM:SUPER] - screenshot: no \"clipboard\" in the "
                    "config, nothing to copy with\n");
    return;
  }

  FILE *stream = fopen(file, "rb");
  struct stat file_info;

  if (!stream || fstat(fileno(stream), &file_info) != 0 ||
      file_info.st_size <= 0 ||
      (unsigned long long)file_info.st_size > SHOT_MAX_BYTES) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - screenshot: can't copy %s\n", file);
    if (stream) {
      fclose(stream);
    }

    return;
  }

  char *data = malloc((size_t)file_info.st_size);
  size_t got = fread(data, 1, (size_t)file_info.st_size, stream);

  fclose(stream);
  ctui_wm_wlclip_set_data(&super->wlclip, data, got, "image/png");
  free(data);
  ctui_logf(E_INF,
            "[CTUI_WM:SUPER] - screenshot: %zu bytes on the "
            "clipboard @ tick %d\n",
            got, ctui_tick_advance());
}

void ctui_wm_super_shot_command(SUPER *super, int client,
                                const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");

  if (strcmp(action, "take") == 0) {
    take(super);
  }

  else if (strcmp(action, "captured") == 0) {
    super->shot_busy_until = 0;
    show(super, msg);
  }

  else if (strcmp(action, "failed") == 0) {
    super->shot_busy_until = 0; /* cancelled, or no capture */
  }

  else if (strcmp(action, "copy") == 0) {
    copy(super, ctui_json_str(ctui_json_get(msg, "file"), ""));
  }
}
