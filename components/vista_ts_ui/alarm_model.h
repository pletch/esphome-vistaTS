#pragma once

// The data the alarm screens show, and the commands they send.
//
// Platform-neutral on purpose: the same screens run on the ESP32-P4 (driven by vista_touchscreen
// on the ECP bus) and on a desktop under the SDL display (driven by vista_ts_sim). Nothing here
// may depend on ESP-IDF.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace esphome {
namespace vista_ts_ui {

enum class ArmMode : uint8_t { AWAY = 0, STAY = 1, NIGHT = 2 };
enum class PartitionState : uint8_t { DISARMED, EXIT_DELAY, ENTRY_DELAY, ARMED, ALARM };
enum class ZoneType : uint8_t { DOOR, WINDOW, MOTION, GLASS, SMOKE, CO, OTHER };
enum class ZoneState : uint8_t { CLOSED, OPEN, TROUBLE, BYPASSED, ALARM };
enum class PanicType : uint8_t { FIRE, POLICE, MEDICAL };
// What an alarm is: fire and CO are silenced first and cleared with a second code + Off.
enum class AlarmKind : uint8_t { BURGLARY, FIRE, CO, PANIC };
// The panel's answer to a code check (Phase 4 captures how a 6270 asks).
enum class CodeCheck : uint8_t { MASTER, USER, REFUSED, NO_ANSWER };
// Event-log categories, as the Tuxedo filters them.
enum class EventKind : uint8_t { ALARM, TROUBLE, BYPASS, OPEN_CLOSE, SYSTEM };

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

// The panel's zone type codes (Vista *56), by name, short enough for a zone tile; nullptr for 0 and
// codes not in the table.
// The numbering skips values. The list matches the Tuxedo Touch's own table (heidrickla/
// tuxedo-touch-firmware, docs/TUXEDO-ZONE-PROGRAMMING.md); the wording is ours.
inline const char *zone_type_name(uint8_t code) {
  switch (code) {
    case 1:
      return "Entry/exit 1";
    case 2:
      return "Entry/exit 2";
    case 3:
      return "Perimeter";
    case 4:
      return "Interior";
    case 5:
      return "Day/night";
    case 6:
      return "24-hr silent";
    case 7:
      return "24-hr audible";
    case 8:
      return "24-hr aux";
    case 9:
      return "Fire";
    case 10:
      return "Int. w/ delay";
    case 12:
      return "Monitor";
    case 14:
      return "CO";
    case 15:
      return "Medical";
    case 16:
      return "Fire, verified";
    case 19:
      return "24-hr trouble";
    case 20:
      return "Arm stay";
    case 21:
      return "Arm away";
    case 22:
      return "Disarm";
    case 23:
      return "No response";
    case 24:
      return "Silent burg.";
    case 31:
      return "Chime only";
    case 77:
      return "Keyswitch";
    case 81:
      return "AAV monitor";
    default:
      return nullptr;
  }
}

struct Zone {
  uint16_t number{0};
  uint8_t partition{1};
  std::string name;
  ZoneType type{ZoneType::OTHER};  // what the icon shows
  uint8_t panel_type{0};           // the panel's zone type code (above); 0 until the zone table says
  ZoneState state{ZoneState::CLOSED};
  std::string trouble;  // text for ZoneState::TROUBLE, e.g. "Low battery"

  bool fire_or_co() const {
    if (this->panel_type != 0)
      return this->panel_type == 9 || this->panel_type == 16 || this->panel_type == 14;
    return this->type == ZoneType::SMOKE || this->type == ZoneType::CO;
  }
  // Armed all the time, other than fire and CO: panic, auxiliary, medical and trouble zones.
  bool twenty_four_hour() const {
    switch (this->panel_type) {
      case 6:
      case 7:
      case 8:
      case 15:
      case 19:
        return true;
      default:
        return false;
    }
  }
  // The panel never lets fire and CO zones be bypassed. Its own type decides once the zone table
  // has been read; until then the icon does.
  bool bypassable() const { return !this->fire_or_co(); }
};

struct Partition {
  uint8_t number{1};
  PartitionState state{PartitionState::DISARMED};
  bool ready{true};  // the panel's Ready light: disarmed with no faulted zones (or all bypassed)
  ArmMode mode{ArmMode::AWAY};
  bool instant{false};         // armed with no entry delay (Instant / Maximum)
  uint16_t exit_remaining{0};  // seconds, while EXIT_DELAY
  std::string alarm_text;      // e.g. "Intrusion alarm", while ALARM
  AlarmKind alarm_kind{AlarmKind::BURGLARY};
  bool silenced{false};         // fire/CO: sounders off after code + Off; a second code + Off clears
  uint16_t alarm_zone{0};       // zone that caused the alarm, 0 if unknown
  uint16_t memory_zone{0};      // alarm memory after silencing, 0 = none
  uint16_t entry_remaining{0};  // seconds, while ENTRY_DELAY
  uint16_t entry_zone{0};       // the entry door that started it
  bool chime{false};
  // The panel's keypad beep code on its latest frame (F7 byte 6): 4 and 5 sound for as long as
  // they're sent; 1-3 are one-shots, so beep_frames counts the frames that carry one and
  // beep_shot is the latest of them.
  uint8_t beep{0};
  uint8_t beep_shot{0};
  uint16_t beep_frames{0};
  bool test_mode{false};  // panel test mode (code + Test)
  // Bumped each time the panel reports an alarm cancelled by a disarm, so the screen confirms it once.
  uint32_t cancels{0};
};

// One entry from the panel's event log. The panel keeps no year.
struct Event {
  uint8_t month{1}, day{1}, hour{0}, minute{0};
  EventKind kind{EventKind::SYSTEM};
  uint8_t partition{0};  // 0 = system
  std::string title;     // "Armed Away"
  std::string sub;       // "User 2" or "Back door · zone 3"
  std::string code;      // the panel's report code, e.g. "E401 · Open/close by user"
};

// Bus counters and recent traffic for Tools → Bus diagnostics. `recent` is newest first and
// already in words; key digits in it are always shown as •.
struct BusStats {
  uint32_t frames{0};
  uint32_t errors{0};
  uint32_t polls{0};
  std::vector<std::string> recent;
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
  bool comm_failure{false};  // the panel couldn't reach the central station
  bool low_battery{false};   // the panel's standby battery

  bool panel_connected{false};
  bool demo{false};  // a simulated panel: the header says so, so nobody mistakes it for the real one
  bool ha_connected{false};
  std::string clock;  // "5:47 PM", from the panel
  uint8_t month{1}, day{1};
  int8_t hour{-1};   // 0-23 with the clock above; -1 until it is known
  std::string date;  // "Sunday, December 13"

  std::vector<Event> events;  // newest first
  BusStats bus;
  // Bumped whenever the panel refuses a code (wrong code), so the pad can say so.
  uint32_t code_refusals{0};
  // Bumped when the panel was told to arm and didn't.
  uint32_t arm_failures{0};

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
  // One key from the Console keypad: '0'-'9', '*', '#', 'A'-'D'. False when it wasn't sent (the
  // send queue was full, or nothing can be sent): the key flashes so a lost keystroke shows.
  virtual bool console_key(uint8_t partition, char key) = 0;
  virtual void panic(uint8_t partition, PanicType type) = 0;
  // Whether this panel has the key for a panic type; the Emergency sheet greys out the others.
  virtual bool can_panic(PanicType type) const { return true; }

  // Ask the panel whether a code is valid and what it may do; `done` runs later, once. Used to
  // open protected pages (Events, Settings, Tools) without this device ever knowing a code.
  virtual void check_code(uint8_t partition, const char *code, std::function<void(CodeCheck)> done) {
    done(CodeCheck::NO_ANSWER);
  }
  // False until the backend knows how to ask the panel (the bus backend: after the Phase 4
  // capture). Until then the protected pages stay locked and say why (Tim, Dec 2026).
  virtual bool can_check_codes() const { return false; }
  // The AUI address this screen answers at (1, 2, 5 or 6; 0 if there is none), the one the YAML
  // gives, and a change made in Tools: saved, and used once nothing is on its way to the panel.
  virtual uint8_t aui_address() const { return 0; }
  virtual uint8_t yaml_aui_address() const { return 0; }
  virtual bool set_aui_address(uint8_t address) { return false; }
  // Code + Chime (9), and code + Test (5) to start panel test mode; disarm ends it.
  virtual void chime(uint8_t partition, const char *code) {}
  // Silence a sounding fire alarm without a code, as the 6270's Silence button does (key 1 alone,
  // Dec 2026 capture). The alarm stays until code + Off clears it.
  virtual void silence_fire(uint8_t partition) {}
  virtual void test_mode(uint8_t partition, const char *code) {}
};

}  // namespace vista_ts_ui
}  // namespace esphome
