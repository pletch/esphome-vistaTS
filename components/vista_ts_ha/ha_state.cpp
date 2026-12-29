// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the MIT License. See LICENSE in the project root.

#include "ha_state.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace esphome::vista_ts_ha {

using vista_ts_ui::HaHvac;

bool is_home_assistant(const std::string &client_name) { return client_name.rfind("Home Assistant", 0) == 0; }

std::vector<const char *> watched(HaKind kind) {
  switch (kind) {
    case HaKind::LIGHT:
      return {"", "supported_color_modes", "brightness"};
    case HaKind::COVER:
      return {"", "current_position"};
    case HaKind::CLIMATE:
      return {"", "temperature", "current_temperature"};
    case HaKind::SENSOR:
      return {"", "unit_of_measurement"};
    default:
      return {""};
  }
}

static bool number(const std::string &s, double &out) {
  if (s.empty() || s == "None" || s == "unknown" || s == "unavailable")
    return false;
  char *end = nullptr;
  out = strtod(s.c_str(), &end);
  return end != s.c_str() && std::isfinite(out);
}

template<typename T> static bool set(T &field, T v) {
  if (field == v)
    return false;
  field = v;
  return true;
}

// Days since 1970-01-01 for a civil date (Howard Hinnant's algorithm), so no timegm() is needed.
static long days_from_civil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const long era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<long>(doe) - 719468;
}

bool parse_iso(const std::string &s, time_t &out) {
  int y, mo, d, h, mi, sec;
  if (sscanf(s.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &sec) != 6)
    return false;
  if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || sec > 60)
    return false;
  long t = days_from_civil(y, mo, d) * 86400L + h * 3600L + mi * 60L + sec;
  // The offset, "+00:00", "-05:00" or "Z", after the seconds and any fraction.
  size_t p = 19;
  while (p < s.size() && (s[p] == '.' || (s[p] >= '0' && s[p] <= '9')))
    p++;
  if (p < s.size() && (s[p] == '+' || s[p] == '-')) {
    int oh = 0, om = 0;
    if (sscanf(s.c_str() + p + 1, "%2d:%2d", &oh, &om) >= 1)
      t -= (s[p] == '+' ? 1 : -1) * (oh * 3600L + om * 60L);
  }
  out = static_cast<time_t>(t);
  return true;
}

bool apply(HaEntity &e, const std::string &attribute, const std::string &value, time_t *run_utc) {
  bool changed = false;
  double n = 0;
  if (attribute.empty()) {
    const bool available = value != "unavailable" && value != "unknown" && !value.empty();
    // A scene that has never run reports "unknown" and can still be run.
    changed |= set(e.available, available || (e.kind == HaKind::SCENE && value == "unknown"));
    if (!available)
      return changed;
    switch (e.kind) {
      case HaKind::LIGHT:
      case HaKind::SWITCH:
      case HaKind::FAN:
        changed |= set(e.on, value == "on");
        if (e.kind == HaKind::LIGHT && value == "off")
          changed |= set<uint8_t>(e.level, 0);
        break;
      case HaKind::LOCK:
        // "locking" counts as locked and "unlocking"/"open"/"jammed" as not: the tile says
        // unlocked until the lock reports it is shut.
        changed |= set(e.on, value == "locked" || value == "locking");
        break;
      case HaKind::COVER:
        changed |= set(e.on, value == "open" || value == "opening");
        break;
      case HaKind::CLIMATE: {
        HaHvac m = value == "heat" ? HaHvac::HEAT : value == "cool" ? HaHvac::COOL : HaHvac::OFF;
        changed |= set(e.hvac, m);
        changed |= set(e.on, value != "off");
        break;
      }
      case HaKind::SENSOR: {
        std::string shown = value;
        if (number(value, n) && value.find('.') != std::string::npos) {
          char buf[24];
          snprintf(buf, sizeof(buf), "%.1f", n);
          shown = buf;
        } else if (value == "on" || value == "off") {
          shown = value == "on" ? "On" : "Off";
        }
        // The unit follows; it is kept after a space in `text` until the unit attribute arrives.
        size_t sp = e.text.find(' ');
        std::string unit = sp == std::string::npos ? "" : e.text.substr(sp);
        changed |= set(e.text, shown + unit);
        break;
      }
      case HaKind::SCENE:
        // A scene's state is when it last ran; a script's is on while it runs.
        if (run_utc != nullptr && parse_iso(value, *run_utc))
          changed = true;
        break;
    }
    return changed;
  }
  if (attribute == "supported_color_modes") {
    // A list as text, "['onoff']" or "['color_temp', 'hs']" (or with enum names around the values).
    // Every mode but onoff and unknown can be dimmed.
    bool dims = false;
    for (const char *m : {"brightness", "color_temp", "'hs'", "'xy'", "rgb", "white"})
      dims |= value.find(m) != std::string::npos;
    return set(e.dimmable, dims);
  }
  if (attribute == "brightness") {
    // 0-255 to a percentage; a light that is off has no brightness ("None").
    uint8_t pct = number(value, n) ? static_cast<uint8_t>(std::lround(n * 100.0 / 255.0)) : 0;
    if (pct == 0 && e.on)
      pct = 1;
    return set(e.level, pct);
  }
  if (attribute == "current_position")
    return number(value, n) && set(e.level, static_cast<uint8_t>(n < 0 ? 0 : n > 100 ? 100 : n));
  if (attribute == "temperature")
    return number(value, n) && set(e.target, static_cast<int16_t>(std::lround(n)));
  if (attribute == "current_temperature")
    return number(value, n) && set(e.current, static_cast<int16_t>(std::lround(n)));
  if (attribute == "unit_of_measurement") {
    size_t sp = e.text.find(' ');
    std::string base = sp == std::string::npos ? e.text : e.text.substr(0, sp);
    return set(e.text, value.empty() || value == "None" ? base : base + " " + value);
  }
  return false;
}

static std::string domain(const std::string &id) { return id.substr(0, id.find('.')); }

bool action_for(const HaEntity &e, HaCommand cmd, int value, Action &out) {
  const std::string d = domain(e.id);
  out.data.clear();
  out.data.emplace_back("entity_id", e.id);
  switch (cmd) {
    case HaCommand::TOGGLE:
      if (e.kind == HaKind::SENSOR || e.kind == HaKind::SCENE || e.kind == HaKind::CLIMATE)
        return false;
      if (e.kind == HaKind::LOCK) {
        out.service = e.on ? "lock.unlock" : "lock.lock";
        return true;
      }
      out.service = d + ".toggle";
      return true;
    case HaCommand::SET_LEVEL:
      if (e.kind == HaKind::LIGHT) {
        if (value <= 0) {
          out.service = "light.turn_off";
        } else {
          out.service = "light.turn_on";
          out.data.emplace_back("brightness_pct", std::to_string(value > 100 ? 100 : value));
        }
        return true;
      }
      if (e.kind == HaKind::COVER) {
        out.service = "cover.set_cover_position";
        out.data.emplace_back("position", std::to_string(value < 0 ? 0 : value > 100 ? 100 : value));
        return true;
      }
      return false;
    case HaCommand::LOCK:
    case HaCommand::UNLOCK:
      if (e.kind != HaKind::LOCK)
        return false;
      out.service = cmd == HaCommand::LOCK ? "lock.lock" : "lock.unlock";
      return true;
    case HaCommand::OPEN:
    case HaCommand::CLOSE:
      if (e.kind != HaKind::COVER)
        return false;
      out.service = cmd == HaCommand::OPEN ? "cover.open_cover" : "cover.close_cover";
      return true;
    case HaCommand::SET_MODE: {
      if (e.kind != HaKind::CLIMATE)
        return false;
      static const char *const MODES[] = {"off", "heat", "cool"};
      out.service = "climate.set_hvac_mode";
      out.data.emplace_back("hvac_mode", MODES[value >= 0 && value <= 2 ? value : 0]);
      return true;
    }
    case HaCommand::SET_TARGET:
      if (e.kind != HaKind::CLIMATE)
        return false;
      out.service = "climate.set_temperature";
      out.data.emplace_back("temperature", std::to_string(value));
      return true;
    case HaCommand::RUN:
      if (e.kind != HaKind::SCENE)
        return false;
      out.service = d + ".turn_on";
      return true;
  }
  return false;
}

void optimistic(HaEntity &e, HaCommand cmd, int value) {
  switch (cmd) {
    case HaCommand::TOGGLE:
      // Locks and covers (garage doors) change on screen only when Home Assistant reports it.
      if (e.kind == HaKind::LOCK || e.kind == HaKind::COVER)
        break;
      e.on = !e.on;
      if (e.kind == HaKind::LIGHT)
        e.level = e.on ? (e.level == 0 ? 100 : e.level) : 0;
      break;
    case HaCommand::SET_LEVEL:
      e.level = static_cast<uint8_t>(value < 0 ? 0 : value > 100 ? 100 : value);
      e.on = value > 0;
      break;
    case HaCommand::LOCK:
    case HaCommand::UNLOCK:
      // Not shown as locked until the lock says so: a lock that jams must not look locked.
      break;
    case HaCommand::OPEN:
    case HaCommand::CLOSE:
      // Likewise for a garage door: shown when Home Assistant reports it.
      break;
    case HaCommand::SET_MODE:
      e.hvac = static_cast<vista_ts_ui::HaHvac>(value >= 0 && value <= 2 ? value : 0);
      e.on = value != 0;
      break;
    case HaCommand::SET_TARGET:
      e.target = static_cast<int16_t>(value);
      break;
    case HaCommand::RUN:
      break;
  }
}

static bool same_shown(const HaEntity &a, const HaEntity &b) {
  return a.on == b.on && a.level == b.level && a.hvac == b.hvac && a.target == b.target;
}

void Unconfirmed::sent(const HaEntity &before, HaEntity &e, uint32_t now) {
  e.no_response = false;
  if (!this->waiting_)
    this->before_ = before;  // else keep the last state Home Assistant reported
  this->at_ = now;
  // Nothing to wait for when nothing changed on screen, such as a lock (shown only once reported),
  // or the same brightness again, which Home Assistant wouldn't report.
  this->waiting_ = !same_shown(this->before_, e);
}

bool Unconfirmed::heard(HaEntity &e, const std::string &attribute) {
  if (attribute == "current_temperature" || attribute == "supported_color_modes")
    return false;  // not an answer to a press
  this->waiting_ = false;
  const bool was = e.no_response;
  e.no_response = false;
  return was;
}

bool Unconfirmed::tick(HaEntity &e, uint32_t now) {
  if (this->waiting_ && now - this->at_ > TIMEOUT_MS) {
    this->waiting_ = false;
    e.on = this->before_.on;
    e.level = this->before_.level;
    e.hvac = this->before_.hvac;
    e.target = this->before_.target;
    e.no_response = true;
    this->at_ = now;
    return true;
  }
  if (e.no_response && now - this->at_ > NOTICE_MS) {
    e.no_response = false;
    return true;
  }
  return false;
}

}  // namespace esphome::vista_ts_ha
