#include "weather.h"

#include <cmath>
#include <cstdlib>
#include <vector>

namespace esphome {
namespace vista_ts_ui {

static std::vector<std::string> split(const std::string &s, char sep) {
  std::vector<std::string> out;
  size_t from = 0;
  while (true) {
    size_t to = s.find(sep, from);
    out.push_back(s.substr(from, to == std::string::npos ? to : to - from));
    if (to == std::string::npos)
      return out;
    from = to + 1;
  }
}

static bool number(const std::string &s, float lowest, float highest, float &out) {
  char *end = nullptr;
  float v = strtof(s.c_str(), &end);
  if (end == s.c_str() || !std::isfinite(v) || v < lowest || v > highest)
    return false;
  out = v;
  return true;
}

// The reply is a few blocks, each a line of column names and a line of values:
//   time,temperature_2m (°F),weather_code (wmo code),is_day ()
//   2026-12-28T17:00,43.6,51,0
bool parse_weather(const std::string &csv, Weather &out) {
  Weather w;
  bool now = false, code_now = false, day = false, high = false, low = false, code_today = false;
  auto lines = split(csv, '\n');
  for (size_t i = 0; i + 1 < lines.size(); i++) {
    if (lines[i].rfind("time,", 0) != 0)
      continue;
    const bool current = lines[i].find(",is_day") != std::string::npos;
    const auto names = split(lines[i], ',');
    const auto values = split(lines[i + 1], ',');
    for (size_t c = 1; c < names.size() && c < values.size(); c++) {
      const std::string name = names[c].substr(0, names[c].find(' '));
      const std::string &text = values[c];
      float v;
      if (name == "temperature_2m" && number(text, -150, 150, v)) {
        w.now = lroundf(v), now = true;
      } else if (name == "temperature_2m_max" && number(text, -150, 150, v)) {
        w.high = lroundf(v), high = true;
      } else if (name == "temperature_2m_min" && number(text, -150, 150, v)) {
        w.low = lroundf(v), low = true;
      } else if (name == "precipitation_probability_max" && number(text, 0, 100, v)) {
        w.precip = lroundf(v);
      } else if (name == "is_day" && number(text, 0, 1, v)) {
        w.is_day = v != 0, day = true;
      } else if (name == "weather_code" && number(text, 0, 99, v)) {
        if (current) {
          w.code_now = v, code_now = true;
        } else {
          w.code_today = v, code_today = true;
        }
      }
    }
  }
  if (!(now && code_now && day && high && low && code_today))
    return false;
  out = w;
  return true;
}

static bool is_snow(uint8_t code) { return (code >= 71 && code <= 77) || code == 85 || code == 86; }

WeatherArt weather_art(uint8_t code, bool is_day) {
  if (code <= 1)
    return is_day ? WeatherArt::CLEAR_DAY : WeatherArt::CLEAR_NIGHT;
  if (code == 2)
    return is_day ? WeatherArt::PARTLY_DAY : WeatherArt::PARTLY_NIGHT;
  if (code == 45 || code == 48)
    return WeatherArt::FOG;
  if (code == 56 || code == 57 || code == 66 || code == 67)
    return WeatherArt::SLEET;
  if (is_snow(code))
    return WeatherArt::SNOW;
  if (code == 65 || code == 82)
    return WeatherArt::HEAVY_RAIN;
  if (code >= 95)
    return WeatherArt::THUNDER;
  if (code >= 51)
    return WeatherArt::RAIN;
  return WeatherArt::CLOUDY;
}

// In WeatherArt's order.
static const uint32_t SMALL_ICONS[WEATHER_ART_COUNT] = {0xF0599, 0xF0594, 0xF0595, 0xF0F31, 0xF0590, 0xF0591,
                                                        0xF0597, 0xF0596, 0xF067F, 0xF0598, 0xF0593};
static const uint32_t SMALL_COLORS[WEATHER_ART_COUNT] = {0xffca3a, 0xffe9a8, 0xffca3a, 0xffe9a8, 0x90caf9, 0xb0bec5,
                                                         0x64b5f6, 0x64b5f6, 0x90caf9, 0xe8eaed, 0xffca3a};

uint32_t weather_icon(uint8_t code, bool is_day) { return SMALL_ICONS[static_cast<size_t>(weather_art(code, is_day))]; }
uint32_t weather_color(uint8_t code, bool is_day) {
  return SMALL_COLORS[static_cast<size_t>(weather_art(code, is_day))];
}

const char *weather_name(uint8_t code, bool is_day) {
  switch (code) {
    case 0:
      return is_day ? "Sunny" : "Clear";
    case 1:
      return is_day ? "Mostly sunny" : "Mostly clear";
    case 2:
      return "Partly cloudy";
    case 45:
    case 48:
      return "Fog";
    case 51:
    case 53:
    case 55:
      return "Drizzle";
    case 56:
    case 57:
      return "Freezing drizzle";
    case 61:
    case 63:
      return "Rain";
    case 65:
      return "Heavy rain";
    case 66:
    case 67:
      return "Freezing rain";
    case 71:
    case 73:
    case 77:
      return "Snow";
    case 75:
      return "Heavy snow";
    case 80:
    case 81:
      return "Showers";
    case 82:
      return "Heavy showers";
    case 85:
    case 86:
      return "Snow showers";
    case 95:
    case 96:
    case 99:
      return "Thunderstorms";
    default:
      return "Cloudy";
  }
}

const char *precip_name(uint8_t code) { return is_snow(code) ? "Snow" : "Rain"; }

std::string weather_line(const Weather &w) {
  std::string s = weather_name(w.code_today);
  s += " · High " + std::to_string(w.high) + "° Low " + std::to_string(w.low) + "°";
  if (w.precip >= 0)
    s += std::string(" · ") + precip_name(w.code_today) + " " + std::to_string(w.precip) + "%";
  return s + " · Now " + std::to_string(w.now) + "°";
}

}  // namespace vista_ts_ui
}  // namespace esphome
