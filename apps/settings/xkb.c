/* xkb's rules list: see xkb.h. The format: "! layout" (model, variant,
 * option) section headers, then a line per item, "  NAME  DESCRIPTION";
 * a variant's description starts "LAYOUT: ", an option's group is the
 * item before it without a ':' in its name. */
#define _GNU_SOURCE /* strdup, strndup */
#include "xkb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void add(CTUI_WM_XKB_ITEM **items, int *n, int *cap, char *name,
                char *desc, const char *of) {
  if (*n == *cap) {
    *cap = *cap ? *cap * 2 : 64;
    *items = realloc(*items, (size_t)*cap * sizeof **items);
  }
  (*items)[(*n)++] =
      (CTUI_WM_XKB_ITEM){.name = name, .desc = desc,
                         .of = of ? strdup(of) : NULL};
}

int ctui_wm_xkb_load(CTUI_WM_XKB *x, const char *path) {
  memset(x, 0, sizeof *x);
  char def[4096];
  if (!path) {
    const char *root = getenv("XKB_CONFIG_ROOT");
    snprintf(def, sizeof def, "%s/rules/evdev.lst",
             root && *root ? root : "/usr/share/X11/xkb");
    path = def;
  }
  FILE *f = fopen(path, "r");
  if (!f) {
    return -1;
  }
  enum { NONE, LAYOUT, VARIANT, OPTION } sect = NONE;
  int cap_l = 0, cap_v = 0, cap_o = 0;
  char line[1024], group[512] = "";
  while (fgets(line, sizeof line, f)) {
    line[strcspn(line, "\n")] = '\0';
    if (line[0] == '!') {
      sect = strstr(line, "layout")    ? LAYOUT
             : strstr(line, "variant") ? VARIANT
             : strstr(line, "option")  ? OPTION
                                       : NONE;
      continue;
    }
    char *p = line + strspn(line, " \t");
    size_t nl = strcspn(p, " \t");
    if (sect == NONE || !nl) {
      continue;
    }
    char *name = strndup(p, nl);
    p += nl;
    p += strspn(p, " \t");
    if (sect == LAYOUT) {
      add(&x->layouts, &x->n_layouts, &cap_l, name, strdup(p), NULL);
    } else if (sect == VARIANT) {
      /* "de: German (no dead keys)" */
      char *colon = strchr(p, ':');
      char *layout = colon ? strndup(p, (size_t)(colon - p)) : strdup("");
      p = colon ? colon + 1 + strspn(colon + 1, " ") : p;
      add(&x->variants, &x->n_variants, &cap_v, name, strdup(p), layout);
      free(layout);
    } else if (!strchr(name, ':')) {
      snprintf(group, sizeof group, "%s", p);
      free(name);
    } else {
      add(&x->options, &x->n_options, &cap_o, name, strdup(p), group);
    }
  }
  fclose(f);
  return 0;
}

static void free_items(CTUI_WM_XKB_ITEM *items, int n) {
  for (int i = 0; i < n; i++) {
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

const CTUI_WM_XKB_ITEM *ctui_wm_xkb_find(const CTUI_WM_XKB_ITEM *items, int n,
                                         const char *name, const char *of) {
  for (int i = 0; i < n; i++) {
    if (strcmp(items[i].name, name) == 0 &&
        (!of || (items[i].of && strcmp(items[i].of, of) == 0))) {
      return &items[i];
    }
  }
  return NULL;
}

/* the n-th item of a comma list into out (blanks around it dropped); 0 if
 * the list has no n-th item */
static int nth(const char *list, int n, char *out, size_t cap) {
  const char *p = list;
  for (int i = 0; i < n; i++) {
    p = strchr(p, ',');
    if (!p) {
      return 0;
    }
    p++;
  }
  size_t len = strcspn(p, ",");
  while (len && (*p == ' ' || *p == '\t')) {
    p++;
    len--;
  }
  while (len && (p[len - 1] == ' ' || p[len - 1] == '\t')) {
    len--;
  }
  snprintf(out, cap, "%.*s", (int)len, p);
  return 1;
}

static void append(char *desc, size_t cap, const char *s) {
  size_t at = strlen(desc);
  snprintf(desc + at, cap - at, "%s%s", at ? ", " : "", s);
}

int ctui_wm_xkb_describe_layout(const CTUI_WM_XKB *x, const char *layouts,
                                char *desc, size_t cap) {
  desc[0] = '\0';
  char one[128];
  for (int i = 0; layouts && *layouts && nth(layouts, i, one, sizeof one);
       i++) {
    const CTUI_WM_XKB_ITEM *it =
        ctui_wm_xkb_find(x->layouts, x->n_layouts, one, NULL);
    if (!it) {
      snprintf(desc, cap, "no layout \"%s\"", one);
      return -1;
    }
    append(desc, cap, it->desc);
  }
  return 0;
}

int ctui_wm_xkb_describe_variant(const CTUI_WM_XKB *x, const char *layouts,
                                 const char *variants, char *desc,
                                 size_t cap) {
  desc[0] = '\0';
  char one[128], layout[128];
  for (int i = 0; variants && *variants && nth(variants, i, one, sizeof one);
       i++) {
    if (!layouts || !nth(layouts, i, layout, sizeof layout) || !*layout) {
      snprintf(desc, cap, "variant %d has no layout", i + 1);
      return -1;
    }
    if (!*one) {
      continue; /* that layout's default */
    }
    const CTUI_WM_XKB_ITEM *it =
        ctui_wm_xkb_find(x->variants, x->n_variants, one, layout);
    if (!it) {
      snprintf(desc, cap, "\"%s\" has no variant \"%s\"", layout, one);
      return -1;
    }
    append(desc, cap, it->desc);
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
    const CTUI_WM_XKB_ITEM *it =
        ctui_wm_xkb_find(x->options, x->n_options, one, NULL);
    if (!it) {
      snprintf(desc, cap, "no option \"%s\"", one);
      return -1;
    }
    append(desc, cap, it->desc);
  }
  return 0;
}
