"""Alarm screens for the Vista touchscreen: Security, Zones, Console, Events, Alerts, Partitions,
Menu, Settings and Tools.

Platform-neutral: builds for the ESP32-P4 and for the desktop (host platform + SDL display).
A backend component (vista_touchscreen on the bus, vista_ts_sim on the desktop) supplies the
alarm model and carries out the commands.
"""

import io
import json
import os
from pathlib import Path
import wave

import esphome.codegen as cg
from esphome import external_files
from esphome.components import esp32, font, light, output, speaker, switch
from esphome.components.lvgl import defines as lvgl_df
import esphome.config_validation as cv
from esphome.const import (
    CONF_ENTITY_ID,
    CONF_ICON,
    CONF_ID,
    CONF_LATITUDE,
    CONF_LONGITUDE,
    CONF_NAME,
    CONF_NUMBER,
    CONF_UPDATE_INTERVAL,
)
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
CONF_WEATHER = "weather"
CONF_ZIP_CODE = "zip_code"
CONF_UNITS = "units"
# The large weather pictures, weather_icons/*.svg, in the order of WeatherArt (weather.h).
WEATHER_ART = [
    "clear-day",
    "clear-night",
    "partly-day",
    "partly-night",
    "cloudy",
    "fog",
    "rain",
    "heavy-rain",
    "sleet",
    "snow",
    "thunder",
]
WEATHER_ART_SIZE = 120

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
    "r72": "ts_r72",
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


def _zip_code(value):
    # Quoted in the YAML: unquoted, 02134 would lose its zero (or be read as octal).
    if not isinstance(value, str) or len(value) != 5 or not (value.isascii() and value.isdigit()):
        raise cv.Invalid('A US ZIP code: 5 digits in quotes, "12345"')
    return value


def _locate(config):
    """Turns a ZIP code into its position, once: the answer is kept in .esphome."""
    if CONF_ZIP_CODE not in config:
        return config
    zip_code = config[CONF_ZIP_CODE]
    url = f"https://api.zippopotam.us/us/{zip_code}"
    path: Path = external_files.compute_local_file_path("vista_ts_weather", url)
    try:
        # A ZIP code doesn't move, so a kept answer isn't checked again.
        data = path.read_bytes() if path.exists() else external_files.download_content(url, path)
    except cv.Invalid as e:
        raise cv.Invalid(
            f"Couldn't look up ZIP code {zip_code}: {e}. If it is right, give latitude and longitude instead",
            path=[CONF_ZIP_CODE],
        ) from e
    try:
        place = json.loads(data)["places"][0]
        latitude, longitude = float(place["latitude"]), float(place["longitude"])
    except (ValueError, KeyError, IndexError, TypeError) as e:
        path.unlink(missing_ok=True)
        raise cv.Invalid(
            f"No position for ZIP code {zip_code}: give latitude and longitude instead", path=[CONF_ZIP_CODE]
        ) from e
    return {**config, CONF_LATITUDE: latitude, CONF_LONGITUDE: longitude}


# Today's weather in the header and on the screensaver, straight from Open-Meteo.com (free for
# non-commercial use, no key); Home Assistant isn't involved.
WEATHER_SCHEMA = cv.All(
    cv.only_on_esp32,
    cv.Schema(
        {
            cv.Exclusive(CONF_ZIP_CODE, "place"): _zip_code,
            cv.Inclusive(CONF_LATITUDE, "position"): cv.float_range(min=-90, max=90),
            cv.Inclusive(CONF_LONGITUDE, "position"): cv.float_range(min=-180, max=180),
            cv.Optional(CONF_UNITS, default="imperial"): cv.one_of("imperial", "metric", lower=True),
            cv.Optional(CONF_UPDATE_INTERVAL, default="30min"): cv.All(
                cv.positive_time_period_milliseconds,
                cv.Range(min=cv.TimePeriod(minutes=10), max=cv.TimePeriod(hours=2)),
            ),
        }
    ),
    cv.has_exactly_one_key(CONF_ZIP_CODE, CONF_LATITUDE),
    _locate,
)


def _weather_url(config):
    # Two decimals, about a mile: all a forecast needs.
    unit = "fahrenheit" if config[CONF_UNITS] == "imperial" else "celsius"
    return (
        "https://api.open-meteo.com/v1/forecast"
        f"?latitude={config[CONF_LATITUDE]:.2f}&longitude={config[CONF_LONGITUDE]:.2f}"
        "&current=temperature_2m,weather_code,is_day"
        "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
        f"&temperature_unit={unit}&timezone=auto&forecast_days=1&format=csv"
    )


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
            cv.Optional(CONF_WEATHER): WEATHER_SCHEMA,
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
    lvgl_df.add_lv_use("font", "label", "image")
    lvgl_df.add_define("LV_DRAW_SW_SUPPORT_RGB565A8", "1")  # the weather pictures
    for font_id in config[CONF_FONTS].values():
        lvgl_df.get_esphome_fonts_used().add(font_id)
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


def _weather_art(name):
    """An SVG as LVGL's RGB565A8: the colors, 16 bits a pixel, then the alpha, 8 bits a pixel."""
    # Both come with ESPHome, which imports them only when needed too.
    from PIL import Image
    import resvg_py

    path = Path(__file__).parent / "weather_icons" / f"{name}.svg"
    png = resvg_py.svg_to_bytes(svg_path=str(path), width=WEATHER_ART_SIZE, height=WEATHER_ART_SIZE)
    rgba = Image.open(io.BytesIO(bytes(png))).convert("RGBA").tobytes()
    colors = bytearray()
    for i in range(0, len(rgba), 4):
        r, g, b = rgba[i : i + 3]
        colors += ((r >> 3) << 11 | (g >> 2) << 5 | b >> 3).to_bytes(2, "little")
    return bytes(colors) + rgba[3::4]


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
    # Only a device with weather needs the pictures (0.5 MB); the simulator always has them.
    if CONF_WEATHER in config or CORE.is_host:
        for i, name in enumerate(WEATHER_ART):
            data = _weather_art(name)
            arr = cg.progmem_array(cg.unique_global_id(f"vista_weather_{i}", cg.uint8), [HexInt(b) for b in data])
            cg.add(var.set_weather_art(i, arr, WEATHER_ART_SIZE))
    if CONF_WEATHER in config:
        weather = config[CONF_WEATHER]
        cg.add_define("USE_VISTA_TS_WEATHER")
        esp32.request_http_client()
        esp32.require_certificate_bundle()
        cg.add(var.set_weather_source(_weather_url(weather), weather[CONF_UPDATE_INTERVAL]))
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
