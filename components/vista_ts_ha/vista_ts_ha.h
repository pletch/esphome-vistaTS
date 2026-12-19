// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the MIT License. See LICENSE in the project root.

#pragma once

// The Home Assistant side of the screens, over ESPHome's native API: it watches only the entities
// listed under vista_ts_ui's home_assistant: and sends Home Assistant actions for tile presses.
// Nothing alarm-related goes through here, so the alarm screens don't care whether it's connected.

#include <ctime>
#include <string>
#include <vector>

#include "esphome/components/vista_ts_ui/ha_model.h"
#include "esphome/core/component.h"

#include "ha_state.h"

namespace esphome::vista_ts_ha {

using vista_ts_ui::HaCamera;
using vista_ts_ui::HaCommand;
using vista_ts_ui::HaEntity;

class VistaTsHa : public Component, public vista_ts_ui::HaBackend {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  // After the API server, whose subscriptions this adds to.
  float get_setup_priority() const override { return setup_priority::AFTER_CONNECTION; }

  void add_entity(const HaEntity &e) override { this->entities_.push_back(e); }
  void add_camera(const HaCamera &c) override { this->cameras_.push_back(c); }
  const std::vector<HaEntity> &entities() const override { return this->entities_; }
  const std::vector<HaCamera> &cameras() const override { return this->cameras_; }
  bool ha_connected() const override { return this->connected_; }
  uint32_t ha_version() const override { return this->version_; }
  void command(const std::string &entity, HaCommand cmd, int value) override;

 protected:
  void subscribe_();
  void on_value_(size_t index, const std::string &attribute, const std::string &value);
  void set_last_run_(HaEntity &e, time_t when);

  std::vector<HaEntity> entities_;
  std::vector<Unconfirmed> unconfirmed_;  // one per entity
  std::vector<HaCamera> cameras_;
  bool subscribed_{false};
  bool connected_{false};
  uint32_t version_{0};
};

}  // namespace esphome::vista_ts_ha
