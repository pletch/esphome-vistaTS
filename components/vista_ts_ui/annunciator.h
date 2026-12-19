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
// The volume setting covers beeps, key clicks and speech; alarm tones play at a fixed level.
//
// Speech (Settings > Sounds > Spoken announcements): a fixed list of recorded phrases (ui/voice,
// made by tools/make_voice.py), never zone names. The arm phrase plays as arming is accepted and
// again when the exit delay runs out, as the 6270 does. A phrase pauses the delay beeps while it plays,
// and waits for the panel's 1-3 beeps and a short pause after them.
// In an alarm it waits for the end of a tone cycle, pauses the tone, and repeats every 8 s or so;
// the tone never stops for long. Silencing or clearing the alarm cuts it off. A panic is never
// announced, for the same reason it isn't sounded.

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
  // The recorded phrases, in the order of ui/voice's numbered files (tools/make_voice.py PHRASES).
  enum class Phrase : uint8_t {
    ARMED_AWAY,
    ARMED_STAY,
    ARMED_NIGHT,
    ARMED_INSTANT,
    ARMED_MAX,
    EXIT_NOW,
    DISARMED,
    READY,
    NOT_READY,
    ENTRY,
    FIRE,
    CO,
    BURGLARY,
    PANIC,
    CANCELLED,
    SILENCED,
    COUNT
  };

  struct Prefs {
    uint8_t volume{1};  // 0 low, 1 medium, 2 high
    bool key_beeps{true};
    bool delay_beeps{true};
    bool voice{true};
  };

  // A phrase's samples: 16 kHz, 16-bit little-endian mono, kept where they are (flash).
  void set_clip(Phrase p, const uint8_t *pcm, size_t bytes);
  // Speak a phrase now (ahead of anything queued). Silent if its clip isn't loaded.
  void say(Phrase p);
  // The latest phrase started, and a count that changes with each one (for the log).
  Phrase last_said() const { return this->last_said_; }
  uint32_t said_count() const { return this->said_count_; }
  static const char *phrase_name(Phrase p);

  // Looks at every partition, once per loop.
  void update(const AlarmModel &m, const Prefs &prefs, uint32_t now_ms);
  // A tap on the screen.
  // False if no click (key beeps off, an alarm sounding, or a sound already in the one-shot slot).
  bool key();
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
  void queue_(Phrase p);
  bool alarm_pattern_() const {
    return this->pattern_ == Pattern::BURGLARY || this->pattern_ == Pattern::FIRE || this->pattern_ == Pattern::CO;
  }
  bool voice_playing_() const { return this->voice_pcm_ != nullptr; }
  // Starts the next queued phrase if it may start now.
  void next_phrase_();
  void stop_voice_();

  struct Clip {
    const uint8_t *pcm{nullptr};
    size_t samples{0};
  };
  Clip clips_[static_cast<size_t>(Phrase::COUNT)]{};
  Phrase queue_buf_[4]{};
  uint8_t queued_{0};
  const uint8_t *voice_pcm_{nullptr};
  size_t voice_len_{0}, voice_pos_{0};
  float voice_gain_{1};
  Phrase last_said_{Phrase::DISARMED};
  uint32_t said_count_{0};
  // The alarm's phrase, repeated while it sounds.
  bool alarm_say_{false};
  bool hold_at_wrap_{false}, at_wrap_{false};  // the alarm tone pauses at its cycle's end
  Phrase alarm_phrase_{Phrase::BURGLARY};
  uint32_t alarm_said_ms_{0};
  // Each partition as last seen, to speak on changes.
  PartitionState prev_state_[8]{};
  bool prev_silenced_[8]{};
  uint32_t prev_cancels_[8]{};

  Prefs prefs_{};
  Pattern pattern_{Pattern::NONE};
  Seq cont_{};     // the continuous pattern
  Seq oneshot_{};  // beeps, key clicks and test sounds, played over it
  float cont_phase_{0}, shot_phase_{0};
  uint32_t test_until_ms_{0};
  Pattern test_pattern_{Pattern::NONE};
  size_t beep_gap_{0};  // samples of pause still due between the panel's beeps and a phrase
  // Beep codes 1-3 already played, per partition.
  uint16_t beeps_seen_[8]{};
  bool first_update_{true};
};

}  // namespace esphome::vista_ts_ui
