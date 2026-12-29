// Desktop test for components/vista_ts_ha/ha_state: Home Assistant states to tiles, tile commands
// to Home Assistant actions.

#include <cstdio>

#include "esphome/components/vista_ts_ha/ha_state.h"

using namespace esphome::vista_ts_ha;
using esphome::vista_ts_ui::HaHvac;

static int failures = 0;
#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      std::printf("  FAIL line %d: %s\n", __LINE__, #cond); \
      failures++; \
    } \
  } while (0)

static HaEntity make(const char *id, HaKind kind) {
  HaEntity e;
  e.id = id;
  e.kind = kind;
  return e;
}

static std::string data(const Action &a, const char *key) {
  for (auto &kv : a.data)
    if (kv.first == key)
      return kv.second;
  return "?";
}

static void t_client_name() {
  CHECK(is_home_assistant("Home Assistant 2026.12.1"));
  CHECK(!is_home_assistant("ESPHome Logs 2026.12.3"));
  CHECK(!is_home_assistant("aioesphomeapi"));
  CHECK(!is_home_assistant(""));
}

static void t_light() {
  HaEntity e = make("light.kitchen", HaKind::LIGHT);
  CHECK(!e.available);
  CHECK(apply(e, "", "on"));
  CHECK(e.available && e.on);
  CHECK(!e.dimmable);  // until Home Assistant says it can be dimmed
  CHECK(!apply(e, "supported_color_modes", "[<ColorMode.ONOFF: 'onoff'>]") && !e.dimmable);
  CHECK(!apply(e, "supported_color_modes", "['onoff']") && !e.dimmable);
  CHECK(!apply(e, "supported_color_modes", "None") && !e.dimmable);
  CHECK(apply(e, "supported_color_modes", "['color_temp', 'hs']") && e.dimmable);
  CHECK(!apply(e, "supported_color_modes", "[<ColorMode.BRIGHTNESS: 'brightness'>]") && e.dimmable);
  CHECK(!apply(e, "supported_color_modes", "['hs']") && e.dimmable);
  CHECK(apply(e, "brightness", "128"));
  CHECK(e.level == 50);
  CHECK(!apply(e, "brightness", "128"));  // unchanged
  CHECK(apply(e, "", "off"));
  CHECK(!e.on && e.level == 0);
  CHECK(!apply(e, "brightness", "None"));
  CHECK(apply(e, "", "unavailable"));
  CHECK(!e.available);

  Action a;
  CHECK(action_for(e, HaCommand::SET_LEVEL, 40, a));
  CHECK(a.service == "light.turn_on" && data(a, "entity_id") == "light.kitchen" && data(a, "brightness_pct") == "40");
  CHECK(action_for(e, HaCommand::SET_LEVEL, 0, a) && a.service == "light.turn_off");
  CHECK(action_for(e, HaCommand::TOGGLE, 0, a) && a.service == "light.toggle");
  e.on = false;
  optimistic(e, HaCommand::TOGGLE, 0);
  CHECK(e.on && e.level == 100);
}

static void t_unconfirmed() {
  HaEntity e = make("light.office", HaKind::LIGHT);
  apply(e, "", "off");
  Unconfirmed u;
  auto press = [&](HaCommand c, int v, uint32_t now) {
    HaEntity before = e;
    optimistic(e, c, v);
    u.sent(before, e, now);
  };
  // No report: shown on, then taken back with a notice, which goes after a while.
  press(HaCommand::TOGGLE, 0, 1000);
  CHECK(e.on && !u.tick(e, 5900) && e.on);
  CHECK(u.tick(e, 6100) && !e.on && e.level == 0 && e.no_response);
  CHECK(!u.tick(e, 15000) && e.no_response);
  CHECK(u.tick(e, 16200) && !e.no_response);
  // Reported in time: stays.
  press(HaCommand::TOGGLE, 0, 20000);
  CHECK(!u.heard(e, ""));
  apply(e, "", "on");
  CHECK(!u.tick(e, 40000) && e.on && !e.no_response);
  // A late report still wins and clears the notice.
  press(HaCommand::TOGGLE, 0, 50000);
  CHECK(u.tick(e, 56000) && e.on && e.no_response);
  CHECK(u.heard(e, ""));
  apply(e, "", "off");
  CHECK(!e.on && !e.no_response && !u.tick(e, 90000));
  // Two presses, neither reported: back to the last state reported, not the one in between.
  press(HaCommand::SET_LEVEL, 40, 100000);
  press(HaCommand::SET_LEVEL, 80, 102000);
  CHECK(!u.tick(e, 106000) && e.level == 80);
  CHECK(u.tick(e, 107100) && !e.on && e.level == 0);
  // The same brightness again: nothing would be reported, so nothing is waited for.
  apply(e, "", "on");
  apply(e, "brightness", "102");
  press(HaCommand::SET_LEVEL, 40, 200000);
  CHECK(!u.tick(e, 210000) && e.level == 40 && !e.no_response);
  // A thermostat's indoor temperature isn't an answer.
  HaEntity c = make("climate.house", HaKind::CLIMATE);
  apply(c, "", "heat");
  apply(c, "temperature", "68");
  Unconfirmed uc;
  HaEntity before = c;
  optimistic(c, HaCommand::SET_TARGET, 70);
  uc.sent(before, c, 0);
  uc.heard(c, "current_temperature");
  CHECK(uc.tick(c, 6000) && c.target == 68);
}

static void t_switch_and_input_boolean() {
  HaEntity e = make("input_boolean.guest_mode", HaKind::SWITCH);
  apply(e, "", "on");
  CHECK(e.on);
  Action a;
  CHECK(action_for(e, HaCommand::TOGGLE, 0, a) && a.service == "input_boolean.toggle");
}

static void t_lock() {
  HaEntity e = make("lock.front_door", HaKind::LOCK);
  apply(e, "", "unlocked");
  CHECK(e.available && !e.on);
  apply(e, "", "locked");
  CHECK(e.on);
  apply(e, "", "jammed");
  CHECK(!e.on);
  Action a;
  CHECK(action_for(e, HaCommand::UNLOCK, 0, a) && a.service == "lock.unlock");
  CHECK(action_for(e, HaCommand::LOCK, 0, a) && a.service == "lock.lock");
  // Not shown as locked until the lock reports it.
  optimistic(e, HaCommand::LOCK, 0);
  CHECK(!e.on);
  CHECK(!action_for(e, HaCommand::OPEN, 0, a));
}

static void t_cover() {
  HaEntity e = make("cover.garage", HaKind::COVER);
  apply(e, "", "closed");
  CHECK(!e.on);
  apply(e, "", "opening");
  CHECK(e.on);
  apply(e, "current_position", "37");
  CHECK(e.level == 37);
  Action a;
  CHECK(action_for(e, HaCommand::CLOSE, 0, a) && a.service == "cover.close_cover");
  CHECK(action_for(e, HaCommand::SET_LEVEL, 120, a) && data(a, "position") == "100");
  optimistic(e, HaCommand::TOGGLE, 0);
  CHECK(e.on);  // a garage door changes on screen only when Home Assistant says so
}

static void t_climate() {
  HaEntity e = make("climate.house", HaKind::CLIMATE);
  apply(e, "", "heat");
  apply(e, "temperature", "68.5");
  apply(e, "current_temperature", "66.2");
  CHECK(e.hvac == HaHvac::HEAT && e.target == 69 && e.current == 66);
  apply(e, "", "heat_cool");
  CHECK(e.hvac == HaHvac::OFF && e.on);
  Action a;
  CHECK(action_for(e, HaCommand::SET_MODE, 2, a) && a.service == "climate.set_hvac_mode" &&
        data(a, "hvac_mode") == "cool");
  CHECK(action_for(e, HaCommand::SET_TARGET, 71, a) && data(a, "temperature") == "71");
  CHECK(!action_for(e, HaCommand::TOGGLE, 0, a));
}

static void t_sensor() {
  HaEntity e = make("sensor.outside", HaKind::SENSOR);
  apply(e, "", "41.237");
  CHECK(e.text == "41.2");
  apply(e, "unit_of_measurement", "°F");
  CHECK(e.text == "41.2 °F");
  apply(e, "", "40");
  CHECK(e.text == "40 °F");
  HaEntity b = make("binary_sensor.mailbox", HaKind::SENSOR);
  apply(b, "", "on");
  CHECK(b.text == "On");
  Action a;
  CHECK(!action_for(b, HaCommand::TOGGLE, 0, a));
}

static void t_scene_and_script() {
  HaEntity s = make("scene.good_night", HaKind::SCENE);
  time_t run = 0;
  CHECK(apply(s, "", "unknown", &run));
  CHECK(s.available && run == 0);  // never run, still runnable
  CHECK(apply(s, "", "2026-12-13T12:02:00.123456+00:00", &run));
  CHECK(run == 1797163320);
  Action a;
  CHECK(action_for(s, HaCommand::RUN, 0, a) && a.service == "scene.turn_on");
  HaEntity sc = make("script.leaving", HaKind::SCENE);
  CHECK(action_for(sc, HaCommand::RUN, 0, a) && a.service == "script.turn_on");
}

static void t_iso() {
  time_t t = 0;
  CHECK(parse_iso("1970-01-01T00:00:00+00:00", t) && t == 0);
  CHECK(parse_iso("2026-12-13T07:02:00-05:00", t) && t == 1797163320);
  CHECK(parse_iso("2026-12-13T12:02:00Z", t) && t == 1797163320);
  CHECK(!parse_iso("on", t));
}

int main() {
  struct {
    const char *name;
    void (*fn)();
  } tests[] = {
      {"client name", t_client_name},
      {"light", t_light},
      {"unconfirmed presses", t_unconfirmed},
      {"switch, input_boolean", t_switch_and_input_boolean},
      {"lock", t_lock},
      {"cover", t_cover},
      {"climate", t_climate},
      {"sensor", t_sensor},
      {"scene, script", t_scene_and_script},
      {"timestamps", t_iso},
  };
  for (auto &t : tests) {
    int before = failures;
    t.fn();
    std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", t.name);
  }
  std::printf(failures ? "%d check(s) failed\n" : "all passed\n", failures);
  return failures ? 1 : 0;
}
