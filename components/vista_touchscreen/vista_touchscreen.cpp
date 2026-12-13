// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the GNU Lesser General Public License v2.1.
// See COPYING.LESSER in the project root for details.

#include "vista_touchscreen.h"

#include <cinttypes>

#include "esphome/components/ota/ota_backend.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include "constants.h"
#include "helper_enums.h"
#include "helper_structs.h"

namespace esphome::vista_touchscreen {

static const char *const TAG = "vista_ts";

// How often loop() logs the frame counts.
static constexpr uint32_t K_SUMMARY_INTERVAL_MS = 30000;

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

void VistaTouchscreen::setup() {
  ota_guard_ = new OTAGuard();
  ota_guard_->owner = this;
  ota::get_global_ota_callback()->add_global_state_listener(ota_guard_);

  // Consumer before producer, as in vista_alarm_panel.
  xTaskCreate(receive_task_start_, "vista_ts_rx", K_PROCESS_RX_TASK_STACK_SIZE, static_cast<void *>(this), 10,
              &receive_task_handle_);

  // No monitor UART: a touchscreen needs only the yellow wire for what the
  // panel sends, and the green wire for its own replies.
  bus_.begin(uart_num_, rx_pin_, tx_pin_);

  last_summary_ms_ = millis();
}

void VistaTouchscreen::loop() {
  const bool now_connected = bus_.connected();
  if (now_connected != last_connected_) {
    last_connected_ = now_connected;
    if (now_connected) {
      ESP_LOGI(TAG, "Panel data received");
    } else {
      ESP_LOGW(TAG, "No panel data for 30 s: is the bus connected?");
    }
  }

  const uint32_t now = millis();
  if (now - last_summary_ms_ >= K_SUMMARY_INTERVAL_MS) {
    last_summary_ms_ = now;
    log_summary_();
  }
}

void VistaTouchscreen::dump_config() {
  ESP_LOGCONFIG(TAG, "Vista touchscreen:");
  ESP_LOGCONFIG(TAG, "  Bus RX (yellow): GPIO%d", rx_pin_);
  ESP_LOGCONFIG(TAG, "  Bus TX (green): GPIO%d", tx_pin_);
  ESP_LOGCONFIG(TAG, "  UART: %d", uart_num_);
  ESP_LOGCONFIG(TAG, "  Address: %u", address_);
#ifndef LEGACY_SE_PROTOCOL
  ESP_LOGCONFIG(TAG, "  Protocol: Vista 20P");
#else
  ESP_LOGCONFIG(TAG, "  Protocol: Vista SE (legacy)");
#endif
  ESP_LOGCONFIG(TAG, "  Mode: listen only (phase 1)");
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

// Tally one received frame.  The bus layer sets 'source' to 0xCF on a checksum
// failure and, for F6 polls to the touchscreen addresses 1/2/5/6, to 0xF2; the
// header byte in payload[0] is the reliable way to tell frames apart.
void VistaTouchscreen::count_(const char *payload, int len, int type, int source) {
  if (source == static_cast<int>(PacketType::CHKSUM_FAIL)) {
    n_chksum_++;
    return;
  }
  if (type != 0 || len < 1) {
    n_other_++;
    return;
  }

  ESP_LOGV(TAG, "rx %02X len %d source %02X", static_cast<uint8_t>(payload[0]), len, source);

  switch (static_cast<uint8_t>(payload[0])) {
    case 0xF2:
      n_f2_++;
      break;
    case 0xF6:
      n_f6_++;
      if (len >= 2 && static_cast<uint8_t>(payload[1]) == address_)
        n_f6_ours_++;
      break;
    case 0xF7:
      n_f7_++;
      break;
    case 0xF8:
      n_f8_++;
      break;
    case 0xF9:
      n_f9_++;
      break;
    case 0xFA:
    case 0xFB:
      n_fa_fb_++;
      break;
    default:
      n_other_++;
      break;
  }
}

void VistaTouchscreen::log_summary_() {
  ESP_LOGD(TAG,
           "Last %" PRIu32 " s: F7 keypad %" PRIu32 ", F2 AUI %" PRIu32 ", F6 polls %" PRIu32 " (ours %" PRIu32
           "), F8 %" PRIu32 ", F9 %" PRIu32 ", FA/FB %" PRIu32 ", checksum fail %" PRIu32 ", other %" PRIu32,
           K_SUMMARY_INTERVAL_MS / 1000, n_f7_.exchange(0), n_f2_.exchange(0), n_f6_.exchange(0),
           n_f6_ours_.exchange(0), n_f8_.exchange(0), n_f9_.exchange(0), n_fa_fb_.exchange(0), n_chksum_.exchange(0),
           n_other_.exchange(0));
}

}  // namespace esphome::vista_touchscreen
