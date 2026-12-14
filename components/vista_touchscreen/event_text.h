// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the GNU Lesser General Public License v2.1.
// See COPYING.LESSER in the project root for details.

#pragma once

// Event-log records in words: "P1 12/11 08:03PM E401 U002" -> "Disarmed" / "User 2" /
// "E401 · Open/close by user". Contact ID meanings are the published SIA DC-05 ones.

#include <functional>
#include <string>

#include "esphome/components/vista_ts_ui/alarm_model.h"

#include "aui_client.h"

namespace esphome::vista_touchscreen {

// `zone_name` returns a zone's name, or "" when it isn't known.
vista_ts_ui::Event describe_event(const AuiEvent &e, const std::function<std::string(uint16_t)> &zone_name);

}  // namespace esphome::vista_touchscreen
