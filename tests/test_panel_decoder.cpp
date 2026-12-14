// Desktop test for components/vista_touchscreen/panel_decoder: replays F7 keypad frames through the
// decoder and checks the AlarmModel the screens would see. No ESP-IDF, no hardware.
//
//   tests/run.sh
//
// Frames are built field by field below, so each test says what the panel sent. Frames recorded
// from the real panel (Phase 2/4) can be added with frame_hex() once captured.

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "esphome/components/vista_touchscreen/panel_decoder.h"
// After <cstdint>: the copied constants.h doesn't include it itself.
#include "esphome/components/vista_touchscreen/constants.h"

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
  // First code + Off: still shown, sounders off.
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

  // A burglary alarm disarmed: the panel shows the cancel once per showing.
  Rig b;
  Frame c;
  c.l1 = "CANCELED ALARM";
  b.send(c);
  b.send(c);
  CHECK(b.p1().cancels == 1);
  b.send(rd);
  b.send(c);
  CHECK(b.p1().cancels == 2);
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
      {"other keypad, short frame", t_other_keypad_and_short_frame},
      {"program mode", t_program_mode},
  };
  for (auto &t : tests) {
    int before = failures;
    t.fn();
    std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", t.name);
  }
  std::printf(failures ? "%d check(s) failed\n" : "all passed\n", failures);
  return failures ? 1 : 0;
}
