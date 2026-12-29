// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the MIT License. See LICENSE in the project root.

#pragma once

// Home Assistant states to tile fields, and tile commands to Home Assistant actions. No ESPHome or
// ESP-IDF here, so tests/test_ha_state.cpp runs it on the desktop.

#include <ctime>
#include <string>
#include <utility>
#include <vector>

#include "esphome/components/vista_ts_ui/ha_model.h"

namespace esphome::vista_ts_ha {

using vista_ts_ui::HaCommand;
using vista_ts_ui::HaEntity;
using vista_ts_ui::HaKind;

// Whether an API client's name is Home Assistant's own, "Home Assistant 2026.12.1". Other clients,
// such as "ESPHome Logs 2026.12.3", also subscribe to states.
bool is_home_assistant(const std::string &client_name);

// The attributes watched for an entity besides its state ("" = the state itself).
std::vector<const char *> watched(HaKind kind);

// Applies one value from Home Assistant: `attribute` is "" for the state. Returns true if
// anything shown changed. A scene's state is the time it last ran (UTC); `run_utc` receives it.
bool apply(HaEntity &e, const std::string &attribute, const std::string &value, time_t *run_utc = nullptr);

struct Action {
  std::string service;                                    // "light.turn_on"
  std::vector<std::pair<std::string, std::string>> data;  // entity_id first
};

// The action for a tile command; false when the command doesn't apply to the entity.
bool action_for(const HaEntity &e, HaCommand cmd, int value, Action &out);

// Shows the command's result at once, before Home Assistant reports the new state.
void optimistic(HaEntity &e, HaCommand cmd, int value);

// "2026-12-13T12:02:00.123456+00:00" -> seconds since 1970, UTC. False when it isn't a timestamp.
// A change shown before Home Assistant confirmed it. With no report of the new state in time it is
// taken back: the action may be switched off in Home Assistant, or the device out of reach.
class Unconfirmed {
 public:
  static constexpr uint32_t TIMEOUT_MS = 5000;
  static constexpr uint32_t NOTICE_MS = 10000;
  // After a press: `before` is the entity as it was, `e` as it is shown now.
  void sent(const HaEntity &before, HaEntity &e, uint32_t now);
  // A value arrived for `attribute` (empty = the state). True if it clears the notice.
  bool heard(HaEntity &e, const std::string &attribute);
  // True when the tile changed: the press taken back, or the notice over.
  bool tick(HaEntity &e, uint32_t now);

 protected:
  bool waiting_{false};
  uint32_t at_{0};
  HaEntity before_;
};

bool parse_iso(const std::string &s, time_t &out);

}  // namespace esphome::vista_ts_ha
