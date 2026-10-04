#ifndef CTUI_WM_WEB_PASSWORDS_H
#define CTUI_WM_WEB_PASSWORDS_H

#include "base/plugin.h"

#include <stddef.h>

/* Where ctui-web's saved logins come from (notes/password-manager.md,
 * pw2): nothing until the user says (`ctui-web passwords zen`), then a
 * browser's profile read live through the moz plugin's `pass` slot. The
 * setting is ~/.config/ctui-web/passwords.json: {"from": "zen"} -- zen,
 * firefox, or a profile's (or a browser root's) path. */

/* what the setting's text names into out: 1, or 0 (none, "off", not
 * the file's shape) */
int ctui_wm_web_pass_from(const char *json, char *out, size_t cap);

/* the places from's store is looked for, the usual one first: zen's and
 * firefox's roots under home (as `ctui-web import` looks), else from
 * itself ("~/" under home).
 * Into roots (max of them): how many */
int ctui_wm_web_pass_sources(const char *from, const char *home,
                             char roots[][4096], int max);

/* the store from names opened through ops (the first of its sources
 * that opens), that source into used: 0, or -1 with why in err */
int ctui_wm_web_pass_open(const CTUI_WM_PASS_OPS *ops, const char *from,
                          const char *home, char *used, size_t cap, char *err,
                          size_t err_cap);

/* the setting's text for from ("off": none) */
char *ctui_wm_web_pass_text(const char *from);

#endif
