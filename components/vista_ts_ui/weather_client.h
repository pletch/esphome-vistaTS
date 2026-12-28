#pragma once

// Downloads the weather in a low-priority task of its own, so a slow or dead internet connection
// never holds up the screens or the alarm. Built only when `weather:` is in the YAML.

#include "esphome/core/defines.h"

#ifdef USE_VISTA_TS_WEATHER

#include <atomic>
#include <string>

#include "esphome/core/helpers.h"

#include "weather.h"

namespace esphome {
namespace vista_ts_ui {

class WeatherClient {
 public:
  void set_url(const char *url) { this->url_ = url; }
  void set_interval(uint32_t ms) { this->interval_ms_ = ms; }
  void start();
  // From the main loop: true, once per download, when there is new weather.
  bool take(Weather &out);

 protected:
  void task_();
  bool fetch_();

  const char *url_{""};
  uint32_t interval_ms_{1800000};
  Mutex mutex_;
  Weather latest_;
  std::atomic<bool> fresh_{false};
};

}  // namespace vista_ts_ui
}  // namespace esphome

#endif  // USE_VISTA_TS_WEATHER
