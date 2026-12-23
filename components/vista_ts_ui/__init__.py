"""Alarm screens for the Vista touchscreen: Security, Zones, Console, Events, Alerts, Partitions,
Menu, Settings and Tools.

Platform-neutral: builds for the ESP32-P4 and for the desktop (host platform + SDL display).
A backend component (vista_touchscreen on the bus, vista_ts_sim on the desktop) supplies the
alarm model and carries out the commands.
"""

import os
import wave

import esphome.codegen as cg
from esphome.components import font, light, output, speaker, switch
from esphome.components.lvgl import defines as lvgl_df
import esphome.config_validation as cv
from esphome.const import CONF_ENTITY_ID, CONF_ICON, CONF_ID, CONF_NAME, CONF_NUMBER
from esphome.core import CORE, HexInt

CODEOWNERS = ["@pletch"]
DEPENDENCIES = ["lvgl"]
AUTO_LOAD = ["font"]

CONF_BACKEND = "backend"
CONF_PARTITIONS = "partitions"
CONF_ARM_MODES = "arm_modes"
CONF_INSTANT_MODES = "instant_modes"
CONF_FONTS = "fonts"
CONF_HA_BACKEND = "ha_backend"
CONF_SAVE_SETTINGS = "save_settings"
CONF_BACKLIGHT = "backlight"
CONF_SPEAKER = "speaker"
CONF_AMPLIFIER = "amplifier"
CONF_VOICE = "voice"
CONF_STATUS_LED = "status_led"
CONF_GREEN = "green"
CONF_RED = "red"
# The phrases, in the order of Annunciator::Phrase (and tools/make_voice.py PHRASES).
VOICE_CLIPS = 16
CONF_HOME_ASSISTANT = "home_assistant"
CONF_ENTITIES = "entities"
CONF_FAVORITES = "favorites"
CONF_CAMERAS = "cameras"
CONF_AREA = "area"
CONF_NOTE = "note"
CONF_ARM = "arm"
CONF_TAG = "tag"
CONF_ABOUT = "about"
CONF_CONTROLS = "controls"

vista_ts_ui_ns = cg.esphome_ns.namespace("vista_ts_ui")
VistaTsUi = vista_ts_ui_ns.class_("VistaTsUi", cg.Component)
AlarmBackend = vista_ts_ui_ns.class_("AlarmBackend")
HaBackend = vista_ts_ui_ns.class_("HaBackend")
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

# Home Assistant: the screen shows only what is listed here, never everything Home Assistant has.
# The tile style follows the entity's domain.
HA_KINDS = {
    "light": 0,
    "switch": 1,
    "input_boolean": 1,
    "fan": 2,
    "lock": 3,
    "cover": 4,
    "climate": 5,
    "sensor": 6,
    "binary_sensor": 6,
    "scene": 7,
    "script": 7,
}

# Icons a tile may ask for by name (they must be in ui/fonts.yaml's glyph list).
HA_ICONS = {
    "lightbulb": 0xF0335,
    "power-socket": 0xF07E9,
    "coffee-maker": 0xF109F,
    "fan": 0xF0210,
    "garage": 0xF06D9,
    "blinds": 0xF00AC,
    "thermostat": 0xF0393,
    "thermometer": 0xF050F,
    "water-percent": 0xF058E,
    "water": 0xF058C,
    "pipe-leak": 0xF0889,
    "creation": 0xF0674,
    "weather-night": 0xF0594,
    "weather-sunny": 0xF0599,
    "exit-run": 0xF0A48,
    "home": 0xF02DE,
    "movie-open": 0xF0FCE,
    "silverware-fork-knife": 0xF0A70,
    "power": 0xF0425,
    "party-popper": 0xF1056,
}


def _ha_entity_id(value):
    value = cv.entity_id(value)
    if value.split(".", 1)[0] not in HA_KINDS:
        raise cv.Invalid(f"Domains shown on the touchscreen: {', '.join(sorted(HA_KINDS))}")
    return value


def _default_name(config):
    if not config.get(CONF_NAME):
        config[CONF_NAME] = config[CONF_ENTITY_ID].split(".", 1)[1].replace("_", " ").capitalize()
    if CONF_ARM in config and config[CONF_ENTITY_ID].split(".", 1)[0] not in ("scene", "script"):
        raise cv.Invalid("Only scenes and scripts can arm")
    return config


HA_ENTITY_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.Required(CONF_ENTITY_ID): _ha_entity_id,
            cv.Optional(CONF_NAME, default=""): cv.string,
            cv.Optional(CONF_AREA, default="Other"): cv.string,
            cv.Optional(CONF_ICON): cv.one_of(*HA_ICONS, lower=True),
            cv.Optional(CONF_NOTE, default=""): cv.string,
            # A scene that arms the panel first; the code is typed on the screen and goes only to
            # the panel.
            cv.Optional(CONF_ARM): cv.one_of(*ARM_MODES, lower=True),
        }
    ),
    _default_name,
)

HA_CAMERA_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_ENTITY_ID): cv.entity_id,
        cv.Required(CONF_NAME): cv.string,
        cv.Optional(CONF_TAG, default="Snapshot"): cv.string,
        cv.Optional(CONF_ABOUT, default=""): cv.string,
        cv.Optional(CONF_CONTROLS, default=[]): cv.ensure_list(cv.entity_id),
    }
)


def _validate_ha(config):
    ids = [e[CONF_ENTITY_ID] for e in config[CONF_ENTITIES]]
    if len(set(ids)) != len(ids):
        raise cv.Invalid("Each entity may be listed once")
    for fav in config[CONF_FAVORITES]:
        if fav not in ids:
            raise cv.Invalid(f"Favorite {fav} isn't in the entities list")
    for cam in config[CONF_CAMERAS]:
        for ctl in cam[CONF_CONTROLS]:
            if ctl not in ids:
                raise cv.Invalid(f"Camera control {ctl} isn't in the entities list")
    return config


HOME_ASSISTANT_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.Optional(CONF_ENTITIES, default=[]): cv.ensure_list(HA_ENTITY_SCHEMA),
            # The starting set; changed on the screen afterwards.
            cv.Optional(CONF_FAVORITES, default=[]): cv.ensure_list(cv.entity_id),
            cv.Optional(CONF_CAMERAS, default=[]): cv.ensure_list(HA_CAMERA_SCHEMA),
        }
    ),
    _validate_ha,
)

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
            cv.Optional(CONF_HA_BACKEND): cv.use_id(HaBackend),
            # Keep Settings and Favorites across restarts, in flash.
            cv.Optional(CONF_SAVE_SETTINGS, default=True): cv.boolean,
            # The display's backlight: brightness, night dimming and "screen off" follow Settings.
            cv.Optional(CONF_BACKLIGHT): cv.use_id(light.LightState),
            # Keypad beeps, alarm tones and key clicks (16 kHz, 16-bit mono).
            cv.Optional(CONF_SPEAKER): cv.use_id(speaker.Speaker),
            # The amplifier's enable switch: on only while a sound plays, so it doesn't hum.
            cv.Optional(CONF_AMPLIFIER): cv.use_id(switch.Switch),
            # A red/green status LED, as the 6270's lights: green ready to arm, red armed, off when
            # not ready. Two binary outputs, on = lit.
            cv.Optional(CONF_STATUS_LED): cv.Schema(
                {
                    cv.Required(CONF_GREEN): cv.use_id(output.BinaryOutput),
                    cv.Required(CONF_RED): cv.use_id(output.BinaryOutput),
                }
            ),
            # A folder of spoken phrases made by tools/make_voice.py (01-....wav to 16-....wav),
            # relative to this YAML file; stored in flash. Without it the screen doesn't speak.
            cv.Optional(CONF_VOICE): cv.string,
            cv.Optional(CONF_HOME_ASSISTANT, default={}): HOME_ASSISTANT_SCHEMA,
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


def _voice_clips(folder):
    """The clips' samples, in phrase order, checked for the format the screen plays."""
    path = CORE.relative_config_path(folder)
    try:
        names = sorted(n for n in os.listdir(path) if n.endswith(".wav"))
    except OSError as e:
        raise cv.Invalid(f"voice: can't read {path}: {e.strerror}") from e
    if len(names) != VOICE_CLIPS or any(not n.startswith(f"{i + 1:02d}-") for i, n in enumerate(names)):
        raise cv.Invalid(f"voice: {path} needs {VOICE_CLIPS} clips, 01-... to {VOICE_CLIPS}-... (tools/make_voice.py build)")
    out = []
    for n in names:
        with wave.open(os.path.join(path, n)) as w:
            if (w.getframerate(), w.getnchannels(), w.getsampwidth()) != (16000, 1, 2):
                raise cv.Invalid(f"voice: {n} must be 16 kHz, 16-bit mono")
            out.append(w.readframes(w.getnframes()))
    return out


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    backend = await cg.get_variable(config[CONF_BACKEND])
    cg.add(var.set_backend(backend))
    for p in config[CONF_PARTITIONS]:
        cg.add(var.add_partition(p[CONF_NUMBER], p[CONF_NAME]))
    cg.add(var.set_arm_modes(_mask(config[CONF_ARM_MODES])))
    cg.add(var.set_instant_modes(_mask(config[CONF_INSTANT_MODES])))
    cg.add(var.set_save_settings(config[CONF_SAVE_SETTINGS]))
    if CONF_BACKLIGHT in config:
        cg.add(var.set_backlight(await cg.get_variable(config[CONF_BACKLIGHT])))
    if CONF_SPEAKER in config:
        cg.add(var.set_speaker(await cg.get_variable(config[CONF_SPEAKER])))
    if CONF_AMPLIFIER in config:
        cg.add(var.set_amplifier(await cg.get_variable(config[CONF_AMPLIFIER])))
    if CONF_STATUS_LED in config:
        led = config[CONF_STATUS_LED]
        cg.add(var.set_status_led(await cg.get_variable(led[CONF_GREEN]), await cg.get_variable(led[CONF_RED])))
    if CONF_VOICE in config:
        for i, data in enumerate(_voice_clips(config[CONF_VOICE])):
            arr = cg.progmem_array(cg.unique_global_id(f"vista_voice_{i + 1:02d}", cg.uint8), [HexInt(b) for b in data])
            cg.add(var.set_voice_clip(i, arr, len(data)))
    if CONF_HA_BACKEND in config:
        ha = await cg.get_variable(config[CONF_HA_BACKEND])
        cg.add(var.set_ha_backend(ha))
    ha_conf = config[CONF_HOME_ASSISTANT]
    for e in ha_conf[CONF_ENTITIES]:
        eid = e[CONF_ENTITY_ID]
        cg.add(
            var.add_ha_entity(
                eid,
                e[CONF_NAME],
                e[CONF_AREA],
                HA_KINDS[eid.split(".", 1)[0]],
                HA_ICONS.get(e.get(CONF_ICON), 0),
                e[CONF_NOTE],
                ARM_MODES[e[CONF_ARM]] if CONF_ARM in e else -1,
            )
        )
    for fav in ha_conf[CONF_FAVORITES]:
        cg.add(var.add_favorite(fav))
    for cam in ha_conf[CONF_CAMERAS]:
        cg.add(var.add_ha_camera(cam[CONF_ENTITY_ID], cam[CONF_NAME], cam[CONF_TAG], cam[CONF_ABOUT]))
        for ctl in cam[CONF_CONTROLS]:
            cg.add(var.add_ha_camera_control(cam[CONF_ENTITY_ID], ctl))
    for role, font_id in config[CONF_FONTS].items():
        f = await cg.get_variable(font_id)
        cg.add(var.set_font(getattr(FontRole, role.upper()), f))
