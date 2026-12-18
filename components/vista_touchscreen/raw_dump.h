// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the GNU Lesser General Public License v2.1.
// See COPYING.LESSER in the project root for details.

#pragma once

#include <atomic>
#include <cstdint>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

namespace esphome::vista_touchscreen {

// Wiring check (`raw_dump: true`): logs every byte the UART sees on rx_pin as hex, with no
// decoding, in place of the bus code.  The UART has no TX pin, so nothing can be sent.  The
// polarity alternates every 15 s, and each change logs what the pin did in the meantime.
//
// This is the one mode that can log key presses (if rx_pin is on Green): for bench use only.
class RawDump {
 public:
  void begin(int uart_num, int rx_pin, bool invert_rx);
  // Logs what the task has collected; called from loop().
  void loop();

 protected:
  static constexpr int MAX_BYTES = 48;
  struct Item {
    bool stats;  // a polarity change: the figures below; else a burst of bytes
    bool inverted;
    uint8_t len;
    uint8_t bytes[MAX_BYTES];
    uint16_t parity_errors, frame_errors, breaks;
    uint32_t gap_ms;  // since the previous burst
    uint32_t edges, bit_pulses, short_pulses, high_pct;
  };

  static void isr_(void *arg);
  static void task_start_(void *arg);
  void task_();
  void set_polarity_(bool invert);

  uart_port_t uart_{UART_NUM_1};
  gpio_num_t pin_{GPIO_NUM_NC};
  bool invert_{true};
  QueueHandle_t events_{nullptr};
  QueueHandle_t items_{nullptr};

  // Written by the edge interrupt, read and cleared by the task under mux_.
  portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
  int64_t last_edge_us_{0};
  int64_t high_us_{0};
  uint32_t edges_{0};
  uint32_t bit_pulses_{0};    // one bit at 4800 baud, 208 us +-20%
  uint32_t short_pulses_{0};  // shorter than that: noise
  std::atomic<uint32_t> dropped_{0};
};

}  // namespace esphome::vista_touchscreen
