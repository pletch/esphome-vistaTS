// Copyright (C) 2026 Tim Pletcher
//
// This file is part of esphome-vistaTS.
//
// Licensed under the GNU Lesser General Public License v2.1.
// See COPYING.LESSER in the project root for details.

#include "raw_dump.h"

#include <cinttypes>
#include <cstdio>

#include "esp_attr.h"
#include "esp_timer.h"

#include "esphome/core/log.h"

namespace esphome::vista_touchscreen {

static const char *const TAG = "vista_raw";
static constexpr int64_t POLARITY_US = 15 * 1000000LL;
static constexpr uint32_t GAP_MS = 10;  // ends a burst; a byte takes 2.5 ms

void IRAM_ATTR RawDump::isr_(void *arg) {
  auto *self = static_cast<RawDump *>(arg);
  const int64_t now = esp_timer_get_time();
  const bool high = gpio_get_level(self->pin_) != 0;
  portENTER_CRITICAL_ISR(&self->mux_);
  const int64_t width = now - self->last_edge_us_;
  self->last_edge_us_ = now;
  if (!high)  // it was high until now
    self->high_us_ += width;
  self->edges_++;
  if (width < 166) {
    self->short_pulses_++;
  } else if (width <= 250) {
    self->bit_pulses_++;
  }
  portEXIT_CRITICAL_ISR(&self->mux_);
}

void RawDump::set_polarity_(bool invert) {
  invert_ = invert;
  uart_set_line_inverse(uart_, invert ? UART_SIGNAL_RXD_INV : UART_SIGNAL_INV_DISABLE);
  uart_flush_input(uart_);
  xQueueReset(events_);
}

void RawDump::begin(int uart_num, int rx_pin, bool invert_rx) {
  uart_ = static_cast<uart_port_t>(uart_num);
  pin_ = static_cast<gpio_num_t>(rx_pin);
  items_ = xQueueCreate(24, sizeof(Item));

  // As VistaBus::init_uart_, but receive only: 4800 baud, 8 data bits, even parity.
  uart_config_t cfg = {};
  cfg.baud_rate = 4800;
  cfg.data_bits = UART_DATA_8_BITS;
  cfg.parity = UART_PARITY_EVEN;
  cfg.stop_bits = UART_STOP_BITS_2;
  cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  cfg.source_clk = UART_SCLK_DEFAULT;
  ESP_ERROR_CHECK(uart_driver_install(uart_, 1024, 0, 64, &events_, ESP_INTR_FLAG_IRAM));
  ESP_ERROR_CHECK(uart_param_config(uart_, &cfg));
  ESP_ERROR_CHECK(uart_set_pin(uart_, UART_PIN_NO_CHANGE, pin_, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
  ESP_ERROR_CHECK(uart_set_rx_full_threshold(uart_, 1));
  set_polarity_(invert_rx);

  last_edge_us_ = esp_timer_get_time();
  const esp_err_t err = gpio_install_isr_service(0);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)  // already installed is fine
    ESP_ERROR_CHECK(err);
  ESP_ERROR_CHECK(gpio_set_intr_type(pin_, GPIO_INTR_ANYEDGE));
  ESP_ERROR_CHECK(gpio_isr_handler_add(pin_, isr_, this));
  ESP_ERROR_CHECK(gpio_intr_enable(pin_));

  xTaskCreate(task_start_, "vista_raw", 4096, this, 10, nullptr);
}

void RawDump::task_start_(void *arg) { static_cast<RawDump *>(arg)->task_(); }

void RawDump::task_() {
  Item burst{};
  int64_t switched = esp_timer_get_time();
  int64_t burst_end = switched;
  while (true) {
    uint8_t b;
    const int n = uart_read_bytes(uart_, &b, 1, pdMS_TO_TICKS(GAP_MS));
    const int64_t now = esp_timer_get_time();
    uart_event_t ev;
    while (xQueueReceive(events_, &ev, 0) == pdTRUE) {
      if (ev.type == UART_PARITY_ERR) {
        burst.parity_errors++;
      } else if (ev.type == UART_FRAME_ERR) {
        burst.frame_errors++;
      } else if (ev.type == UART_BREAK) {
        burst.breaks++;
      }
    }
    if (n == 1) {
      if (burst.len == 0)
        burst.gap_ms = static_cast<uint32_t>((now - burst_end) / 1000);
      burst.bytes[burst.len++] = b;
      burst_end = now;
    }
    if (burst.len == MAX_BYTES || (n != 1 && burst.len > 0)) {
      burst.inverted = invert_;
      if (xQueueSend(items_, &burst, 0) != pdTRUE)
        dropped_++;
      burst = Item{};
    }
    if (n != 1 && now - switched >= POLARITY_US) {
      Item s{};
      s.stats = true;
      s.inverted = invert_;
      const bool high = gpio_get_level(pin_) != 0;
      portENTER_CRITICAL(&mux_);
      int64_t high_us = high_us_;
      if (high)  // the stretch still under way
        high_us += now - last_edge_us_;
      s.edges = edges_;
      s.bit_pulses = bit_pulses_;
      s.short_pulses = short_pulses_;
      high_us_ = 0;
      edges_ = bit_pulses_ = short_pulses_ = 0;
      last_edge_us_ = now;
      portEXIT_CRITICAL(&mux_);
      s.high_pct = static_cast<uint32_t>(high_us * 100 / (now - switched));
      if (xQueueSend(items_, &s, 0) != pdTRUE)
        dropped_++;
      set_polarity_(!invert_);
      burst = Item{};
      switched = now;
    }
  }
}

void RawDump::loop() {
  Item it;
  for (int i = 0; i < 4 && xQueueReceive(items_, &it, 0) == pdTRUE; i++) {
    const char *pol = it.inverted ? "invert_rx true " : "invert_rx false";
    if (it.stats) {
      ESP_LOGI(TAG, "---- %s done. GPIO%d: high %" PRIu32 "%%, %" PRIu32 " edges, %" PRIu32 " one-bit pulses, %" PRIu32
                    " too short; %" PRIu32 " lines dropped", pol, static_cast<int>(pin_), it.high_pct, it.edges,
               it.bit_pulses, it.short_pulses, dropped_.load());
      continue;
    }
    char hex[MAX_BYTES * 3 + 1];
    for (int k = 0; k < it.len; k++)
      snprintf(hex + k * 3, 4, "%02X ", it.bytes[k]);
    ESP_LOGI(TAG, "%s +%5" PRIu32 " ms: %s(parity %u, frame %u, break %u)", pol, it.gap_ms, hex, it.parity_errors,
             it.frame_errors, it.breaks);
  }
}

}  // namespace esphome::vista_touchscreen
