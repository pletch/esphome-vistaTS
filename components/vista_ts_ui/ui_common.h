#pragma once

// Palette, icons, geometry and small LVGL helpers shared by the page files. Internal to
// vista_ts_ui; include after vista_ts_ui.h.

#include <string>

#include <lvgl.h>

#include "alarm_model.h"
#include "ha_model.h"

namespace esphome {
namespace vista_ts_ui {

// ---- Palette (dark, Home Assistant tile style; PLAN.md section 2a) ----
static constexpr uint32_t C_BG = 0x111318, C_CARD = 0x1c1f26, C_CTRL = 0x2a2e37, C_LINE = 0x23262e, C_FOOT = 0x15171c,
                          C_TEXT = 0xe8eaed, C_MUTED = 0x9aa0a8, C_SOFT = 0xc4c7cc, C_SEL_BG = 0x0d3a52,
                          C_SEL_FG = 0x81d4fa, C_TAB = 0xaeb3ba, C_BORDER = 0x30343d, C_GREEN = 0x66bb6a,
                          C_GREEN_FG = 0x81c784, C_ORANGE = 0xffb74d, C_ORANGE_FG = 0xffcc80, C_RED = 0xef5350,
                          C_RED_FG = 0xef9a9a, C_RED_TITLE = 0xffcdd2, C_BLUE = 0x64b5f6, C_DIM = 0x5f6368;
// Alarm takeover.
static constexpr uint32_t A_PAGE = 0x3a0d0d, A_CARD = 0x5a1616, A_HEAD = 0xb71c1c, A_FOOT = 0x2a0a0a, A_LINE = 0x6d2424,
                          A_KEY = 0x7a2222;

// ---- Material Design Icons codepoints (see ui/fonts.yaml) ----
static constexpr uint32_t I_SHIELD_CHECK = 0xF0565, I_SHIELD_ALERT = 0xF0ECC, I_SHIELD_LOCK = 0xF099D,
                          I_SHIELD = 0xF0499, I_HOME = 0xF02DE, I_NIGHT = 0xF0594, I_EXIT = 0xF0A48, I_DOOR = 0xF081A,
                          I_WINDOW = 0xF11DB, I_MOTION = 0xF0D91, I_GLASS = 0xF1873, I_SMOKE = 0xF0392, I_CO = 0xF12FE,
                          I_LOCK = 0xF033E, I_UNLOCK = 0xF0FC6, I_FIRE = 0xF0238, I_POLICE = 0xF1167,
                          I_MEDICAL = 0xF06EF, I_STAR = 0xF04CE, I_DASH = 0xF056E, I_MENU = 0xF035C,
                          I_BACKSPACE = 0xF0B5C, I_DOWN = 0xF0140, I_LEFT = 0xF0141, I_LIST = 0xF0279,
                          I_KEYBOARD = 0xF030C, I_CHECK = 0xF012C, I_ALERT = 0xF0028, I_ZONES = 0xF0FE6;
// Added for the Menu, Events, Alerts, Settings, Tools and Home Assistant pages.
static constexpr uint32_t I_COG = 0xF0493, I_WRENCH = 0xF05B7, I_HISTORY = 0xF02DA, I_BELL = 0xF009A,
                          I_PLUG_OFF = 0xF06A6, I_PHONE = 0xF03F2, I_BATTERY_ALERT = 0xF0083, I_BULB = 0xF0335,
                          I_STAR_OUTLINE = 0xF04D2, I_SPARKLES = 0xF0674, I_CCTV = 0xF07AE, I_VOLUME = 0xF057E,
                          I_VOLUME_OFF = 0xF0581, I_MONITOR = 0xF0379, I_WIFI = 0xF05A9, I_CLOCK = 0xF0150,
                          I_INFO = 0xF02FD, I_RESTART = 0xF0709, I_BROOM = 0xF00E2, I_TAP = 0xF0741, I_PULSE = 0xF0430,
                          I_TEST = 0xF0668, I_THERMO = 0xF050F, I_WATER = 0xF058E, I_FAN = 0xF0210, I_GARAGE = 0xF06D9,
                          I_GARAGE_OPEN = 0xF06DA, I_BLINDS = 0xF00AC, I_POWER = 0xF0425, I_THERMOSTAT = 0xF0393,
                          I_WEATHER = 0xF0595, I_RIGHT = 0xF0142, I_PLUS = 0xF0415, I_MINUS = 0xF0374,
                          I_CLOSE = 0xF0156, I_DOMAIN = 0xF01D7, I_CHECK_CIRCLE = 0xF05E0, I_ALERT_TRI = 0xF0026,
                          I_DOOR_OPEN = 0xF081C, I_LINK_OFF = 0xF0338, I_SYNC = 0xF04E6, I_PLAY = 0xF040A;
// Home Assistant tiles.
static constexpr uint32_t I_BLINDS_OPEN = 0xF1011, I_SNOW = 0xF0717, I_WATER_DROP = 0xF058C, I_SUN = 0xF0599,
                          I_MOVIE = 0xF0FCE, I_DINNER = 0xF0A70, I_PARTY = 0xF1056, I_CLOSE_CIRCLE = 0xF0159,
                          I_COFFEE = 0xF109F, I_PIPE_LEAK = 0xF0889, I_SOCKET = 0xF07E9, I_VIDEO_OFF = 0xF0568,
                          I_PENCIL = 0xF03EB;
static constexpr uint32_t C_YELLOW = 0xffd54f, C_PURPLE = 0xb39ddb, C_AMBER = 0xffb74d, C_HEAT = 0xff8a65,
                          C_LOCKED = 0x81c784;

// ---- Geometry: 1024x600, header 52, footer 60, content inset 16/14 ----
static constexpr int32_t W = 1024, H = 600, HEAD_H = 52, FOOT_H = 60, PAD_X = 16, PAD_Y = 14, GAP = 12;
static constexpr int32_t TOP = HEAD_H + PAD_Y;                      // 66
static constexpr int32_t BODY_H = H - HEAD_H - FOOT_H - 2 * PAD_Y;  // 460
static constexpr int32_t COL_W = (W - 2 * PAD_X - GAP) / 2;         // 490
static constexpr int32_t RIGHT_X = PAD_X + COL_W + GAP;             // 518

inline std::string utf8(uint32_t cp) {
  std::string s;
  if (cp < 0x80) {
    s += static_cast<char>(cp);
  } else if (cp < 0x800) {
    s += static_cast<char>(0xC0 | (cp >> 6));
    s += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    s += static_cast<char>(0xE0 | (cp >> 12));
    s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    s += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    s += static_cast<char>(0xF0 | (cp >> 18));
    s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    s += static_cast<char>(0x80 | (cp & 0x3F));
  }
  return s;
}

inline void show(lv_obj_t *obj, bool visible) { lv_obj_set_hidden(obj, !visible); }
inline void set_bg(lv_obj_t *obj, uint32_t color) { lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0); }
inline void set_fg(lv_obj_t *obj, uint32_t color) { lv_obj_set_style_text_color(obj, lv_color_hex(color), 0); }
inline void set_text(lv_obj_t *label, const std::string &str) { lv_label_set_text(label, str.c_str()); }
inline void set_icon(lv_obj_t *label, uint32_t cp) { lv_label_set_text(label, utf8(cp).c_str()); }
inline void center_in(lv_obj_t *obj) { lv_obj_align(obj, LV_ALIGN_CENTER, 0, 0); }

inline uint32_t zone_icon(ZoneType t) {
  switch (t) {
    case ZoneType::DOOR:
      return I_DOOR;
    case ZoneType::WINDOW:
      return I_WINDOW;
    case ZoneType::MOTION:
      return I_MOTION;
    case ZoneType::GLASS:
      return I_GLASS;
    case ZoneType::SMOKE:
      return I_SMOKE;
    case ZoneType::CO:
      return I_CO;
    default:
      return I_SHIELD;
  }
}

}  // namespace vista_ts_ui
}  // namespace esphome
