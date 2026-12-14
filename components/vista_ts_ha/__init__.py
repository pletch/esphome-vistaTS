# Copyright (C) 2026 Tim Pletcher
#
# This file is part of esphome-vistaTS.
#
# Licensed under the GNU Lesser General Public License v2.1.
# See COPYING.LESSER in the project root for details.
"""Home Assistant tiles over ESPHome's native API.

Watches only the entities listed under vista_ts_ui's `home_assistant:` and sends Home Assistant
actions for tile presses.  In Home Assistant, the device's ESPHome integration needs "Allow the
device to perform Home Assistant actions" turned on (Settings → Devices & services → ESPHome →
the device → Configure).

The alarm screens never depend on this: with Home Assistant down, only these tiles go grey.
"""

import esphome.codegen as cg
from esphome.components.vista_ts_ui import HaBackend
import esphome.config_validation as cv
from esphome.const import CONF_ID

CODEOWNERS = ["@pletch"]
DEPENDENCIES = ["api"]

vista_ts_ha_ns = cg.esphome_ns.namespace("vista_ts_ha")
VistaTsHa = vista_ts_ha_ns.class_("VistaTsHa", cg.Component, HaBackend)

CONFIG_SCHEMA = cv.Schema({cv.GenerateID(): cv.declare_id(VistaTsHa)}).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    # The same switches the homeassistant sensors and the homeassistant.action action turn on.
    cg.add_define("USE_API_HOMEASSISTANT_STATES")
    cg.add_define("USE_API_HOMEASSISTANT_SERVICES")
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
