/* ctui-photo's Filter / Adjustments catalog and dialog parameters
 * (photocatalog.h) */

#include "photocatalog.h"

#include "json/json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy(char *dst, size_t cap, const char *text) {
  snprintf(dst, cap, "%s", text ? text : "");
}

static void item_free(CTUI_WM_PHOTO_ITEM *item) {
  free(item->base);
  free(item->params);
  memset(item, 0, sizeof *item);
}

static int parse_param(CTUI_WM_PHOTO_PARAM *param, const CTUI_JSON *json) {
  memset(param, 0, sizeof *param);
  copy(param->key, sizeof param->key,
       ctui_json_str(ctui_json_get(json, "key"), ""));
  copy(param->label, sizeof param->label,
       ctui_json_str(ctui_json_get(json, "label"), param->key));
  const char *type = ctui_json_str(ctui_json_get(json, "type"), "");

  if (!strcmp(type, "num")) {
    param->kind = CTUI_WM_PHOTO_NUM;
    param->min = ctui_json_num(ctui_json_get(json, "min"), 0);
    param->max = ctui_json_num(ctui_json_get(json, "max"), 100);
    param->step = ctui_json_num(ctui_json_get(json, "step"), 1);
    param->def = ctui_json_num(ctui_json_get(json, "default"), param->min);
    copy(param->unit, sizeof param->unit,
         ctui_json_str(ctui_json_get(json, "unit"), ""));
  }

  else if (!strcmp(type, "bool")) {
    param->kind = CTUI_WM_PHOTO_BOOL;
    param->def = ctui_json_bool(ctui_json_get(json, "default"), 0);
    param->max = 1;
  }

  else if (!strcmp(type, "choice")) {
    param->kind = CTUI_WM_PHOTO_CHOICE;
    const CTUI_JSON *ch = ctui_json_get(json, "choices");
    const char *def = ctui_json_str(ctui_json_get(json, "default"), "");

    for (int i = 0; ch && ch->type == CTUI_JSON_ARRAY && i < ch->count &&
                    param->nchoices < CTUI_WM_PHOTO_CHOICES;
         i++) {
      const CTUI_JSON *pair = &ch->items[i];
      if (pair->type != CTUI_JSON_ARRAY || pair->count < 2) {
        continue;
      }

      const char *text = ctui_json_str(&pair->items[0], "");
      copy(param->choice[param->nchoices][0], sizeof param->choice[0][0], text);
      copy(param->choice[param->nchoices][1], sizeof param->choice[0][1],
           ctui_json_str(&pair->items[1], text));

      if (!strcmp(text, def)) {
        param->def = param->nchoices;
      }

      param->nchoices++;
    }

    param->max = param->nchoices > 0 ? param->nchoices - 1 : 0;
  }

  else {
    return -1;
  }

  param->value = param->def;
  return 0;
}

static int parse_item(CTUI_WM_PHOTO_ITEM *item, const CTUI_JSON *json) {
  memset(item, 0, sizeof *item);
  copy(item->id, sizeof item->id, ctui_json_str(ctui_json_get(json, "id"), ""));

  if (!strcmp(item->id, "-")) {
    item->sep = 1;
    return 0;
  }

  copy(item->label, sizeof item->label,
       ctui_json_str(ctui_json_get(json, "label"), item->id));
  item->global = ctui_json_bool(ctui_json_get(json, "global"), 0);
  const CTUI_JSON *base = ctui_json_get(json, "base");

  if (!base || base->type != CTUI_JSON_OBJECT) {
    return -1;
  }

  CTUI_BUF buf = {0};
  ctui_json_write(&buf, base);
  item->base = buf.s; /* the buffer's own malloc'd, NUL-terminated bytes */
  const CTUI_JSON *places = ctui_json_get(json, "params");
  int total = places && places->type == CTUI_JSON_ARRAY ? places->count : 0;

  item->params = calloc((size_t)(total ? total : 1), sizeof *item->params);
  if (!item->params) {
    return -1;
  }

  for (int i = 0; i < total; i++) {
    if (parse_param(&item->params[item->nparams], &places->items[i]) == 0) {
      item->nparams++;
    }
  }

  return 0;
}

static int parse_items(CTUI_WM_PHOTO_ITEM **out, int *total,
                       const CTUI_JSON *array) {
  int count = array && array->type == CTUI_JSON_ARRAY ? array->count : 0;
  *out = calloc((size_t)(count ? count : 1), sizeof **out);
  *total = 0;

  if (!*out) {
    return -1;
  }

  for (int i = 0; i < count; i++) {
    if (parse_item(&(*out)[*total], &array->items[i]) == 0) {
      (*total)++;
    }

    else {
      item_free(&(*out)[*total]);
    }
  }

  return 0;
}

int ctui_wm_photo_catalog_parse(CTUI_WM_PHOTO_CATALOG *catalog,
                                const char *json, char *err, size_t err_cap) {
  memset(catalog, 0, sizeof *catalog);
  CTUI_JSON *doc = ctui_json_parse(json ? json : "", err, err_cap);

  if (!doc) {
    return -1;
  }

  const CTUI_JSON *filters = ctui_json_get(doc, "filters");
  int field_count =
      filters && filters->type == CTUI_JSON_ARRAY ? filters->count : 0;
  catalog->filters =
      calloc((size_t)(field_count ? field_count : 1), sizeof *catalog->filters);
  int rc = catalog->filters ? 0 : -1;

  for (int i = 0; rc == 0 && i < field_count; i++) {
    CTUI_WM_PHOTO_MENU *filter = &catalog->filters[catalog->nfilters];
    copy(filter->name, sizeof filter->name,
         ctui_json_str(ctui_json_get(&filters->items[i], "menu"), ""));
    rc = parse_items(&filter->items, &filter->n,
                     ctui_json_get(&filters->items[i], "items"));
    catalog->nfilters++;
  }

  if (rc == 0) {
    rc = parse_items(&catalog->adjust, &catalog->nadjust,
                     ctui_json_get(doc, "adjustments"));
  }

  ctui_json_free(doc);
  if (rc != 0) {
    snprintf(err, err_cap, "out of memory");
    ctui_wm_photo_catalog_free(catalog);
  }

  return rc;
}

void ctui_wm_photo_catalog_free(CTUI_WM_PHOTO_CATALOG *catalog) {
  for (int i = 0; catalog->filters && i < catalog->nfilters; i++) {
    for (int k = 0; catalog->filters[i].items && k < catalog->filters[i].n;
         k++) {
      item_free(&catalog->filters[i].items[k]);
    }

    free(catalog->filters[i].items);
  }

  for (int k = 0; catalog->adjust && k < catalog->nadjust; k++) {
    item_free(&catalog->adjust[k]);
  }

  free(catalog->filters);
  free(catalog->adjust);
  memset(catalog, 0, sizeof *catalog);
}

CTUI_WM_PHOTO_ITEM *ctui_wm_photo_catalog_find(CTUI_WM_PHOTO_CATALOG *catalog,
                                               const char *id) {
  for (int i = 0; i < catalog->nfilters; i++) {
    for (int k = 0; k < catalog->filters[i].n; k++) {
      if (!strcmp(catalog->filters[i].items[k].id, id)) {
        return &catalog->filters[i].items[k];
      }
    }
  }

  for (int k = 0; k < catalog->nadjust; k++) {
    if (!catalog->adjust[k].sep && !strcmp(catalog->adjust[k].id, id)) {
      return &catalog->adjust[k];
    }
  }

  return NULL;
}

void ctui_wm_photo_item_reset(CTUI_WM_PHOTO_ITEM *item) {
  for (int i = 0; i < item->nparams; i++) {
    item->params[i].value = item->params[i].def;
  }
}

static void param_value(CTUI_BUF *buf, const CTUI_WM_PHOTO_PARAM *param) {
  switch (param->kind) {
  case CTUI_WM_PHOTO_NUM:
    ctui_buf_printf(buf, "%.10g", param->value);
    break;
  case CTUI_WM_PHOTO_BOOL:
    ctui_buf_printf(buf, "%s", param->value != 0 ? "true" : "false");
    break;
  case CTUI_WM_PHOTO_CHOICE: {
    int i = (int)param->value;
    ctui_json_quote(buf,
                    i >= 0 && i < param->nchoices ? param->choice[i][0] : "");
    break;
  }
  }
}

int ctui_wm_photo_item_json(const CTUI_WM_PHOTO_ITEM *item, CTUI_BUF *out) {
  out->len = 0;
  if (!item) {
    return -1;
  }

  CTUI_JSON *json = ctui_json_parse(item->base ? item->base : "", NULL, 0);
  if (!json || json->type != CTUI_JSON_OBJECT) {
    ctui_json_free(json);
    return -1;
  }

  unsigned char used[256] = {0};
  ctui_buf_add(out, "{", 1);
  int first = 1;

  for (int i = 0; i < json->count; i++) {
    if (!first) {
      ctui_buf_add(out, ",", 1);
    }

    first = 0;
    ctui_json_quote(out, json->keys[i]);
    ctui_buf_add(out, ":", 1);
    const CTUI_WM_PHOTO_PARAM *param = NULL;

    for (int k = 0; k < item->nparams && k < 256; k++) {
      if (!strcmp(item->params[k].key, json->keys[i])) {
        param = &item->params[k];
        used[k] = 1;
        break;
      }
    }

    if (param) {
      param_value(out, param);
    }

    else {
      ctui_json_write(out, &json->items[i]);
    }
  }

  for (int k = 0; k < item->nparams && k < 256; k++) {
    if (!used[k]) {
      if (!first) {
        ctui_buf_add(out, ",", 1);
      }

      first = 0;
      ctui_json_quote(out, item->params[k].key);
      ctui_buf_add(out, ":", 1);
      param_value(out, &item->params[k]);
    }
  }

  ctui_buf_add(out, "}", 1);
  ctui_json_free(json);
  return 0;
}

/* decimals a step shows with */
static int decimals(double step) {
  int digits = 0;
  while (digits < 4 && fabs(step - round(step)) > 1e-9) {
    step *= 10;
    digits++;
  }

  return digits;
}

void ctui_wm_photo_param_text(const CTUI_WM_PHOTO_PARAM *param, char *out,
                              size_t cap) {
  switch (param->kind) {
  case CTUI_WM_PHOTO_NUM:
    snprintf(out, cap, "%.*f", decimals(param->step), param->value);
    break;
  case CTUI_WM_PHOTO_BOOL:
    snprintf(out, cap, "%s", param->value != 0 ? "on" : "off");
    break;
  case CTUI_WM_PHOTO_CHOICE: {
    int i = (int)param->value;
    snprintf(out, cap, "%s",
             i >= 0 && i < param->nchoices ? param->choice[i][1] : "");
    break;
  }
  }
}

double ctui_wm_photo_param_snap(const CTUI_WM_PHOTO_PARAM *param,
                                double value) {
  if (param->kind != CTUI_WM_PHOTO_NUM) {
    value = round(value);
  }

  else if (param->step > 0) {
    value =
        param->min + round((value - param->min) / param->step) * param->step;
  }

  if (value < param->min) {
    value = param->min;
  }

  if (value > param->max) {
    value = param->max;
  }

  return value;
}

CTUI_WM_PHOTO_PARAM ctui_wm_photo_param_num(const char *key, const char *label,
                                            double min, double max, double def,
                                            double step, const char *unit) {
  CTUI_WM_PHOTO_PARAM param = {.kind = CTUI_WM_PHOTO_NUM,
                               .min = min,
                               .max = max,
                               .def = def,
                               .value = def,
                               .step = step};
  copy(param.key, sizeof param.key, key);
  copy(param.label, sizeof param.label, label);
  copy(param.unit, sizeof param.unit, unit);

  return param;
}

CTUI_WM_PHOTO_PARAM ctui_wm_photo_param_bool(const char *key, const char *label,
                                             int def) {
  CTUI_WM_PHOTO_PARAM param = {
      .kind = CTUI_WM_PHOTO_BOOL, .max = 1, .def = def != 0, .value = def != 0};
  copy(param.key, sizeof param.key, key);
  copy(param.label, sizeof param.label, label);

  return param;
}

CTUI_WM_PHOTO_PARAM ctui_wm_photo_param_choice(const char *key,
                                               const char *label,
                                               const char *const *choices) {
  CTUI_WM_PHOTO_PARAM param = {.kind = CTUI_WM_PHOTO_CHOICE};
  copy(param.key, sizeof param.key, key);
  copy(param.label, sizeof param.label, label);

  for (int i = 0; choices && choices[i] && choices[i + 1] &&
                  param.nchoices < CTUI_WM_PHOTO_CHOICES;
       i += 2) {
    copy(param.choice[param.nchoices][0], sizeof param.choice[0][0],
         choices[i]);
    copy(param.choice[param.nchoices][1], sizeof param.choice[0][1],
         choices[i + 1]);
    param.nchoices++;
  }

  param.max = param.nchoices > 0 ? param.nchoices - 1 : 0;
  return param;
}
