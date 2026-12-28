#pragma once

// Today's weather as the screens show it: what Open-Meteo's reply means, and its icons and wording.
// Nothing here is needed for the alarm; with no weather the screens simply leave it out.
// Plain C++, tested by tests/test_weather.cpp. The download is in weather_client.h.

#include <cstddef>
#include <cstdint>
#include <string>

namespace esphome {
namespace vista_ts_ui {

struct Weather {
  int16_t now{0};  // temperatures in the YAML's units, whole degrees
  int16_t high{0};
  int16_t low{0};
  int8_t precip{-1};      // today's highest chance of rain or snow, %; -1 = not given
  uint8_t code_now{0};    // WMO weather codes, as Open-Meteo sends them
  uint8_t code_today{0};  // the day's most severe
  bool is_day{true};
};

// Reads Open-Meteo's CSV reply (current and daily values, one day). False, with `out` untouched,
// when anything needed is missing.
bool parse_weather(const std::string &csv, Weather &out);

// The large colored pictures: weather_icons/*.svg, in the order of WEATHER_ART in __init__.py.
enum class WeatherArt : uint8_t {
  CLEAR_DAY,
  CLEAR_NIGHT,
  PARTLY_DAY,
  PARTLY_NIGHT,
  CLOUDY,
  FOG,
  RAIN,
  HEAVY_RAIN,
  SLEET,
  SNOW,
  THUNDER,
};
static constexpr size_t WEATHER_ART_COUNT = 11;

WeatherArt weather_art(uint8_t code, bool is_day);
uint32_t weather_icon(uint8_t code, bool is_day);   // small, one color: Material Design Icons codepoint
uint32_t weather_color(uint8_t code, bool is_day);  // and its color
const char *weather_name(uint8_t code, bool is_day = true);  // "Partly cloudy"
const char *precip_name(uint8_t code);                       // "Rain" or "Snow"
// For the log: "Partly cloudy · High 47° Low 31° · Rain 20% · Now 41°"
std::string weather_line(const Weather &w);

}  // namespace vista_ts_ui
}  // namespace esphome
