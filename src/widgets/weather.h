#ifndef CTUI_WM_WEATHER_H
#define CTUI_WM_WEATHER_H

#include "json/buf.h"

#include "ctui.h"

#include <sys/types.h>
#include <time.h>

/* "widget": "weather" -- current conditions and a daily forecast from
 * open-meteo.com (no API key), fetched by a child of the zone process
 * itself through the net plugin (plugins/net, loaded in the child only):
 * nothing to share, so no supervisor role. A "location" name is looked up once
 * with open-meteo's geocoding ("Berlin", or "Springfield, US" to pick among
 * several), "lat"/"lon" skip that.
 *  - 2+ rows: the place and the time of the last update, the conditions
 *    (☁ 17°C  Overcast), then feels-like/humidity/wind, then one row per
 *    day while they fit: Thu  🌧  13°  16°  ▁▂▅█▅▂▁  83%, the graph the
 *    day's hourly precipitation probability (height and a truecolor
 *    ramp; today's past hours dimmed). With "graph": "pixels" and kitty
 *    graphics, the graph is a picture instead: each hour's rain amount
 *    as a bar coloured by its chance, and the temperature as a line on
 *    one scale for all rows (ctui_wm_weather_paint()).
 *  - 1 row: ☁ 17°C (a top bar).
 * A click refreshes now. A failed fetch keeps the last data (the time in
 * the header gets a "!") and retries after 1, 2, 4 ... minutes, at most
 * "refresh" apart. */

#define CTUI_WM_WEATHER_MAX_DAYS 16

typedef struct {
  int year, month, mday;
  int code;             /* WMO weather code, -1 unknown */
  int tmin, tmax;       /* rounded */
  int precip;           /* max precipitation probability %, -1 unknown */
  signed char rain[24]; /* hourly precipitation probability %, -1 unknown */
  float mm[24];         /* hourly precipitation (mm), NAN unknown */
  float temp[24];       /* hourly temperature, NAN unknown */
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
  int pixels;      /* "graph": "pixels" */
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

  /* the pixel graphs: day i is image image_id + i, graph_cols[i] cells
   * wide (0: none placed), drawn for this forecast, widget width, cell
   * size in px and row count */
  unsigned int image_id;
  int graph_cols[CTUI_WM_WEATHER_MAX_DAYS];
  time_t drawn;
  int drawn_w, drawn_cw, drawn_ch, drawn_rows;

  /* the fetch child */
  CTUI_WM_WEATHER_STAGE stage;
  pid_t pid;
  int fd;
  CTUI_IO_WATCH *watch;
  CTUI_BUF out;
  time_t next_due;
  int backoff_s;
  CTUI_TIMER *timer;
} CTUI_WM_WEATHER;

CTUI_WM_WEATHER ctui_wm_weather_make(void);

/* the URL the next fetch asks for: the geocoding search while there are no
 * coordinates yet, else the forecast */
void ctui_wm_weather_url(const CTUI_WM_WEATHER *weather, CTUI_BUF *out);

/* a geocoding reply: takes the first result (or the first whose country
 * code, country or region matches the part of "location" after a comma)
 * as the coordinates. 0, or -1 with weather->error set. */
int ctui_wm_weather_geocode(CTUI_WM_WEATHER *weather, const char *reply);

/* a forecast reply, fetched at `now`. 0, or -1 with weather->error set (the
 * last good forecast stays). */
int ctui_wm_weather_load(CTUI_WM_WEATHER *weather, const char *reply,
                         time_t now);

/* the hourly temperatures' range over days [0, `count`): the pixel graphs'
 * shared scale. 0, or -1 if none is known */
int ctui_wm_weather_temp_range(const CTUI_WM_WEATHER *weather, int count,
                               float *lo, float *hi);

/* day i's pixel graph into rgba (`px_w` x `px_h`, transparent where nothing
 * is): 24 hourly slots, a rain bar each (height from the amount, a faint
 * baseline when dry, colour from the chance), the temperature as a line over
 * them on the [lo, hi] scale; hours before `now` dimmed (-1: none) */
void ctui_wm_weather_paint(const CTUI_WM_WEATHER *weather, int i, int now,
                           float lo, float hi, unsigned char *rgba, int px_w,
                           int px_h);

/* a WMO code as a width-1 glyph, a short text and a color */
void ctui_wm_weather_describe(int code, int is_day, const char **glyph,
                              const char **text, unsigned char *color);
/* the code's drawn sky: CTUI_LOOK_SKY_* parts (look/picto.h), 0 for an
 * unknown code */
unsigned ctui_wm_weather_sky(int code, int is_day);

void ctui_wm_weather_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* starts fetching and registers the refresh timer and mouse handling; run
 * after ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_weather_setup(CTUI_WIDGET *self);

#endif
