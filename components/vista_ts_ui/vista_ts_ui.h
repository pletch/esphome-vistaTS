#pragma once

// The alarm screens: Security, Zones and Console, plus the header and bottom bar every page
// shares. Built in C++ with LVGL so they keep working when Home Assistant is down; laid out to
// match the approved mock-ups (PLAN.md section 2a) on a 1024x600 screen.

#include <array>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include <lvgl.h>

#include "esphome/components/font/font.h"
#include "esphome/core/component.h"

#include "alarm_model.h"

namespace esphome {
namespace vista_ts_ui {

enum class FontRole : uint8_t {
  R12,
  R12M,
  R14,
  R14M,
  R16,
  R16M,
  R18M,
  R22M,
  R26M,
  R30,
  R34M,
  DIGITS,
  LCD,
  ICON20,
  ICON26,
  ICON40,
  ICON52,
  COUNT,
};

enum class Page : uint8_t { SECURITY, FAVORITES, DEVICES, ZONES, MENU, CONSOLE };

// What a completed code entry does.
enum class PadAction : uint8_t { NONE, ARM, DISARM, CANCEL_ARMING, BYPASS_OPEN, BYPASS_SELECTED, SILENCE };

class VistaTsUi;

// A 4-digit code pad: dots, a 3x4 keypad and an optional Cancel. Used on the Security page and
// over the Zones page. The digits live only in `digits_` and are wiped after every use.
class CodePad {
 public:
  // `width` is the parent's width: LVGL has not laid the parent out yet when this runs.
  void build(VistaTsUi *ui, lv_obj_t *parent, int32_t width, int32_t top, int32_t key_h);
  void begin(const std::string &title, bool can_cancel);
  void set_title(const std::string &title);
  void set_colors(uint32_t key_bg);
  lv_obj_t *instant_row() { return this->instant_row_; }
  int32_t keys_top() const { return this->keys_top_; }
  void set_keys_top(int32_t top);
  // Press keys as a finger would (simulator scripts and tests).
  void type(const char *keys) {
    for (const char *k = keys; *k; k++)
      this->press_(*k);
  }

  std::function<void(const char *code)> on_complete;
  std::function<void()> on_cancel;

 protected:
  void press_(char key);
  void wipe_();
  void show_dots_();

  VistaTsUi *ui_{nullptr};
  lv_obj_t *box_{nullptr};
  lv_obj_t *title_{nullptr};
  std::array<lv_obj_t *, 4> dots_{};
  std::vector<lv_obj_t *> keys_;
  lv_obj_t *keys_box_{nullptr};
  lv_obj_t *cancel_{nullptr};
  lv_obj_t *instant_row_{nullptr};
  int32_t keys_top_{0};
  int32_t key_h_{56};
  char digits_[5]{};
  uint8_t count_{0};
};

class VistaTsUi : public Component {
 public:
  void set_backend(AlarmBackend *backend) { this->backend_ = backend; }
  void set_font(FontRole role, font::Font *font) { this->fonts_[static_cast<size_t>(role)] = font; }
  void add_partition(uint8_t number, const std::string &name) { this->partition_names_.emplace_back(number, name); }
  void set_arm_modes(uint8_t mask) { this->arm_modes_ = mask; }
  void set_instant_modes(uint8_t mask) { this->instant_modes_ = mask; }

  void setup() override;
  void loop() override;
  void dump_config() override;
  // After the lvgl component (PROCESSOR) has created the display.
  float get_setup_priority() const override { return setup_priority::PROCESSOR - 10.0f; }

  // For the simulator's scripted screenshots and for tests: act as a finger would.
  void show_page(const std::string &name);
  void tap(int32_t x, int32_t y);
  void type_code(const char *digits);

  const lv_font_t *font(FontRole role) const;
  // Helpers shared with CodePad.
  lv_obj_t *box(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color, int32_t radius = 0);
  lv_obj_t *text(lv_obj_t *parent, FontRole role, uint32_t color, const std::string &str);
  lv_obj_t *icon(lv_obj_t *parent, FontRole role, uint32_t color, uint32_t codepoint);
  void on_click(lv_obj_t *obj, std::function<void()> fn);
  // Fires fn once the press has lasted ms. progress gets 0..1 while held and -1 when the press ends
  // or slides off; sliding off cancels the hold until the next fresh press.
  void on_hold(lv_obj_t *obj, uint32_t ms, std::function<void()> fn, std::function<void(float)> progress = nullptr);

 protected:
  // Building (once).
  void build_header_();
  void build_footer_();
  void build_security_();
  void build_zones_();
  void build_console_();
  void build_placeholder_();
  void build_partition_menu_();
  void build_emergency_();

  // Refreshing (whenever the model or local UI state changes).
  void refresh_();
  void refresh_header_();
  void refresh_footer_();
  void refresh_security_();
  void refresh_zones_();
  void refresh_console_();
  void refresh_partition_menu_();
  void refresh_emergency_();
  void rebuild_zone_grid_();

  // Actions.
  void go_(Page page);
  void start_pad_(PadAction action);
  void finish_pad_(const char *code);
  void cancel_pad_();
  void select_partition_(uint8_t number);
  void open_emergency_(bool open);

  const Partition *active_partition_() const;
  const std::string &partition_name_(uint8_t number) const;
  bool alarm_active_(uint8_t *partition = nullptr) const;
  std::vector<const Zone *> zones_in_partition_() const;
  void dirty_() { this->dirty_flag_ = true; }

  AlarmBackend *backend_{nullptr};
  std::array<font::Font *, static_cast<size_t>(FontRole::COUNT)> fonts_{};
  std::vector<std::pair<uint8_t, std::string>> partition_names_;
  uint8_t arm_modes_{0b111};
  uint8_t instant_modes_{0b011};

  // Local UI state.
  Page page_{Page::SECURITY};
  uint8_t partition_{1};
  bool partition_menu_open_{false};
  bool emergency_open_{false};
  PadAction pad_action_{PadAction::NONE};
  ArmMode pad_mode_{ArmMode::AWAY};
  bool pad_instant_{false};
  std::set<uint16_t> selected_;
  uint8_t zone_filter_{0};  // 0 All, 1 Open, 2 Bypassed, 3 Trouble, 4 Fire & CO
  std::string console_sent_;
  uint32_t seen_version_{UINT32_MAX};
  bool dirty_flag_{true};
  std::string zone_grid_key_;

  // Widgets.
  lv_obj_t *root_{nullptr};
  struct {
    lv_obj_t *bar, *line, *chip, *chip_icon, *chip_text, *back, *title, *part, *part_text, *part_arrow;
    lv_obj_t *panel_dot, *panel_text, *ha_dot, *ha_text, *clock;
  } hdr_{};
  struct {
    lv_obj_t *bar, *line, *alerts;
    std::array<lv_obj_t *, 5> tabs;
    lv_obj_t *emergency;
  } ftr_{};
  struct {
    lv_obj_t *page, *card, *badge, *badge_icon, *title, *sub, *top_line;
    std::array<lv_obj_t *, 4> rows, row_dot, row_label, row_value, row_line;
    lv_obj_t *not_ready, *modes;
    std::vector<lv_obj_t *> mode_tiles;
    lv_obj_t *shortcuts;
    lv_obj_t *pad_card;
    lv_obj_t *instant_switch, *instant_knob, *instant_note;
    lv_obj_t *exit_card, *exit_title, *exit_digits;
    lv_obj_t *disarm_tile;
  } sec_{};
  CodePad sec_pad_;
  struct {
    lv_obj_t *page, *chips_box, *select_open, *armed_note, *scroll, *bar, *bar_text, *overlay;
    std::array<lv_obj_t *, 5> chips;
  } zon_{};
  CodePad zone_pad_;
  struct {
    lv_obj_t *page, *line1, *line2, *sent;
    std::array<lv_obj_t *, 3> led_dot, led_text;
  } con_{};
  lv_obj_t *placeholder_{nullptr};
  lv_obj_t *placeholder_text_{nullptr};
  struct {
    lv_obj_t *page;
    std::array<lv_obj_t *, 3> tiles, bars, notes;
  } emg_{};
  struct {
    lv_obj_t *catcher, *menu;
    std::vector<lv_obj_t *> items;
  } pmenu_{};
};

}  // namespace vista_ts_ui
}  // namespace esphome
