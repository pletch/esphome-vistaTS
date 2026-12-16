#pragma once
// The screen's sounds, as a keypad makes them, worked out from the model and synthesized as 16 kHz,
// 16-bit mono samples. No ESPHome or LVGL here, so the desktop tests build it.
//
// What the panel asks of its keypads (F7 beep code, Dec 2026 capture): 1, 2, 3 = that many beeps
// (disarm, test mode, arming accepted); 5 = slow beeps through the exit and entry delays; 4 = fast
// beeps in their last seconds. Alarms come with code 0: keypads sound them from the alarm state,
// so this does too, and stops when the panel silences or clears them.
//   - Burglary: a loud warble while the alarm sounds.
//   - Fire: the temporal-3 pattern; CO: temporal-4. Both stop once silenced.
//   - Panic: silent here. A silent panic must stay silent at the keypad, and an audible one sounds
//     on the panel's own siren.
// The volume setting covers beeps and key clicks; alarm tones play at a fixed level.

#include <cstddef>
#include <cstdint>

#include "alarm_model.h"

namespace esphome::vista_ts_ui {

class Annunciator {
 public:
  static constexpr uint32_t RATE = 16000;

  // What plays continuously, highest priority first.
  enum class Pattern : uint8_t { NONE, BURGLARY, FIRE, CO, FAST, SLOW };
  // Sounds Tools > Sound test can play.
  enum class Test : uint8_t { KEY, CHIME, ENTRY, ALARM };

  struct Prefs {
    uint8_t volume{1};  // 0 low, 1 medium, 2 high
    bool key_beeps{true};
    bool delay_beeps{true};
  };

  // Looks at every partition, once per loop.
  void update(const AlarmModel &m, const Prefs &prefs, uint32_t now_ms);
  // A tap on the screen.
  void key();
  // Plays a test sound for about 2 s (the alarm at its own level).
  void test(Test t, uint32_t now_ms);

  // Anything to play now (a pattern, a one-shot or a test).
  bool active() const;
  Pattern pattern() const { return this->pattern_; }
  // Writes n samples. Silence where nothing is due; the patterns keep time across calls.
  void fill(int16_t *out, size_t n);

  static const char *pattern_name(Pattern p);

  struct Step {
    uint16_t hz;  // 0 = silence
    uint16_t ms;
  };

 private:
  struct Seq {
    const Step *steps{nullptr};
    uint8_t count{0};
    bool loop{false};
    uint8_t step{0};
    uint32_t pos{0};  // samples into the step
    float amp{0};
    bool done() const { return this->steps == nullptr || (!this->loop && this->step >= this->count); }
  };

  static void start_(Seq &s, const Step *steps, uint8_t count, bool loop, float amp);
  // Samples of s added into out (s advances).
  void mix_(Seq &s, int32_t *acc, size_t n, float &phase);
  float level_() const;

  Prefs prefs_{};
  Pattern pattern_{Pattern::NONE};
  Seq cont_{};     // the continuous pattern
  Seq oneshot_{};  // beeps, key clicks and test sounds, played over it
  float cont_phase_{0}, shot_phase_{0};
  uint32_t test_until_ms_{0};
  Pattern test_pattern_{Pattern::NONE};
  // Beep codes 1-3 already played, per partition.
  uint16_t beeps_seen_[8]{};
  bool first_update_{true};
};

}  // namespace esphome::vista_ts_ui
