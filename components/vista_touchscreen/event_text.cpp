// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the GNU Lesser General Public License v2.1.
// See COPYING.LESSER in the project root for details.

#include "event_text.h"

#include <cstdio>

namespace esphome::vista_touchscreen {

using vista_ts_ui::Event;
using vista_ts_ui::EventKind;

namespace {

struct Cid {
  uint16_t code;
  const char *name;
};

// The codes a Vista-20P reports, in Contact ID's words, shortened for the screen.
const Cid CIDS[] = {
    {100, "Medical"},
    {101, "Pendant transmitter"},
    {110, "Fire alarm"},
    {111, "Smoke"},
    {113, "Water flow"},
    {114, "Heat"},
    {115, "Fire, pull station"},
    {117, "Flame"},
    {120, "Panic"},
    {121, "Duress"},
    {122, "Silent panic"},
    {123, "Audible panic"},
    {130, "Burglary"},
    {131, "Perimeter burglary"},
    {132, "Interior burglary"},
    {133, "24-hour burglary"},
    {134, "Entry/exit burglary"},
    {135, "Day/night burglary"},
    {137, "Tamper"},
    {140, "General alarm"},
    {150, "24-hour auxiliary"},
    {151, "Gas detected"},
    {154, "Water leak"},
    {158, "High temperature"},
    {159, "Low temperature"},
    {162, "Carbon monoxide"},
    {301, "AC power loss"},
    {302, "Low system battery"},
    {305, "System reset"},
    {309, "Battery test failed"},
    {321, "Bell trouble"},
    {333, "Expansion module failure"},
    {344, "RF jamming"},
    {350, "Communication trouble"},
    {353, "Long-range radio trouble"},
    {354, "Failure to communicate"},
    {373, "Fire loop trouble"},
    {380, "Sensor trouble"},
    {381, "Loss of RF supervision"},
    {382, "Loss of supervision"},
    {383, "Sensor tamper"},
    {384, "RF low battery"},
    {389, "Sensor self-test failed"},
    {401, "Open/close by user"},
    {403, "Automatic arming"},
    {406, "Cancel by user"},
    {407, "Remote arm/disarm"},
    {408, "Quick arm"},
    {409, "Keyswitch open/close"},
    {441, "Armed stay"},
    {442, "Keyswitch armed stay"},
    {454, "Failed to close"},
    {459, "Recent close"},
    {570, "Zone bypass"},
    {602, "Periodic test report"},
    {606, "Listen-in to follow"},
    {607, "Walk test"},
    {621, "Event log reset"},
    {622, "Event log 50% full"},
    {623, "Event log 90% full"},
    {625, "Time/date reset"},
    {627, "Program mode entered"},
    {628, "Program mode exited"},
};

const char *cid_name(uint16_t code) {
  for (const auto &c : CIDS)
    if (c.code == code)
      return c.name;
  return nullptr;
}

}  // namespace

Event describe_event(const AuiEvent &a, const std::function<std::string(uint16_t)> &zone_name) {
  Event e;
  e.month = a.month;
  e.day = a.day;
  e.hour = a.hour;
  e.minute = a.minute;
  e.partition = a.partition;
  const bool restore = a.qual == 'R';
  const char *name = cid_name(a.code);
  char code[48];
  snprintf(code, sizeof(code), "%c%03u", a.qual, a.code);
  e.code = name != nullptr ? std::string(code) + " · " + name : std::string(code);

  // Who: a zone with its name, or a user.
  if (a.who == 'U') {
    e.sub = a.id == 0 ? "" : "User " + std::to_string(a.id);
  } else if (a.id != 0) {
    std::string zn = zone_name(a.id);
    e.sub = zn.empty() ? "Zone " + std::to_string(a.id) : zn + " · zone " + std::to_string(a.id);
  }

  const uint16_t c = a.code;
  if (c >= 400 && c < 500) {
    // Opening and closing: E is a disarm, R an arm.
    e.kind = EventKind::OPEN_CLOSE;
    switch (c) {
      case 401:
      case 407:
      case 409:
        e.title = restore ? "Armed Away" : "Disarmed";
        break;
      case 403:
        e.title = restore ? "Armed automatically" : "Disarmed";
        break;
      case 408:
        e.title = "Armed (quick arm)";
        break;
      case 441:
      case 442:
        e.title = restore ? "Armed Stay" : "Disarmed";
        break;
      case 406:
        e.kind = EventKind::ALARM;
        e.title = "Alarm cancelled";
        break;
      case 454:
        e.title = "Failed to arm on time";
        break;
      case 459:
        e.title = "Armed shortly after an alarm";
        break;
      default:
        e.title = name != nullptr ? name : "Open/close";
    }
    return e;
  }
  if (c == 570) {
    e.kind = EventKind::BYPASS;
    e.title = restore ? "Bypass removed" : "Bypassed";
    return e;
  }
  if (c >= 600) {
    e.kind = EventKind::SYSTEM;
    e.title = name != nullptr ? name : "System event";
    return e;
  }
  // 1xx alarms, 3xx troubles: R is the restore.
  e.kind = c < 300 ? EventKind::ALARM : EventKind::TROUBLE;
  std::string what = name != nullptr ? name : (c < 300 ? "Alarm" : "Trouble");
  if (restore)
    e.title = what + " restored";
  else
    e.title = c < 300 && what.find("alarm") == std::string::npos && what.find("Burglary") == std::string::npos &&
                      what.find("burglary") == std::string::npos
                  ? what + " alarm"
                  : what;
  return e;
}

}  // namespace esphome::vista_touchscreen
