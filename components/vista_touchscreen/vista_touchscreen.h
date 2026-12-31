// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the GNU Lesser General Public License v2.1.
// See COPYING.LESSER in the project root for details.

#pragma once

#include <atomic>
#include <cstdint>
#include <string>

#include "esphome/components/vista_ts_ui/alarm_model.h"
#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/preferences.h"
#ifdef USE_TIME
#include "esphome/components/time/real_time_clock.h"
#endif

#include "aui_client.h"
#include "panel_decoder.h"
#include "raw_dump.h"
#include "ecp_bus/vista_bus.h"

namespace esphome::vista_touchscreen {

// A 6270-class touchscreen on the Vista ECP keypad bus.
//
// Phase 1: owns a VistaBus (from the honeywell-ecp-bus component, see SYNC.md),
// starts it on one UART with no monitor UART, and drains what it receives on a
// dedicated task, counting frames by header.  Nothing is ever queued for
// transmission, and the bus code only writes when something is queued, so the
// device is listen-only.
//
// Everything alarm-related here runs from the bus alone.  It must never wait
// on, or require, the api or wifi components: the touchscreen has to work
// when Home Assistant is unreachable.
// The real panel behind the screens. Phase 2: the keypad display frames (F7) fill the AlarmModel.
// Phase 3 (`transmit: true`): commands go out as keypad keys at this device's address, the way a
// 6270 sends Console keys; AUI commands replace them after the Phase 4 captures.
class VistaTouchscreen : public Component, public vista_ts_ui::AlarmBackend {
 public:
  void set_pins(int rx_pin, int tx_pin, int uart_num) {
    rx_pin_ = rx_pin;
    tx_pin_ = tx_pin;
    uart_num_ = uart_num;
  }
  // False when the interface inverts Yellow itself (the BJT boards).
  void set_invert_rx(bool invert) { invert_rx_ = invert; }
  void set_address(uint8_t address) { address_ = address; }
  void set_transmit(bool on) { transmit_ = on; }
  void set_raw_dump(bool on) { raw_dump_ = on; }
#ifdef USE_TIME
  // Keep the panel's clock right from this one (set_panel_clock: true).
  void set_panel_clock_source(time::RealTimeClock *rtc);
#endif
  void add_partition(uint8_t number, uint8_t keypad_address) { decoder_.add_partition(number, keypad_address); }
  void add_zone(uint16_t number, uint8_t partition, const std::string &name, uint8_t type) {
    decoder_.add_zone(number, partition, name, static_cast<vista_ts_ui::ZoneType>(type));
    yaml_zones_.push_back(number);
  }
  void set_delays(uint16_t exit_s, uint16_t entry_s) { decoder_.set_delays(exit_s, entry_s); }
  // Panic keys ('A'-'D', 0 = not set): which function key the installer programmed for each.
  void set_panic_key(int type, char key) { panic_keys_[type] = key; }

  // AlarmBackend
  const vista_ts_ui::AlarmModel &model() const override { return model_; }
  void arm(uint8_t partition, vista_ts_ui::ArmMode mode, bool instant, const char *code) override;
  void disarm(uint8_t partition, const char *code) override;
  void bypass(uint8_t partition, const std::vector<uint16_t> &zones, const char *code) override;
  bool can_bypass_individually() const override { return true; }
  bool console_key(uint8_t partition, char key) override;
  void panic(uint8_t partition, vista_ts_ui::PanicType type) override;
  bool can_panic(vista_ts_ui::PanicType type) const override { return panic_keys_[static_cast<int>(type)] != 0; }
  void chime(uint8_t partition, const char *code) override;
  void silence_fire(uint8_t partition) override { send_(nullptr, "1"); }
  // The panel checks the code over the AUI, as the 6270 does for its CS setup menu.
  void check_code(uint8_t partition, const char *code, std::function<void(vista_ts_ui::CodeCheck)> done) override;
  bool can_check_codes() const override { return transmit_; }
  uint8_t aui_address() const override { return pending_address_ != 0 ? pending_address_ : address_; }
  uint8_t yaml_aui_address() const override { return yaml_address_; }
  bool set_aui_address(uint8_t address) override;
  void test_mode(uint8_t partition, const char *code) override;

  void setup() override;
  void loop() override;
  void dump_config() override;
  // After Wi-Fi and the API have set up, as vista_alarm_panel does; the bus
  // does not depend on either, this only keeps the boot order the same.
  float get_setup_priority() const override { return setup_priority::LATE; }

  bool connected() const { return bus_.connected(); }

 protected:
  struct OTAGuard;  // defined in the .cpp so ota_backend.h stays out of this header

  static void receive_task_start_(void *arg);
  void receive_task_();
  void count_(const char *payload, int len, int type, int source);
  void log_summary_();
  // Code + keys as one keypad reply. Returns false (and logs why) when nothing was sent.
  // Whether a command can go out now; logs why not.
  bool can_send_();
  // hide: keys typed one at a time on the Console, which may be a code; digits are logged as dots.
  bool send_(const char *code, const char *keys, bool hide = false);
  void note_(const std::string &line);
  void update_clock_();
  // AUI: zone names and the event log into the model; the zone table cached in flash.
  void aui_loop_(uint32_t now);
  void merge_zones_();
  // Logs a damaged or unknown packet's bytes, a limited number per summary.
  void log_bad_(const char *what, const char *payload, int len, int type, int source);
  void load_zone_cache_();
  void save_zone_cache_();
  void rebuild_events_();

  VistaBus bus_;
  RawDump raw_;
  bool raw_dump_{false};  // raw_ has the UART; bus_ is never started
  int rx_pin_{-1};
  bool invert_rx_{true};
  int tx_pin_{-1};
  int uart_num_{1};
  uint8_t address_{0};

  TaskHandle_t receive_task_handle_{nullptr};
  OTAGuard *ota_guard_{nullptr};

  // Written by the receive task, read by loop().
  std::atomic<uint32_t> n_f2_{0};       // AUI frames (panel -> touchscreens)
  std::atomic<uint32_t> n_f6_{0};       // address polls, any address
  std::atomic<uint32_t> n_f6_ours_{0};  // address polls to our address
  std::atomic<uint32_t> n_f7_{0};       // keypad display frames
  std::atomic<uint32_t> n_f8_{0};       // status table (address 25)
  std::atomic<uint32_t> n_f9_{0};       // long-range radio
  std::atomic<uint32_t> n_fa_fb_{0};    // expander / RF receiver
  std::atomic<uint32_t> n_chksum_{0};   // checksum failures
  // The first damaged and unknown packets since the restart, mostly from before a log can connect. Filled by the
  // receive task and never changed after; loop() prints them each time a log connects (dump_config()).
  struct EarlyPacket {
    uint32_t ms;
    const char *what;
    uint8_t type, source, len;
    uint8_t bytes[48];
  };
  static constexpr uint32_t MAX_EARLY = 40;
  EarlyPacket early_[MAX_EARLY];
  std::atomic<uint32_t> n_early_{0};    // filled entries
  std::atomic<uint32_t> bad_total_{0};  // all of them since the restart
  int early_print_{-1};                 // the next to print: -1 none, 0 the heading, then each entry
  void print_early_();
  std::atomic<uint32_t> n_bad_logged_{0};  // damaged and unknown packets logged since the last summary
  std::atomic<uint32_t> n_other_{0};    // anything else (echoes, unknown)
  // Totals since boot, for Tools -> Bus diagnostics.
  std::atomic<uint32_t> total_errors_{0};
  std::atomic<uint32_t> total_polls_{0};

  // An F8 frame failed its checksum or found the queue full: it may have been a zone fault map.
  std::atomic<bool> fault_map_lost_{false};

  // F7, F2 and F8 zone fault map frames, receive task -> loop(). Raw bytes: decoding allocates, so it happens in
  // loop().
  struct RawFrame {
    uint8_t bytes[sizeof(ReceivedPacket::payload)];
    int len;
  };
  QueueHandle_t frames_{nullptr};

  vista_ts_ui::AlarmModel model_;
  PanelDecoder decoder_{model_};
  bool transmit_{false};
  // Fire and police as the 6270's own emergency keys send them (0C, 0D: zones 95 and 99 on the
  // panel captured in Dec 2026); medical has no key until one is set in YAML.
  char panic_keys_[3]{'F', 'M', 0};
  uint8_t sequence_{0};
  uint32_t last_hit_star_ms_{0};
  bool sets_clock_{false};  // set_panel_clock
  uint32_t last_clock_ms_{0};
  bool fault_map_logged_{false};  // the first zone fault map, logged once
  bool clock_logged_{false};      // the panel clock's first reading, logged once

  AuiClient aui_;
  uint32_t aui_zones_seen_{0};
  uint32_t aui_events_seen_{0};
  bool program_mode_{false};
  uint32_t walk_asked_ms_{0};
  // A code + arm key was sent: when, and where. The panel says nothing when it refuses one.
  uint32_t arm_asked_ms_{0};
  // Arming with a code: kept while the panel checks it, then sent with the arm key and wiped.
  bool arm_checking_{false};
  char arm_code_[5]{};
  const char *arm_keys_{""};
  void arm_checked_(vista_ts_ui::CodeCheck r);
  uint8_t arm_asked_part_{1};
  // Address set in Tools: saved at once, used once nothing is on its way (see loop()).
  uint8_t yaml_address_{0};
  uint8_t pending_address_{0};
  uint32_t last_send_ms_{0};
  ESPPreferenceObject address_pref_;
  std::function<void(vista_ts_ui::CodeCheck)> code_done_;  // a code check waiting for the panel
                                                           // sent: answer the panel's "1=Dial, 0=Walk" with 0
  std::vector<uint16_t> yaml_zones_;                       // named in YAML: the panel's names don't replace them
  std::vector<vista_ts_ui::PartitionState> last_states_;
  ESPPreferenceObject zone_cache_pref_;

  bool last_connected_{false};
  uint32_t last_summary_ms_{0};
};

}  // namespace esphome::vista_touchscreen
