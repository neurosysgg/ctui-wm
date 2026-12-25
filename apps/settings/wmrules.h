#ifndef CTUI_WM_SETTINGS_WMRULES_H
#define CTUI_WM_SETTINGS_WMRULES_H

#include "json/json.h"

#include <stddef.h>

/* ctui-settings' Window rules page: the config's "wm" "rules" as a list to
 * edit, each change made item by item in place (jsonedit.h) */

typedef struct {
  char app_id[128]; /* a glob */
  int frame;        /* -1 = the rule doesn't say, 0, 1 */
  int floating;     /* "float": -1, 0, 1 */
  char zone[64];    /* "" = doesn't say */
  char output[64];
} CTUI_WM_RULE_ITEM;

typedef struct {
  CTUI_WM_RULE_ITEM *items;
  int count;
} CTUI_WM_RULE_LIST;

/* doc's rules (a parsed config, may be NULL); a rule that isn't an object
 * is left out. 0, or -1 (out of memory) */
int ctui_wm_rules_load(const CTUI_JSON *doc, CTUI_WM_RULE_LIST *out);
void ctui_wm_rules_free(CTUI_WM_RULE_LIST *list);

/* an empty rule appended (every key unsaid): its index, or -1 */
int ctui_wm_rules_add(CTUI_WM_RULE_LIST *list);
void ctui_wm_rules_remove(CTUI_WM_RULE_LIST *list, int i);
/* rule i swapped with its neighbour by (-1 up, 1 down): the new index */
int ctui_wm_rules_move(CTUI_WM_RULE_LIST *list, int i, int by);

/* text with "wm" "rules" = list (none left: the key goes): a new string, or
 * NULL with err */
char *ctui_wm_rules_write(const char *text, const CTUI_WM_RULE_LIST *list,
                          char *err, size_t cap);

typedef enum {
  CTUI_WM_RULES_SET,    /* rule i changed */
  CTUI_WM_RULES_ADD,    /* rule i is new */
  CTUI_WM_RULES_REMOVE, /* rule i went */
  CTUI_WM_RULES_SWAP,   /* rules i and i + 1 swapped */
} CTUI_WM_RULES_OP;

/* text with `list`'s change op at i made in the config's list item by item
 * (the comments between rules kept); written whole when the config's list
 * isn't the one `list` came from. A new string, or NULL with err */
char *ctui_wm_rules_edit(const char *text, const CTUI_WM_RULE_LIST *list,
                         CTUI_WM_RULES_OP op, int i, char *err, size_t cap);

/* rule's settings in a line: "frame, floats, zone main" ("" = none) */
void ctui_wm_rules_describe(const CTUI_WM_RULE_ITEM *item, char *out,
                            size_t cap);

#endif
