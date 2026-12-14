#pragma once

// A pretend Vista panel for running the touchscreen UI on a desktop (host platform + SDL).
// It behaves like the real panel closely enough to exercise every screen: exit delay counts
// down, arming is refused while zones are open, bypasses clear on disarm, and the Console shows
// the keypad text a Vista sends. Codes: 1234 is the master code, 0000 is refused (a wrong code),
// any other 4 digits is a user code. Codes are never logged.

#include <string>

#include "esphome/core/component.h"
#include "esphome/components/vista_ts_ui/alarm_model.h"

namespace esphome {
namespace vista_ts_sim {

using namespace vista_ts_ui;

class VistaTsSim : public Component, public AlarmBackend {
 public:
  void set_bypass_individually(bool v) { this->bypass_individually_ = v; }
  void set_ha_connected(bool v) { this->model_.ha_connected = v; }
  void set_initial_scenario(const std::string &s) { this->initial_scenario_ = s; }
  void set_demo(bool v) { this->model_.demo = v; }

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  // Put the pretend panel into a known state: ready, not_ready, exit, armed, alarm, trouble,
  // entry (an entry delay counting down), alerts (AC loss, communication failure, alarm memory).
  void set_scenario(const std::string &name);
  // Pretend the bus went quiet (false) or came back (true).
  void set_panel_connected(bool connected);

  // AlarmBackend
  const AlarmModel &model() const override { return this->model_; }
  void arm(uint8_t partition, ArmMode mode, bool instant, const char *code) override;
  void disarm(uint8_t partition, const char *code) override;
  void bypass(uint8_t partition, const std::vector<uint16_t> &zones, const char *code) override;
  bool can_bypass_individually() const override { return this->bypass_individually_; }
  void console_key(uint8_t partition, char key) override;
  void panic(uint8_t partition, PanicType type) override;
  void check_code(uint8_t partition, const char *code, std::function<void(CodeCheck)> done) override;
  void chime(uint8_t partition, const char *code) override;
  void test_mode(uint8_t partition, const char *code) override;

 protected:
  // false and counted as a refusal for 0000 (the simulator's wrong code).
  bool code_accepted_(const char *code);
  void add_event_(EventKind kind, uint8_t partition, const std::string &title, const std::string &sub,
                  const std::string &code);
  void seed_events_();
  void bus_line_(const std::string &line);
  Partition *part_(uint8_t number);
  bool code_ok_(const char *code) const;
  void reset_zones_();
  void update_lcd_();
  void changed_();

  AlarmModel model_;
  bool bypass_individually_{true};
  std::string initial_scenario_{"not_ready"};
  std::string console_buf_;
  uint32_t last_tick_{0};
  uint32_t lcd_cycle_{0};
  uint16_t walk_zone_{0};
};

}  // namespace vista_ts_sim
}  // namespace esphome
