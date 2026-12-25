/* ctui-vms' readers of libvirt's XML (domains, snapshots, networks,
 * pools): the first byte picks one, the rest is the XML (no NUL at the
 * end: they take len) */
#include "fuzz.h"

#include "vms/details.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size < 1) {
    return 0;
  }

  char *xml = malloc(size);
  memcpy(xml, data + 1, size - 1);
  size_t len = size - 1;

  switch (data[0] & 3) {
  case 0: {
    CTUI_WM_VMS_DETAILS details;
    ctui_wm_vms_details_parse(xml, len, &details);
    break;
  }

  case 1: {
    CTUI_WM_VMS_SNAP snap;
    ctui_wm_vms_snap_parse(xml, len, &snap);
    break;
  }

  case 2: {
    CTUI_WM_VMS_NETINFO netinfo;
    ctui_wm_vms_net_parse(xml, len, &netinfo);
    break;
  }

  default: {
    CTUI_WM_VMS_POOLINFO poolinfo;
    ctui_wm_vms_pool_parse(xml, len, &poolinfo);
  }
  }

  free(xml);
  return 0;
}
