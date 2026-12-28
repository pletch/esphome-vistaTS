// Open-Meteo's CSV reply, and what the screens make of it.
#include <cstdio>
#include <string>

#include "esphome/components/vista_ts_ui/weather.h"

using namespace esphome::vista_ts_ui;

static int failures = 0;
#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      std::printf("  FAIL line %d: %s\n", __LINE__, #cond); \
      failures++; \
    } \
  } while (0)

// A real reply (New York, December 28, 2026).
static const std::string PLACE =
    "latitude,longitude,elevation,utc_offset_seconds,timezone,timezone_abbreviation\n"
    "40.736412,-73.9841,54.0,-18000,America/New_York,GMT-5\n\n";
static const std::string NOW = "time,temperature_2m (°F),weather_code (wmo code),is_day ()\n";
static const std::string DAY =
    "time,weather_code (wmo code),temperature_2m_max (°F),temperature_2m_min (°F),"
    "precipitation_probability_max (%)\n";

int main() {
  Weather w;
  CHECK(parse_weather(PLACE + NOW + "2026-12-28T17:00,43.6,51,0\n\n" + DAY + "2026-12-28,63,44.4,41.3,100\n", w));
  CHECK(w.now == 44 && w.high == 44 && w.low == 41 && w.precip == 100);
  CHECK(w.code_now == 51 && w.code_today == 63 && !w.is_day);
  CHECK(weather_line(w) == "Rain · High 44° Low 41° · Rain 100% · Now 44°");

  // Below zero, snow, and no chance of precipitation given.
  CHECK(parse_weather(PLACE + NOW + "t,-0.4,71,1\n\n" + DAY + "d,75,3.5,-12.6,NaN\n", w));
  CHECK(w.now == 0 && w.high == 4 && w.low == -13 && w.precip == -1 && w.is_day);
  CHECK(weather_line(w) == "Heavy snow · High 4° Low -13° · Now 0°");
  w.precip = 80;
  CHECK(weather_line(w) == "Heavy snow · High 4° Low -13° · Snow 80% · Now 0°");

  // Anything needed missing: refused, and what was there stays.
  CHECK(!parse_weather("", w));
  CHECK(!parse_weather("<html>Bad gateway</html>", w));
  CHECK(!parse_weather(PLACE + NOW + "t,43.6,51,0\n", w));                                  // cut short
  CHECK(!parse_weather(PLACE + NOW + "t,43.6,51,0\n\n" + DAY, w));                          // no values
  CHECK(!parse_weather(PLACE + NOW + "t,43.6,51,0\n\n" + DAY + "d,63,NaN,41.3,100\n", w));  // no high
  CHECK(!parse_weather(PLACE + NOW + "t,,51,0\n\n" + DAY + "d,63,44.4,41.3,100\n", w));     // no temperature
  CHECK(w.now == 0 && w.low == -13);

  // Icons: night versions, and something for every code.
  CHECK(weather_icon(0, true) == 0xF0599 && weather_icon(0, false) == 0xF0594);
  CHECK(weather_icon(2, true) == 0xF0595 && weather_icon(2, false) == 0xF0F31);
  CHECK(weather_icon(3, true) == 0xF0590 && weather_icon(48, true) == 0xF0591);
  CHECK(weather_icon(63, true) == 0xF0597 && weather_icon(82, true) == 0xF0596);
  CHECK(weather_icon(67, true) == 0xF067F && weather_icon(86, true) == 0xF0598);
  CHECK(weather_icon(99, true) == 0xF0593);

  CHECK(weather_art(0, false) == WeatherArt::CLEAR_NIGHT && weather_art(99, true) == WeatherArt::THUNDER);
  CHECK(weather_color(0, true) == 0xffca3a);
  CHECK(std::string(weather_name(0, false)) == "Clear" && std::string(weather_name(0)) == "Sunny");
  CHECK(std::string(precip_name(75)) == "Snow" && std::string(precip_name(63)) == "Rain");

  if (failures == 0)
    std::printf("all passed\n");
  return failures == 0 ? 0 : 1;
}
