/* The weather widget (widgets/weather.c) without curl: the URLs it asks
 * for, open-meteo's geocoding and forecast replies (trimmed from real
 * ones), and rendering both layouts plus the error states. The curl child
 * runs live (see PLAN.md). */
/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/weather.h"

#include "ctui.h"
#include "ctui_test.h"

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
    "0,0,0,0,0,0,0,0,0,0,0,0,80,80,80,80,20,20,20,20,20,20,20,20]}}";

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static CTUI_SCREEN *render(CTUI_WM_WEATHER *w, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, w, ctui_wm_weather_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);
  return screen;
}

static int url_has(const CTUI_WM_WEATHER *w, const char *part) {
  CTUI_WM_BUF b = {0};
  ctui_wm_weather_url(w, &b);
  int has = strstr(b.s, part) != NULL;
  free(b.s);
  return has;
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- URLs --- */
  CTUI_WM_WEATHER w = ctui_wm_weather_make();
  w.location = "Göttingen";
  CTUI_TEST_ASSERT(url_has(&w, "geocoding-api.open-meteo.com/v1/search"
                               "?name=G%C3%B6ttingen&count=1&"),
                   "no coordinates: a geocoding search, name encoded");
  w.location = "Springfield , AU";
  CTUI_TEST_ASSERT(url_has(&w, "?name=Springfield&count=10&"),
                   "a qualifier after the comma asks for more results");

  /* --- geocoding --- */
  CTUI_TEST_ASSERT(ctui_wm_weather_geocode(&w, GEOCODE) == 0 &&
                       w.have_coords && w.lat < 0 &&
                       strcmp(w.place, "Springfield") == 0,
                   "the qualifier picks the Australian Springfield");
  CTUI_WM_WEATHER us = ctui_wm_weather_make();
  us.location = "Springfield, nowhere";
  CTUI_TEST_ASSERT(ctui_wm_weather_geocode(&us, GEOCODE) == 0 && us.lat > 0,
                   "an unmatched qualifier takes the first result");
  CTUI_WM_WEATHER none = ctui_wm_weather_make();
  none.location = "Xyzzy";
  CTUI_TEST_ASSERT(ctui_wm_weather_geocode(&none, "{\"generationtime_ms\":1}")
                           == -1 &&
                       !none.have_coords &&
                       strcmp(none.error, "no place \"Xyzzy\"") == 0,
                   "no results: an error, still no coordinates");
  CTUI_TEST_ASSERT(ctui_wm_weather_geocode(&none, "<html>") == -1 &&
                       strcmp(none.error, "bad reply") == 0,
                   "not JSON: bad reply");

  CTUI_WM_WEATHER mph = ctui_wm_weather_make();
  CTUI_TEST_ASSERT(ctui_wm_weather_load(&mph, "{\"current_units\":"
                                              "{\"wind_speed_10m\":\"mp/h\"},"
                                              "\"current\":{\"temperature_2m\""
                                              ":50}}",
                                        0) == 0 &&
                       strcmp(mph.wind_unit, "mph") == 0,
                   "open-meteo's \"mp/h\" reads as mph");

  w.imperial = 1;
  w.days = 3;
  CTUI_TEST_ASSERT(url_has(&w, "api.open-meteo.com/v1/forecast?latitude="
                               "-27.6500&longitude=152.9167") &&
                       url_has(&w, "&forecast_days=3") &&
                       url_has(&w, "temperature_unit=fahrenheit") &&
                       url_has(&w, "&hourly=precipitation_probability"),
                   "coordinates: the forecast, days, units and hourly rain "
                   "asked for");

  /* --- the forecast --- */
  CTUI_WM_WEATHER t = ctui_wm_weather_make();
  t.location = "Göttingen";
  snprintf(t.place, sizeof t.place, "Göttingen");
  t.have_coords = 1;
  snprintf(t.error, sizeof t.error, "offline (curl 6)");
  CTUI_TEST_ASSERT(ctui_wm_weather_load(&t, FORECAST, 1790000000) == 0 &&
                       t.loaded && t.temp == 17 && t.feels == 15 &&
                       t.humidity == 50 && t.code == 3 && !t.is_day &&
                       t.wind == 4 && t.wind_dir == 221 &&
                       strcmp(t.temp_unit, "°C") == 0 && !t.error[0],
                   "current conditions read, rounded; the error cleared");
  CTUI_TEST_ASSERT(t.day_count == 5 && t.day[1].code == 80 &&
                       t.day[1].tmin == 13 && t.day[1].tmax == 16 &&
                       t.day[1].precip == 83 && t.day[3].precip == -1 &&
                       t.day[3].tmin == 0 && t.day[4].mday == 27,
                   "daily rows read, a null probability is unknown");
  CTUI_TEST_ASSERT(t.hour == 20 && t.day[0].rain[17] == -1 &&
                       t.day[0].rain[22] == 50 && t.day[0].rain[23] == 100 &&
                       t.day[1].rain[0] == 0 && t.day[1].rain[13] == 80 &&
                       t.day[1].rain[23] == 20 && t.day[2].rain[0] == -1,
                   "hourly chances land on their day and hour; the local hour "
                   "comes from current.time");

  CTUI_WM_WEATHER err = t;
  CTUI_TEST_ASSERT(ctui_wm_weather_load(&err, "{\"error\":true,\"reason\":"
                                              "\"Latitude out of range\"}",
                                        1790000600) == -1 &&
                       err.loaded && err.temp == 17 &&
                       strcmp(err.error, "Latitude out of range") == 0,
                   "an API error keeps the last forecast");

  const char *glyph, *text;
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

  /* --- rendering --- */
  CTUI_SCREEN *screen = render(&t, 9, 34);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Göttingen") &&
                       ctui_test_row_contains(screen, 1, "☁ 17°C  Overcast") &&
                       ctui_test_row_contains(screen, 2,
                                              "feels 15°  💧50%  4 km/h SW"),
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
  CTUI_CELL *past = &screen->cells[4 * 34 + 26],
            *ahead = &screen->cells[4 * 34 + 28];
  CTUI_TEST_ASSERT(past->color_mode == CTUI_COLOR_MODE_RGB_FG &&
                       past->fg_r == 36 && ahead->fg_b == 255,
                   "today's past hours dimmed, 100 %% the full blue");
  ctui_screen_free(screen);

  screen = render(&t, 4, 34);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 3, "Today") &&
                       ctui_test_row_contains(screen, 2, "feels"),
                   "no room for a gap: the days follow at once");
  ctui_screen_free(screen);

  t.days = 1;
  screen = render(&t, 9, 34);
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
  CTUI_WM_WEATHER fresh = ctui_wm_weather_make();
  fresh.have_coords = 1;
  screen = render(&fresh, 1, 20);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "weather…"),
                   "before the first reply: a placeholder");
  ctui_screen_free(screen);

  return ctui_test_summary();
}
