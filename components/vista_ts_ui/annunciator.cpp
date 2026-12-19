#include "annunciator.h"

#include <cmath>

namespace esphome::vista_ts_ui {

namespace {

constexpr uint16_t BEEP_HZ = 2000;  // near a keypad sounder's pitch, and clear on a small speaker
constexpr uint16_t ALARM_HZ = 2400;
// Alarms are fixed and loud, to wake people (Tim, Dec 2026): just short of clipping. The rattle
// first blamed on level was debris on a speaker magnet. The power drawn at this level is still to
// be measured against the budget (PLAN.md).
constexpr float ALARM_LEVEL = 0.9f;
constexpr float LEVELS[3] = {0.12f, 0.3f, 0.55f};
// Speech by volume; alarm phrases always at full level. The clips peak at -1 dBFS.
constexpr float VOICE_GAIN[3] = {0.35f, 0.65f, 1.0f};
constexpr uint32_t ALARM_SAY_EVERY_MS = 8000;
// From the panel's last beep (and its 120 ms tail) to a phrase.
constexpr uint32_t BEEP_TO_VOICE_MS = 400;
constexpr uint32_t FADE = Annunciator::RATE / 400;  // 2.5 ms in and out, so tones don't click
constexpr float TWO_PI = 6.283185307f;

using Step = Annunciator::Step;
// Burglary: a two-tone warble.
const Step WARBLE[] = {{1600, 250}, {2300, 250}};
// Fire, temporal-3: three 0.5 s tones 0.5 s apart, then 1.5 s off.
const Step TEMPORAL3[] = {{ALARM_HZ, 500}, {0, 500}, {ALARM_HZ, 500}, {0, 500}, {ALARM_HZ, 500}, {0, 1500}};
// CO, temporal-4: four 0.1 s tones 0.1 s apart, then 5 s off.
const Step TEMPORAL4[] = {{ALARM_HZ, 100}, {0, 100}, {ALARM_HZ, 100}, {0, 100},
                          {ALARM_HZ, 100}, {0, 100}, {ALARM_HZ, 100}, {0, 5100}};
// Exit and entry delays.
const Step SLOW[] = {{BEEP_HZ, 150}, {0, 850}};
const Step FAST[] = {{BEEP_HZ, 100}, {0, 150}};
// One-shots.
const Step BEEPS3[] = {{BEEP_HZ, 120}, {0, 120}, {BEEP_HZ, 120}, {0, 120}, {BEEP_HZ, 120}, {0, 120}};
const Step KEY[] = {{BEEP_HZ, 30}};

}  // namespace

const char *Annunciator::phrase_name(Phrase p) {
  static const char *const NAMES[] = {
      "Armed away",      "Armed stay",   "Armed night",     "Armed instant",    "Armed max", "Exit now",
      "System disarmed", "Ready to arm", "Not ready",       "Entry delay",      "Fire",      "Carbon monoxide",
      "Burglary alarm",  "Panic alarm",  "Alarm cancelled", "Sounders silenced"};
  const size_t i = static_cast<size_t>(p);
  return i < sizeof(NAMES) / sizeof(NAMES[0]) ? NAMES[i] : "?";
}

void Annunciator::set_clip(Phrase p, const uint8_t *pcm, size_t bytes) {
  const size_t i = static_cast<size_t>(p);
  if (i < static_cast<size_t>(Phrase::COUNT))
    this->clips_[i] = Clip{pcm, bytes / 2};
}

static bool is_alarm_phrase(Annunciator::Phrase p) {
  return p == Annunciator::Phrase::FIRE || p == Annunciator::Phrase::CO || p == Annunciator::Phrase::BURGLARY;
}

void Annunciator::queue_(Phrase p) {
  if (!this->prefs_.voice)
    return;
  if (this->queued_ < sizeof(this->queue_buf_) / sizeof(this->queue_buf_[0]))
    this->queue_buf_[this->queued_++] = p;
}

void Annunciator::say(Phrase p) {
  this->stop_voice_();
  this->queued_ = 0;
  this->queue_buf_[this->queued_++] = p;
  this->next_phrase_();
}

void Annunciator::stop_voice_() {
  this->voice_pcm_ = nullptr;
  this->voice_pos_ = this->voice_len_ = 0;
  this->hold_at_wrap_ = this->at_wrap_ = false;
}

void Annunciator::next_phrase_() {
  while (!this->voice_playing_() && this->queued_ > 0) {
    const Phrase p = this->queue_buf_[0];
    // An alarm phrase waits for the end of a tone cycle (fill() sets at_wrap_ there).
    if (is_alarm_phrase(p) && this->alarm_pattern_() && !this->at_wrap_) {
      this->hold_at_wrap_ = true;
      return;
    }
    // The panel's beeps finish first, then a short pause, as on the 6270 (Tim, Dec 2026). Not while an
    // alarm sounds, nor without a clip: the simulator plays nothing, so nothing would end the wait.
    if (this->beep_gap_ > 0 && !this->alarm_pattern_() && this->clips_[static_cast<size_t>(p)].pcm != nullptr)
      return;
    for (uint8_t k = 1; k < this->queued_; k++)
      this->queue_buf_[k - 1] = this->queue_buf_[k];
    this->queued_--;
    this->hold_at_wrap_ = this->at_wrap_ = false;
    this->last_said_ = p;
    this->said_count_++;
    const Clip &c = this->clips_[static_cast<size_t>(p)];
    if (c.pcm == nullptr || c.samples == 0)
      continue;  // not loaded (the simulator): logged as said, nothing plays
    this->voice_pcm_ = c.pcm;
    this->voice_len_ = c.samples;
    this->voice_pos_ = 0;
    const uint8_t v = this->prefs_.volume > 2 ? 2 : this->prefs_.volume;
    this->voice_gain_ = this->alarm_pattern_() ? 1.0f : VOICE_GAIN[v];
  }
}

const char *Annunciator::pattern_name(Pattern p) {
  switch (p) {
    case Pattern::BURGLARY:
      return "burglary alarm";
    case Pattern::FIRE:
      return "fire alarm (temporal-3)";
    case Pattern::CO:
      return "CO alarm (temporal-4)";
    case Pattern::FAST:
      return "fast delay beeps";
    case Pattern::SLOW:
      return "slow delay beeps";
    case Pattern::NONE:
    default:
      return "quiet";
  }
}

void Annunciator::start_(Seq &s, const Step *steps, uint8_t count, bool loop, float amp) {
  s.steps = steps;
  s.count = count;
  s.loop = loop;
  s.step = 0;
  s.pos = 0;
  s.amp = amp;
}

#define STEPS(table) table, static_cast<uint8_t>(sizeof(table) / sizeof(table[0]))

float Annunciator::level_() const { return LEVELS[this->prefs_.volume > 2 ? 2 : this->prefs_.volume]; }

void Annunciator::update(const AlarmModel &m, const Prefs &prefs, uint32_t now_ms) {
  this->prefs_ = prefs;

  // The highest-priority continuous sound any partition calls for.
  Pattern want = Pattern::NONE;
  auto rank = [](Pattern p) { return p == Pattern::NONE ? 99 : static_cast<int>(p); };
  for (size_t i = 0; i < m.partitions.size(); i++) {
    const Partition &p = m.partitions[i];
    Pattern here = Pattern::NONE;
    if (p.state == PartitionState::ALARM && !p.silenced) {
      if (p.alarm_kind == AlarmKind::BURGLARY)
        here = Pattern::BURGLARY;
      else if (p.alarm_kind == AlarmKind::FIRE)
        here = Pattern::FIRE;
      else if (p.alarm_kind == AlarmKind::CO)
        here = Pattern::CO;
      // PANIC: silent here (see the header).
    }
    if (here == Pattern::NONE && prefs.delay_beeps) {
      if (p.beep == 4)
        here = Pattern::FAST;
      else if (p.beep == 5)
        here = Pattern::SLOW;
    }
    if (rank(here) < rank(want))
      want = here;

    // Beep codes 1-3: once per frame that carries one. Not on the first look, which would replay
    // whatever the counters held before.
    if (i < sizeof(this->beeps_seen_) / sizeof(this->beeps_seen_[0])) {
      if (!this->first_update_ && p.beep_frames != this->beeps_seen_[i] && p.beep_shot >= 1 && p.beep_shot <= 3) {
        start_(this->oneshot_, BEEPS3, static_cast<uint8_t>(p.beep_shot * 2), false, this->level_());
        this->beep_gap_ = RATE * BEEP_TO_VOICE_MS / 1000;
      }
      this->beeps_seen_[i] = p.beep_frames;

      // Speech on changes (not on the first look: the screen may restart mid-anything).
      const PartitionState was = this->prev_state_[i];
      if (!this->first_update_) {
        const bool arming_now = p.state == PartitionState::EXIT_DELAY || p.state == PartitionState::ARMED;
        const bool armed_before = was == PartitionState::EXIT_DELAY || was == PartitionState::ARMED ||
                                  was == PartitionState::ENTRY_DELAY || was == PartitionState::ALARM;
        const Phrase armed = p.mode == ArmMode::AWAY    ? (p.instant ? Phrase::ARMED_MAX : Phrase::ARMED_AWAY)
                             : p.mode == ArmMode::NIGHT ? Phrase::ARMED_NIGHT
                             : p.instant                ? Phrase::ARMED_INSTANT
                                                        : Phrase::ARMED_STAY;
        if (arming_now && !armed_before) {
          this->queue_(armed);
          if (p.mode == ArmMode::AWAY && p.state == PartitionState::EXIT_DELAY)
            this->queue_(Phrase::EXIT_NOW);
        }
        // Once more when the exit delay runs out, as the 6270 does.
        if (was == PartitionState::EXIT_DELAY && p.state == PartitionState::ARMED)
          this->queue_(armed);
        if (p.cancels != this->prev_cancels_[i])
          this->queue_(Phrase::CANCELLED);
        else if (p.state == PartitionState::DISARMED && armed_before)
          this->queue_(Phrase::DISARMED);
        if (p.state == PartitionState::ENTRY_DELAY && was != PartitionState::ENTRY_DELAY)
          this->queue_(Phrase::ENTRY);
        if (p.state == PartitionState::ALARM && p.silenced && !this->prev_silenced_[i] &&
            (p.alarm_kind == AlarmKind::FIRE || p.alarm_kind == AlarmKind::CO))
          this->queue_(Phrase::SILENCED);
      }
      this->prev_state_[i] = p.state;
      this->prev_silenced_[i] = p.silenced;
      this->prev_cancels_[i] = p.cancels;
    }
  }
  this->first_update_ = false;

  // A test sound holds the continuous slot for its 2 s, unless an alarm needs it.
  if (this->test_until_ms_ != 0) {
    if (static_cast<int32_t>(now_ms - this->test_until_ms_) >= 0 ||
        (want != Pattern::NONE && rank(want) <= rank(Pattern::CO))) {
      this->test_until_ms_ = 0;
      // Stop the test's tone; below, whatever the model wants starts afresh.
      this->pattern_ = Pattern::NONE;
      this->cont_ = Seq{};
    } else {
      return;
    }
  }

  // The alarm's phrase: first after one tone cycle, then about every 8 s while it sounds.
  if (want == Pattern::BURGLARY || want == Pattern::FIRE || want == Pattern::CO) {
    const Phrase ap = want == Pattern::FIRE ? Phrase::FIRE : want == Pattern::CO ? Phrase::CO : Phrase::BURGLARY;
    if (!this->alarm_say_ || ap != this->alarm_phrase_) {
      this->alarm_say_ = true;
      this->alarm_phrase_ = ap;
      this->alarm_said_ms_ = now_ms - ALARM_SAY_EVERY_MS;  // due at the first cycle's end
    }
    if (now_ms - this->alarm_said_ms_ >= ALARM_SAY_EVERY_MS && !this->voice_playing_() && this->queued_ == 0) {
      this->alarm_said_ms_ = now_ms;
      this->queue_(ap);
    }
  } else if (this->alarm_say_) {
    // Silenced or cleared: an alarm phrase stops at once, and none are left waiting.
    this->alarm_say_ = false;
    if (this->voice_playing_() && is_alarm_phrase(this->last_said_))
      this->stop_voice_();
    uint8_t keep = 0;
    for (uint8_t k = 0; k < this->queued_; k++)
      if (!is_alarm_phrase(this->queue_buf_[k]))
        this->queue_buf_[keep++] = this->queue_buf_[k];
    this->queued_ = keep;
    this->hold_at_wrap_ = this->at_wrap_ = false;
  }

  if (want == this->pattern_) {
    this->next_phrase_();
    return;
  }
  this->pattern_ = want;
  this->hold_at_wrap_ = this->at_wrap_ = false;
  const float alarm = ALARM_LEVEL, beep = this->level_();
  switch (want) {
    case Pattern::BURGLARY:
      start_(this->cont_, STEPS(WARBLE), true, alarm);
      break;
    case Pattern::FIRE:
      start_(this->cont_, STEPS(TEMPORAL3), true, alarm);
      break;
    case Pattern::CO:
      start_(this->cont_, STEPS(TEMPORAL4), true, alarm);
      break;
    case Pattern::FAST:
      start_(this->cont_, STEPS(FAST), true, beep);
      break;
    case Pattern::SLOW:
      start_(this->cont_, STEPS(SLOW), true, beep);
      break;
    case Pattern::NONE:
    default:
      this->cont_ = Seq{};
      break;
  }
}

bool Annunciator::key() {
  if (!this->prefs_.key_beeps || this->pattern_ == Pattern::BURGLARY || this->pattern_ == Pattern::FIRE ||
      this->pattern_ == Pattern::CO)
    return false;
  if (!this->oneshot_.done())
    return false;
  start_(this->oneshot_, STEPS(KEY), false, this->level_());
  return true;
}

void Annunciator::test(Test t, uint32_t now_ms) {
  switch (t) {
    case Test::KEY:
      start_(this->oneshot_, STEPS(KEY), false, this->level_());
      return;
    case Test::CHIME:
      start_(this->oneshot_, STEPS(BEEPS3), false, this->level_());
      return;
    case Test::ENTRY:
      this->test_pattern_ = Pattern::SLOW;
      start_(this->cont_, STEPS(SLOW), true, this->level_());
      break;
    case Test::ALARM:
      this->test_pattern_ = Pattern::BURGLARY;
      start_(this->cont_, STEPS(WARBLE), true, ALARM_LEVEL);
      break;
  }
  this->pattern_ = this->test_pattern_;
  this->test_until_ms_ = now_ms + 2000;
  if (this->test_until_ms_ == 0)
    this->test_until_ms_ = 1;
}

bool Annunciator::active() const {
  return !this->cont_.done() || !this->oneshot_.done() || this->voice_playing_() ||
         (this->beep_gap_ > 0 && this->queued_ > 0);
}

void Annunciator::mix_(Seq &s, int32_t *acc, size_t n, float &phase) {
  for (size_t i = 0; i < n && !s.done();) {
    const Step &st = s.steps[s.step];
    const uint32_t len = static_cast<uint32_t>(st.ms) * RATE / 1000;
    if (s.pos >= len) {
      s.pos = 0;
      phase = 0;
      if (++s.step >= s.count && s.loop) {
        s.step = 0;
        // The end of a cycle: an alarm phrase waiting for it starts here; the tone holds.
        if (&s == &this->cont_ && this->hold_at_wrap_) {
          this->at_wrap_ = true;
          return;
        }
      }
      continue;
    }
    const uint32_t take = (len - s.pos) < (n - i) ? (len - s.pos) : static_cast<uint32_t>(n - i);
    if (st.hz != 0) {
      const float inc = TWO_PI * st.hz / RATE;
      for (uint32_t k = 0; k < take; k++) {
        const uint32_t at = s.pos + k;
        float env = 1.0f;
        if (at < FADE)
          env = static_cast<float>(at) / FADE;
        else if (len - at < FADE)
          env = static_cast<float>(len - at) / FADE;
        acc[i + k] += static_cast<int32_t>(std::sin(phase) * env * s.amp * 32767.0f);
        phase += inc;
        if (phase > TWO_PI)
          phase -= TWO_PI;
      }
    }
    s.pos += take;
    i += take;
  }
}

void Annunciator::fill(int16_t *out, size_t n) {
  int32_t acc[256];
  while (n > 0) {
    const size_t chunk = n < 256 ? n : 256;
    for (size_t i = 0; i < chunk; i++)
      acc[i] = 0;
    this->next_phrase_();
    if (this->voice_playing_()) {
      // Speech, with the continuous pattern paused (it carries on where it was).
      for (size_t k = 0; k < chunk && this->voice_pos_ < this->voice_len_; k++, this->voice_pos_++) {
        const uint8_t *b = this->voice_pcm_ + 2 * this->voice_pos_;
        const int16_t v = static_cast<int16_t>(static_cast<uint16_t>(b[0]) | (static_cast<uint16_t>(b[1]) << 8));
        acc[k] += static_cast<int32_t>(v * this->voice_gain_);
      }
      if (this->voice_pos_ >= this->voice_len_)
        this->stop_voice_();
    } else if (!this->at_wrap_) {
      this->mix_(this->cont_, acc, chunk, this->cont_phase_);
    }
    this->mix_(this->oneshot_, acc, chunk, this->shot_phase_);
    // The pause after the beeps runs once they are done, and only if a phrase is waiting.
    if (this->oneshot_.done())
      this->beep_gap_ -= this->queued_ == 0 || this->beep_gap_ < chunk ? this->beep_gap_ : chunk;
    for (size_t i = 0; i < chunk; i++)
      out[i] = static_cast<int16_t>(acc[i] > 32767 ? 32767 : acc[i] < -32768 ? -32768 : acc[i]);
    out += chunk;
    n -= chunk;
  }
}

#undef STEPS

}  // namespace esphome::vista_ts_ui
