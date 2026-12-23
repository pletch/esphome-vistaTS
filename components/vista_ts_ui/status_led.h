#pragma once
// The status LED: one red/green LED, lit as the 6270's Ready and Armed lights (Tim, Dec 2026).
//   Red    armed: from the start of the exit delay, and through an entry delay or an alarm
//   Green  disarmed and ready to arm
//   Off    disarmed and not ready (a zone open), or no panel
// Worked out from the model alone, so it keeps working with Home Assistant down. No ESPHome here,
// so the desktop tests build it.

#include <cstddef>
#include <cstdint>

#include "alarm_model.h"

namespace esphome::vista_ts_ui {

struct StatusLed {
  bool green{false};
  bool red{false};
  bool operator==(const StatusLed &o) const { return this->green == o.green && this->red == o.red; }
  bool operator!=(const StatusLed &o) const { return !(*this == o); }
};

// The troubles the footer counts: the panel's own, and the partition's zones in trouble.
inline size_t trouble_count(const AlarmModel &m, uint8_t partition) {
  size_t n = (m.ac_power ? 0 : 1) + (m.comm_failure ? 1 : 0) + (m.low_battery ? 1 : 0);
  for (const auto &z : m.zones)
    n += z.partition == partition && z.state == ZoneState::TROUBLE;
  return n;
}

inline StatusLed status_led(const AlarmModel &m, uint8_t partition) {
  const Partition *p = m.partition(partition);
  if (!m.panel_connected || p == nullptr)
    return {};
  if (p->state != PartitionState::DISARMED)
    return {false, true};
  return {p->ready, false};
}

}  // namespace esphome::vista_ts_ui
