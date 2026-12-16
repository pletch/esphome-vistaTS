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
      if (!this->first_update_ && p.beep_frames != this->beeps_seen_[i] && p.beep_shot >= 1 && p.beep_shot <= 3)
        start_(this->oneshot_, BEEPS3, static_cast<uint8_t>(p.beep_shot * 2), false, this->level_());
      this->beeps_seen_[i] = p.beep_frames;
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

  if (want == this->pattern_)
    return;
  this->pattern_ = want;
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

void Annunciator::key() {
  if (!this->prefs_.key_beeps || this->pattern_ == Pattern::BURGLARY || this->pattern_ == Pattern::FIRE ||
      this->pattern_ == Pattern::CO)
    return;
  if (this->oneshot_.done())
    start_(this->oneshot_, STEPS(KEY), false, this->level_());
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

bool Annunciator::active() const { return !this->cont_.done() || !this->oneshot_.done(); }

void Annunciator::mix_(Seq &s, int32_t *acc, size_t n, float &phase) {
  for (size_t i = 0; i < n && !s.done();) {
    const Step &st = s.steps[s.step];
    const uint32_t len = static_cast<uint32_t>(st.ms) * RATE / 1000;
    if (s.pos >= len) {
      s.pos = 0;
      phase = 0;
      if (++s.step >= s.count && s.loop)
        s.step = 0;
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
    this->mix_(this->cont_, acc, chunk, this->cont_phase_);
    this->mix_(this->oneshot_, acc, chunk, this->shot_phase_);
    for (size_t i = 0; i < chunk; i++)
      out[i] = static_cast<int16_t>(acc[i] > 32767 ? 32767 : acc[i] < -32768 ? -32768 : acc[i]);
    out += chunk;
    n -= chunk;
  }
}

#undef STEPS

}  // namespace esphome::vista_ts_ui
