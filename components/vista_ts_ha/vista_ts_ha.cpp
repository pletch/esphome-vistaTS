// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the GNU Lesser General Public License v2.1.
// See COPYING.LESSER in the project root for details.

#include "vista_ts_ha.h"

#include "esphome/components/api/api_server.h"
#include "esphome/core/log.h"

#include "ha_state.h"

namespace esphome::vista_ts_ha {

static const char *const TAG = "vista_ts_ha";

void VistaTsHa::setup() {}

// On the first loop, once vista_ts_ui has listed every entity (its setup may run after this one's).
void VistaTsHa::subscribe_() {
  this->subscribed_ = true;
  auto *api = api::global_api_server;
  if (api == nullptr) {
    ESP_LOGE(TAG, "No API server: Home Assistant tiles stay unavailable");
    return;
  }
  // Home Assistant sends each watched value when it connects and on every change after. The
  // const char* form keeps pointers: entities_ no longer changes, and the attribute names are literals.
  for (size_t i = 0; i < this->entities_.size(); i++) {
    for (const char *attr : watched(this->entities_[i].kind)) {
      api->subscribe_home_assistant_state(this->entities_[i].id.c_str(), *attr == 0 ? nullptr : attr,
                                          [this, i, attr](StringRef v) { this->on_value_(i, attr, v.str()); });
    }
  }
}

void VistaTsHa::on_value_(size_t index, const std::string &attribute, const std::string &value) {
  HaEntity &e = this->entities_[index];
  time_t run = 0;
  bool changed = apply(e, attribute, value, &run);
  if (run != 0)
    this->set_last_run_(e, run);
  if (changed)
    this->version_++;
}

// "7:02 AM" when the scene ran today, nothing otherwise.
void VistaTsHa::set_last_run_(HaEntity &e, time_t when) {
  const time_t now = ::time(nullptr);
  struct tm t_now, t_run;
  if (localtime_r(&now, &t_now) == nullptr || t_now.tm_year < 2024 - 1900 || localtime_r(&when, &t_run) == nullptr)
    return;
  std::string shown;
  if (t_run.tm_year == t_now.tm_year && t_run.tm_yday == t_now.tm_yday) {
    char buf[12];
    snprintf(buf, sizeof(buf), "%d:%02d %s", t_run.tm_hour % 12 == 0 ? 12 : t_run.tm_hour % 12, t_run.tm_min,
             t_run.tm_hour < 12 ? "AM" : "PM");
    shown = buf;
  }
  if (shown != e.last_run) {
    e.last_run = shown;
    this->version_++;
  }
}

void VistaTsHa::loop() {
  if (!this->subscribed_)
    this->subscribe_();
  auto *api = api::global_api_server;
  // Connected = Home Assistant itself (it asks for states), not any API client such as a dashboard log.
  const bool now = api != nullptr && api->is_connected_with_state_subscription();
  if (now != this->connected_) {
    this->connected_ = now;
    this->version_++;
    ESP_LOGI(TAG, "Home Assistant %s", now ? "connected" : "not connected");
  }
}

void VistaTsHa::command(const std::string &entity, HaCommand cmd, int value) {
  auto *api = api::global_api_server;
  if (api == nullptr || !this->connected_)
    return;
  for (auto &e : this->entities_) {
    if (e.id != entity)
      continue;
    Action a;
    if (!action_for(e, cmd, value, a)) {
      ESP_LOGW(TAG, "%s: nothing to send for this command", e.id.c_str());
      return;
    }
    api::HomeassistantActionRequest req;
    req.service = ProgmemStringRef(StringRef(a.service));
    req.data.init(a.data.size());
    for (auto &kv : a.data) {
      auto &m = req.data.emplace_back();
      m.key = ProgmemStringRef(StringRef(kv.first));
      m.value = ProgmemStringRef(StringRef(kv.second));
    }
    api->send_homeassistant_action(req);
    ESP_LOGD(TAG, "%s on %s", a.service.c_str(), e.id.c_str());
    optimistic(e, cmd, value);
    this->version_++;
    return;
  }
}

void VistaTsHa::dump_config() {
  ESP_LOGCONFIG(TAG, "Home Assistant tiles: %u entities, %u cameras", static_cast<unsigned>(this->entities_.size()),
                static_cast<unsigned>(this->cameras_.size()));
  ESP_LOGCONFIG(TAG, "  Needs \"Allow the device to perform Home Assistant actions\" in the integration's options");
}

}  // namespace esphome::vista_ts_ha
