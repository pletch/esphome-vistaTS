#include "weather_client.h"

#ifdef USE_VISTA_TS_WEATHER

#include <algorithm>

#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "esphome/components/network/util.h"
#include "esphome/core/log.h"

namespace esphome {
namespace vista_ts_ui {

static const char *const TAG = "vista_ts_ui.weather";

static constexpr uint32_t TASK_STACK = 10240;  // the TLS handshake needs most of it
static constexpr size_t MAX_REPLY = 2048;      // a real one is about 450 bytes
static constexpr uint32_t FIRST_RETRY_MS = 60000;

void WeatherClient::start() {
  // Priority 1, the main loop's: far below the keypad bus tasks.
  if (xTaskCreate([](void *arg) { static_cast<WeatherClient *>(arg)->task_(); }, "vista_weather", TASK_STACK, this, 1,
                  nullptr) != pdPASS)
    ESP_LOGE(TAG, "Couldn't start the weather task");
}

bool WeatherClient::take(Weather &out) {
  if (!this->fresh_)
    return false;
  LockGuard lock(this->mutex_);
  out = this->latest_;
  this->fresh_ = false;
  return true;
}

void WeatherClient::task_() {
  uint32_t retry = FIRST_RETRY_MS;
  while (true) {
    if (!network::is_connected()) {
      vTaskDelay(pdMS_TO_TICKS(5000));
      continue;
    }
    // After a failure: 1 minute, then 2, 4... up to the usual interval.
    uint32_t wait = this->interval_ms_;
    if (this->fetch_()) {
      retry = FIRST_RETRY_MS;
    } else {
      wait = std::min(retry, this->interval_ms_);
      retry = wait * 2;
    }
    vTaskDelay(pdMS_TO_TICKS(wait));
  }
}

bool WeatherClient::fetch_() {
  esp_http_client_config_t config = {};
  config.url = this->url_;
  config.timeout_ms = 10000;
  config.crt_bundle_attach = esp_crt_bundle_attach;
  esp_http_client_handle_t client = esp_http_client_init(&config);
  if (client == nullptr) {
    ESP_LOGW(TAG, "Couldn't start the download");
    return false;
  }
  std::string body;
  int status = 0;
  bool complete = false;
  esp_err_t err = esp_http_client_open(client, 0);
  if (err == ESP_OK && esp_http_client_fetch_headers(client) >= 0) {
    status = esp_http_client_get_status_code(client);
    char buf[256];
    int n;
    while ((n = esp_http_client_read(client, buf, sizeof(buf))) > 0 && body.size() < MAX_REPLY)
      body.append(buf, n);
    complete = n == 0 && esp_http_client_is_complete_data_received(client);
  }
  esp_http_client_cleanup(client);

  Weather w;
  if (status != 200 || !complete || !parse_weather(body, w)) {
    ESP_LOGW(TAG, "No weather this time (%s, HTTP status %d, %u bytes)", esp_err_to_name(err), status,
             static_cast<unsigned>(body.size()));
    return false;
  }
  ESP_LOGD(TAG, "%s", weather_line(w).c_str());
  LockGuard lock(this->mutex_);
  this->latest_ = w;
  this->fresh_ = true;
  return true;
}

}  // namespace vista_ts_ui
}  // namespace esphome

#endif  // USE_VISTA_TS_WEATHER
