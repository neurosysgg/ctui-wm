/* strcasecmp() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/weather.h"

#include "base/config.h"
#include "base/plugin.h"
#include "base/spawn.h"
#include "look/drawn.h"
#include "look/icon.h"
#include "look/png.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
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
  /* kitty's image ids are the terminal's: the process's to hand out */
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

/* `text` percent-encoded (every byte but RFC 3986's unreserved ones) */
static void url_encode(CTUI_BUF *out, const char *text, size_t len) {
  for (size_t i = 0; i < len; i++) {
    unsigned char ch = (unsigned char)text[i];
    if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
        (ch >= '0' && ch <= '9') || strchr("-_.~", ch)) {
      ctui_buf_add(out, (const char *)&ch, 1);
    }

    else {
      ctui_buf_printf(out, "%%%02X", ch);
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

  const char *query = comma + 1;
  while (*query == ' ') {
    query++;
  }

  *qual = query;
  size_t len = (size_t)(comma - loc);

  while (len > 0 && loc[len - 1] == ' ') {
    len--;
  }

  return len;
}

void ctui_wm_weather_url(const CTUI_WM_WEATHER *weather, CTUI_BUF *out) {
  if (!weather->have_coords) {
    const char *qual;
    size_t len = split_location(weather->location, &qual);

    ctui_buf_printf(out, "https://geocoding-api.open-meteo.com/v1/search"
                         "?name=");
    url_encode(out, weather->location, len);
    ctui_buf_printf(out, "&count=%d&language=en&format=json", qual[0] ? 10 : 1);

    return;
  }

  int days = weather->days > 0 ? weather->days : 1;
  ctui_buf_printf(
      out,
      "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
      "&current=temperature_2m,apparent_temperature,relative_humidity_2m,"
      "weather_code,wind_speed_10m,wind_direction_10m,is_day"
      "&daily=weather_code,temperature_2m_max,temperature_2m_min,"
      "precipitation_probability_max&hourly=precipitation_probability,"
      "precipitation,temperature_2m"
      "&timezone=auto&forecast_days=%d%s",
      weather->lat, weather->lon, days,
      weather->imperial ? "&temperature_unit=fahrenheit&wind_speed_unit=mph"
                        : "");
}

static int fail(CTUI_WM_WEATHER *weather, const char *why) {
  snprintf(weather->error, sizeof weather->error, "%s", why);
  return -1;
}

static int matches(const CTUI_JSON *result, const char *qual) {
  static const char *const keys[] = {"country_code", "country", "admin1",
                                     "admin2"};
  for (size_t i = 0; i < sizeof keys / sizeof *keys; i++) {
    const char *value = ctui_json_str(ctui_json_get(result, keys[i]), NULL);
    if (value && strcasecmp(value, qual) == 0) {
      return 1;
    }
  }

  return 0;
}

int ctui_wm_weather_geocode(CTUI_WM_WEATHER *weather, const char *reply) {
  char err[128];
  CTUI_JSON *doc = ctui_json_parse(reply, err, sizeof err);

  if (!doc) {
    return fail(weather, "bad reply");
  }

  const CTUI_JSON *results = ctui_json_get(doc, "results");
  const CTUI_JSON *pick = NULL;

  if (results && results->type == CTUI_JSON_ARRAY && results->count) {
    const char *qual;
    split_location(weather->location, &qual);
    pick = &results->items[0];

    for (int i = 0; qual[0] && i < results->count; i++) {
      if (matches(&results->items[i], qual)) {
        pick = &results->items[i];
        break;
      }
    }
  }

  const CTUI_JSON *lat = ctui_json_get(pick, "latitude");
  const CTUI_JSON *lon = ctui_json_get(pick, "longitude");

  if (!lat || lat->type != CTUI_JSON_NUMBER || !lon ||
      lon->type != CTUI_JSON_NUMBER) {
    char why[128];
    snprintf(why, sizeof why, "no place \"%s\"", weather->location);
    ctui_json_free(doc);

    return fail(weather, why);
  }

  weather->lat = lat->number;
  weather->lon = lon->number;
  weather->have_coords = 1;
  snprintf(weather->place, sizeof weather->place, "%s",
           ctui_json_str(ctui_json_get(pick, "name"), weather->location));
  ctui_json_free(doc);

  return 0;
}

static int round_num(const CTUI_JSON *value, int fallback) {
  if (!value || value->type != CTUI_JSON_NUMBER) {
    return fallback;
  }

  return (int)lround(value->number);
}

/* array[i] of a daily series, NULL past its end */
static const CTUI_JSON *at(const CTUI_JSON *arr, int i) {
  if (!arr || arr->type != CTUI_JSON_ARRAY || i >= arr->count) {
    return NULL;
  }

  return &arr->items[i];
}

int ctui_wm_weather_load(CTUI_WM_WEATHER *weather, const char *reply,
                         time_t now) {
  char err[128];
  CTUI_JSON *doc = ctui_json_parse(reply, err, sizeof err);

  if (!doc) {
    return fail(weather, "bad reply");
  }

  const CTUI_JSON *cur = ctui_json_get(doc, "current");
  const CTUI_JSON *temp = ctui_json_get(cur, "temperature_2m");

  if (!temp || temp->type != CTUI_JSON_NUMBER) {
    /* open-meteo's own errors: {"error":true,"reason":"..."} */
    const char *reason =
        ctui_json_str(ctui_json_get(doc, "reason"), "bad reply");
    fail(weather, reason);
    ctui_json_free(doc);

    return -1;
  }

  weather->temp = round_num(temp, 0);
  weather->feels =
      round_num(ctui_json_get(cur, "apparent_temperature"), weather->temp);
  weather->humidity = round_num(ctui_json_get(cur, "relative_humidity_2m"), -1);
  weather->code = round_num(ctui_json_get(cur, "weather_code"), -1);
  weather->is_day = round_num(ctui_json_get(cur, "is_day"), 1);
  weather->wind = round_num(ctui_json_get(cur, "wind_speed_10m"), -1);
  weather->wind_dir = round_num(ctui_json_get(cur, "wind_direction_10m"), -1);
  const char *now_s = ctui_json_str(ctui_json_get(cur, "time"), "");
  int y;
  int month;
  int now_day;
  int h;
  weather->hour =
      sscanf(now_s, "%d-%d-%dT%d", &y, &month, &now_day, &h) == 4 ? h : -1;

  const CTUI_JSON *units = ctui_json_get(doc, "current_units");
  snprintf(weather->temp_unit, sizeof weather->temp_unit, "%s",
           ctui_json_str(ctui_json_get(units, "temperature_2m"), "°"));
  const char *wind_unit =
      ctui_json_str(ctui_json_get(units, "wind_speed_10m"), "");
  /* open-meteo spells it "mp/h" */
  snprintf(weather->wind_unit, sizeof weather->wind_unit, "%s",
           strcmp(wind_unit, "mp/h") == 0 ? "mph" : wind_unit);

  const CTUI_JSON *daily = ctui_json_get(doc, "daily");
  const CTUI_JSON *dates = ctui_json_get(daily, "time");
  const CTUI_JSON *code = ctui_json_get(daily, "weather_code");
  const CTUI_JSON *tmax = ctui_json_get(daily, "temperature_2m_max");
  const CTUI_JSON *tmin = ctui_json_get(daily, "temperature_2m_min");
  const CTUI_JSON *rain = ctui_json_get(daily, "precipitation_probability_max");

  weather->day_count = 0;
  for (int i = 0; weather->day_count < CTUI_WM_WEATHER_MAX_DAYS; i++) {
    const char *date = ctui_json_str(at(dates, i), NULL);
    if (!date) {
      break;
    }

    CTUI_WM_WEATHER_DAY *day = &weather->day[weather->day_count];
    if (sscanf(date, "%d-%d-%d", &day->year, &day->month, &day->mday) != 3 ||
        day->year < 1 || day->year > 9999 || day->month < 1 ||
        day->month > 12 || day->mday < 1 || day->mday > 31) {
      continue;
    }

    day->code = round_num(at(code, i), -1);
    day->tmax = round_num(at(tmax, i), 0);
    day->tmin = round_num(at(tmin, i), 0);
    day->precip = round_num(at(rain, i), -1);
    memset(day->rain, -1, sizeof day->rain);

    for (int now_hour = 0; now_hour < 24; now_hour++) {
      day->mm[now_hour] = day->temp[now_hour] = NAN;
    }

    weather->day_count++;
  }

  /* "2026-09-25T14:00" -> day[date].rain[14] */
  const CTUI_JSON *hourly = ctui_json_get(doc, "hourly");
  const CTUI_JSON *hours = ctui_json_get(hourly, "time");
  const CTUI_JSON *chance = ctui_json_get(hourly, "precipitation_probability");
  const CTUI_JSON *amount = ctui_json_get(hourly, "precipitation");
  const CTUI_JSON *temps = ctui_json_get(hourly, "temperature_2m");

  for (int i = 0, k = 0; k < weather->day_count; i++) {
    const char *text = ctui_json_str(at(hours, i), NULL);
    if (!text) {
      break;
    }

    int hour_year;
    int hour_month;
    int hour_day;
    int hh;

    if (sscanf(text, "%d-%d-%dT%d", &hour_year, &hour_month, &hour_day, &hh) !=
            4 ||
        hh < 0 || hh > 23) {
      continue;
    }

    while (k < weather->day_count && (weather->day[k].year != hour_year ||
                                      weather->day[k].month != hour_month ||
                                      weather->day[k].mday != hour_day)) {
      k++;
    }

    if (k >= weather->day_count) {
      break;
    }

    int chance_pct = round_num(at(chance, i), -1);
    if (chance_pct >= 0) {
      weather->day[k].rain[hh] =
          (signed char)(chance_pct > 100 ? 100 : chance_pct);
    }

    const CTUI_JSON *mm = at(amount, i);
    const CTUI_JSON *deg = at(temps, i);

    if (mm && mm->type == CTUI_JSON_NUMBER) {
      weather->day[k].mm[hh] = (float)mm->number;
    }

    if (deg && deg->type == CTUI_JSON_NUMBER) {
      weather->day[k].temp[hh] = (float)deg->number;
    }
  }

  ctui_json_free(doc);

  if (!weather->place[0] || weather->title) {
    if (weather->title) {
      snprintf(weather->place, sizeof weather->place, "%s", weather->title);
    }

    else {
      snprintf(weather->place, sizeof weather->place, "%.2f, %.2f",
               weather->lat, weather->lon);
    }
  }

  weather->loaded = 1;
  weather->updated = now;
  weather->error[0] = '\0';

  return 0;
}

/* WMO 4677 as open-meteo uses it. The glyphs are all text-presentation
 * (1 column) so they line up and take the color; sky: the parts of the
 * drawn one (look/picto.h), the sun a moon at night. */
#define SUN CTUI_LOOK_SKY_SUN
#define PEEK CTUI_LOOK_SKY_PEEK
#define CLOUD CTUI_LOOK_SKY_CLOUD
#define DRIZZLE CTUI_LOOK_SKY_DRIZZLE
#define RAIN CTUI_LOOK_SKY_RAIN
#define HEAVY CTUI_LOOK_SKY_HEAVY
#define SNOW CTUI_LOOK_SKY_SNOW
#define BOLT CTUI_LOOK_SKY_BOLT
static const struct {
  int code;
  const char *glyph, *text;
  unsigned char color;
  unsigned sky;
} WMO[] = {
    {0, "☀", "Clear", CTUI_COLOR_YELLOW, SUN},
    {1, "🌤", "Mainly clear", CTUI_COLOR_YELLOW, SUN | CTUI_LOOK_SKY_CLOUDLET},
    {2, "🌥", "Partly cloudy", CTUI_COLOR_DEFAULT, SUN | PEEK | CLOUD},
    {3, "☁", "Overcast", CTUI_COLOR_DEFAULT, CLOUD},
    {45, "🌫", "Fog", CTUI_COLOR_DEFAULT, CTUI_LOOK_SKY_FOG},
    {48, "🌫", "Rime fog", CTUI_COLOR_DEFAULT, CTUI_LOOK_SKY_FOG},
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
      if (!is_day && (sky & CTUI_LOOK_SKY_SUN)) {
        sky = (sky & ~(unsigned)CTUI_LOOK_SKY_SUN) | CTUI_LOOK_SKY_MOON;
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
  const char *glyph;
  const char *text;
  unsigned char color;
  ctui_wm_weather_describe(code, is_day, &glyph, &text, &color);

  unsigned sky = ctui_wm_weather_sky(code, is_day);
  int w = sky ? ctui_drawn_picto(self, comp, row, col, CTUI_LOOK_PICTO_SKY,
                                 (int)sky, 1, 0, NULL, self->w - col, color, bg)
              : 0;

  if (!w) {
    ctui_widget_puts_cut(self, comp, row, col, glyph, self->w - col, color, bg);
    return col + 2;
  }

  return col + w + 1;
}

/* Sakamoto's day of the week, 0 = Sunday */
static int weekday(int y, int count, int mday) {
  static const int MONTH_SHIFT[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  if (count < 1 || count > 12) {
    return 0;
  }

  y -= count < 3;
  /* C's % keeps the sign: a negative sum would index before names[] */
  return ((y + y / 4 - y / 100 + y / 400 + MONTH_SHIFT[count - 1] + mday) % 7 +
          7) %
         7;
}

static const char *compass(int deg) {
  static const char *const dirs[] = {"N", "NE", "E", "SE",
                                     "S", "SW", "W", "NW"};
  return dirs[((deg % 360 + 360) % 360 * 2 + 45) / 90 % 8];
}

static void render_header(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_WEATHER *weather) {
  char when[16] = "";
  struct tm tm;

  if (localtime_r(&weather->updated, &tm)) {
    strftime(when, sizeof when, "%H:%M", &tm);
  }

  if (weather->error[0]) {
    strcat(when, " !");
  }

  int len = (int)strlen(when);
  int room = self->w - len - 1;

  ctui_widget_puts_cut(self, comp, 0, 0, weather->place,
                       room > 0 ? room : self->w, weather->fg, weather->bg);
  if (room > 0) {
    ctui_widget_puts_cut(self, comp, 0, self->w - len, when, len,
                         weather->dim_fg, weather->bg);
  }
}

/* the day's hourly rain chances squeezed into cols cells from col: each
 * cell the highest chance of its hours, as a bar ▁..█ on a slate-to-blue
 * ramp; hours before `now` (today's) dimmed. Nothing when no hour is
 * known. */
static void put_rain(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                     int cols, const CTUI_WM_WEATHER_DAY *day, int now,
                     unsigned char bg) {
  static const uint32_t bars[] = {0x2581, 0x2582, 0x2583, 0x2584,
                                  0x2585, 0x2586, 0x2587, 0x2588};
  int known = 0;

  for (int h = 0; h < 24; h++) {
    known |= day->rain[h] >= 0;
  }

  if (cols < 6 || !known) {
    return;
  }

  for (int c = 0; c < cols; c++) {
    int hour_from = c * 24 / cols;
    int hour_to = (c + 1) * 24 / cols;
    hour_to = hour_to > hour_from ? hour_to : hour_from + 1;
    int rain_pct = -1;

    for (int h = hour_from; h < hour_to; h++) {
      rain_pct = day->rain[h] > rain_pct ? day->rain[h] : rain_pct;
    }

    if (rain_pct < 0) {
      continue;
    }

    /* 0 %: the lowest bar, faint, so the day's span stays visible */
    int lvl = rain_pct ? 1 + (rain_pct * 7 + 50) / 100 : 0;
    int r = 96 + (40 - 96) * rain_pct / 100;
    int g = 108 + (150 - 108) * rain_pct / 100;
    int b = 128 + (255 - 128) * rain_pct / 100;

    if (!rain_pct) {
      r = g = b = 72;
    }

    if (hour_to <= now) {
      r /= 2;
      g /= 2;
      b /= 2;
    }

    ctui_widget_putc_rgb_fg(self, comp, row, col + c, bars[lvl ? lvl - 1 : 0],
                            (unsigned char)r, (unsigned char)g,
                            (unsigned char)b, bg);
  }
}

/* --- the pixel graphs --- */

int ctui_wm_weather_temp_range(const CTUI_WM_WEATHER *weather, int count,
                               float *lo, float *hi) {
  int known = 0;
  for (int i = 0; i < count && i < weather->day_count; i++) {
    for (int h = 0; h < 24; h++) {
      float frac = weather->day[i].temp[h];
      if (isnan(frac)) {
        continue;
      }

      *lo = known && *lo < frac ? *lo : frac;
      *hi = known && *hi > frac ? *hi : frac;
      known = 1;
    }
  }

  return known ? 0 : -1;
}

/* the text graph's slate-to-blue ramp for a chance of rain */
static void rain_rgb(int rain_pct, unsigned char rgb[3]) {
  rain_pct = rain_pct < 0 ? 50 : rain_pct;
  rgb[0] = (unsigned char)(96 + (40 - 96) * rain_pct / 100);
  rgb[1] = (unsigned char)(108 + (150 - 108) * rain_pct / 100);
  rgb[2] = (unsigned char)(128 + (255 - 128) * rain_pct / 100);
}

static void paint_px(unsigned char *rgba, int px_w, int px_h, int x, int y,
                     const unsigned char rgb[3], int dim) {
  if (x < 0 || y < 0 || x >= px_w || y >= px_h) {
    return;
  }

  unsigned char *bytes = rgba + ((size_t)y * (size_t)px_w + (size_t)x) * 4;
  for (int c = 0; c < 3; c++) {
    bytes[c] = dim ? rgb[c] / 2 : rgb[c];
  }

  bytes[3] = 255;
}

void ctui_wm_weather_paint(const CTUI_WM_WEATHER *weather, int i, int now,
                           float lo, float hi, unsigned char *rgba, int px_w,
                           int px_h) {
  static const unsigned char dry[3] = {72, 72, 72};
  static const unsigned char warm[3] = {255, 176, 80};
  memset(rgba, 0, (size_t)px_w * (size_t)px_h * 4);
  const CTUI_WM_WEATHER_DAY *weather_day = &weather->day[i];

  for (int h = 0; h < 24; h++) {
    int x0 = h * px_w / 24;
    int x1 = (h + 1) * px_w / 24;

    if (x1 - x0 >= 3) {
      x1--; /* a gap between the bars */
    }

    int rain_pct = weather_day->rain[h];
    float mm = weather_day->mm[h];

    if (rain_pct < 0 && isnan(mm)) {
      continue;
    }

    unsigned char rgb[3];
    rain_rgb(rain_pct, rgb);
    int top = px_h - 1; /* dry: the baseline, faint when it's 0 % */

    if (!isnan(mm) && mm > 0.0f) {
      float frac =
          sqrtf((mm < CTUI_WM_WEATHER_FULL_MM ? mm : CTUI_WM_WEATHER_FULL_MM) /
                CTUI_WM_WEATHER_FULL_MM);
      int bar = (int)lroundf(frac * (float)px_h);

      top = px_h - (bar < 2 ? 2 : bar);
    }

    for (int y = top; y < px_h; y++) {
      for (int x = x0; x < x1; x++) {
        paint_px(rgba, px_w, px_h, x, y,
                 rain_pct == 0 && top == px_h - 1 ? dry : rgb, h < now);
      }
    }
  }

  /* the temperature through the hours' middles, flat out to the edges,
   * two px thick, 2 px clear of the top (the row above) and above the
   * baseline; the column's hour decides the dimming */
  float span = hi - lo;
  int prev = -1;

  for (int x = 0; x < px_w; x++) {
    float at = ((float)x + 0.5f) * 24.0f / (float)px_w - 0.5f;
    int hour_from = (int)floorf(at);
    int hour_to = hour_from + 1;

    hour_from = hour_from < 0 ? 0 : hour_from > 23 ? 23 : hour_from;
    hour_to = hour_to < 0 ? 0 : hour_to > 23 ? 23 : hour_to;
    float temp_from = weather_day->temp[hour_from];
    float temp_to = weather_day->temp[hour_to];

    if (isnan(temp_from) || isnan(temp_to)) {
      prev = -1;
      continue;
    }

    float between = at - floorf(at);
    between = at < 0.0f ? 0.0f : at > 23.0f ? 1.0f : between;
    float seconds = temp_from + (temp_to - temp_from) * between;
    float frac = span >= 1.0f ? (seconds - lo) / span : 0.5f;
    int room = px_h - 5 > 0 ? px_h - 5 : 0;
    int y = (px_h - 5 > 0 ? 2 : 0) + (int)lroundf((1.0f - frac) * (float)room);
    int y0 = prev < 0 ? y : prev < y ? prev + 1 : prev > y ? prev - 1 : y;
    int a = y0 < y ? y0 : y;
    int b = y0 < y ? y : y0;
    int dim = (x * 24 / px_w) < now;

    for (int yy = a; yy <= b; yy++) {
      paint_px(rgba, px_w, px_h, x, yy, warm, dim);
      paint_px(rgba, px_w, px_h, x, yy + 1, warm, dim);
    }

    prev = y;
  }
}

/* where day i's graph goes in a w-wide row: its first column, and its
 * width into *cols (it ends where the widest percentage, 100%, would
 * start) */
static int graph_at(const CTUI_WM_WEATHER *weather, int i, int width,
                    int *cols) {
  char lo[16];
  char hi[16];

  snprintf(lo, sizeof lo, "%3d°", weather->day[i].tmin);
  snprintf(hi, sizeof hi, " %3d°", weather->day[i].tmax);
  int col = 8 + ctui_utf8_width(lo) + ctui_utf8_width(hi) + 2;

  *cols = width - 5 - col;
  return col;
}

/* (re)places the pixel graphs of the first `count` days when the forecast, the
 * width or the cell size changed; graph_cols[] then says which are shown */
static void place_graphs(CTUI_WIDGET *self, CTUI_WM_WEATHER *weather,
                         int count) {
  /* ctui's, not the tty's: a zone over a link has none */
  int cell_w;
  int cell_h;

  if (ctui_cell_px(&cell_w, &cell_h) != 0) {
    return;
  }

  if (weather->drawn == weather->updated && weather->drawn_w == self->w &&
      weather->drawn_cw == cell_w && weather->drawn_ch == cell_h &&
      weather->drawn_rows == count) {
    return;
  }

  weather->drawn = weather->updated;
  weather->drawn_w = self->w;
  weather->drawn_cw = cell_w;
  weather->drawn_ch = cell_h;
  weather->drawn_rows = count;
  memset(weather->graph_cols, 0, sizeof weather->graph_cols);
  float lo;
  float hi;

  if (ctui_wm_weather_temp_range(weather, count, &lo, &hi) != 0) {
    lo = hi = 0.0f;
  }

  char dir[4096];
  char cwd[4096];
  char path[8192];

  snprintf(dir, sizeof dir, "%s", ctui_wm_runtime_dir());
  mkdir(dir, 0700);
  const char *zone = getcwd(cwd, sizeof cwd) ? strrchr(cwd, '/') : NULL;

  zone = zone && zone[1] ? zone + 1 : "zone";
  for (int i = 0; i < count; i++) {
    int cols;
    graph_at(weather, i, self->w, &cols);

    if (cols < 6) {
      continue;
    }

    int px_w = cols * cell_w;
    int px_h = cell_h;
    unsigned char *rgba = malloc((size_t)px_w * (size_t)px_h * 4);
    ctui_wm_weather_paint(weather, i, i == 0 ? weather->hour : -1, lo, hi, rgba,
                          px_w, px_h);
    unsigned int id = weather->image_id + (unsigned)i;

    snprintf(path, sizeof path, "%s/weather-%s-%x.png", dir, zone, id);
    if (ctui_look_png_write(path, rgba, px_w, px_h) == 0) {
      ctui_gfx_kitty_place_file(id, path, cols, 1);
      weather->graph_cols[i] = cols;
    }

    else {
      ctui_logf(E_WRN, "[CTUI_WM:WEATHER] - can't write %s\n", path);
    }

    free(rgba);
  }
}

static void render_day(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_WEATHER *weather, int row, int i) {
  static const char *const names[] = {"Sun", "Mon", "Tue", "Wed",
                                      "Thu", "Fri", "Sat"};
  const CTUI_WM_WEATHER_DAY *weather_day = &weather->day[i];

  ctui_widget_puts_cut(
      self, comp, row, 0,
      i == 0 ? "Today"
             : names[weekday(weather_day->year, weather_day->month,
                             weather_day->mday)],
      self->w, weather->fg, weather->bg);
  put_glyph(self, comp, row, 6, weather_day->code, 1, weather->bg);
  char lo[16];
  char hi[16];

  snprintf(lo, sizeof lo, "%3d°", weather_day->tmin);
  snprintf(hi, sizeof hi, " %3d°", weather_day->tmax);
  int col = 8;

  col += ctui_widget_puts_cut(self, comp, row, col, lo, self->w - col,
                              weather->dim_fg, weather->bg);
  col += ctui_widget_puts_cut(self, comp, row, col, hi, self->w - col,
                              weather->fg, weather->bg);
  int cols;
  int gcol = graph_at(weather, i, self->w, &cols);

  if (weather->pixels && ctui_icon_enabled() &&
      weather->graph_cols[i] == cols && cols >= 6) {
    ctui_widget_put_kitty_placeholder(self, comp, row, gcol,
                                      weather->image_id + (unsigned)i, cols, 1,
                                      weather->bg);
  }

  else {
    put_rain(self, comp, row, gcol, cols, weather_day,
             i == 0 ? weather->hour : -1, weather->bg);
  }

  if (weather_day->precip > 0) {
    char path[16];
    snprintf(path, sizeof path, "%d%%", weather_day->precip);
    int len = (int)strlen(path);

    if (col + 2 + len <= self->w) {
      ctui_widget_puts_cut(self, comp, row, self->w - len, path, len,
                           weather->dim_fg, weather->bg);
    }
  }
}

void ctui_wm_weather_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_WEATHER *weather = self->widget_data;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  if (!weather->loaded) {
    const char *msg = weather->error[0] ? weather->error : "weather…";
    if (self->h < 2) {
      ctui_widget_puts_cut(self, comp, 0, 0, msg, self->w, weather->dim_fg,
                           weather->bg);
      return;
    }

    ctui_widget_puts_cut(self, comp, 0, 0,
                         weather->location
                             ? weather->location
                             : (weather->title ? weather->title : "weather"),
                         self->w, weather->fg, weather->bg);
    ctui_widget_puts_cut(self, comp, 1, 0, msg, self->w, weather->dim_fg,
                         weather->bg);
    return;
  }

  const char *glyph;
  const char *text;
  unsigned char color;
  ctui_wm_weather_describe(weather->code, weather->is_day, &glyph, &text,
                           &color);

  char temp[32];
  snprintf(temp, sizeof temp, "%d%s", weather->temp, weather->temp_unit);

  if (self->h < 2) {
    /* ☁ 17°C */
    int tx = put_glyph(self, comp, 0, 0, weather->code, weather->is_day,
                       weather->bg);
    ctui_widget_puts_cut(self, comp, 0, tx, temp, self->w - tx,
                         weather->error[0] ? weather->dim_fg : weather->fg,
                         weather->bg);
    return;
  }

  render_header(self, comp, weather);
  /* ☁ 17°C  Overcast */
  int tx =
      put_glyph(self, comp, 1, 0, weather->code, weather->is_day, weather->bg);
  int col = tx + ctui_widget_puts_cut(self, comp, 1, tx, temp, self->w - tx,
                                      weather->fg, weather->bg);
  ctui_widget_puts_cut(self, comp, 1, col + 2, text, self->w - col - 2,
                       weather->fg, weather->bg);
  int row = 2;

  if (self->h > row) {
    /* feels 15°  💧 50%  4 km/h SW; in a look the drop drawn where 💧
     * was (as wide), the text either side */
    CTUI_BUF head = {0};
    CTUI_BUF tail = {0};
    int drop = 0; /* the drawn drop's column, 0: none */

    ctui_buf_printf(&head, "feels %d°", weather->feels);
    if (weather->humidity >= 0) {
      ctui_buf_add(&head, "  ", 2);
      int at = ctui_utf8_width(head.s);

      if (ctui_drawn_picto(self, comp, row, at, CTUI_LOOK_PICTO_DROP, 0, 0, 0,
                           NULL, self->w - at, weather->dim_fg, weather->bg)) {
        drop = at;
      }

      else {
        ctui_buf_add(&head, "💧", strlen("💧"));
      }

      ctui_buf_printf(&tail, "%d%%", weather->humidity);
    }

    if (weather->wind >= 0) {
      ctui_buf_printf(&tail, "  %d %s", weather->wind, weather->wind_unit);
      if (weather->wind_dir >= 0 && weather->wind > 0) {
        ctui_buf_printf(&tail, " %s", compass(weather->wind_dir));
      }
    }

    int cx = ctui_widget_puts_cut(self, comp, row, 0, head.s, self->w,
                                  weather->dim_fg, weather->bg);
    cx = drop ? drop + CTUI_DRAWN_PICTO_COLS : cx;

    if (tail.s && cx < self->w) {
      ctui_widget_puts_cut(self, comp, row, cx, tail.s, self->w - cx,
                           weather->dim_fg, weather->bg);
    }

    row++;
    free(head.s);
    free(tail.s);
  }

  int shown =
      weather->days < weather->day_count ? weather->days : weather->day_count;
  if (shown > 0 && self->h - row >= 2) {
    row++; /* a gap before the days, while there's room for one */
  }

  if (weather->pixels && ctui_icon_enabled()) {
    int fit = self->h - row;
    place_graphs(self, weather, shown < fit ? shown : fit);
  }

  for (int i = 0; i < shown && row < self->h; i++) {
    render_day(self, comp, weather, row++, i);
  }
}

/* --- fetching: one child at a time, through the net plugin --- */

static void schedule(CTUI_WM_WEATHER *weather, int ok) {
  time_t now = time(NULL);
  int refresh = weather->refresh_min * 60;

  if (ok) {
    weather->backoff_s = 0;
    weather->next_due = now + refresh;
    return;
  }

  weather->backoff_s =
      weather->backoff_s ? weather->backoff_s * 2 : CTUI_WM_WEATHER_RETRY_S;
  if (weather->backoff_s > refresh) {
    weather->backoff_s = refresh;
  }

  weather->next_due = now + weather->backoff_s;
}

static int handle_output(CTUI_WIDGET *self, CTUI_EVENT *event);

static void write_all(int fd, const char *text, size_t len) {
  while (len > 0) {
    ssize_t w = write(fd, text, len);
    if (w < 0 && errno == EINTR) {
      continue;
    }

    if (w <= 0) {
      return;
    }

    text += w;
    len -= (size_t)w;
  }
}

/* the fetch child: url's body on stdout and exit 0, or why on stdout
 * and exit 1. The net plugin (mbedtls) is loaded here, so the zone
 * itself never maps it */
static int fetch_child(void *arg) {
  const char *url = arg;
  char err[256];
  const CTUI_WM_PLUGIN *plugin =
      ctui_wm_plugin_load("net", NULL, err, sizeof err);

  if (!plugin || !plugin->net) {
    const char *why = plugin ? "the net plugin can't fetch" : "no net plugin";
    write_all(1, why, strlen(why));
    _exit(1);
  }

  CSERVE_HTTP_REQ req = {.url = url, .timeout_ms = CTUI_WM_WEATHER_TIMEOUT_MS};
  CSERVE_HTTP_REPLY reply;

  if (plugin->net->http(&req, &reply, err, sizeof err) != 0) {
    char msg[300];
    int written = snprintf(msg, sizeof msg, "offline: %s", err);

    write_all(1, msg,
              (size_t)written < sizeof msg ? (size_t)written : sizeof msg - 1);
    _exit(1);
  }

  if (reply.status != 200) {
    /* open-meteo's own errors come as 400 with {"reason": ...}: the
     * parsers read that */
    if (reply.status == 400 && reply.len) {
      write_all(1, reply.body, reply.len);
      _exit(0);
    }

    snprintf(err, sizeof err, "HTTP %d", reply.status);
    write_all(1, err, strlen(err));
    _exit(1);
  }

  write_all(1, reply.body, reply.len);
  _exit(0);
}

static void start_fetch(CTUI_WIDGET *self) {
  CTUI_WM_WEATHER *weather = self->widget_data;
  if (weather->pid > 0) {
    return;
  }

  CTUI_BUF url = {0};
  ctui_wm_weather_url(weather, &url);
  CTUI_WM_SPAWN spawn = {.fn = fetch_child,
                         .arg = url.s,
                         .out = CTUI_WM_SPAWN_PIPE,
                         .flags = CTUI_WM_SPAWN_TIED};
  CTUI_WM_PROC proc;

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:WEATHER] - fork: %s\n", strerror(errno));
    free(url.s);
    schedule(weather, 0);

    return;
  }

  ctui_logf(E_INF, "[CTUI_WM:WEATHER] - fetching %s @ tick %d\n", url.s,
            ctui_tick_advance());
  free(url.s);
  weather->stage =
      weather->have_coords ? CTUI_WM_WEATHER_FORECAST : CTUI_WM_WEATHER_GEOCODE;
  weather->pid = proc.pid;
  weather->fd = proc.out;
  weather->out.len = 0;

  if (weather->out.s) {
    weather->out.s[0] = '\0';
  }

  weather->watch =
      ctui_io_watch(weather->fd, CTUI_IO_READ, self, handle_output);
}

/* the child is done: its reply goes to the stage it was for */
static int finish_fetch(CTUI_WIDGET *self) {
  CTUI_WM_WEATHER *weather = self->widget_data;
  ctui_io_unwatch(weather->watch);
  weather->watch = NULL;
  close(weather->fd);
  weather->fd = -1;
  int status = 0;

  while (waitpid(weather->pid, &status, 0) < 0 && errno == EINTR) {
  }

  weather->pid = -1;
  CTUI_WM_WEATHER_STAGE stage = weather->stage;
  weather->stage = CTUI_WM_WEATHER_IDLE;

  int ok;
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    /* exit 1: the child said why */
    if (WIFEXITED(status) && WEXITSTATUS(status) == 1 && weather->out.s &&
        weather->out.s[0]) {
      snprintf(weather->error, sizeof weather->error, "%s", weather->out.s);
    }

    else {
      snprintf(weather->error, sizeof weather->error, "the fetch failed");
    }

    ok = 0;
  }

  else if (stage == CTUI_WM_WEATHER_GEOCODE) {
    ok = ctui_wm_weather_geocode(weather,
                                 weather->out.s ? weather->out.s : "") == 0;
    if (ok) {
      ctui_logf(E_INF, "[CTUI_WM:WEATHER] - \"%s\" is %s at %.4f, %.4f\n",
                weather->location, weather->place, weather->lat, weather->lon);
      start_fetch(self);
      return 0;
    }
  }

  else {
    ok = ctui_wm_weather_load(weather, weather->out.s ? weather->out.s : "",
                              time(NULL)) == 0;
  }

  if (!ok) {
    ctui_logf(E_WRN, "[CTUI_WM:WEATHER] - fetch failed: %s\n", weather->error);
  }

  schedule(weather, ok);
  return 1;
}

static int handle_output(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_WEATHER *weather = self->widget_data;

  if (weather->fd < 0) {
    return 0;
  }

  char buf[16384];
  ssize_t got = read(weather->fd, buf, sizeof buf);

  if (got < 0 && (errno == EINTR || errno == EAGAIN)) {
    return 0;
  }

  if (got <= 0) {
    return finish_fetch(self);
  }

  ctui_buf_add(&weather->out, buf, (size_t)got);
  return 0;
}

static int handle_tick(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_WEATHER *weather = self->widget_data;

  /* wall-clock time, so a resume from suspend refreshes soon */
  if (weather->pid < 0 && time(NULL) >= weather->next_due) {
    start_fetch(self);
  }

  return 0;
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_WEATHER *weather = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (ctui_widget_contains(self, mouse->row, mouse->col)) {
    ctui_pointer_shape("pointer"); /* a click fetches it again */
  }

  if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0 ||
      !ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  weather->backoff_s = 0;
  start_fetch(self);
  return 0;
}

void ctui_wm_weather_setup(CTUI_WIDGET *self) {
  CTUI_WM_WEATHER *weather = self->widget_data;
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* the hand over it */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  weather->timer =
      ctui_timer_register(CTUI_WM_WEATHER_TICK_MS, self, handle_tick);
  start_fetch(self);
}
