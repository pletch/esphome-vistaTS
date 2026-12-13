#include "vista_ts_sim.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace vista_ts_sim {

static const char *const TAG = "vista_ts_sim";

void VistaTsSim::setup() {
  this->model_.panel_connected = true;
  this->set_scenario(this->initial_scenario_);
}

void VistaTsSim::dump_config() {
  ESP_LOGCONFIG(TAG, "Simulated Vista panel:");
  ESP_LOGCONFIG(TAG, "  Per-zone bypass: %s", YESNO(this->bypass_individually_));
}

void VistaTsSim::reset_zones_() {
  struct Z {
    uint16_t n;
    uint8_t p;
    const char *name;
    ZoneType t;
  };
  static const Z ZONES[] = {
      {1, 1, "Smoke, upstairs hall", ZoneType::SMOKE},
      {2, 1, "Front door", ZoneType::DOOR},
      {3, 1, "Back door", ZoneType::DOOR},
      {4, 1, "Garage door", ZoneType::DOOR},
      {5, 1, "Family room window", ZoneType::WINDOW},
      {6, 1, "Kitchen window", ZoneType::WINDOW},
      {7, 1, "Living room motion", ZoneType::MOTION},
      {8, 1, "Basement motion", ZoneType::MOTION},
      {9, 1, "Main bedroom window", ZoneType::WINDOW},
      {10, 1, "Family room glass", ZoneType::GLASS},
      {11, 1, "Garage entry door", ZoneType::DOOR},
      {12, 1, "CO, upstairs hall", ZoneType::CO},
      {13, 1, "Basement window", ZoneType::WINDOW},
      {14, 1, "Patio door", ZoneType::DOOR},
      {15, 1, "Office window", ZoneType::WINDOW},
      {16, 1, "Upstairs motion", ZoneType::MOTION},
      {17, 2, "Workshop door", ZoneType::DOOR},
      {18, 2, "Workshop motion", ZoneType::MOTION},
      {19, 2, "Workshop window", ZoneType::WINDOW},
  };
  this->model_.zones.clear();
  for (auto &z : ZONES) {
    Zone zone;
    zone.number = z.n;
    zone.partition = z.p;
    zone.name = z.name;
    zone.type = z.t;
    this->model_.zones.push_back(zone);
  }
}

void VistaTsSim::set_scenario(const std::string &name) {
  this->reset_zones_();
  this->model_.partitions.clear();
  Partition p1;
  p1.number = 1;
  Partition p2;
  p2.number = 2;
  p2.state = PartitionState::ARMED;
  p2.mode = ArmMode::AWAY;
  p2.ready = false;
  auto zone = [this](uint16_t n) -> Zone & {
    for (auto &z : this->model_.zones)
      if (z.number == n)
        return z;
    return this->model_.zones.front();
  };
  if (name == "not_ready" || name == "trouble") {
    zone(4).state = ZoneState::OPEN;
    zone(5).state = ZoneState::OPEN;
    p1.ready = false;
  }
  if (name == "trouble" || name == "not_ready") {
    zone(13).state = ZoneState::TROUBLE;
    zone(13).trouble = "Low battery";
  }
  if (name == "exit") {
    p1.state = PartitionState::EXIT_DELAY;
    p1.mode = ArmMode::AWAY;
    p1.exit_remaining = 45;
  } else if (name == "armed") {
    p1.state = PartitionState::ARMED;
    p1.mode = ArmMode::STAY;
    p1.ready = false;
  } else if (name == "alarm") {
    p1.state = PartitionState::ALARM;
    p1.mode = ArmMode::AWAY;
    p1.ready = false;
    p1.alarm_text = "Intrusion alarm";
    p1.alarm_zone = 3;
    zone(3).state = ZoneState::ALARM;
  }
  this->model_.partitions.push_back(p1);
  this->model_.partitions.push_back(p2);
  this->console_buf_.clear();
  ESP_LOGI(TAG, "Scenario: %s", name.c_str());
  this->changed_();
}

Partition *VistaTsSim::part_(uint8_t number) {
  for (auto &p : this->model_.partitions)
    if (p.number == number)
      return &p;
  return nullptr;
}

bool VistaTsSim::code_ok_(const char *code) const {
  if (code == nullptr)
    return false;
  for (int i = 0; i < 4; i++)
    if (!isdigit(static_cast<unsigned char>(code[i])))
      return false;
  return true;
}

void VistaTsSim::arm(uint8_t partition, ArmMode mode, bool instant, const char *code) {
  Partition *p = this->part_(partition);
  if (p == nullptr || !this->code_ok_(code))
    return;
  if (p->state != PartitionState::DISARMED || !p->ready) {
    ESP_LOGW(TAG, "Arm %s refused on partition %u: not ready", arm_mode_name(mode), partition);
    return;
  }
  ESP_LOGI(TAG, "Arm %s%s on partition %u", arm_mode_name(mode), instant ? " (instant)" : "", partition);
  p->state = PartitionState::EXIT_DELAY;
  p->mode = mode;
  p->instant = instant;
  p->exit_remaining = mode == ArmMode::AWAY ? 45 : 30;
  this->changed_();
}

void VistaTsSim::disarm(uint8_t partition, const char *code) {
  Partition *p = this->part_(partition);
  if (p == nullptr || !this->code_ok_(code))
    return;
  ESP_LOGI(TAG, "Disarm partition %u", partition);
  if (p->state == PartitionState::ALARM)
    p->memory_zone = p->alarm_zone;
  else
    p->memory_zone = 0;
  p->state = PartitionState::DISARMED;
  p->instant = false;
  p->exit_remaining = 0;
  p->alarm_text.clear();
  p->alarm_zone = 0;
  // The panel clears bypasses on disarm.
  bool open = false;
  for (auto &z : this->model_.zones) {
    if (z.partition != partition)
      continue;
    if (z.state == ZoneState::BYPASSED || z.state == ZoneState::ALARM)
      z.state = ZoneState::CLOSED;
    open |= z.state == ZoneState::OPEN;
  }
  p->ready = !open;
  this->changed_();
}

void VistaTsSim::bypass(uint8_t partition, const std::vector<uint16_t> &zones, const char *code) {
  Partition *p = this->part_(partition);
  if (p == nullptr || !this->code_ok_(code) || p->state != PartitionState::DISARMED)
    return;
  ESP_LOGI(TAG, "Bypass %u zone(s) on partition %u", (unsigned) zones.size(), partition);
  for (auto n : zones) {
    for (auto &z : this->model_.zones)
      if (z.number == n && z.partition == partition && z.bypassable())
        z.state = ZoneState::BYPASSED;
  }
  bool open = false;
  for (auto &z : this->model_.zones)
    open |= z.partition == partition && z.state == ZoneState::OPEN;
  p->ready = !open;
  this->changed_();
}

void VistaTsSim::console_key(uint8_t partition, char key) {
  // Like a Vista keypad: 4 code digits followed by a function key.
  if (!isdigit(static_cast<unsigned char>(key))) {
    this->console_buf_.clear();
    return;
  }
  this->console_buf_ += key;
  if (this->console_buf_.size() < 5)
    return;
  char code[5];
  this->console_buf_.copy(code, 4);
  code[4] = 0;
  char cmd = this->console_buf_[4];
  this->console_buf_.clear();
  Partition *p = this->part_(partition);
  if (p == nullptr)
    return;
  switch (cmd) {
    case '1':
      this->disarm(partition, code);
      break;
    case '2':
      this->arm(partition, ArmMode::AWAY, false, code);
      break;
    case '3':
      this->arm(partition, ArmMode::STAY, false, code);
      break;
    case '4':
      this->arm(partition, ArmMode::AWAY, true, code);
      break;
    case '7':
      this->arm(partition, ArmMode::STAY, true, code);
      break;
    default:
      break;
  }
  memset(code, 0, sizeof(code));
}

void VistaTsSim::panic(uint8_t partition, PanicType type) {
  static const char *NAMES[] = {"Fire", "Police", "Medical"};
  ESP_LOGW(TAG, "%s panic on partition %u", NAMES[static_cast<int>(type)], partition);
  Partition *p = this->part_(partition);
  if (p == nullptr)
    return;
  p->state = PartitionState::ALARM;
  p->alarm_text = std::string(NAMES[static_cast<int>(type)]) + " emergency";
  p->alarm_zone = 0;
  this->changed_();
}

void VistaTsSim::update_lcd_() {
  // The text a Vista sends this address's keypads, for partition 1.
  const Partition *p = this->part_(1);
  auto pad16 = [](std::string s) {
    s.resize(16, ' ');
    return s;
  };
  std::string l1, l2;
  if (p == nullptr) {
    l1 = l2 = "";
  } else if (p->state == PartitionState::ALARM) {
    l1 = "ALARM 03";
    l2 = "BACK DOOR";
  } else if (p->state == PartitionState::EXIT_DELAY || p->state == PartitionState::ARMED) {
    static const char *NAMES[] = {"***AWAY***", "***STAY***", "**NIGHT**"};
    l1 = std::string("ARMED ") +
         (p->instant ? (p->mode == ArmMode::AWAY ? "*MAXIMUM*" : "*INSTANT*") : NAMES[static_cast<int>(p->mode)]);
    l2 = p->state == PartitionState::EXIT_DELAY ? "May Exit Now" : "";
  } else {
    std::vector<const Zone *> open;
    for (auto &z : this->model_.zones)
      if (z.partition == 1 && z.state == ZoneState::OPEN)
        open.push_back(&z);
    if (!open.empty()) {
      const Zone *z = open[this->lcd_cycle_ % open.size()];
      char buf[17];
      snprintf(buf, sizeof(buf), "FAULT %02u", z->number);
      l1 = buf;
      l2 = z->name;
      for (auto &c : l2)
        c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
    } else {
      l1 = "****DISARMED****";
      l2 = "  Ready to Arm";
    }
  }
  this->model_.lcd_line1 = pad16(l1);
  this->model_.lcd_line2 = pad16(l2);
  this->model_.led_ready = p != nullptr && p->state == PartitionState::DISARMED && p->ready;
  this->model_.led_armed =
      p != nullptr && (p->state == PartitionState::ARMED || p->state == PartitionState::EXIT_DELAY);
}

void VistaTsSim::changed_() {
  this->update_lcd_();
  this->model_.version++;
}

void VistaTsSim::loop() {
  uint32_t now = millis();
  if (now - this->last_tick_ < 1000)
    return;
  this->last_tick_ = now;
  bool changed = false;
  for (auto &p : this->model_.partitions) {
    if (p.state == PartitionState::EXIT_DELAY) {
      if (p.exit_remaining <= 1) {
        p.state = PartitionState::ARMED;
        p.exit_remaining = 0;
      } else {
        p.exit_remaining--;
      }
      changed = true;
    }
  }
  // Fault messages cycle on the keypad display every few seconds.
  if (++this->lcd_cycle_ % 3 == 0)
    changed = true;
  time_t t = time(nullptr);
  struct tm tm_buf;
  localtime_r(&t, &tm_buf);
  char clock[12];
  int hour = tm_buf.tm_hour % 12 == 0 ? 12 : tm_buf.tm_hour % 12;
  snprintf(clock, sizeof(clock), "%d:%02d %s", hour, tm_buf.tm_min, tm_buf.tm_hour < 12 ? "AM" : "PM");
  if (this->model_.clock != clock) {
    this->model_.clock = clock;
    changed = true;
  }
  if (changed)
    this->changed_();
}

}  // namespace vista_ts_sim
}  // namespace esphome
