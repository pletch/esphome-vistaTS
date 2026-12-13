# Copyright (C) 2026 Tim Pletcher
#
# This file is part of esphome-vistaTS.
#
# Licensed under the GNU Lesser General Public License v2.1.
# See COPYING.LESSER in the project root for details.
"""Honeywell / Resideo Vista ECP touchscreen (6270-class AUI device).

Phase 1: brings up the ECP bus on its own UART and listens.  Nothing is
transmitted: the bus code only writes when something is queued for it, and
this component queues nothing yet.

The alarm functions of this device must keep working without Home Assistant
or Wi-Fi, so nothing here may depend on the api or wifi components.
"""

import esphome.codegen as cg
from esphome.components import esp32
from esphome.components.ota import request_ota_state_listeners
import esphome.config_validation as cv
from esphome.const import CONF_ID

CODEOWNERS = ["@pletch"]
DEPENDENCIES = ["esp32", "ota"]

CONF_RX_PIN = "rx_pin"
CONF_TX_PIN = "tx_pin"
CONF_UART_NUM = "uart_num"
CONF_ADDRESS = "address"
CONF_DEBUG_LOG = "debug_log"

# The four addresses a Vista-20P gives touchscreens (enabled in *189).  A
# touchscreen uses its one address for both AUI traffic and console-mode keys.
AUI_ADDRESSES = [1, 2, 5, 6]

vista_ts_ns = cg.esphome_ns.namespace("vista_touchscreen")
VistaTouchscreen = vista_ts_ns.class_("VistaTouchscreen", cg.Component)


def _max_gpio():
    # ESP32-P4 has GPIO0-54; the S3 tops out at 48.
    if esp32.get_esp32_variant() == esp32.const.VARIANT_ESP32P4:
        return 54
    return 48


def _max_uart():
    # HP UARTs: five on the P4 (0-4), three on the original ESP32 and S3.
    if esp32.get_esp32_variant() == esp32.const.VARIANT_ESP32P4:
        return 4
    return 2


def _validate(config):
    for key in (CONF_RX_PIN, CONF_TX_PIN):
        if config[key] > _max_gpio():
            raise cv.Invalid(f"{key}: GPIO{config[key]} does not exist on this chip.")
    if config[CONF_RX_PIN] == config[CONF_TX_PIN]:
        raise cv.Invalid("rx_pin and tx_pin must be different GPIOs.")
    if config[CONF_UART_NUM] > _max_uart():
        raise cv.Invalid(f"uart_num: this chip has UART0-{_max_uart()}.")
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(VistaTouchscreen),
            # Yellow wire (panel -> devices) through the interface circuit.
            cv.Required(CONF_RX_PIN): cv.int_range(min=0, max=54),
            # Green wire (devices -> panel) through the interface circuit.
            cv.Required(CONF_TX_PIN): cv.int_range(min=0, max=54),
            # UART0 is the logger's on the CrowPanel (GPIO37/38 via the CH340).
            cv.Optional(CONF_UART_NUM, default=1): cv.int_range(min=1, max=4),
            # Must match an entry enabled in the panel's *189 field.
            cv.Required(CONF_ADDRESS): cv.one_of(*AUI_ADDRESSES, int=True),
            cv.Optional(CONF_DEBUG_LOG, default=False): cv.boolean,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on_esp32,
    cv.only_with_framework("esp-idf"),
    _validate,
)


async def to_code(config):
    # Suspend the bus tasks while OTA has the flash cache off.
    request_ota_state_listeners()

    # Required by the bus code, as in vista_alarm_panel:
    #  - 1 ms ticks for the bus timing waits.
    #  - ISR dispatch for esp_timer.
    #  - The UART ISR in IRAM: init_uart_() passes ESP_INTR_FLAG_IRAM, which
    #    uart_driver_install() rejects without this, and without it flash
    #    writes (NVS, OTA) mask the ISR long enough to corrupt frames.
    esp32.add_idf_sdkconfig_option("CONFIG_FREERTOS_HZ", 1000)
    esp32.add_idf_sdkconfig_option("CONFIG_ESP_TIMER_SUPPORTS_ISR_DISPATCH_METHOD", True)
    esp32.add_idf_sdkconfig_option("CONFIG_UART_ISR_IN_IRAM", True)

    if config[CONF_DEBUG_LOG]:
        cg.add_define("DEBUG_LOG")

    var = cg.new_Pvariable(config[CONF_ID])
    cg.add(var.set_pins(config[CONF_RX_PIN], config[CONF_TX_PIN], config[CONF_UART_NUM]))
    cg.add(var.set_address(config[CONF_ADDRESS]))
    await cg.register_component(var, config)
