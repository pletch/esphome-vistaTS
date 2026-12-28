"""A pretend Vista panel that drives the touchscreen UI.

On the desktop (host platform) it stands in for the panel. On the P4 it is a bring-up aid only:
it lets the screens and touch be checked before the bus backend exists, and the header shows
"Demo" so it can't be mistaken for the real panel.
"""

import esphome.codegen as cg
from esphome.components.vista_ts_ui import AlarmBackend, HaBackend
import esphome.config_validation as cv
from esphome.const import CONF_ID

CODEOWNERS = ["@pletch"]

CONF_BYPASS_INDIVIDUALLY = "bypass_individually"
CONF_HA_CONNECTED = "ha_connected"
CONF_START_SILENT = "start_silent"
CONF_SCENARIO = "scenario"
CONF_DEMO = "demo"
CONF_FIXED_TIME = "fixed_time"

SCENARIOS = ["ready", "not_ready", "exit", "armed", "alarm", "trouble", "entry", "alerts", "fire", "co", "low_battery"]

vista_ts_sim_ns = cg.esphome_ns.namespace("vista_ts_sim")
VistaTsSim = vista_ts_sim_ns.class_("VistaTsSim", cg.Component, AlarmBackend, HaBackend)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(VistaTsSim),
            # The real bus backend can't do this until Phase 4 captures the command.
            cv.Optional(CONF_BYPASS_INDIVIDUALLY, default=True): cv.boolean,
            cv.Optional(CONF_HA_CONNECTED, default=True): cv.boolean,
            # No panel at start, for the start-up screens.
            cv.Optional(CONF_START_SILENT, default=False): cv.boolean,
            cv.Optional(CONF_SCENARIO, default="not_ready"): cv.one_of(*SCENARIOS, lower=True),
            cv.Optional(CONF_DEMO, default=False): cv.boolean,
            # Always 9:41 PM on December 13, so screenshot runs can be compared.
            cv.Optional(CONF_FIXED_TIME, default=False): cv.boolean,
        }
    ).extend(cv.COMPONENT_SCHEMA),
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_bypass_individually(config[CONF_BYPASS_INDIVIDUALLY]))
    cg.add(var.set_ha_connected(config[CONF_HA_CONNECTED]))
    cg.add(var.set_start_silent(config[CONF_START_SILENT]))
    cg.add(var.set_initial_scenario(config[CONF_SCENARIO]))
    cg.add(var.set_demo(config[CONF_DEMO]))
    cg.add(var.set_fixed_time(config[CONF_FIXED_TIME]))
