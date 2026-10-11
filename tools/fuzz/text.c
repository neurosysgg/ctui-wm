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
  const char *s = part[0];
  switch (data[0] % 11) {
  case 0: {
    CTUI_WM_ART art = {.fg = CTUI_COLOR_DEFAULT, .bg = CTUI_COLOR_DEFAULT};
    ctui_wm_art_parse(&art, s);
    free(art.cells);
    break;
  }
  case 1: {
    CTUI_WM_MUX_GROUP *g = NULL;
    int depth = ctui_wm_mux_groups_parse(s, &g);
    char *back = ctui_wm_mux_groups_format(g, depth);
    CTUI_WM_MUX_GROUP *g2 = NULL;
    int depth2 = ctui_wm_mux_groups_parse(back, &g2);
    FUZZ_CHECK(depth2 == depth, "groups var %s -> %s: depth %d -> %d", s, back,
               depth, depth2);
    ctui_wm_mux_groups_free(g2, depth2);
    free(back);
    ctui_wm_mux_groups_free(g, depth);
    break;
  }
  case 2: {
    CTUI_WM_PALETTE p;
    ctui_wm_palette_default(&p);
    ctui_wm_palette_parse(&p, s);
    break;
  }
  case 3: {
    CTUI_WM_RWM_KEY k = {0};
    ctui_wm_rwm_key_parse(s, &k);
    ctui_wm_rwm_action_parse(part[1], &k);
    break;
  }
  case 4: {
    CTUI_WM_RWM_MEMORY m = {0};
    ctui_wm_rwm_mem_parse(s, part[1], &m);
    char *json = ctui_wm_rwm_mem_json(&m);
    free(json);
    ctui_wm_rwm_mem_clear(&m);
    break;
  }
  case 5: {
    CTUI_WM_TIMEINFO t;
    ctui_wm_time_parse(s, &t);
    break;
  }
  case 6: {
    CTUI_WM_VOLUME v;
    ctui_wm_volume_init(&v);
    ctui_wm_volume_parse(&v, s, part[1], part[2], part[3]);
    CTUI_BUF b = {0};
    ctui_wm_volume_json(&v, &b);
    free(b.s);
    ctui_wm_volume_free(&v);
    break;
  }
  case 7: {
    CTUI_WM_BRIGHTNESS br;
    ctui_wm_brightness_init(&br);
    ctui_wm_brightness_parse_detect(&br, s);
    CTUI_WM_DISPLAY d = {0};
    ctui_wm_brightness_parse_vcp(&d, part[1]);
    CTUI_BUF b = {0};
    ctui_wm_brightness_json(&br, &b);
    free(b.s);
    ctui_wm_brightness_free(&br);
    break;
  }
  case 8: {
    char out[256];
    ctui_wm_launcher_unescape(s, out, sizeof out);
    ctui_wm_launcher_unescape(s, out, 3);
    break;
  }
  case 9: {
    /* status lines (one per line of the first part), then relay text */
    CTUI_WM_VPN v;
    ctui_wm_vpn_init(&v);
    for (char *line = part[0], *nl; line; line = nl ? nl + 1 : NULL) {
      nl = strchr(line, '\n');
      if (nl) {
        *nl = '\0';
      }
      ctui_wm_vpn_status(&v, line);
    }
    ctui_wm_vpn_relays(&v, part[1]);
    ctui_wm_vpn_daemon(&v, "active", 0); /* nothing runs: not started */
    ctui_wm_vpn_command(&v, "location", part[2], part[3], part[4]);
    CTUI_BUF b = {0};
    ctui_wm_vpn_json(&v, &b);
    char err[128];
    CTUI_JSON *back = ctui_json_parse(b.s, err, sizeof err);
    FUZZ_CHECK(back != NULL, "vpn: its JSON parses back (%s)", err);
    ctui_json_free(back);
    free(b.s);
    ctui_wm_vpn_free(&v);
    break;
  }
  default: {
    char *t = strdup(s);
    ctui_wm_pkagent_unescape(t);
    free(t);
  }
  }
  fuzz_free(part, 5);
  return 0;
}
