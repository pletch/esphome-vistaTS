#pragma once

// The touchscreen's pages: Security, Zones, Console, Events, Alerts, Partitions, Menu, Settings
// and Tools, plus the header and bottom bar every page shares and the screen-wide layers (alarm,
// entry delay, emergency sheet, panel connection, screensaver). Built in C++ with LVGL so they keep working when Home
// Assistant is down; laid out to match the approved mock-ups (PLAN.md section 2a) on a 1024x600 screen.

#include <array>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include <lvgl.h>

#include "esphome/components/font/font.h"
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"
#ifdef USE_SPEAKER
#include "esphome/components/speaker/speaker.h"
#endif
#ifdef USE_SWITCH
#include "esphome/components/switch/switch.h"
#endif
#ifdef USE_LIGHT
#include "esphome/components/light/light_state.h"
#endif
#ifdef USE_OUTPUT
#include "esphome/components/output/binary_output.h"
#endif

#include "alarm_model.h"
#include "annunciator.h"
#include "ha_model.h"
#include "status_led.h"
#include "weather.h"
#include "weather_client.h"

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
  R72,
  LCD,
  ICON20,
  ICON26,
  ICON40,
  ICON52,
  COUNT,
};

enum class Page : uint8_t {
  SECURITY,
  FAVORITES,
  DEVICES,
  ZONES,
  MENU,
  CONSOLE,
  EVENTS,
  ALERTS,
  PARTITIONS,
  SETTINGS,
  TOOLS,
  SCENES,
  CAMERAS,
};

// Settings kept on this screen (Settings page). In RAM for now; saved to flash in Phase 6.
struct ScreenSettings {
  uint8_t brightness{70};
  uint8_t night_brightness{20};
  uint8_t sleep_minutes{5};  // 0 = never
  uint8_t idle_show{0};      // 0 clock, 1 Security page, 2 screen off
  bool dim_at_night{true};
  uint8_t volume{1};  // 0 low, 1 medium, 2 high
  bool key_beeps{true};
  bool delay_beeps{true};
  uint8_t return_home_minutes{2};  // back to the home partition's Security page
  bool instant_default{false};
  bool events_need_code{false};  // as the 6270 here: the event log needs no code (Tim, Dec 2026)
  bool settings_need_code{true};
  bool clock_24h{false};
  // Spoken arming, disarming and alarm announcements (a fixed phrase list, PLAN.md); no zone names.
  // Alarm tones play either way.
  bool voice{true};
  // Arm with no code (the panel's quick arm, # + the arm key), as the 6270 can: it logs as user 0.
  // Disarming always needs a code.
  bool arm_without_code{false};
};
// Saved to flash as raw bytes: one byte per field, so no padding, and a new field needs a new key
// (SETTINGS_KEY in vista_ts_ui.cpp) so an old save isn't read into the wrong fields.
static_assert(sizeof(ScreenSettings) == 15, "ScreenSettings changed: update SETTINGS_KEY");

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
  // Home Assistant: only what the YAML lists is shown.
  void set_ha_backend(HaBackend *ha) { this->ha_ = ha; }
  // Keep Settings and Favorites across restarts (off for the screenshot run, so it's repeatable).
  void set_save_settings(bool on) { this->save_settings_ = on; }
  // New weather for the header and the screensaver: from the download, or a simulator script.
  void set_weather(const Weather &w);
  // A large weather picture: RGB565 with an alpha plane, square, from the SVGs at build time.
  void set_weather_art(size_t i, const uint8_t *data, uint16_t size);
#ifdef USE_VISTA_TS_WEATHER
  void set_weather_source(const char *url, uint32_t interval_ms) {
    this->weather_client_.set_url(url);
    this->weather_client_.set_interval(interval_ms);
  }
#endif
#ifdef USE_SPEAKER
  void set_speaker(speaker::Speaker *s) { this->speaker_ = s; }
  void set_voice_clip(int i, const uint8_t *pcm, size_t bytes) {
    this->ann_.set_clip(static_cast<Annunciator::Phrase>(i), pcm, bytes);
  }
#endif
#ifdef USE_SWITCH
  void set_amplifier(switch_::Switch *s) { this->amplifier_ = s; }
#endif
#ifdef USE_LIGHT
  void set_backlight(light::LightState *l) { this->backlight_ = l; }
#endif
#ifdef USE_OUTPUT
  // The red/green status LED (status_led.h).
  void set_status_led(output::BinaryOutput *green, output::BinaryOutput *red) {
    this->led_green_ = green;
    this->led_red_ = red;
  }
#endif
  void add_ha_entity(const std::string &id, const std::string &name, const std::string &area, uint8_t kind,
                     uint32_t icon, const std::string &note, int8_t arm);
  void add_ha_camera(const std::string &id, const std::string &name, const std::string &tag, const std::string &about);
  void add_ha_camera_control(const std::string &camera, const std::string &entity);
  void add_favorite(const std::string &id) { this->favorites_.push_back(id); }

  void setup() override;
  void loop() override;
  void dump_config() override;
  // After the lvgl component (PROCESSOR) has created the display.
  float get_setup_priority() const override { return setup_priority::PROCESSOR - 10.0f; }

  // For the simulator's scripted screenshots and for tests: act as a finger would.
  void show_page(const std::string &name);
  void tap(int32_t x, int32_t y);
  void type_code(const char *digits);
  // Simulator scripts: pretend the screen has been idle long enough for the screensaver.
  void show_screensaver();

  const lv_font_t *font(FontRole role) const;
  // Helpers shared with CodePad.
  lv_obj_t *box(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color, int32_t radius = 0);
  lv_obj_t *text(lv_obj_t *parent, FontRole role, uint32_t color, const std::string &str);
  lv_obj_t *icon(lv_obj_t *parent, FontRole role, uint32_t color, uint32_t codepoint);
  // beep: the key click (Settings > Sounds > Key beeps); off for a touch that only wakes the screen.
  void on_click(lv_obj_t *obj, std::function<void()> fn, bool beep = true);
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
  void build_partition_menu_();
  void build_emergency_();
  void build_overlay_pad_();
  void build_favorites_();
  void build_devices_();
  void build_scenes_();
  void build_cameras_();
  void build_not_ready_();
  void build_cancelled_();
  void build_locked_();
  void build_menu_();
  void build_events_();
  void build_alerts_();
  void build_partitions_();
  void build_settings_();
  void build_tools_();
  void build_entry_();
  void build_connection_();
  void build_saver_();

  // Refreshing (whenever the model or local UI state changes).
  void refresh_();
  void refresh_header_();
  void refresh_footer_();
  void refresh_security_();
  void refresh_zones_();
  void refresh_console_();
  void refresh_partition_menu_();
  void refresh_emergency_();
  void refresh_overlay_pad_();
  void refresh_favorites_();
  void refresh_devices_();
  void refresh_scenes_();
  void refresh_cameras_();
  void refresh_not_ready_();
  void refresh_cancelled_();
  static std::string silence_title_(const Partition &p);
  void scene_loop_();
  void refresh_menu_();
  void refresh_events_();
  void refresh_alerts_();
  void refresh_partitions_();
  void refresh_settings_();
  void refresh_tools_();
  void refresh_entry_();
  void refresh_connection_();
  void refresh_saver_();
  void rebuild_settings_pane_();
  void rebuild_tools_pane_();
  void rebuild_zone_grid_();

  // Actions.
  void go_(Page page);
  void start_pad_(PadAction action);
  void finish_pad_(const char *code);
  void cancel_pad_();
  void show_refused_();      // the panel refused a code
  void show_arm_failed_();  // the panel was told to arm and didn't
  void show_notice_(const std::string &title, const std::string &body);
  void select_partition_(uint8_t number);
  void open_emergency_(bool open);
  // A code pad over the page for one-off actions (code checks, other partitions, clear troubles).
  void ask_code_(const std::string &title, const std::string &sub, std::function<void(const char *)> done);
  void close_overlay_pad_();
  // Home Assistant tiles. Returns the tile; `mode` 0 normal, 1 choosing favorites (star), 2 editing
  // Favorites (remove).
  lv_obj_t *ha_tile_(lv_obj_t *parent, const HaEntity &e, int32_t x, int32_t y, int32_t w, int32_t h, int mode);
  // Lays tiles out on the 4-column grid; returns the y below the last row.
  int32_t ha_grid_(lv_obj_t *parent, const std::vector<const HaEntity *> &list, int32_t y, int mode, int start_col = 0);
  bool ha_up_() const;
  bool is_favorite_(const std::string &id) const;
  void toggle_favorite_(const std::string &id);
  // Runs a scene; one that arms asks for a code and arms the panel first.
  void run_scene_(const std::string &id);
  void scene_arm_(const std::string &id, const char *code, bool bypass);
  void security_shortcut_(int mode);  // Favorites' Security tile: mode = ArmMode, -1 = disarm
  // Opens `page`, first asking for a code the panel accepts if the page is protected.
  void open_protected_(Page page, bool master);
  void open_protected_(Page page) { this->open_protected_(page, page == Page::TOOLS); }
  bool page_unlocked_(Page page, bool master) const;
  Page back_target_() const;
  std::string clock_text_() const;
  bool panel_lost_() const;
  bool entry_active_(uint8_t *partition = nullptr) const;

  const Partition *active_partition_() const;
  const std::string &partition_name_(uint8_t number) const;
  bool alarm_active_(uint8_t *partition = nullptr) const;
  std::vector<const Zone *> zones_in_partition_() const;
  void dirty_() { this->dirty_flag_ = true; }
  // A wide-or-small label helper for list rows: one line, ends in "…" when too long.
  lv_obj_t *line_label_(lv_obj_t *parent, FontRole role, uint32_t color, int32_t x, int32_t y, int32_t w);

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
  uint8_t zone_filter_{0};  // 0 All, 1 Open, 2 Bypassed, 3 Trouble, 4 Fire & CO, 5 24-hour
  std::string console_sent_;
  uint32_t seen_version_{UINT32_MAX};
  bool dirty_flag_{true};
  std::string zone_grid_key_;
  Page previous_page_{Page::SECURITY};
  ScreenSettings settings_;
  // Flash copies of settings_ and favorites_: saved a few seconds after the last change.
  void load_saved_();
  void save_loop_();
  bool save_settings_{true};
  ESPPreferenceObject settings_pref_;
  ESPPreferenceObject favorites_pref_;
  ScreenSettings saved_settings_;
  std::vector<std::string> saved_favorites_;
  uint32_t unsaved_since_{0};
  // Protected pages stay open for 5 minutes after the panel accepts a code.
  uint32_t unlocked_at_{0};
  bool unlocked_master_{false};
  bool unlocked_any_{false};
  uint8_t gate_refusals_{0};
  uint32_t gate_locked_until_{0};
  uint32_t seen_refusals_{0};
  uint32_t seen_arm_failures_{0};
  std::function<void(const char *)> opad_done_;
  bool opad_open_{false};
  bool ever_connected_{false};
  uint32_t started_at_{0};     // first loop; millis() does not start at 0 in the simulator
  bool start_silent_{false};  // nothing from the panel in the first 30 s
  uint32_t lost_since_{0};
  bool saver_on_{false};
  // Backlight level as last set: 0 off, else percent; -1 not set yet.
  void backlight_loop_(bool urgent);
  // Sounds: the annunciator decides, this keeps the speaker fed about 120 ms ahead.
  void audio_loop_(const AlarmModel &m, uint32_t now);
  void play_test_(const std::string &name);
  Annunciator ann_;
  Annunciator::Pattern ann_logged_{Annunciator::Pattern::NONE};
  uint32_t said_logged_{0};
  uint32_t audio_sound_until_{0};  // when the last real sound handed to the speaker runs out
  uint32_t amp_lead_since_{0};     // when the speaker first took silence, the amplifier still off (0 = not)
  uint32_t audio_ahead_until_{0};  // when the audio already handed to the speaker runs out
#ifdef USE_SPEAKER
  speaker::Speaker *speaker_{nullptr};
  std::vector<uint8_t> audio_pending_;  // generated, not yet taken by the speaker
  bool audio_was_active_{false};
  bool audio_starting_{false};  // the pending chunk is waiting for the speaker to start
  uint32_t audio_underruns_{0}, audio_underrun_logged_{0};
#endif
#ifdef USE_SWITCH
  switch_::Switch *amplifier_{nullptr};
#endif
#ifdef USE_OUTPUT
  output::BinaryOutput *led_green_{nullptr}, *led_red_{nullptr};
  StatusLed led_{};
  bool led_set_{false};
#endif
  int backlight_set_{-1};
#ifdef USE_LIGHT
  light::LightState *backlight_{nullptr};
#endif
  uint32_t saver_shift_at_{0};
  uint8_t saver_step_{0};
  uint32_t clean_until_{0};
  uint8_t event_filter_{0};  // 0 All, then EventKind + 1
  size_t event_sel_{0};
  std::string event_key_;
  std::string alert_sel_;
  std::string alert_key_;
  uint8_t settings_section_{0};
  uint8_t tools_section_{0};
  std::set<uint16_t> test_seen_;
  uint32_t sound_until_{0};
  std::string sound_playing_;
  bool restart_armed_{false};
  uint8_t address_choice_{0};  // Tools > Panel address: picked, waiting for "Move"
  HaBackend *ha_{nullptr};
  std::vector<HaEntity> ha_entities_;  // from the YAML, handed to the backend at setup
  std::vector<HaCamera> ha_cameras_;
  std::vector<std::string> favorites_;  // saved to flash; the YAML's list until first changed
  uint32_t ha_version_seen_{0};
  bool ha_seen_up_{false};
  std::string area_{"All"};
  bool picking_{false};
  bool fav_edit_{false};
  int cam_open_{-1};
  std::string unlock_confirm_;  // lock waiting for its second tap
  std::string dev_key_, fav_key_, scn_key_, cam_key_;
  std::string nr_scene_;  // scene whose not-ready sheet is open
  std::string scene_pending_;
  uint8_t scene_part_{0};
  uint32_t scene_deadline_{0};
  uint32_t scene_refusal_base_{0};
  size_t scene_bypassed_{0};
  std::string scene_msg_;
  bool entry_shown_{false};
  uint32_t entry_refusal_base_{0};
  std::string lost_clock_;
  Weather weather_;
  std::array<lv_image_dsc_t, WEATHER_ART_COUNT> weather_art_{};
  bool weather_known_{false};
  uint32_t weather_at_{0};  // when it arrived; hidden once too old
#ifdef USE_VISTA_TS_WEATHER
  WeatherClient weather_client_;
#endif
  std::string partitions_key_;
  std::string tools_key_;
  uint32_t opad_refusal_base_{0};

  // Widgets.
  lv_obj_t *root_{nullptr};
  struct {
    lv_obj_t *bar, *line, *chip, *chip_icon, *chip_text, *back, *title, *part, *part_text, *part_arrow;
    lv_obj_t *panel_dot, *panel_text, *ha_dot, *ha_text, *clock, *weather_icon, *weather_text;
  } hdr_{};
  struct {
    lv_obj_t *bar, *line, *alerts, *battery;
    std::array<lv_obj_t *, 5> tabs;
    lv_obj_t *emergency;
  } ftr_{};
  struct {
    lv_obj_t *page, *card, *badge, *badge_icon, *title, *sub, *top_line, *silence;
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
    std::array<lv_obj_t *, 6> chips;  // ZONE_CHIPS
  } zon_{};
  CodePad zone_pad_;
  struct {
    lv_obj_t *page, *line1, *line2, *sent;
    std::array<lv_obj_t *, 3> led_dot, led_text;
  } con_{};
  struct {
    lv_obj_t *page;
    std::array<lv_obj_t *, 3> tiles, bars, notes;
  } emg_{};
  struct {
    lv_obj_t *catcher, *menu;
    std::vector<lv_obj_t *> items;
  } pmenu_{};
  struct {
    lv_obj_t *layer, *card, *title, *sub;
  } opad_{};
  CodePad overlay_pad_;
  // "Alarm cancelled": shown once per cancel the panel reports, until OK or a minute passes.
  struct {
    lv_obj_t *layer, *body;
  } cancel_{};
  uint32_t cancels_seen_{0};
  bool cancels_primed_{false};
  uint32_t cancel_shown_ms_{0};
  bool cancel_open_{false};
  struct {
    lv_obj_t *layer, *title, *body;
  } locked_{};
  uint32_t refused_at_{0};
  bool refused_open_{false};  // that pop-up shows a refused code: closes by itself
  bool silenced_seen_{false};  // the silence pad's title follows the first/second code + Off
  struct {
    lv_obj_t *page, *note, *add, *edit, *grid;
  } fav_{};
  struct {
    lv_obj_t *page, *chips, *pick, *grid;
  } dev_{};
  struct {
    lv_obj_t *page, *note, *grid;
  } scn_{};
  struct {
    lv_obj_t *page, *grid, *detail;
    std::vector<lv_obj_t *> updated;  // "Updated 9:38:12 PM" per camera shown
  } cam_{};
  struct {
    lv_obj_t *layer, *card, *title, *sub, *list, *note, *bypass;
  } nr_{};
  struct {
    lv_obj_t *page;
    std::vector<lv_obj_t *> tile_subs;  // second line of each tile, refreshed
    std::vector<lv_obj_t *> tiles;
    std::vector<Page> tile_pages;
  } menu_{};
  struct {
    lv_obj_t *page, *list, *summary;
    std::array<lv_obj_t *, 6> chips;
    lv_obj_t *d_badge, *d_icon, *d_title, *d_when, *d_note;
    std::array<lv_obj_t *, 4> d_key, d_val;
  } evt_{};
  struct {
    lv_obj_t *page, *list, *empty, *detail;
    lv_obj_t *d_badge, *d_icon, *d_title, *d_sub, *d_what, *d_todo, *d_clear;
  } alr_{};
  struct {
    lv_obj_t *page;
    std::vector<lv_obj_t *> cards;
  } prt_{};
  struct {
    lv_obj_t *page, *pane;
    std::vector<lv_obj_t *> nav;
  } set_{};
  struct {
    lv_obj_t *page, *pane;
    std::vector<lv_obj_t *> nav;
    lv_obj_t *bus_stats[4], *bus_log, *test_list, *touch_area, *sound_note;
  } tls_{};
  struct {
    lv_obj_t *layer, *who, *digits, *bar, *msg;
  } ent_{};
  CodePad entry_pad_;
  struct {
    lv_obj_t *boot, *boot_steps[3], *silent, *lost, *lost_title, *lost_text, *lost_card_sub;
  } conn_{};
  struct {
    lv_obj_t *layer, *block, *clock, *ampm, *date, *pill, *pill_icon, *pill_text, *trouble, *emergency;
    lv_obj_t *card, *art, *temp, *now;                   // the weather card
    std::array<lv_obj_t *, 3> day_label, day_value;  // High, Low, Rain
  } saver_{};
  struct {
    lv_obj_t *layer, *count;
  } clean_{};
};

}  // namespace vista_ts_ui
}  // namespace esphome
