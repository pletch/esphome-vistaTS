# Copyright (C) 2026 Tim Pletcher
#
# This file is part of esphome-vistaTS.
#
# Licensed under the GNU Lesser General Public License v2.1.
# See COPYING.LESSER in the project root for details.
"""Vista ECP touchscreen: the real panel behind the vista_ts_ui screens.

Listens to the keypad display frames and fills the screens' model (Phase 2).
With `transmit: true` (Phase 3, once the address is enabled in *189) it also
sends commands as keypad keys at its own address.  Codes are never logged.

The alarm functions of this device must keep working without Home Assistant
or Wi-Fi, so nothing here may depend on the api or wifi components.
"""

import esphome.codegen as cg
from esphome.components import esp32, time as time_
from esphome.components.ota import request_ota_state_listeners
from esphome.components.vista_ts_ui import AlarmBackend
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_TIME_ID
from esphome.core import CORE
import esphome.final_validate as fv

CODEOWNERS = ["@pletch"]
DEPENDENCIES = ["esp32", "ota"]

CONF_RX_PIN = "rx_pin"
CONF_TX_PIN = "tx_pin"
CONF_UART_NUM = "uart_num"
CONF_INVERT_RX = "invert_rx"
CONF_ECP_BUS_PATH = "ecp_bus_path"
CONF_ADDRESS = "address"
CONF_DEBUG_LOG = "debug_log"
CONF_RAW_DUMP = "raw_dump"
CONF_TRANSMIT = "transmit"
CONF_SET_PANEL_CLOCK = "set_panel_clock"
CONF_PARTITIONS = "partitions"
CONF_PARTITION = "partition"
CONF_KEYPAD_ADDRESS = "keypad_address"
CONF_ZONES = "zones"
CONF_ZONE = "zone"
CONF_NAME = "name"
CONF_TYPE = "type"
CONF_EXIT_DELAY = "exit_delay"
CONF_ENTRY_DELAY = "entry_delay"
CONF_PANIC_KEYS = "panic_keys"

# Same order as vista_ts_ui::ZoneType.
ZONE_TYPES = ["door", "window", "motion", "glass", "smoke", "co", "other"]
PANIC_KEYS = ["A", "B", "C", "D", "NONE"]

# The four addresses a Vista-20P gives touchscreens (enabled in *189).  A
# touchscreen uses its one address for both AUI traffic and console-mode keys.
AUI_ADDRESSES = [1, 2, 5, 6]

# The bus code, shared with esphome-vistaECP-idf: downloaded at this commit when building.
ECP_BUS_REPO = "https://github.com/pletch/honeywell-ecp-bus.git"
ECP_BUS_REF = "9e3d6fe5dbccfd1d10fec0f3d7b4326137e2493b"

vista_ts_ns = cg.esphome_ns.namespace("vista_touchscreen")
VistaTouchscreen = vista_ts_ns.class_("VistaTouchscreen", cg.Component, AlarmBackend)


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
    numbers = [p[CONF_PARTITION] for p in config[CONF_PARTITIONS]]
    if len(set(numbers)) != len(numbers):
        raise cv.Invalid("partitions: each partition once.")
    zones = [z[CONF_ZONE] for z in config[CONF_ZONES]]
    if len(set(zones)) != len(zones):
        raise cv.Invalid("zones: each zone number once.")
    for z in config[CONF_ZONES]:
        if z[CONF_PARTITION] not in numbers:
            raise cv.Invalid(f"zones: zone {z[CONF_ZONE]} is on partition {z[CONF_PARTITION]}, which isn't listed.")
    if config[CONF_RAW_DUMP] and config[CONF_TRANSMIT]:
        raise cv.Invalid("raw_dump only listens: set transmit: false.")
    if config[CONF_SET_PANEL_CLOCK] and not config[CONF_TRANSMIT]:
        raise cv.Invalid("set_panel_clock sends to the panel: it needs transmit: true.")
    return config


PARTITION_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_PARTITION): cv.int_range(min=1, max=8),
        # A keypad (16-23) assigned to this partition in the panel: its display is how the
        # partition is followed.  Any keypad on the partition will do.
        cv.Required(CONF_KEYPAD_ADDRESS): cv.int_range(min=16, max=23),
    }
)

ZONE_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_ZONE): cv.int_range(min=1, max=999),
        cv.Required(CONF_NAME): cv.string_strict,
        cv.Optional(CONF_TYPE, default="other"): cv.one_of(*ZONE_TYPES, lower=True),
        cv.Optional(CONF_PARTITION, default=1): cv.int_range(min=1, max=8),
    }
)


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(VistaTouchscreen),
            # Yellow wire (panel -> devices) through the interface circuit.
            cv.Required(CONF_RX_PIN): cv.int_range(min=0, max=54),
            # Green wire (devices -> panel) through the interface circuit.
            cv.Required(CONF_TX_PIN): cv.int_range(min=0, max=54),
            # Upstream esphome-vistaECP's meaning: true (the default) for an
            # interface that passes Yellow through uninverted, such as the
            # 33k/10k divider, so the UART inverts it; false for the
            # one-transistor BJT interfaces, which invert it themselves.
            cv.Optional(CONF_INVERT_RX, default=True): cv.boolean,
            # For trying bus changes: a local copy of the honeywell-ecp-bus repo, used in
            # place of the pinned commit.  The folder must keep that name.
            cv.Optional(CONF_ECP_BUS_PATH): cv.directory,
            # UART0 is the logger's on the CrowPanel (GPIO37/38 via the CH340).
            cv.Optional(CONF_UART_NUM, default=1): cv.int_range(min=1, max=4),
            # Must match an entry enabled in the panel's *189 field.
            cv.Required(CONF_ADDRESS): cv.one_of(*AUI_ADDRESSES, int=True),
            cv.Optional(CONF_DEBUG_LOG, default=False): cv.boolean,
            # Wiring check: log the raw bytes on rx_pin instead of running the bus code.  Nothing
            # is decoded or sent.  The only mode that could log key presses, so bench use only.
            cv.Optional(CONF_RAW_DUMP, default=False): cv.boolean,
            # Phase 3: send keys.  Off until the address is enabled in *189.
            cv.Optional(CONF_TRANSMIT, default=False): cv.boolean,
            # Set the panel's clock from a time: component (sntp, homeassistant...) when it is more
            # than a minute off.  Off by default: only one device on the panel should do this.
            cv.Optional(CONF_SET_PANEL_CLOCK, default=False): cv.boolean,
            # Which time: component; needed only when there is more than one.
            cv.Optional(CONF_TIME_ID): cv.use_id(time_.RealTimeClock),
            cv.Optional(
                CONF_PARTITIONS, default=[{CONF_PARTITION: 1, CONF_KEYPAD_ADDRESS: 16}]
            ): cv.All(cv.ensure_list(PARTITION_SCHEMA), cv.Length(min=1)),
            # Overrides for the panel's zone table: a zone listed here keeps this name and type
            # when the table is read. With transmit off there's no table, and zones not listed
            # are added as the panel's display names them ("FAULT 14 PATIO DOOR" -> "Patio door").
            cv.Optional(CONF_ZONES, default=[]): cv.ensure_list(ZONE_SCHEMA),
            # The panel's programmed delays (*34 exit, *35 entry): it doesn't send them, and the
            # screens count down from these.
            cv.Optional(CONF_EXIT_DELAY, default="60s"): cv.All(
                cv.positive_time_period_seconds, cv.Range(max=cv.TimePeriod(seconds=255))
            ),
            cv.Optional(CONF_ENTRY_DELAY, default="30s"): cv.All(
                cv.positive_time_period_seconds, cv.Range(max=cv.TimePeriod(seconds=255))
            ),
            # Fire and police default to the 6270's own emergency keys (zones 95 and 99 on a
            # Vista-20P); medical has none.  Give a function key A-D the installer set up to use
            # that instead, or none to grey the button out.
            cv.Optional(CONF_PANIC_KEYS, default={}): cv.Schema(
                {cv.Optional(k): cv.one_of(*PANIC_KEYS, upper=True) for k in ("fire", "police", "medical")}
            ),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on_esp32,
    cv.only_with_framework("esp-idf"),
    _validate,
)


def _time_ids(full_config):
    return [t[CONF_ID] for t in full_config.get("time", []) if CONF_ID in t]


def _final_validate(config):
    if config[CONF_SET_PANEL_CLOCK] and CONF_TIME_ID not in config:
        times = _time_ids(fv.full_config.get())
        if not times:
            raise cv.Invalid("set_panel_clock needs a time: component, such as platform: sntp or homeassistant.")
        if len(times) > 1:
            raise cv.Invalid("set_panel_clock: there is more than one time: component; choose one with time_id.")
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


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
        cg.add_build_flag("-DECP_BUS_DEBUG_LOG")

    if CONF_ECP_BUS_PATH in config:
        esp32.add_idf_component(name="honeywell-ecp-bus", path=str(config[CONF_ECP_BUS_PATH]))
    else:
        esp32.add_idf_component(name="honeywell-ecp-bus", repo=ECP_BUS_REPO, ref=ECP_BUS_REF)

    var = cg.new_Pvariable(config[CONF_ID])
    cg.add(var.set_pins(config[CONF_RX_PIN], config[CONF_TX_PIN], config[CONF_UART_NUM]))
    cg.add(var.set_invert_rx(config[CONF_INVERT_RX]))
    cg.add(var.set_address(config[CONF_ADDRESS]))
    cg.add(var.set_raw_dump(config[CONF_RAW_DUMP]))
    cg.add(var.set_transmit(config[CONF_TRANSMIT]))
    if config[CONF_SET_PANEL_CLOCK]:
        rtc = await cg.get_variable(config.get(CONF_TIME_ID) or _time_ids(CORE.config)[0])
        cg.add(var.set_panel_clock_source(rtc))
    for p in config[CONF_PARTITIONS]:
        cg.add(var.add_partition(p[CONF_PARTITION], p[CONF_KEYPAD_ADDRESS]))
    for z in config[CONF_ZONES]:
        cg.add(var.add_zone(z[CONF_ZONE], z[CONF_PARTITION], z[CONF_NAME], ZONE_TYPES.index(z[CONF_TYPE])))
    cg.add(var.set_delays(config[CONF_EXIT_DELAY].total_seconds, config[CONF_ENTRY_DELAY].total_seconds))
    for i, k in enumerate(("fire", "police", "medical")):
        if k in config[CONF_PANIC_KEYS]:
            key = config[CONF_PANIC_KEYS][k]
            cg.add(var.set_panic_key(i, cg.RawExpression("0" if key == "NONE" else f"'{key}'")))
    await cg.register_component(var, config)
