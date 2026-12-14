"""Alarm screens for the Vista touchscreen: Security, Zones, Console, Events, Alerts, Partitions,
Menu, Settings and Tools.

Platform-neutral: builds for the ESP32-P4 and for the desktop (host platform + SDL display).
A backend component (vista_touchscreen on the bus, vista_ts_sim on the desktop) supplies the
alarm model and carries out the commands.
"""

import esphome.codegen as cg
from esphome.components import font
from esphome.components.lvgl import defines as lvgl_df
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_NAME, CONF_NUMBER

CODEOWNERS = ["@pletch"]
DEPENDENCIES = ["lvgl"]
AUTO_LOAD = ["font"]

CONF_BACKEND = "backend"
CONF_PARTITIONS = "partitions"
CONF_ARM_MODES = "arm_modes"
CONF_INSTANT_MODES = "instant_modes"
CONF_FONTS = "fonts"

vista_ts_ui_ns = cg.esphome_ns.namespace("vista_ts_ui")
VistaTsUi = vista_ts_ui_ns.class_("VistaTsUi", cg.Component)
AlarmBackend = vista_ts_ui_ns.class_("AlarmBackend")
FontRole = vista_ts_ui_ns.enum("FontRole", is_class=True)

ARM_MODES = {"away": 0, "stay": 1, "night": 2}

# Font roles and the ids ui/fonts.yaml gives them; override any under `fonts:`.
FONT_ROLES = {
    "r12": "ts_r12",
    "r12m": "ts_r12m",
    "r14": "ts_r14",
    "r14m": "ts_r14m",
    "r16": "ts_r16",
    "r16m": "ts_r16m",
    "r18m": "ts_r18m",
    "r22m": "ts_r22m",
    "r26m": "ts_r26m",
    "r30": "ts_r30",
    "r34m": "ts_r34m",
    "digits": "ts_digits",
    "lcd": "ts_lcd",
    "icon20": "ts_icon20",
    "icon26": "ts_icon26",
    "icon40": "ts_icon40",
    "icon52": "ts_icon52",
}

PARTITION_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_NUMBER): cv.int_range(min=1, max=8),
        cv.Optional(CONF_NAME, default=""): cv.string,
    }
)


def _mode_list(value):
    value = cv.ensure_list(cv.one_of(*ARM_MODES, lower=True))(value)
    if not value:
        raise cv.Invalid("List at least one mode")
    return value


def _validate(config):
    numbers = [p[CONF_NUMBER] for p in config[CONF_PARTITIONS]]
    if len(set(numbers)) != len(numbers):
        raise cv.Invalid("Partition numbers must be unique")
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(VistaTsUi),
            cv.Required(CONF_BACKEND): cv.use_id(AlarmBackend),
            cv.Optional(CONF_PARTITIONS, default=[{CONF_NUMBER: 1}]): cv.All(
                cv.ensure_list(PARTITION_SCHEMA), cv.Length(min=1)
            ),
            cv.Optional(CONF_ARM_MODES, default=["away", "stay", "night"]): _mode_list,
            cv.Optional(CONF_INSTANT_MODES, default=["away", "stay"]): cv.ensure_list(
                cv.one_of(*ARM_MODES, lower=True)
            ),
            cv.Optional(CONF_FONTS, default={}): cv.Schema(
                {
                    cv.Optional(role, default=default_id): cv.use_id(font.Font)
                    for role, default_id in FONT_ROLES.items()
                }
            ),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    _validate,
)


def _final_validate(config):
    # The screens are built in C++, so LVGL can't see from the YAML which of its features they
    # use: register the ESPHome fonts and switch the features on here, before lv_conf.h is made.
    lvgl_df.add_lv_use("font", "label")
    for font_id in config[CONF_FONTS].values():
        lvgl_df.get_esphome_fonts_used().add(font_id)
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


def _mask(modes):
    mask = 0
    for m in modes:
        mask |= 1 << ARM_MODES[m]
    return mask


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    backend = await cg.get_variable(config[CONF_BACKEND])
    cg.add(var.set_backend(backend))
    for p in config[CONF_PARTITIONS]:
        cg.add(var.add_partition(p[CONF_NUMBER], p[CONF_NAME]))
    cg.add(var.set_arm_modes(_mask(config[CONF_ARM_MODES])))
    cg.add(var.set_instant_modes(_mask(config[CONF_INSTANT_MODES])))
    for role, font_id in config[CONF_FONTS].items():
        f = await cg.get_variable(font_id)
        cg.add(var.set_font(getattr(FontRole, role.upper()), f))
