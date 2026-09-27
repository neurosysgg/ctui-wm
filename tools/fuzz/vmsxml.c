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
    CTUI_WM_VMS_DETAILS d;
    ctui_wm_vms_details_parse(xml, len, &d);
    break;
  }
  case 1: {
    CTUI_WM_VMS_SNAP s;
    ctui_wm_vms_snap_parse(xml, len, &s);
    break;
  }
  case 2: {
    CTUI_WM_VMS_NETINFO n;
    ctui_wm_vms_net_parse(xml, len, &n);
    break;
  }
  default: {
    CTUI_WM_VMS_POOLINFO p;
    ctui_wm_vms_pool_parse(xml, len, &p);
  }
  }
  free(xml);
  return 0;
}
