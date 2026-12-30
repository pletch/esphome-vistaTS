// Desktop test for components/vista_touchscreen/aui_client and event_text: the zone-table and
// event-log conversation, with reply frames as captured from the panel (Dec 2026, address 5).
//
//   tests/run.sh                         the checks below
//   test_aui_client <vistaECP log>...    also decode every AUI reply in capture logs and summarise

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "esphome/components/vista_touchscreen/aui_client.h"
#include "esphome/components/vista_touchscreen/event_text.h"

using namespace esphome::vista_touchscreen;
using esphome::vista_ts_ui::EventKind;

static int failures = 0;
#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      std::printf("  FAIL line %d: %s\n", __LINE__, #cond); \
      failures++; \
    } \
  } while (0)

static std::vector<uint8_t> hex(const char *s) {
  std::vector<uint8_t> out;
  std::istringstream in(s);
  std::string b;
  while (in >> b)
    out.push_back(static_cast<uint8_t>(strtoul(b.c_str(), nullptr, 16)));
  return out;
}

static std::string text_of(const std::vector<uint8_t> &req) {
  // The query part of a request, '=' and ';' put back.
  std::string t;
  for (size_t i = 4; i < req.size(); i++)
    t += req[i] == 0xF5 ? '=' : req[i] == 0xFB ? ';' : static_cast<char>(req[i]);
  return t;
}

// Captured replies to address 5 (target byte 20).
static const char *COUNTER_13 = "F2 0B 20 00 00 00 00 53 FE FE 31 33 30";
static const char *ZONE_FLOOD =
    "F2 1D 20 00 00 00 00 50 FE FE FE EC 38 00 38 00 31 00 46 4C 4F 4F 44 20 53 45 4E 53 4F 52 8C";
static const char *ZONE_FRONT =
    "F2 1B 20 00 00 00 00 51 FE FE FE EC 39 00 31 00 33 00 46 52 4F 4E 54 20 44 4F 4F 52 22";
static const char *COUNT_2 = "F2 0B 20 00 00 00 00 55 FE FE FE 32 00";
static const char *EV_R383 =
    "F2 26 20 00 00 00 00 56 FE FE FE FE EC 50 31 20 31 32 2F 31 31 20 30 39 3A 32 37 50 4D 20 52 33 38 33 20 5A 30 "
    "31 33 F2";
static const char *EV_E401 =
    "F2 26 20 00 00 00 00 53 FE FE FE FE EC 50 31 20 31 32 2F 31 31 20 30 38 3A 30 33 50 4D 20 45 34 30 31 20 55 30 "
    "30 32 19";
static const char *EV_R441 =
    "F2 26 20 00 00 00 00 54 FE FE FE FE EC 50 31 20 31 32 2F 31 32 20 30 37 3A 31 35 41 4D 20 52 34 34 31 20 55 30 "
    "30 32 00";
// The panel's clock, 2026-12-14 09:43:14, a Monday (capture of 14 Dec 2026).
static const char *CLOCK_0943 = "F2 16 20 00 00 00 00 51 FE EC 32 36 31 32 31 34 30 39 34 33 31 34 31 07";
// The panel's broadcast to every touchscreen when programming changes: "l 0B EC=3;El=14".
static const char *CONFIG_BCAST = "F2 13 62 00 00 00 00 65 6C 0B 45 43 F5 33 FB 45 6C F5 31 34 07";

struct Rig {
  AuiClient c{5};
  uint32_t now{10000};
  std::vector<uint8_t> req;
  bool answer_clock{true};  // clock queries are answered here, so the other checks don't see them
  // Signs on first, as a 6270 does when it starts, unless told not to.
  explicit Rig(bool sign_on = true) {
    if (!sign_on)
      return;
    next();
    reply("F2 09 20 00 00 00 00 55 FE 31 61");
    next();
    reply("F2 08 20 00 00 00 00 56 FE 92");
  }
  // Steps the clock until a request goes out; returns its query text.
  std::string next() {
    for (int i = 0; i < 2000; i++) {
      now += 100;
      if (!c.next_request(now, req))
        continue;
      if (answer_clock && req[2] == 0x05) {
        reply(CLOCK_0943);
        continue;
      }
      return text_of(req);
    }
    return "(none)";
  }
  // A captured frame, as the answer to the last request: the panel repeats the low bits of its sequence.
  void reply(const char *frame) {
    auto f = hex(frame);
    if ((f[7] & 0xF0) == 0x50 && req.size() > 1)
      f[7] = 0x50 | (req[1] & 0x07);
    c.on_f2(f.data(), static_cast<int>(f.size()), now);
  }
  // A frame just as given.
  void reply_as_is(const char *frame) {
    auto f = hex(frame);
    c.on_f2(f.data(), static_cast<int>(f.size()), now);
  }
};

static void t_frames() {
  std::string d;
  auto f = hex(ZONE_FRONT);
  CHECK(AuiClient::reply_data(f.data(), static_cast<int>(f.size()), 5, d));
  CHECK(!AuiClient::reply_data(f.data(), static_cast<int>(f.size()), 6, d));  // not for address 6
  AuiZone z;
  CHECK(AuiClient::parse_zone(d, z) && z.number == 9 && z.type == 1 && z.input == 3 && z.name == "FRONT DOOR");
  // A key fob button: no name.
  CHECK(AuiClient::parse_zone(std::string("49\0"
                                          "22\0"
                                          "5",
                                          8),
                              z) &&
        z.number == 49 && z.input == 5 && z.name.empty());
  CHECK(!z.is_zone());
  // An expander zone without a name, as captured 30 Dec 2026, and the expander itself.
  CHECK(AuiClient::parse_zone(std::string("42\0"
                                          "3\0"
                                          "2\0",
                                          7),
                              z) &&
        z.number == 42 && z.input == 2 && z.name.empty() && z.is_zone());
  CHECK(AuiClient::parse_zone(std::string("111\0"
                                          "5\0"
                                          "0\0"
                                          "WIRE EXPANSION",
                                          22),
                              z) &&
        !z.is_zone());
  auto b = hex(CONFIG_BCAST);
  CHECK(!AuiClient::reply_data(b.data(), static_cast<int>(b.size()), 5, d));  // a broadcast, not a reply
  AuiEvent e;
  CHECK(AuiClient::parse_event("P1 12/11 09:27PM R383 Z013", e));
  CHECK(e.partition == 1 && e.month == 12 && e.day == 11 && e.hour == 21 && e.minute == 27 && e.qual == 'R' &&
        e.code == 383 && e.who == 'Z' && e.id == 13);
  CHECK(AuiClient::parse_event("P0 01/02 12:05AM E627 U000", e) && e.hour == 0 && e.partition == 0);
  CHECK(!AuiClient::parse_event("garbage", e));
}

static void t_requests_encoded_like_a_6270() {
  Rig r;
  r.next();
  // Same bytes as a 6270's "k EC=3;Cl" apart from the rolling second byte.
  auto want = hex("00 6B 6B 0B 45 43 F5 33 FB 43 6C");  // fourth, after the sign-on's two and the clock
  CHECK(r.req == want);
}

static void t_conversation() {
  Rig r;
  r.c.set_partitions({1});
  CHECK(r.next() == "EC=3;Cl");
  r.reply(COUNTER_13);
  CHECK(r.c.config_counter() == 13);
  CHECK(r.next() == "EI=1;Ca");
  r.reply(COUNT_2);
  CHECK(r.next() == "EI=1;EC=1;Cl");
  r.reply(ZONE_FLOOD);
  CHECK(r.next() == "EI=1;EC=2;Cl");
  r.reply(ZONE_FRONT);
  CHECK(r.c.zones().size() == 2 && r.c.zones()[0].name == "FLOOD SENSOR" && r.c.zones()[1].number == 9);
  const uint32_t zv = r.c.zones_version();

  // Then the event log: count, then newest first.
  CHECK(r.next() == "EI=0;EJ=14;Ca");
  r.reply(COUNT_2);
  CHECK(r.next() == "EI=0;EJ=14;EC=1;Cl");
  r.reply(EV_R383);
  CHECK(r.next() == "EI=0;EJ=14;EC=2;Cl");
  r.reply(EV_E401);
  CHECK(r.c.events().size() == 2 && r.c.events()[0].code == 383 && r.c.events()[1].code == 401);

  // A minute later: one new entry on top, then the known one ends the check.
  r.c.check_events_soon(r.now);
  CHECK(r.next() == "EI=0;EJ=14;EC=1;Cl");
  r.reply(EV_R441);
  CHECK(r.next() == "EI=0;EJ=14;EC=2;Cl");
  r.reply(EV_R383);
  CHECK(r.c.events().size() == 3 && r.c.events()[0].code == 441 && r.c.events()[1].code == 383);

  // Programming changed: the counter is read again and the zones downloaded again.
  r.reply(CONFIG_BCAST);
  CHECK(r.next() == "EC=3;Cl");
  r.reply("F2 0B 20 00 00 00 00 53 FE FE 31 34 30");
  CHECK(r.next() == "EI=1;Ca");
  CHECK(r.c.zones_version() == zv);  // the old table stays until the new one is complete
}

// A zone deleted from the panel leaves the table; one that only went unanswered must not look deleted.
static void t_zones_complete() {
  const char *count_1 = "F2 0B 20 00 00 00 00 55 FE FE FE 31 00";
  Rig r;
  r.c.set_partitions({1});
  r.c.set_cached_zones(12, {AuiZone{8, 8, 1, 1, "FLOOD SENSOR"}, AuiZone{9, 1, 3, 1, "FRONT DOOR"}});
  CHECK(r.next() == "EC=3;Cl");
  r.reply(COUNTER_13);
  CHECK(r.next() == "EI=1;Ca");
  r.reply(count_1);
  r.next();
  r.reply(ZONE_FRONT);
  CHECK(r.c.zones().size() == 1 && r.c.zones()[0].number == 9 && r.c.zones_complete());

  // The first zone's three tries go unanswered.
  Rig m;
  m.c.set_partitions({1});
  m.next();
  m.reply(COUNTER_13);
  m.next();
  m.reply(COUNT_2);
  for (int i = 0; i < 3; i++)
    CHECK(m.next() == "EI=1;EC=1;Cl");
  CHECK(m.next() == "EI=1;EC=2;Cl");
  m.reply(ZONE_FRONT);
  CHECK(m.c.zones().size() == 1 && !m.c.zones_complete());
  // Read again when the counter is, though the counter hasn't changed.
  m.reply(CONFIG_BCAST);
  while (m.next() != "EC=3;Cl") {
  }
  m.reply(COUNTER_13);
  CHECK(m.next() == "EI=1;Ca");
  m.reply(COUNT_2);
  m.next();
  m.reply(ZONE_FLOOD);
  m.next();
  m.reply(ZONE_FRONT);
  CHECK(m.c.zones().size() == 2 && m.c.zones_complete());

  // An error in place of the count isn't an empty table.
  Rig e;
  e.c.set_partitions({1});
  e.next();
  e.reply(COUNTER_13);
  e.next();
  e.reply("F2 0C 20 00 00 00 00 53 FE EC 3F 3F 3F E8");
  CHECK(!e.c.zones_complete());
}

static void t_cache_and_timeouts() {
  Rig r;
  r.c.set_partitions({1});
  r.c.set_cached_zones(13, {AuiZone{9, 1, 3, 1, "FRONT DOOR"}});
  r.next();
  r.reply(COUNTER_13);  // unchanged: no download
  CHECK(r.next() == "EI=0;EJ=14;Ca");
  // No answer: asked twice more, then left until the next minute.
  CHECK(r.next() == "EI=0;EJ=14;Ca");
  CHECK(r.next() == "EI=0;EJ=14;Ca");
  uint32_t before = r.now;
  r.next();
  CHECK(r.now - before >= 60000);
  // A reply nobody asked for is ignored.
  Rig q;
  q.reply(EV_R383);
  CHECK(q.c.events().empty());
}

static void t_code_check() {
  Rig r;
  r.c.set_partitions({1});
  r.c.set_cached_zones(13, {AuiZone{9, 1, 3, 1, "FRONT DOOR"}});
  r.next();
  r.reply(COUNTER_13);
  CHECK(r.next() == "EI=0;EJ=14;Ca");  // a read in flight
  CHECK(r.c.start_code_check("1234"));
  CHECK(!r.c.start_code_check("1234"));  // one at a time
  r.reply(COUNT_2);                      // the read's answer; the code check goes next, before the event entries
  r.next();
  // The 6270's layout (captured with 1234 typed): ASCII, F5 EC, then 0x60 + each digit.
  auto want = hex("6B 0A 80 EC 31 32 33 34 F5 EC 61 62 63 64");
  CHECK(r.req.size() == want.size() + 2 && std::equal(want.begin(), want.end(), r.req.begin() + 2));
  // The panel's refusal, as it answered address 5 on 14 Dec 2026.
  r.reply("F2 0C 20 00 00 00 00 53 FE EC 3F 3F 3F E8");
  CHECK(r.c.take_code_result() == AuiCodeResult::REFUSED);
  CHECK(r.c.take_code_result() == AuiCodeResult::NONE);  // once
  // The master code's acceptance.
  CHECK(r.c.start_code_check("9876"));
  r.next();
  r.reply("F2 0F 20 00 00 00 00 51 FE EC 30 30 30 00 31 00 E3");
  CHECK(r.c.take_code_result() == AuiCodeResult::MASTER);
  // No answer: reported, and the code is not sent again.
  CHECK(r.c.start_code_check("5555"));
  r.next();
  CHECK(r.c.take_code_result() == AuiCodeResult::NONE);
  std::string after = r.next();
  CHECK(r.c.take_code_result() == AuiCodeResult::NO_ANSWER);
  CHECK(after.find("EC=") != std::string::npos || after == "(none)");  // back to reads, not the code
  CHECK(!r.c.start_code_check("12a4"));
  // The panel's error to this screen at address 2 (18 Dec 2026): not an accepted code.
  CHECK(AuiClient::code_reply("\xFD"
                              "100") == AuiCodeResult::REFUSED);
  CHECK(AuiClient::code_reply(std::string("002\0"
                                          "2\0",
                                          6)) == AuiCodeResult::USER);
}

static void t_sign_on() {
  Rig r(false);
  r.c.start_arm_stay();  // waits for the sign-on
  r.next();
  // Byte for byte as a 6270 sends them at start, apart from the rolling second byte.
  auto want = hex("6B 0D 43 43");
  CHECK(r.req.size() == want.size() + 2 && std::equal(want.begin(), want.end(), r.req.begin() + 2));
  r.reply("F2 09 20 00 00 00 00 55 FE 31 61");
  r.next();
  want = hex("6B 0E 45 43 F5 31");
  CHECK(r.req.size() == want.size() + 2 && std::equal(want.begin(), want.end(), r.req.begin() + 2));
  r.reply("F2 08 20 00 00 00 00 56 FE 92");
  CHECK(r.c.take_sign_on_result() == "partition 1 selected");
  r.next();
  CHECK(r.req[2] == 0x62 && r.req[3] == 0x03);
  // A late answer to something else: ignored, and asked again when no other comes.
  Rig l(false);
  l.next();
  l.reply(EV_R383);
  l.next();
  CHECK(l.req[2] == 0x6B && l.req[3] == 0x0D);
  // An error instead of a partition: nothing is selected, and the rest carries on.
  Rig e(false);
  e.next();
  e.reply("F2 09 20 00 00 00 00 52 FD 32 64");
  CHECK(e.next() == "EC=3;Cl");
  CHECK(e.c.take_sign_on_result() == "no home partition given");
}

// 23 Dec 2026, address 2: the home partition was asked three times over, and each spare "1" was taken
// for the next question's answer, so the clock became the config counter.
static void t_leftover_replies() {
  const char *home = "F2 09 20 00 00 00 00 51 FE 31 81";
  const char *empty = "F2 08 20 00 00 00 00 54 FE B0";
  Rig r(false);
  r.answer_clock = false;
  r.c.set_partitions({1});
  r.next();
  r.reply(home);
  CHECK(r.next() == "EC=1");
  r.reply(home);
  r.reply(home);
  CHECK(r.c.take_sign_on_result().empty());  // still waiting for the real answer
  r.reply(empty);
  CHECK(r.c.take_sign_on_result() == "partition 1 selected");
  CHECK(r.next() == "CC");
  r.reply(home);
  r.reply(empty);
  r.reply(CLOCK_0943);
  struct tm t;
  CHECK(r.c.panel_time(r.now, t));
  CHECK(r.next() == "EC=3;Cl");
  r.reply(CLOCK_0943);
  CHECK(r.c.config_counter() != 2147483647);
  r.reply(COUNTER_13);
  CHECK(r.c.config_counter() == 13);
  CHECK(r.next() == "EI=1;Ca");
  r.reply(COUNT_2);
  CHECK(r.next() == "EI=1;EC=1;Cl");
  r.reply(COUNT_2);
  r.reply(ZONE_FLOOD);
  r.next();
  r.reply(ZONE_FRONT);
  CHECK(r.c.zones().size() == 2);
  // A command isn't answered by a read's leftovers.
  CHECK(r.c.start_disarm("1234"));
  r.next();
  r.reply(COUNT_2);
  r.reply(ZONE_FRONT);
  r.reply(EV_R383);
  CHECK(r.c.take_command_result().empty());
  r.reply("F2 0C 20 00 00 00 00 52 FE EC 01 00 01 A4");
  CHECK(r.c.take_command_result() == "accepted");

  // The right form but another query's sequence bits: a late answer to an older one. The frames and
  // the queries' second bytes are those of the 23 Dec 2026 log.
  Rig s(false);
  while (s.next() != "(none)" && s.req[1] != 0x69) {
  }
  CHECK(s.req[3] == 0x0D);
  s.reply_as_is("F2 09 20 00 00 00 00 50 FE 31 81");
  uint32_t t0 = s.now;
  s.now += 500;
  CHECK(!s.c.next_request(s.now, s.req));  // still waiting
  s.reply_as_is("F2 09 20 00 00 00 00 51 FE 31 81");
  CHECK(s.next() == "EC=1" && s.now - t0 < 1000);

  // Not asked again while the first copy is still queued; 3 s after it has gone out, it is.
  Rig q(false);
  q.next();
  for (int i = 0; i < 100; i++) {
    q.now += 100;
    q.c.still_queued(q.now);
    CHECK(!q.c.next_request(q.now, q.req));
  }
  const uint32_t gone = q.now;
  CHECK(q.next() == "CC" && q.now - gone >= 3000 && q.now - gone < 3200);
}

static void t_commands() {
  Rig r;
  r.next();
  r.reply(COUNTER_13);
  // Arm Stay and disarm, byte for byte as the 6270's Security screen sent them (14 Dec 2026).
  r.c.start_arm_stay();
  r.next();
  auto want = hex("62 03 45 6C F5 EC 01 02 01 01 01 01");
  CHECK(r.req.size() == want.size() + 2 && std::equal(want.begin(), want.end(), r.req.begin() + 2));
  CHECK(r.c.take_command_result().empty());
  r.reply("F2 0C 20 00 00 00 00 52 FE EC 01 00 01 A4");
  CHECK(r.c.take_command_result() == "accepted");
  CHECK(r.c.take_command_result().empty());  // once
  CHECK(r.c.start_disarm("1234"));
  CHECK(r.c.busy());
  r.next();
  want = hex("62 03 88 EC 31 32 33 34 FB 45 6C F5 EC 01 01 01");
  CHECK(r.req.size() == want.size() + 2 && std::equal(want.begin(), want.end(), r.req.begin() + 2));
  // No answer: reported, and not sent again.
  r.next();
  CHECK(r.req[2] != 0x62 || r.req[3] != 0x03);
  CHECK(r.c.take_command_result() == "no answer");
  CHECK(!r.c.start_disarm("12a4"));
  // The panel's error (18 Dec 2026) counts as a refusal.
  CHECK(r.c.start_disarm("1234"));
  for (int i = 0; i < 5 && !(r.req[2] == 0x62 && r.req[3] == 0x03); i++)
    r.next();  // a read in flight runs out of tries first
  r.reply("F2 0B 20 00 00 00 00 52 FD 31 30 30 03");
  CHECK(r.c.take_command_result() == "refused");
}

static void t_clock() {
  AuiClock k;
  CHECK(AuiClient::parse_clock("2612140943141", k) && k.year == 2026 && k.month == 12 && k.day == 14 && k.hour == 9 &&
        k.minute == 43 && k.second == 14);
  // Other answers the capture tool filed under the same type: not a time.
  CHECK(!AuiClient::parse_clock("6321", k));
  CHECK(!AuiClient::parse_clock(std::string("000\0"
                                            "1\0",
                                            6),
                                k));
  CHECK(!AuiClient::parse_clock("???", k));
  CHECK(!AuiClient::parse_clock("2613140943141", k));  // month 13

  Rig r;
  r.answer_clock = false;
  struct tm t;
  CHECK(!r.c.panel_time(r.now, t));  // not read yet
  CHECK(r.next() == "CC");           // asked right after the sign-on, as the 6270 sends it
  CHECK(r.req.size() == 6 && r.req[2] == 0x05 && r.req[3] == 0x02 && r.req[4] == 0x43 && r.req[5] == 0x43);
  r.reply(CLOCK_0943);
  CHECK(r.c.panel_time(r.now, t) && t.tm_year == 126 && t.tm_mon == 11 && t.tm_mday == 14 && t.tm_hour == 9 &&
        t.tm_min == 43 && t.tm_sec == 14 && t.tm_wday == 1);
  // It runs on between readings, over midnight and month ends too.
  CHECK(r.c.panel_time(r.now + 61000, t) && t.tm_min == 44 && t.tm_sec == 15);
  CHECK(r.c.panel_time(r.now + (14 * 3600 + 17 * 60) * 1000u, t) && t.tm_mday == 15 && t.tm_hour == 0 &&
        t.tm_min == 0 && t.tm_wday == 2);
  CHECK(r.c.panel_time(r.now + 18u * 86400 * 1000, t) && t.tm_year == 127 && t.tm_mon == 0 && t.tm_mday == 1);
  // Read again 2 minutes later, not before; a reply that isn't a time leaves the clock as it was.
  const uint32_t read_at = r.now;
  r.reply(COUNTER_13);
  std::string q;
  while ((q = r.next()) != "CC" && q != "(none)")
    if (q == "EI=0;EJ=14;Ca")
      r.reply(COUNT_2);
    else if (q.find("EJ=14;EC=") != std::string::npos)
      r.reply(EV_R383);
  CHECK(q == "CC" && r.now - read_at >= 120000);
  r.reply(EV_R383);
  CHECK(r.c.panel_time(r.now, t) && t.tm_mday == 14 && t.tm_hour == 9 && t.tm_min == 45);
}

static void t_set_clock() {
  static const char *SET_OK = "F2 08 20 00 00 00 00 54 FE B2";  // the panel's reply, to address 1 in the capture
  auto is_set = [](const Rig &r) { return r.req.size() > 6 && r.req[2] == 0x05 && r.req[4] == 0x45; };
  // The next clock request, reading or set, with everything else answered.
  auto next_clock = [](Rig &r) {
    for (int i = 0; i < 100; i++) {
      const std::string q = r.next();
      if (r.req[2] == 0x05)
        return true;
      if (q == "EI=0;EJ=14;Ca")
        r.reply(COUNT_2);
      else if (q.find("EJ=14;EC=") != std::string::npos)
        r.reply(EV_R383);
    }
    return false;
  };
  struct tm real{};
  real.tm_year = 126;
  real.tm_mon = 11;
  real.tm_mday = 26;
  real.tm_hour = 12;
  real.tm_min = 11;
  real.tm_sec = 24;
  real.tm_wday = 6;
  bool known = true;
  auto source = [&](struct tm &t) {
    t = real;
    return known;
  };

  {  // No source, the default: read, never set.
    Rig r;
    r.answer_clock = false;
    for (int i = 0; i < 4; i++) {
      CHECK(next_clock(r) && !is_set(r));
      r.reply(CLOCK_0943);
    }
  }
  {  // Off by days: set, byte for byte as captured on 26 Dec 2026, then read back.
    Rig r;
    r.answer_clock = false;
    r.c.set_time_source(source);
    CHECK(next_clock(r) && !is_set(r));
    r.reply(CLOCK_0943);
    CHECK(next_clock(r) && is_set(r));
    auto want = hex("00 00 05 02 45 43 F5 EC 32 36 31 32 32 36 31 32 31 31 32 34 36");
    want[1] = r.req[1];
    CHECK(r.req == want);
    r.reply(SET_OK);
    CHECK(r.c.take_clock_result() == "set, was 1045690 s slow" && r.c.take_clock_result().empty());
    const uint32_t set_at = r.now;
    CHECK(next_clock(r) && !is_set(r) && r.now - set_at < 1000);
    // Still off: something else set it. Not again for an hour.
    r.reply(CLOCK_0943);
    while (next_clock(r) && !is_set(r))
      r.reply(CLOCK_0943);
    CHECK(is_set(r) && r.now - set_at >= 3600000);
  }
  {  // The time isn't known yet, then it is; a set with no answer is decided again at the next reading.
    Rig r;
    r.answer_clock = false;
    r.c.set_time_source(source);
    known = false;
    CHECK(next_clock(r) && !is_set(r));
    r.reply(CLOCK_0943);
    CHECK(next_clock(r) && !is_set(r));
    known = true;
    r.reply(CLOCK_0943);
    CHECK(next_clock(r) && is_set(r));
    CHECK(next_clock(r) && !is_set(r));
    CHECK(r.c.take_clock_result() == "no answer");
    r.reply(CLOCK_0943);
    CHECK(next_clock(r) && is_set(r));
  }
  // A minute either way is left alone; more is not.
  struct Case {
    int day, h, m, s;
    bool set;
  };
  for (const Case &k : {Case{14, 9, 44, 14, false}, Case{14, 9, 42, 14, false}, Case{14, 9, 44, 15, true},
                        Case{14, 9, 42, 13, true}, Case{14, 10, 43, 14, true}}) {
    Rig r;
    r.answer_clock = false;
    real.tm_mday = k.day;
    real.tm_hour = k.h;
    real.tm_min = k.m;
    real.tm_sec = k.s;
    r.c.set_time_source(source);
    CHECK(next_clock(r) && !is_set(r));
    r.reply(CLOCK_0943);
    CHECK(next_clock(r) && is_set(r) == k.set);
  }
}

static void t_event_text() {
  auto names = [](uint16_t z) { return z == 13 ? std::string("Kitchen window") : std::string(); };
  AuiEvent a;
  AuiClient::parse_event("P1 12/11 08:03PM E401 U002", a);
  auto e = describe_event(a, names);
  CHECK(e.title == "Disarmed" && e.sub == "User 2" && e.kind == EventKind::OPEN_CLOSE);
  CHECK(e.code == "E401 · Open/close by user");
  AuiClient::parse_event("P1 12/11 08:01PM R401 U002", a);
  CHECK(describe_event(a, names).title == "Armed Away");
  AuiClient::parse_event("P1 12/11 09:27PM R383 Z013", a);
  e = describe_event(a, names);
  CHECK(e.title == "Sensor tamper restored" && e.sub == "Kitchen window · zone 13" && e.kind == EventKind::TROUBLE);
  AuiClient::parse_event("P1 12/11 09:27PM E134 Z003", a);
  e = describe_event(a, names);
  CHECK(e.title == "Entry/exit burglary" && e.sub == "Zone 3" && e.kind == EventKind::ALARM);
  AuiClient::parse_event("P1 12/11 09:27PM E110 Z001", a);
  CHECK(describe_event(a, names).title == "Fire alarm");
  AuiClient::parse_event("P1 12/11 09:27PM E150 Z008", a);
  CHECK(describe_event(a, names).title == "24-hour auxiliary alarm");
  AuiClient::parse_event("P1 12/11 09:30PM E406 U002", a);
  e = describe_event(a, names);
  CHECK(e.title == "Alarm cancelled" && e.kind == EventKind::ALARM);
  AuiClient::parse_event("P0 12/11 09:30PM E627 U000", a);
  e = describe_event(a, names);
  CHECK(e.kind == EventKind::SYSTEM && e.title == "Program mode entered" && e.sub.empty());
}

// Optional: every AUI reply in capture logs, decoded, to see nothing is missed.
static void sweep(const char *path) {
  std::ifstream in(path);
  std::string line;
  int replies = 0, zones = 0, events = 0;
  std::map<std::string, int> codes;
  while (std::getline(in, line)) {
    size_t p = line.find("(PANEL-->AUI) [");
    if (p == std::string::npos)
      continue;
    p = line.find("] ", p);
    auto f = hex(line.c_str() + p + 2);
    std::string d;
    for (uint8_t addr : {5, 6}) {
      if (!AuiClient::reply_data(f.data(), static_cast<int>(f.size()), addr, d))
        continue;
      replies++;
      AuiZone z;
      AuiEvent e;
      if (AuiClient::parse_zone(d, z))
        zones++;
      if (AuiClient::parse_event(d, e)) {
        events++;
        char k[8];
        snprintf(k, sizeof(k), "%c%03u", e.qual, e.code);
        codes[k]++;
      }
    }
  }
  std::printf("%s: %d replies, %d zone records, %d event records\n", path, replies, zones, events);
  for (auto &c : codes) {
    AuiEvent e;
    e.qual = c.first[0];
    e.code = static_cast<uint16_t>(atoi(c.first.c_str() + 1));
    auto ev = describe_event(e, [](uint16_t) { return std::string(); });
    std::printf("    %s x%d  %s\n", c.first.c_str(), c.second, ev.title.c_str());
  }
}

int main(int argc, char **argv) {
  struct {
    const char *name;
    void (*fn)();
  } tests[] = {
      {"frames", t_frames},
      {"requests encoded like a 6270", t_requests_encoded_like_a_6270},
      {"conversation", t_conversation},
      {"zones deleted or missed", t_zones_complete},
      {"cache and timeouts", t_cache_and_timeouts},
      {"event text", t_event_text},
      {"code check", t_code_check},
      {"sign-on", t_sign_on},
      {"leftover replies", t_leftover_replies},
      {"commands", t_commands},
      {"panel clock", t_clock},
      {"set the panel clock", t_set_clock},
  };
  for (auto &t : tests) {
    int before = failures;
    t.fn();
    std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", t.name);
  }
  for (int i = 1; i < argc; i++)
    sweep(argv[i]);
  std::printf(failures ? "%d check(s) failed\n" : "all passed\n", failures);
  return failures ? 1 : 0;
}
