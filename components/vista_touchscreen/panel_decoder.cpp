// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the GNU Lesser General Public License v2.1.
// See COPYING.LESSER in the project root for details.

#include "panel_decoder.h"

#include <algorithm>
#include <cctype>
#include <cstring>

#include "ecp_bus/constants.h"

namespace esphome::vista_touchscreen {

using vista_ts_ui::AlarmKind;
using vista_ts_ui::ArmMode;
using vista_ts_ui::Partition;
using vista_ts_ui::PartitionState;
using vista_ts_ui::Zone;
using vista_ts_ui::ZoneState;

// How long the display may go without naming a zone before it counts as closed again. The keypad
// rotates through every message in turn, about 4 s each, so this must outlast a full rotation.
static constexpr uint32_t ZONE_TTL_MS = 30000;
// A transmitter's low battery is named only now and then.
static constexpr uint32_t LOBAT_TTL_MS = 10 * 60 * 1000;
// Panel-wide messages (panel battery, communication failure) are held this long after the last sighting.
static constexpr uint32_t SYSTEM_TTL_MS = 10 * 60 * 1000;
// An alarm is held this long after the last frame that showed it, so a display that rotates between
// "ALARM 03" and another message doesn't flicker the screen out of its alarm page.
static constexpr uint32_t ALARM_HOLD_MS = 12000;
// The display runs behind the fault map: it may still name a zone the map has just closed. If it goes on
// for longer than this, a map was missed and the display is believed.
static constexpr uint32_t MAP_LEAD_MS = 5000;

// ---- Decoding --------------------------------------------------------------------------

static int bcd(uint8_t b) { return (b >> 4) * 10 + (b & 0x0F); }

// "FAULT 104 GARAGE" -> 104; -1 when the line doesn't start with a word and a number.
static int zone_from_line(const std::string &s, size_t *rest = nullptr) {
  size_t p = 0;
  while (p < s.size() && s[p] == ' ')
    p++;
  size_t w = p;
  while (p < s.size() && isalpha(static_cast<unsigned char>(s[p])))
    p++;
  if (p == w || p >= s.size() || s[p] != ' ')
    return -1;
  while (p < s.size() && s[p] == ' ')
    p++;
  int n = -1;
  for (; p < s.size() && isdigit(static_cast<unsigned char>(s[p])); p++) {
    n = (n < 0 ? 0 : n) * 10 + (s[p] - '0');
    if (n > 1000)
      n = 1000;
  }
  if (rest != nullptr)
    *rest = p;
  return n;
}

// 16 display bytes to UTF-8. The two extended characters known so far (Swedish keypads) map as in
// vistaECP's translation.h; anything else above 0x7F passes through as Latin-1.
static std::string display_text(const uint8_t *src, bool strip_backlight) {
  std::string out;
  for (int i = 0; i < 16; i++) {
    uint8_t c = src[i];
    if (i == 0 && strip_backlight)
      c &= 0x7F;
    if (c == 0)
      break;
    if (c > 0x7F) {
      uint8_t u = c == 0xE1 ? 0xE4 : c == 0xEF ? 0xF6 : c;
      out += static_cast<char>(0xC0 | (u >> 6));
      out += static_cast<char>(0x80 | (u & 0x3F));
    } else {
      out += static_cast<char>(c);
    }
  }
  return out;
}

bool PanelDecoder::decode(const uint8_t *b, int len, F7Flags &f) {
  if (len < 44)
    return false;
  memcpy(f.keypads, b + 1, 4);
  f.zone = bcd(b[5]);
  f.beeps = b[6] & K_BIT_MASK_BYTE1_BEEP;
  f.night = b[6] & K_BIT_MASK_BYTE1_NIGHT;
  f.armed_stay = b[7] & K_BIT_MASK_BYTE2_ARMED_STAY;
  f.low_battery = b[7] & K_BIT_MASK_BYTE2_LOW_BAT;
  f.fire_zone = b[7] & K_BIT_MASK_BYTE2_ALARM_ZONE;
  f.ready = b[7] & K_BIT_MASK_BYTE2_READY;
  f.system_flag = b[7] & K_BIT_MASK_BYTE2_SYSTEM_FLAG;
  f.check = b[7] & K_BIT_MASK_BYTE2_CHECK_FLAG;
  f.fire = b[7] & K_BIT_MASK_BYTE2_FIRE;
  f.instant = b[8] & K_BIT_MASK_BYTE3_INSTANT;
  f.program_mode = b[8] & K_BIT_MASK_BYTE3_PROGRAM;
  f.chime = b[8] & K_BIT_MASK_BYTE3_CHIME_MODE;
  f.bypass = b[8] & K_BIT_MASK_BYTE3_BYPASS;
  f.ac_power = b[8] & K_BIT_MASK_BYTE3_AC_POWER;
  f.armed_away = b[8] & K_BIT_MASK_BYTE3_ARMED_AWAY;
  f.zone_alarm = (b[8] & K_BIT_MASK_BYTE3_ZONE_ALARM) && !f.system_flag;
  f.in_alarm = b[8] & K_BIT_MASK_BYTE3_IN_ALARM;
  f.line1 = display_text(b + 12, true);
  f.line2 = display_text(b + 28, false);
  // Byte 5 is BCD and stops at 99; above 0x90, or when it isn't BCD at all ("Alarm Canceled" sends
  // CA), the number is read from the text (as vistaECP does), and there may be none.
  if (b[5] > 0x90 || (b[5] & 0x0F) > 9)
    f.zone = zone_from_line(f.line1);
  return true;
}

// F8 <addr> 10 5A 00 03 0A 0A <b0>..<b9> <checksum>: byte n, bit b is zone 8n + b + 1. The top two bits
// of <addr> are a sequence count.
bool PanelDecoder::decode_fault_map(const uint8_t *b, int len, uint8_t (&map)[FAULT_MAP_BYTES]) {
  if (len != 19 || b[0] != 0xF8 || b[2] != 0x10 || b[3] != 0x5A || b[4] != 0x00 || b[5] != 0x03)
    return false;
  memcpy(map, b + 8, FAULT_MAP_BYTES);
  return true;
}

// ---- Model upkeep ------------------------------------------------------------------------

void PanelDecoder::add_partition(uint8_t number, uint8_t keypad_address) {
  Track t;
  t.number = number;
  t.keypad = keypad_address;
  this->tracks_.push_back(t);
  if (this->part_(number) == nullptr) {
    Partition p;
    p.number = number;
    p.ready = false;
    this->model_.partitions.push_back(p);
  }
}

void PanelDecoder::add_zone(uint16_t number, uint8_t partition, const std::string &name, ZoneType type) {
  Zone z;
  z.number = number;
  z.partition = partition;
  z.name = name.empty() ? "Zone " + std::to_string(number) : name;
  z.type = type;
  z.state = this->rest_state_(number);
  this->model_.zones.push_back(z);
}

std::string PanelDecoder::log_text(const uint8_t *buf, int len) {
  static const char HEX[] = "0123456789ABCDEF";
  const uint8_t head = len > 0 ? buf[0] : 0;
  const bool f7 = head == 0xF7;
  const bool panel = f7 || head == 0xF2 || head == 0xF8 || head == 0xF9 || head == 0xFA || head == 0xFB;
  std::string s;
  for (int i = 0; i < len; i++) {
    const uint8_t hi = buf[i] >> 4, lo = buf[i] & 0x0F;
    const bool digit = (hi == 0 || hi == 3 || hi == 6) && lo <= 9;
    if (i > 0)
      s += ' ';
    s += HEX[hi];
    s += digit && (!panel || (f7 && i >= 12)) ? 'x' : HEX[lo];
  }
  return s;
}

size_t PanelDecoder::keep_zones(const std::vector<uint16_t> &numbers) {
  auto &zones = this->model_.zones;
  const size_t before = zones.size();
  auto gone = [&numbers](const Zone &z) {
    return z.state != ZoneState::ALARM && std::find(numbers.begin(), numbers.end(), z.number) == numbers.end();
  };
  zones.erase(std::remove_if(zones.begin(), zones.end(), gone), zones.end());
  if (zones.size() != before)
    this->changed_();
  return before - zones.size();
}

Partition *PanelDecoder::part_(uint8_t number) {
  for (auto &p : this->model_.partitions)
    if (p.number == number)
      return &p;
  return nullptr;
}

PanelDecoder::Seen &PanelDecoder::seen_for_(uint16_t zone) {
  for (auto &s : this->seen_)
    if (s.first == zone)
      return s.second;
  this->seen_.push_back({zone, Seen{}});
  return this->seen_.back().second;
}

static std::string upper(const std::string &s) {
  std::string u = s;
  for (auto &c : u)
    c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
  return u;
}

static ZoneType guess_type(const std::string &name_upper) {
  auto has = [&](const char *w) { return name_upper.find(w) != std::string::npos; };
  if (has("SMOKE") || has("FIRE") || has("HEAT"))
    return ZoneType::SMOKE;
  if (name_upper == "CO" || has(" CO") || has("CO ") || has("CARBON"))
    return ZoneType::CO;
  if (has("GLASS"))
    return ZoneType::GLASS;
  if (has("MOTION") || has("PIR"))
    return ZoneType::MOTION;
  if (has("WINDOW") || has("WIN "))
    return ZoneType::WINDOW;
  if (has("DOOR") || has("DR"))
    return ZoneType::DOOR;
  return ZoneType::OTHER;
}

std::string PanelDecoder::tidy_name(const std::string &raw) {
  // Collapse spaces, then sentence case: "GARAGE  DOOR " -> "Garage door".
  std::string name;
  for (char c : raw)
    if (c != ' ' || (!name.empty() && name.back() != ' '))
      name += c;
  while (!name.empty() && name.back() == ' ')
    name.pop_back();
  for (size_t i = 0; i < name.size(); i++)
    name[i] = static_cast<char>(i == 0 ? toupper(static_cast<unsigned char>(name[i]))
                                       : tolower(static_cast<unsigned char>(name[i])));
  return name;
}

ZoneType PanelDecoder::zone_type(uint8_t panel_type, const std::string &name) {
  // The panel's own type settles fire and CO; for the rest the name says more (type 3,
  // perimeter, is both doors and windows).
  if (panel_type == 9 || panel_type == 16)
    return ZoneType::SMOKE;
  if (panel_type == 14)
    return ZoneType::CO;
  ZoneType t = guess_type(upper(name));
  if (t == ZoneType::OTHER && (panel_type == 4 || panel_type == 10))
    return ZoneType::MOTION;
  return t;
}

// The zone the display names, added to the model the first time it's seen. Its name comes from the
// display ("FAULT 04 GARAGE" / "DOOR" -> "Garage door") unless the YAML gave one.
Zone *PanelDecoder::zone_(uint16_t number, uint8_t partition, const F7Flags &f) {
  for (auto &z : this->model_.zones)
    if (z.number == number)
      return &z;
  size_t rest = 0;
  std::string name;
  if (zone_from_line(f.line1, &rest) == number)
    name = tidy_name(f.line1.substr(rest) + " " + f.line2);
  this->add_zone(number, partition, name, zone_type(0, name));
  return &this->model_.zones.back();
}

void PanelDecoder::on_fault_map(const uint8_t (&map)[FAULT_MAP_BYTES], uint32_t now) {
  memcpy(this->fault_map_, map, FAULT_MAP_BYTES);
  this->map_seen_ = true;
  this->map_ms_ = now;
  bool changed = false;
  for (auto &z : this->model_.zones) {
    if (!this->map_covers_(z.number))
      continue;
    const ZoneState rest = this->rest_state_(z.number);
    // Bypass, alarm and check outlast the fault; an open zone hides its transmitter's low battery.
    if (z.state == ZoneState::OPEN || z.state == ZoneState::CLOSED ||
        (z.state == ZoneState::TROUBLE && z.trouble == "Low battery" && rest == ZoneState::OPEN)) {
      changed |= z.state != rest;
      z.state = rest;
    }
  }
  if (changed)
    this->changed_();
}

void PanelDecoder::forget_fault_map(uint32_t now) {
  if (!this->map_seen_)
    return;
  // Zones open in the map get the display's usual time to name them.
  for (auto &z : this->model_.zones)
    if (this->map_open_(z.number))
      this->seen_for_(z.number).open_ms = now;
  this->map_seen_ = false;
}

void PanelDecoder::on_f7(const F7Flags &f, uint32_t now) {
  size_t ti = 0;
  for (; ti < this->tracks_.size(); ti++)
    if (f.for_keypad(this->tracks_[ti].keypad))
      break;
  if (ti == this->tracks_.size())
    return;  // for a keypad we don't follow
  Track &t = this->tracks_[ti];
  Partition *p = this->part_(t.number);
  if (p == nullptr)
    return;

  // The first partition is the one this screen's Console shows.
  if (ti == 0) {
    auto pad = [](std::string s) {
      s.resize(16, ' ');
      return s;
    };
    this->model_.lcd_line1 = pad(f.line1);
    this->model_.lcd_line2 = pad(f.line2);
    this->model_.led_ready = f.ready;
    this->model_.led_armed = f.armed();
  }
  this->model_.ac_power = f.ac_power;
  // The keypad beep code, for the annunciator: also in program mode, where keypads beep too.
  p->beep = f.beeps;
  if (f.beeps >= 1 && f.beeps <= 3) {
    p->beep_shot = f.beeps;
    p->beep_frames++;
  }
  std::string text = upper(f.line1 + " " + f.line2);
  // The panel's own battery. "SYSTEM LO BAT" has the system flag and a number that isn't a zone
  // (08, captured Dec 2026); "LOBAT 13", a transmitter's, has no system flag.
  if (f.low_battery && (f.system_flag || (f.check && f.zone == 0))) {
    this->model_.low_battery = true;
    this->battery_seen_ms_ = now;
  }
  if (f.system_flag && text.find("COMM") != std::string::npos) {
    this->model_.comm_failure = true;
    this->comm_seen_ms_ = now;
  }
  if (f.program_mode) {
    this->changed_();
    return;  // the display is the installer's menu; nothing in it is zone status
  }

  bool armed = f.armed();
  // During the exit delay the zone byte is the countdown ("May Exit Now 45"), not a zone.
  const bool exit_text = text.find("MAY EXIT") != std::string::npos || text.find("EXIT NOW") != std::string::npos;
  uint16_t zn = !exit_text && f.zone >= 1 && f.zone <= 999 ? static_cast<uint16_t>(f.zone) : 0;
  const bool cancel_text = !armed && text.find("CANCEL") != std::string::npos;
  // An alarm now (Dec 2026 captures, Vista-20P):
  //  - burglary: the in-alarm bit, until the first code + Off; then "ALARM 09 ..." stays with only
  //    the zone-alarm bit as the alarm memory, alternating with "Alarm Canceled";
  //  - fire: the fire bit while sounding and the fire-zone bit until cleared; the in-alarm bit
  //    is never set;
  //  - panic (95, 96, 99): the in-alarm bit drops after a few seconds while "ALARM 99" and the
  //    zone-alarm bit stay until code + Off, which goes straight to DISARMED.
  const bool panic_zone = zn == 95 || zn == 96 || zn == 99;
  bool alarm_frame =
      f.in_alarm || f.fire || f.fire_zone || (armed && f.zone_alarm) || (panic_zone && f.zone_alarm && !cancel_text);

  // ---- Zones named on the display ----
  // A system message ("AC LOSS", "COMM. FAILURE") may carry a number that isn't a zone; "CHECK nn"
  // is the exception.
  if (zn != 0 && (!f.system_flag || f.check)) {
    Zone *z = this->zone_(zn, t.number, f);
    Seen &s = this->seen_for_(zn);
    if (f.check) {
      z->state = ZoneState::TROUBLE;
      z->trouble = "Check";
      s.trouble_ms = now;
    } else if (f.low_battery && !f.system_flag) {
      // "LOBAT 13": a transmitter's battery, not a fault.
      if (z->state != ZoneState::BYPASSED && z->state != ZoneState::ALARM && !this->map_open_(zn)) {
        z->state = ZoneState::TROUBLE;
        z->trouble = "Low battery";
      }
      s.trouble_ms = now;
    } else if (alarm_frame && (f.zone_alarm || f.fire_zone)) {
      z->state = ZoneState::ALARM;
      s.open_ms = now;
    } else if (f.zone_alarm || f.fire_zone) {
      // Alarm memory: says nothing about the zone now.
    } else if (f.bypass && !armed && !f.system_flag) {
      z->state = ZoneState::BYPASSED;
      s.bypass_ms = now;
    } else if (!f.system_flag && !f.bypass && !armed && !f.ready &&
               (!this->map_covers_(zn) || this->map_open_(zn) || now - this->map_ms_ > MAP_LEAD_MS)) {
      if (z->state != ZoneState::BYPASSED)
        z->state = ZoneState::OPEN;
      s.open_ms = now;
    }
  }
  // Ready means nothing is open (the fault map, when there is one, knows better); the bypass light off while disarmed
  // means nothing is bypassed.
  for (auto &z : this->model_.zones) {
    if (z.partition != t.number)
      continue;
    if (f.ready && z.state == ZoneState::OPEN)
      z.state = this->rest_state_(z.number);
    if (!f.bypass && !armed && z.state == ZoneState::BYPASSED)
      z.state = this->rest_state_(z.number);
  }

  // ---- Partition state ----
  // "Alarm Canceled": an alarm stopped by a disarm was reported as cancelled. The display repeats
  // it (alternating with the alarm memory) and again after the second code + Off: counted once
  // per alarm.
  if (cancel_text && !t.cancel_counted) {
    p->cancels++;
    t.cancel_counted = true;
  }
  p->ready = f.ready;
  p->chime = f.chime;
  // Code + 5 asks "1=Dial, 0=Walk"; the walk test shows "Test In Progress" until a disarm.
  if (text.find("TEST IN PROGRESS") != std::string::npos)
    p->test_mode = true;
  else if (text.find("DISARMED") != std::string::npos || armed)
    p->test_mode = false;
  if (alarm_frame) {
    t.last_alarm_ms = now;
    if (zn != 0)
      p->alarm_zone = zn;
    const Zone *az = p->alarm_zone != 0 ? this->model_.zone(p->alarm_zone) : nullptr;
    // Fire by the panel's fire bits; CO by the zone's type; 95, 96 and 99 are the panic keys' zones.
    AlarmKind kind = AlarmKind::BURGLARY;
    if (f.fire || f.fire_zone)
      kind = AlarmKind::FIRE;
    else if (az != nullptr && az->type == ZoneType::CO)
      kind = AlarmKind::CO;
    else if (zn == 95 || zn == 96 || zn == 99)
      kind = AlarmKind::PANIC;
    // Fire, CO and panic alarms can happen while disarmed, so arming can't tell a rotating display
    // from the end of the alarm for them; they are held the same way an armed alarm is.
    t.alarm_hold = kind != AlarmKind::BURGLARY;
    t.alarm_fire = kind == AlarmKind::FIRE || kind == AlarmKind::CO;
    if (p->state != PartitionState::ALARM) {
      p->silenced = false;
      t.cancel_counted = false;
    }
    p->state = PartitionState::ALARM;
    p->alarm_kind = kind;
    p->alarm_text = kind == AlarmKind::FIRE    ? "Fire alarm"
                    : kind == AlarmKind::CO    ? "CO alarm"
                    : kind == AlarmKind::PANIC ? "Panic alarm"
                                               : "Intrusion alarm";
    // Silenced: a fire alarm's fire bit drops while the fire-zone bit and "FIRE 95" stay (captured);
    // a code + Off then clears it. CO's bits haven't been captured: taken as the in-alarm bit dropping.
    if (kind == AlarmKind::FIRE && f.fire_zone && !f.fire)
      p->silenced = true;
    else if (kind == AlarmKind::CO && !f.in_alarm)
      p->silenced = true;
    if (armed)
      p->mode = f.armed_away ? ArmMode::AWAY : f.night ? ArmMode::NIGHT : ArmMode::STAY;
  } else if (p->state == PartitionState::ALARM && now - t.last_alarm_ms < ALARM_HOLD_MS && (armed || t.alarm_hold) &&
             !f.ready) {
    // Still alarm: the display has rotated to another message for a moment. Ready ends it at once:
    // the panel has been disarmed or cleared.
  } else {
    if (p->state == PartitionState::ALARM) {
      p->memory_zone = p->alarm_zone;
      p->alarm_text.clear();
      p->alarm_zone = 0;
      p->alarm_kind = AlarmKind::BURGLARY;
      p->silenced = false;
      for (auto &z : this->model_.zones)
        if (z.partition == t.number && z.state == ZoneState::ALARM)
          z.state = this->rest_state_(z.number);
    }
    if (!armed) {
      p->state = PartitionState::DISARMED;
      p->instant = false;
      p->exit_remaining = p->entry_remaining = 0;
      t.exit_started_ms = t.entry_started_ms = 0;
      t.exit_panel_ms = 0;
      // "ALARM 03" while disarmed is the alarm memory; it goes when code + Off clears it.
      if (f.zone_alarm && zn != 0)
        p->memory_zone = zn;
      else if (text.find("DISARMED") != std::string::npos)
        p->memory_zone = 0;
    } else {
      p->mode = f.armed_away ? ArmMode::AWAY : f.night ? ArmMode::NIGHT : ArmMode::STAY;
      p->instant = f.instant;
      if (text.find("DISARM SYSTEM") != std::string::npos || text.find("ALARM OCCURS") != std::string::npos) {
        if (t.entry_started_ms == 0)
          t.entry_started_ms = now;
        p->state = PartitionState::ENTRY_DELAY;
      } else if (exit_text) {
        if (t.exit_started_ms == 0)
          t.exit_started_ms = now;
        if (f.zone >= 1 && f.zone <= 99) {
          t.exit_panel_left = static_cast<uint16_t>(f.zone);
          t.exit_panel_ms = now;
        }
        p->state = PartitionState::EXIT_DELAY;
        t.entry_started_ms = 0;
      } else {
        p->state = PartitionState::ARMED;
        t.exit_started_ms = t.entry_started_ms = 0;
        t.exit_panel_ms = 0;
      }
    }
  }
  this->tick(now);
  this->changed_();
}

void PanelDecoder::tick(uint32_t now) {
  bool changed = false;
  // The panel doesn't send the delay's length or what is left, so the screen counts the
  // programmed delay itself and holds at 1 until the panel moves on.
  for (auto &t : this->tracks_) {
    Partition *p = this->part_(t.number);
    if (p == nullptr)
      continue;
    auto left = [now](uint32_t started, uint16_t total) -> uint16_t {
      uint32_t gone = (now - started) / 1000;
      return gone + 1 >= total ? 1 : static_cast<uint16_t>(total - gone);
    };
    if (p->state == PartitionState::EXIT_DELAY && t.exit_panel_ms != 0) {
      // The panel's count, carried on between its frames.
      uint32_t gone = (now - t.exit_panel_ms) / 1000;
      uint16_t r = gone + 1 >= t.exit_panel_left ? 1 : static_cast<uint16_t>(t.exit_panel_left - gone);
      changed |= r != p->exit_remaining;
      p->exit_remaining = r;
    } else if (p->state == PartitionState::EXIT_DELAY && t.exit_started_ms != 0) {
      uint16_t r = left(t.exit_started_ms, this->exit_s_);
      changed |= r != p->exit_remaining;
      p->exit_remaining = r;
    }
    if (p->state == PartitionState::ENTRY_DELAY && t.entry_started_ms != 0) {
      uint16_t r = left(t.entry_started_ms, this->entry_s_);
      changed |= r != p->entry_remaining;
      p->entry_remaining = r;
    }
  }
  for (auto &z : this->model_.zones) {
    Seen &s = this->seen_for_(z.number);
    if (z.state == ZoneState::OPEN && !this->map_open_(z.number) && now - s.open_ms > ZONE_TTL_MS) {
      z.state = ZoneState::CLOSED;
      changed = true;
    }
    uint32_t ttl = z.trouble == "Low battery" ? LOBAT_TTL_MS : ZONE_TTL_MS;
    if (z.state == ZoneState::TROUBLE && now - s.trouble_ms > ttl) {
      z.state = this->rest_state_(z.number);
      z.trouble.clear();
      changed = true;
    }
  }
  if (this->model_.low_battery && now - this->battery_seen_ms_ > SYSTEM_TTL_MS) {
    this->model_.low_battery = false;
    changed = true;
  }
  if (this->model_.comm_failure && now - this->comm_seen_ms_ > SYSTEM_TTL_MS) {
    this->model_.comm_failure = false;
    changed = true;
  }
  if (changed)
    this->changed_();
}

}  // namespace esphome::vista_touchscreen
