#pragma once

// The Home Assistant side of the touchscreen: only the entities listed under `home_assistant:` in
// the YAML. The screen never asks Home Assistant for everything it has. A backend (the simulator
// now, the device's API link in Phase 7) keeps their states and carries out commands.
//
// Nothing here is needed for the alarm: with no Home Assistant the alarm pages work as usual and
// these tiles say "Unavailable".

#include <cstdint>
#include <string>
#include <vector>

namespace esphome {
namespace vista_ts_ui {

enum class HaKind : uint8_t { LIGHT, SWITCH, FAN, LOCK, COVER, CLIMATE, SENSOR, SCENE };
enum class HaCommand : uint8_t { TOGGLE, SET_LEVEL, LOCK, UNLOCK, OPEN, CLOSE, SET_MODE, SET_TARGET, RUN };
// Climate modes the tile offers.
enum class HaHvac : uint8_t { OFF, HEAT, COOL };

struct HaEntity {
  // From the YAML.
  std::string id;    // "light.kitchen"
  std::string name;  // "Kitchen lights"
  std::string area;  // "Kitchen": the Devices page groups and filters by it
  HaKind kind{HaKind::SWITCH};
  uint32_t icon{0};  // Material Design Icons codepoint; 0 = the kind's usual icon
  std::string note;  // scenes: what it does, "Lights off, doors locked"
  int8_t arm{-1};    // scenes: ArmMode to arm first, -1 = doesn't arm

  // State, from Home Assistant.
  bool available{false};
  bool no_response{false};  // the last press got no answer; its change was taken back
  bool on{false};    // light, switch, fan on; lock locked; cover open
  bool dimmable{false};  // light: can be dimmed; on/off only until Home Assistant says so
  uint8_t level{0};  // light brightness %, cover position %
  HaHvac hvac{HaHvac::OFF};
  int16_t target{70};    // climate set point
  int16_t current{68};   // climate indoor temperature
  std::string text;      // sensor state as shown, "41 °F · 62 %"
  std::string last_run;  // scene: "7:02 AM", empty = not today
};

struct HaCamera {
  std::string id;                     // "camera.front_door"
  std::string name;                   // "Front door"
  std::string tag;                    // "Doorbell"
  std::string about;                  // a sentence for the camera's page
  std::vector<std::string> controls;  // entity ids shown beside the picture
  // State.
  std::string updated;  // "9:38:12 PM", time of the last picture
  std::string motion;   // "Person · 9:36 PM", empty = none lately
};

class HaBackend {
 public:
  virtual ~HaBackend() = default;
  // Called by vista_ts_ui at setup, once per entity in the YAML.
  virtual void add_entity(const HaEntity &e) = 0;
  virtual void add_camera(const HaCamera &c) = 0;
  virtual const std::vector<HaEntity> &entities() const = 0;
  virtual const std::vector<HaCamera> &cameras() const = 0;
  virtual bool ha_connected() const = 0;
  // Bumped on every state change worth redrawing tiles for (not camera picture times).
  virtual uint32_t ha_version() const = 0;
  virtual void command(const std::string &entity, HaCommand cmd, int value = 0) = 0;

  const HaEntity *entity(const std::string &id) const {
    for (auto &e : this->entities())
      if (e.id == id)
        return &e;
    return nullptr;
  }
};

}  // namespace vista_ts_ui
}  // namespace esphome
