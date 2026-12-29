// Replays a capture log (tools/capture.py, vistaECP-idf debug log) through PanelDecoder and prints
// what the touchscreen's model would have shown, one line per change, under each step's heading.
//
//   tests/run.sh builds it; then: replay_capture captures/<date>/capture.log [keypad address]

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "esphome/components/vista_touchscreen/panel_decoder.h"

using namespace esphome::vista_touchscreen;
using namespace esphome::vista_ts_ui;

static const char *state_name(PartitionState s) {
  switch (s) {
    case PartitionState::DISARMED:
      return "disarmed";
    case PartitionState::EXIT_DELAY:
      return "exit delay";
    case PartitionState::ENTRY_DELAY:
      return "entry delay";
    case PartitionState::ARMED:
      return "armed";
    case PartitionState::ALARM:
      return "ALARM";
  }
  return "?";
}

static std::string describe(const AlarmModel &m) {
  const Partition &p = m.partitions[0];
  std::ostringstream o;
  o << state_name(p.state);
  if (p.state == PartitionState::ARMED || p.state == PartitionState::EXIT_DELAY)
    o << (p.mode == ArmMode::AWAY   ? " away"
          : p.mode == ArmMode::STAY ? " stay"
                                    : " night")
      << (p.instant ? " instant" : "");
  if (p.state == PartitionState::ALARM) {
    static const char *K[] = {"burglary", "fire", "CO", "panic"};
    o << " " << K[static_cast<int>(p.alarm_kind)] << " '" << p.alarm_text << "' zone " << p.alarm_zone
      << (p.silenced ? " SILENCED" : "");
  }
  if (p.state == PartitionState::ENTRY_DELAY)
    o << " zone " << p.entry_zone;
  o << (p.ready ? " | ready" : " | not ready");
  if (p.chime)
    o << " | chime";
  if (p.test_mode)
    o << " | test mode";
  if (p.memory_zone)
    o << " | memory " << p.memory_zone;
  if (p.cancels)
    o << " | cancels " << p.cancels;
  std::string z;
  for (const auto &zn : m.zones) {
    if (zn.state == ZoneState::CLOSED)
      continue;
    static const char *S[] = {"closed", "open", "trouble", "bypassed", "alarm"};
    z += " " + std::to_string(zn.number) + ":" + S[static_cast<int>(zn.state)];
    if (zn.state == ZoneState::TROUBLE)
      z += "(" + zn.trouble + ")";
  }
  if (!z.empty())
    o << " | zones" << z;
  if (!m.ac_power)
    o << " | AC LOSS";
  if (m.low_battery)
    o << " | low battery";
  if (m.comm_failure)
    o << " | comm failure";
  return o.str();
}

int main(int argc, char **argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s capture.log [keypad address, default 16]\n", argv[0]);
    return 2;
  }
  const int kp = argc > 2 ? atoi(argv[2]) : 16;
  AlarmModel model;
  PanelDecoder dec(model);
  dec.add_partition(1, static_cast<uint8_t>(kp));

  std::ifstream in(argv[1]);
  std::string line, last, last_lcd;
  const std::regex step(R"(^### STEP (\S+) (\S+))");
  const std::regex frame(R"(\(PANEL-->(?:KPD|RIS|EXT)\) \[(\d\d):(\d\d):(\d\d)\.(\d\d\d)\] (F[78] [0-9A-F ]+))");
  std::smatch m;
  uint32_t now = 0;
  while (std::getline(in, line)) {
    if (std::regex_search(line, m, step)) {
      std::printf("=== %s %s\n", m[1].str().c_str(), m[2].str().c_str());
      continue;
    }
    if (!std::regex_search(line, m, frame))
      continue;
    now = ((std::stoi(m[1]) * 60 + std::stoi(m[2])) * 60 + std::stoi(m[3])) * 1000 + std::stoi(m[4]);
    std::vector<uint8_t> b;
    std::istringstream hs(m[5].str());
    std::string h;
    while (hs >> h)
      b.push_back(static_cast<uint8_t>(strtoul(h.c_str(), nullptr, 16)));
    uint8_t map[PanelDecoder::FAULT_MAP_BYTES];
    if (PanelDecoder::decode_fault_map(b.data(), static_cast<int>(b.size()), map)) {
      dec.on_fault_map(map, now);
      const std::string d = describe(model);
      if (d != last)
        std::printf("%s.%s  %-36s  ->  %s\n", m[3].str().c_str(), m[4].str().c_str(), "(F8 fault map)", d.c_str());
      last = d;
      continue;
    }
    if (b[0] != 0xF7)
      continue;
    F7Flags f;
    if (!PanelDecoder::decode(b.data(), static_cast<int>(b.size()), f))
      continue;
    dec.on_f7(f, now);
    dec.tick(now);
    const std::string lcd = f.line1 + " / " + f.line2;
    const std::string d = describe(model);
    if (d != last || lcd != last_lcd) {
      std::printf("%s.%s  %-36s beeps %u%s  ->  %s\n", m[3].str().c_str(), m[4].str().c_str(), lcd.c_str(), f.beeps,
                  f.night ? " night" : "", d.c_str());
      last = d;
      last_lcd = lcd;
    }
  }
  std::printf("zones in the model at the end:");
  for (const auto &z : model.zones)
    std::printf(" %u", z.number);
  std::printf("\n");
  return 0;
}
