#pragma once

// The data the alarm screens show, and the commands they send.
//
// Platform-neutral on purpose: the same screens run on the ESP32-P4 (driven by vista_touchscreen
// on the ECP bus) and on a desktop under the SDL display (driven by vista_ts_sim). Nothing here
// may depend on ESP-IDF.

#include <cstdint>
#include <string>
#include <vector>

namespace esphome {
namespace vista_ts_ui {

enum class ArmMode : uint8_t { AWAY = 0, STAY = 1, NIGHT = 2 };
enum class PartitionState : uint8_t { DISARMED, EXIT_DELAY, ARMED, ALARM };
enum class ZoneType : uint8_t { DOOR, WINDOW, MOTION, GLASS, SMOKE, CO, OTHER };
enum class ZoneState : uint8_t { CLOSED, OPEN, TROUBLE, BYPASSED, ALARM };
enum class PanicType : uint8_t { FIRE, POLICE, MEDICAL };

inline const char *arm_mode_name(ArmMode mode) {
  switch (mode) {
    case ArmMode::AWAY:
      return "Away";
    case ArmMode::STAY:
      return "Stay";
    default:
      return "Night";
  }
}

struct Zone {
  uint16_t number{0};
  uint8_t partition{1};
  std::string name;
  ZoneType type{ZoneType::OTHER};
  ZoneState state{ZoneState::CLOSED};
  std::string trouble;  // text for ZoneState::TROUBLE, e.g. "Low battery"

  // Fire and CO zones are 24-hour zones: the panel never lets them be bypassed.
  bool bypassable() const { return this->type != ZoneType::SMOKE && this->type != ZoneType::CO; }
};

struct Partition {
  uint8_t number{1};
  PartitionState state{PartitionState::DISARMED};
  bool ready{true};  // the panel's Ready light: disarmed with no faulted zones (or all bypassed)
  ArmMode mode{ArmMode::AWAY};
  bool instant{false};         // armed with no entry delay (Instant / Maximum)
  uint16_t exit_remaining{0};  // seconds, while EXIT_DELAY
  std::string alarm_text;      // e.g. "Intrusion alarm", while ALARM
  uint16_t alarm_zone{0};      // zone that caused the alarm, 0 if unknown
  uint16_t memory_zone{0};     // alarm memory after silencing, 0 = none
};

struct AlarmModel {
  std::vector<Partition> partitions;
  std::vector<Zone> zones;

  // Console: the panel's 2x16 display and lights for this device's address.
  std::string lcd_line1;
  std::string lcd_line2;
  bool led_ready{false};
  bool led_armed{false};
  bool ac_power{true};

  bool panel_connected{false};
  bool demo{false};  // a simulated panel: the header says so, so nobody mistakes it for the real one
  bool ha_connected{false};
  std::string clock;  // "5:47 PM", from the panel

  // Bumped by the backend on every change; the UI redraws when it moves.
  uint32_t version{0};

  const Partition *partition(uint8_t number) const {
    for (const auto &p : this->partitions) {
      if (p.number == number)
        return &p;
    }
    return nullptr;
  }
  const Zone *zone(uint16_t number) const {
    for (const auto &z : this->zones) {
      if (z.number == number)
        return &z;
    }
    return nullptr;
  }
};

// Implemented by vista_touchscreen (the real bus) and vista_ts_sim (the desktop simulator).
//
// Codes: `code` points at exactly 4 digits that the UI wipes as soon as the call returns. An
// implementation uses it for the one command and must never log or keep it.
class AlarmBackend {
 public:
  virtual ~AlarmBackend() = default;
  virtual const AlarmModel &model() const = 0;

  virtual void arm(uint8_t partition, ArmMode mode, bool instant, const char *code) = 0;
  virtual void disarm(uint8_t partition, const char *code) = 0;
  // Bypass the listed zones. Until the per-zone AUI command is captured (Phase 4) the bus
  // backend can only bypass every faulted zone at once; it says so here and the UI adapts.
  virtual void bypass(uint8_t partition, const std::vector<uint16_t> &zones, const char *code) = 0;
  virtual bool can_bypass_individually() const = 0;
  // One key from the Console keypad: '0'-'9', '*', '#', 'A'-'D'.
  virtual void console_key(uint8_t partition, char key) = 0;
  virtual void panic(uint8_t partition, PanicType type) = 0;
};

}  // namespace vista_ts_ui
}  // namespace esphome
