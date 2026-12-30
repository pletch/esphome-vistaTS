// Desktop test for components/vista_touchscreen/panel_decoder: replays F7 keypad and F8 fault map
// frames through the decoder and checks the AlarmModel the screens would see. No ESP-IDF, no hardware.
//
//   tests/run.sh
//
// Frames are built field by field below, so each test says what the panel sent. Frames recorded
// from the real panel (Phase 2/4) can be added with frame_hex() once captured.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "esphome/components/vista_touchscreen/panel_decoder.h"
// After <cstdint>: the copied constants.h doesn't include it itself.
#include "ecp_bus/constants.h"

using namespace esphome::vista_touchscreen;
using esphome::vista_ts_ui::AlarmModel;
using esphome::vista_ts_ui::ArmMode;
using esphome::vista_ts_ui::PartitionState;
using esphome::vista_ts_ui::ZoneState;
using esphome::vista_ts_ui::ZoneType;

static int failures = 0;
#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      std::printf("  FAIL line %d: %s\n", __LINE__, #cond); \
      failures++; \
    } \
  } while (0)

// What one F7 frame carries. Keypad 16 (partition 1's keypad) is addressed unless told otherwise.
struct Frame {
  uint8_t keypad{16};
  uint8_t zone_bcd{0};
  uint8_t beeps{0};
  bool night{false}, stay{false}, away{false}, instant{false}, ready{false}, lowbat{false};
  bool check{false}, fire{false}, fire_zone{false}, system{false};
  bool in_alarm{false}, zone_alarm{false}, ac{true}, chime{false}, bypass{false}, program{false};
  const char *l1{""}, *l2{""};

  std::vector<uint8_t> bytes() const {
    std::vector<uint8_t> b(45, 0);
    b[0] = 0xF7;
    b[1 + (keypad >> 3)] |= 1 << (keypad & 7);
    b[5] = zone_bcd;
    b[6] = (beeps & 7) | (night ? K_BIT_MASK_BYTE1_NIGHT : 0);
    b[7] = (stay ? K_BIT_MASK_BYTE2_ARMED_STAY : 0) | (lowbat ? K_BIT_MASK_BYTE2_LOW_BAT : 0) |
           (fire_zone ? K_BIT_MASK_BYTE2_ALARM_ZONE : 0) | (ready ? K_BIT_MASK_BYTE2_READY : 0) |
           (system ? K_BIT_MASK_BYTE2_SYSTEM_FLAG : 0) | (check ? K_BIT_MASK_BYTE2_CHECK_FLAG : 0) |
           (fire ? K_BIT_MASK_BYTE2_FIRE : 0);
    b[8] = (instant ? K_BIT_MASK_BYTE3_INSTANT : 0) | (program ? K_BIT_MASK_BYTE3_PROGRAM : 0) |
           (chime ? K_BIT_MASK_BYTE3_CHIME_MODE : 0) | (bypass ? K_BIT_MASK_BYTE3_BYPASS : 0) |
           (ac ? K_BIT_MASK_BYTE3_AC_POWER : 0) | (away ? K_BIT_MASK_BYTE3_ARMED_AWAY : 0) |
           (zone_alarm ? K_BIT_MASK_BYTE3_ZONE_ALARM : 0) | (in_alarm ? K_BIT_MASK_BYTE3_IN_ALARM : 0);
    std::string a = l1, c = l2;
    a.resize(16, ' ');
    c.resize(16, ' ');
    memcpy(&b[12], a.data(), 16);
    memcpy(&b[28], c.data(), 16);
    b[12] |= 0x80;  // backlight on, as the panel sends it
    return b;
  }
};

struct Rig {
  AlarmModel model;
  PanelDecoder dec{model};
  uint32_t now{1000};
  Rig() {
    dec.add_partition(1, 16);
    dec.add_zone(3, 1, "Back door", ZoneType::DOOR);
    dec.set_delays(60, 30);
  }
  void send(const Frame &fr, uint32_t after_ms = 4000) {
    now += after_ms;
    auto b = fr.bytes();
    F7Flags f;
    CHECK(PanelDecoder::decode(b.data(), static_cast<int>(b.size()), f));
    dec.on_f7(f, now);
  }
  // A zone fault map with these zones open.
  void map(std::initializer_list<int> zones, uint32_t after_ms = 1000) {
    now += after_ms;
    uint8_t m[PanelDecoder::FAULT_MAP_BYTES] = {};
    for (int z : zones)
      m[(z - 1) / 8] |= 1 << ((z - 1) % 8);
    dec.on_fault_map(m, now);
  }
  ZoneState state(uint16_t zone) {
    const auto *z = model.zone(zone);
    CHECK(z != nullptr);
    return z != nullptr ? z->state : ZoneState::CLOSED;
  }
  void wait(uint32_t ms) {
    now += ms;
    dec.tick(now);
  }
  const esphome::vista_ts_ui::Partition &p1() { return *model.partition(1); }
};

static void t_ready() {
  Rig r;
  Frame f;
  f.ready = true;
  f.l1 = "****DISARMED****";
  f.l2 = "Ready to Arm";
  r.send(f);
  CHECK(r.p1().state == PartitionState::DISARMED);
  CHECK(r.p1().ready);
  CHECK(r.model.led_ready && !r.model.led_armed);
  CHECK(r.model.lcd_line1 == "****DISARMED****");
  CHECK(r.model.lcd_line2 == "Ready to Arm    ");
}

static void t_faults_and_names() {
  Rig r;
  Frame f;
  f.zone_bcd = 0x03;
  f.l1 = "FAULT 03";
  f.l2 = "BACK DOOR";
  r.send(f);
  Frame g;
  g.zone_bcd = 0x14;
  g.l1 = "FAULT 14 PATIO";
  g.l2 = "DOOR";
  r.send(g);
  CHECK(r.model.zone(3)->state == ZoneState::OPEN);
  CHECK(r.model.zone(3)->name == "Back door");  // the YAML name stays
  const auto *z14 = r.model.zone(14);
  CHECK(z14 != nullptr);
  if (z14 != nullptr) {
    CHECK(z14->name == "Patio door");
    CHECK(z14->type == ZoneType::DOOR);
    CHECK(z14->state == ZoneState::OPEN);
  }
  CHECK(!r.p1().ready);
  // Zone 3 closes: the display only names 14 from now on, and 3 times out.
  for (int i = 0; i < 10; i++)
    r.send(g);
  CHECK(r.model.zone(3)->state == ZoneState::CLOSED);
  CHECK(r.model.zone(14)->state == ZoneState::OPEN);
  // Ready: everything is closed at once.
  Frame rd;
  rd.ready = true;
  rd.l1 = "****DISARMED****";
  r.send(rd);
  CHECK(r.model.zone(14)->state == ZoneState::CLOSED);
}

static void t_three_digit_zone() {
  Rig r;
  Frame f;
  f.zone_bcd = 0xF1;  // above 0x90: the number comes from the text
  f.l1 = "FAULT 104 SHED";
  f.l2 = "WINDOW";
  r.send(f);
  const auto *z = r.model.zone(104);
  CHECK(z != nullptr && z->type == ZoneType::WINDOW && z->name == "Shed window");
}

static void t_bypass() {
  Rig r;
  Frame f;
  f.zone_bcd = 0x03;
  f.bypass = true;
  f.ready = true;
  f.l1 = "BYPAS 03";
  f.l2 = "BACK DOOR";
  r.send(f);
  CHECK(r.model.zone(3)->state == ZoneState::BYPASSED);
  // Still bypassed while the panel rotates through other messages.
  r.wait(60000);
  CHECK(r.model.zone(3)->state == ZoneState::BYPASSED);
  // Bypass light off while disarmed: none are bypassed.
  Frame rd;
  rd.ready = true;
  rd.l1 = "****DISARMED****";
  r.send(rd);
  CHECK(r.model.zone(3)->state == ZoneState::CLOSED);
}

static void t_exit_then_armed() {
  Rig r;
  Frame f;
  f.away = true;
  f.ready = true;
  f.l1 = "ARMED ***AWAY***";
  f.l2 = "May Exit Now";
  r.send(f, 0);
  CHECK(r.p1().state == PartitionState::EXIT_DELAY);
  CHECK(r.p1().mode == ArmMode::AWAY);
  CHECK(r.p1().exit_remaining == 60);
  r.wait(20000);
  CHECK(r.p1().exit_remaining == 40);
  r.wait(70000);
  CHECK(r.p1().exit_remaining == 1);  // holds until the panel says
  Frame a = f;
  a.l2 = "";
  r.send(a);
  CHECK(r.p1().state == PartitionState::ARMED);
  CHECK(r.model.led_armed);
}

static void t_night_and_instant() {
  Rig r;
  Frame f;
  f.stay = true;
  f.night = true;
  f.l1 = "ARMED NIGHT-STAY";
  r.send(f);
  CHECK(r.p1().state == PartitionState::ARMED && r.p1().mode == ArmMode::NIGHT);
  Frame g;
  g.stay = true;
  g.instant = true;
  g.l1 = "ARMED **STAY**";
  g.l2 = "INSTANT";
  r.send(g);
  CHECK(r.p1().mode == ArmMode::STAY && r.p1().instant);
}

static void t_entry_then_alarm_then_memory() {
  Rig r;
  Frame armed;
  armed.away = true;
  armed.l1 = "ARMED ***AWAY***";
  r.send(armed);
  Frame entry = armed;
  entry.l1 = "DISARM SYSTEM";
  entry.l2 = "OR ALARM OCCURS";
  entry.beeps = 3;
  r.send(entry, 0);
  CHECK(r.p1().state == PartitionState::ENTRY_DELAY);
  CHECK(r.p1().entry_remaining == 30);
  r.wait(10000);
  CHECK(r.p1().entry_remaining == 20);

  Frame al = armed;
  al.zone_bcd = 0x03;
  al.zone_alarm = true;
  al.in_alarm = true;
  al.l1 = "ALARM 03";
  al.l2 = "BACK DOOR";
  r.send(al);
  CHECK(r.p1().state == PartitionState::ALARM);
  CHECK(r.p1().alarm_zone == 3);
  CHECK(r.model.zone(3)->state == ZoneState::ALARM);
  CHECK(r.p1().alarm_text == "Intrusion alarm");
  // The display rotates to another message for a moment: still in alarm.
  Frame other = armed;
  other.l1 = "AC LOSS";
  other.system = true;
  r.send(other);
  CHECK(r.p1().state == PartitionState::ALARM);

  // Code + Off: disarmed, the display keeps "ALARM 03" as the alarm memory.
  Frame mem;
  mem.zone_bcd = 0x03;
  mem.zone_alarm = true;
  mem.l1 = "ALARM 03";
  mem.l2 = "BACK DOOR";
  r.send(mem, 15000);
  CHECK(r.p1().state == PartitionState::DISARMED);
  CHECK(r.p1().memory_zone == 3);
  CHECK(r.model.zone(3)->state != ZoneState::ALARM);
  // Code + Off again clears the memory.
  Frame rd;
  rd.ready = true;
  rd.l1 = "****DISARMED****";
  rd.l2 = "Ready to Arm";
  r.send(rd);
  CHECK(r.p1().memory_zone == 0);
}

static void t_fire_while_disarmed() {
  Rig r;
  Frame f;
  f.zone_bcd = 0x01;
  f.fire = true;
  f.fire_zone = true;
  f.l1 = "FIRE 01";
  f.l2 = "SMOKE HALL";
  r.send(f);
  CHECK(r.p1().state == PartitionState::ALARM);
  CHECK(r.p1().alarm_text == "Fire alarm");
  const auto *z = r.model.zone(1);
  CHECK(z != nullptr && z->type == ZoneType::SMOKE && z->state == ZoneState::ALARM);
}

static void t_fire_silence_and_cancel() {
  Rig r;
  r.dec.add_zone(12, 1, "CO upstairs", ZoneType::CO);
  Frame f;
  f.zone_bcd = 0x01;
  f.fire = true;
  f.fire_zone = true;
  f.in_alarm = true;
  f.l1 = "FIRE 01";
  r.send(f);
  CHECK(r.p1().alarm_kind == esphome::vista_ts_ui::AlarmKind::FIRE && !r.p1().silenced);
  // Silenced: the fire bit drops, the fire-zone bit and "FIRE 01" stay (Dec 2026 capture).
  f.fire = false;
  f.in_alarm = false;
  r.send(f);
  CHECK(r.p1().state == PartitionState::ALARM && r.p1().silenced);
  // Second: cleared.
  Frame rd;
  rd.ready = true;
  rd.l1 = "****DISARMED****";
  r.send(rd, 15000);
  CHECK(r.p1().state == PartitionState::DISARMED && !r.p1().silenced);

  Frame co;
  co.zone_bcd = 0x12;
  co.zone_alarm = true;
  co.in_alarm = true;
  co.l1 = "ALARM 12";
  r.send(co);
  CHECK(r.p1().alarm_kind == esphome::vista_ts_ui::AlarmKind::CO);
  CHECK(r.p1().alarm_text == "CO alarm");

  // A burglary alarm disarmed: "Alarm Canceled" repeats, but it is one cancel per alarm.
  Rig b;
  Frame c;
  c.l1 = "Alarm Canceled";
  b.send(c);
  b.send(c);
  b.send(rd);
  b.send(c);
  CHECK(b.p1().cancels == 1);
  Frame al;
  al.away = true;
  al.in_alarm = true;
  al.zone_alarm = true;
  al.zone_bcd = 0x03;
  al.l1 = "ALARM 03";
  b.send(al);
  b.send(rd);
  b.send(c);
  CHECK(b.p1().cancels == 2);
}

// Frames as the panel sent them on 14 Dec 2026 (captures/, keypad 16 addressed).
static void t_captured() {
  auto run = [](Rig &r, const char *hex, uint32_t after = 1000) {
    std::vector<uint8_t> b;
    for (const char *c = hex; *c;) {
      while (*c == ' ')
        c++;
      if (!*c)
        break;
      b.push_back(static_cast<uint8_t>(strtoul(c, nullptr, 16)));
      c += 2;
    }
    r.now += after;
    F7Flags f;
    if (PanelDecoder::decode(b.data(), static_cast<int>(b.size()), f))
      r.dec.on_f7(f, r.now);
  };
  const char *DISARMED = "F7 60 00 31 10 08 01 1C 08 02 00 00 AA 2A 2A 2A 44 49 53 41 52 4D 45 44 2A 2A 2A 2A 20 20 52 "
                         "65 61 64 79 20 74 6F "
                         "20 41 72 6D 20 20 68 00 00 00";
  // Exit delay: the zone byte is the countdown, never a zone; the panel's count is used.
  Rig e;
  run(e, "F7 60 00 31 10 45 05 00 0C 02 00 00 C1 52 4D 45 44 20 2A 2A 2A 41 57 41 59 2A 2A 2A 4D 61 79 20 45 78 69 74 "
         "20 4E 6F 77 20 20 34 35 FB 00 00 00");
  CHECK(e.p1().state == PartitionState::EXIT_DELAY && e.p1().mode == ArmMode::AWAY && e.p1().exit_remaining == 45);
  CHECK(e.model.zones.size() == 1);  // only the YAML zone
  run(e, "F7 60 00 31 10 01 04 00 0C 02 00 00 C1 52 4D 45 44 20 2A 2A 2A 41 57 41 59 2A 2A 2A 4D 61 79 20 45 78 69 74 "
         "20 4E 6F 77 20 20 30 31 48 00 00 00");
  CHECK(e.p1().exit_remaining == 1 && e.model.zones.size() == 1);
  // Entry: no zone on the display.
  run(e, "F7 60 00 31 10 08 05 0C 0C 02 00 00 C4 49 53 41 52 4D 20 53 59 53 54 45 4D 20 20 20 6F 72 20 61 6C 61 72 6D "
         "20 6F 63 63 75 72 73 20 BF 00 00 00");
  CHECK(e.p1().state == PartitionState::ENTRY_DELAY && e.p1().entry_zone == 0);
  // Burglary, then the first code + Off: memory, "Alarm Canceled" (zone byte CA) counted once.
  run(e, "F7 60 00 31 10 09 00 00 0F 02 00 00 C1 4C 41 52 4D 20 30 39 20 46 52 4F 4E 54 20 20 44 4F 4F 52 20 20 20 20 "
         "20 20 20 20 20 20 20 20 3B 00 00 00");
  CHECK(e.p1().state == PartitionState::ALARM && e.p1().alarm_zone == 9);
  run(e, "F7 60 00 31 10 09 01 00 0A 02 00 00 C1 4C 41 52 4D 20 30 39 20 46 52 4F 4E 54 20 20 44 4F 4F 52 20 20 20 20 "
         "20 20 20 20 20 20 20 20 3F 00 00 00");
  CHECK(e.p1().state == PartitionState::DISARMED && e.p1().memory_zone == 9);
  const char *CANCELED = "F7 60 00 31 10 CA 20 00 08 02 00 00 C1 6C 61 72 6D 20 43 61 6E 63 65 6C 65 64 20 20 20 20 20 "
                         "20 20 20 20 20 20 20 20 20 20 20 20 20 98 00 00 00";
  run(e, CANCELED);
  run(e, CANCELED);
  CHECK(e.p1().cancels == 1);
  run(e, DISARMED);
  CHECK(e.p1().memory_zone == 0 && e.p1().cancels == 1);
  CHECK(e.model.zone(130) == nullptr);  // CA isn't a zone

  // Fire from the 6270's fire key: sounding, silenced (fire bit drops), cleared.
  Rig f;
  run(f, "F7 60 00 31 10 95 00 31 0A 02 00 00 C6 49 52 45 20 39 35 20 20 20 20 20 20 20 20 20 20 20 20 20 20 20 20 20 "
         "20 20 20 20 20 20 20 20 42 00 00 00");
  CHECK(f.p1().state == PartitionState::ALARM && f.p1().alarm_kind == esphome::vista_ts_ui::AlarmKind::FIRE &&
        !f.p1().silenced && f.p1().alarm_zone == 95);
  run(f, "F7 60 00 31 10 95 00 30 0A 02 00 00 C6 49 52 45 20 39 35 20 20 20 20 20 20 20 20 20 20 20 20 20 20 20 20 20 "
         "20 20 20 20 20 20 20 20 43 00 00 00");
  CHECK(f.p1().state == PartitionState::ALARM && f.p1().silenced);
  run(f, DISARMED);
  CHECK(f.p1().state == PartitionState::DISARMED);

  // Panic (zone 99): the in-alarm bit drops after a few seconds; still an alarm until code + Off.
  Rig p;
  run(p, "F7 60 00 31 10 99 00 00 0B 02 00 00 C1 4C 41 52 4D 20 39 39 20 20 20 20 20 20 20 20 20 20 20 20 20 20 20 20 "
         "20 20 20 20 20 20 20 20 43 00 00 00");
  CHECK(p.p1().state == PartitionState::ALARM && p.p1().alarm_kind == esphome::vista_ts_ui::AlarmKind::PANIC);
  run(p,
      "F7 60 00 31 10 99 01 00 0A 02 00 00 C1 4C 41 52 4D 20 39 39 20 20 20 20 20 20 20 20 20 20 20 20 20 20 20 20 "
      "20 20 20 20 20 20 20 20 43 00 00 00",
      20000);
  CHECK(p.p1().state == PartitionState::ALARM);
  run(p, DISARMED);
  CHECK(p.p1().state == PartitionState::DISARMED);

  // Walk test: "Test In Progress" until disarmed.
  Rig w;
  Frame t;
  t.ready = true;
  t.l1 = "Test In Progress";
  w.send(t);
  CHECK(w.p1().test_mode);
  run(w, DISARMED);
  CHECK(!w.p1().test_mode);
}

static void t_panic_held_and_system_numbers() {
  Rig r;
  Frame pa;
  pa.zone_bcd = 0x99;
  pa.in_alarm = true;
  pa.zone_alarm = true;
  pa.l1 = "ALARM 99";
  r.send(pa);
  CHECK(r.p1().state == PartitionState::ALARM && r.p1().alarm_kind == esphome::vista_ts_ui::AlarmKind::PANIC);
  Frame other;  // the display rotates while disarmed: still in alarm
  other.system = true;
  other.zone_bcd = 0x07;  // a number on a system message isn't a zone
  other.l1 = "AC LOSS";
  r.send(other);
  CHECK(r.p1().state == PartitionState::ALARM);
  CHECK(r.model.zone(7) == nullptr);
  Frame rd;  // disarmed: ends at once, no waiting out the hold
  rd.ready = true;
  rd.l1 = "****DISARMED****";
  r.send(rd, 1000);
  CHECK(r.p1().state == PartitionState::DISARMED);
}

static void t_troubles() {
  Rig r;
  Frame f;
  f.ac = false;
  f.system = true;
  f.l1 = "SYSTEM LO BAT";
  f.lowbat = true;
  r.send(f);
  CHECK(!r.model.ac_power);
  CHECK(r.model.low_battery);
  Frame c;
  c.system = true;
  c.l1 = "COMM. FAILURE";
  r.send(c);
  CHECK(r.model.comm_failure);
  r.wait(11 * 60 * 1000);
  CHECK(!r.model.comm_failure && !r.model.low_battery);

  // As a Vista-20P sends it (captured 18 Dec 2026): the number byte is 08, which is not a zone.
  static const uint8_t SYS_LOBAT[] = {0xF7, 0x60, 0x00, 0x31, 0x10, 0x08, 0x00, 0x5C, 0x08, 0x02, 0x00, 0x00};
  std::vector<uint8_t> raw(45, ' ');
  memcpy(raw.data(), SYS_LOBAT, sizeof(SYS_LOBAT));
  memcpy(&raw[12], "SYSTEM LO BAT", 13);
  F7Flags sys;
  CHECK(PanelDecoder::decode(raw.data(), static_cast<int>(raw.size()), sys));
  r.dec.on_f7(sys, r.now);
  CHECK(r.model.low_battery);
  CHECK(r.model.zone(8) == nullptr);
  CHECK(r.p1().ready && r.p1().state == PartitionState::DISARMED);
  r.wait(11 * 60 * 1000);
  CHECK(!r.model.low_battery);

  Frame lb;  // a transmitter's battery
  lb.zone_bcd = 0x13;
  lb.lowbat = true;
  lb.ready = true;
  lb.l1 = "LOBAT 13";
  lb.l2 = "KITCHEN";
  r.send(lb);
  const auto *z = r.model.zone(13);
  CHECK(z != nullptr && z->state == ZoneState::TROUBLE && z->trouble == "Low battery");
  CHECK(!r.model.low_battery);  // not the panel's own battery

  Frame ck;
  ck.zone_bcd = 0x05;
  ck.check = true;
  ck.l1 = "CHECK 05";
  r.send(ck);
  CHECK(r.model.zone(5) != nullptr && r.model.zone(5)->state == ZoneState::TROUBLE);
}

static Frame fault(uint8_t bcd, const char *l1) {
  Frame f;
  f.zone_bcd = bcd;
  f.l1 = l1;
  return f;
}

static Frame ready_frame() {
  Frame f;
  f.ready = true;
  f.l1 = "****DISARMED****";
  f.l2 = "Ready to Arm";
  return f;
}

// Frames as a Vista-20P sent them (vistaECP logs, Dec 2026), checksum included.
static void t_fault_map_decode() {
  uint8_t m[PanelDecoder::FAULT_MAP_BYTES];
  uint8_t one[] = {0xF8, 0xD9, 0x10, 0x5A, 0x00, 0x03, 0x0A, 0x0A, 0x80, 0x04,
                   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xAA};
  CHECK(PanelDecoder::decode_fault_map(one, sizeof(one), m));
  Rig r;
  for (int z : {8, 9, 11, 16, 17})
    r.dec.add_zone(static_cast<uint16_t>(z), 1, "", ZoneType::DOOR);
  r.dec.on_fault_map(m, r.now);
  CHECK(r.state(8) == ZoneState::OPEN && r.state(11) == ZoneState::OPEN);
  CHECK(r.state(9) == ZoneState::CLOSED && r.state(16) == ZoneState::CLOSED && r.state(3) == ZoneState::CLOSED);
  // Zones 10, 11 and 17: past the second byte.
  uint8_t three[] = {0xF8, 0xD9, 0x10, 0x5A, 0x00, 0x03, 0x0A, 0x0A, 0x00, 0x06,
                     0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xA7};
  CHECK(PanelDecoder::decode_fault_map(three, sizeof(three), m));
  r.dec.on_fault_map(m, r.now);
  CHECK(r.state(17) == ZoneState::OPEN && r.state(11) == ZoneState::OPEN);
  CHECK(r.state(8) == ZoneState::CLOSED && r.state(16) == ZoneState::CLOSED);
  // The table's other records, the partition status and cut-off frames are not fault maps.
  CHECK(!PanelDecoder::decode_fault_map(three, sizeof(three) - 1, m));
  three[5] = 0x01;
  CHECK(!PanelDecoder::decode_fault_map(three, sizeof(three), m));
  uint8_t part[21] = {0xF8, 0x19, 0x12, 0x5A, 0x03};
  CHECK(!PanelDecoder::decode_fault_map(part, sizeof(part), m));
  uint8_t empty[] = {0xF8, 0x59};
  CHECK(!PanelDecoder::decode_fault_map(empty, sizeof(empty), m));
}

static void t_fault_map_opens_and_closes() {
  Rig r;
  r.map({3});
  CHECK(r.state(3) == ZoneState::OPEN);
  // Open for as long as the map says: no time-out, and a Ready frame sent before the display caught up
  // doesn't close it.
  r.wait(10 * 60 * 1000);
  CHECK(r.state(3) == ZoneState::OPEN);
  r.send(ready_frame(), 100);
  CHECK(r.state(3) == ZoneState::OPEN);
  // Closed at once, and a display that still names the zone doesn't reopen it.
  r.map({});
  CHECK(r.state(3) == ZoneState::CLOSED);
  r.send(fault(0x03, "FAULT 03"), 1000);
  CHECK(r.state(3) == ZoneState::CLOSED);
  // The model's version moves only when a zone does: the same map again redraws nothing.
  const uint32_t v = r.model.version;
  r.map({});
  CHECK(r.model.version == v);
  // While armed, when the display names no faults.
  Frame armed;
  armed.stay = true;
  armed.l1 = "ARMED ***STAY***";
  r.send(armed);
  r.map({3});
  r.send(armed);
  CHECK(r.state(3) == ZoneState::OPEN);
  r.map({});
  CHECK(r.state(3) == ZoneState::CLOSED);
}

static void t_fault_map_new_zones() {
  Rig r;
  r.map({14, 20});
  CHECK(r.model.zone(14) == nullptr);                   // the map has no names or partitions: it adds no zones
  r.dec.add_zone(14, 1, "Patio door", ZoneType::DOOR);  // from the panel's zone table
  CHECK(r.state(14) == ZoneState::OPEN);
  r.send(fault(0x20, "FAULT 20 SHED"), 500);  // from the display
  CHECK(r.state(20) == ZoneState::OPEN);
  // Beyond the map, the display's rules still hold.
  r.send(fault(0xF1, "FAULT 104 BARN"), 500);
  CHECK(r.state(104) == ZoneState::OPEN);
  r.map({14, 20});
  CHECK(r.state(104) == ZoneState::OPEN);
  r.wait(31000);
  CHECK(r.state(104) == ZoneState::CLOSED && r.state(14) == ZoneState::OPEN);
}

static void t_fault_map_and_other_states() {
  // Bypassed while open: open again when the bypass ends.
  Rig r;
  r.map({3});
  Frame by = fault(0x03, "BYPAS 03");
  by.bypass = by.ready = true;
  r.send(by);
  r.map({3});
  CHECK(r.state(3) == ZoneState::BYPASSED);
  r.send(fault(0, ""));
  CHECK(r.state(3) == ZoneState::OPEN);
  // Closed meanwhile: closed when the bypass ends.
  r.send(by);
  r.map({});
  CHECK(r.state(3) == ZoneState::BYPASSED);
  r.send(ready_frame());
  CHECK(r.state(3) == ZoneState::CLOSED);

  // An alarm outlasts the fault; the zone then goes to what the map says.
  for (bool open : {false, true}) {
    Rig a;
    a.map({3});
    Frame al = fault(0x03, "ALARM 03");
    al.away = al.in_alarm = al.zone_alarm = true;
    a.send(al);
    if (!open)
      a.map({});
    CHECK(a.state(3) == ZoneState::ALARM);
    Frame off = al;
    off.away = off.in_alarm = false;
    a.send(off);
    CHECK(a.p1().state == PartitionState::DISARMED);
    CHECK(a.state(3) == (open ? ZoneState::OPEN : ZoneState::CLOSED));
  }

  // Check shows whether the zone is open or closed (a tamper: both captured).
  Rig c;
  Frame ck = fault(0x03, "CHECK 03");
  ck.check = true;
  c.send(ck);
  c.map({3});
  CHECK(c.state(3) == ZoneState::TROUBLE);
  c.wait(31000);
  CHECK(c.state(3) == ZoneState::OPEN);

  // Low battery: the open zone shows first.
  Rig l;
  Frame lb = fault(0x03, "LOBAT 03");
  lb.lowbat = true;
  l.send(lb);
  CHECK(l.state(3) == ZoneState::TROUBLE);
  l.map({});
  CHECK(l.state(3) == ZoneState::TROUBLE);
  l.map({3});
  CHECK(l.state(3) == ZoneState::OPEN);
  l.send(lb);
  CHECK(l.state(3) == ZoneState::OPEN);
  l.map({});
  l.send(lb);
  CHECK(l.state(3) == ZoneState::TROUBLE);
}

static void t_fault_map_missed() {
  // The opening was missed: a display that keeps naming the zone is believed, with its time-out.
  Rig r;
  r.map({});
  r.send(fault(0x03, "FAULT 03"), 6000);
  CHECK(r.state(3) == ZoneState::OPEN);
  r.wait(31000);
  CHECK(r.state(3) == ZoneState::CLOSED);
  // A damaged frame: back to the display's rules, the open zone given time to be named.
  r.map({3});
  r.wait(60000);
  r.dec.forget_fault_map(r.now);
  r.wait(20000);
  CHECK(r.state(3) == ZoneState::OPEN);
  r.send(ready_frame());
  CHECK(r.state(3) == ZoneState::CLOSED);
  r.send(fault(0x03, "FAULT 03"), 100);
  CHECK(r.state(3) == ZoneState::OPEN);
  // The next map takes over again.
  r.map({});
  CHECK(r.state(3) == ZoneState::CLOSED);
}

static void t_other_keypad_and_short_frame() {
  Rig r;
  Frame f;
  f.keypad = 17;  // a keypad on a partition we don't follow
  f.away = true;
  r.send(f);
  CHECK(r.p1().state == PartitionState::DISARMED);
  CHECK(r.model.version == 0);
  uint8_t short_frame[20] = {0xF7};
  F7Flags fl;
  CHECK(!PanelDecoder::decode(short_frame, sizeof(short_frame), fl));
}

static void t_program_mode() {
  Rig r;
  Frame f;
  f.program = true;
  f.zone_bcd = 0x20;
  f.l1 = "Installer Code";
  f.l2 = "20";
  r.send(f);
  CHECK(r.model.zone(20) == nullptr);
}

// The panel's zone type codes: names, the bypass rule and the 24-hour filter.
static void t_zone_types() {
  using esphome::vista_ts_ui::Zone;
  using esphome::vista_ts_ui::zone_type_name;
  CHECK(std::string(zone_type_name(1)) == "Entry/exit 1");
  CHECK(std::string(zone_type_name(10)) == "Int. w/ delay");
  CHECK(std::string(zone_type_name(81)) == "AAV monitor");
  CHECK(zone_type_name(0) == nullptr);   // not used / not known
  CHECK(zone_type_name(11) == nullptr);  // the numbering skips values
  CHECK(zone_type_name(13) == nullptr);

  Zone z;
  z.type = ZoneType::SMOKE;  // named like a smoke detector, panel type not known yet
  CHECK(!z.bypassable() && z.fire_or_co());
  z.panel_type = 3;  // the panel says perimeter: its type wins over the name
  CHECK(z.bypassable() && !z.fire_or_co());
  z.type = ZoneType::DOOR;
  for (uint8_t t : {9, 14, 16}) {
    z.panel_type = t;
    CHECK(!z.bypassable() && z.fire_or_co() && !z.twenty_four_hour());
  }
  for (uint8_t t : {6, 7, 8, 15, 19}) {
    z.panel_type = t;
    CHECK(z.twenty_four_hour() && z.bypassable());
  }
  z.panel_type = 4;
  CHECK(!z.twenty_four_hour());

  // From the zone table: fire and CO set the icon whatever the name says.
  CHECK(PanelDecoder::zone_type(16, "Hall") == ZoneType::SMOKE);
  CHECK(PanelDecoder::zone_type(14, "Hall") == ZoneType::CO);
  CHECK(PanelDecoder::zone_type(10, "Hall") == ZoneType::MOTION);
  CHECK(PanelDecoder::zone_type(3, "Kitchen window") == ZoneType::WINDOW);
}

static void t_log_text() {
  // A code never shows: key digits as raw, ASCII and 0x60 + digit lose their second hex digit.
  const uint8_t keys[] = {0x22, 0x01, 0x32, 0x63, 0x80, 0xFE, 0xC0};
  CHECK(PanelDecoder::log_text(keys, 7) == "22 0x 3x 6x 80 FE C0");
  const uint8_t f2[] = {0xF2, 0x09, 0x04, 0x31};
  CHECK(PanelDecoder::log_text(f2, 4) == "F2 09 04 31");
  const uint8_t f7[] = {0xF7, 0x60, 0, 0x31, 0x10, 0x08, 0, 0x1C, 0x08, 0x02, 0, 0, 0x34, 0x41};
  CHECK(PanelDecoder::log_text(f7, 14) == "F7 60 00 31 10 08 00 1C 08 02 00 00 3x 41");
  CHECK(PanelDecoder::log_text(nullptr, 0).empty());
}

static void t_keep_zones() {
  Rig r;
  r.dec.add_zone(40, 1, "Phantom", ZoneType::DOOR);
  r.dec.add_zone(41, 1, "Phantom in alarm", ZoneType::DOOR);
  r.model.zones.back().state = ZoneState::ALARM;
  const size_t n = r.model.zones.size();
  std::vector<uint16_t> keep;
  for (const auto &z : r.model.zones)
    if (z.number < 40)
      keep.push_back(z.number);
  const uint32_t v = r.model.version;
  CHECK(r.dec.keep_zones(keep) == 1 && r.model.zones.size() == n - 1 && r.model.version != v);
  CHECK(r.model.zone(40) == nullptr && r.model.zone(41) != nullptr);
  CHECK(r.dec.keep_zones(keep) == 0);
}

int main() {
  struct {
    const char *name;
    void (*fn)();
  } tests[] = {
      {"ready", t_ready},
      {"faults and names", t_faults_and_names},
      {"three-digit zone", t_three_digit_zone},
      {"bypass", t_bypass},
      {"exit delay then armed", t_exit_then_armed},
      {"night and instant", t_night_and_instant},
      {"entry, alarm, memory", t_entry_then_alarm_then_memory},
      {"fire while disarmed", t_fire_while_disarmed},
      {"fire silence, CO, cancel", t_fire_silence_and_cancel},
      {"panic held, system numbers", t_panic_held_and_system_numbers},
      {"troubles", t_troubles},
      {"fault map: decoding", t_fault_map_decode},
      {"fault map: open and close", t_fault_map_opens_and_closes},
      {"fault map: zones not known yet", t_fault_map_new_zones},
      {"fault map: bypass, alarm, trouble", t_fault_map_and_other_states},
      {"fault map: missed or damaged", t_fault_map_missed},
      {"other keypad, short frame", t_other_keypad_and_short_frame},
      {"program mode", t_program_mode},
      {"zone types", t_zone_types},
      {"deleted zones", t_keep_zones},
      {"logged packets hide codes", t_log_text},
      {"captured frames (Dec 2026)", t_captured},
  };
  for (auto &t : tests) {
    int before = failures;
    t.fn();
    std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", t.name);
  }
  std::printf(failures ? "%d check(s) failed\n" : "all passed\n", failures);
  return failures ? 1 : 0;
}
