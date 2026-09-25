#ifndef CTUI_WM_WEATHER_H
#define CTUI_WM_WEATHER_H

#include "json.h"

#include "ctui.h"

#include <sys/types.h>
#include <time.h>

/* "widget": "weather" -- current conditions and a daily forecast from
 * open-meteo.com (no API key), fetched by a `curl` child of the zone
 * process itself: nothing to share, so no supervisor role. A "location"
 * name is looked up once with open-meteo's geocoding ("Berlin", or
 * "Springfield, US" to pick among several), "lat"/"lon" skip that.
 *  - 2+ rows: the place and the time of the last update, the conditions
 *    (☁ 17°C  Overcast), then feels-like/humidity/wind, then one row per
 *    day while they fit: Thu  🌧  13°  16°  ▁▂▅█▅▂▁  83%, the graph the
 *    day's hourly precipitation probability (height and a truecolor
 *    ramp; today's past hours dimmed).
 *  - 1 row: ☁ 17°C (a top bar).
 * A click refreshes now. A failed fetch keeps the last data (the time in
 * the header gets a "!") and retries after 1, 2, 4 ... minutes, at most
 * "refresh" apart. */

#define CTUI_WM_WEATHER_MAX_DAYS 16

typedef struct {
  int year, month, mday;
  int code;       /* WMO weather code, -1 unknown */
  int tmin, tmax; /* rounded */
  int precip;     /* max precipitation probability %, -1 unknown */
  signed char rain[24]; /* hourly precipitation probability %, -1 unknown */
} CTUI_WM_WEATHER_DAY;

typedef enum {
  CTUI_WM_WEATHER_IDLE,
  CTUI_WM_WEATHER_GEOCODE,
  CTUI_WM_WEATHER_FORECAST,
} CTUI_WM_WEATHER_STAGE;

typedef struct {
  /* settings */
  const char *location; /* NULL: lat/lon given */
  const char *title;    /* shown instead of the place's name */
  double lat, lon;
  int have_coords;
  int imperial;
  int days;        /* forecast rows at most, today first */
  int refresh_min; /* between successful fetches */
  unsigned char fg, bg, dim_fg;

  /* the last good forecast */
  int loaded;
  time_t updated;
  char place[96];
  int temp, feels, humidity, code, is_day, wind, wind_dir;
  int hour; /* the place's local hour at the fetch, -1 unknown */
  char temp_unit[8], wind_unit[16];
  CTUI_WM_WEATHER_DAY day[CTUI_WM_WEATHER_MAX_DAYS];
  int day_count;
  char error[128]; /* why the last fetch failed, "" if it didn't */

  /* the curl child */
  CTUI_WM_WEATHER_STAGE stage;
  pid_t pid;
  int fd;
  CTUI_IO_WATCH *watch;
  CTUI_WM_BUF out;
  time_t next_due;
  int backoff_s;
  CTUI_TIMER *timer;
} CTUI_WM_WEATHER;

CTUI_WM_WEATHER ctui_wm_weather_make(void);

/* the URL the next fetch asks for: the geocoding search while there are no
 * coordinates yet, else the forecast */
void ctui_wm_weather_url(const CTUI_WM_WEATHER *w, CTUI_WM_BUF *out);

/* a geocoding reply: takes the first result (or the first whose country
 * code, country or region matches the part of "location" after a comma)
 * as the coordinates. 0, or -1 with w->error set. */
int ctui_wm_weather_geocode(CTUI_WM_WEATHER *w, const char *reply);

/* a forecast reply, fetched at `now`. 0, or -1 with w->error set (the
 * last good forecast stays). */
int ctui_wm_weather_load(CTUI_WM_WEATHER *w, const char *reply, time_t now);

/* a WMO code as a width-1 glyph, a short text and a color */
void ctui_wm_weather_describe(int code, int is_day, const char **glyph,
                              const char **text, unsigned char *color);

void ctui_wm_weather_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* starts fetching and registers the refresh timer and mouse handling; run
 * after ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_weather_setup(CTUI_WIDGET *self);

#endif
