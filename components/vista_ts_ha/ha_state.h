// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the GNU Lesser General Public License v2.1.
// See COPYING.LESSER in the project root for details.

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
bool parse_iso(const std::string &s, time_t &out);

}  // namespace esphome::vista_ts_ha
