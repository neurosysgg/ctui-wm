/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "logins.h"

#include "json/json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int ctui_wm_moz_logins_parse(const char *json, CTUI_WM_MOZ_LOGIN **out,
                             int *total, char *err, size_t err_cap) {
  *out = NULL;
  *total = 0;
  CTUI_JSON *root = ctui_json_parse(json, err, err_cap);

  if (!root) {
    return -1;
  }

  const CTUI_JSON *list = ctui_json_get(root, "logins");
  if (!list || list->type != CTUI_JSON_ARRAY) {
    snprintf(err, err_cap, "no \"logins\" array");
    ctui_json_free(root);
    return -1;
  }

  CTUI_WM_MOZ_LOGIN *login =
      calloc(list->count ? (size_t)list->count : 1, sizeof *login);
  if (!login) {
    snprintf(err, err_cap, "out of memory");
    ctui_json_free(root);
    return -1;
  }

  int slot = 0;
  for (int i = 0; i < list->count; i++) {
    const CTUI_JSON *item = &list->items[i];
    const char *origin = ctui_json_str(ctui_json_get(item, "hostname"), NULL);
    const char *user =
        ctui_json_str(ctui_json_get(item, "encryptedUsername"), NULL);
    const char *pass =
        ctui_json_str(ctui_json_get(item, "encryptedPassword"), NULL);
    const char *realm = ctui_json_str(ctui_json_get(item, "httpRealm"), NULL);

    if (!realm) {
      realm = ctui_json_str(ctui_json_get(item, "formSubmitURL"), "");
    }

    if (!origin || !user || !pass) {
      continue;
    }

    const CTUI_JSON *http = ctui_json_get(item, "httpRealm");
    const char *action =
        http && http->type == CTUI_JSON_STRING
            ? NULL
            : ctui_json_str(ctui_json_get(item, "formSubmitURL"), "");
    char guid[64];
    const CTUI_JSON *id = ctui_json_get(item, "id");

    snprintf(guid, sizeof guid, "%s",
             ctui_json_str(ctui_json_get(item, "guid"), ""));
    if (!*guid && id && id->type == CTUI_JSON_NUMBER) {
      snprintf(guid, sizeof guid, "%.0f", id->number);
    }

    const CTUI_JSON *used = ctui_json_get(item, "timeLastUsed");
    login[slot] = (CTUI_WM_MOZ_LOGIN){
        .origin = strdup(origin),
        .realm = strdup(realm),
        .enc_user = strdup(user),
        .enc_pass = strdup(pass),
        .action = action ? strdup(action) : NULL,
        .user_field =
            strdup(ctui_json_str(ctui_json_get(item, "usernameField"), "")),
        .pass_field =
            strdup(ctui_json_str(ctui_json_get(item, "passwordField"), "")),
        .guid = strdup(guid),
        .used = used && used->type == CTUI_JSON_NUMBER && used->number > 0 &&
                        used->number < 1e15
                    ? (long long)used->number
                    : 0};

    if (!login[slot].origin || !login[slot].realm || !login[slot].enc_user ||
        !login[slot].enc_pass || (action && !login[slot].action) ||
        !login[slot].user_field || !login[slot].pass_field ||
        !login[slot].guid) {
      ctui_wm_moz_logins_free(login, slot + 1);
      ctui_json_free(root);
      snprintf(err, err_cap, "out of memory");

      return -1;
    }

    slot++;
  }

  ctui_json_free(root);
  *out = login;
  *total = slot;

  return 0;
}

void ctui_wm_moz_logins_free(CTUI_WM_MOZ_LOGIN *login, int count) {
  for (int i = 0; i < count; i++) {
    free(login[i].origin);
    free(login[i].realm);
    free(login[i].enc_user);
    free(login[i].enc_pass);
    free(login[i].action);
    free(login[i].user_field);
    free(login[i].pass_field);
    free(login[i].guid);
  }

  free(login);
}

int ctui_wm_moz_realm_has(const char *realm, const char *scope) {
  size_t len = strlen(scope);
  if (!len) {
    return 0;
  }

  for (const char *cur = realm; *cur;) {
    cur += strspn(cur, " ");
    size_t text_len = strcspn(cur, " ");

    if (text_len == len && !memcmp(cur, scope, text_len)) {
      return 1;
    }

    cur += text_len;
  }

  return 0;
}
