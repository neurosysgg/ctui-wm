/* ctui-photo's Filter / Adjustments catalog and dialog parameters
 * (photocatalog.h) */

#include "photocatalog.h"

#include "json/json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy(char *dst, size_t cap, const char *s) {
  snprintf(dst, cap, "%s", s ? s : "");
}

static void item_free(CTUI_WM_PHOTO_ITEM *it) {
  free(it->base);
  free(it->params);
  memset(it, 0, sizeof *it);
}

static int parse_param(CTUI_WM_PHOTO_PARAM *p, const CTUI_JSON *j) {
  memset(p, 0, sizeof *p);
  copy(p->key, sizeof p->key, ctui_json_str(ctui_json_get(j, "key"), ""));
  copy(p->label, sizeof p->label,
       ctui_json_str(ctui_json_get(j, "label"), p->key));
  const char *type = ctui_json_str(ctui_json_get(j, "type"), "");
  if (!strcmp(type, "num")) {
    p->kind = CTUI_WM_PHOTO_NUM;
    p->min = ctui_json_num(ctui_json_get(j, "min"), 0);
    p->max = ctui_json_num(ctui_json_get(j, "max"), 100);
    p->step = ctui_json_num(ctui_json_get(j, "step"), 1);
    p->def = ctui_json_num(ctui_json_get(j, "default"), p->min);
    copy(p->unit, sizeof p->unit, ctui_json_str(ctui_json_get(j, "unit"), ""));
  } else if (!strcmp(type, "bool")) {
    p->kind = CTUI_WM_PHOTO_BOOL;
    p->def = ctui_json_bool(ctui_json_get(j, "default"), 0);
    p->max = 1;
  } else if (!strcmp(type, "choice")) {
    p->kind = CTUI_WM_PHOTO_CHOICE;
    const CTUI_JSON *ch = ctui_json_get(j, "choices");
    const char *def = ctui_json_str(ctui_json_get(j, "default"), "");
    for (int i = 0; ch && ch->type == CTUI_JSON_ARRAY && i < ch->count &&
                    p->nchoices < CTUI_WM_PHOTO_CHOICES;
         i++) {
      const CTUI_JSON *pair = &ch->items[i];
      if (pair->type != CTUI_JSON_ARRAY || pair->count < 2) {
        continue;
      }
      const char *v = ctui_json_str(&pair->items[0], "");
      copy(p->choice[p->nchoices][0], sizeof p->choice[0][0], v);
      copy(p->choice[p->nchoices][1], sizeof p->choice[0][1],
           ctui_json_str(&pair->items[1], v));
      if (!strcmp(v, def)) {
        p->def = p->nchoices;
      }
      p->nchoices++;
    }
    p->max = p->nchoices > 0 ? p->nchoices - 1 : 0;
  } else {
    return -1;
  }
  p->value = p->def;
  return 0;
}

static int parse_item(CTUI_WM_PHOTO_ITEM *it, const CTUI_JSON *j) {
  memset(it, 0, sizeof *it);
  copy(it->id, sizeof it->id, ctui_json_str(ctui_json_get(j, "id"), ""));
  if (!strcmp(it->id, "-")) {
    it->sep = 1;
    return 0;
  }
  copy(it->label, sizeof it->label,
       ctui_json_str(ctui_json_get(j, "label"), it->id));
  it->global = ctui_json_bool(ctui_json_get(j, "global"), 0);
  const CTUI_JSON *base = ctui_json_get(j, "base");
  if (!base || base->type != CTUI_JSON_OBJECT) {
    return -1;
  }
  CTUI_BUF b = {0};
  ctui_json_write(&b, base);
  it->base = b.s; /* the buffer's own malloc'd, NUL-terminated bytes */
  const CTUI_JSON *ps = ctui_json_get(j, "params");
  int n = ps && ps->type == CTUI_JSON_ARRAY ? ps->count : 0;
  it->params = calloc((size_t)(n ? n : 1), sizeof *it->params);
  if (!it->params) {
    return -1;
  }
  for (int i = 0; i < n; i++) {
    if (parse_param(&it->params[it->nparams], &ps->items[i]) == 0) {
      it->nparams++;
    }
  }
  return 0;
}

static int parse_items(CTUI_WM_PHOTO_ITEM **out, int *n, const CTUI_JSON *a) {
  int count = a && a->type == CTUI_JSON_ARRAY ? a->count : 0;
  *out = calloc((size_t)(count ? count : 1), sizeof **out);
  *n = 0;
  if (!*out) {
    return -1;
  }
  for (int i = 0; i < count; i++) {
    if (parse_item(&(*out)[*n], &a->items[i]) == 0) {
      (*n)++;
    } else {
      item_free(&(*out)[*n]);
    }
  }
  return 0;
}

int ctui_wm_photo_catalog_parse(CTUI_WM_PHOTO_CATALOG *c, const char *json,
                                char *err, size_t err_cap) {
  memset(c, 0, sizeof *c);
  CTUI_JSON *j = ctui_json_parse(json ? json : "", err, err_cap);
  if (!j) {
    return -1;
  }
  const CTUI_JSON *f = ctui_json_get(j, "filters");
  int nf = f && f->type == CTUI_JSON_ARRAY ? f->count : 0;
  c->filters = calloc((size_t)(nf ? nf : 1), sizeof *c->filters);
  int rc = c->filters ? 0 : -1;
  for (int i = 0; rc == 0 && i < nf; i++) {
    CTUI_WM_PHOTO_MENU *m = &c->filters[c->nfilters];
    copy(m->name, sizeof m->name,
         ctui_json_str(ctui_json_get(&f->items[i], "menu"), ""));
    rc = parse_items(&m->items, &m->n, ctui_json_get(&f->items[i], "items"));
    c->nfilters++;
  }
  if (rc == 0) {
    rc = parse_items(&c->adjust, &c->nadjust, ctui_json_get(j, "adjustments"));
  }
  ctui_json_free(j);
  if (rc != 0) {
    snprintf(err, err_cap, "out of memory");
    ctui_wm_photo_catalog_free(c);
  }
  return rc;
}

void ctui_wm_photo_catalog_free(CTUI_WM_PHOTO_CATALOG *c) {
  for (int i = 0; c->filters && i < c->nfilters; i++) {
    for (int k = 0; c->filters[i].items && k < c->filters[i].n; k++) {
      item_free(&c->filters[i].items[k]);
    }
    free(c->filters[i].items);
  }
  for (int k = 0; c->adjust && k < c->nadjust; k++) {
    item_free(&c->adjust[k]);
  }
  free(c->filters);
  free(c->adjust);
  memset(c, 0, sizeof *c);
}

CTUI_WM_PHOTO_ITEM *ctui_wm_photo_catalog_find(CTUI_WM_PHOTO_CATALOG *c,
                                               const char *id) {
  for (int i = 0; i < c->nfilters; i++) {
    for (int k = 0; k < c->filters[i].n; k++) {
      if (!strcmp(c->filters[i].items[k].id, id)) {
        return &c->filters[i].items[k];
      }
    }
  }
  for (int k = 0; k < c->nadjust; k++) {
    if (!c->adjust[k].sep && !strcmp(c->adjust[k].id, id)) {
      return &c->adjust[k];
    }
  }
  return NULL;
}

void ctui_wm_photo_item_reset(CTUI_WM_PHOTO_ITEM *it) {
  for (int i = 0; i < it->nparams; i++) {
    it->params[i].value = it->params[i].def;
  }
}

static void param_value(CTUI_BUF *b, const CTUI_WM_PHOTO_PARAM *p) {
  switch (p->kind) {
  case CTUI_WM_PHOTO_NUM:
    ctui_buf_printf(b, "%.10g", p->value);
    break;
  case CTUI_WM_PHOTO_BOOL:
    ctui_buf_printf(b, "%s", p->value != 0 ? "true" : "false");
    break;
  case CTUI_WM_PHOTO_CHOICE: {
    int i = (int)p->value;
    ctui_json_quote(b, i >= 0 && i < p->nchoices ? p->choice[i][0] : "");
    break;
  }
  }
}

int ctui_wm_photo_item_json(const CTUI_WM_PHOTO_ITEM *it, CTUI_BUF *out) {
  out->len = 0;
  if (!it) {
    return -1;
  }
  CTUI_JSON *j = ctui_json_parse(it->base ? it->base : "", NULL, 0);
  if (!j || j->type != CTUI_JSON_OBJECT) {
    ctui_json_free(j);
    return -1;
  }
  unsigned char used[256] = {0};
  ctui_buf_add(out, "{", 1);
  int first = 1;
  for (int i = 0; i < j->count; i++) {
    if (!first) {
      ctui_buf_add(out, ",", 1);
    }
    first = 0;
    ctui_json_quote(out, j->keys[i]);
    ctui_buf_add(out, ":", 1);
    const CTUI_WM_PHOTO_PARAM *p = NULL;
    for (int k = 0; k < it->nparams && k < 256; k++) {
      if (!strcmp(it->params[k].key, j->keys[i])) {
        p = &it->params[k];
        used[k] = 1;
        break;
      }
    }
    if (p) {
      param_value(out, p);
    } else {
      ctui_json_write(out, &j->items[i]);
    }
  }
  for (int k = 0; k < it->nparams && k < 256; k++) {
    if (!used[k]) {
      if (!first) {
        ctui_buf_add(out, ",", 1);
      }
      first = 0;
      ctui_json_quote(out, it->params[k].key);
      ctui_buf_add(out, ":", 1);
      param_value(out, &it->params[k]);
    }
  }
  ctui_buf_add(out, "}", 1);
  ctui_json_free(j);
  return 0;
}

/* decimals a step shows with */
static int decimals(double step) {
  int d = 0;
  while (d < 4 && fabs(step - round(step)) > 1e-9) {
    step *= 10;
    d++;
  }
  return d;
}

void ctui_wm_photo_param_text(const CTUI_WM_PHOTO_PARAM *p, char *out,
                              size_t cap) {
  switch (p->kind) {
  case CTUI_WM_PHOTO_NUM:
    snprintf(out, cap, "%.*f", decimals(p->step), p->value);
    break;
  case CTUI_WM_PHOTO_BOOL:
    snprintf(out, cap, "%s", p->value != 0 ? "on" : "off");
    break;
  case CTUI_WM_PHOTO_CHOICE: {
    int i = (int)p->value;
    snprintf(out, cap, "%s", i >= 0 && i < p->nchoices ? p->choice[i][1] : "");
    break;
  }
  }
}

double ctui_wm_photo_param_snap(const CTUI_WM_PHOTO_PARAM *p, double v) {
  if (p->kind != CTUI_WM_PHOTO_NUM) {
    v = round(v);
  } else if (p->step > 0) {
    v = p->min + round((v - p->min) / p->step) * p->step;
  }
  if (v < p->min) {
    v = p->min;
  }
  if (v > p->max) {
    v = p->max;
  }
  return v;
}

CTUI_WM_PHOTO_PARAM ctui_wm_photo_param_num(const char *key, const char *label,
                                            double min, double max, double def,
                                            double step, const char *unit) {
  CTUI_WM_PHOTO_PARAM p = {.kind = CTUI_WM_PHOTO_NUM,
                           .min = min,
                           .max = max,
                           .def = def,
                           .value = def,
                           .step = step};
  copy(p.key, sizeof p.key, key);
  copy(p.label, sizeof p.label, label);
  copy(p.unit, sizeof p.unit, unit);
  return p;
}

CTUI_WM_PHOTO_PARAM ctui_wm_photo_param_bool(const char *key, const char *label,
                                             int def) {
  CTUI_WM_PHOTO_PARAM p = {
      .kind = CTUI_WM_PHOTO_BOOL, .max = 1, .def = def != 0, .value = def != 0};
  copy(p.key, sizeof p.key, key);
  copy(p.label, sizeof p.label, label);
  return p;
}

CTUI_WM_PHOTO_PARAM ctui_wm_photo_param_choice(const char *key,
                                               const char *label,
                                               const char *const *choices) {
  CTUI_WM_PHOTO_PARAM p = {.kind = CTUI_WM_PHOTO_CHOICE};
  copy(p.key, sizeof p.key, key);
  copy(p.label, sizeof p.label, label);
  for (int i = 0; choices && choices[i] && choices[i + 1] &&
                  p.nchoices < CTUI_WM_PHOTO_CHOICES;
       i += 2) {
    copy(p.choice[p.nchoices][0], sizeof p.choice[0][0], choices[i]);
    copy(p.choice[p.nchoices][1], sizeof p.choice[0][1], choices[i + 1]);
    p.nchoices++;
  }
  p.max = p.nchoices > 0 ? p.nchoices - 1 : 0;
  return p;
}
