/* strcasecmp() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/weather.h"

#include "base/config.h"
#include "base/plugin.h"
#include "base/spawn.h"
#include "widgets/drawn.h"
#include "widgets/icon.h"
#include "xdg/icons.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define CTUI_WM_WEATHER_TICK_MS 15000
#define CTUI_WM_WEATHER_RETRY_S 60
#define CTUI_WM_WEATHER_TIMEOUT_MS 20000

/* the kitty image ids the pixel graphs use, a block of MAX_DAYS per
 * widget (backdrop.c, art.c and the viz plugin have their own ranges) */
#define CTUI_WM_WEATHER_FIRST_ID 0x3E0000u

/* rain amount that fills a graph's height (mm/h: heavy rain); below it
 * the bar follows the square root, so drizzle still shows */
#define CTUI_WM_WEATHER_FULL_MM 5.0f

CTUI_WM_WEATHER ctui_wm_weather_make(void) {
  static unsigned int next_id = CTUI_WM_WEATHER_FIRST_ID;
  unsigned int id = next_id;
  next_id += CTUI_WM_WEATHER_MAX_DAYS;
  return (CTUI_WM_WEATHER){.days = 5,
                           .refresh_min = 30,
                           .fg = CTUI_COLOR_DEFAULT,
                           .bg = CTUI_COLOR_DEFAULT,
                           .dim_fg = CTUI_COLOR_BLUE,
                           .code = -1,
                           .hour = -1,
                           .pid = -1,
                           .fd = -1,
                           .image_id = id};
}

/* --- open-meteo: URLs and replies --- */

/* s percent-encoded (every byte but RFC 3986's unreserved ones) */
static void url_encode(CTUI_WM_BUF *out, const char *s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || strchr("-_.~", c)) {
      ctui_wm_buf_add(out, (const char *)&c, 1);
    } else {
      ctui_wm_buf_printf(out, "%%%02X", c);
    }
  }
}

/* "Springfield, US": the name before the comma, the qualifier after it
 * (trimmed; "" if none) */
static size_t split_location(const char *loc, const char **qual) {
  const char *comma = strchr(loc, ',');
  if (!comma) {
    *qual = "";
    return strlen(loc);
  }
  const char *q = comma + 1;
  while (*q == ' ') {
    q++;
  }
  *qual = q;
  size_t n = (size_t)(comma - loc);
  while (n > 0 && loc[n - 1] == ' ') {
    n--;
  }
  return n;
}

void ctui_wm_weather_url(const CTUI_WM_WEATHER *w, CTUI_WM_BUF *out) {
  if (!w->have_coords) {
    const char *qual;
    size_t n = split_location(w->location, &qual);
    ctui_wm_buf_printf(out, "https://geocoding-api.open-meteo.com/v1/search"
                            "?name=");
    url_encode(out, w->location, n);
    ctui_wm_buf_printf(out, "&count=%d&language=en&format=json",
                       qual[0] ? 10 : 1);
    return;
  }
  int days = w->days > 0 ? w->days : 1;
  ctui_wm_buf_printf(
      out,
      "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
      "&current=temperature_2m,apparent_temperature,relative_humidity_2m,"
      "weather_code,wind_speed_10m,wind_direction_10m,is_day"
      "&daily=weather_code,temperature_2m_max,temperature_2m_min,"
      "precipitation_probability_max&hourly=precipitation_probability,"
      "precipitation,temperature_2m"
      "&timezone=auto&forecast_days=%d%s",
      w->lat, w->lon, days,
      w->imperial ? "&temperature_unit=fahrenheit&wind_speed_unit=mph" : "");
}

static int fail(CTUI_WM_WEATHER *w, const char *why) {
  snprintf(w->error, sizeof w->error, "%s", why);
  return -1;
}

static int matches(const CTUI_WM_JSON *r, const char *qual) {
  static const char *const keys[] = {"country_code", "country", "admin1",
                                     "admin2"};
  for (size_t i = 0; i < sizeof keys / sizeof *keys; i++) {
    const char *v = ctui_wm_json_str(ctui_wm_json_get(r, keys[i]), NULL);
    if (v && strcasecmp(v, qual) == 0) {
      return 1;
    }
  }
  return 0;
}

int ctui_wm_weather_geocode(CTUI_WM_WEATHER *w, const char *reply) {
  char err[128];
  CTUI_WM_JSON *doc = ctui_wm_json_parse(reply, err, sizeof err);
  if (!doc) {
    return fail(w, "bad reply");
  }
  const CTUI_WM_JSON *results = ctui_wm_json_get(doc, "results");
  const CTUI_WM_JSON *pick = NULL;
  if (results && results->type == CTUI_WM_JSON_ARRAY && results->count) {
    const char *qual;
    split_location(w->location, &qual);
    pick = &results->items[0];
    for (int i = 0; qual[0] && i < results->count; i++) {
      if (matches(&results->items[i], qual)) {
        pick = &results->items[i];
        break;
      }
    }
  }
  const CTUI_WM_JSON *lat = ctui_wm_json_get(pick, "latitude");
  const CTUI_WM_JSON *lon = ctui_wm_json_get(pick, "longitude");
  if (!lat || lat->type != CTUI_WM_JSON_NUMBER || !lon ||
      lon->type != CTUI_WM_JSON_NUMBER) {
    char why[128];
    snprintf(why, sizeof why, "no place \"%s\"", w->location);
    ctui_wm_json_free(doc);
    return fail(w, why);
  }
  w->lat = lat->number;
  w->lon = lon->number;
  w->have_coords = 1;
  snprintf(w->place, sizeof w->place, "%s",
           ctui_wm_json_str(ctui_wm_json_get(pick, "name"), w->location));
  ctui_wm_json_free(doc);
  return 0;
}

static int round_num(const CTUI_WM_JSON *v, int fallback) {
  if (!v || v->type != CTUI_WM_JSON_NUMBER) {
    return fallback;
  }
  return (int)lround(v->number);
}

/* array[i] of a daily series, NULL past its end */
static const CTUI_WM_JSON *at(const CTUI_WM_JSON *arr, int i) {
  if (!arr || arr->type != CTUI_WM_JSON_ARRAY || i >= arr->count) {
    return NULL;
  }
  return &arr->items[i];
}

int ctui_wm_weather_load(CTUI_WM_WEATHER *w, const char *reply, time_t now) {
  char err[128];
  CTUI_WM_JSON *doc = ctui_wm_json_parse(reply, err, sizeof err);
  if (!doc) {
    return fail(w, "bad reply");
  }
  const CTUI_WM_JSON *cur = ctui_wm_json_get(doc, "current");
  const CTUI_WM_JSON *temp = ctui_wm_json_get(cur, "temperature_2m");
  if (!temp || temp->type != CTUI_WM_JSON_NUMBER) {
    /* open-meteo's own errors: {"error":true,"reason":"..."} */
    const char *reason =
        ctui_wm_json_str(ctui_wm_json_get(doc, "reason"), "bad reply");
    fail(w, reason);
    ctui_wm_json_free(doc);
    return -1;
  }
  w->temp = round_num(temp, 0);
  w->feels = round_num(ctui_wm_json_get(cur, "apparent_temperature"), w->temp);
  w->humidity = round_num(ctui_wm_json_get(cur, "relative_humidity_2m"), -1);
  w->code = round_num(ctui_wm_json_get(cur, "weather_code"), -1);
  w->is_day = round_num(ctui_wm_json_get(cur, "is_day"), 1);
  w->wind = round_num(ctui_wm_json_get(cur, "wind_speed_10m"), -1);
  w->wind_dir = round_num(ctui_wm_json_get(cur, "wind_direction_10m"), -1);
  const char *now_s = ctui_wm_json_str(ctui_wm_json_get(cur, "time"), "");
  int y, mo, d, h;
  w->hour = sscanf(now_s, "%d-%d-%dT%d", &y, &mo, &d, &h) == 4 ? h : -1;

  const CTUI_WM_JSON *units = ctui_wm_json_get(doc, "current_units");
  snprintf(w->temp_unit, sizeof w->temp_unit, "%s",
           ctui_wm_json_str(ctui_wm_json_get(units, "temperature_2m"), "°"));
  const char *wind_unit =
      ctui_wm_json_str(ctui_wm_json_get(units, "wind_speed_10m"), "");
  /* open-meteo spells it "mp/h" */
  snprintf(w->wind_unit, sizeof w->wind_unit, "%s",
           strcmp(wind_unit, "mp/h") == 0 ? "mph" : wind_unit);

  const CTUI_WM_JSON *daily = ctui_wm_json_get(doc, "daily");
  const CTUI_WM_JSON *dates = ctui_wm_json_get(daily, "time");
  const CTUI_WM_JSON *code = ctui_wm_json_get(daily, "weather_code");
  const CTUI_WM_JSON *tmax = ctui_wm_json_get(daily, "temperature_2m_max");
  const CTUI_WM_JSON *tmin = ctui_wm_json_get(daily, "temperature_2m_min");
  const CTUI_WM_JSON *rain =
      ctui_wm_json_get(daily, "precipitation_probability_max");
  w->day_count = 0;
  for (int i = 0; w->day_count < CTUI_WM_WEATHER_MAX_DAYS; i++) {
    const char *date = ctui_wm_json_str(at(dates, i), NULL);
    if (!date) {
      break;
    }
    CTUI_WM_WEATHER_DAY *d = &w->day[w->day_count];
    if (sscanf(date, "%d-%d-%d", &d->year, &d->month, &d->mday) != 3 ||
        d->year < 1 || d->year > 9999 || d->month < 1 || d->month > 12 ||
        d->mday < 1 || d->mday > 31) {
      continue;
    }
    d->code = round_num(at(code, i), -1);
    d->tmax = round_num(at(tmax, i), 0);
    d->tmin = round_num(at(tmin, i), 0);
    d->precip = round_num(at(rain, i), -1);
    memset(d->rain, -1, sizeof d->rain);
    for (int h = 0; h < 24; h++) {
      d->mm[h] = d->temp[h] = NAN;
    }
    w->day_count++;
  }
  /* "2026-09-25T14:00" -> day[date].rain[14] */
  const CTUI_WM_JSON *hourly = ctui_wm_json_get(doc, "hourly");
  const CTUI_WM_JSON *hours = ctui_wm_json_get(hourly, "time");
  const CTUI_WM_JSON *chance =
      ctui_wm_json_get(hourly, "precipitation_probability");
  const CTUI_WM_JSON *amount = ctui_wm_json_get(hourly, "precipitation");
  const CTUI_WM_JSON *temps = ctui_wm_json_get(hourly, "temperature_2m");
  for (int i = 0, k = 0; k < w->day_count; i++) {
    const char *t = ctui_wm_json_str(at(hours, i), NULL);
    if (!t) {
      break;
    }
    int hy, hm, hd, hh;
    if (sscanf(t, "%d-%d-%dT%d", &hy, &hm, &hd, &hh) != 4 || hh < 0 ||
        hh > 23) {
      continue;
    }
    while (k < w->day_count && (w->day[k].year != hy || w->day[k].month != hm ||
                                w->day[k].mday != hd)) {
      k++;
    }
    if (k >= w->day_count) {
      break;
    }
    int p = round_num(at(chance, i), -1);
    if (p >= 0) {
      w->day[k].rain[hh] = (signed char)(p > 100 ? 100 : p);
    }
    const CTUI_WM_JSON *mm = at(amount, i), *temp = at(temps, i);
    if (mm && mm->type == CTUI_WM_JSON_NUMBER) {
      w->day[k].mm[hh] = (float)mm->number;
    }
    if (temp && temp->type == CTUI_WM_JSON_NUMBER) {
      w->day[k].temp[hh] = (float)temp->number;
    }
  }
  ctui_wm_json_free(doc);

  if (!w->place[0] || w->title) {
    if (w->title) {
      snprintf(w->place, sizeof w->place, "%s", w->title);
    } else {
      snprintf(w->place, sizeof w->place, "%.2f, %.2f", w->lat, w->lon);
    }
  }
  w->loaded = 1;
  w->updated = now;
  w->error[0] = '\0';
  return 0;
}

/* WMO 4677 as open-meteo uses it. The glyphs are all text-presentation
 * (1 column) so they line up and take the color; sky: the parts of the
 * drawn one (look/picto.h), the sun a moon at night. */
#define SUN CTUI_WM_SKY_SUN
#define PEEK CTUI_WM_SKY_PEEK
#define CLOUD CTUI_WM_SKY_CLOUD
#define DRIZZLE CTUI_WM_SKY_DRIZZLE
#define RAIN CTUI_WM_SKY_RAIN
#define HEAVY CTUI_WM_SKY_HEAVY
#define SNOW CTUI_WM_SKY_SNOW
#define BOLT CTUI_WM_SKY_BOLT
static const struct {
  int code;
  const char *glyph, *text;
  unsigned char color;
  unsigned sky;
} WMO[] = {
    {0, "☀", "Clear", CTUI_COLOR_YELLOW, SUN},
    {1, "🌤", "Mainly clear", CTUI_COLOR_YELLOW, SUN | CTUI_WM_SKY_CLOUDLET},
    {2, "🌥", "Partly cloudy", CTUI_COLOR_DEFAULT, SUN | PEEK | CLOUD},
    {3, "☁", "Overcast", CTUI_COLOR_DEFAULT, CLOUD},
    {45, "🌫", "Fog", CTUI_COLOR_DEFAULT, CTUI_WM_SKY_FOG},
    {48, "🌫", "Rime fog", CTUI_COLOR_DEFAULT, CTUI_WM_SKY_FOG},
    {51, "🌦", "Light drizzle", CTUI_COLOR_BLUE, CLOUD | DRIZZLE},
    {53, "🌦", "Drizzle", CTUI_COLOR_BLUE, CLOUD | DRIZZLE},
    {55, "🌦", "Dense drizzle", CTUI_COLOR_BLUE, CLOUD | RAIN},
    {56, "🌧", "Freezing drizzle", CTUI_COLOR_CYAN, CLOUD | DRIZZLE | SNOW},
    {57, "🌧", "Freezing drizzle", CTUI_COLOR_CYAN, CLOUD | DRIZZLE | SNOW},
    {61, "🌧", "Light rain", CTUI_COLOR_BLUE, CLOUD | RAIN},
    {63, "🌧", "Rain", CTUI_COLOR_BLUE, CLOUD | RAIN},
    {65, "🌧", "Heavy rain", CTUI_COLOR_BLUE, CLOUD | RAIN | HEAVY},
    {66, "🌧", "Freezing rain", CTUI_COLOR_CYAN, CLOUD | DRIZZLE | SNOW},
    {67, "🌧", "Freezing rain", CTUI_COLOR_CYAN, CLOUD | DRIZZLE | SNOW},
    {71, "🌨", "Light snow", CTUI_COLOR_WHITE, CLOUD | SNOW},
    {73, "🌨", "Snow", CTUI_COLOR_WHITE, CLOUD | SNOW},
    {75, "🌨", "Heavy snow", CTUI_COLOR_WHITE, CLOUD | SNOW},
    {77, "🌨", "Snow grains", CTUI_COLOR_WHITE, CLOUD | SNOW},
    {80, "🌦", "Light showers", CTUI_COLOR_BLUE, SUN | PEEK | CLOUD | DRIZZLE},
    {81, "🌦", "Showers", CTUI_COLOR_BLUE, SUN | PEEK | CLOUD | RAIN},
    {82, "🌧", "Heavy showers", CTUI_COLOR_BLUE, CLOUD | RAIN | HEAVY},
    {85, "🌨", "Snow showers", CTUI_COLOR_WHITE, SUN | PEEK | CLOUD | SNOW},
    {86, "🌨", "Snow showers", CTUI_COLOR_WHITE, SUN | PEEK | CLOUD | SNOW},
    {95, "🌩", "Thunderstorm", CTUI_COLOR_MAGENTA, CLOUD | BOLT},
    {96, "⛈", "Thunderstorm, hail", CTUI_COLOR_MAGENTA, CLOUD | BOLT | RAIN},
    {99, "⛈", "Thunderstorm, hail", CTUI_COLOR_MAGENTA, CLOUD | BOLT | RAIN},
};
#undef SUN
#undef PEEK
#undef CLOUD
#undef DRIZZLE
#undef RAIN
#undef HEAVY
#undef SNOW
#undef BOLT

void ctui_wm_weather_describe(int code, int is_day, const char **glyph,
                              const char **text, unsigned char *color) {
  *glyph = "?";
  *text = "";
  *color = CTUI_COLOR_DEFAULT;
  for (size_t i = 0; i < sizeof WMO / sizeof *WMO; i++) {
    if (WMO[i].code == code) {
      *glyph = WMO[i].glyph;
      *text = WMO[i].text;
      *color = WMO[i].color;
      break;
    }
  }
  if (!is_day && code >= 0 && code <= 1) {
    *glyph = "☾";
    *color = CTUI_COLOR_DEFAULT;
  }
}

unsigned ctui_wm_weather_sky(int code, int is_day) {
  for (size_t i = 0; i < sizeof WMO / sizeof *WMO; i++) {
    if (WMO[i].code == code) {
      unsigned sky = WMO[i].sky;
      if (!is_day && (sky & CTUI_WM_SKY_SUN)) {
        sky = (sky & ~(unsigned)CTUI_WM_SKY_SUN) | CTUI_WM_SKY_MOON;
      }
      return sky;
    }
  }
  return 0;
}

/* --- rendering --- */

/* the glyph in a 2-column cell, whatever its own width; in a look the
 * sky drawn over both. The column after it and a space. */
static int put_glyph(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                     int code, int is_day, unsigned char bg) {
  const char *glyph, *text;
  unsigned char color;
  ctui_wm_weather_describe(code, is_day, &glyph, &text, &color);
  unsigned sky = ctui_wm_weather_sky(code, is_day);
  int w =
      sky ? ctui_wm_drawn_picto(self, comp, row, col, CTUI_WM_PICTO_SKY,
                                (int)sky, 1, 0, NULL, self->w - col, color, bg)
          : 0;
  if (!w) {
    ctui_widget_puts_cut(self, comp, row, col, glyph, self->w - col, color, bg);
    return col + 2;
  }
  return col + w + 1;
}

/* Sakamoto's day of the week, 0 = Sunday */
static int weekday(int y, int m, int d) {
  static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  if (m < 1 || m > 12) {
    return 0;
  }
  y -= m < 3;
  /* C's % keeps the sign: a negative sum would index before names[] */
  return ((y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7 + 7) % 7;
}

static const char *compass(int deg) {
  static const char *const dirs[] = {"N", "NE", "E", "SE",
                                     "S", "SW", "W", "NW"};
  return dirs[((deg % 360 + 360) % 360 * 2 + 45) / 90 % 8];
}

static void render_header(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_WEATHER *w) {
  char when[16] = "";
  struct tm tm;
  if (localtime_r(&w->updated, &tm)) {
    strftime(when, sizeof when, "%H:%M", &tm);
  }
  if (w->error[0]) {
    strcat(when, " !");
  }
  int ww = (int)strlen(when);
  int room = self->w - ww - 1;
  ctui_widget_puts_cut(self, comp, 0, 0, w->place, room > 0 ? room : self->w,
                       w->fg, w->bg);
  if (room > 0) {
    ctui_widget_puts_cut(self, comp, 0, self->w - ww, when, ww, w->dim_fg,
                         w->bg);
  }
}

/* the day's hourly rain chances squeezed into cols cells from col: each
 * cell the highest chance of its hours, as a bar ▁..█ on a slate-to-blue
 * ramp; hours before `now` (today's) dimmed. Nothing when no hour is
 * known. */
static void put_rain(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                     int cols, const CTUI_WM_WEATHER_DAY *d, int now,
                     unsigned char bg) {
  static const uint32_t bars[] = {0x2581, 0x2582, 0x2583, 0x2584,
                                  0x2585, 0x2586, 0x2587, 0x2588};
  int known = 0;
  for (int h = 0; h < 24; h++) {
    known |= d->rain[h] >= 0;
  }
  if (cols < 6 || !known) {
    return;
  }
  for (int c = 0; c < cols; c++) {
    int h0 = c * 24 / cols, h1 = (c + 1) * 24 / cols;
    h1 = h1 > h0 ? h1 : h0 + 1;
    int p = -1;
    for (int h = h0; h < h1; h++) {
      p = d->rain[h] > p ? d->rain[h] : p;
    }
    if (p < 0) {
      continue;
    }
    /* 0 %: the lowest bar, faint, so the day's span stays visible */
    int lvl = p ? 1 + (p * 7 + 50) / 100 : 0;
    int r = 96 + (40 - 96) * p / 100, g = 108 + (150 - 108) * p / 100,
        b = 128 + (255 - 128) * p / 100;
    if (!p) {
      r = g = b = 72;
    }
    if (h1 <= now) {
      r /= 2, g /= 2, b /= 2;
    }
    ctui_widget_putc_rgb_fg(self, comp, row, col + c, bars[lvl ? lvl - 1 : 0],
                            (unsigned char)r, (unsigned char)g,
                            (unsigned char)b, bg);
  }
}

/* --- the pixel graphs --- */

int ctui_wm_weather_temp_range(const CTUI_WM_WEATHER *w, int n, float *lo,
                               float *hi) {
  int known = 0;
  for (int i = 0; i < n && i < w->day_count; i++) {
    for (int h = 0; h < 24; h++) {
      float t = w->day[i].temp[h];
      if (isnan(t)) {
        continue;
      }
      *lo = known && *lo < t ? *lo : t;
      *hi = known && *hi > t ? *hi : t;
      known = 1;
    }
  }
  return known ? 0 : -1;
}

/* the text graph's slate-to-blue ramp for a chance of rain */
static void rain_rgb(int p, unsigned char rgb[3]) {
  p = p < 0 ? 50 : p;
  rgb[0] = (unsigned char)(96 + (40 - 96) * p / 100);
  rgb[1] = (unsigned char)(108 + (150 - 108) * p / 100);
  rgb[2] = (unsigned char)(128 + (255 - 128) * p / 100);
}

static void paint_px(unsigned char *rgba, int pw, int ph, int x, int y,
                     const unsigned char rgb[3], int dim) {
  if (x < 0 || y < 0 || x >= pw || y >= ph) {
    return;
  }
  unsigned char *p = rgba + ((size_t)y * (size_t)pw + (size_t)x) * 4;
  for (int c = 0; c < 3; c++) {
    p[c] = dim ? rgb[c] / 2 : rgb[c];
  }
  p[3] = 255;
}

void ctui_wm_weather_paint(const CTUI_WM_WEATHER *w, int i, int now, float lo,
                           float hi, unsigned char *rgba, int pw, int ph) {
  static const unsigned char dry[3] = {72, 72, 72}, warm[3] = {255, 176, 80};
  memset(rgba, 0, (size_t)pw * (size_t)ph * 4);
  const CTUI_WM_WEATHER_DAY *d = &w->day[i];
  for (int h = 0; h < 24; h++) {
    int x0 = h * pw / 24, x1 = (h + 1) * pw / 24;
    if (x1 - x0 >= 3) {
      x1--; /* a gap between the bars */
    }
    int p = d->rain[h];
    float mm = d->mm[h];
    if (p < 0 && isnan(mm)) {
      continue;
    }
    unsigned char rgb[3];
    rain_rgb(p, rgb);
    int top = ph - 1; /* dry: the baseline, faint when it's 0 % */
    if (!isnan(mm) && mm > 0.0f) {
      float f =
          sqrtf((mm < CTUI_WM_WEATHER_FULL_MM ? mm : CTUI_WM_WEATHER_FULL_MM) /
                CTUI_WM_WEATHER_FULL_MM);
      int bar = (int)lroundf(f * (float)ph);
      top = ph - (bar < 2 ? 2 : bar);
    }
    for (int y = top; y < ph; y++) {
      for (int x = x0; x < x1; x++) {
        paint_px(rgba, pw, ph, x, y, p == 0 && top == ph - 1 ? dry : rgb,
                 h < now);
      }
    }
  }
  /* the temperature through the hours' middles, flat out to the edges,
   * two px thick, 2 px clear of the top (the row above) and above the
   * baseline; the column's hour decides the dimming */
  float span = hi - lo;
  int prev = -1;
  for (int x = 0; x < pw; x++) {
    float at = ((float)x + 0.5f) * 24.0f / (float)pw - 0.5f;
    int h0 = (int)floorf(at), h1 = h0 + 1;
    h0 = h0 < 0 ? 0 : h0 > 23 ? 23 : h0;
    h1 = h1 < 0 ? 0 : h1 > 23 ? 23 : h1;
    float t0 = d->temp[h0], t1 = d->temp[h1];
    if (isnan(t0) || isnan(t1)) {
      prev = -1;
      continue;
    }
    float k = at - floorf(at);
    k = at < 0.0f ? 0.0f : at > 23.0f ? 1.0f : k;
    float t = t0 + (t1 - t0) * k;
    float f = span >= 1.0f ? (t - lo) / span : 0.5f;
    int room = ph - 5 > 0 ? ph - 5 : 0;
    int y = (ph - 5 > 0 ? 2 : 0) + (int)lroundf((1.0f - f) * (float)room);
    int y0 = prev < 0 ? y : prev < y ? prev + 1 : prev > y ? prev - 1 : y;
    int a = y0 < y ? y0 : y, b = y0 < y ? y : y0;
    int dim = (x * 24 / pw) < now;
    for (int yy = a; yy <= b; yy++) {
      paint_px(rgba, pw, ph, x, yy, warm, dim);
      paint_px(rgba, pw, ph, x, yy + 1, warm, dim);
    }
    prev = y;
  }
}

/* where day i's graph goes in a w-wide row: its first column, and its
 * width into *cols (it ends where the widest percentage, 100%, would
 * start) */
static int graph_at(const CTUI_WM_WEATHER *w, int i, int width, int *cols) {
  char lo[16], hi[16];
  snprintf(lo, sizeof lo, "%3d°", w->day[i].tmin);
  snprintf(hi, sizeof hi, " %3d°", w->day[i].tmax);
  int col = 8 + ctui_utf8_width(lo) + ctui_utf8_width(hi) + 2;
  *cols = width - 5 - col;
  return col;
}

/* (re)places the pixel graphs of the first n days when the forecast, the
 * width or the cell size changed; graph_cols[] then says which are shown */
static void place_graphs(CTUI_WIDGET *self, CTUI_WM_WEATHER *w, int n) {
  struct winsize ws;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) != 0 || !ws.ws_col || !ws.ws_row ||
      !ws.ws_xpixel || !ws.ws_ypixel) {
    return;
  }
  int cw = ws.ws_xpixel / ws.ws_col, ch = ws.ws_ypixel / ws.ws_row;
  if (w->drawn == w->updated && w->drawn_w == self->w && w->drawn_cw == cw &&
      w->drawn_ch == ch && w->drawn_rows == n) {
    return;
  }
  w->drawn = w->updated;
  w->drawn_w = self->w;
  w->drawn_cw = cw;
  w->drawn_ch = ch;
  w->drawn_rows = n;
  memset(w->graph_cols, 0, sizeof w->graph_cols);
  float lo, hi;
  if (ctui_wm_weather_temp_range(w, n, &lo, &hi) != 0) {
    lo = hi = 0.0f;
  }
  char dir[4096], cwd[4096], path[8192];
  snprintf(dir, sizeof dir, "%s", ctui_wm_runtime_dir());
  mkdir(dir, 0700);
  const char *zone = getcwd(cwd, sizeof cwd) ? strrchr(cwd, '/') : NULL;
  zone = zone && zone[1] ? zone + 1 : "zone";
  for (int i = 0; i < n; i++) {
    int cols;
    graph_at(w, i, self->w, &cols);
    if (cols < 6) {
      continue;
    }
    int pw = cols * cw, ph = ch;
    unsigned char *rgba = malloc((size_t)pw * (size_t)ph * 4);
    ctui_wm_weather_paint(w, i, i == 0 ? w->hour : -1, lo, hi, rgba, pw, ph);
    unsigned int id = w->image_id + (unsigned)i;
    snprintf(path, sizeof path, "%s/weather-%s-%x.png", dir, zone, id);
    if (ctui_wm_icons_write_png(path, rgba, pw, ph) == 0) {
      ctui_gfx_kitty_place_file(id, path, cols, 1);
      w->graph_cols[i] = cols;
    } else {
      ctui_logf(E_WRN, "[CTUI_WM:WEATHER] - can't write %s\n", path);
    }
    free(rgba);
  }
}

static void render_day(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_WEATHER *w, int row, int i) {
  static const char *const names[] = {"Sun", "Mon", "Tue", "Wed",
                                      "Thu", "Fri", "Sat"};
  const CTUI_WM_WEATHER_DAY *d = &w->day[i];
  ctui_widget_puts_cut(self, comp, row, 0,
                       i == 0 ? "Today"
                              : names[weekday(d->year, d->month, d->mday)],
                       self->w, w->fg, w->bg);
  put_glyph(self, comp, row, 6, d->code, 1, w->bg);
  char lo[16], hi[16];
  snprintf(lo, sizeof lo, "%3d°", d->tmin);
  snprintf(hi, sizeof hi, " %3d°", d->tmax);
  int col = 8;
  col += ctui_widget_puts_cut(self, comp, row, col, lo, self->w - col,
                              w->dim_fg, w->bg);
  col += ctui_widget_puts_cut(self, comp, row, col, hi, self->w - col, w->fg,
                              w->bg);
  int cols, gcol = graph_at(w, i, self->w, &cols);
  if (w->pixels && ctui_wm_icon_enabled() && w->graph_cols[i] == cols &&
      cols >= 6) {
    ctui_widget_put_kitty_placeholder(
        self, comp, row, gcol, w->image_id + (unsigned)i, cols, 1, w->bg);
  } else {
    put_rain(self, comp, row, gcol, cols, d, i == 0 ? w->hour : -1, w->bg);
  }
  if (d->precip > 0) {
    char p[16];
    snprintf(p, sizeof p, "%d%%", d->precip);
    int pw = (int)strlen(p);
    if (col + 2 + pw <= self->w) {
      ctui_widget_puts_cut(self, comp, row, self->w - pw, p, pw, w->dim_fg,
                           w->bg);
    }
  }
}

void ctui_wm_weather_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_WEATHER *w = self->widget_data;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  if (!w->loaded) {
    const char *msg = w->error[0] ? w->error : "weather…";
    if (self->h < 2) {
      ctui_widget_puts_cut(self, comp, 0, 0, msg, self->w, w->dim_fg, w->bg);
      return;
    }
    ctui_widget_puts_cut(self, comp, 0, 0,
                         w->location ? w->location
                                     : (w->title ? w->title : "weather"),
                         self->w, w->fg, w->bg);
    ctui_widget_puts_cut(self, comp, 1, 0, msg, self->w, w->dim_fg, w->bg);
    return;
  }

  const char *glyph, *text;
  unsigned char color;
  ctui_wm_weather_describe(w->code, w->is_day, &glyph, &text, &color);
  char temp[32];
  snprintf(temp, sizeof temp, "%d%s", w->temp, w->temp_unit);
  if (self->h < 2) {
    /* ☁ 17°C */
    int tx = put_glyph(self, comp, 0, 0, w->code, w->is_day, w->bg);
    ctui_widget_puts_cut(self, comp, 0, tx, temp, self->w - tx,
                         w->error[0] ? w->dim_fg : w->fg, w->bg);
    return;
  }

  render_header(self, comp, w);
  /* ☁ 17°C  Overcast */
  int tx = put_glyph(self, comp, 1, 0, w->code, w->is_day, w->bg);
  int col = tx + ctui_widget_puts_cut(self, comp, 1, tx, temp, self->w - tx,
                                      w->fg, w->bg);
  ctui_widget_puts_cut(self, comp, 1, col + 2, text, self->w - col - 2, w->fg,
                       w->bg);
  int row = 2;
  if (self->h > row) {
    /* feels 15°  💧 50%  4 km/h SW; in a look the drop drawn where 💧
     * was (as wide), the text either side */
    CTUI_WM_BUF head = {0}, tail = {0};
    int drop = 0; /* the drawn drop's column, 0: none */
    ctui_wm_buf_printf(&head, "feels %d°", w->feels);
    if (w->humidity >= 0) {
      ctui_wm_buf_add(&head, "  ", 2);
      int at = ctui_utf8_width(head.s);
      if (ctui_wm_drawn_picto(self, comp, row, at, CTUI_WM_PICTO_DROP, 0, 0, 0,
                              NULL, self->w - at, w->dim_fg, w->bg)) {
        drop = at;
      } else {
        ctui_wm_buf_add(&head, "💧", strlen("💧"));
      }
      ctui_wm_buf_printf(&tail, "%d%%", w->humidity);
    }
    if (w->wind >= 0) {
      ctui_wm_buf_printf(&tail, "  %d %s", w->wind, w->wind_unit);
      if (w->wind_dir >= 0 && w->wind > 0) {
        ctui_wm_buf_printf(&tail, " %s", compass(w->wind_dir));
      }
    }
    int col = ctui_widget_puts_cut(self, comp, row, 0, head.s, self->w,
                                   w->dim_fg, w->bg);
    col = drop ? drop + CTUI_WM_DRAWN_PICTO_COLS : col;
    if (tail.s && col < self->w) {
      ctui_widget_puts_cut(self, comp, row, col, tail.s, self->w - col,
                           w->dim_fg, w->bg);
    }
    row++;
    free(head.s);
    free(tail.s);
  }
  int shown = w->days < w->day_count ? w->days : w->day_count;
  if (shown > 0 && self->h - row >= 2) {
    row++; /* a gap before the days, while there's room for one */
  }
  if (w->pixels && ctui_wm_icon_enabled()) {
    int fit = self->h - row;
    place_graphs(self, w, shown < fit ? shown : fit);
  }
  for (int i = 0; i < shown && row < self->h; i++) {
    render_day(self, comp, w, row++, i);
  }
}

/* --- fetching: one child at a time, through the net plugin --- */

static void schedule(CTUI_WM_WEATHER *w, int ok) {
  time_t now = time(NULL);
  int refresh = w->refresh_min * 60;
  if (ok) {
    w->backoff_s = 0;
    w->next_due = now + refresh;
    return;
  }
  w->backoff_s = w->backoff_s ? w->backoff_s * 2 : CTUI_WM_WEATHER_RETRY_S;
  if (w->backoff_s > refresh) {
    w->backoff_s = refresh;
  }
  w->next_due = now + w->backoff_s;
}

static int handle_output(CTUI_WIDGET *self, CTUI_EVENT *ev);

static void write_all(int fd, const char *s, size_t n) {
  while (n > 0) {
    ssize_t w = write(fd, s, n);
    if (w < 0 && errno == EINTR) {
      continue;
    }
    if (w <= 0) {
      return;
    }
    s += w;
    n -= (size_t)w;
  }
}

/* the fetch child: url's body on stdout and exit 0, or why on stdout
 * and exit 1. The net plugin (mbedtls) is loaded here, so the zone
 * itself never maps it */
static int fetch_child(void *arg) {
  const char *url = arg;
  char err[256];
  const CTUI_WM_PLUGIN *p = ctui_wm_plugin_load("net", NULL, err, sizeof err);
  if (!p || !p->net) {
    const char *why = p ? "the net plugin can't fetch" : "no net plugin";
    write_all(1, why, strlen(why));
    _exit(1);
  }
  CTUI_WM_HTTP_REQ req = {.url = url, .timeout_ms = CTUI_WM_WEATHER_TIMEOUT_MS};
  CTUI_WM_HTTP_REPLY rep;
  if (p->net->http(&req, &rep, err, sizeof err) != 0) {
    char msg[300];
    int n = snprintf(msg, sizeof msg, "offline: %s", err);
    write_all(1, msg, (size_t)n < sizeof msg ? (size_t)n : sizeof msg - 1);
    _exit(1);
  }
  if (rep.status != 200) {
    /* open-meteo's own errors come as 400 with {"reason": ...}: the
     * parsers read that */
    if (rep.status == 400 && rep.len) {
      write_all(1, rep.body, rep.len);
      _exit(0);
    }
    snprintf(err, sizeof err, "HTTP %d", rep.status);
    write_all(1, err, strlen(err));
    _exit(1);
  }
  write_all(1, rep.body, rep.len);
  _exit(0);
}

static void start_fetch(CTUI_WIDGET *self) {
  CTUI_WM_WEATHER *w = self->widget_data;
  if (w->pid > 0) {
    return;
  }
  CTUI_WM_BUF url = {0};
  ctui_wm_weather_url(w, &url);
  CTUI_WM_SPAWN s = {.fn = fetch_child,
                     .arg = url.s,
                     .out = CTUI_WM_SPAWN_PIPE,
                     .flags = CTUI_WM_SPAWN_TIED};
  CTUI_WM_PROC p;
  if (ctui_wm_spawn(&s, &p) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:WEATHER] - fork: %s\n", strerror(errno));
    free(url.s);
    schedule(w, 0);
    return;
  }
  ctui_logf(E_INF, "[CTUI_WM:WEATHER] - fetching %s @ tick %d\n", url.s,
            ctui_tick_advance());
  free(url.s);
  w->stage =
      w->have_coords ? CTUI_WM_WEATHER_FORECAST : CTUI_WM_WEATHER_GEOCODE;
  w->pid = p.pid;
  w->fd = p.out;
  w->out.len = 0;
  if (w->out.s) {
    w->out.s[0] = '\0';
  }
  w->watch = ctui_io_watch(w->fd, CTUI_IO_READ, self, handle_output);
}

/* the child is done: its reply goes to the stage it was for */
static int finish_fetch(CTUI_WIDGET *self) {
  CTUI_WM_WEATHER *w = self->widget_data;
  ctui_io_unwatch(w->watch);
  w->watch = NULL;
  close(w->fd);
  w->fd = -1;
  int status = 0;
  while (waitpid(w->pid, &status, 0) < 0 && errno == EINTR) {
  }
  w->pid = -1;
  CTUI_WM_WEATHER_STAGE stage = w->stage;
  w->stage = CTUI_WM_WEATHER_IDLE;

  int ok;
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    /* exit 1: the child said why */
    if (WIFEXITED(status) && WEXITSTATUS(status) == 1 && w->out.s &&
        w->out.s[0]) {
      snprintf(w->error, sizeof w->error, "%s", w->out.s);
    } else {
      snprintf(w->error, sizeof w->error, "the fetch failed");
    }
    ok = 0;
  } else if (stage == CTUI_WM_WEATHER_GEOCODE) {
    ok = ctui_wm_weather_geocode(w, w->out.s ? w->out.s : "") == 0;
    if (ok) {
      ctui_logf(E_INF, "[CTUI_WM:WEATHER] - \"%s\" is %s at %.4f, %.4f\n",
                w->location, w->place, w->lat, w->lon);
      start_fetch(self);
      return 0;
    }
  } else {
    ok = ctui_wm_weather_load(w, w->out.s ? w->out.s : "", time(NULL)) == 0;
  }
  if (!ok) {
    ctui_logf(E_WRN, "[CTUI_WM:WEATHER] - fetch failed: %s\n", w->error);
  }
  schedule(w, ok);
  return 1;
}

static int handle_output(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  CTUI_WM_WEATHER *w = self->widget_data;
  if (w->fd < 0) {
    return 0;
  }
  char buf[16384];
  ssize_t got = read(w->fd, buf, sizeof buf);
  if (got < 0 && (errno == EINTR || errno == EAGAIN)) {
    return 0;
  }
  if (got <= 0) {
    return finish_fetch(self);
  }
  ctui_wm_buf_add(&w->out, buf, (size_t)got);
  return 0;
}

static int handle_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  CTUI_WM_WEATHER *w = self->widget_data;
  /* wall-clock time, so a resume from suspend refreshes soon */
  if (w->pid < 0 && time(NULL) >= w->next_due) {
    start_fetch(self);
  }
  return 0;
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_WEATHER *w = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0 ||
      !ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  w->backoff_s = 0;
  start_fetch(self);
  return 0;
}

void ctui_wm_weather_setup(CTUI_WIDGET *self) {
  CTUI_WM_WEATHER *w = self->widget_data;
  ctui_mouse_enable(0);
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  w->timer = ctui_timer_register(CTUI_WM_WEATHER_TICK_MS, self, handle_tick);
  start_fetch(self);
}
