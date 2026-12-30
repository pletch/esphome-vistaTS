// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the GNU Lesser General Public License v2.1.
// See COPYING.LESSER in the project root for details.

#pragma once

// Turns the panel's F7 keypad frames and F8 zone fault map into the touchscreen's AlarmModel.
//
// No ESP-IDF here, so tests/test_panel_decoder.cpp builds and runs it on a desktop. The byte layout
// and the rules (which flags may open a zone, holding the alarm across a rotating display, the
// zone time-out) follow vistaECP-idf's packet_dispatcher and partition_manager, which were worked
// out on a real Vista-20P; this is a smaller version of them, not a copy (see SYNC.md).

#include <cstdint>
#include <string>
#include <vector>

#include "esphome/components/vista_ts_ui/alarm_model.h"

namespace esphome::vista_touchscreen {

using vista_ts_ui::AlarmModel;
using vista_ts_ui::ZoneType;

// One F7 frame, decoded. Field meanings as in vistaECP's StatusFlags.
struct F7Flags {
  uint8_t keypads[4]{};  // address bits: byte (addr >> 3), bit (addr & 7)
  int zone{0};
  uint8_t beeps{0};
  bool night{false}, armed_stay{false}, armed_away{false}, instant{false};
  bool ready{false}, low_battery{false}, check{false}, fire{false}, fire_zone{false}, system_flag{false};
  bool in_alarm{false}, zone_alarm{false}, ac_power{false}, chime{false}, bypass{false}, program_mode{false};
  std::string line1, line2;  // the two 16-character display lines, trailing spaces kept

  bool for_keypad(uint8_t address) const { return (this->keypads[address >> 3] >> (address & 7)) & 1; }
  bool armed() const { return this->armed_away || this->armed_stay || this->night || this->instant; }
};

class PanelDecoder {
 public:
  explicit PanelDecoder(AlarmModel &model) : model_(model) {}

  // Each partition is followed through a keypad address assigned to it in the panel (the
  // touchscreen's own address, or a keypad's). The first one is the one the Console shows.
  void add_partition(uint8_t number, uint8_t keypad_address);
  // Zones known in advance keep their name and type; others are added as the display names them.
  void add_zone(uint16_t number, uint8_t partition, const std::string &name, ZoneType type);
  // "GARAGE  DOOR " -> "Garage door".
  static std::string tidy_name(const std::string &raw);
  // From the panel's zone type (0 = unknown) and the name.
  static ZoneType zone_type(uint8_t panel_type, const std::string &name);
  void set_delays(uint16_t exit_s, uint16_t entry_s) {
    this->exit_s_ = exit_s;
    this->entry_s_ = entry_s;
  }

  // Decodes a frame as the bus layer delivers it (payload[0] = 0xF7, at least 44 bytes).
  // Returns false for a frame too short to read.
  static bool decode(const uint8_t *buf, int len, F7Flags &out);

  // Applies one frame. now_ms is any monotonic millisecond clock.
  void on_f7(const F7Flags &f, uint32_t now_ms);

  // The zone fault map: record 03 of the status table the panel sends to address 25 (F8). It lists every
  // faulted zone, bypassed or not and armed or not, and comes each time one opens or closes. Not every
  // Vista-20P sends it (from revision 10 always; 9.12 and 9.18 by the second entry of *91).
  static constexpr int FAULT_MAP_BYTES = 10;  // zones 1-80
  // Copies the map out of a frame as the bus layer delivers it (payload[0] = 0xF8, checksum already
  // checked). Returns false for the table's other records.
  static bool decode_fault_map(const uint8_t *buf, int len, uint8_t (&map)[FAULT_MAP_BYTES]);
  // From the first map on, it alone opens and closes the zones it covers; the display still gives bypass,
  // alarm, check and low battery, and is the fallback when there is no map.
  void on_fault_map(const uint8_t (&map)[FAULT_MAP_BYTES], uint32_t now_ms);
  // A map may have been missed: go by the display until the next one.
  void forget_fault_map(uint32_t now_ms);

  // A damaged or unknown packet in hex, for the log. A second hex digit that could be a key of a code (0x,
  // 3x or 6x: raw, ASCII and as a 6270 sends it) is shown as x, except in the panel's own frames; there
  // only the display text of an F7 can hold one.
  static std::string log_text(const uint8_t *buf, int len);

  // Drops the zones not in `numbers`, except one in alarm. Returns how many went.
  size_t keep_zones(const std::vector<uint16_t> &numbers);

  // Countdowns and time-outs; call often (every loop is fine).
  void tick(uint32_t now_ms);

 protected:
  struct Track {
    uint8_t number{1};
    uint8_t keypad{0};
    uint32_t last_alarm_ms{0};
    bool alarm_fire{false};      // fire or CO: silenced first, then cleared
    bool alarm_hold{false};      // held across a rotating display even while disarmed
    bool cancel_counted{false};  // this alarm's cancel has been counted (the display repeats it)
    uint32_t exit_started_ms{0};
    // The panel's own exit countdown ("May Exit Now 45", also in the zone byte) and when it said so.
    uint16_t exit_panel_left{0};
    uint32_t exit_panel_ms{0};
    uint32_t entry_started_ms{0};
  };
  struct Seen {
    uint32_t open_ms{0}, bypass_ms{0}, trouble_ms{0};
  };

  vista_ts_ui::Partition *part_(uint8_t number);
  vista_ts_ui::Zone *zone_(uint16_t number, uint8_t partition, const F7Flags &f);
  bool map_covers_(uint16_t zone) const { return this->map_seen_ && zone >= 1 && zone <= FAULT_MAP_BYTES * 8; }
  // Open in the fault map; false without one.
  bool map_open_(uint16_t zone) const {
    return this->map_covers_(zone) && ((this->fault_map_[(zone - 1) / 8] >> ((zone - 1) % 8)) & 1);
  }
  // What a zone goes back to when a bypass, alarm or trouble ends.
  vista_ts_ui::ZoneState rest_state_(uint16_t zone) const {
    return this->map_open_(zone) ? vista_ts_ui::ZoneState::OPEN : vista_ts_ui::ZoneState::CLOSED;
  }
  void changed_() { this->model_.version++; }

  AlarmModel &model_;
  std::vector<Track> tracks_;
  std::vector<std::pair<uint16_t, Seen>> seen_;
  Seen &seen_for_(uint16_t zone);
  uint16_t exit_s_{60}, entry_s_{30};
  uint8_t fault_map_[FAULT_MAP_BYTES]{};
  bool map_seen_{false};
  uint32_t map_ms_{0};  // when the last map came
  uint32_t comm_seen_ms_{0};
  uint32_t battery_seen_ms_{0};
};

}  // namespace esphome::vista_touchscreen
