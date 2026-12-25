/* The weather widget (widgets/weather.c) without the net: the URLs it asks
 * for, open-meteo's geocoding and forecast replies (trimmed from real
 * ones), and rendering both layouts plus the error states. The fetch child
 * (plugins/net, tests/net_test.c) runs live (see HISTORY.md). */
/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "look/picto.h"
#include "widgets/weather.h"

#include "drawn_fixture.h"

#include "ctui.h"
#include "ctui_test.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char GEOCODE[] =
    "{\"results\":[{\"id\":4409896,\"name\":\"Springfield\",\"latitude\":"
    "37.21533,\"longitude\":-93.29824,\"country_code\":\"US\",\"country\":"
    "\"United States\",\"admin1\":\"Missouri\"},"
    "{\"id\":2146268,\"name\":\"Springfield\",\"latitude\":-27.65,"
    "\"longitude\":152.91667,\"country_code\":\"AU\",\"country\":"
    "\"Australia\",\"admin1\":\"Queensland\"}],\"generationtime_ms\":0.7}";

static const char FORECAST[] =
    "{\"latitude\":51.54,\"longitude\":9.93,\"timezone\":\"Europe/Berlin\","
    "\"current_units\":{\"time\":\"iso8601\",\"temperature_2m\":\"\\u00b0C\","
    "\"wind_speed_10m\":\"km/h\"},"
    "\"current\":{\"time\":\"2026-09-23T20:00\",\"temperature_2m\":16.5,"
    "\"apparent_temperature\":15.0,\"relative_humidity_2m\":50,"
    "\"weather_code\":3,\"wind_speed_10m\":3.8,\"wind_direction_10m\":221,"
    "\"is_day\":0},"
    "\"daily\":{\"time\":[\"2026-09-23\",\"2026-09-24\",\"2026-09-25\","
    "\"2026-09-26\",\"2026-09-27\"],\"weather_code\":[3,80,0,61,95],"
    "\"temperature_2m_max\":[20.3,15.9,17.6,19.8,23.6],"
    "\"temperature_2m_min\":[5.6,12.9,8.1,-0.4,10.4],"
    "\"precipitation_probability_max\":[0,83,0,null,40]},"
    "\"hourly\":{\"time\":["
    /* 2026-09-23 from 18:00 (it is 20:00), then all of 2026-09-24 */
    "\"2026-09-23T18:00\",\"2026-09-23T19:00\",\"2026-09-23T20:00\","
    "\"2026-09-23T21:00\",\"2026-09-23T22:00\",\"2026-09-23T23:00\","
    "\"2026-09-24T00:00\",\"2026-09-24T01:00\",\"2026-09-24T02:00\","
    "\"2026-09-24T03:00\",\"2026-09-24T04:00\",\"2026-09-24T05:00\","
    "\"2026-09-24T06:00\",\"2026-09-24T07:00\",\"2026-09-24T08:00\","
    "\"2026-09-24T09:00\",\"2026-09-24T10:00\",\"2026-09-24T11:00\","
    "\"2026-09-24T12:00\",\"2026-09-24T13:00\",\"2026-09-24T14:00\","
    "\"2026-09-24T15:00\",\"2026-09-24T16:00\",\"2026-09-24T17:00\","
    "\"2026-09-24T18:00\",\"2026-09-24T19:00\",\"2026-09-24T20:00\","
    "\"2026-09-24T21:00\",\"2026-09-24T22:00\",\"2026-09-24T23:00\""
    "],\"precipitation_probability\":[0,0,0,0,50,100,"
    "0,0,0,0,0,0,0,0,0,0,0,0,80,80,80,80,20,20,20,20,20,20,20,20],"
    "\"precipitation\":[0,0,0,0,0.2,3.0,"
    "0,0,0,0,0,0,0,0,0,0,0,0,0.1,0.5,5.0,10.0,0,0,0,0,0,0,0,null],"
    "\"temperature_2m\":[14,13,12.5,11,10,9,"
    "8,8,7,7,6,6,7,8,9,11,13,15,17,18,20,19,18,16,14,12,11,10,9,9]}}";

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static CTUI_SCREEN *render(CTUI_WM_WEATHER *weather, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget = ctui_widget_make(0, 0, 0, 0, weather,
                                        ctui_wm_weather_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);

  return screen;
}

static int url_has(const CTUI_WM_WEATHER *weather, const char *part) {
  CTUI_BUF buf = {0};
  ctui_wm_weather_url(weather, &buf);
  int has = strstr(buf.s, part) != NULL;

  free(buf.s);
  return has;
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- URLs --- */
  CTUI_WM_WEATHER weather = ctui_wm_weather_make();
  weather.location = "Göttingen";
  CTUI_TEST_ASSERT(url_has(&weather, "geocoding-api.open-meteo.com/v1/search"
                                     "?name=G%C3%B6ttingen&count=1&"),
                   "no coordinates: a geocoding search, name encoded");
  weather.location = "Springfield , AU";
  CTUI_TEST_ASSERT(url_has(&weather, "?name=Springfield&count=10&"),
                   "a qualifier after the comma asks for more results");

  /* --- geocoding --- */
  CTUI_TEST_ASSERT(ctui_wm_weather_geocode(&weather, GEOCODE) == 0 &&
                       weather.have_coords && weather.lat < 0 &&
                       strcmp(weather.place, "Springfield") == 0,
                   "the qualifier picks the Australian Springfield");
  CTUI_WM_WEATHER us = ctui_wm_weather_make();

  us.location = "Springfield, nowhere";
  CTUI_TEST_ASSERT(ctui_wm_weather_geocode(&us, GEOCODE) == 0 && us.lat > 0,
                   "an unmatched qualifier takes the first result");
  CTUI_WM_WEATHER none = ctui_wm_weather_make();

  none.location = "Xyzzy";
  CTUI_TEST_ASSERT(
      ctui_wm_weather_geocode(&none, "{\"generationtime_ms\":1}") == -1 &&
          !none.have_coords && strcmp(none.error, "no place \"Xyzzy\"") == 0,
      "no results: an error, still no coordinates");
  CTUI_TEST_ASSERT(ctui_wm_weather_geocode(&none, "<html>") == -1 &&
                       strcmp(none.error, "bad reply") == 0,
                   "not JSON: bad reply");

  CTUI_WM_WEATHER mph = ctui_wm_weather_make();
  CTUI_TEST_ASSERT(ctui_wm_weather_load(&mph,
                                        "{\"current_units\":"
                                        "{\"wind_speed_10m\":\"mp/h\"},"
                                        "\"current\":{\"temperature_2m\""
                                        ":50}}",
                                        0) == 0 &&
                       strcmp(mph.wind_unit, "mph") == 0,
                   "open-meteo's \"mp/h\" reads as mph");

  weather.imperial = 1;
  weather.days = 3;
  CTUI_TEST_ASSERT(url_has(&weather, "api.open-meteo.com/v1/forecast?latitude="
                                     "-27.6500&longitude=152.9167") &&
                       url_has(&weather, "&forecast_days=3") &&
                       url_has(&weather, "temperature_unit=fahrenheit") &&
                       url_has(&weather, "&hourly=precipitation_probability"),
                   "coordinates: the forecast, days, units and hourly rain "
                   "asked for");

  /* --- the forecast --- */
  CTUI_WM_WEATHER current = ctui_wm_weather_make();
  current.location = "Göttingen";
  snprintf(current.place, sizeof current.place, "Göttingen");
  current.have_coords = 1;
  snprintf(current.error, sizeof current.error, "offline: timed out");
  CTUI_TEST_ASSERT(
      ctui_wm_weather_load(&current, FORECAST, 1790000000) == 0 &&
          current.loaded && current.temp == 17 && current.feels == 15 &&
          current.humidity == 50 && current.code == 3 && !current.is_day &&
          current.wind == 4 && current.wind_dir == 221 &&
          strcmp(current.temp_unit, "°C") == 0 && !current.error[0],
      "current conditions read, rounded; the error cleared");
  CTUI_TEST_ASSERT(current.day_count == 5 && current.day[1].code == 80 &&
                       current.day[1].tmin == 13 && current.day[1].tmax == 16 &&
                       current.day[1].precip == 83 &&
                       current.day[3].precip == -1 &&
                       current.day[3].tmin == 0 && current.day[4].mday == 27,
                   "daily rows read, a null probability is unknown");

  {
    /* M10: a negative year sent Sakamoto's weekday below names[] */
    static char bad[sizeof FORECAST];
    memcpy(bad, FORECAST, sizeof FORECAST);
    memcpy(strstr(bad, "\"2026-09-25\"") + 1, "-100-01-01", 10);
    memcpy(strstr(bad, "\"2026-09-26\"") + 1, "2026-13-26", 10);
    CTUI_WM_WEATHER other_weather = ctui_wm_weather_make();

    CTUI_TEST_ASSERT(
        ctui_wm_weather_load(&other_weather, bad, 1790000000) == 0 &&
            other_weather.day_count == 3 && other_weather.day[2].mday == 27 &&
            other_weather.day[2].code == 95,
        "daily rows with an impossible date are skipped");
  }

  CTUI_TEST_ASSERT(
      current.hour == 20 && current.day[0].rain[17] == -1 &&
          current.day[0].rain[22] == 50 && current.day[0].rain[23] == 100 &&
          current.day[1].rain[0] == 0 && current.day[1].rain[13] == 80 &&
          current.day[1].rain[23] == 20 && current.day[2].rain[0] == -1,
      "hourly chances land on their day and hour; the local hour "
      "comes from current.time");

  CTUI_TEST_ASSERT(
      current.day[0].mm[23] == 3.0f && current.day[0].temp[18] == 14.0f &&
          isnan(current.day[0].temp[17]) && isnan(current.day[1].mm[23]) &&
          current.day[1].temp[14] == 20.0f && isnan(current.day[2].temp[0]),
      "hourly amounts and temperatures too, null and missing "
      "hours unknown");
  float lo = 0;
  float hi = 0;
  CTUI_TEST_ASSERT(ctui_wm_weather_temp_range(&current, 5, &lo, &hi) == 0 &&
                       lo == 6.0f && hi == 20.0f &&
                       ctui_wm_weather_temp_range(&current, 1, &lo, &hi) == 0 &&
                       lo == 9.0f && hi == 14.0f,
                   "the graphs' temperature scale spans the rows shown");

  CTUI_WM_WEATHER err = current;
  CTUI_TEST_ASSERT(ctui_wm_weather_load(&err,
                                        "{\"error\":true,\"reason\":"
                                        "\"Latitude out of range\"}",
                                        1790000600) == -1 &&
                       err.loaded && err.temp == 17 &&
                       strcmp(err.error, "Latitude out of range") == 0,
                   "an API error keeps the last forecast");

  const char *glyph;
  const char *text;
  unsigned char color;
  ctui_wm_weather_describe(0, 0, &glyph, &text, &color);
  CTUI_TEST_ASSERT(strcmp(glyph, "☾") == 0 && strcmp(text, "Clear") == 0,
                   "a clear night gets the moon");
  ctui_wm_weather_describe(65, 1, &glyph, &text, &color);
  CTUI_TEST_ASSERT(strcmp(text, "Heavy rain") == 0 &&
                       color == CTUI_COLOR_BLUE && ctui_utf8_width(glyph) == 1,
                   "rain: its text, blue, one column");
  ctui_wm_weather_describe(42, 1, &glyph, &text, &color);
  CTUI_TEST_ASSERT(strcmp(glyph, "?") == 0, "an unknown code: ?");
  CTUI_TEST_ASSERT(
      ctui_wm_weather_sky(0, 1) == CTUI_LOOK_SKY_SUN &&
          ctui_wm_weather_sky(0, 0) == CTUI_LOOK_SKY_MOON &&
          ctui_wm_weather_sky(2, 0) ==
              (CTUI_LOOK_SKY_MOON | CTUI_LOOK_SKY_PEEK | CTUI_LOOK_SKY_CLOUD) &&
          ctui_wm_weather_sky(65, 0) ==
              (CTUI_LOOK_SKY_CLOUD | CTUI_LOOK_SKY_RAIN |
               CTUI_LOOK_SKY_HEAVY) &&
          ctui_wm_weather_sky(96, 1) ==
              (CTUI_LOOK_SKY_CLOUD | CTUI_LOOK_SKY_BOLT | CTUI_LOOK_SKY_RAIN) &&
          ctui_wm_weather_sky(42, 1) == 0,
      "the drawn sky: the sun a moon at night, rain heavy, hail, unknown: "
      "none");
  int every = 1;

  for (int code = 0; code < 100; code++) {
    ctui_wm_weather_describe(code, 1, &glyph, &text, &color);
    every &= (strcmp(glyph, "?") == 0) == (ctui_wm_weather_sky(code, 1) == 0);
  }

  CTUI_TEST_ASSERT(every, "every code with a glyph has a sky");

  /* --- the pixel graphs: 240 x 20 px, 10 px an hour --- */
  static unsigned char px[240 * 20 * 4];
#define PX(x, y) (px + ((y) * 240 + (x)) * 4)
#define RGBA(x, y, r, g, b, a)                                                 \
  (PX(x, y)[0] == (r) && PX(x, y)[1] == (g) && PX(x, y)[2] == (b) &&           \
   PX(x, y)[3] == (a))
  ctui_wm_weather_paint(&current, 1, -1, 6.0f, 20.0f, px, 240, 20);
  CTUI_TEST_ASSERT(RGBA(3, 19, 72, 72, 72, 255) && PX(3, 17)[3] == 0 &&
                       PX(9, 19)[3] == 0,
                   "a dry 0 %% hour: a faint baseline, a gap after its slot");
  CTUI_TEST_ASSERT(RGBA(142, 19, 52, 141, 229, 255) &&
                       RGBA(142, 5, 52, 141, 229, 255) &&
                       RGBA(131, 14, 52, 141, 229, 255) && PX(131, 13)[3] == 0,
                   "rain: 5 mm/h fills the height, 0.5 mm/h a third "
                   "(square root), coloured by the 80 %% chance");
  CTUI_TEST_ASSERT(
      RGBA(145, 2, 255, 176, 80, 255) && RGBA(145, 3, 255, 176, 80, 255) &&
          RGBA(145, 1, 52, 141, 229, 255) && RGBA(45, 17, 255, 176, 80, 255) &&
          RGBA(45, 19, 72, 72, 72, 255) && RGBA(3, 15, 255, 176, 80, 255),
      "the temperature line: 20 at the top (2 px down), 6 at "
      "the bottom (over the baseline), 8 in between, two px "
      "thick, over the bars");
  ctui_wm_weather_paint(&current, 0, 20, 6.0f, 20.0f, px, 240, 20);
  CTUI_TEST_ASSERT(PX(50, 10)[3] == 0 && PX(50, 19)[3] == 0 &&
                       RGBA(183, 19, 36, 36, 36, 255) &&
                       RGBA(232, 19, 40, 150, 255, 255) && PX(232, 3)[3] == 0,
                   "today: unknown hours empty, past ones dimmed, 3 mm/h at "
                   "100 %% most of the height in full blue");
  ctui_wm_weather_paint(&current, 1, -1, 12.0f, 12.0f, px, 240, 20);
  CTUI_TEST_ASSERT(RGBA(45, 10, 255, 176, 80, 255),
                   "a flat range: the line in the middle");

  /* --- rendering --- */
  CTUI_SCREEN *screen = render(&current, 9, 34);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0, "Göttingen") &&
          ctui_test_row_contains(screen, 1, "☁ 17°C  Overcast") &&
          ctui_test_row_contains(screen, 2, "feels 15°  💧50%  4 km/h SW"),
      "header, conditions and details");
  CTUI_TEST_ASSERT(!ctui_test_row_contains(screen, 3, "Today") &&
                       ctui_test_row_contains(screen, 4, "Today ☁   6°  20°") &&
                       !ctui_test_row_contains(screen, 4, "%") &&
                       ctui_test_row_contains(screen, 5, "Thu   🌦  13°  16°") &&
                       ctui_test_row_contains(screen, 5, "83%") &&
                       ctui_test_row_contains(screen, 7, "Sat   🌧   0°  20°") &&
                       ctui_test_row_contains(screen, 8, "Sun   🌩  10°  24°"),
                   "a gap, then the days with weekdays and probabilities");
  /* 34 cols: the graph fills cols 19-28, 10 cells of 2-3 hours each */
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 4, "20°  ") &&
                       ctui_test_row_contains(screen, 4, " ▁▁█") &&
                       ctui_test_row_contains(screen, 5, "▁▁▁▁▁▇▇▂▂▂  83%") &&
                       !ctui_test_row_contains(screen, 6, "▁"),
                   "rain graphs: unknown hours blank, a cell's highest "
                   "chance as its bar, no graph without hourly data");
  CTUI_CELL *past = &screen->cells[4 * 34 + 26];
  CTUI_CELL *ahead = &screen->cells[4 * 34 + 28];

  CTUI_TEST_ASSERT(past->color_mode == CTUI_COLOR_MODE_RGB_FG &&
                       past->fg_r == 36 && ahead->fg_b == 255,
                   "today's past hours dimmed, 100 %% the full blue");
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&current, 9, 34);
  CTUI_TEST_ASSERT(drawn_at(screen, 1, 0, 2) &&
                       ctui_test_row_contains(screen, 1, " 17°C  Overcast") &&
                       ctui_test_cell(screen, 1, 3) == '1' &&
                       drawn_at(screen, 4, 6, 2) && drawn_at(screen, 5, 6, 2) &&
                       drawn_at(screen, 2, 11, 2) &&
                       ctui_test_row_contains(screen, 2, "feels 15°  ") &&
                       ctui_test_row_contains(screen, 2, "50%  4 km/h SW") &&
                       ctui_test_cell(screen, 5, 9) == '1' &&
                       !ctui_test_row_contains(screen, 5, "🌦"),
                   "in a look: the skies drawn, the text after them");
  ctui_screen_free(screen);
  drawn_end();

  screen = render(&current, 4, 34);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 3, "Today") &&
                       ctui_test_row_contains(screen, 2, "feels"),
                   "no room for a gap: the days follow at once");
  ctui_screen_free(screen);

  current.days = 1;
  screen = render(&current, 9, 34);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 4, "Today") &&
                       !ctui_test_row_contains(screen, 5, "Thu"),
                   "\"days\" limits the rows");
  ctui_screen_free(screen);

  screen = render(&err, 1, 20);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "☁ 17°C"),
                   "one row: glyph and temperature");
  ctui_screen_free(screen);
  screen = render(&err, 3, 34);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, " !"),
                   "a failed refresh marks the update time");
  ctui_screen_free(screen);

  screen = render(&none, 3, 34);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Xyzzy") &&
                       ctui_test_row_contains(screen, 1, "bad reply"),
                   "nothing loaded: the location and why");
  ctui_screen_free(screen);
  current.pixels = 1;
  current.days = 5;
  screen = render(&current, 9, 34);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 5, "▁▁▁▁▁▇▇▂▂▂  83%"),
                   "\"graph\": \"pixels\" without kitty graphics: the text "
                   "graph");
  ctui_screen_free(screen);
  current.pixels = 0;

  CTUI_WM_WEATHER fresh = ctui_wm_weather_make();
  fresh.have_coords = 1;
  screen = render(&fresh, 1, 20);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "weather…"),
                   "before the first reply: a placeholder");
  ctui_screen_free(screen);

  return ctui_test_summary();
}
