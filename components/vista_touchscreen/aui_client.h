// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the GNU Lesser General Public License v2.1.
// See COPYING.LESSER in the project root for details.

#pragma once

// Reads the zone table and the event log from the panel over the AUI, as a 6270 does, at this
// device's address: only the queries a 6270 was seen sending (Ca = how many, Cl = one entry). Also the
// two commands captured from its Security screen, Arm Stay and disarm, and, only when given a time
// source, the one that sets the panel's clock. Nothing else. No ESP-IDF here; tests/test_aui_client.cpp runs it on the
// desktop.
//
// Formats (from the 2026-12 captures, see PLAN.md):
//   request  00 <seq> <cmd> <sub> <text, '=' as F5, ';' as FB>
//   reply    F2 <len> <4 address-bit bytes> 00 <5x> <FE/EC markers> <data> <checksum>
//   zone table  62 0C  "EI=p;Ca" -> count;  "EI=p;EC=n;Cl" -> zone 00 type 00 input 00 NAME
//   event log   6B 09  "EI=0;EJ=14;Ca" -> count; "EI=0;EJ=14;EC=n;Cl" -> "P1 12/11 09:27PM R383 Z013"
//   config      6B 0B  "EC=3;Cl" -> a counter the panel bumps when its programming changes;
//               it also broadcasts "l 0B EC=3;El=<n>" (byte 7 6x, cmd 6C).
//   clock       05 02  "CC" -> "2612140943141": YYMMDDhhmmss and the weekday (0 Sunday), the
//               panel's local time. A 6270 asks every 2 minutes.
//   set clock   05 02  "EC=<EC>2612261211246", same digits -> an empty reply (captured Dec 2026)

#include <cstdint>
#include <ctime>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace esphome::vista_touchscreen {

struct AuiZone {
  uint16_t number{0};
  uint8_t type{0};   // the panel's zone type (9 fire, 14 CO, ...)
  uint8_t input{0};  // 1 wired, 2 on an expander, 3 wireless, 5 key fob button, 9 keypad panic, 0 device
  uint8_t partition{1};
  std::string name;  // as the panel has it, "FRONT DOOR"

  // A zone for the screens, not a key fob button, panic key or device.
  bool is_zone() const { return this->input >= 1 && this->input <= 3; }
};

struct AuiEvent {
  uint8_t partition{0};  // 0 = system
  uint8_t month{1}, day{1}, hour{0}, minute{0};
  char qual{'E'};    // E event/alarm/disarm, R restore/arm
  uint16_t code{0};  // Contact ID event code, e.g. 383
  char who{'Z'};     // Z zone, U user
  uint16_t id{0};    // zone or user number
  std::string raw;   // the record as sent, to tell entries apart
};

struct AuiClock {
  uint16_t year{2000};
  uint8_t month{1}, day{1}, hour{0}, minute{0}, second{0};
};

enum class AuiCodeResult : uint8_t { NONE, MASTER, USER, REFUSED, NO_ANSWER };

class AuiClient {
 public:
  static constexpr size_t MAX_EVENTS = 40;

  explicit AuiClient(uint8_t address = 0) : address_(address) {}
  void set_address(uint8_t address) {
    this->address_ = address;
    this->sign_on();
  }
  // Ask for this address's home partition and select it, as a 6270 does whenever it starts and when
  // programming ends (k 0D, then k 0E EC=<partition>). Sent before anything else.
  void sign_on() { this->need_sign_on_ = true; }
  // How it went, once: empty until known.
  std::string take_sign_on_result() {
    std::string r;
    r.swap(this->sign_on_result_);
    return r;
  }
  // A request is waiting for its answer, or a code check is about to go.
  bool busy() const { return this->step_ != Step::NONE || this->code_waiting_ || !this->command_.empty(); }
  void set_partitions(const std::vector<uint8_t> &p) { this->partitions_ = p; }
  // Zones read before (flash), valid while the panel's config counter still says `counter`.
  void set_cached_zones(int counter, const std::vector<AuiZone> &zones);

  // The next query to send, if one is due: fills `out` with the payload for the keypad reply.
  bool next_request(uint32_t now_ms, std::vector<uint8_t> &out);
  // The request has not gone out on the bus yet: its answer isn't late.
  void still_queued(uint32_t now_ms) {
    if (this->step_ != Step::NONE)
      this->sent_ms_ = now_ms;
  }
  // Every F2 frame from the panel (the 0xF2 header first).
  void on_f2(const uint8_t *frame, int len, uint32_t now_ms);
  // Have the panel check a 4-digit code, as the 6270 does before its CS setup menu (k 0A). False if a
  // check is already waiting. The code is kept only until the request is built, then wiped.
  bool start_code_check(const char *code);
  // The answer, once: NONE until it is known.
  AuiCodeResult take_code_result() {
    AuiCodeResult r = this->code_result_;
    this->code_result_ = AuiCodeResult::NONE;
    return r;
  }
  // Arm Stay (no code) and disarm, as the 6270's Security screen sends them (b 03). Sent next, once:
  // never repeated, and a code is wiped when the request is built. False if the code isn't 4 digits.
  void start_arm_stay();
  bool start_disarm(const char *code);
  // How the last command went, once: empty until known, then "accepted", "refused", "no answer" or
  // the reply's bytes.
  std::string take_command_result() {
    std::string r;
    r.swap(this->command_result_);
    return r;
  }
  // What a code-check reply means: the reply the master code got (Dec 2026) master; the same
  // shape with other values, a user code (not seen yet); "???", an FD error or anything else refused.
  static AuiCodeResult code_reply(const std::string &data);
  // Look for new events soon (after an arm, disarm or alarm), instead of at the next minute.
  void check_events_soon(uint32_t now_ms) { this->next_event_check_ms_ = now_ms + 3000; }

  // Bumped when the zone table or the event list changes.
  uint32_t zones_version() const { return this->zones_version_; }
  uint32_t events_version() const { return this->events_version_; }
  const std::vector<AuiZone> &zones() const { return this->zones_; }
  // Every entry of the table was read: a zone that isn't in it is no longer programmed. When false, the
  // table is read again at the next look at the config counter.
  bool zones_complete() const { return this->zones_complete_; }
  int config_counter() const { return this->counter_; }
  const std::deque<AuiEvent> &events() const { return this->events_; }  // newest first
  // The panel's time at `now_ms`: the last reading plus the time since. False until it has been read.
  // `out` is filled as gmtime would fill it (tm_wday, tm_yday included), in the panel's local time.
  bool panel_time(uint32_t now_ms, struct tm &out) const;
  // Set the panel's clock from this when a reading is more than a minute off. Fills in the local time
  // (tm_wday too); false while it isn't known. Without a source the panel's clock is never set.
  void set_time_source(std::function<bool(struct tm &)> source) { this->time_source_ = std::move(source); }
  // How setting the clock went, once: empty until known.
  std::string take_clock_result() {
    std::string r;
    r.swap(this->clock_result_);
    return r;
  }

  // The data of a reply frame, header markers stripped; false when it isn't a reply to `address`.
  static bool reply_data(const uint8_t *frame, int len, uint8_t address, std::string &data);
  static bool parse_zone(const std::string &data, AuiZone &z);
  static bool parse_event(const std::string &data, AuiEvent &e);
  static bool parse_clock(const std::string &data, AuiClock &c);

 protected:
  enum class Step : uint8_t {
    NONE,
    COUNTER,
    ZONE_COUNT,
    ZONE,
    EVENT_COUNT,
    EVENT,
    CODE_CHECK,
    COMMAND,
    HOME,
    SELECT,
    CLOCK,
    SET_CLOCK
  };

  void request_(Step step, uint32_t now_ms, std::vector<uint8_t> &out);
  // Whether `data` has the form of an answer to `step`. The sequence bits come first; this catches a
  // leftover that shares them, as one from before a restart may (one in eight).
  static bool fits_(Step step, const std::string &data);
  void answer_(const std::string &data, uint32_t now_ms);
  void finish_events_();
  void check_drift_(uint32_t now_ms);

  uint8_t address_;
  bool need_sign_on_{true};
  char home_{0};  // the partition the panel gave, while it is being selected
  std::string sign_on_result_;
  bool code_waiting_{false};
  char code_[4]{};
  AuiCodeResult code_result_{AuiCodeResult::NONE};
  std::vector<uint8_t> command_;  // waiting to go: what follows 62 03
  std::string command_result_;
  std::vector<uint8_t> partitions_{1};
  uint8_t seq_{0x6F};

  // The query in flight.
  Step step_{Step::NONE};
  uint32_t sent_ms_{0};
  uint8_t tries_{0};
  uint32_t last_sent_ms_{0};

  // The panel's clock.
  bool have_clock_{false};
  AuiClock clock_;
  uint32_t clock_ms_{0};  // when it was read
  uint32_t next_clock_ms_{0};
  bool clock_due_{true};

  // Setting it.
  std::function<bool(struct tm &)> time_source_;
  bool set_clock_due_{false};
  struct tm set_time_{};        // what is being sent
  int64_t clock_drift_{0};      // seconds the panel was ahead, at the last reading
  bool clock_answered_{false};  // the panel has answered a set, at clock_answered_ms_
  uint32_t clock_answered_ms_{0};
  std::string clock_result_;

  // Configuration counter.
  int counter_{-1};         // as last read
  int cached_counter_{-1};  // what the cached zones were read under
  bool need_counter_{true};
  uint32_t counter_read_ms_{0};

  // Zone table download.
  bool need_zones_{false};
  size_t zone_part_{0};  // index into partitions_
  int zone_count_{0};
  int zone_n_{0};
  std::vector<AuiZone> zones_, new_zones_;
  bool zones_complete_{false};
  bool zone_missed_{false};  // this download had a query with no usable answer
  uint32_t zones_version_{0};

  // Event log.
  bool events_loaded_{false};   // the count has been read once
  bool reading_events_{false};  // part way through reading entries
  int event_count_{-1};
  int event_n_{0};
  std::vector<AuiEvent> fresh_;  // newest first, read since the last known newest
  std::deque<AuiEvent> events_;
  uint32_t next_event_check_ms_{0};
  uint32_t events_version_{0};
};

}  // namespace esphome::vista_touchscreen
