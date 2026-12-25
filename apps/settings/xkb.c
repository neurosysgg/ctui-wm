/* xkb's rules list: see xkb.h. The format: "! layout" (model, variant,
 * option) section headers, then a line per item, "  NAME  DESCRIPTION";
 * a variant's description starts "LAYOUT: ", an option's group is the
 * item before it without a ':' in its name. */
#define _GNU_SOURCE /* strdup, strndup */
#include "xkb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void add(CTUI_WM_XKB_ITEM **items, int *count, int *cap, char *name,
                char *desc, const char *parent_name) {
  if (*count == *cap) {
    *cap = *cap ? *cap * 2 : 64;
    *items = realloc(*items, (size_t)*cap * sizeof **items);
  }

  (*items)[(*count)++] =
      (CTUI_WM_XKB_ITEM){.name = name,
                         .desc = desc,
                         .of = parent_name ? strdup(parent_name) : NULL};
}

int ctui_wm_xkb_load(CTUI_WM_XKB *x, const char *path) {
  memset(x, 0, sizeof *x);
  char default_path[4096];

  if (!path) {
    const char *root = getenv("XKB_CONFIG_ROOT");
    snprintf(default_path, sizeof default_path, "%s/rules/evdev.lst",
             root && *root ? root : "/usr/share/X11/xkb");
    path = default_path;
  }

  FILE *file = fopen(path, "r");
  if (!file) {
    return -1;
  }

  enum { NONE, LAYOUT, VARIANT, OPTION } sect = NONE;
  int cap_l = 0;
  int cap_v = 0;
  int cap_o = 0;
  char line[1024];
  char group[512] = "";

  while (fgets(line, sizeof line, file)) {
    line[strcspn(line, "\n")] = '\0';
    if (line[0] == '!') {
      sect = strstr(line, "layout")    ? LAYOUT
             : strstr(line, "variant") ? VARIANT
             : strstr(line, "option")  ? OPTION
                                       : NONE;
      continue;
    }

    char *cur = line + strspn(line, " \t");
    size_t nl = strcspn(cur, " \t");

    if (sect == NONE || !nl) {
      continue;
    }

    char *name = strndup(cur, nl);
    cur += nl;
    cur += strspn(cur, " \t");

    if (sect == LAYOUT) {
      add(&x->layouts, &x->n_layouts, &cap_l, name, strdup(cur), NULL);
    }

    else if (sect == VARIANT) {
      /* "de: German (no dead keys)" */
      char *colon = strchr(cur, ':');
      char *layout = colon ? strndup(cur, (size_t)(colon - cur)) : strdup("");

      cur = colon ? colon + 1 + strspn(colon + 1, " ") : cur;
      add(&x->variants, &x->n_variants, &cap_v, name, strdup(cur), layout);
      free(layout);
    }

    else if (!strchr(name, ':')) {
      snprintf(group, sizeof group, "%s", cur);
      free(name);
    }

    else {
      add(&x->options, &x->n_options, &cap_o, name, strdup(cur), group);
    }
  }

  fclose(file);
  return 0;
}

static void free_items(CTUI_WM_XKB_ITEM *items, int count) {
  for (int i = 0; i < count; i++) {
    free(items[i].name);
    free(items[i].desc);
    free(items[i].of);
  }

  free(items);
}

void ctui_wm_xkb_free(CTUI_WM_XKB *x) {
  free_items(x->layouts, x->n_layouts);
  free_items(x->variants, x->n_variants);
  free_items(x->options, x->n_options);
  memset(x, 0, sizeof *x);
}

const CTUI_WM_XKB_ITEM *ctui_wm_xkb_find(const CTUI_WM_XKB_ITEM *items,
                                         int count, const char *name,
                                         const char *parent_name) {
  for (int i = 0; i < count; i++) {
    if (strcmp(items[i].name, name) == 0 &&
        (!parent_name ||
         (items[i].of && strcmp(items[i].of, parent_name) == 0))) {
      return &items[i];
    }
  }

  return NULL;
}

/* item `nth_item` of a comma list into out (blanks around it dropped); 0 if
 * the list has no such item */
static int nth(const char *list, int nth_item, char *out, size_t cap) {
  const char *cur = list;
  for (int i = 0; i < nth_item; i++) {
    cur = strchr(cur, ',');
    if (!cur) {
      return 0;
    }

    cur++;
  }

  size_t len = strcspn(cur, ",");
  while (len && (*cur == ' ' || *cur == '\t')) {
    cur++;
    len--;
  }

  while (len && (cur[len - 1] == ' ' || cur[len - 1] == '\t')) {
    len--;
  }

  snprintf(out, cap, "%.*s", (int)len, cur);
  return 1;
}

static void append(char *desc, size_t cap, const char *text) {
  size_t at = strlen(desc);
  snprintf(desc + at, cap - at, "%s%s", at ? ", " : "", text);
}

int ctui_wm_xkb_describe_layout(const CTUI_WM_XKB *x, const char *layouts,
                                char *desc, size_t cap) {
  desc[0] = '\0';
  char one[128];

  for (int i = 0; layouts && *layouts && nth(layouts, i, one, sizeof one);
       i++) {
    const CTUI_WM_XKB_ITEM *item =
        ctui_wm_xkb_find(x->layouts, x->n_layouts, one, NULL);
    if (!item) {
      snprintf(desc, cap, "no layout \"%s\"", one);
      return -1;
    }

    append(desc, cap, item->desc);
  }

  return 0;
}

int ctui_wm_xkb_describe_variant(const CTUI_WM_XKB *x, const char *layouts,
                                 const char *variants, char *desc, size_t cap) {
  desc[0] = '\0';
  char one[128];
  char layout[128];

  for (int i = 0; variants && *variants && nth(variants, i, one, sizeof one);
       i++) {
    if (!layouts || !nth(layouts, i, layout, sizeof layout) || !*layout) {
      snprintf(desc, cap, "variant %d has no layout", i + 1);
      return -1;
    }

    if (!*one) {
      continue; /* that layout's default */
    }

    const CTUI_WM_XKB_ITEM *item =
        ctui_wm_xkb_find(x->variants, x->n_variants, one, layout);
    if (!item) {
      snprintf(desc, cap, "\"%s\" has no variant \"%s\"", layout, one);
      return -1;
    }

    append(desc, cap, item->desc);
  }

  return 0;
}

int ctui_wm_xkb_describe_options(const CTUI_WM_XKB *x, const char *options,
                                 char *desc, size_t cap) {
  desc[0] = '\0';
  char one[128];

  for (int i = 0; options && *options && nth(options, i, one, sizeof one);
       i++) {
    if (!*one) {
      continue;
    }

    const CTUI_WM_XKB_ITEM *item =
        ctui_wm_xkb_find(x->options, x->n_options, one, NULL);
    if (!item) {
      snprintf(desc, cap, "no option \"%s\"", one);
      return -1;
    }

    append(desc, cap, item->desc);
  }

  return 0;
}
