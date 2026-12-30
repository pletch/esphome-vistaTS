// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the GNU Lesser General Public License v2.1.
// See COPYING.LESSER in the project root for details.

#include "vista_touchscreen.h"

#include <algorithm>
#include <cinttypes>
#include <cstring>
#include <ctime>

#include "esphome/components/ota/ota_backend.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include "ecp_bus/constants.h"
#include "ecp_bus/ecp_log.h"
#include "event_text.h"
#include "ecp_bus/helper_enums.h"
#include "ecp_bus/helper_structs.h"

namespace esphome::vista_touchscreen {

static const char *const TAG = "vista_ts";
static constexpr uint32_t ADDRESS_KEY = 0x76544101;  // the AUI address chosen in Tools, one byte
// The four addresses a Vista-20P gives touchscreens (*189).
static bool valid_address_(uint8_t a) { return a == 1 || a == 2 || a == 5 || a == 6; }

// How often loop() logs the frame counts.
static constexpr uint32_t K_SUMMARY_INTERVAL_MS = 30000;
// Lines kept for Tools -> Bus diagnostics.
static constexpr size_t K_RECENT_LINES = 40;

// Suspends the bus tasks and the receive task while OTA has the flash cache
// off, the same way vista_alarm_panel does.
struct VistaTouchscreen::OTAGuard : public ota::OTAGlobalStateListener {
  VistaTouchscreen *owner{nullptr};

  void on_ota_global_state(ota::OTAState state, float, uint8_t, ota::OTAComponent *) override {
    if (owner == nullptr)
      return;
    if (state == ota::OTA_STARTED) {
      ESP_LOGI(TAG, "OTA start: suspending bus tasks");
      // Consumer first, then the bus task feeding it.
      if (owner->receive_task_handle_ != nullptr) {
        vTaskSuspend(owner->receive_task_handle_);
        taskYIELD();
      }
      owner->bus_.suspend_monitor();
      owner->bus_.suspend_rx_tx();
    } else if (state == ota::OTA_COMPLETED || state == ota::OTA_ABORT || state == ota::OTA_ERROR) {
      ESP_LOGI(TAG, "OTA end: resuming bus tasks");
      owner->bus_.resume_tasks();
      if (owner->receive_task_handle_ != nullptr)
        vTaskResume(owner->receive_task_handle_);
    }
  }
};

// Sends the bus code's log lines to ESPHome's logger, under their own tags.
static void bus_log_hook(EcpLogLevel level, const char *tag, int line, const char *format, va_list args) {
  static constexpr int LEVELS[] = {ESPHOME_LOG_LEVEL_ERROR, ESPHOME_LOG_LEVEL_WARN, ESPHOME_LOG_LEVEL_INFO,
                                   ESPHOME_LOG_LEVEL_DEBUG};
  esp_log_vprintf_(LEVELS[static_cast<int>(level)], tag, line, format, args);
}
// Set before main() so nothing is lost: some of these lines come before setup().
[[maybe_unused]] static const bool BUS_LOG_HOOKED = (ecp_set_log_hook(bus_log_hook), true);

void VistaTouchscreen::setup() {
  // Not in raw_dump mode: there are no bus tasks, and suspending a null handle would suspend
  // the OTA's own task.
  if (!raw_dump_) {
    ota_guard_ = new OTAGuard();
    ota_guard_->owner = this;
    ota::get_global_ota_callback()->add_global_state_listener(ota_guard_);
  }

  // F7 keypad frames and F2 AUI frames, receive task -> loop().
  frames_ = xQueueCreate(16, sizeof(RawFrame));
  // An address chosen in Tools wins over the YAML's until a factory reset clears it.
  yaml_address_ = address_;
  address_pref_ = global_preferences->make_preference<uint8_t>(ADDRESS_KEY, true);
  uint8_t saved = 0;
  if (address_pref_.load(&saved) && valid_address_(saved))
    address_ = saved;
  aui_.set_address(address_);
  {
    std::vector<uint8_t> parts;
    for (const auto &p : model_.partitions)
      parts.push_back(p.number);
    aui_.set_partitions(parts);
  }
  load_zone_cache_();
  // Each touchscreen address has its own sequence byte, as vistaECP's AUIManager keeps it:
  // the address in the low 5 bits, bit 5 set, then +0x40 per write. Keys clear bit 5: see send_().
  sequence_ = 0x20 | address_;

  if (raw_dump_) {
    raw_.begin(uart_num_, rx_pin_, invert_rx_);
    last_summary_ms_ = millis();
    return;
  }

  // Consumer before producer, as in vista_alarm_panel.
  xTaskCreate(receive_task_start_, "vista_ts_rx", K_PROCESS_RX_TASK_STACK_SIZE, static_cast<void *>(this), 10,
              &receive_task_handle_);

  // No monitor UART: a touchscreen needs only the yellow wire for what the
  // panel sends, and the green wire for its own replies.
  bus_.set_line_inversion(invert_rx_, true);  // no monitor UART here
  bus_.begin(uart_num_, rx_pin_, tx_pin_);

  last_summary_ms_ = millis();
}

bool VistaTouchscreen::set_aui_address(uint8_t address) {
  if (!valid_address_(address))
    return false;
  pending_address_ = address == address_ ? 0 : address;
  address_pref_.save(&address);
  global_preferences->sync();
  ESP_LOGI(TAG, "AUI address %u chosen in Tools%s", address, pending_address_ ? "; moving when the bus is quiet" : "");
  return true;
}

void VistaTouchscreen::loop() {
  if (raw_dump_) {
    raw_.loop();
    return;
  }
  const uint32_t now = millis();
  print_early_();
  // Move to an address chosen in Tools once nothing is on its way: no keys sent in the last 3 s
  // (the bus sends within a poll cycle, retries included), no AUI answer awaited, no code check
  // and no walk-test prompt pending. Until then everything stays at the old address.
  if (pending_address_ != 0 && now - last_send_ms_ > 3000 && !aui_.busy() && !code_done_ && walk_asked_ms_ == 0) {
    ESP_LOGI(TAG, "Now at AUI address %u (was %u)", pending_address_, address_);
    note_("Now at address " + std::to_string(pending_address_));
    address_ = pending_address_;
    sequence_ = 0x20 | address_;
    aui_.set_address(address_);
    pending_address_ = 0;
  }
  RawFrame raw;
  while (xQueueReceive(frames_, &raw, 0) == pdTRUE) {
    if (raw.bytes[0] == 0xF2) {
      aui_.on_f2(raw.bytes, raw.len, now);
      continue;
    }
    if (raw.bytes[0] == 0xF8) {
      uint8_t map[PanelDecoder::FAULT_MAP_BYTES];
      if (PanelDecoder::decode_fault_map(raw.bytes, raw.len, map)) {
        if (!fault_map_logged_)
          ESP_LOGI(TAG, "The panel sends its zone fault map (F8): zones open and close by it");
        fault_map_logged_ = true;
        decoder_.on_fault_map(map, now);
      }
      continue;
    }
    F7Flags f;
    if (!PanelDecoder::decode(raw.bytes, raw.len, f))
      continue;
    const std::string before1 = model_.lcd_line1, before2 = model_.lcd_line2;
    decoder_.on_f7(f, now);
    if (program_mode_ && !f.program_mode)
      aui_.sign_on();
    program_mode_ = f.program_mode;
    if (walk_asked_ms_ != 0 && now - walk_asked_ms_ < 10000 && f.line1.find("0=Walk") != std::string::npos) {
      walk_asked_ms_ = 0;
      send_(nullptr, "0");
    } else if (walk_asked_ms_ != 0 && now - walk_asked_ms_ >= 10000) {
      walk_asked_ms_ = 0;
    }
    model_.bus.frames++;
    if (model_.lcd_line1 != before1 || model_.lcd_line2 != before2)
      note_("Display: " + f.line1 + " / " + f.line2);
    ESP_LOGV(TAG, "Beeps: %u", f.beeps);
    // "Hit * for faults": the panel shows nothing more until someone presses *. The keypads
    // vistaECP emulates answer it the same way, so the zone list fills in.
    if (transmit_ && f.system_flag && f.line2.find(" * ") != std::string::npos && now - last_hit_star_ms_ > 5000) {
      last_hit_star_ms_ = now;
      send_(nullptr, "*");
    }
  }
  if (fault_map_lost_.exchange(false))
    decoder_.forget_fault_map(now);
  decoder_.tick(now);
  update_clock_();
  aui_loop_(now);
  if (model_.bus.errors != total_errors_ || model_.bus.polls != total_polls_) {
    model_.bus.errors = total_errors_;
    model_.bus.polls = total_polls_;
    // Not a version bump on its own: polls arrive every 250 ms and the screens needn't redraw for them.
  }

  const bool now_connected = bus_.connected();
  if (now_connected != model_.panel_connected) {
    model_.panel_connected = now_connected;
    model_.version++;
  }
  if (now_connected != last_connected_) {
    last_connected_ = now_connected;
    if (now_connected) {
      ESP_LOGI(TAG, "Panel data received");
      aui_.sign_on();  // the panel may have restarted
    } else {
      ESP_LOGW(TAG, "No panel data for 30 s: is the bus connected?");
      decoder_.forget_fault_map(now);  // zones may change unseen
    }
  }

  if (now - last_summary_ms_ >= K_SUMMARY_INTERVAL_MS) {
    last_summary_ms_ = now;
    log_summary_();
  }
}

void VistaTouchscreen::dump_config() {
  ESP_LOGCONFIG(TAG, "Vista touchscreen:");
  early_print_ = 0;  // also called when a log connects
  ESP_LOGCONFIG(TAG, "  Bus RX (yellow): GPIO%d%s", rx_pin_, invert_rx_ ? "" : " (interface inverts; UART does not)");
  ESP_LOGCONFIG(TAG, "  Bus TX (green): GPIO%d", tx_pin_);
  ESP_LOGCONFIG(TAG, "  UART: %d", uart_num_);
  ESP_LOGCONFIG(TAG, "  Address: %u%s", address_, address_ != yaml_address_ ? " (set in Tools)" : "");
#ifndef LEGACY_SE_PROTOCOL
  ESP_LOGCONFIG(TAG, "  Protocol: Vista 20P");
#else
  ESP_LOGCONFIG(TAG, "  Protocol: Vista SE (legacy)");
#endif
  if (raw_dump_)
    ESP_LOGCONFIG(TAG, "  RAW DUMP: bytes are logged, the panel is not followed");
  ESP_LOGCONFIG(TAG, "  Set panel clock: %s", sets_clock_ ? "yes" : "no");
  ESP_LOGCONFIG(TAG, "  Transmit: %s", transmit_ ? "on (keys at this address)" : "off (listen only)");
  for (const auto &p : model_.partitions)
    ESP_LOGCONFIG(TAG, "  Partition %u", p.number);
  ESP_LOGCONFIG(TAG, "  Zones: %u (%u named in YAML)", static_cast<unsigned>(model_.zones.size()),
                static_cast<unsigned>(yaml_zones_.size()));
}

void VistaTouchscreen::receive_task_start_(void *arg) { static_cast<VistaTouchscreen *>(arg)->receive_task_(); }

void VistaTouchscreen::receive_task_() {
  // Let the bus task start before reading, as vista_alarm_panel does.
  vTaskDelay(pdMS_TO_TICKS(250));

  char payload[sizeof(ReceivedPacket::payload)];
  int len = 0;
  int type = 0;
  int source = 0;
  while (true) {
    if (!bus_.read_packet(payload, len, type, source, true))
      continue;
    if (type == -1)
      break;  // stop() sentinel
    count_(payload, len, type, source);
  }

  receive_task_handle_ = nullptr;
  vTaskDelete(nullptr);
}

void VistaTouchscreen::log_bad_(const char *what, const char *payload, int len, int type, int source) {
  bad_total_++;
  const uint32_t n = n_early_.load(std::memory_order_relaxed);
  if (n < MAX_EARLY) {
    EarlyPacket &e = early_[n];
    e.ms = millis();
    e.what = what;
    e.type = static_cast<uint8_t>(type);
    e.source = static_cast<uint8_t>(source);
    e.len = static_cast<uint8_t>(std::max(0, std::min(len, static_cast<int>(sizeof(e.bytes)))));
    memcpy(e.bytes, payload, e.len);
    n_early_.store(n + 1, std::memory_order_release);  // whole before loop() may read it
  }
  constexpr uint32_t MAX_LINES = 40;  // a dead or noisy bus must not flood the log
  if (n_bad_logged_++ >= MAX_LINES)
    return;
  len = std::min(len, 48);
  ESP_LOGD(TAG, "%s: type %d source %02X: %s", what, type, static_cast<unsigned>(source & 0xFF),
           PanelDecoder::log_text(reinterpret_cast<const uint8_t *>(payload), len).c_str());
}

// One line per loop(), so a long list doesn't overrun the log connection.
void VistaTouchscreen::print_early_() {
  if (early_print_ < 0)
    return;
  const uint32_t n = n_early_.load(std::memory_order_acquire);
  if (early_print_ == 0) {
    ESP_LOGD(TAG, "Damaged or unknown packets since the restart %.3f s ago: %" PRIu32 "%s", millis() / 1000.0f,
             bad_total_.load(), n == MAX_EARLY ? ", the first 40:" : "");
  } else {
    const EarlyPacket &e = early_[early_print_ - 1];
    ESP_LOGD(TAG, "  at %.3f s: %s: type %u source %02X: %s", e.ms / 1000.0f, e.what, e.type, e.source,
             PanelDecoder::log_text(e.bytes, e.len).c_str());
  }
  early_print_ = static_cast<uint32_t>(early_print_) < n ? early_print_ + 1 : -1;
}

// Tally one received frame.  The bus layer sets 'source' to 0xCF on a checksum
// failure and, for F6 polls to the touchscreen addresses 1/2/5/6, to 0xF2; the
// header byte in payload[0] is the reliable way to tell frames apart.
void VistaTouchscreen::count_(const char *payload, int len, int type, int source) {
  if (source == static_cast<int>(PacketType::CHKSUM_FAIL)) {
    n_chksum_++;
    total_errors_++;
    if (len >= 1 && static_cast<uint8_t>(payload[0]) == 0xF8)
      fault_map_lost_ = true;  // it may have been a zone fault map
    log_bad_("Bad checksum", payload, len, type, source);
    return;
  }
  if (type != 0 || len < 1) {
    n_other_++;
    log_bad_("Other packet", payload, len, type, source);
    return;
  }

  ESP_LOGV(TAG, "rx %02X len %d source %02X", static_cast<uint8_t>(payload[0]), len, source);

  switch (static_cast<uint8_t>(payload[0])) {
    case 0xF7: {
      n_f7_++;
      RawFrame raw;
      raw.len = len < static_cast<int>(sizeof(raw.bytes)) ? len : static_cast<int>(sizeof(raw.bytes));
      memcpy(raw.bytes, payload, raw.len);
      // Never wait: the bus must be drained. A full queue drops the frame; the next one,
      // a few seconds later, says the same or newer.
      xQueueSend(frames_, &raw, 0);
      break;
    }
    case 0xF2: {
      n_f2_++;
      // AUI replies and broadcasts; the shortest (a poll tag) carry nothing for the client.
      if (len < 9)
        break;
      RawFrame raw;
      raw.len = len < static_cast<int>(sizeof(raw.bytes)) ? len : static_cast<int>(sizeof(raw.bytes));
      memcpy(raw.bytes, payload, raw.len);
      xQueueSend(frames_, &raw, 0);
      break;
    }
    case 0xF6:
      n_f6_++;
      total_polls_++;
      if (len >= 2 && static_cast<uint8_t>(payload[1]) == address_)
        n_f6_ours_++;
      break;
    case 0xF8: {
      n_f8_++;
      // The bus layer tags a whole F8 frame with its header; a bad checksum is caught above.
      if (source != 0xF8) {
        fault_map_lost_ = true;
        break;
      }
      uint8_t map[PanelDecoder::FAULT_MAP_BYTES];
      if (!PanelDecoder::decode_fault_map(reinterpret_cast<const uint8_t *>(payload), len, map))
        break;
      RawFrame raw;
      raw.len = len;
      memcpy(raw.bytes, payload, raw.len);
      if (xQueueSend(frames_, &raw, 0) != pdTRUE)
        fault_map_lost_ = true;
      break;
    }
    case 0xF9:
      n_f9_++;
      break;
    case 0xFA:
    case 0xFB:
      n_fa_fb_++;
      break;
    default:
      n_other_++;
      log_bad_("Other packet", payload, len, type, source);
      break;
  }
}

// ---- Commands -----------------------------------------------------------------------------
//
// The Vista-20P keypad commands: code + 1 Off, 2 Away, 3 Stay, 33 Night-Stay, 7 Instant (Stay
// with no entry delay), 4 Maximum (Away with no entry delay), 6 + zone(s) Bypass, 9 Chime,
// 5 Test. All go out as one keypad reply at this device's address.

bool VistaTouchscreen::can_send_() {
  if (!transmit_) {
    ESP_LOGW(TAG, "Not sent: transmit is off (Phase 2, listen only)");
    note_("Not sent: transmit is off");
    return false;
  }
  if (!bus_.connected()) {
    ESP_LOGW(TAG, "Not sent: no panel data");
    return false;
  }
  return true;
}

bool VistaTouchscreen::send_(const char *code, const char *keys, bool hide) {
  if (!can_send_())
    return false;
  char buf[sizeof(SendPacket::payload)];
  size_t n = 0;
  if (code != nullptr) {
    for (int i = 0; i < 4; i++) {
      if (code[i] < '0' || code[i] > '9') {
        ESP_LOGW(TAG, "Not sent: the code must be 4 digits");
        return false;
      }
    }
    memcpy(buf, code, 4);
    n = 4;
  }
  size_t k = strlen(keys);
  if (n + k > sizeof(buf)) {
    ESP_LOGW(TAG, "Not sent: %u keys is too many for one reply", static_cast<unsigned>(n + k));
    return false;
  }
  memcpy(buf + n, keys, k);
  n += k;
  // Keys have bit 5 of the first byte clear; AUI queries have it set (6270 captures: keys go out
  // as 05, 45, 85 or C5 at address 5, queries as 25..E5).  The count in the top bits is shared.
  const bool ok = bus_.write(buf, static_cast<int>(n), address_, sequence_ & ~0x20);
  last_send_ms_ = millis();
  memset(buf, 0, sizeof(buf));
  if (ok)
    sequence_ += 0x40;
  // The code is never logged: four dots stand in for it.
  std::string shown = code != nullptr ? "\u2022\u2022\u2022\u2022 " : "";
  for (const char *c = keys; *c != 0; c++) {
    if (hide && *c >= '0' && *c <= '9')
      shown += "\u2022";
    else
      shown += *c;
  }
  ESP_LOGI(TAG, "%s keys %s", ok ? "Sent" : "Send queue full, dropped", shown.c_str());
  note_(std::string(ok ? "Sent: " : "Dropped: ") + shown);
  return ok;
}

void VistaTouchscreen::arm(uint8_t partition, vista_ts_ui::ArmMode mode, bool instant, const char *code) {
  using vista_ts_ui::ArmMode;
  // Stay without a code goes as the 6270's Security screen sends it. With one it goes as keys, code + 3,
  // so the panel checks the code: that command has no place for it.
  if (partition == 1 && mode == ArmMode::STAY && !instant && code == nullptr && !program_mode_) {
    if (can_send_()) {
      aui_.start_arm_stay();
      ESP_LOGI(TAG, "Arm stay command queued");
      note_("Arm stay");
    }
    return;
  }
  const char *keys = "2";
  if (mode == ArmMode::AWAY)
    keys = instant ? "4" : "2";
  else if (mode == ArmMode::STAY)
    keys = instant ? "7" : "3";
  else
    keys = "33";
  if (code == nullptr) {
    // Quick arm: # and the arm key, no code. The 6270 arms this way; the panel logs user 0.
    std::string quick = std::string("#") + keys;
    send_(nullptr, quick.c_str());
    return;
  }
  // The panel says nothing to a wrong code sent as keys, so it is asked to check the code first (as a
  // 6270 does for its setup menu); then the keys go, and its event log shows who armed.
  if (arm_checking_ || !can_send_())
    return;
  for (int i = 0; i < 4; i++) {
    if (code[i] < '0' || code[i] > '9') {
      ESP_LOGW(TAG, "Not sent: the code must be 4 digits");
      return;
    }
  }
  arm_checking_ = true;
  memcpy(arm_code_, code, 4);
  arm_keys_ = keys;
  arm_asked_part_ = partition;
  check_code(partition, code, [this](vista_ts_ui::CodeCheck r) { arm_checked_(r); });
}

void VistaTouchscreen::arm_checked_(vista_ts_ui::CodeCheck r) {
  if (!arm_checking_)
    return;  // disarmed meanwhile
  arm_checking_ = false;
  if (r == vista_ts_ui::CodeCheck::REFUSED) {
    model_.code_refusals++;
    model_.version++;
  } else if (send_(arm_code_, arm_keys_)) {
    // Without an answer the keys go too: the panel checks the code again itself.
    arm_asked_ms_ = millis();
  }
  memset(arm_code_, 0, sizeof(arm_code_));
}

void VistaTouchscreen::disarm(uint8_t partition, const char *code) {
  arm_checking_ = false;  // an arm still waiting for its code check is dropped
  memset(arm_code_, 0, sizeof(arm_code_));
  if (partition == 1 && code != nullptr && !program_mode_) {
    if (can_send_() && aui_.start_disarm(code)) {
      ESP_LOGI(TAG, "Disarm command queued");
      note_("Disarm: \u2022\u2022\u2022\u2022");
    }
    return;
  }
  send_(code, "1");
}

void VistaTouchscreen::bypass(uint8_t partition, const std::vector<uint16_t> &zones, const char *code) {
  // Code + 6 + each zone as 2 digits (3 above 99). One reply holds 24 keys, so a long list is sent
  // in several; each starts with the code again, as someone at a keypad would type it.
  std::string keys = "6";
  auto flush = [&]() {
    if (keys.size() > 1)
      send_(code, keys.c_str());
    keys = "6";
  };
  for (uint16_t z : zones) {
    char num[5];
    snprintf(num, sizeof(num), z > 99 ? "%03u" : "%02u", z);
    if (4 + keys.size() + strlen(num) > sizeof(SendPacket::payload))
      flush();
    keys += num;
  }
  flush();
}

bool VistaTouchscreen::console_key(uint8_t partition, char key) {
  const char keys[2] = {key, 0};
  return send_(nullptr, keys, true);
}

void VistaTouchscreen::panic(uint8_t partition, vista_ts_ui::PanicType type) {
  const char key = panic_keys_[static_cast<int>(type)];
  if (key == 0) {
    ESP_LOGW(TAG, "Panic not sent: no panic key set for this type in YAML (panic_keys)");
    note_("Panic not sent: no key set");
    return;
  }
  const char keys[2] = {key, 0};
  send_(nullptr, keys);
}

void VistaTouchscreen::chime(uint8_t partition, const char *code) { send_(code, "9"); }

// Code + 5 makes a Vista-20P ask "1=Dial, 0=Walk" (Dec 2026 capture); Tools > System test is the
// walk test, so 0 follows when the question shows.
void VistaTouchscreen::test_mode(uint8_t partition, const char *code) {
  if (send_(code, "5"))
    walk_asked_ms_ = millis();
}

void VistaTouchscreen::note_(const std::string &line) {
  char stamp[16];
  const uint32_t s = millis() / 1000;
  snprintf(stamp, sizeof(stamp), "%02u:%02u:%02u ", static_cast<unsigned>(s / 3600 % 24),
           static_cast<unsigned>(s / 60 % 60), static_cast<unsigned>(s % 60));
  auto &recent = model_.bus.recent;
  recent.insert(recent.begin(), stamp + line);
  if (recent.size() > K_RECENT_LINES)
    recent.pop_back();
  model_.version++;
}

// The header clock and date: the panel's own clock, read over the AUI every 2 minutes. Until it has
// been read (or with transmit off) the system time, once something (SNTP, or ESPHome's time
// component) has set it.
void VistaTouchscreen::update_clock_() {
  const uint32_t now = millis();
  if (now - last_clock_ms_ < 1000)
    return;
  last_clock_ms_ = now;
  struct tm tm;
  const bool panel = aui_.panel_time(now, tm);
  if (panel && !clock_logged_) {
    clock_logged_ = true;
    ESP_LOGI(TAG, "Panel clock: %04d-%02d-%02d %02d:%02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec);
  }
  if (!panel) {
    const time_t t = ::time(nullptr);
    if (localtime_r(&t, &tm) == nullptr || tm.tm_year < 2024 - 1900)
      return;
  }
  static const char *const DAYS[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
  static const char *const MONTHS[] = {"January", "February", "March",     "April",   "May",      "June",
                                       "July",    "August",   "September", "October", "November", "December"};
  char clock[12], date[40];
  snprintf(clock, sizeof(clock), "%d:%02d %s", tm.tm_hour % 12 == 0 ? 12 : tm.tm_hour % 12, tm.tm_min,
           tm.tm_hour < 12 ? "AM" : "PM");
  snprintf(date, sizeof(date), "%s, %s %d", DAYS[tm.tm_wday], MONTHS[tm.tm_mon], tm.tm_mday);
  if (model_.clock != clock || model_.date != date) {
    model_.clock = clock;
    model_.date = date;
    model_.month = tm.tm_mon + 1;
    model_.day = tm.tm_mday;
    model_.hour = static_cast<int8_t>(tm.tm_hour);
    model_.version++;
  }
}

#ifdef USE_TIME
void VistaTouchscreen::set_panel_clock_source(time::RealTimeClock *rtc) {
  sets_clock_ = true;
  aui_.set_time_source([rtc](struct tm &out) {
    const ESPTime t = rtc->now();
    if (!t.is_valid())
      return false;  // SNTP or Home Assistant hasn't given the time yet
    out = {};
    out.tm_year = t.year - 1900;
    out.tm_mon = t.month - 1;
    out.tm_mday = t.day_of_month;
    out.tm_hour = t.hour;
    out.tm_min = t.minute;
    out.tm_sec = t.second;
    out.tm_wday = t.day_of_week - 1;  // ESPTime counts from 1, Sunday
    return true;
  });
}
#endif

// ---- AUI: zone names and the event log ---------------------------------------------------

void VistaTouchscreen::check_code(uint8_t partition, const char *code,
                                  std::function<void(vista_ts_ui::CodeCheck)> done) {
  if (!transmit_ || !bus_.connected() || program_mode_ || code_done_ || !aui_.start_code_check(code)) {
    done(vista_ts_ui::CodeCheck::NO_ANSWER);
    return;
  }
  code_done_ = std::move(done);
  note_("Code check: \u2022\u2022\u2022\u2022");
}

void VistaTouchscreen::aui_loop_(uint32_t now) {
  // Arming, disarming and alarms add to the event log: look soon rather than at the next minute.
  if (last_states_.size() != model_.partitions.size())
    last_states_.assign(model_.partitions.size(), vista_ts_ui::PartitionState::DISARMED);
  for (size_t i = 0; i < model_.partitions.size(); i++) {
    if (model_.partitions[i].state != last_states_[i]) {
      last_states_[i] = model_.partitions[i].state;
      aui_.check_events_soon(now);
    }
  }

  // The wait for an answer starts once the request has gone out, not while it is queued: asking again
  // then would send it twice, and the second answer would be taken for the next question's.
  if (bus_.connected() && bus_.send_pending())
    aui_.still_queued(now);

  // Queries go out only with transmit on, and never while the installer is programming.
  std::vector<uint8_t> req;
  if (transmit_ && bus_.connected() && !program_mode_ && aui_.next_request(now, req)) {
    if (bus_.writedirect(reinterpret_cast<const char *>(req.data()), static_cast<int>(req.size()), address_, sequence_))
      sequence_ += 0x40;
    last_send_ms_ = now;
    std::fill(req.begin(), req.end(), 0);  // a code check carries a code
  }

  const std::string signed_on = aui_.take_sign_on_result();
  if (!signed_on.empty())
    ESP_LOGI(TAG, "Sign-on at address %u: %s", address_, signed_on.c_str());
  const std::string clock_set = aui_.take_clock_result();
  if (!clock_set.empty()) {
    ESP_LOGI(TAG, "Set panel clock: %s", clock_set.c_str());
    note_("Set panel clock: " + clock_set);
  }
  const std::string result = aui_.take_command_result();
  if (!result.empty()) {
    ESP_LOGI(TAG, "Arm/disarm command: %s", result.c_str());
    note_("Panel: " + result);
    if (result == "refused") {
      model_.code_refusals++;
      model_.version++;
    }
  }
  // The panel arms within 2 s of code + key (Dec 2026) and shows nothing when it won't. Still disarmed
  // and ready after 4 s: the screen says so. Not ready is shown as such already.
  if (arm_asked_ms_ != 0) {
    const auto *p = model_.partition(arm_asked_part_);
    if (p == nullptr || p->state != vista_ts_ui::PartitionState::DISARMED || !bus_.connected()) {
      arm_asked_ms_ = 0;
    } else if (now - arm_asked_ms_ > 4000) {
      arm_asked_ms_ = 0;
      if (p->ready) {
        ESP_LOGW(TAG, "Not armed 4 s after code + arm key");
        model_.arm_failures++;
        model_.version++;
      }
    }
  }

  // A code check's answer.
  if (code_done_) {
    vista_ts_ui::CodeCheck r = vista_ts_ui::CodeCheck::NO_ANSWER;
    bool known = true;
    switch (aui_.take_code_result()) {
      case AuiCodeResult::MASTER:
        r = vista_ts_ui::CodeCheck::MASTER;
        break;
      case AuiCodeResult::USER:
        r = vista_ts_ui::CodeCheck::USER;
        break;
      case AuiCodeResult::REFUSED:
        r = vista_ts_ui::CodeCheck::REFUSED;
        break;
      case AuiCodeResult::NO_ANSWER:
        break;
      case AuiCodeResult::NONE:
        known = program_mode_ || !transmit_;  // nothing can go out now: say so rather than wait
        break;
    }
    if (known) {
      auto done = std::move(code_done_);
      code_done_ = nullptr;
      ESP_LOGI(TAG, "Code check: %s",
               r == vista_ts_ui::CodeCheck::MASTER    ? "master"
               : r == vista_ts_ui::CodeCheck::USER    ? "user"
               : r == vista_ts_ui::CodeCheck::REFUSED ? "refused"
                                                      : "no answer");
      done(r);
    }
  }

  if (aui_.zones_version() != aui_zones_seen_) {
    aui_zones_seen_ = aui_.zones_version();
    merge_zones_();
    save_zone_cache_();
  }
  if (aui_.events_version() != aui_events_seen_) {
    aui_events_seen_ = aui_.events_version();
    rebuild_events_();
  }
}

// Names and types from the panel's table. Only wired, expander and wireless zones are zones on the screens;
// key fob buttons, keypad panics and devices (100 and up) are left out. Zone states are kept.
void VistaTouchscreen::merge_zones_() {
  size_t added = 0, named = 0, removed = 0;
  std::vector<uint16_t> keep = yaml_zones_;
  for (const auto &a : aui_.zones()) {
    // Type 4, unsupervised wireless, hasn't been seen: not added, but one the display named stays.
    if (a.is_zone() || a.input == 4)
      keep.push_back(a.number);
    if (!a.is_zone())
      continue;
    const std::string name = a.name.empty() ? "Zone " + std::to_string(a.number) : PanelDecoder::tidy_name(a.name);
    bool yaml = false;
    for (uint16_t y : yaml_zones_)
      yaml |= y == a.number;
    vista_ts_ui::Zone *z = nullptr;
    for (auto &m : model_.zones)
      if (m.number == a.number)
        z = &m;
    if (z == nullptr) {
      decoder_.add_zone(a.number, a.partition, name, PanelDecoder::zone_type(a.type, name));
      z = &model_.zones.back();
      added++;
    } else if (!yaml) {
      z->name = name;
      z->type = PanelDecoder::zone_type(a.type, name);
      z->partition = a.partition;
      named++;
    }
    // A YAML zone keeps its name and icon, but the panel's type still says what the zone does.
    z->panel_type = a.type;
  }
  // Zones deleted from the panel's programming go. Not after a download with gaps: one that is missing
  // may only have gone unanswered.
  if (aui_.zones_complete())
    removed = decoder_.keep_zones(keep);
  std::sort(model_.zones.begin(), model_.zones.end(),
            [](const vista_ts_ui::Zone &x, const vista_ts_ui::Zone &y) { return x.number < y.number; });
  ESP_LOGI(TAG, "Zone table from the panel (config %d%s): %u added, %u renamed, %u removed", aui_.config_counter(),
           aui_.zones_complete() ? "" : ", incomplete", static_cast<unsigned>(added), static_cast<unsigned>(named),
           static_cast<unsigned>(removed));
  rebuild_events_();  // event lines name zones
  model_.version++;
}

void VistaTouchscreen::rebuild_events_() {
  auto zone_name = [this](uint16_t n) -> std::string {
    const vista_ts_ui::Zone *z = model_.zone(n);
    if (z != nullptr)
      return z->name;
    for (const auto &a : aui_.zones())
      if (a.number == n && !a.name.empty())
        return PanelDecoder::tidy_name(a.name);
    return "";
  };
  model_.events.clear();
  for (const auto &e : aui_.events())
    model_.events.push_back(describe_event(e, zone_name));
  model_.version++;
}

// The zone table, kept in flash so names show at once after a restart; read again only when the
// panel's config counter says its programming changed.
namespace {
struct ZoneCache {
  int16_t counter;
  uint8_t count;
  struct {
    uint16_t number;
    uint8_t type, input, partition;
    char name[24];
  } z[64];
};
constexpr uint32_t ZONE_CACHE_KEY = 0x76547A01;  // layout 1 of ZoneCache
}  // namespace

void VistaTouchscreen::load_zone_cache_() {
  zone_cache_pref_ = global_preferences->make_preference<ZoneCache>(ZONE_CACHE_KEY, true);
  auto *c = new ZoneCache();
  if (zone_cache_pref_.load(c) && c->count <= 64) {
    std::vector<AuiZone> zones;
    for (uint8_t i = 0; i < c->count; i++) {
      AuiZone a;
      a.number = c->z[i].number;
      a.type = c->z[i].type;
      a.input = c->z[i].input;
      a.partition = c->z[i].partition;
      a.name.assign(c->z[i].name, strnlen(c->z[i].name, sizeof(c->z[i].name)));
      zones.push_back(a);
    }
    aui_.set_cached_zones(c->counter, zones);
    ESP_LOGD(TAG, "Zone table from flash: %u entries (config %d)", c->count, c->counter);
  }
  delete c;
}

void VistaTouchscreen::save_zone_cache_() {
  if (aui_.config_counter() < 0 || !aui_.zones_complete())
    return;  // loaded from flash, nothing new; or a table with gaps, to be read again
  auto *c = new ZoneCache();
  c->counter = static_cast<int16_t>(aui_.config_counter());
  for (const auto &a : aui_.zones()) {
    if (c->count == 64)
      break;
    auto &e = c->z[c->count++];
    e.number = a.number;
    e.type = a.type;
    e.input = a.input;
    e.partition = a.partition;
    strncpy(e.name, a.name.c_str(), sizeof(e.name));
  }
  zone_cache_pref_.save(c);
  global_preferences->sync();
  delete c;
}

void VistaTouchscreen::log_summary_() {
  n_bad_logged_ = 0;
  ESP_LOGD(TAG,
           "Last %" PRIu32 " s: F7 keypad %" PRIu32 ", F2 AUI %" PRIu32 ", F6 polls %" PRIu32 " (ours %" PRIu32
           "), F8 %" PRIu32 ", F9 %" PRIu32 ", FA/FB %" PRIu32 ", checksum fail %" PRIu32 ", other %" PRIu32,
           K_SUMMARY_INTERVAL_MS / 1000, n_f7_.exchange(0), n_f2_.exchange(0), n_f6_.exchange(0),
           n_f6_ours_.exchange(0), n_f8_.exchange(0), n_f9_.exchange(0), n_fa_fb_.exchange(0), n_chksum_.exchange(0),
           n_other_.exchange(0));
  auto &s = bus_.send_stats;
  const uint32_t sends = s.sends.exchange(0);
  if (sends != 0) {
    ESP_LOGD(TAG,
             "Sends %" PRIu32 " (%" PRIu32 " bytes), no echo %" PRIu32 "; stray on Yellow: %" PRIu32 " events, %" PRIu32
             " bytes during, %" PRIu32 " bytes after; %" PRIu32 " events queued before",
             sends, s.bytes_sent.exchange(0), s.no_echo.exchange(0), s.stray_events.exchange(0),
             s.stray_bytes.exchange(0), s.late_bytes.exchange(0), s.events_before.exchange(0));
  }
}

}  // namespace esphome::vista_touchscreen
