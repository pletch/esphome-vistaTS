#pragma once

// A pretend Vista panel for running the touchscreen UI on a desktop (host platform + SDL).
// It behaves like the real panel closely enough to exercise every screen: exit delay counts
// down, arming is refused while zones are open, bypasses clear on disarm, and the Console shows
// the keypad text a Vista sends. Codes: 1234 is the master code, 0000 is refused (a wrong code),
// any other 4 digits is a user code. Codes are never logged.

#include <set>
#include <string>

#include "esphome/core/component.h"
#include "esphome/components/vista_ts_ui/alarm_model.h"
#include "esphome/components/vista_ts_ui/ha_model.h"

namespace esphome {
namespace vista_ts_sim {

using namespace vista_ts_ui;

// Also a pretend Home Assistant: it keeps states for the entities the screen lists in its YAML
// and nothing else.
class VistaTsSim : public Component, public AlarmBackend, public HaBackend {
 public:
  void set_bypass_individually(bool v) { this->bypass_individually_ = v; }
  // No panel until the first set_scenario() or set_panel_connected(true).
  void set_start_silent(bool v) { this->start_silent_ = v; }
  void set_ha_connected(bool v) {
    this->model_.ha_connected = v;
    this->ha_version_++;
    this->model_.version++;
  }
  // As if Home Assistant hadn't acted on the last press of this entity.
  void set_ha_no_response(const std::string &id) {
    for (auto &e : this->ha_entities_)
      e.no_response = e.id == id;
    this->ha_version_++;
  }
  // As if the panel had been told to arm and hadn't.
  void fail_arm() {
    this->model_.arm_failures++;
    this->model_.version++;
  }
  void set_initial_scenario(const std::string &s) { this->initial_scenario_ = s; }
  void set_demo(bool v) { this->model_.demo = v; }
  // Sunday, December 13, 9:41 PM, always: for repeatable screenshots.
  void set_fixed_time(bool on);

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
  bool console_key(uint8_t partition, char key) override;
  void panic(uint8_t partition, PanicType type) override;
  void check_code(uint8_t partition, const char *code, std::function<void(CodeCheck)> done) override;
  void chime(uint8_t partition, const char *code) override;
  void silence_fire(uint8_t partition) override;
  void test_mode(uint8_t partition, const char *code) override;

  bool can_check_codes() const override { return true; }
  uint8_t aui_address() const override { return this->aui_address_; }
  uint8_t yaml_aui_address() const override { return 2; }
  bool set_aui_address(uint8_t address) override {
    this->aui_address_ = address;
    this->bus_line_("Now at address " + std::to_string(address));
    return true;
  }
  // HaBackend
  void add_entity(const HaEntity &e) override;
  void add_camera(const HaCamera &c) override;
  const std::vector<HaEntity> &entities() const override { return this->ha_entities_; }
  const std::vector<HaCamera> &cameras() const override { return this->ha_cameras_; }
  bool ha_connected() const override { return this->model_.ha_connected; }
  uint32_t ha_version() const override { return this->ha_version_; }
  void command(const std::string &entity, HaCommand cmd, int value) override;

 protected:
  // false and counted as a refusal for 0000 (the simulator's wrong code).
  bool code_accepted_(const char *code);
  void add_event_(EventKind kind, uint8_t partition, const std::string &title, const std::string &sub,
                  const std::string &code);
  void seed_events_();
  void bus_line_(const std::string &line);
  static void one_shot_beeps_(Partition &p, uint8_t n) {
    p.beep_shot = n;
    p.beep_frames++;
  }
  uint8_t aui_address_{2};
  Partition *part_(uint8_t number);
  bool code_ok_(const char *code) const;
  void reset_zones_();
  void update_lcd_();
  void changed_();

  AlarmModel model_;
  bool bypass_individually_{true};
  // Zones bypassed while open: still open behind the bypass, so open again once it clears.
  std::set<uint16_t> open_behind_bypass_;
  std::string initial_scenario_{"not_ready"};
  bool start_silent_{false};
  std::string console_buf_;
  uint32_t last_tick_{0};
  uint32_t lcd_cycle_{0};
  uint16_t walk_zone_{0};
  std::vector<HaEntity> ha_entities_;
  std::vector<HaCamera> ha_cameras_;
  uint32_t ha_version_{0};
  uint32_t last_picture_{0};
};

}  // namespace vista_ts_sim
}  // namespace esphome
