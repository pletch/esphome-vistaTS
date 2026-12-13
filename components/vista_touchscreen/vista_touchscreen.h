// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the GNU Lesser General Public License v2.1.
// See COPYING.LESSER in the project root for details.

#pragma once

#include <atomic>
#include <cstdint>

#include "esphome/core/component.h"

#include "vista_bus.h"

namespace esphome::vista_touchscreen {

// A 6270-class touchscreen on the Vista ECP keypad bus.
//
// Phase 1: owns a VistaBus (copied from esphome-vistaECP-idf, see SYNC.md),
// starts it on one UART with no monitor UART, and drains what it receives on a
// dedicated task, counting frames by header.  Nothing is ever queued for
// transmission, and the bus code only writes when something is queued, so the
// device is listen-only.
//
// Everything alarm-related here runs from the bus alone.  It must never wait
// on, or require, the api or wifi components: the touchscreen has to work
// when Home Assistant is unreachable.
class VistaTouchscreen : public Component {
 public:
  void set_pins(int rx_pin, int tx_pin, int uart_num) {
    rx_pin_ = rx_pin;
    tx_pin_ = tx_pin;
    uart_num_ = uart_num;
  }
  void set_address(uint8_t address) { address_ = address; }

  void setup() override;
  void loop() override;
  void dump_config() override;
  // After Wi-Fi and the API have set up, as vista_alarm_panel does; the bus
  // does not depend on either, this only keeps the boot order the same.
  float get_setup_priority() const override { return setup_priority::LATE; }

  bool connected() const { return bus_.connected(); }

 protected:
  struct OTAGuard;  // defined in the .cpp so ota_backend.h stays out of this header

  static void receive_task_start_(void *arg);
  void receive_task_();
  void count_(const char *payload, int len, int type, int source);
  void log_summary_();

  VistaBus bus_;
  int rx_pin_{-1};
  int tx_pin_{-1};
  int uart_num_{1};
  uint8_t address_{0};

  TaskHandle_t receive_task_handle_{nullptr};
  OTAGuard *ota_guard_{nullptr};

  // Written by the receive task, read by loop().
  std::atomic<uint32_t> n_f2_{0};       // AUI frames (panel -> touchscreens)
  std::atomic<uint32_t> n_f6_{0};       // address polls, any address
  std::atomic<uint32_t> n_f6_ours_{0};  // address polls to our address
  std::atomic<uint32_t> n_f7_{0};       // keypad display frames
  std::atomic<uint32_t> n_f8_{0};       // status table (address 25)
  std::atomic<uint32_t> n_f9_{0};       // long-range radio
  std::atomic<uint32_t> n_fa_fb_{0};    // expander / RF receiver
  std::atomic<uint32_t> n_chksum_{0};   // checksum failures
  std::atomic<uint32_t> n_other_{0};    // anything else (echoes, unknown)

  bool last_connected_{false};
  uint32_t last_summary_ms_{0};
};

}  // namespace esphome::vista_touchscreen
