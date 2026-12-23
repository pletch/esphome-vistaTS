// The status LED's color for each state of the model.
#include <cstdio>

#include "esphome/components/vista_ts_ui/status_led.h"

using namespace esphome::vista_ts_ui;

static int failures = 0;
#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      std::printf("  FAIL line %d: %s\n", __LINE__, #cond); \
      failures++; \
    } \
  } while (0)

static const StatusLed OFF{false, false}, GREEN{true, false}, RED{false, true};

static AlarmModel model() {
  AlarmModel m;
  m.panel_connected = true;
  m.partitions.resize(2);
  m.partitions[0].number = 1;
  m.partitions[1].number = 2;
  return m;
}

int main() {
  AlarmModel m = model();
  CHECK(status_led(m, 1) == GREEN);
  m.partitions[0].ready = false;  // a zone open
  CHECK(status_led(m, 1) == OFF);
  m.partitions[0].ready = true;

  m.panel_connected = false;
  CHECK(status_led(m, 1) == OFF);
  m.panel_connected = true;
  CHECK(status_led(m, 7) == OFF);  // no such partition

  for (auto s : {PartitionState::EXIT_DELAY, PartitionState::ARMED, PartitionState::ENTRY_DELAY,
                 PartitionState::ALARM}) {
    m.partitions[0].state = s;
    CHECK(status_led(m, 1) == RED);
  }
  m.partitions[0].state = PartitionState::DISARMED;

  // Troubles and alarm memory don't change it: green is ready, nothing else.
  m.low_battery = true;
  m.partitions[0].memory_zone = 3;
  CHECK(status_led(m, 1) == GREEN);

  // Each partition by itself.
  m = model();
  m.partitions[1].ready = false;
  CHECK(status_led(m, 1) == GREEN);
  CHECK(status_led(m, 2) == OFF);

  // The footer's trouble count, now shared.
  Zone z;
  z.number = 5;
  z.partition = 2;
  z.state = ZoneState::TROUBLE;
  m.zones.push_back(z);
  m.ac_power = false;
  CHECK(trouble_count(m, 1) == 1);
  CHECK(trouble_count(m, 2) == 2);

  if (failures == 0)
    std::printf("all passed\n");
  return failures == 0 ? 0 : 1;
}
