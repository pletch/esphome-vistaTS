// The annunciator: which sound the model calls for, and that the samples follow the pattern.
#include <cmath>
#include <cstdio>
#include <vector>

#include "esphome/components/vista_ts_ui/annunciator.h"

using namespace esphome::vista_ts_ui;
using Pattern = Annunciator::Pattern;

static int failures = 0;
#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      std::printf("  FAIL line %d: %s\n", __LINE__, #cond); \
      failures++; \
    } \
  } while (0)

static AlarmModel one_partition() {
  AlarmModel m;
  m.partitions.resize(1);
  m.partitions[0].number = 1;
  return m;
}

// RMS level of the next ms of output.
static double level(Annunciator &a, uint32_t ms) {
  std::vector<int16_t> buf(Annunciator::RATE * ms / 1000);
  a.fill(buf.data(), buf.size());
  double sum = 0;
  for (int16_t s : buf)
    sum += static_cast<double>(s) * s;
  return std::sqrt(sum / buf.size()) / 32767.0;
}

static void t_alarms() {
  Annunciator a;
  Annunciator::Prefs prefs;
  AlarmModel m = one_partition();
  Partition &p = m.partitions[0];
  a.update(m, prefs, 0);
  CHECK(a.pattern() == Pattern::NONE && !a.active());

  p.state = PartitionState::ALARM;
  p.alarm_kind = AlarmKind::BURGLARY;
  a.update(m, prefs, 10);
  CHECK(a.pattern() == Pattern::BURGLARY);
  CHECK(level(a, 200) > 0.2);  // the alarm's own level, whatever the volume

  // Fire: temporal-3, quiet once silenced (the panel's Silence or code + Off).
  p.alarm_kind = AlarmKind::FIRE;
  a.update(m, prefs, 20);
  CHECK(a.pattern() == Pattern::FIRE);
  CHECK(level(a, 400) > 0.2);   // first 0.5 s tone
  level(a, 150);                // to 0.55 s
  CHECK(level(a, 400) < 0.01);  // the gap
  p.silenced = true;
  a.update(m, prefs, 30);
  CHECK(a.pattern() == Pattern::NONE);

  // CO: temporal-4.
  p.silenced = false;
  p.alarm_kind = AlarmKind::CO;
  a.update(m, prefs, 40);
  CHECK(a.pattern() == Pattern::CO);

  // Panic stays silent at the screen.
  p.alarm_kind = AlarmKind::PANIC;
  a.update(m, prefs, 50);
  CHECK(a.pattern() == Pattern::NONE);
}

static void t_delay_beeps() {
  Annunciator a;
  Annunciator::Prefs prefs;
  AlarmModel m = one_partition();
  Partition &p = m.partitions[0];
  p.state = PartitionState::EXIT_DELAY;
  p.beep = 5;  // as the captured Away exit delay sends it
  a.update(m, prefs, 0);
  CHECK(a.pattern() == Pattern::SLOW);
  p.beep = 4;  // the last 10 s
  a.update(m, prefs, 10);
  CHECK(a.pattern() == Pattern::FAST);
  prefs.delay_beeps = false;  // Settings > Sounds
  a.update(m, prefs, 20);
  CHECK(a.pattern() == Pattern::NONE);
  // An alarm outranks the delay beeps.
  prefs.delay_beeps = true;
  p.state = PartitionState::ALARM;
  p.alarm_kind = AlarmKind::FIRE;
  a.update(m, prefs, 30);
  CHECK(a.pattern() == Pattern::FIRE);
}

static void t_one_shots_and_volume() {
  Annunciator a;
  Annunciator::Prefs prefs;
  AlarmModel m = one_partition();
  Partition &p = m.partitions[0];
  // Counters already non-zero at start: nothing replays.
  p.beep_shot = 3;
  p.beep_frames = 7;
  a.update(m, prefs, 0);
  CHECK(!a.active());
  // A frame with code 3 (arming accepted): three beeps, then quiet.
  p.beep_frames++;
  a.update(m, prefs, 10);
  CHECK(a.active());
  const double medium = level(a, 100);
  CHECK(medium > 0.05);
  level(a, 700);
  CHECK(!a.active());
  // Volume scales beeps.
  prefs.volume = 0;
  p.beep_shot = 1;
  p.beep_frames++;
  a.update(m, prefs, 20);
  CHECK(level(a, 100) < medium * 0.6);
  // Key clicks follow the setting.
  level(a, 400);
  prefs.key_beeps = false;
  a.update(m, prefs, 30);
  a.key();
  CHECK(!a.active());
  prefs.key_beeps = true;
  a.update(m, prefs, 40);
  a.key();
  CHECK(a.active());
}

static void t_test_sounds() {
  Annunciator a;
  Annunciator::Prefs prefs;
  AlarmModel m = one_partition();
  a.update(m, prefs, 0);
  a.test(Annunciator::Test::ALARM, 100);
  a.update(m, prefs, 200);
  CHECK(a.pattern() == Pattern::BURGLARY);
  a.update(m, prefs, 2200);  // 2 s later it stops, and goes quiet
  CHECK(a.pattern() == Pattern::NONE);
  CHECK(!a.active());
  CHECK(level(a, 100) == 0.0);
  // A real alarm takes over from a test.
  a.test(Annunciator::Test::ENTRY, 3000);
  m.partitions[0].state = PartitionState::ALARM;
  m.partitions[0].alarm_kind = AlarmKind::FIRE;
  a.update(m, prefs, 3100);
  CHECK(a.pattern() == Pattern::FIRE);
}

int main() {
  struct {
    const char *name;
    void (*fn)();
  } tests[] = {
      {"alarms", t_alarms},
      {"delay beeps", t_delay_beeps},
      {"one-shots and volume", t_one_shots_and_volume},
      {"test sounds", t_test_sounds},
  };
  for (auto &t : tests) {
    int before = failures;
    t.fn();
    std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", t.name);
  }
  std::printf(failures ? "%d check(s) failed\n" : "all passed\n", failures);
  return failures ? 1 : 0;
}
