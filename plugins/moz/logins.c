/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "logins.h"

#include "base/json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int ctui_wm_moz_logins_parse(const char *json, CTUI_WM_MOZ_LOGIN **out, int *n,
                             char *err, size_t err_cap) {
  *out = NULL;
  *n = 0;
  CTUI_WM_JSON *root = ctui_wm_json_parse(json, err, err_cap);
  if (!root) {
    return -1;
  }
  const CTUI_WM_JSON *list = ctui_wm_json_get(root, "logins");
  if (!list || list->type != CTUI_WM_JSON_ARRAY) {
    snprintf(err, err_cap, "no \"logins\" array");
    ctui_wm_json_free(root);
    return -1;
  }
  CTUI_WM_MOZ_LOGIN *l =
      calloc(list->count ? (size_t)list->count : 1, sizeof *l);
  if (!l) {
    snprintf(err, err_cap, "out of memory");
    ctui_wm_json_free(root);
    return -1;
  }
  int k = 0;
  for (int i = 0; i < list->count; i++) {
    const CTUI_WM_JSON *e = &list->items[i];
    const char *origin =
        ctui_wm_json_str(ctui_wm_json_get(e, "hostname"), NULL);
    const char *user =
        ctui_wm_json_str(ctui_wm_json_get(e, "encryptedUsername"), NULL);
    const char *pass =
        ctui_wm_json_str(ctui_wm_json_get(e, "encryptedPassword"), NULL);
    const char *realm =
        ctui_wm_json_str(ctui_wm_json_get(e, "httpRealm"), NULL);
    if (!realm) {
      realm = ctui_wm_json_str(ctui_wm_json_get(e, "formSubmitURL"), "");
    }
    if (!origin || !user || !pass) {
      continue;
    }
    const CTUI_WM_JSON *http = ctui_wm_json_get(e, "httpRealm");
    const char *action =
        http && http->type == CTUI_WM_JSON_STRING
            ? NULL
            : ctui_wm_json_str(ctui_wm_json_get(e, "formSubmitURL"), "");
    char guid[64];
    const CTUI_WM_JSON *id = ctui_wm_json_get(e, "id");
    snprintf(guid, sizeof guid, "%s",
             ctui_wm_json_str(ctui_wm_json_get(e, "guid"), ""));
    if (!*guid && id && id->type == CTUI_WM_JSON_NUMBER) {
      snprintf(guid, sizeof guid, "%.0f", id->number);
    }
    const CTUI_WM_JSON *used = ctui_wm_json_get(e, "timeLastUsed");
    l[k] = (CTUI_WM_MOZ_LOGIN){
        .origin = strdup(origin),
        .realm = strdup(realm),
        .enc_user = strdup(user),
        .enc_pass = strdup(pass),
        .action = action ? strdup(action) : NULL,
        .user_field =
            strdup(ctui_wm_json_str(ctui_wm_json_get(e, "usernameField"), "")),
        .pass_field =
            strdup(ctui_wm_json_str(ctui_wm_json_get(e, "passwordField"), "")),
        .guid = strdup(guid),
        .used = used && used->type == CTUI_WM_JSON_NUMBER && used->number > 0 &&
                        used->number < 1e15
                    ? (long long)used->number
                    : 0};
    if (!l[k].origin || !l[k].realm || !l[k].enc_user || !l[k].enc_pass ||
        (action && !l[k].action) || !l[k].user_field || !l[k].pass_field ||
        !l[k].guid) {
      ctui_wm_moz_logins_free(l, k + 1);
      ctui_wm_json_free(root);
      snprintf(err, err_cap, "out of memory");
      return -1;
    }
    k++;
  }
  ctui_wm_json_free(root);
  *out = l;
  *n = k;
  return 0;
}

void ctui_wm_moz_logins_free(CTUI_WM_MOZ_LOGIN *l, int n) {
  for (int i = 0; i < n; i++) {
    free(l[i].origin);
    free(l[i].realm);
    free(l[i].enc_user);
    free(l[i].enc_pass);
    free(l[i].action);
    free(l[i].user_field);
    free(l[i].pass_field);
    free(l[i].guid);
  }
  free(l);
}

int ctui_wm_moz_realm_has(const char *realm, const char *scope) {
  size_t len = strlen(scope);
  if (!len) {
    return 0;
  }
  for (const char *p = realm; *p;) {
    p += strspn(p, " ");
    size_t n = strcspn(p, " ");
    if (n == len && !memcmp(p, scope, n)) {
      return 1;
    }
    p += n;
  }
  return 0;
}
