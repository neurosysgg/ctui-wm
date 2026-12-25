/* the small readers: text art (chafa, colorscripts), kitty's tab-group
 * user var and colours, river's key and action specs, window memory,
 * timedatectl, wpctl, ddcutil, the launcher's escapes, mullvad's status
 * lines and relay text, polkit's escapes. The
 * first byte picks one; parts after it are its strings. */
#include "fuzz.h"

#include "agents/pkagent.h"
#include "launcher/launcher.h"
#include "memory.h"
#include "mux.h"
#include "raster.h"
#include "rules.h"
#include "services/brightness.h"
#include "services/volume.h"
#include "services/vpn.h"
#include "settings/system.h"
#include "widgets/art.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size < 1) {
    return 0;
  }

  char *part[5];
  fuzz_split(data + 1, size - 1, part, 5);
  const char *text = part[0];

  switch (data[0] % 11) {
  case 0: {
    CTUI_WM_ART art = {.fg = CTUI_COLOR_DEFAULT, .bg = CTUI_COLOR_DEFAULT};
    ctui_wm_art_parse(&art, text);
    free(art.cells);
    break;
  }

  case 1: {
    CTUI_WM_MUX_GROUP *group = NULL;
    int depth = ctui_wm_mux_groups_parse(text, &group);
    char *back = ctui_wm_mux_groups_format(group, depth);
    CTUI_WM_MUX_GROUP *second_groups = NULL;
    int depth2 = ctui_wm_mux_groups_parse(back, &second_groups);

    FUZZ_CHECK(depth2 == depth, "groups var %s -> %s: depth %d -> %d", text,
               back, depth, depth2);
    ctui_wm_mux_groups_free(second_groups, depth2);
    free(back);
    ctui_wm_mux_groups_free(group, depth);
    break;
  }

  case 2: {
    CTUI_WM_PALETTE palette;
    ctui_wm_palette_default(&palette);
    ctui_wm_palette_parse(&palette, text);
    break;
  }

  case 3: {
    CTUI_WM_RWM_KEY key = {0};
    ctui_wm_rwm_key_parse(text, &key);
    ctui_wm_rwm_action_parse(part[1], &key);
    break;
  }

  case 4: {
    CTUI_WM_RWM_MEMORY memory = {0};
    ctui_wm_rwm_mem_parse(text, part[1], &memory);
    char *json = ctui_wm_rwm_mem_json(&memory);

    free(json);
    ctui_wm_rwm_mem_clear(&memory);
    break;
  }

  case 5: {
    CTUI_WM_TIMEINFO timeinfo;
    ctui_wm_time_parse(text, &timeinfo);
    break;
  }

  case 6: {
    CTUI_WM_VOLUME volume;
    ctui_wm_volume_init(&volume);
    ctui_wm_volume_parse(&volume, text, part[1], part[2], part[3]);
    CTUI_BUF buf = {0};

    ctui_wm_volume_json(&volume, &buf);
    free(buf.s);
    ctui_wm_volume_free(&volume);
    break;
  }

  case 7: {
    CTUI_WM_BRIGHTNESS brightness;
    ctui_wm_brightness_init(&brightness);
    ctui_wm_brightness_parse_detect(&brightness, text);
    CTUI_WM_DISPLAY display = {0};
    ctui_wm_brightness_parse_vcp(&display, part[1]);
    CTUI_BUF buf = {0};

    ctui_wm_brightness_json(&brightness, &buf);
    free(buf.s);
    ctui_wm_brightness_free(&brightness);
    break;
  }

  case 8: {
    char out[256];
    ctui_wm_launcher_unescape(text, out, sizeof out);
    ctui_wm_launcher_unescape(text, out, 3);
    break;
  }

  case 9: {
    /* status lines (one per line of the first part), then relay text */
    CTUI_WM_VPN vpn;
    ctui_wm_vpn_init(&vpn);

    for (char *line = part[0], *newline; line;
         line = newline ? newline + 1 : NULL) {
      newline = strchr(line, '\n');
      if (newline) {
        *newline = '\0';
      }

      ctui_wm_vpn_status(&vpn, line);
    }

    ctui_wm_vpn_relays(&vpn, part[1]);
    ctui_wm_vpn_daemon(&vpn, "active", 0); /* nothing runs: not started */
    ctui_wm_vpn_command(&vpn, "location", part[2], part[3], part[4]);
    CTUI_BUF buf = {0};
    ctui_wm_vpn_json(&vpn, &buf);
    char err[128];
    CTUI_JSON *back = ctui_json_parse(buf.s, err, sizeof err);

    FUZZ_CHECK(back != NULL, "vpn: its JSON parses back (%s)", err);
    ctui_json_free(back);
    free(buf.s);
    ctui_wm_vpn_free(&vpn);
    break;
  }

  default: {
    char *copy = strdup(text);
    ctui_wm_pkagent_unescape(copy);
    free(copy);
  }
  }

  fuzz_free(part, 5);
  return 0;
}
