/* The vms plugin's vtable (plugin.h): `"widget": "vms"`, the running
 * machines and the host's load (vmsbar.h), so libvirt is only in a zone
 * that shows it. Kept apart from vmsbar.c so the tests can link that
 * without it. */

#include "vmsbar.h"

#include "base/plugin.h"

static int vms_init(const CTUI_WM_CONFIG *config) {
  ctui_wm_vmsbar_default_uri(
      ctui_json_str(ctui_json_get(config ? config->vms : NULL, "uri"), ""));
  return 0;
}

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("vms"),
    .init = vms_init,
    .widget = ctui_wm_vmsbar_build,
};
