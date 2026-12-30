// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the GNU Lesser General Public License v2.1.
// See COPYING.LESSER in the project root for details.

#include "aui_client.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace esphome::vista_touchscreen {

// A 6270 asks about three times a second; the bus waits for this address's poll anyway.
static constexpr uint32_t MIN_GAP_MS = 300;
static constexpr uint32_t REPLY_TIMEOUT_MS = 3000;
static constexpr uint8_t MAX_TRIES = 3;
static constexpr uint32_t EVENT_CHECK_MS = 60000;
static constexpr uint32_t CLOCK_CHECK_MS = 120000;  // as often as a 6270 asks
static constexpr int64_t CLOCK_MAX_DRIFT_S = 60;    // as vistaECP's AUIManager
// Once the panel has answered a set, no other for this long: if something else sets it to a different
// time, the two don't take turns every 2 minutes.
static constexpr uint32_t CLOCK_SET_GAP_MS = 3600000;

static constexpr uint8_t CMD_ZONES = 0x62, SUB_ZONES = 0x0C, SUB_ARM = 0x03;
static constexpr uint8_t CMD_LOG = 0x6B, SUB_EVENTS = 0x09, SUB_CODE = 0x0A, SUB_CONFIG = 0x0B, SUB_HOME = 0x0D,
                         SUB_SELECT = 0x0E;
static constexpr uint8_t CMD_CLOCK = 0x05, SUB_CLOCK = 0x02;

bool AuiClient::start_code_check(const char *code) {
  if (this->code_waiting_ || this->step_ == Step::CODE_CHECK)
    return false;
  for (int i = 0; i < 4; i++)
    if (code[i] < '0' || code[i] > '9')
      return false;
  memcpy(this->code_, code, 4);
  this->code_waiting_ = true;
  this->code_result_ = AuiCodeResult::NONE;
  return true;
}

void AuiClient::start_arm_stay() {
  std::fill(this->command_.begin(), this->command_.end(), 0);  // it may hold a disarm's code
  // El=<EC> 01 02 01 01 01 01
  this->command_ = {0x45, 0x6C, 0xF5, 0xEC, 0x01, 0x02, 0x01, 0x01, 0x01, 0x01};
}

bool AuiClient::start_disarm(const char *code) {
  for (int i = 0; i < 4; i++)
    if (code[i] < '0' || code[i] > '9')
      return false;
  // <88><EC> code ; El=<EC> 01 01 01
  this->command_ = {0x88, 0xEC, 0, 0, 0, 0, 0xFB, 0x45, 0x6C, 0xF5, 0xEC, 0x01, 0x01, 0x01};
  for (int i = 0; i < 4; i++)
    this->command_[2 + i] = static_cast<uint8_t>(code[i]);
  return true;
}

AuiCodeResult AuiClient::code_reply(const std::string &d) {
  if (d.empty())
    return AuiCodeResult::NO_ANSWER;
  if (d.compare(0, 3, "???") == 0)
    return AuiCodeResult::REFUSED;
  if (d.size() >= 5 && d.compare(0, 4, std::string("000\0", 4)) == 0 && d[4] == '1')
    return AuiCodeResult::MASTER;
  // Anything else, an error (FD "100", Dec 2026) included, is not an accepted code.
  if (d.size() < 4 || d[0] < '0' || d[0] > '9' || d[1] < '0' || d[1] > '9' || d[2] < '0' || d[2] > '9' || d[3] != 0)
    return AuiCodeResult::REFUSED;
  return AuiCodeResult::USER;
}

void AuiClient::set_cached_zones(int counter, const std::vector<AuiZone> &zones) {
  this->cached_counter_ = counter;
  this->zones_ = zones;
  this->zones_complete_ = true;
  this->zones_version_++;
}

// ---- Frames ------------------------------------------------------------------------------

bool AuiClient::reply_data(const uint8_t *f, int len, uint8_t address, std::string &data) {
  if (len < 9 || f[0] != 0xF2)
    return false;
  const int end = 1 + f[1];  // the checksum's index
  if (end >= len + 1 || end < 9)
    return false;
  if ((f[7] & 0xF0) != 0x50)
    return false;  // 6x are broadcasts
  if (address > 31 || !((f[2 + address / 8] >> (address % 8)) & 1))
    return false;  // someone else's
  int n = 8;
  while (n < end && (f[n] == 0xFE || f[n] == 0xEC || f[n] == 0xF5))
    n++;
  data.assign(reinterpret_cast<const char *>(f + n), end - n);
  return true;
}

bool AuiClient::parse_zone(const std::string &d, AuiZone &z) {
  // "8\0" "8\0" "1\0" "FLOOD SENSOR". Key fob buttons and keypad panics have no name and end
  // after the third number: "49\0" "22\0" "5".
  std::vector<std::string> parts;
  size_t start = 0;
  for (int i = 0; i < 3; i++) {
    size_t nul = d.find('\0', start);
    if (nul == std::string::npos) {
      if (i < 2)
        return false;
      nul = d.size();
    }
    parts.push_back(d.substr(start, nul - start));
    start = nul < d.size() ? nul + 1 : d.size();
  }
  for (auto &p : parts)
    if (p.empty() || p.find_first_not_of("0123456789") != std::string::npos)
      return false;
  z.number = static_cast<uint16_t>(atoi(parts[0].c_str()));
  z.type = static_cast<uint8_t>(atoi(parts[1].c_str()));
  z.input = static_cast<uint8_t>(atoi(parts[2].c_str()));
  z.name = d.substr(start);
  while (!z.name.empty() && (z.name.back() == ' ' || z.name.back() == '\0'))
    z.name.pop_back();
  return z.number != 0;
}

bool AuiClient::parse_event(const std::string &d, AuiEvent &e) {
  // "P1 12/11 09:27PM R383 Z013"
  int part, mo, day, h, mi, code, id;
  char ap[3] = {}, qual, who;
  if (sscanf(d.c_str(), "P%d %d/%d %d:%d%2[AP]M %c%3d %c%d", &part, &mo, &day, &h, &mi, ap, &qual, &code, &who, &id) !=
      10)
    return false;
  if (mo < 1 || mo > 12 || day < 1 || day > 31 || h < 1 || h > 12 || mi > 59 || (qual != 'E' && qual != 'R'))
    return false;
  e.partition = static_cast<uint8_t>(part);
  e.month = static_cast<uint8_t>(mo);
  e.day = static_cast<uint8_t>(day);
  e.hour = static_cast<uint8_t>(h % 12 + (ap[0] == 'P' ? 12 : 0));
  e.minute = static_cast<uint8_t>(mi);
  e.qual = qual;
  e.code = static_cast<uint16_t>(code);
  e.who = who;
  e.id = static_cast<uint16_t>(id);
  e.raw = d;
  return true;
}

bool AuiClient::parse_clock(const std::string &d, AuiClock &c) {
  // "2612140943141": YYMMDDhhmmss, then the weekday, which gmtime works out again.
  if (d.size() < 12)
    return false;
  for (int i = 0; i < 12; i++)
    if (d[i] < '0' || d[i] > '9')
      return false;
  auto two = [&d](int i) { return (d[i] - '0') * 10 + (d[i + 1] - '0'); };
  const int mo = two(2), day = two(4), h = two(6), mi = two(8), sec = two(10);
  if (mo < 1 || mo > 12 || day < 1 || day > 31 || h > 23 || mi > 59 || sec > 59)
    return false;
  c.year = static_cast<uint16_t>(2000 + two(0));
  c.month = static_cast<uint8_t>(mo);
  c.day = static_cast<uint8_t>(day);
  c.hour = static_cast<uint8_t>(h);
  c.minute = static_cast<uint8_t>(mi);
  c.second = static_cast<uint8_t>(sec);
  return true;
}

// Days from 1970-01-01 to a date (Howard Hinnant's days_from_civil): no time zone involved.
static int64_t days_from_civil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
}

bool AuiClient::panel_time(uint32_t now_ms, struct tm &out) const {
  if (!this->have_clock_)
    return false;
  const auto &c = this->clock_;
  const int64_t t = days_from_civil(c.year, c.month, c.day) * 86400 + c.hour * 3600 + c.minute * 60 + c.second +
                    (now_ms - this->clock_ms_) / 1000;
  const time_t tt = static_cast<time_t>(t);
  return gmtime_r(&tt, &out) != nullptr;
}

void AuiClient::check_drift_(uint32_t now) {
  this->set_clock_due_ = false;
  struct tm t{};
  if (!this->time_source_ || !this->time_source_(t))
    return;
  // Local wall-clock times, so no time zone comes into it.
  const auto &c = this->clock_;
  const int64_t panel = days_from_civil(c.year, c.month, c.day) * 86400 + c.hour * 3600 + c.minute * 60 + c.second;
  const int64_t real =
      days_from_civil(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday) * 86400 + t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec;
  this->clock_drift_ = panel - real;
  if (this->clock_drift_ >= -CLOCK_MAX_DRIFT_S && this->clock_drift_ <= CLOCK_MAX_DRIFT_S)
    return;
  if (this->clock_answered_ && now - this->clock_answered_ms_ < CLOCK_SET_GAP_MS)
    return;
  this->set_clock_due_ = true;
}

// ---- Queries -----------------------------------------------------------------------------

static void encode(std::vector<uint8_t> &out, uint8_t seq, uint8_t cmd, uint8_t sub, const std::string &text) {
  out = {0x00, seq, cmd, sub};
  for (char c : text)
    out.push_back(c == '=' ? 0xF5 : c == ';' ? 0xFB : static_cast<uint8_t>(c));
}

void AuiClient::request_(Step step, uint32_t now, std::vector<uint8_t> &out) {
  // The second sequence byte cycles 68-6F, as vistaECP's AUIManager sends it.
  this->seq_ = this->seq_ == 0x6F ? 0x68 : this->seq_ + 1;
  char text[32];
  switch (step) {
    case Step::COUNTER:
      encode(out, this->seq_, CMD_LOG, SUB_CONFIG, "EC=3;Cl");
      break;
    case Step::ZONE_COUNT:
      snprintf(text, sizeof(text), "EI=%u;Ca", this->partitions_[this->zone_part_]);
      encode(out, this->seq_, CMD_ZONES, SUB_ZONES, text);
      break;
    case Step::ZONE:
      snprintf(text, sizeof(text), "EI=%u;EC=%d;Cl", this->partitions_[this->zone_part_], this->zone_n_);
      encode(out, this->seq_, CMD_ZONES, SUB_ZONES, text);
      break;
    case Step::EVENT_COUNT:
      encode(out, this->seq_, CMD_LOG, SUB_EVENTS, "EI=0;EJ=14;Ca");
      break;
    case Step::EVENT:
      snprintf(text, sizeof(text), "EI=0;EJ=14;EC=%d;Cl", this->event_n_);
      encode(out, this->seq_, CMD_LOG, SUB_EVENTS, text);
      break;
    case Step::CODE_CHECK:
      // 00 seq 6B 0A 80 EC <code as ASCII> F5 EC <code again, 0x60 + each digit>: the 6270's layout,
      // which sends a code of its own first (Dec 2026 capture); this sends the code being checked.
      out = {0x00, this->seq_, CMD_LOG, SUB_CODE, 0x80, 0xEC};
      for (int i = 0; i < 4; i++)
        out.push_back(static_cast<uint8_t>(this->code_[i]));
      out.push_back(0xF5);
      out.push_back(0xEC);
      for (int i = 0; i < 4; i++)
        out.push_back(static_cast<uint8_t>(0x60 + (this->code_[i] - '0')));
      memset(this->code_, 0, sizeof(this->code_));
      this->code_waiting_ = false;
      break;
    case Step::HOME:
      encode(out, this->seq_, CMD_LOG, SUB_HOME, "CC");
      break;
    case Step::SELECT:
      encode(out, this->seq_, CMD_LOG, SUB_SELECT, std::string("EC=") + this->home_);
      break;
    case Step::CLOCK:
      encode(out, this->seq_, CMD_CLOCK, SUB_CLOCK, "CC");
      break;
    case Step::SET_CLOCK: {
      const auto &t = this->set_time_;
      char digits[32];
      snprintf(digits, sizeof(digits), "%02d%02d%02d%02d%02d%02d%d", t.tm_year % 100, t.tm_mon + 1, t.tm_mday,
               t.tm_hour, t.tm_min, t.tm_sec, t.tm_wday);
      encode(out, this->seq_, CMD_CLOCK, SUB_CLOCK, std::string("EC=\xEC") + digits);
      break;
    }
    case Step::COMMAND:
      out = {0x00, this->seq_, CMD_ZONES, SUB_ARM};
      out.insert(out.end(), this->command_.begin(), this->command_.end());
      std::fill(this->command_.begin(), this->command_.end(), 0);
      this->command_.clear();
      break;
    case Step::NONE:
      return;
  }
  this->step_ = step;
  this->sent_ms_ = now;
  this->last_sent_ms_ = now;
}

bool AuiClient::next_request(uint32_t now, std::vector<uint8_t> &out) {
  if (now - this->last_sent_ms_ < MIN_GAP_MS)
    return false;
  if (this->step_ != Step::NONE) {
    if (now - this->sent_ms_ < REPLY_TIMEOUT_MS)
      return false;
    if (this->step_ == Step::CODE_CHECK) {
      // The code is gone: no second try. The screen says the panel didn't answer.
      this->step_ = Step::NONE;
      this->code_result_ = AuiCodeResult::NO_ANSWER;
      return false;
    }
    if (this->step_ == Step::COMMAND) {
      this->step_ = Step::NONE;
      this->command_result_ = "no answer";
      return false;
    }
    if (this->step_ == Step::SET_CLOCK) {
      // The time in it is old by now. The next reading says whether it is still needed.
      this->step_ = Step::NONE;
      this->clock_result_ = "no answer";
      return false;
    }
    // No answer: ask again, then give up on this item.
    if (++this->tries_ < MAX_TRIES) {
      this->request_(this->step_, now, out);
      return true;
    }
    this->tries_ = 0;
    const Step lost = this->step_;
    if (lost == Step::ZONE) {
      this->answer_(std::string(), now);  // skip the zone, carry on with the next
      return false;
    }
    this->step_ = Step::NONE;
    if (lost == Step::EVENT || lost == Step::EVENT_COUNT) {
      this->finish_events_();
      this->next_event_check_ms_ = now + EVENT_CHECK_MS;
    }
    if (lost == Step::HOME || lost == Step::SELECT) {
      this->home_ = 0;
      this->sign_on_result_ = "no answer";
    }
    if (lost == Step::ZONE_COUNT)
      this->need_zones_ = false;  // try again when the counter is next read
    return false;
  }
  this->tries_ = 0;
  if (this->need_sign_on_) {
    this->need_sign_on_ = false;
    this->request_(Step::HOME, now, out);
    return true;
  }
  if (this->home_ != 0) {
    this->request_(Step::SELECT, now, out);
    return true;
  }
  // Commands and code checks go next: someone is waiting at the screen.
  if (!this->command_.empty()) {
    this->request_(Step::COMMAND, now, out);
    return true;
  }
  if (this->code_waiting_) {
    this->request_(Step::CODE_CHECK, now, out);
    return true;
  }
  if (this->set_clock_due_) {
    this->set_clock_due_ = false;
    if (this->time_source_ && this->time_source_(this->set_time_)) {
      this->request_(Step::SET_CLOCK, now, out);
      return true;
    }
  }
  // The clock, first and then every 2 minutes; one that isn't answered waits for the next turn.
  if (this->clock_due_ || static_cast<int32_t>(now - this->next_clock_ms_) >= 0) {
    this->clock_due_ = false;
    this->next_clock_ms_ = now + CLOCK_CHECK_MS;
    this->request_(Step::CLOCK, now, out);
    return true;
  }
  // Hourly, in case the panel's "programming changed" broadcast was missed.
  if (now - this->counter_read_ms_ > 3600000UL && this->counter_ >= 0)
    this->need_counter_ = true;
  if (this->need_counter_) {
    this->request_(Step::COUNTER, now, out);
    return true;
  }
  if (this->need_zones_) {
    this->request_(this->zone_n_ == 0 ? Step::ZONE_COUNT : Step::ZONE, now, out);
    return true;
  }
  if (static_cast<int32_t>(now - this->next_event_check_ms_) >= 0) {
    if (!this->events_loaded_) {
      this->request_(Step::EVENT_COUNT, now, out);
    } else {
      if (!this->reading_events_) {
        // A new check: from the newest entry down to the newest one already known.
        this->reading_events_ = true;
        this->event_n_ = 1;
        this->fresh_.clear();
      }
      this->request_(Step::EVENT, now, out);
    }
    return true;
  }
  return false;
}

void AuiClient::on_f2(const uint8_t *f, int len, uint32_t now) {
  // The panel's broadcast when its programming changes: "l 0B EC=3;El=14".
  if (len > 12 && f[0] == 0xF2 && (f[7] & 0xF0) == 0x60 && f[8] == 0x6C && f[9] == SUB_CONFIG) {
    const int end = 1 + f[1];
    std::string text(reinterpret_cast<const char *>(f + 10), (end > 10 && end <= len ? end : len) - 10);
    size_t p = text.find("El\xF5");
    if (p != std::string::npos && text.find("EC\xF5"
                                            "3") != std::string::npos) {
      int n = atoi(text.c_str() + p + 3);
      if (n != this->counter_)
        this->need_counter_ = true;  // read it the usual way, which starts the download
    }
    return;
  }
  std::string data;
  if (this->step_ == Step::NONE || !reply_data(f, len, this->address_, data))
    return;
  // The low three bits of a reply's sequence byte repeat those of the query's, as vistaECP's AUIManager
  // found (2703 of 2705 captured replies). One left over from an earlier question is passed over.
  if ((f[7] & 0x07) != (this->seq_ & 0x07) || !fits_(this->step_, data))
    return;
  this->answer_(data, now);
}

bool AuiClient::fits_(Step step, const std::string &data) {
  if (data.compare(0, 3, "???") == 0 || (!data.empty() && static_cast<uint8_t>(data[0]) == 0xFD))
    return true;  // an error can answer anything
  const bool number = !data.empty() && data.find_first_not_of("0123456789") == std::string::npos;
  AuiZone z;
  AuiEvent e;
  AuiClock c;
  switch (step) {
    case Step::HOME:
      return data.size() == 1 && data[0] >= '1' && data[0] <= '8';
    case Step::SELECT:
    case Step::SET_CLOCK:
      return data.empty();
    case Step::CLOCK:
      return parse_clock(data, c);
    case Step::COUNTER:
    case Step::ZONE_COUNT:
    case Step::EVENT_COUNT:
      return number && data.size() <= 5;  // the clock is a number too, of 13 digits
    // The rest only turn away what is known to answer something else.
    case Step::ZONE:
      return !number && !parse_event(data, e);
    case Step::EVENT:
      return !number && !parse_zone(data, z);
    case Step::CODE_CHECK:
    case Step::COMMAND:
      return !number && !parse_event(data, e) && !parse_zone(data, z);
    case Step::NONE:
      break;
  }
  return false;
}

void AuiClient::answer_(const std::string &data, uint32_t now) {
  const Step step = this->step_;
  this->step_ = Step::NONE;
  this->tries_ = 0;
  switch (step) {
    case Step::COUNTER: {
      this->need_counter_ = false;
      this->counter_ = atoi(data.c_str());
      this->counter_read_ms_ = now;
      if (this->counter_ != this->cached_counter_ || this->zones_.empty()) {
        this->need_zones_ = true;
        this->zone_part_ = 0;
        this->zone_n_ = 0;
        this->zone_missed_ = false;
        this->new_zones_.clear();
      }
      break;
    }
    case Step::ZONE_COUNT:
      this->zone_count_ = atoi(data.c_str());
      if (data.empty() || data[0] < '0' || data[0] > '9')
        this->zone_missed_ = true;  // an error, not a count of 0
      this->zone_n_ = 1;
      if (this->zone_count_ > 0)
        break;
      // Nothing in this partition: on to the next, as after its last zone.
      [[fallthrough]];
    case Step::ZONE: {
      AuiZone z;
      if (step == Step::ZONE && parse_zone(data, z)) {
        z.partition = this->partitions_[this->zone_part_];
        bool dup = false;
        for (auto &o : this->new_zones_)
          dup |= o.number == z.number;
        if (!dup)
          this->new_zones_.push_back(z);
      } else if (step == Step::ZONE) {
        this->zone_missed_ = true;
      }
      if (step == Step::ZONE && ++this->zone_n_ <= this->zone_count_)
        break;
      // This partition is done; on to the next, or finished.
      this->zone_n_ = 0;
      if (++this->zone_part_ < this->partitions_.size())
        break;
      this->need_zones_ = false;
      this->zones_ = this->new_zones_;
      this->new_zones_.clear();
      this->zones_complete_ = !this->zone_missed_;
      if (this->zones_complete_)
        this->cached_counter_ = this->counter_;
      this->zones_version_++;
      break;
    }
    case Step::EVENT_COUNT:
      // Once, at start: how many entries there are, so a short log isn't read past its end.
      this->event_count_ = atoi(data.c_str());
      this->events_loaded_ = true;
      if (this->event_count_ <= 0) {
        this->next_event_check_ms_ = now + EVENT_CHECK_MS;
      } else {
        this->reading_events_ = true;
        this->event_n_ = 1;
        this->fresh_.clear();
        this->next_event_check_ms_ = now;
      }
      break;
    case Step::EVENT: {
      AuiEvent e;
      const bool ok = parse_event(data, e);
      // Stop at the newest entry already known, at the end of the log, or at the cap.
      const bool known = ok && !this->events_.empty() && e.raw == this->events_.front().raw;
      if (ok && !known)
        this->fresh_.push_back(e);
      const int limit = this->event_count_ > 0 ? std::min<int>(this->event_count_, MAX_EVENTS) : MAX_EVENTS;
      if (!ok || known || this->event_n_ >= limit) {
        this->finish_events_();
        this->next_event_check_ms_ = now + EVENT_CHECK_MS;
      } else {
        this->event_n_++;
        this->next_event_check_ms_ = now;
      }
      break;
    }
    case Step::CODE_CHECK:
      this->code_result_ = code_reply(data);
      break;
    case Step::HOME:
      if (data.size() == 1 && data[0] >= '1' && data[0] <= '8') {
        this->home_ = data[0];
      } else {
        this->sign_on_result_ = "no home partition given";
      }
      break;
    case Step::SELECT:
      this->sign_on_result_ =
          data.empty() ? std::string("partition ") + this->home_ + " selected" : std::string("not accepted");
      this->home_ = 0;
      break;
    case Step::CLOCK: {
      AuiClock c;
      if (parse_clock(data, c)) {
        this->clock_ = c;
        this->clock_ms_ = now;
        this->have_clock_ = true;
        this->check_drift_(now);
      }
      break;
    }
    case Step::SET_CLOCK: {
      this->clock_answered_ = true;
      this->clock_answered_ms_ = now;
      this->clock_due_ = true;  // read it back
      const int64_t d = this->clock_drift_;
      this->clock_result_ = (data.empty() ? "set, was " : "refused, is ") + std::to_string(d < 0 ? -d : d) +
                            (d < 0 ? " s slow" : " s fast");
      break;
    }
    case Step::COMMAND:
      // 01 00 01 is the reply to both commands when they worked (Dec 2026 capture).
      if (data == std::string("\x01\x00\x01", 3)) {
        this->command_result_ = "accepted";
      } else if (data.compare(0, 3, "???") == 0 || (!data.empty() && static_cast<uint8_t>(data[0]) == 0xFD)) {
        this->command_result_ = "refused";
      } else {
        this->command_result_ = "reply";
        for (char c : data) {
          char hex[4];
          snprintf(hex, sizeof(hex), " %02X", static_cast<uint8_t>(c));
          this->command_result_ += hex;
        }
      }
      break;
    case Step::NONE:
      break;
  }
}

void AuiClient::finish_events_() {
  this->reading_events_ = false;
  this->event_count_ = -1;  // only the first read is limited by the count; later ones stop at a known entry
  if (this->fresh_.empty())
    return;
  for (auto it = this->fresh_.rbegin(); it != this->fresh_.rend(); ++it)
    this->events_.push_front(*it);
  while (this->events_.size() > MAX_EVENTS)
    this->events_.pop_back();
  this->fresh_.clear();
  this->events_version_++;
}

}  // namespace esphome::vista_touchscreen
