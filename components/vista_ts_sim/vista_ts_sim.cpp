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

// The simulator's clock: the real time, or a fixed evening for the screenshot run so two runs
// give the same pictures (tools/shots_compare.py).
static time_t g_fixed_time = 0;
static time_t sim_now() { return g_fixed_time != 0 ? g_fixed_time : time(nullptr); }

void VistaTsSim::set_fixed_time(bool on) {
  if (!on) {
    g_fixed_time = 0;
    return;
  }
  struct tm tm_buf = {};
  tm_buf.tm_year = 2026 - 1900;
  tm_buf.tm_mon = 11;
  tm_buf.tm_mday = 13;
  tm_buf.tm_hour = 21;
  tm_buf.tm_min = 41;
  tm_buf.tm_isdst = -1;
  g_fixed_time = mktime(&tm_buf);
}

void VistaTsSim::setup() {
  this->model_.panel_connected = true;
  this->set_scenario(this->initial_scenario_);
  if (this->start_silent_)
    this->model_.panel_connected = false;
}

void VistaTsSim::set_panel_connected(bool connected) {
  this->model_.panel_connected = connected;
  ESP_LOGI(TAG, "Panel %s", connected ? "connected" : "silent");
  this->changed_();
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
    uint8_t panel_type;  // Vista zone type: 1/2 entry/exit, 3 perimeter, 4 interior, 9 fire, 14 CO
  };
  static const Z ZONES[] = {
      {1, 1, "Smoke, upstairs hall", ZoneType::SMOKE, 9},
      {2, 1, "Front door", ZoneType::DOOR, 1},
      {3, 1, "Back door", ZoneType::DOOR, 3},
      {4, 1, "Garage door", ZoneType::DOOR, 3},
      {5, 1, "Family room window", ZoneType::WINDOW, 3},
      {6, 1, "Kitchen window", ZoneType::WINDOW, 3},
      {7, 1, "Living room motion", ZoneType::MOTION, 4},
      {8, 1, "Basement motion", ZoneType::MOTION, 4},
      {9, 1, "Main bedroom window", ZoneType::WINDOW, 3},
      {10, 1, "Family room glass", ZoneType::GLASS, 3},
      {11, 1, "Garage entry door", ZoneType::DOOR, 2},
      {12, 1, "CO, upstairs hall", ZoneType::CO, 14},
      {13, 1, "Basement window", ZoneType::WINDOW, 3},
      {14, 1, "Patio door", ZoneType::DOOR, 3},
      {15, 1, "Office window", ZoneType::WINDOW, 3},
      {16, 1, "Upstairs motion", ZoneType::MOTION, 4},
      {17, 2, "Workshop door", ZoneType::DOOR, 1},
      {18, 2, "Workshop motion", ZoneType::MOTION, 4},
      {19, 2, "Workshop window", ZoneType::WINDOW, 3},
      {20, 1, "Panic button, bedroom", ZoneType::OTHER, 6},
  };
  this->model_.zones.clear();
  for (auto &z : ZONES) {
    Zone zone;
    zone.number = z.n;
    zone.partition = z.p;
    zone.name = z.name;
    zone.type = z.t;
    zone.panel_type = z.panel_type;
    this->model_.zones.push_back(zone);
  }
}

void VistaTsSim::set_scenario(const std::string &name) {
  // Countdowns and the display's fault cycle start afresh, so every run gives the same pictures.
  this->last_tick_ = millis();
  this->lcd_cycle_ = 0;
  this->reset_zones_();
  this->model_.partitions.clear();
  this->model_.ac_power = true;
  this->model_.comm_failure = false;
  this->model_.low_battery = false;
  this->model_.panel_connected = true;
  this->open_behind_bypass_.clear();
  this->seed_events_();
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
  if (name == "alerts") {
    this->model_.ac_power = false;
    this->model_.comm_failure = true;
    zone(13).state = ZoneState::TROUBLE;
    zone(13).trouble = "Low battery";
    p1.memory_zone = 3;
  }
  if (name == "low_battery")
    this->model_.low_battery = true;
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
  } else if (name == "fire" || name == "co") {
    // A detector while disarmed: everything else stays as it was.
    const bool fire = name == "fire";
    p1.state = PartitionState::ALARM;
    p1.ready = false;
    p1.alarm_kind = fire ? AlarmKind::FIRE : AlarmKind::CO;
    p1.alarm_text = fire ? "Fire alarm" : "CO alarm";
    p1.alarm_zone = fire ? 1 : 12;
    zone(p1.alarm_zone).state = ZoneState::ALARM;
  } else if (name == "entry") {
    p1.state = PartitionState::ENTRY_DELAY;
    p1.mode = ArmMode::AWAY;
    p1.ready = false;
    p1.entry_remaining = 30;
    p1.entry_zone = 2;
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
  return strcmp(code, "0000") != 0;
}

bool VistaTsSim::code_accepted_(const char *code) {
  if (this->code_ok_(code))
    return true;
  // The keypad beeps and shows nothing new; the screen learns the code was wrong.
  this->model_.code_refusals++;
  this->bus_line_("Panel refused a code (wrong code)");
  this->changed_();
  return false;
}

void VistaTsSim::check_code(uint8_t partition, const char *code, std::function<void(CodeCheck)> done) {
  if (!this->model_.panel_connected) {
    done(CodeCheck::NO_ANSWER);
    return;
  }
  if (!this->code_accepted_(code)) {
    done(CodeCheck::REFUSED);
    return;
  }
  done(strcmp(code, "1234") == 0 ? CodeCheck::MASTER : CodeCheck::USER);
}

void VistaTsSim::chime(uint8_t partition, const char *code) {
  Partition *p = this->part_(partition);
  if (p == nullptr || !this->code_accepted_(code))
    return;
  p->chime = !p->chime;
  this->changed_();
}

void VistaTsSim::silence_fire(uint8_t partition) {
  Partition *p = this->part_(partition);
  if (p == nullptr || p->state != PartitionState::ALARM || p->alarm_kind != AlarmKind::FIRE || p->silenced)
    return;
  p->silenced = true;
  this->add_event_(EventKind::ALARM, partition, p->alarm_text + " silenced", "Silence button", "");
  this->changed_();
}

void VistaTsSim::test_mode(uint8_t partition, const char *code) {
  Partition *p = this->part_(partition);
  if (p == nullptr || !this->code_accepted_(code) || p->state != PartitionState::DISARMED)
    return;
  ESP_LOGI(TAG, "Test mode on partition %u", partition);
  p->test_mode = true;
  this->walk_zone_ = 0;
  this->add_event_(EventKind::SYSTEM, partition, "Test mode started", "User 2", "E607 · Walk test");
  this->changed_();
}

void VistaTsSim::bus_line_(const std::string &line) {
  time_t t = sim_now();
  struct tm tm_buf;
  localtime_r(&t, &tm_buf);
  char stamp[12];
  snprintf(stamp, sizeof(stamp), "%02d:%02d:%02d  ", tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec);
  auto &r = this->model_.bus.recent;
  r.insert(r.begin(), stamp + line);
  if (r.size() > 14)
    r.pop_back();
}

void VistaTsSim::add_event_(EventKind kind, uint8_t partition, const std::string &title, const std::string &sub,
                            const std::string &code) {
  time_t t = sim_now();
  struct tm tm_buf;
  localtime_r(&t, &tm_buf);
  Event e;
  e.month = tm_buf.tm_mon + 1;
  e.day = tm_buf.tm_mday;
  e.hour = tm_buf.tm_hour;
  e.minute = tm_buf.tm_min;
  e.kind = kind;
  e.partition = partition;
  e.title = title;
  e.sub = sub;
  e.code = code;
  auto &ev = this->model_.events;
  ev.insert(ev.begin(), e);
  if (ev.size() > 100)  // the panel's log holds 100 or so
    ev.pop_back();
}

void VistaTsSim::seed_events_() {
  // A plausible few days of the panel's log, oldest last. Times are fixed so screenshots match.
  struct S {
    uint8_t mo, d, h, mi;
    EventKind k;
    uint8_t p;
    const char *title, *sub, *code;
  };
  static const S SEED[] = {
      {12, 13, 7, 42, EventKind::OPEN_CLOSE, 1, "Disarmed", "User 2", "R401 · Open by user"},
      {12, 12, 22, 51, EventKind::OPEN_CLOSE, 1, "Armed Stay", "User 2", "E441 · Armed Stay"},
      {12, 12, 18, 5, EventKind::OPEN_CLOSE, 2, "Armed Away", "User 3", "E401 · Close by user"},
      {12, 12, 17, 58, EventKind::BYPASS, 1, "Zone bypassed", "Basement window · zone 13", "E570 · Bypass"},
      {12, 12, 9, 14, EventKind::TROUBLE, 1, "Low battery", "Basement window · zone 13", "E384 · RF low battery"},
      {12, 11, 23, 2, EventKind::OPEN_CLOSE, 1, "Disarmed", "User 2", "R401 · Open by user"},
      {12, 11, 22, 48, EventKind::ALARM, 1, "Alarm", "Back door · zone 3", "E134 · Entry/exit burglary"},
      {12, 11, 22, 47, EventKind::ALARM, 1, "Alarm cancelled", "User 2", "E406 · Cancel"},
      {12, 11, 8, 30, EventKind::OPEN_CLOSE, 1, "Disarmed", "User 4", "R401 · Open by user"},
      {12, 10, 23, 15, EventKind::OPEN_CLOSE, 1, "Armed Stay", "User 2", "E441 · Armed Stay"},
      {12, 10, 3, 12, EventKind::SYSTEM, 0, "AC power restored", "Panel", "R301 · AC loss"},
      {12, 10, 2, 40, EventKind::TROUBLE, 0, "AC power lost", "Panel", "E301 · AC loss"},
      {12, 9, 14, 0, EventKind::SYSTEM, 0, "Periodic test", "Central station", "E602 · Periodic test report"},
      {12, 9, 7, 55, EventKind::OPEN_CLOSE, 1, "Disarmed", "User 2", "R401 · Open by user"},
  };
  auto &ev = this->model_.events;
  ev.clear();
  for (auto &s : SEED) {
    Event e;
    e.month = s.mo;
    e.day = s.d;
    e.hour = s.h;
    e.minute = s.mi;
    e.kind = s.k;
    e.partition = s.p;
    e.title = s.title;
    e.sub = s.sub;
    e.code = s.code;
    ev.push_back(e);
  }
}

void VistaTsSim::arm(uint8_t partition, ArmMode mode, bool instant, const char *code) {
  Partition *p = this->part_(partition);
  // No code: the panel's quick arm (# + key), which this simulated panel has turned on.
  if (p == nullptr || (code != nullptr && !this->code_accepted_(code)))
    return;
  if (p->state != PartitionState::DISARMED || !p->ready) {
    ESP_LOGW(TAG, "Arm %s refused on partition %u: not ready", arm_mode_name(mode), partition);
    return;
  }
  ESP_LOGI(TAG, "Arm %s%s on partition %u", arm_mode_name(mode), instant ? " (instant)" : "", partition);
  p->state = PartitionState::EXIT_DELAY;
  this->last_tick_ = millis();  // a full first second
  p->mode = mode;
  p->instant = instant;
  p->exit_remaining = mode == ArmMode::AWAY ? 45 : 30;
  // As the panel's keypads do (Dec 2026 capture): three beeps for a Stay or Night arm, whose exit is
  // silent; an Away exit goes straight to its slow beeps (the loop below).
  if (mode != ArmMode::AWAY)
    this->one_shot_beeps_(*p, 3);
  this->add_event_(EventKind::OPEN_CLOSE, partition, std::string("Armed ") + arm_mode_name(mode), "User 2",
                   mode == ArmMode::AWAY ? "E401 · Close by user" : "E441 · Armed Stay");
  this->changed_();
}

void VistaTsSim::disarm(uint8_t partition, const char *code) {
  Partition *p = this->part_(partition);
  if (p == nullptr || !this->code_accepted_(code))
    return;
  ESP_LOGI(TAG, "Disarm partition %u", partition);
  bool was_disarmed = p->state == PartitionState::DISARMED && !p->test_mode;
  const bool fire_or_co = p->alarm_kind == AlarmKind::FIRE || p->alarm_kind == AlarmKind::CO;
  if (p->state == PartitionState::ALARM && fire_or_co && !p->silenced) {
    // The first code + Off only silences a fire or CO alarm; the second clears it.
    p->silenced = true;
    this->add_event_(EventKind::ALARM, partition, p->alarm_text + " silenced", "User 2", "");
    this->changed_();
    return;
  }
  // A burglary or panic alarm stopped by a disarm: the panel reports it cancelled.
  const bool cancel = p->state == PartitionState::ALARM && !fire_or_co;
  if (p->state == PartitionState::ALARM)
    p->memory_zone = p->alarm_zone;
  else
    p->memory_zone = 0;
  // Code + Off while disarmed clears the alarm memory and the troubles the panel has shown.
  if (was_disarmed)
    this->model_.comm_failure = false;
  else
    this->add_event_(EventKind::OPEN_CLOSE, partition, "Disarmed", "User 2", "R401 · Open by user");
  p->test_mode = false;
  p->entry_remaining = 0;
  p->entry_zone = 0;
  p->state = PartitionState::DISARMED;
  p->beep = 0;
  this->one_shot_beeps_(*p, 1);
  p->instant = false;
  p->exit_remaining = 0;
  p->alarm_text.clear();
  p->alarm_zone = 0;
  p->alarm_kind = AlarmKind::BURGLARY;
  p->silenced = false;
  if (cancel) {
    p->cancels++;
    this->add_event_(EventKind::ALARM, partition, "Alarm cancelled", "User 2", "E406 · Cancel by user");
  }
  // The panel clears bypasses on disarm.
  bool open = false;
  for (auto &z : this->model_.zones) {
    if (z.partition != partition)
      continue;
    if (z.state == ZoneState::BYPASSED || z.state == ZoneState::ALARM)
      z.state = this->open_behind_bypass_.erase(z.number) != 0 ? ZoneState::OPEN : ZoneState::CLOSED;
    open |= z.state == ZoneState::OPEN;
  }
  p->ready = !open;
  this->changed_();
}

void VistaTsSim::bypass(uint8_t partition, const std::vector<uint16_t> &zones, const char *code) {
  Partition *p = this->part_(partition);
  if (p == nullptr || !this->code_accepted_(code) || p->state != PartitionState::DISARMED)
    return;
  ESP_LOGI(TAG, "Bypass %u zone(s) on partition %u", (unsigned) zones.size(), partition);
  for (auto n : zones) {
    for (auto &z : this->model_.zones)
      if (z.number == n && z.partition == partition && z.bypassable()) {
        if (z.state == ZoneState::OPEN)
          this->open_behind_bypass_.insert(z.number);
        z.state = ZoneState::BYPASSED;
        this->add_event_(EventKind::BYPASS, partition, "Zone bypassed", z.name + " · zone " + std::to_string(n),
                         "E570 · Bypass");
      }
  }
  bool open = false;
  for (auto &z : this->model_.zones)
    open |= z.partition == partition && z.state == ZoneState::OPEN;
  p->ready = !open;
  this->changed_();
}

bool VistaTsSim::console_key(uint8_t partition, char key) {
  // Like a Vista keypad: 4 code digits followed by a function key.
  if (!isdigit(static_cast<unsigned char>(key))) {
    this->console_buf_.clear();
    return true;
  }
  this->console_buf_ += key;
  if (this->console_buf_.size() < 5)
    return true;
  char code[5];
  this->console_buf_.copy(code, 4);
  code[4] = 0;
  char cmd = this->console_buf_[4];
  this->console_buf_.clear();
  Partition *p = this->part_(partition);
  if (p == nullptr)
    return true;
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
  return true;
}

void VistaTsSim::panic(uint8_t partition, PanicType type) {
  static const char *NAMES[] = {"Fire", "Police", "Medical"};
  ESP_LOGW(TAG, "%s panic on partition %u", NAMES[static_cast<int>(type)], partition);
  Partition *p = this->part_(partition);
  if (p == nullptr)
    return;
  p->state = PartitionState::ALARM;
  p->alarm_kind = type == PanicType::FIRE ? AlarmKind::FIRE : AlarmKind::PANIC;
  p->silenced = false;
  p->alarm_text = std::string(NAMES[static_cast<int>(type)]) + " emergency";
  p->alarm_zone = 0;
  this->add_event_(EventKind::ALARM, partition, p->alarm_text, "Emergency button on the touchscreen",
                   type == PanicType::FIRE      ? "E115 · Fire, pull station"
                   : type == PanicType::MEDICAL ? "E100 · Medical"
                                                : "E120 · Panic");
  this->changed_();
}

// ---- Pretend Home Assistant ----

static std::string clock_now(bool seconds) {
  time_t t = sim_now();
  struct tm tm_buf;
  localtime_r(&t, &tm_buf);
  char buf[16];
  int h = tm_buf.tm_hour % 12 == 0 ? 12 : tm_buf.tm_hour % 12;
  if (seconds)
    snprintf(buf, sizeof(buf), "%d:%02d:%02d %s", h, tm_buf.tm_min, tm_buf.tm_sec, tm_buf.tm_hour < 12 ? "AM" : "PM");
  else
    snprintf(buf, sizeof(buf), "%d:%02d %s", h, tm_buf.tm_min, tm_buf.tm_hour < 12 ? "AM" : "PM");
  return buf;
}

void VistaTsSim::add_entity(const HaEntity &in) {
  // Plausible starting states for the entity ids in sim/common.yaml; anything else starts off.
  struct Demo {
    const char *id;
    bool on;
    uint8_t level;
    const char *text;
  };
  static const Demo DEMO[] = {
      {"light.kitchen", true, 70, ""},
      {"light.family_room", true, 35, ""},
      {"light.porch", true, 100, ""},
      {"lock.front_door", true, 0, ""},
      {"cover.family_room_shades", true, 100, ""},
      {"switch.dehumidifier", true, 0, ""},
      {"fan.ceiling_fan", true, 0, ""},
      {"sensor.living_room", false, 0, "68 °F · 41 %"},
      {"sensor.outdoor", false, 0, "41 °F · 62 %"},
      {"sensor.basement_humidity", false, 0, "48 % humidity"},
      {"binary_sensor.sump_pit", false, 0, "Dry"},
  };
  HaEntity e = in;
  e.available = true;
  e.dimmable = e.kind == HaKind::LIGHT;
  for (auto &d : DEMO) {
    if (e.id == d.id) {
      e.on = d.on;
      e.level = d.level;
      e.text = d.text;
    }
  }
  if (e.kind == HaKind::LIGHT && e.level == 0)
    e.level = 60;
  if (e.kind == HaKind::CLIMATE) {
    e.hvac = HaHvac::HEAT;
    e.target = e.id == "climate.upstairs" ? 66 : 70;
    e.current = 68;
  }
  if (e.id == "scene.good_morning")
    e.last_run = "7:02 AM";
  this->ha_entities_.push_back(e);
  this->ha_version_++;
}

void VistaTsSim::add_camera(const HaCamera &in) {
  HaCamera c = in;
  c.updated = clock_now(true);
  if (c.id == "camera.front_door")
    c.motion = "Person · 9:36 PM";
  else if (c.id == "camera.back_yard")
    c.motion = "Motion · 9:12 PM";
  this->ha_cameras_.push_back(c);
}

void VistaTsSim::command(const std::string &entity, HaCommand cmd, int value) {
  if (!this->model_.ha_connected)
    return;
  for (auto &e : this->ha_entities_) {
    if (e.id != entity)
      continue;
    switch (cmd) {
      case HaCommand::TOGGLE:
        e.on = !e.on;
        if (e.kind == HaKind::COVER)
          e.level = e.on ? 100 : 0;
        break;
      case HaCommand::SET_LEVEL:
        e.level = value;
        e.on = value > 0;
        break;
      case HaCommand::LOCK:
        e.on = true;
        break;
      case HaCommand::UNLOCK:
        e.on = false;
        break;
      case HaCommand::OPEN:
        e.on = true;
        e.level = 100;
        break;
      case HaCommand::CLOSE:
        e.on = false;
        e.level = 0;
        break;
      case HaCommand::SET_MODE:
        e.hvac = static_cast<HaHvac>(value);
        break;
      case HaCommand::SET_TARGET:
        e.target = value < 55 ? 55 : value > 85 ? 85 : value;
        break;
      case HaCommand::RUN:
        e.last_run = clock_now(false);
        ESP_LOGI(TAG, "Scene %s ran", e.id.c_str());
        break;
    }
    this->ha_version_++;
    this->model_.version++;
    return;
  }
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
  } else if (p->state == PartitionState::ENTRY_DELAY) {
    l1 = "DISARM SYSTEM";
    l2 = "Or alarm occurs";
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
  for (auto &p : this->model_.partitions) {
    if (p.state != PartitionState::ENTRY_DELAY)
      continue;
    if (p.entry_remaining <= 1) {
      p.state = PartitionState::ALARM;
      p.entry_remaining = 0;
      p.alarm_text = "Intrusion alarm";
      p.alarm_zone = p.entry_zone;
      this->add_event_(EventKind::ALARM, p.number, "Alarm", "Front door · zone 2", "E134 · Entry/exit burglary");
    } else {
      p.entry_remaining--;
    }
    changed = true;
  }
  // The keypad beep code, as the panel sends it: slow beeps through an Away exit and the entry
  // delay, fast in their last 10 s; the Stay and Night exits are silent.
  for (auto &p : this->model_.partitions) {
    uint8_t beep = 0;
    if (p.state == PartitionState::EXIT_DELAY && p.mode == ArmMode::AWAY)
      beep = p.exit_remaining > 10 ? 5 : 4;
    else if (p.state == PartitionState::ENTRY_DELAY)
      beep = p.entry_remaining > 10 ? 5 : 4;
    p.beep = beep;
  }
  // Walk test: a zone opens and closes every few seconds while test mode is on.
  for (auto &p : this->model_.partitions) {
    if (!p.test_mode || this->lcd_cycle_ % 3 != 0)
      continue;
    std::vector<Zone *> zs;
    for (auto &z : this->model_.zones)
      if (z.partition == p.number)
        zs.push_back(&z);
    for (auto *z : zs)
      if (z->state == ZoneState::OPEN)
        z->state = ZoneState::CLOSED;
    if (!zs.empty())
      zs[this->walk_zone_++ % zs.size()]->state = ZoneState::OPEN;
    changed = true;
  }
  // Fault messages cycle on the keypad display every few seconds.
  if (++this->lcd_cycle_ % 3 == 0)
    changed = true;
  // Bus traffic for Tools → Bus diagnostics. A Vista polls keypads several times a second.
  if (this->model_.panel_connected) {
    auto &bus = this->model_.bus;
    bus.frames += 37;
    bus.polls += 9;
    if (this->lcd_cycle_ % 47 == 0)
      bus.errors++;
    std::string l1 = this->model_.lcd_line1;
    while (!l1.empty() && l1.back() == ' ')
      l1.pop_back();
    this->bus_line_("F7  display · \"" + l1 + "\"");
    if (this->lcd_cycle_ % 2 == 0)
      this->bus_line_("F6  keypad poll · address 2 · nothing to send");
    if (this->lcd_cycle_ % 5 == 0)
      this->bus_line_("F2  status · partition 1");
    changed = true;
  }
  {
    static const char *const DAYS[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    static const char *const MONTHS[] = {"January", "February", "March",     "April",   "May",      "June",
                                         "July",    "August",   "September", "October", "November", "December"};
    time_t t = sim_now();
    struct tm tm_d;
    localtime_r(&t, &tm_d);
    this->model_.month = tm_d.tm_mon + 1;
    this->model_.day = tm_d.tm_mday;
    this->model_.date =
        std::string(DAYS[tm_d.tm_wday]) + ", " + MONTHS[tm_d.tm_mon] + " " + std::to_string(tm_d.tm_mday);
  }
  time_t t = sim_now();
  struct tm tm_buf;
  localtime_r(&t, &tm_buf);
  char clock[12];
  int hour = tm_buf.tm_hour % 12 == 0 ? 12 : tm_buf.tm_hour % 12;
  snprintf(clock, sizeof(clock), "%d:%02d %s", hour, tm_buf.tm_min, tm_buf.tm_hour < 12 ? "AM" : "PM");
  this->model_.hour = static_cast<int8_t>(tm_buf.tm_hour);  // night dimming follows it
  if (this->model_.clock != clock) {
    this->model_.clock = clock;
    changed = true;
  }
  // A new camera picture every 2 seconds (only the time changes here).
  if (this->model_.ha_connected && now - this->last_picture_ >= 2000) {
    this->last_picture_ = now;
    std::string t = clock_now(true);
    for (auto &c : this->ha_cameras_)
      c.updated = t;
  }
  if (changed)
    this->changed_();
}

}  // namespace vista_ts_sim
}  // namespace esphome
