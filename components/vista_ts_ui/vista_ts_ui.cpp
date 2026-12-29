#include "vista_ts_ui.h"
#include "ui_common.h"

#include <algorithm>
#include <cstring>
#include <ctime>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome {
namespace vista_ts_ui {

static const char *const TAG = "vista_ts_ui";

// ======================================================================================
// Helpers
// ======================================================================================

const lv_font_t *VistaTsUi::font(FontRole role) const {
  auto *f = this->fonts_[static_cast<size_t>(role)];
  return f != nullptr ? f->get_lv_font() : LV_FONT_DEFAULT;
}

lv_obj_t *VistaTsUi::box(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color, int32_t radius) {
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_scrollable(o, false);
  lv_obj_set_clickable(o, false);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  set_bg(o, color);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, radius, 0);
  return o;
}

lv_obj_t *VistaTsUi::text(lv_obj_t *parent, FontRole role, uint32_t color, const std::string &str) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_remove_style_all(l);
  lv_obj_set_style_text_font(l, this->font(role), 0);
  set_fg(l, color);
  set_text(l, str);
  return l;
}

lv_obj_t *VistaTsUi::icon(lv_obj_t *parent, FontRole role, uint32_t color, uint32_t codepoint) {
  return this->text(parent, role, color, utf8(codepoint));
}

namespace {
using Callback = std::function<void()>;
struct Hold {
  Callback fn;
  std::function<void(float)> progress;
  uint32_t ms;
  uint32_t start{0};
  bool active{false};
};
}  // namespace

void VistaTsUi::on_click(lv_obj_t *obj, std::function<void()> fn, bool beep) {
  lv_obj_set_clickable(obj, true);
  // Every button gives a key click (Settings > Sounds > Key beeps).
  auto *cb = new Callback([this, beep, fn = std::move(fn)]() {
    if (beep)
      this->ann_.key();
    fn();
  });
  lv_obj_add_event_cb(
      obj,
      [](lv_event_t *e) {
        // Run a copy: many handlers rebuild the page, which deletes this object and with it
        // the original (LV_EVENT_DELETE below) while it would still be running.
        Callback fn = *static_cast<Callback *>(lv_event_get_user_data(e));
        fn();
      },
      LV_EVENT_CLICKED, cb);
  lv_obj_add_event_cb(
      obj, [](lv_event_t *e) { delete static_cast<Callback *>(lv_event_get_user_data(e)); }, LV_EVENT_DELETE, cb);
}

// Press-and-hold, used for the emergency tiles so a brush of the screen can't raise an alarm.
void VistaTsUi::on_hold(lv_obj_t *obj, uint32_t ms, std::function<void()> fn, std::function<void(float)> progress) {
  lv_obj_set_clickable(obj, true);
  auto *h = new Hold{std::move(fn), std::move(progress), ms};
  lv_obj_add_event_cb(
      obj,
      [](lv_event_t *e) {
        auto *h = static_cast<Hold *>(lv_event_get_user_data(e));
        switch (lv_event_get_code(e)) {
          case LV_EVENT_PRESSED:
            h->start = lv_tick_get();
            h->active = true;
            if (h->progress)
              h->progress(0.0f);
            break;
          case LV_EVENT_PRESSING:
            if (!h->active)
              break;
            if (lv_tick_elaps(h->start) >= h->ms) {
              h->active = false;
              if (h->progress)
                h->progress(-1.0f);
              Callback fn = h->fn;  // a copy, as in on_click: the handler may delete this object
              fn();
            } else if (h->progress) {
              h->progress(static_cast<float>(lv_tick_elaps(h->start)) / h->ms);
            }
            break;
          case LV_EVENT_RELEASED:
          case LV_EVENT_PRESS_LOST:
            if (h->active && h->progress)
              h->progress(-1.0f);
            h->active = false;
            break;
          case LV_EVENT_DELETE:
            delete h;
            break;
          default:
            break;
        }
      },
      LV_EVENT_ALL, h);
}

// ======================================================================================
// CodePad
// ======================================================================================

void CodePad::build(VistaTsUi *ui, lv_obj_t *parent, int32_t w, int32_t top, int32_t key_h) {
  this->ui_ = ui;
  this->box_ = parent;
  this->key_h_ = key_h;
  this->title_ = ui->text(parent, FontRole::R18M, C_TEXT, "");
  lv_obj_align(this->title_, LV_ALIGN_TOP_MID, 0, top);
  for (int i = 0; i < 4; i++) {
    lv_obj_t *d = ui->box(parent, (w - 98) / 2 + i * 28, top + 34, 14, 14, C_TEXT, 7);
    lv_obj_set_style_border_width(d, 2, 0);
    lv_obj_set_style_border_color(d, lv_color_hex(C_SOFT), 0);
    this->dots_[i] = d;
  }
  // Optional row between the dots and the keys (the Instant switch on the Security pad).
  this->instant_row_ = ui->box(parent, (w - 304) / 2, top + 62, 304, 40, C_CARD, 0);
  lv_obj_set_style_bg_opa(this->instant_row_, LV_OPA_TRANSP, 0);
  this->keys_box_ = ui->box(parent, (w - 304) / 2, top + 62, 304, 4 * key_h + 24, C_CARD, 0);
  lv_obj_set_style_bg_opa(this->keys_box_, LV_OPA_TRANSP, 0);
  this->keys_top_ = top + 62;
  static const char LABELS[] = "123456789C0<";
  for (int i = 0; i < 12; i++) {
    char k = LABELS[i];
    lv_obj_t *key = ui->box(this->keys_box_, (i % 3) * 104, (i / 3) * (key_h + 8), 96, key_h, C_CTRL, 14);
    lv_obj_set_style_bg_color(key, lv_color_hex(0x3a3f4a), LV_STATE_PRESSED);
    lv_obj_t *l = k == '<' ? ui->icon(key, FontRole::ICON26, C_TEXT, I_BACKSPACE)
                           : ui->text(key, FontRole::R26M, C_TEXT, std::string(1, k));
    center_in(l);
    ui->on_click(key, [this, k]() { this->press_(k); });
    this->keys_.push_back(key);
  }
  this->cancel_ = ui->box(parent, (w - 120) / 2, this->keys_top_ + 4 * key_h + 24 + 12, 120, 36, C_CARD, 18);
  lv_obj_set_style_bg_opa(this->cancel_, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(this->cancel_, 1, 0);
  lv_obj_set_style_border_color(this->cancel_, lv_color_hex(C_BORDER), 0);
  center_in(ui->text(this->cancel_, FontRole::R14, C_SOFT, "Cancel"));
  ui->on_click(this->cancel_, [this]() {
    this->wipe_();
    if (this->on_cancel)
      this->on_cancel();
  });
  this->show_dots_();
}

void CodePad::set_keys_top(int32_t top) {
  this->keys_top_ = top;
  lv_obj_set_y(this->keys_box_, top);
  lv_obj_set_y(this->cancel_, top + 4 * this->key_h_ + 24 + 12);
}

void CodePad::begin(const std::string &title, bool can_cancel) {
  this->wipe_();
  this->set_title(title);
  show(this->cancel_, can_cancel);
}

void CodePad::set_title(const std::string &title) { set_text(this->title_, title); }

void CodePad::set_colors(uint32_t key_bg) {
  for (auto *k : this->keys_)
    set_bg(k, key_bg);
}

void CodePad::press_(char key) {
  if (key == 'C') {
    this->wipe_();
    return;
  }
  if (key == '<') {
    if (this->count_ > 0)
      this->digits_[--this->count_] = 0;
    this->show_dots_();
    return;
  }
  if (this->count_ < 4)
    this->digits_[this->count_++] = key;
  this->show_dots_();
  if (this->count_ == 4) {
    char code[5];
    memcpy(code, this->digits_, sizeof(code));
    this->wipe_();
    if (this->on_complete)
      this->on_complete(code);
    memset(code, 0, sizeof(code));
  }
}

void CodePad::wipe_() {
  memset(this->digits_, 0, sizeof(this->digits_));
  this->count_ = 0;
  this->show_dots_();
}

void CodePad::show_dots_() {
  for (int i = 0; i < 4; i++)
    lv_obj_set_style_bg_opa(this->dots_[i], i < this->count_ ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
}

// ======================================================================================
// Setup
// ======================================================================================

// ---- Saved settings ----------------------------------------------------------------------

static constexpr uint32_t SETTINGS_KEY = 0x76547303;   // "vTs" + layout 3 of ScreenSettings (+quick arm)
static constexpr uint32_t FAVORITES_KEY = 0x76547401;  // layout 1 of SavedFavorites
static constexpr uint32_t PAD_TIMEOUT_MS = 30000;      // a code pad left open closes
static constexpr uint32_t SAVE_AFTER_MS = 5000;        // a run of changes is written once
// The Zones page filters, in the order of zone_filter_.
static constexpr int ZONE_CHIPS = 6;
static const char *const ZONE_CHIP_NAMES[ZONE_CHIPS] = {"All", "Open", "Bypassed", "Trouble", "Fire & CO", "24-hour"};

// Favorites by entity id hash, in order. Ids no longer listed in the YAML are dropped on load.
struct SavedFavorites {
  uint8_t count;
  uint32_t ids[31];
};

void VistaTsUi::load_saved_() {
  this->saved_settings_ = this->settings_;
  this->saved_favorites_ = this->favorites_;
  if (!this->save_settings_)
    return;
  this->settings_pref_ = global_preferences->make_preference<ScreenSettings>(SETTINGS_KEY, true);
  this->favorites_pref_ = global_preferences->make_preference<SavedFavorites>(FAVORITES_KEY, true);
  ScreenSettings st;
  if (this->settings_pref_.load(&st)) {
    // Out-of-range values (a damaged save) fall back to the defaults for that field.
    ScreenSettings def;
    auto in = [](uint8_t v, uint8_t lo, uint8_t hi) { return v >= lo && v <= hi; };
    if (!in(st.brightness, 10, 100))
      st.brightness = def.brightness;
    if (!in(st.night_brightness, 10, 60))
      st.night_brightness = def.night_brightness;
    if (!in(st.idle_show, 0, 2))
      st.idle_show = def.idle_show;
    if (!in(st.volume, 0, 2))
      st.volume = def.volume;
    if (!in(st.sleep_minutes, 0, 60))
      st.sleep_minutes = def.sleep_minutes;
    if (!in(st.return_home_minutes, 0, 60))
      st.return_home_minutes = def.return_home_minutes;
    this->settings_ = st;
    ESP_LOGD(TAG, "Settings loaded from flash");
  }
  SavedFavorites sf{};
  if (this->favorites_pref_.load(&sf) && sf.count <= 31) {
    this->favorites_.clear();
    for (uint8_t i = 0; i < sf.count; i++) {
      for (auto &e : this->ha_entities_) {
        if (fnv1_hash(e.id) == sf.ids[i]) {
          this->favorites_.push_back(e.id);
          break;
        }
      }
    }
    ESP_LOGD(TAG, "Favorites loaded from flash: %u", static_cast<unsigned>(this->favorites_.size()));
  }
  this->saved_settings_ = this->settings_;
  this->saved_favorites_ = this->favorites_;
}

void VistaTsUi::save_loop_() {
  if (!this->save_settings_)
    return;
  const bool changed = memcmp(&this->settings_, &this->saved_settings_, sizeof(ScreenSettings)) != 0 ||
                       this->favorites_ != this->saved_favorites_;
  if (!changed) {
    this->unsaved_since_ = 0;
    return;
  }
  const uint32_t now = millis();
  if (this->unsaved_since_ == 0) {
    this->unsaved_since_ = now == 0 ? 1 : now;
    return;
  }
  if (now - this->unsaved_since_ < SAVE_AFTER_MS)
    return;
  SavedFavorites sf{};
  for (auto &id : this->favorites_) {
    if (sf.count == 31)
      break;
    sf.ids[sf.count++] = fnv1_hash(id);
  }
  bool ok = this->settings_pref_.save(&this->settings_) && this->favorites_pref_.save(&sf);
  // Written now rather than at the next periodic flush, so a restart soon after keeps the change.
  ok = global_preferences->sync() && ok;
  ESP_LOGD(TAG, "Settings %s", ok ? "saved" : "not saved");
  this->saved_settings_ = this->settings_;
  this->saved_favorites_ = this->favorites_;
  this->unsaved_since_ = 0;
}

void VistaTsUi::setup() {
#ifdef USE_SPEAKER
  // 16 kHz, 16-bit stereo (the same samples in both channels).
  if (this->speaker_ != nullptr)
    this->speaker_->set_audio_stream_info(audio::AudioStreamInfo(16, 2, Annunciator::RATE));
#endif
  if (this->backend_ == nullptr) {
    ESP_LOGE(TAG, "No backend");
    this->mark_failed();
    return;
  }
  if (this->partition_names_.empty())
    this->partition_names_.emplace_back(1, "");
  this->partition_ = this->partition_names_.front().first;

  // Everything hangs off one full-screen object on the active LVGL page. The YAML declares that
  // page with no widgets; nothing else may own objects on it.
  lv_obj_t *scr = lv_screen_active();
  lv_obj_set_scrollable(scr, false);
  this->root_ = this->box(scr, 0, 0, W, H, C_BG);

  // Creation order is stacking order: pages, then the header and footer, then the layers that
  // cover them.
  this->build_security_();
  this->build_zones_();
  this->build_console_();
  // Hand the YAML's Home Assistant entities to the backend; it tracks only these.
  if (this->ha_ != nullptr) {
    for (auto &e : this->ha_entities_)
      this->ha_->add_entity(e);
    for (auto &c : this->ha_cameras_)
      this->ha_->add_camera(c);
  }
  this->load_saved_();
  this->build_favorites_();
  this->build_devices_();
  this->build_scenes_();
  this->build_cameras_();
  this->build_menu_();
  this->build_events_();
  this->build_alerts_();
  this->build_partitions_();
  this->build_settings_();
  this->build_tools_();
  this->build_header_();
  this->build_footer_();
  this->build_connection_();
  this->build_entry_();
  this->build_emergency_();
  this->build_not_ready_();
  this->build_cancelled_();
  this->build_locked_();
  this->build_overlay_pad_();
  this->build_partition_menu_();
  this->build_saver_();
  this->go_(Page::SECURITY);
#ifdef USE_VISTA_TS_WEATHER
  this->weather_client_.start();
#endif
}

void VistaTsUi::set_weather_art(size_t i, const uint8_t *data, uint16_t size) {
  auto &d = this->weather_art_[i];
  d.header.magic = LV_IMAGE_HEADER_MAGIC;
  d.header.cf = LV_COLOR_FORMAT_RGB565A8;
  d.header.w = d.header.h = size;
  d.header.stride = size * 2;
  d.data = data;
  d.data_size = size * size * 3;
}

void VistaTsUi::set_weather(const Weather &w) {
  this->weather_ = w;
  this->weather_known_ = true;
  this->weather_at_ = millis();
  this->dirty_();
}

void VistaTsUi::dump_config() {
  ESP_LOGCONFIG(TAG, "Vista touchscreen UI:");
  for (auto &p : this->partition_names_)
    ESP_LOGCONFIG(TAG, "  Partition %u: %s", p.first, p.second.c_str());
  ESP_LOGCONFIG(TAG, "  Arm modes: %s%s%s", (this->arm_modes_ & 1) ? "away " : "",
                (this->arm_modes_ & 2) ? "stay " : "", (this->arm_modes_ & 4) ? "night" : "");
#ifdef USE_VISTA_TS_WEATHER
  ESP_LOGCONFIG(TAG, "  Weather: from Open-Meteo.com");
#endif
}

// The panel sends something every few seconds, so this long with nothing means a wiring fault.
static const uint32_t START_SILENT_MS = 30000;
// With no new weather for this long, show none rather than old weather.
static const uint32_t WEATHER_MAX_AGE_MS = 3 * 3600000;

void VistaTsUi::loop() {
  if (this->backend_ == nullptr)
    return;
  this->save_loop_();
  const auto &m = this->backend_->model();
  uint32_t idle = lv_display_get_inactive_time(nullptr);
  uint32_t now = millis();
  if (this->started_at_ == 0)
    this->started_at_ = now;
  this->audio_loop_(m, now);
  // Back to the home partition's Security page after a while untouched, from any page (Tim, Dec 2026).
  const uint8_t home = this->partition_names_.front().first;
  if ((this->partition_ != home || this->page_ != Page::SECURITY) &&
      idle > this->settings_.return_home_minutes * 60000u && !this->entry_active_()) {
    this->select_partition_(home);
    this->go_(Page::SECURITY);
  }
  // The emergency sheet closes itself after 15 seconds untouched.
  if (this->emergency_open_ && idle > 15000)
    this->open_emergency_(false);
  // So does a code pad left open, after 30; the alarm's pad stays, and the entry delay has its own.
  if (idle > PAD_TIMEOUT_MS && !this->alarm_active_()) {
    this->close_overlay_pad_();
    if (this->pad_action_ != PadAction::NONE) {
      this->sec_pad_.begin("", true);  // wipes any digits typed
      this->zone_pad_.begin("", true);
      this->cancel_pad_();
    }
  }
  // The refused-code pop-up closes after 10 s, or at once for an alarm or an entry delay.
  if (this->refused_open_ && (now - this->refused_at_ > 10000 || this->alarm_active_() || this->entry_active_())) {
    this->refused_open_ = false;
    show(this->locked_.layer, false);
  }
  // Protected pages lock again 5 minutes after the code was accepted.
  if (this->unlocked_any_ && now - this->unlocked_at_ > 300000)
    this->unlocked_any_ = this->unlocked_master_ = false;
  // Panel connection: remember when it went quiet.
  if (m.panel_connected) {
    if (!this->ever_connected_ || this->lost_since_ != 0)
      this->dirty_();
    this->ever_connected_ = true;
    this->lost_since_ = 0;
  } else if (this->ever_connected_ && this->lost_since_ == 0) {
    this->lost_since_ = now;
    this->dirty_();
  } else if (!this->ever_connected_ && !this->start_silent_ && now - this->started_at_ > START_SILENT_MS) {
    this->start_silent_ = true;
    ESP_LOGW(TAG, "No data from the panel since start-up: check the yellow and ground wires");
    this->dirty_();
  }
  // An alarm or an entry delay ends cleaning at once.
  if (this->clean_until_ != 0 && (this->alarm_active_() || this->entry_active_())) {
    this->clean_until_ = 0;
    this->dirty_();
  }
  // Screensaver: after the chosen idle time, unless something needs attention.
  bool urgent = this->alarm_active_() || this->entry_active_() || this->emergency_open_ || this->opad_open_ ||
                this->clean_until_ != 0;
  for (auto &p : m.partitions)
    urgent |= p.state == PartitionState::EXIT_DELAY;
  if (!this->saver_on_ && !urgent && this->settings_.sleep_minutes != 0 &&
      idle > this->settings_.sleep_minutes * 60000u) {
    this->saver_on_ = true;
    this->saver_shift_at_ = now;
    if (this->settings_.idle_show == 1) {
      this->select_partition_(this->partition_names_.front().first);
      this->go_(Page::SECURITY);
    }
    this->dirty_();
  } else if (this->saver_on_ && urgent) {
    this->saver_on_ = false;
    this->dirty_();
  } else if (this->saver_on_ && this->settings_.idle_show == 1 && idle < 500) {
    this->saver_on_ = false;  // "Security page" idle mode has no layer to catch the wake-up touch
  } else if (this->saver_on_ && now - this->saver_shift_at_ > 60000) {
    this->saver_shift_at_ = now;
    this->saver_step_ = (this->saver_step_ + 1) % 6;  // drift a little so nothing stays put for hours
    this->dirty_();
  }
  this->backlight_loop_(urgent);
#ifdef USE_VISTA_TS_WEATHER
  Weather weather;
  if (this->weather_client_.take(weather))
    this->set_weather(weather);
#endif
  // millis() again: set_weather() may have run after `now` was read.
  if (this->weather_known_ && millis() - this->weather_at_ > WEATHER_MAX_AGE_MS) {
    this->weather_known_ = false;
    this->dirty_();
  }
#ifdef USE_OUTPUT
  // The status LED follows the home partition.
  const StatusLed led = status_led(m, this->partition_names_.front().first);
  if (!this->led_set_ || led != this->led_) {
    this->led_ = led;
    this->led_set_ = true;
    if (this->led_green_ != nullptr)
      this->led_green_->set_state(led.green);
    if (this->led_red_ != nullptr)
      this->led_red_->set_state(led.red);
  }
#endif
  // Clean screen countdown.
  if (this->clean_until_ != 0) {
    if (static_cast<int32_t>(now - this->clean_until_) >= 0) {
      this->clean_until_ = 0;
      this->dirty_();
    } else {
      set_text(this->clean_.count, std::to_string((this->clean_until_ - now + 999) / 1000));
      lv_obj_align(this->clean_.count, LV_ALIGN_CENTER, 0, -30);
    }
  }
  if (this->sound_until_ != 0 && static_cast<int32_t>(now - this->sound_until_) >= 0) {
    this->sound_until_ = 0;
    this->sound_playing_.clear();
    this->dirty_();
  }
  // A refused code: whichever pad sent it says so.
  if (m.code_refusals != this->seen_refusals_) {
    this->seen_refusals_ = m.code_refusals;
    this->show_refused_();
    this->dirty_();
  }
  if (m.arm_failures != this->seen_arm_failures_) {
    this->seen_arm_failures_ = m.arm_failures;
    this->show_arm_failed_();
    this->dirty_();
  }
  if (this->ha_ != nullptr &&
      (this->ha_->ha_version() != this->ha_version_seen_ || this->ha_->ha_connected() != this->ha_seen_up_)) {
    this->ha_version_seen_ = this->ha_->ha_version();
    this->ha_seen_up_ = this->ha_->ha_connected();
    this->dirty_();
  }
  this->scene_loop_();
  if (m.version != this->seen_version_ || this->dirty_flag_) {
    this->seen_version_ = m.version;
    this->dirty_flag_ = false;
    this->refresh_();
  }
}

// ======================================================================================
// Header
// ======================================================================================

void VistaTsUi::build_header_() {
  auto &h = this->hdr_;
  h.bar = this->box(this->root_, 0, 0, W, HEAD_H, C_BG);
  lv_obj_set_style_bg_opa(h.bar, LV_OPA_TRANSP, 0);
  h.line = this->box(this->root_, 0, HEAD_H - 1, W, 1, C_LINE);

  // Left: the alarm status chip (on non-Security pages) or the back button (Console).
  h.chip = this->box(h.bar, 20, 8, 240, 36, C_CARD, 18);
  h.chip_icon = this->icon(h.chip, FontRole::ICON20, C_GREEN_FG, I_SHIELD_CHECK);
  lv_obj_align(h.chip_icon, LV_ALIGN_LEFT_MID, 10, 0);
  h.chip_text = this->text(h.chip, FontRole::R14M, C_TEXT, "");
  lv_obj_align(h.chip_text, LV_ALIGN_LEFT_MID, 40, 0);
  this->on_click(h.chip, [this]() { this->go_(Page::SECURITY); });

  h.back = this->box(h.bar, 14, 8, 130, 36, C_BG, 18);
  lv_obj_set_style_bg_opa(h.back, LV_OPA_TRANSP, 0);
  lv_obj_t *bi = this->icon(h.back, FontRole::ICON26, C_SOFT, I_LEFT);
  lv_obj_align(bi, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_t *bt = this->text(h.back, FontRole::R16, C_SOFT, "Security");
  lv_obj_align(bt, LV_ALIGN_LEFT_MID, 28, 0);
  this->on_click(h.back, [this]() {
    if (this->page_ == Page::CAMERAS && this->cam_open_ >= 0) {
      this->cam_open_ = -1;
      this->dirty_();
      return;
    }
    this->go_(this->back_target_());
  });

  // Left, on the Security page: the weather now.
  h.weather_icon = this->icon(h.bar, FontRole::ICON26, C_SOFT, I_WEATHER);
  lv_obj_align(h.weather_icon, LV_ALIGN_LEFT_MID, 20, 0);
  h.weather_text = this->text(h.bar, FontRole::R18M, C_TEXT, "");
  lv_obj_align(h.weather_text, LV_ALIGN_LEFT_MID, 54, 0);

  // Centre: page title and the partition chip; positioned in refresh_header_().
  h.title = this->text(h.bar, FontRole::R18M, C_TEXT, "");
  h.part = this->box(h.bar, 0, 11, 160, 30, C_CARD, 15);
  lv_obj_set_style_border_width(h.part, 1, 0);
  lv_obj_set_style_border_color(h.part, lv_color_hex(0x3a3f4a), 0);
  h.part_text = this->text(h.part, FontRole::R14M, C_TEXT, "");
  lv_obj_align(h.part_text, LV_ALIGN_LEFT_MID, 12, 0);
  h.part_arrow = this->icon(h.part, FontRole::ICON20, C_TEXT, I_DOWN);
  this->on_click(h.part, [this]() {
    if (this->page_ == Page::CONSOLE)
      return;  // console keys follow the address's own partition (PLAN.md 2a)
    this->partition_menu_open_ = !this->partition_menu_open_;
    this->dirty_();
  });

  // Right: connection dots and the clock.
  h.clock = this->text(h.bar, FontRole::R18M, C_TEXT, "");
  h.ha_text = this->text(h.bar, FontRole::R16, C_SOFT, "HA");
  h.ha_dot = this->box(h.bar, 0, 0, 8, 8, C_GREEN, 4);
  h.panel_text = this->text(h.bar, FontRole::R16, C_SOFT, "Panel");
  h.panel_dot = this->box(h.bar, 0, 0, 8, 8, C_GREEN, 4);
}

void VistaTsUi::refresh_header_() {
  auto &h = this->hdr_;
  const auto &m = this->backend_->model();
  const Partition *p = this->active_partition_();
  bool alarm = this->alarm_active_();

  set_bg(h.bar, alarm ? A_HEAD : C_BG);
  lv_obj_set_style_bg_opa(h.bar, alarm ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
  set_bg(h.line, alarm ? A_LINE : C_LINE);

  // Status chip.
  Page pg = this->page_;
  bool back = pg == Page::CONSOLE || pg == Page::EVENTS || pg == Page::ALERTS || pg == Page::PARTITIONS ||
              pg == Page::SETTINGS || pg == Page::TOOLS || pg == Page::SCENES || pg == Page::CAMERAS;
  bool chip = !back && pg != Page::SECURITY;
  show(h.chip, chip);
  show(h.back, back);
  if (back) {
    Page target = this->back_target_();
    set_text(lv_obj_get_child(h.back, 1), pg == Page::ALERTS                            ? "Back"
                                          : pg == Page::CAMERAS && this->cam_open_ >= 0 ? "Cameras"
                                          : target == Page::MENU                        ? "Menu"
                                                                                        : "Security");
  }
  if (chip && p != nullptr) {
    uint32_t bg = 0x1b2a1e, fg = 0xa5d6a7, ic = I_SHIELD_CHECK;
    std::string t;
    size_t open = 0;
    for (auto *z : this->zones_in_partition_())
      open += z->state == ZoneState::OPEN;
    if (this->panel_lost_()) {
      bg = C_CTRL, fg = C_SOFT, ic = I_LINK_OFF, t = "Status unknown";
    } else
      switch (p->state) {
        case PartitionState::ALARM:
          bg = A_CARD, fg = C_RED_TITLE, ic = I_SHIELD_ALERT, t = "Alarm";
          break;
        case PartitionState::ENTRY_DELAY:
          bg = 0x3a2a14, fg = C_ORANGE_FG, ic = I_SHIELD_ALERT, t = "Disarm now";
          break;
        case PartitionState::ARMED:
          bg = 0x3a1a1a, fg = C_RED_FG, ic = I_SHIELD_LOCK, t = std::string("Armed ") + arm_mode_name(p->mode);
          break;
        case PartitionState::EXIT_DELAY:
          bg = 0x3a2a14, fg = C_ORANGE_FG, ic = I_SHIELD, t = std::string("Arming ") + arm_mode_name(p->mode);
          break;
        default:
          if (!p->ready) {
            bg = 0x3a2a14, fg = C_ORANGE_FG, ic = I_SHIELD_ALERT;
            t = "Not ready · " + std::to_string(open) + " open";
          } else {
            t = "Disarmed · Ready to arm";
          }
      }
    set_bg(h.chip, bg);
    set_fg(h.chip_icon, fg);
    set_icon(h.chip_icon, ic);
    set_fg(h.chip_text, fg);
    set_text(h.chip_text, t);
  }

  // Title and partition chip, centred together.
  const char *title = "Security";
  switch (this->page_) {
    case Page::ZONES:
      title = "Zones";
      break;
    case Page::CONSOLE:
      title = "Console";
      break;
    case Page::DEVICES:
      title = "Devices";
      break;
    case Page::FAVORITES:
      title = "Favorites";
      break;
    case Page::MENU:
      title = "Menu";
      break;
    case Page::EVENTS:
      title = "Events";
      break;
    case Page::ALERTS:
      title = "Alerts";
      break;
    case Page::PARTITIONS:
      title = "Partitions";
      break;
    case Page::SETTINGS:
      title = "Settings";
      break;
    case Page::TOOLS:
      title = "Tools";
      break;
    case Page::SCENES:
      title = "Scenes";
      break;
    case Page::CAMERAS:
      title = "Cameras";
      if (this->ha_ != nullptr && this->cam_open_ >= 0 &&
          this->cam_open_ < static_cast<int>(this->ha_->cameras().size()))
        title = this->ha_->cameras()[this->cam_open_].name.c_str();
      break;
    default:
      break;
  }
  bool entry = !alarm && this->entry_active_();
  set_text(h.title, alarm && this->page_ == Page::SECURITY ? "ALARM" : entry ? "Disarm now" : title);
  if (entry) {
    set_bg(h.bar, 0x3a2a10);
    lv_obj_set_style_bg_opa(h.bar, LV_OPA_COVER, 0);
    show(h.chip, false);
    show(h.back, false);
  }
  const bool weather = this->weather_known_ && pg == Page::SECURITY && !alarm && !entry;
  show(h.weather_icon, weather);
  show(h.weather_text, weather);
  if (weather) {
    set_icon(h.weather_icon, weather_icon(this->weather_.code_now, this->weather_.is_day));
    set_fg(h.weather_icon, weather_color(this->weather_.code_now, this->weather_.is_day));
    set_text(h.weather_text, std::to_string(this->weather_.now) + "°");
  }
  bool part_chip = entry || pg == Page::SECURITY || pg == Page::ZONES || pg == Page::CONSOLE || pg == Page::EVENTS ||
                   pg == Page::ALERTS;
  show(h.part, part_chip);
  bool multi = this->partition_names_.size() > 1 && this->page_ != Page::CONSOLE;
  show(h.part_arrow, multi);
  set_text(h.part_text,
           "Partition " + std::to_string(this->partition_) +
               (partition_name_(this->partition_).empty() ? "" : " · " + partition_name_(this->partition_)));
  lv_obj_update_layout(h.title);
  lv_obj_update_layout(h.part_text);
  int32_t tw = lv_obj_get_width(h.title);
  int32_t pw = lv_obj_get_width(h.part_text) + 24 + (multi ? 22 : 0);
  lv_obj_set_width(h.part, pw);
  lv_obj_align(h.part_arrow, LV_ALIGN_RIGHT_MID, -8, 0);
  int32_t total = tw + (part_chip ? 10 + pw : 0);
  int32_t x0 = (W - total) / 2;
  lv_obj_align(h.title, LV_ALIGN_LEFT_MID, x0, 0);
  lv_obj_set_x(h.part, x0 + tw + 10);

  // Right side.
  set_text(h.clock, this->clock_text_());
  lv_obj_align(h.clock, LV_ALIGN_RIGHT_MID, -20, 0);
  lv_obj_align_to(h.ha_text, h.clock, LV_ALIGN_OUT_LEFT_MID, -18, 0);
  lv_obj_align_to(h.ha_dot, h.ha_text, LV_ALIGN_OUT_LEFT_MID, -6, 0);
  lv_obj_align_to(h.panel_text, h.ha_dot, LV_ALIGN_OUT_LEFT_MID, -18, 0);
  lv_obj_align_to(h.panel_dot, h.panel_text, LV_ALIGN_OUT_LEFT_MID, -6, 0);
  set_text(h.panel_text, m.demo ? "Demo" : "Panel");
  set_fg(h.panel_text, m.demo ? C_ORANGE_FG : C_SOFT);
  lv_obj_align_to(h.panel_dot, h.panel_text, LV_ALIGN_OUT_LEFT_MID, -6, 0);
  set_bg(h.panel_dot, m.demo ? C_ORANGE : (m.panel_connected ? C_GREEN : C_RED));
  set_bg(h.ha_dot, this->ha_up_() ? C_GREEN : C_DIM);
}

// ======================================================================================
// Footer
// ======================================================================================

void VistaTsUi::build_footer_() {
  auto &f = this->ftr_;
  f.bar = this->box(this->root_, 0, H - FOOT_H, W, FOOT_H, C_FOOT);
  f.line = this->box(this->root_, 0, H - FOOT_H, W, 1, C_LINE);

  // One Emergency button. It only opens the sheet; nothing sounds from here.
  f.emergency = this->box(f.bar, 16, 8, 148, 44, 0x2a1717, 22);
  lv_obj_set_style_border_width(f.emergency, 1, 0);
  lv_obj_set_style_border_color(f.emergency, lv_color_hex(0x5c2b2b), 0);
  lv_obj_set_style_bg_color(f.emergency, lv_color_hex(0x5c2b2b), LV_STATE_PRESSED);
  lv_obj_align(this->icon(f.emergency, FontRole::ICON20, C_RED_FG, I_ALERT), LV_ALIGN_LEFT_MID, 14, 0);
  lv_obj_align(this->text(f.emergency, FontRole::R14M, C_RED_FG, "Emergency"), LV_ALIGN_LEFT_MID, 44, 0);
  this->on_click(f.emergency, [this]() { this->open_emergency_(!this->emergency_open_); });

  static const char *TAB_NAMES[5] = {"Security", "Favorites", "Devices", "Zones", "Menu"};
  static const uint32_t TAB_ICONS[5] = {I_SHIELD, I_STAR, I_DASH, I_ZONES, I_MENU};
  static const Page TAB_PAGES[5] = {Page::SECURITY, Page::FAVORITES, Page::DEVICES, Page::ZONES, Page::MENU};
  int32_t x0 = (W - (5 * 88 + 4 * 4)) / 2;
  for (int i = 0; i < 5; i++) {
    lv_obj_t *t = this->box(f.bar, x0 + i * 92, 6, 88, 48, C_FOOT, 12);
    lv_obj_t *ic = this->icon(t, FontRole::ICON20, C_TAB, TAB_ICONS[i]);
    lv_obj_align(ic, LV_ALIGN_TOP_MID, 0, 5);
    lv_obj_t *lb = this->text(t, FontRole::R12M, C_TAB, TAB_NAMES[i]);
    lv_obj_align(lb, LV_ALIGN_BOTTOM_MID, 0, -5);
    Page page = TAB_PAGES[i];
    this->on_click(t, [this, page]() { this->go_(page); });
    f.tabs[i] = t;
  }
  // The trouble count opens Alerts.
  lv_obj_t *ab = this->box(f.bar, W - 16 - 170, 10, 170, 40, C_FOOT, 20);
  f.alerts = this->text(ab, FontRole::R14M, C_MUTED, "");
  f.battery = this->icon(ab, FontRole::ICON20, C_ORANGE_FG, I_BATTERY_EMPTY);
  show(f.battery, false);
  this->on_click(ab, [this]() { this->go_(Page::ALERTS); });
}

void VistaTsUi::refresh_footer_() {
  auto &f = this->ftr_;
  bool alarm = this->alarm_active_();
  set_bg(f.bar, alarm ? A_FOOT : C_FOOT);
  set_bg(f.line, alarm ? A_LINE : C_LINE);
  // The panic keys need the bus, so the button goes while the panel is silent.
  show(f.emergency, !alarm && !this->panel_lost_());
  static const Page TAB_PAGES[5] = {Page::SECURITY, Page::FAVORITES, Page::DEVICES, Page::ZONES, Page::MENU};
  Page pg = this->page_;
  bool under_menu =
      pg == Page::PARTITIONS || pg == Page::SETTINGS || pg == Page::TOOLS || pg == Page::SCENES || pg == Page::CAMERAS;
  bool under_security = pg == Page::CONSOLE || pg == Page::EVENTS;
  for (int i = 0; i < 5; i++) {
    bool on = TAB_PAGES[i] == pg || (under_security && i == 0) || (under_menu && i == 4);
    set_bg(f.tabs[i], on ? (alarm ? A_CARD : C_SEL_BG) : (alarm ? A_FOOT : C_FOOT));
    uint32_t fg = on ? (alarm ? C_RED_TITLE : C_SEL_FG) : C_TAB;
    for (uint32_t c = 0; c < lv_obj_get_child_count(f.tabs[i]); c++)
      set_fg(lv_obj_get_child(f.tabs[i], c), fg);
  }
  const auto &m = this->backend_->model();
  const size_t troubles = trouble_count(m, this->partition_);
  set_text(f.alerts,
           troubles == 0 ? "No alerts" : std::to_string(troubles) + (troubles == 1 ? " trouble" : " troubles"));
  set_fg(f.alerts, troubles == 0 ? C_MUTED : C_ORANGE_FG);
  lv_obj_t *ab = lv_obj_get_parent(f.alerts);
  set_bg(ab, pg == Page::ALERTS ? 0x403c2d : (alarm ? A_FOOT : C_FOOT));
  // The panel's own battery gets an icon before the count, the pair centered together.
  show(f.battery, m.low_battery);
  if (m.low_battery) {
    lv_obj_align(f.alerts, LV_ALIGN_CENTER, 13, 0);
    lv_obj_align_to(f.battery, f.alerts, LV_ALIGN_OUT_LEFT_MID, -6, 0);
  } else {
    center_in(f.alerts);
  }
}

// ======================================================================================
// Security page
// ======================================================================================

void VistaTsUi::build_security_() {
  auto &s = this->sec_;
  s.page = this->box(this->root_, 0, 0, W, H, C_BG);
  lv_obj_set_style_bg_opa(s.page, LV_OPA_TRANSP, 0);

  // Left card: status.
  s.card = this->box(s.page, PAD_X, TOP, COL_W, BODY_H, C_CARD, 16);
  s.badge = this->box(s.card, 24, 24, 96, 96, 0x293b32, 48);
  s.badge_icon = this->icon(s.badge, FontRole::ICON52, C_GREEN_FG, I_SHIELD_CHECK);
  center_in(s.badge_icon);
  s.title = this->text(s.card, FontRole::R34M, C_TEXT, "");
  lv_obj_set_pos(s.title, 140, 34);
  s.sub = this->text(s.card, FontRole::R16, C_SOFT, "");
  lv_obj_set_pos(s.sub, 140, 82);
  lv_obj_set_size(s.sub, COL_W - 140 - 20, lv_font_get_line_height(this->font(FontRole::R16)));
  lv_label_set_long_mode(s.sub, LV_LABEL_LONG_MODE_DOTS);
  s.top_line = this->box(s.card, 24, 140, COL_W - 48, 1, C_LINE);
  for (int i = 0; i < 4; i++) {
    lv_obj_t *row = this->box(s.card, 24, 141 + i * 53, COL_W - 48, 52, C_CARD);
    s.rows[i] = row;
    s.row_dot[i] = this->box(row, 0, 21, 10, 10, C_GREEN, 5);
    s.row_label[i] = this->text(row, FontRole::R16, C_TEXT, "");
    lv_obj_align(s.row_label[i], LV_ALIGN_LEFT_MID, 22, 0);
    s.row_value[i] = this->text(row, FontRole::R16M, C_MUTED, "");
    lv_obj_align(s.row_value[i], LV_ALIGN_RIGHT_MID, 0, 0);
    s.row_line[i] = this->box(s.card, 24, 141 + i * 53 + 52, COL_W - 48, 1, C_LINE);
  }

  // Right: "not ready" bar.
  s.not_ready = this->box(s.page, RIGHT_X, TOP, COL_W, 64, 0x2e271e, 16);
  lv_obj_t *nt = this->text(s.not_ready, FontRole::R16, C_ORANGE_FG, "Zones are open. Close them or bypass to arm.");
  lv_obj_align(nt, LV_ALIGN_LEFT_MID, 16, 0);
  lv_obj_set_width(nt, COL_W - 16 - 160);
  lv_label_set_long_mode(nt, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_t *nb = this->box(s.not_ready, COL_W - 12 - 140, 12, 140, 40, C_ORANGE, 12);
  center_in(this->text(nb, FontRole::R14M, 0x1a1205, "Bypass & arm"));
  this->on_click(nb, [this]() { this->start_pad_(PadAction::BYPASS_OPEN); });

  // Right: arm mode tiles, one per enabled mode.
  s.modes = this->box(s.page, RIGHT_X, TOP, COL_W, 236, C_BG);
  lv_obj_set_style_bg_opa(s.modes, LV_OPA_TRANSP, 0);
  static const uint32_t MODE_ICONS[3] = {I_EXIT, I_HOME, I_NIGHT};
  static const char *MODE_NOTES[3] = {"Everyone is leaving", "Doors and windows only", "Stay plus chosen motions"};
  int n = __builtin_popcount(this->arm_modes_ & 0b111);
  if (n == 0)
    n = 1;
  int32_t tw = (COL_W - (n - 1) * GAP) / n;
  int idx = 0;
  for (int m = 0; m < 3; m++) {
    if (!(this->arm_modes_ & (1 << m)))
      continue;
    lv_obj_t *t = this->box(s.modes, idx * (tw + GAP), 0, tw, 236, C_CARD, 16);
    lv_obj_set_style_bg_color(t, lv_color_hex(0x262a33), LV_STATE_PRESSED);
    lv_obj_t *b = this->box(t, 20, 20, 52, 52, 0x3e272d, 26);
    center_in(this->icon(b, FontRole::ICON26, C_RED_FG, MODE_ICONS[m]));
    lv_obj_t *title =
        this->text(t, FontRole::R22M, C_TEXT, std::string("Arm ") + arm_mode_name(static_cast<ArmMode>(m)));
    lv_obj_set_pos(title, 20, 160);
    lv_obj_t *note = this->text(t, FontRole::R14, C_MUTED, MODE_NOTES[m]);
    lv_obj_set_pos(note, 20, 192);
    lv_obj_set_width(note, tw - 40);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    ArmMode mode = static_cast<ArmMode>(m);
    this->on_click(t, [this, mode]() {
      const Partition *p = this->active_partition_();
      if (p == nullptr || !p->ready)
        return;
      if (this->settings_.arm_without_code) {
        this->backend_->arm(this->partition_, mode, this->settings_.instant_default, nullptr);
        return;
      }
      this->pad_mode_ = mode;
      this->start_pad_(PadAction::ARM);
    });
    s.mode_tiles.push_back(t);
    idx++;
  }

  // Right: shortcut tiles along the bottom.
  s.shortcuts = this->box(s.page, RIGHT_X, TOP + BODY_H - 72, COL_W, 72, C_BG);
  lv_obj_set_style_bg_opa(s.shortcuts, LV_OPA_TRANSP, 0);
  static const char *SC_NAMES[3] = {"Zones", "Events", "Console"};
  static const char *SC_NOTES[3] = {"All zones", "Newest first", "Keypad view"};
  static const uint32_t SC_ICONS[3] = {I_ZONES, I_LIST, I_KEYBOARD};
  int32_t sw = (COL_W - 2 * GAP) / 3;
  for (int i = 0; i < 3; i++) {
    lv_obj_t *t = this->box(s.shortcuts, i * (sw + GAP), 0, sw, 72, C_CARD, 16);
    lv_obj_set_style_bg_color(t, lv_color_hex(0x262a33), LV_STATE_PRESSED);
    lv_obj_t *b = this->box(t, 14, 16, 40, 40, 0x1e2a38, 20);
    center_in(this->icon(b, FontRole::ICON20, C_BLUE, SC_ICONS[i]));
    lv_obj_set_pos(this->text(t, FontRole::R16M, C_TEXT, SC_NAMES[i]), 66, 16);
    lv_obj_set_pos(this->text(t, FontRole::R12, C_MUTED, SC_NOTES[i]), 66, 40);
    if (i == 0)
      this->on_click(t, [this]() { this->go_(Page::ZONES); });
    else if (i == 1)
      this->on_click(t, [this]() { this->open_protected_(Page::EVENTS); });
    else if (i == 2)
      this->on_click(t, [this]() { this->go_(Page::CONSOLE); });
  }

  // Right: code pad card.
  s.pad_card = this->box(s.page, RIGHT_X, TOP, COL_W, BODY_H, C_CARD, 16);
  this->sec_pad_.build(this, s.pad_card, COL_W, 18, 56);
  this->sec_pad_.on_complete = [this](const char *code) { this->finish_pad_(code); };
  this->sec_pad_.on_cancel = [this]() { this->cancel_pad_(); };
  lv_obj_t *row = this->sec_pad_.instant_row();
  lv_obj_t *il = this->text(row, FontRole::R14M, C_TEXT, "Instant");
  lv_obj_set_pos(il, 0, 2);
  s.instant_note = this->text(row, FontRole::R12, C_MUTED, "");
  lv_obj_set_pos(s.instant_note, 0, 22);
  s.instant_switch = this->box(row, 304 - 48, 6, 48, 28, 0x3a3f4a, 14);
  s.instant_knob = this->box(s.instant_switch, 3, 3, 22, 22, 0xffffff, 11);
  this->on_click(s.instant_switch, [this]() {
    this->pad_instant_ = !this->pad_instant_;
    this->dirty_();
  });

  // Right: exit delay countdown.
  s.exit_card = this->box(s.page, RIGHT_X, TOP, COL_W, BODY_H, C_CARD, 16);
  s.exit_title = this->text(s.exit_card, FontRole::R16, C_ORANGE_FG, "");
  lv_obj_align(s.exit_title, LV_ALIGN_TOP_MID, 0, 70);
  s.exit_digits = this->text(s.exit_card, FontRole::DIGITS, C_TEXT, "");
  lv_obj_align(s.exit_digits, LV_ALIGN_TOP_MID, 0, 100);
  lv_obj_t *el = this->text(s.exit_card, FontRole::R16, C_MUTED, "seconds to leave");
  lv_obj_align(el, LV_ALIGN_TOP_MID, 0, 250);
  lv_obj_t *eb = this->box(s.exit_card, (COL_W - 240) / 2, 300, 240, 52, C_CTRL, 14);
  lv_obj_set_style_bg_color(eb, lv_color_hex(0x3a3f4a), LV_STATE_PRESSED);
  center_in(this->text(eb, FontRole::R18M, C_TEXT, "Cancel arming"));
  this->on_click(eb, [this]() { this->start_pad_(PadAction::CANCEL_ARMING); });

  // Right: disarm tile (armed).
  s.disarm_tile = this->box(s.page, RIGHT_X, TOP, COL_W, 168, 0x1d2b23, 16);
  lv_obj_set_style_bg_color(s.disarm_tile, lv_color_hex(0x24372b), LV_STATE_PRESSED);
  lv_obj_t *db = this->box(s.disarm_tile, 20, 48, 72, 72, 0x2d4b33, 36);
  center_in(this->icon(db, FontRole::ICON40, C_GREEN_FG, I_UNLOCK));
  lv_obj_set_pos(this->text(s.disarm_tile, FontRole::R26M, C_TEXT, "Disarm"), 112, 52);
  lv_obj_set_pos(this->text(s.disarm_tile, FontRole::R14, 0xa5d6a7, "Enter your code to turn the system off"), 112, 90);
  this->on_click(s.disarm_tile, [this]() { this->start_pad_(PadAction::DISARM); });
  // Fire alarm sounding: Silence, no code, in the middle of the screen over both cards, as on the
  // 6270; only while it is needed.
  constexpr int32_t SIL_W = 360, SIL_H = 64;
  s.silence = this->box(s.page, (W - SIL_W) / 2, TOP + BODY_H - 24 - SIL_H, SIL_W, SIL_H, 0xd32f2f, 32);
  lv_obj_set_style_border_width(s.silence, 2, 0);
  lv_obj_set_style_border_color(s.silence, lv_color_hex(0xff8a80), 0);
  lv_obj_set_style_bg_color(s.silence, lv_color_hex(0x9a1b1b), LV_STATE_PRESSED);
  {
    lv_obj_t *ic = this->icon(s.silence, FontRole::ICON26, C_TEXT, I_VOLUME_OFF);
    lv_obj_align(ic, LV_ALIGN_CENTER, -52, 0);
    lv_obj_t *lb = this->text(s.silence, FontRole::R22M, C_TEXT, "Silence");
    lv_obj_align(lb, LV_ALIGN_CENTER, 18, 0);
  }
  this->on_click(s.silence, [this]() {
    this->backend_->silence_fire(this->partition_);
    this->dirty_();
  });
  show(s.silence, false);
}

void VistaTsUi::refresh_security_() {
  auto &s = this->sec_;
  const Partition *p = this->active_partition_();
  if (p == nullptr)
    return;
  bool alarm = p->state == PartitionState::ALARM;
  std::vector<const Zone *> zones = this->zones_in_partition_();
  std::vector<const Zone *> open, bypassed, trouble;
  for (auto *z : zones) {
    if (z->state == ZoneState::OPEN)
      open.push_back(z);
    else if (z->state == ZoneState::BYPASSED)
      bypassed.push_back(z);
    else if (z->state == ZoneState::TROUBLE)
      trouble.push_back(z);
  }
  auto zone_name = [&](uint16_t n) -> std::string {
    const Zone *z = this->backend_->model().zone(n);
    return z != nullptr ? z->name : "Zone " + std::to_string(n);
  };

  // Page colours.
  set_bg(this->root_, alarm ? A_PAGE : C_BG);
  set_bg(s.card, alarm ? A_CARD : C_CARD);
  set_bg(s.pad_card, alarm ? A_CARD : C_CARD);
  set_bg(s.top_line, alarm ? A_LINE : C_LINE);
  this->sec_pad_.set_colors(alarm ? A_KEY : C_CTRL);

  // Status.
  uint32_t badge = 0x293b32, ic_color = C_GREEN_FG, title_color = C_TEXT, ic = I_SHIELD_CHECK;
  std::string title, sub;
  switch (p->state) {
    case PartitionState::ALARM:
      badge = 0x6e3232, ic_color = 0xffffff, title_color = 0xffffff, ic = I_SHIELD_ALERT;
      title = p->alarm_text.empty() ? "Alarm" : p->alarm_text;
      sub = p->alarm_zone ? zone_name(p->alarm_zone) + " · zone " + std::to_string(p->alarm_zone) : "";
      if (p->silenced)
        sub = sub.empty() ? "Silenced" : "Silenced · " + sub;
      break;
    case PartitionState::EXIT_DELAY:
      badge = 0x453a2d, ic_color = C_ORANGE, ic = I_SHIELD;
      title = std::string("Arming ") + arm_mode_name(p->mode);
      sub = "Exit now · " + std::to_string(p->exit_remaining) + " s left";
      break;
    case PartitionState::ARMED:
      badge = 0x4a2a2f, ic_color = C_RED_FG, title_color = C_RED_TITLE, ic = I_SHIELD_LOCK;
      title = std::string("Armed ") + arm_mode_name(p->mode);
      sub = p->instant ? "Instant · no entry delay" : "Entry delay on";
      break;
    default:
      if (!p->ready) {
        badge = 0x453a2d, ic_color = C_ORANGE, title_color = C_ORANGE_FG, ic = I_SHIELD_ALERT;
        title = "Not ready";
        sub = open.empty() ? "Check zones" : open.front()->name + " open";
      } else {
        title = "Disarmed";
        sub = bypassed.empty() ? "Ready to arm"
                               : "Ready · " + std::to_string(bypassed.size()) +
                                     (bypassed.size() == 1 ? " zone bypassed" : " zones bypassed");
      }
  }
  set_bg(s.badge, badge);
  set_fg(s.badge_icon, ic_color);
  set_icon(s.badge_icon, ic);
  set_fg(s.title, title_color);
  set_text(s.title, title);
  set_text(s.sub, sub);

  // Rows: alarm memory first, then what needs attention, else a summary.
  struct Row {
    std::string label, value;
    uint32_t dot, color;
  };
  std::vector<Row> rows;
  size_t panel_end = 0;  // one past the last panel trouble's row; 0 when there is none
  show(s.silence, alarm && p->alarm_kind == AlarmKind::FIRE && !p->silenced);
  if (alarm) {
    const bool fire = p->alarm_kind == AlarmKind::FIRE, co = p->alarm_kind == AlarmKind::CO;
    rows.push_back({p->alarm_zone ? zone_name(p->alarm_zone) : "Alarm",
                    fire ? "Fire"
                    : co ? "Carbon monoxide"
                         : "Alarm",
                    C_RED, C_RED_TITLE});
    if (p->silenced)
      rows.push_back({"Sounders", "Silenced", C_AMBER, C_AMBER});
    else
      rows.push_back({"Siren", "Sounding", C_RED, C_RED_TITLE});
    // What to do, in the order that matters. Silencing doesn't make a fire or CO safe.
    if (co)
      rows.push_back({"Everyone out to fresh air", "Then call 911", C_RED, C_RED_TITLE});
    else if (fire && !p->silenced)
      rows.push_back({"Get everyone out", "Then call 911", C_RED, C_RED_TITLE});
    if ((fire || co) && p->silenced)
      rows.push_back({"When the air is clear", "Code to clear", C_AMBER, C_SOFT});
  } else {
    if (p->memory_zone)
      rows.push_back({"Alarm memory", zone_name(p->memory_zone), C_RED, C_RED_TITLE});
    // The panel's own troubles, as counted in the footer and explained in Alerts.
    const auto &m = this->backend_->model();
    std::vector<Row> panel;
    if (!m.ac_power)
      panel.push_back({"AC power", "Lost", C_ORANGE, C_ORANGE_FG});
    if (m.comm_failure)
      panel.push_back({"Central station", "Not reached", C_ORANGE, C_ORANGE_FG});
    if (m.low_battery)
      panel.push_back({"Panel battery", "Low", C_ORANGE, C_ORANGE_FG});
    const bool zones_quiet = open.empty() && bypassed.empty() && trouble.empty();
    if (zones_quiet) {
      rows.push_back({"All " + std::to_string(zones.size()) + " zones", "Closed", C_GREEN, C_MUTED});
      if (rows.size() + panel.size() < 4)
        rows.push_back({"Bypassed", "None", C_DIM, C_MUTED});
    }
    rows.insert(rows.end(), panel.begin(), panel.end());
    if (!panel.empty())
      panel_end = rows.size();
    for (auto *z : open)
      rows.push_back({z->name, "Open", C_ORANGE, C_ORANGE_FG});
    for (auto *z : bypassed)
      rows.push_back({z->name, "Bypassed", 0xb39ddb, 0xd1c4e9});
    for (auto *z : trouble)
      rows.push_back({z->name, z->trouble.empty() ? "Trouble" : z->trouble, 0xffd54f, 0xffe082});
    size_t closed = zones.size() - open.size() - bypassed.size() - trouble.size();
    if (zones_quiet) {
      if (panel.empty())
        rows.push_back({"Troubles", "None", C_DIM, C_MUTED});
    } else if (closed > 0) {
      rows.push_back({"Other " + std::to_string(closed) + " zones", "Closed", C_GREEN, C_MUTED});
    }
  }
  if (rows.size() > 4) {
    size_t extra = rows.size() - 3;
    rows.resize(3);
    rows.push_back({"And " + std::to_string(extra) + " more", panel_end > 3 ? "See Alerts" : "See Zones", C_DIM, C_MUTED});
  }
  for (size_t i = 0; i < 4; i++) {
    bool on = i < rows.size();
    show(s.rows[i], on);
    show(s.row_line[i], on);
    if (!on)
      continue;
    set_bg(s.rows[i], alarm ? A_CARD : C_CARD);
    set_bg(s.row_line[i], alarm ? A_LINE : C_LINE);
    set_bg(s.row_dot[i], rows[i].dot);
    set_text(s.row_label[i], rows[i].label);
    set_text(s.row_value[i], rows[i].value);
    set_fg(s.row_value[i], rows[i].color);
    lv_obj_align(s.row_value[i], LV_ALIGN_RIGHT_MID, 0, 0);
  }

  // Right side: exactly one of pad / exit countdown / armed / arm tiles.
  bool pad = alarm || (this->pad_action_ != PadAction::NONE && this->pad_action_ != PadAction::BYPASS_SELECTED);
  bool exit = !pad && p->state == PartitionState::EXIT_DELAY;
  bool armed = !pad && p->state == PartitionState::ARMED;
  bool home = !pad && p->state == PartitionState::DISARMED;
  show(s.pad_card, pad);
  show(s.exit_card, exit);
  show(s.disarm_tile, armed);
  show(s.not_ready, home && !p->ready);
  show(s.modes, home);
  show(s.shortcuts, home || armed);
  lv_obj_set_y(s.modes, (home && !p->ready) ? TOP + 64 + GAP : TOP);
  for (auto *t : s.mode_tiles)
    lv_obj_set_style_opa(t, p->ready ? LV_OPA_COVER : LV_OPA_40, 0);

  if (exit) {
    set_text(s.exit_title, std::string("Exit delay · Arming ") + arm_mode_name(p->mode));
    set_text(s.exit_digits, std::to_string(p->exit_remaining));
  }
  if (pad) {
    if (alarm && (this->pad_action_ != PadAction::SILENCE || p->silenced != this->silenced_seen_)) {
      this->pad_action_ = PadAction::SILENCE;
      this->silenced_seen_ = p->silenced;
      this->sec_pad_.begin(this->silence_title_(*p), false);
    }
    bool instant =
        this->pad_action_ == PadAction::ARM && (this->instant_modes_ & (1 << static_cast<int>(this->pad_mode_)));
    show(this->sec_pad_.instant_row(), instant);
    this->sec_pad_.set_keys_top(instant ? 18 + 62 + 48 : 18 + 62);
    set_bg(s.instant_switch, this->pad_instant_ ? 0x039be5 : 0x3a3f4a);
    lv_obj_set_x(s.instant_knob, this->pad_instant_ ? 48 - 25 : 3);
    set_text(s.instant_note, this->pad_instant_ ? "No entry delay this time" : "Doors give time to disarm");
  }
}

// ======================================================================================
// Code pad flow
// ======================================================================================

void VistaTsUi::start_pad_(PadAction action) {
  this->pad_action_ = action;
  if (action == PadAction::ARM)
    this->pad_instant_ = this->settings_.instant_default;  // never carried over from the last arm
  std::string title;
  size_t n = 0;
  switch (action) {
    case PadAction::ARM:
      title = std::string("Enter code to arm ") + arm_mode_name(this->pad_mode_);
      break;
    case PadAction::DISARM:
      title = "Enter code to disarm";
      break;
    case PadAction::CANCEL_ARMING:
      title = "Enter code to cancel arming";
      break;
    case PadAction::BYPASS_OPEN:
      for (auto *z : this->zones_in_partition_())
        n += z->state == ZoneState::OPEN && z->bypassable();
      title = "Enter code to bypass " + std::to_string(n) + (n == 1 ? " zone" : " zones");
      break;
    case PadAction::BYPASS_SELECTED:
      n = this->selected_.size();
      title = "Enter code to bypass " + std::to_string(n) + (n == 1 ? " zone" : " zones");
      this->zone_pad_.begin(title, true);
      this->dirty_();
      return;
    case PadAction::SILENCE: {
      const Partition *p = this->active_partition_();
      title = p != nullptr ? this->silence_title_(*p) : "Enter code to silence";
      break;
    }
    default:
      return;
  }
  this->sec_pad_.begin(title, action != PadAction::SILENCE);
  this->dirty_();
}

void VistaTsUi::finish_pad_(const char *code) {
  uint8_t part = this->partition_;
  PadAction action = this->pad_action_;
  this->pad_action_ = PadAction::NONE;
  switch (action) {
    case PadAction::ARM:
      this->backend_->arm(part, this->pad_mode_, this->pad_instant_, code);
      break;
    case PadAction::DISARM:
    case PadAction::CANCEL_ARMING:
    case PadAction::SILENCE:
      this->backend_->disarm(part, code);
      break;
    case PadAction::BYPASS_OPEN: {
      std::vector<uint16_t> zones;
      for (auto *z : this->zones_in_partition_())
        if (z->state == ZoneState::OPEN && z->bypassable())
          zones.push_back(z->number);
      this->backend_->bypass(part, zones, code);
      break;
    }
    case PadAction::BYPASS_SELECTED: {
      std::vector<uint16_t> zones(this->selected_.begin(), this->selected_.end());
      this->backend_->bypass(part, zones, code);
      this->selected_.clear();
      break;
    }
    default:
      break;
  }
  this->pad_instant_ = false;
  this->dirty_();
}

// The panel refused a code: a pop-up says so, and the action has to be started again. The alarm and
// entry-delay pads stay up and say it themselves, and a scene and the Settings
// pad have their own message.
void VistaTsUi::show_refused_() {
  if (this->alarm_active_()) {
    this->sec_pad_.set_title("Code not accepted. Try again");
    return;
  }
  this->show_notice_("Code not accepted", "Nothing was changed. To try again, start over and enter your code.");
}

void VistaTsUi::show_arm_failed_() {
  if (!this->alarm_active_())
    this->show_notice_("The panel didn't arm", "It didn't say why. Check the zones and your code, then try again.");
}

void VistaTsUi::show_notice_(const std::string &title, const std::string &body) {
  if (this->entry_active_() || !this->scene_pending_.empty() || this->opad_open_)
    return;
  set_text(this->locked_.title, title);
  set_text(this->locked_.body, body);
  this->refused_open_ = true;
  this->refused_at_ = millis();
  show(this->locked_.layer, true);
  lv_obj_move_foreground(this->locked_.layer);
}

void VistaTsUi::cancel_pad_() {
  this->pad_action_ = PadAction::NONE;
  this->pad_instant_ = false;
  this->dirty_();
}

// ======================================================================================
// Zones page
// ======================================================================================

void VistaTsUi::build_zones_() {
  auto &z = this->zon_;
  z.page = this->box(this->root_, 0, 0, W, H, C_BG);
  lv_obj_set_style_bg_opa(z.page, LV_OPA_TRANSP, 0);

  for (int i = 0; i < ZONE_CHIPS; i++) {
    lv_obj_t *c = this->box(z.page, 0, TOP, 80, 36, C_BG, 18);
    lv_obj_set_style_border_width(c, 1, 0);
    this->text(c, FontRole::R14M, C_SOFT, ZONE_CHIP_NAMES[i]);
    uint8_t filter = i;
    this->on_click(c, [this, filter]() {
      this->zone_filter_ = filter;
      this->dirty_();
    });
    z.chips[i] = c;
  }
  z.select_open = this->box(z.page, 0, TOP, 150, 36, 0x3a2a14, 18);
  center_in(this->text(z.select_open, FontRole::R14M, C_ORANGE_FG, "Select all open"));
  this->on_click(z.select_open, [this]() {
    for (auto *zn : this->zones_in_partition_())
      if (zn->state == ZoneState::OPEN && zn->bypassable())
        this->selected_.insert(zn->number);
    this->dirty_();
  });

  z.armed_note = this->box(z.page, PAD_X, TOP + 48, W - 2 * PAD_X, 40, C_CARD, 12);
  lv_obj_align(this->text(z.armed_note, FontRole::R14, C_SOFT,
                          "The system is armed. Zones can be bypassed only while it is disarmed."),
               LV_ALIGN_LEFT_MID, 14, 0);

  z.scroll = this->box(z.page, PAD_X, TOP + 48, W - 2 * PAD_X, BODY_H - 48, C_BG);
  lv_obj_set_style_bg_opa(z.scroll, LV_OPA_TRANSP, 0);
  lv_obj_set_scrollable(z.scroll, true);
  lv_obj_set_clickable(z.scroll, true);
  lv_obj_set_scroll_dir(z.scroll, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(z.scroll, LV_SCROLLBAR_MODE_ACTIVE);

  z.bar = this->box(z.page, PAD_X, TOP + BODY_H - 60, W - 2 * PAD_X, 60, C_SEL_BG, 16);
  z.bar_text = this->text(z.bar, FontRole::R16M, 0xe1f5fe, "");
  lv_obj_align(z.bar_text, LV_ALIGN_LEFT_MID, 20, 0);
  lv_obj_t *bypass = this->box(z.bar, W - 2 * PAD_X - 12 - 110, 10, 110, 40, 0x4fc3f7, 12);
  center_in(this->text(bypass, FontRole::R16M, 0x04263a, "Bypass"));
  this->on_click(bypass, [this]() { this->start_pad_(PadAction::BYPASS_SELECTED); });
  lv_obj_t *clear = this->box(z.bar, W - 2 * PAD_X - 12 - 110 - 12 - 90, 10, 90, 40, C_SEL_BG, 12);
  lv_obj_set_style_border_width(clear, 1, 0);
  lv_obj_set_style_border_color(clear, lv_color_hex(0x4f8fb0), 0);
  center_in(this->text(clear, FontRole::R14, 0xe1f5fe, "Clear"));
  this->on_click(clear, [this]() {
    this->selected_.clear();
    this->dirty_();
  });

  // Code pad over the page.
  z.overlay = this->box(z.page, 0, HEAD_H, W, H - HEAD_H - FOOT_H, 0x050608);
  lv_obj_set_style_bg_opa(z.overlay, LV_OPA_70, 0);
  lv_obj_set_clickable(z.overlay, true);  // swallow taps behind the pad
  lv_obj_t *card = this->box(z.overlay, (W - 360) / 2, 14, 360, H - HEAD_H - FOOT_H - 28, C_CARD, 20);
  this->zone_pad_.build(this, card, 360, 16, 52);
  show(this->zone_pad_.instant_row(), false);
  this->zone_pad_.on_complete = [this](const char *code) { this->finish_pad_(code); };
  this->zone_pad_.on_cancel = [this]() { this->cancel_pad_(); };
}

void VistaTsUi::refresh_zones_() {
  auto &z = this->zon_;
  const Partition *p = this->active_partition_();
  bool armed = p != nullptr && p->state != PartitionState::DISARMED;
  bool individual = this->backend_->can_bypass_individually();
  std::vector<const Zone *> zones = this->zones_in_partition_();

  size_t n_open = 0, n_byp = 0, n_tr = 0, n_24 = 0;
  for (auto *zn : zones) {
    n_open += zn->state == ZoneState::OPEN;
    n_byp += zn->state == ZoneState::BYPASSED;
    n_tr += zn->state == ZoneState::TROUBLE;
    n_24 += zn->twenty_four_hour();
  }
  size_t counts[ZONE_CHIPS] = {0, n_open, n_byp, n_tr, 0, n_24};
  int32_t x = PAD_X;
  for (int i = 0; i < ZONE_CHIPS; i++) {
    lv_obj_t *c = z.chips[i];
    lv_obj_t *l = lv_obj_get_child(c, 0);
    bool on = this->zone_filter_ == i;
    // 24-hour only on panels that have such zones (known once the zone table is read).
    const bool shown = i != 5 || n_24 > 0 || on;
    show(c, shown);
    if (!shown)
      continue;
    set_text(l, counts[i] ? std::string(ZONE_CHIP_NAMES[i]) + " · " + std::to_string(counts[i]) : ZONE_CHIP_NAMES[i]);
    set_fg(l, on ? C_SEL_FG : C_SOFT);
    set_bg(c, on ? C_SEL_BG : C_BG);
    lv_obj_set_style_bg_opa(c, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(on ? C_SEL_BG : C_BORDER), 0);
    lv_obj_update_layout(l);
    int32_t w = lv_obj_get_width(l) + 32;
    lv_obj_set_width(c, w);
    center_in(l);
    lv_obj_set_x(c, x);
    x += w + 8;
  }
  // "Select all open" only where zones can be picked one by one; otherwise the bar's
  // Bypass works on every open zone at once.
  show(z.select_open, !armed && n_open > 0);
  lv_obj_set_x(z.select_open, W - PAD_X - 150);

  show(z.armed_note, armed);
  bool bar = !armed && (individual ? !this->selected_.empty() : false);
  show(z.bar, bar);
  if (bar) {
    size_t n = this->selected_.size();
    set_text(z.bar_text,
             std::to_string(n) + (n == 1 ? " zone" : " zones") + " selected · bypassed until the next disarm");
  }
  int32_t top = TOP + 48 + (armed ? 52 : 0);
  lv_obj_set_y(z.scroll, top);
  lv_obj_set_height(z.scroll, TOP + BODY_H - top - (bar ? 72 : 0));
  show(z.overlay, this->pad_action_ == PadAction::BYPASS_SELECTED);
  this->rebuild_zone_grid_();
}

void VistaTsUi::rebuild_zone_grid_() {
  auto &z = this->zon_;
  const Partition *p = this->active_partition_();
  bool armed = p != nullptr && p->state != PartitionState::DISARMED;
  bool individual = this->backend_->can_bypass_individually();
  std::vector<const Zone *> zones = this->zones_in_partition_();

  // Skip the rebuild (and keep the scroll position) when nothing visible changed.
  std::string key = std::to_string(this->partition_) + "/" + std::to_string(this->zone_filter_) + "/" +
                    std::to_string(armed) + "/" + std::to_string(individual) + "/";
  for (auto *zn : zones)
    key += std::to_string(zn->number) + ":" + std::to_string(static_cast<int>(zn->state)) + ":" +
           std::to_string(zn->panel_type) + ":" + zn->name + ",";
  for (auto n : this->selected_)
    key += "s" + std::to_string(n);
  if (key == this->zone_grid_key_)
    return;
  this->zone_grid_key_ = key;
  int32_t scroll_y = lv_obj_get_scroll_y(z.scroll);
  lv_obj_clean(z.scroll);

  auto match = [&](const Zone *zn) {
    switch (this->zone_filter_) {
      case 1:
        return zn->state == ZoneState::OPEN;
      case 2:
        return zn->state == ZoneState::BYPASSED;
      case 3:
        return zn->state == ZoneState::TROUBLE;
      case 4:
        return zn->fire_or_co();
      case 5:
        return zn->twenty_four_hour();
      default:
        return true;
    }
  };
  std::vector<const Zone *> attention, rest;
  for (auto *zn : zones) {
    if (!match(zn))
      continue;
    (zn->state == ZoneState::CLOSED ? rest : attention).push_back(zn);
  }

  const int32_t gw = W - 2 * PAD_X, tile_w = (gw - 3 * 10) / 4, tile_h = 72;
  int32_t y = 0;
  auto section = [&](const std::string &title, const std::vector<const Zone *> &list) {
    lv_obj_t *t = this->text(z.scroll, FontRole::R12M, C_MUTED, title);
    lv_obj_set_style_text_letter_space(t, 1, 0);
    lv_obj_set_pos(t, 2, y + 4);
    y += 26;
    for (size_t i = 0; i < list.size(); i++) {
      const Zone *zn = list[i];
      bool sel = this->selected_.count(zn->number) > 0;
      uint32_t badge = C_CTRL, ic = C_MUTED, st = C_MUTED;
      std::string label = "Closed";
      switch (zn->state) {
        case ZoneState::OPEN:
          badge = 0x453a2d, ic = C_ORANGE, st = C_ORANGE_FG, label = "Open";
          break;
        case ZoneState::TROUBLE:
          badge = 0x403c2d, ic = 0xffd54f, st = 0xffe082, label = zn->trouble.empty() ? "Trouble" : zn->trouble;
          break;
        case ZoneState::BYPASSED:
          badge = 0x373647, ic = 0xb39ddb, st = 0xd1c4e9, label = "Bypassed";
          break;
        case ZoneState::ALARM:
          badge = 0x4a2a2f, ic = C_RED, st = C_RED_TITLE, label = "Alarm";
          break;
        default:
          break;
      }
      int32_t tx = (i % 4) * (tile_w + 10), ty = y + (i / 4) * (tile_h + 10);
      lv_obj_t *t = this->box(z.scroll, tx, ty, tile_w, tile_h, sel ? 0x14293a : C_CARD, 16);
      lv_obj_set_style_border_width(t, 1, 0);
      lv_obj_set_style_border_color(t, lv_color_hex(sel ? 0x2a6f99 : C_CARD), 0);
      lv_obj_t *b = this->box(t, 12, 15, 40, 40, badge, 20);
      center_in(this->icon(b, FontRole::ICON20, ic, zone_icon(zn->type)));
      lv_obj_t *name = this->text(t, FontRole::R14M, C_TEXT, zn->name);
      lv_obj_set_pos(name, 62, 16);
      lv_obj_set_size(name, tile_w - 62 - 52, lv_font_get_line_height(this->font(FontRole::R14M)));
      lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
      // A closed zone shows the panel's zone type in place of "Closed" (the gray badge and the section
      // say it's closed); a zone that needs attention keeps its state.
      const char *tn = zone_type_name(zn->panel_type);
      std::string line =
          "Zone " + std::to_string(zn->number) + " · " + (zn->state == ZoneState::CLOSED && tn != nullptr ? tn : label);
      lv_obj_t *sub = this->text(t, FontRole::R12, st, line);
      lv_obj_set_pos(sub, 62, 38);
      lv_obj_set_size(sub, tile_w - 62 - 52, lv_font_get_line_height(this->font(FontRole::R12)));
      lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
      if (!zn->bypassable()) {
        lv_obj_t *lk = this->icon(t, FontRole::ICON20, 0x6f757e, I_LOCK);
        lv_obj_align(lk, LV_ALIGN_RIGHT_MID, -18, 0);
      } else if (!armed && individual && zn->state != ZoneState::BYPASSED) {
        lv_obj_t *cb = this->box(t, tile_w - 10 - 36, 18, 36, 36, sel ? 0x4fc3f7 : C_CARD, 10);
        lv_obj_set_style_border_width(cb, 2, 0);
        lv_obj_set_style_border_color(cb, lv_color_hex(sel ? 0x4fc3f7 : 0x4a4f5a), 0);
        if (sel)
          center_in(this->icon(cb, FontRole::ICON20, 0x04263a, I_CHECK));
        uint16_t num = zn->number;
        // The whole tile toggles the selection: a bigger target than the box alone.
        this->on_click(t, [this, num]() {
          if (!this->selected_.erase(num))
            this->selected_.insert(num);
          this->dirty_();
        });
      }
    }
    y += ((list.size() + 3) / 4) * (tile_h + 10) + 6;
  };
  if (!attention.empty())
    section("NEEDS ATTENTION · " + std::to_string(attention.size()), attention);
  if (!rest.empty())
    section(
        this->zone_filter_ == 0 ? "CLOSED · " + std::to_string(rest.size()) : std::to_string(rest.size()) + " ZONES",
        rest);
  if (attention.empty() && rest.empty())
    section("NO ZONES MATCH THIS FILTER", rest);
  lv_obj_update_layout(z.scroll);
  lv_obj_scroll_to_y(z.scroll, scroll_y, LV_ANIM_OFF);
}

// ======================================================================================
// Console page
// ======================================================================================

// A red ring on a Console key for 600 ms. The ring is a border, so it doesn't fight the A-D hold
// feedback, which changes the background. The console page lives as long as the UI, so the key is
// still there when the timer ends.
static void flash_dropped(lv_obj_t *key) {
  lv_obj_set_style_border_color(key, lv_color_hex(C_RED), 0);
  lv_obj_set_style_border_width(key, 3, 0);
  lv_timer_t *t = lv_timer_create(
      [](lv_timer_t *t) { lv_obj_set_style_border_width(static_cast<lv_obj_t *>(lv_timer_get_user_data(t)), 0, 0); },
      600, key);
  lv_timer_set_repeat_count(t, 1);
}

void VistaTsUi::build_console_() {
  auto &c = this->con_;
  c.page = this->box(this->root_, 0, 0, W, H, C_BG);
  lv_obj_set_style_bg_opa(c.page, LV_OPA_TRANSP, 0);

  lv_obj_t *card = this->box(c.page, PAD_X, TOP, COL_W, BODY_H, C_CARD, 16);
  lv_obj_t *lcd = this->box(card, 24, 24, COL_W - 48, 140, 0x0a1a1f, 12);
  lv_obj_set_style_border_width(lcd, 1, 0);
  lv_obj_set_style_border_color(lcd, lv_color_hex(0x1f3b44), 0);
  c.line1 = this->text(lcd, FontRole::LCD, 0x7fe0f0, "");
  lv_obj_set_pos(c.line1, 20, 14);
  c.line2 = this->text(lcd, FontRole::LCD, 0x7fe0f0, "");
  lv_obj_set_pos(c.line2, 20, 68);

  static const char *LEDS[3] = {"Ready", "Armed", "Power"};
  int32_t lw = (COL_W - 48 - 20) / 3;
  for (int i = 0; i < 3; i++) {
    lv_obj_t *pill = this->box(card, 24 + i * (lw + 10), 182, lw, 44, C_LINE, 12);
    c.led_text[i] = this->text(pill, FontRole::R14M, C_TEXT, LEDS[i]);
    lv_obj_align(c.led_text[i], LV_ALIGN_CENTER, 12, 0);
    c.led_dot[i] = this->box(pill, 0, 0, 14, 14, 0x3a3f4a, 7);
    lv_obj_align_to(c.led_dot[i], c.led_text[i], LV_ALIGN_OUT_LEFT_MID, -10, 0);
  }

  lv_obj_t *kl = this->text(card, FontRole::R12M, C_MUTED, "KEYS SENT (DIGITS HIDDEN)");
  lv_obj_set_style_text_letter_space(kl, 1, 0);
  lv_obj_set_pos(kl, 24, 246);
  lv_obj_t *strip = this->box(card, 24, 266, COL_W - 48, 40, C_FOOT, 10);
  c.sent = this->text(strip, FontRole::R18M, C_SOFT, "");
  lv_obj_set_style_text_letter_space(c.sent, 4, 0);
  lv_obj_align(c.sent, LV_ALIGN_LEFT_MID, 14, 0);

  lv_obj_t *note = this->text(card, FontRole::R14, C_MUTED,
                              "Works like a wired keypad: every key goes straight to the panel and the display "
                              "shows what the panel sends back. Use it for anything the touch screens don't "
                              "cover, such as programming. Hold A-D for 2 seconds, as on a keypad.");
  lv_obj_set_pos(note, 24, 324);
  lv_obj_set_width(note, COL_W - 48);
  lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_style_text_line_space(note, 4, 0);

  // Keypad.
  lv_obj_t *pad = this->box(c.page, RIGHT_X, TOP, COL_W, BODY_H, C_CARD, 16);
  static const char ORDER[] = "123A456B789C*0#D";
  static const char *LEGEND[16] = {"OFF",     "AWAY", "STAY",  "FUNCTION", "MAX",   "TEST", "BYPASS", "FUNCTION",
                                   "INSTANT", "CODE", "CHIME", "FUNCTION", "READY", "",     "",       "FUNCTION"};
  int32_t kw = (COL_W - 36 - 30) / 4, kh = (BODY_H - 36 - 30) / 4;
  for (int i = 0; i < 16; i++) {
    char k = ORDER[i];
    bool fn = k >= 'A' && k <= 'D';
    lv_obj_t *key =
        this->box(pad, 18 + (i % 4) * (kw + 10), 18 + (i / 4) * (kh + 10), kw, kh, fn ? 0x1e2a38 : C_CTRL, 14);
    lv_obj_set_style_bg_color(key, lv_color_hex(fn ? 0x29405a : 0x3a3f4a), LV_STATE_PRESSED);
    lv_obj_t *main = this->text(key, FontRole::R30, fn ? 0x90caf9 : C_TEXT, std::string(1, k));
    lv_obj_align(main, LV_ALIGN_CENTER, 0, LEGEND[i][0] ? -9 : 0);
    lv_obj_t *sub = nullptr;
    if (LEGEND[i][0]) {
      sub = this->text(key, FontRole::R12M, fn ? C_BLUE : C_MUTED, LEGEND[i]);
      lv_obj_set_style_text_letter_space(sub, 1, 0);
      lv_obj_align(sub, LV_ALIGN_CENTER, 0, 20);
    }
    auto send = [this, k, key]() {
      // A key that didn't go out (send queue full, or nothing can be sent) flashes red and stays off
      // the strip, so a lost keystroke is never silent.
      if (!this->backend_->console_key(this->partition_, k)) {
        flash_dropped(key);
        return;
      }
      // Never show a code: digits appear as dots.
      this->console_sent_ += (k >= '0' && k <= '9') ? "•" : std::string(1, k);
      // Keep the last 14 keys (a dot is 3 bytes in UTF-8, so trim by characters).
      size_t chars = 0;
      for (size_t i = 0; i < this->console_sent_.size(); i++)
        chars += (this->console_sent_[i] & 0xC0) != 0x80;
      while (chars > 14) {
        size_t len = (this->console_sent_[0] & 0x80) ? 3 : 1;
        this->console_sent_.erase(0, len);
        chars--;
      }
      this->dirty_();
    };
    if (!fn) {
      this->on_click(key, send);
      continue;
    }
    // A-D may be programmed as panic keys, which a keypad sends only after a 2 s hold. So here too:
    // a tap sends nothing.
    this->on_hold(key, 2000, send, [key, sub](float f) {
      set_bg(key, f < 0 ? 0x1e2a38 : 0x29405a);
      set_text(sub, f < 0 ? "FUNCTION" : "HOLD\u2026");
    });
  }
}

void VistaTsUi::refresh_console_() {
  auto &c = this->con_;
  const auto &m = this->backend_->model();
  set_text(c.line1, m.lcd_line1);
  set_text(c.line2, m.lcd_line2);
  bool on[3] = {m.led_ready, m.led_armed, m.ac_power};
  uint32_t color[3] = {C_GREEN, C_RED, C_GREEN};
  for (int i = 0; i < 3; i++) {
    set_bg(c.led_dot[i], on[i] ? color[i] : 0x3a3f4a);
    lv_obj_set_style_shadow_width(c.led_dot[i], on[i] ? 12 : 0, 0);
    lv_obj_set_style_shadow_color(c.led_dot[i], lv_color_hex(color[i]), 0);
    set_fg(c.led_text[i], on[i] ? C_TEXT : 0x7c828b);
  }
  set_text(c.sent, this->console_sent_.empty() ? "—" : this->console_sent_);
}

// ======================================================================================
// Placeholder (Home Assistant pages, Phase 7) and partition menu
// ======================================================================================

void VistaTsUi::build_partition_menu_() {
  auto &pm = this->pmenu_;
  pm.catcher = this->box(this->root_, 0, 0, W, H, C_BG);
  lv_obj_set_style_bg_opa(pm.catcher, LV_OPA_TRANSP, 0);
  this->on_click(pm.catcher, [this]() {
    this->partition_menu_open_ = false;
    this->dirty_();
  });
  int32_t n = this->partition_names_.size();
  pm.menu = this->box(this->root_, (W - 320) / 2, 46, 320, 12 + n * 52 + 48, 0x23262e, 14);
  lv_obj_set_style_border_width(pm.menu, 1, 0);
  lv_obj_set_style_border_color(pm.menu, lv_color_hex(0x3a3f4a), 0);
  lv_obj_set_style_shadow_width(pm.menu, 32, 0);
  lv_obj_set_style_shadow_color(pm.menu, lv_color_hex(0x000000), 0);
  lv_obj_set_style_shadow_opa(pm.menu, LV_OPA_50, 0);
  for (int i = 0; i < n; i++) {
    uint8_t num = this->partition_names_[i].first;
    lv_obj_t *item = this->box(pm.menu, 6, 6 + i * 52, 306, 52, 0x23262e, 10);
    this->box(item, 12, 21, 10, 10, C_GREEN, 5);
    std::string name = "Partition " + std::to_string(num);
    if (!this->partition_names_[i].second.empty())
      name += " · " + this->partition_names_[i].second;
    lv_obj_set_pos(this->text(item, FontRole::R16M, C_TEXT, name), 34, 8);
    lv_obj_set_pos(this->text(item, FontRole::R12, C_MUTED, ""), 34, 30);
    this->on_click(item, [this, num]() { this->select_partition_(num); });
    pm.items.push_back(item);
  }
  lv_obj_t *note =
      this->text(pm.menu, FontRole::R12, C_MUTED,
                 "Returns to Partition " + std::to_string(this->partition_names_.front().first) + " after 2 minutes.");
  lv_obj_set_pos(note, 18, 12 + n * 52 + 12);
}

void VistaTsUi::refresh_partition_menu_() {
  auto &pm = this->pmenu_;
  show(pm.catcher, this->partition_menu_open_);
  show(pm.menu, this->partition_menu_open_);
  if (!this->partition_menu_open_)
    return;
  const auto &m = this->backend_->model();
  for (size_t i = 0; i < pm.items.size(); i++) {
    uint8_t num = this->partition_names_[i].first;
    const Partition *p = m.partition(num);
    std::string status = "Unknown";
    uint32_t dot = C_DIM;
    if (p != nullptr) {
      switch (p->state) {
        case PartitionState::ALARM:
          status = "Alarm", dot = C_RED;
          break;
        case PartitionState::ARMED:
          status = std::string("Armed ") + arm_mode_name(p->mode), dot = C_RED;
          break;
        case PartitionState::EXIT_DELAY:
          status = std::string("Arming ") + arm_mode_name(p->mode), dot = C_ORANGE;
          break;
        default:
          status = p->ready ? "Disarmed · Ready" : "Not ready", dot = p->ready ? C_GREEN : C_ORANGE;
      }
    }
    lv_obj_t *item = pm.items[i];
    set_bg(item, num == this->partition_ ? C_SEL_BG : 0x23262e);
    set_bg(lv_obj_get_child(item, 0), dot);
    set_text(lv_obj_get_child(item, 2), status);
  }
  lv_obj_move_foreground(pm.catcher);
  lv_obj_move_foreground(pm.menu);
}

// ======================================================================================
// Emergency sheet
// ======================================================================================

// Opened only from the footer's Emergency button. Each tile must be held for 3 seconds, with a
// bar filling along its bottom; letting go or sliding off cancels. Untouched, it closes after 15 s.
void VistaTsUi::build_emergency_() {
  auto &e = this->emg_;
  e.page = this->box(this->root_, 0, HEAD_H, W, H - HEAD_H - FOOT_H, C_BG);
  lv_obj_t *title = this->text(e.page, FontRole::R26M, C_TEXT, "Emergency");
  lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 36);
  lv_obj_t *sub = this->text(e.page, FontRole::R16, C_MUTED,
                             "Press and hold a button for 3 seconds to sound the alarm. Letting go cancels.");
  lv_obj_align(sub, LV_ALIGN_TOP_MID, 0, 78);

  static const char *NAMES[3] = {"Fire", "Police", "Medical"};
  static const uint32_t ICONS[3] = {I_FIRE, I_POLICE, I_MEDICAL};
  static const uint32_t BG[3] = {0x3a1515, 0x14253a, 0x3a2a10};
  static const uint32_t RING[3] = {0xe53935, 0x1e88e5, 0xfb8c00};
  static const uint32_t BADGE[3] = {0x5a2020, 0x1d3a5c, 0x5a3d12};
  static const uint32_t FG[3] = {C_RED_FG, 0x90caf9, 0xffcc80};
  static const PanicType TYPES[3] = {PanicType::FIRE, PanicType::POLICE, PanicType::MEDICAL};
  constexpr int32_t TILE = 228, TGAP = 16;
  int32_t x0 = (W - 3 * TILE - 2 * TGAP) / 2;
  for (int i = 0; i < 3; i++) {
    lv_obj_t *t = this->box(e.page, x0 + i * (TILE + TGAP), 120, TILE, TILE, BG[i], 24);
    lv_obj_set_style_border_width(t, 2, 0);
    lv_obj_set_style_border_color(t, lv_color_hex(RING[i]), 0);
    lv_obj_set_style_clip_corner(t, true, 0);
    lv_obj_t *b = this->box(t, (TILE - 4 - 84) / 2, 26, 84, 84, BADGE[i], 42);
    center_in(this->icon(b, FontRole::ICON52, FG[i], ICONS[i]));
    lv_obj_align(this->text(t, FontRole::R22M, C_TEXT, NAMES[i]), LV_ALIGN_TOP_MID, 0, 126);
    e.notes[i] = this->text(t, FontRole::R14, C_SOFT, "Sounds the alarm");
    lv_obj_align(e.notes[i], LV_ALIGN_TOP_MID, 0, 162);
    e.bars[i] = this->box(t, 0, TILE - 4 - 10, 0, 10, RING[i]);
    e.tiles[i] = t;
    PanicType type = TYPES[i];
    lv_obj_t *bar = e.bars[i], *note = e.notes[i];
    if (!this->backend_->can_panic(type)) {
      // No key for it on this panel: shown, so nobody hunts for it, but nothing to hold.
      lv_obj_set_style_opa(t, LV_OPA_40, 0);
      set_text(note, "Not set up on this panel");
      continue;
    }
    this->on_hold(
        t, 3000,
        [this, type]() {
          this->open_emergency_(false);
          this->backend_->panic(this->partition_, type);
        },
        [bar, note](float f) {
          lv_obj_set_width(bar, f < 0 ? 0 : static_cast<int32_t>(f * (TILE - 4)));
          set_text(note, f < 0 ? "Sounds the alarm" : "Keep holding\u2026");
          set_fg(note, f < 0 ? C_SOFT : C_TEXT);
        });
  }
  lv_obj_t *cancel = this->box(e.page, (W - 180) / 2, 372, 180, 44, C_BG, 22);
  lv_obj_set_style_border_width(cancel, 1, 0);
  lv_obj_set_style_border_color(cancel, lv_color_hex(C_BORDER), 0);
  lv_obj_set_style_bg_color(cancel, lv_color_hex(C_CTRL), LV_STATE_PRESSED);
  center_in(this->text(cancel, FontRole::R16, C_SOFT, "Cancel"));
  this->on_click(cancel, [this]() { this->open_emergency_(false); });
}

void VistaTsUi::refresh_emergency_() {
  show(this->emg_.page, this->emergency_open_);
  if (this->emergency_open_)
    lv_obj_move_foreground(this->emg_.page);
}

// ======================================================================================
// Navigation and refresh
// ======================================================================================

void VistaTsUi::go_(Page page) {
  if (this->alarm_active_())
    page = Page::SECURITY;  // the alarm takeover stays until silenced
  if (page != this->page_) {
    // Leaving a page abandons an unfinished code entry.
    if (this->pad_action_ != PadAction::SILENCE)
      this->pad_action_ = PadAction::NONE;
    this->sec_pad_.begin("", true);
    this->zone_pad_.begin("", true);
  }
  if (page == Page::ALERTS && this->page_ != Page::ALERTS)
    this->previous_page_ = this->page_;
  if (page != this->page_) {
    this->restart_armed_ = false;
    this->unlock_confirm_.clear();
    this->fav_edit_ = false;
    this->cam_open_ = -1;
    if (page != Page::DEVICES)
      this->picking_ = false;
  }
  this->page_ = page;
  this->partition_menu_open_ = false;
  this->emergency_open_ = false;
  this->cancel_open_ = false;
  show(this->locked_.layer, false);
  this->refused_open_ = false;
  this->close_overlay_pad_();
  this->dirty_();
}

void VistaTsUi::open_emergency_(bool open) {
  this->emergency_open_ = open && !this->alarm_active_();
  this->partition_menu_open_ = false;
  this->dirty_();
}

void VistaTsUi::select_partition_(uint8_t number) {
  if (number != this->partition_) {
    this->selected_.clear();
    if (this->pad_action_ != PadAction::SILENCE)
      this->pad_action_ = PadAction::NONE;
  }
  this->partition_ = number;
  this->partition_menu_open_ = false;
  this->dirty_();
}

void VistaTsUi::refresh_() {
  uint8_t alarm_part = 0;
  if (this->alarm_active_(&alarm_part)) {
    this->page_ = Page::SECURITY;
    this->partition_ = alarm_part;
    this->partition_menu_open_ = false;
    this->emergency_open_ = false;
  } else if (this->pad_action_ == PadAction::SILENCE) {
    this->pad_action_ = PadAction::NONE;
  }
  // Selections that no longer apply (bypassed or closed meanwhile) drop out.
  const auto &m = this->backend_->model();
  for (auto it = this->selected_.begin(); it != this->selected_.end();) {
    const Zone *z = m.zone(*it);
    it = (z == nullptr || z->state == ZoneState::BYPASSED) ? this->selected_.erase(it) : std::next(it);
  }

  // An entry delay shows the partition it belongs to.
  uint8_t entry_part = 0;
  if (!this->alarm_active_() && this->entry_active_(&entry_part))
    this->partition_ = entry_part;

  Page pg = this->page_;
  show(this->sec_.page, pg == Page::SECURITY);
  show(this->zon_.page, pg == Page::ZONES);
  show(this->con_.page, pg == Page::CONSOLE);
  show(this->menu_.page, pg == Page::MENU);
  show(this->evt_.page, pg == Page::EVENTS);
  show(this->alr_.page, pg == Page::ALERTS);
  show(this->prt_.page, pg == Page::PARTITIONS);
  show(this->set_.page, pg == Page::SETTINGS);
  show(this->tls_.page, pg == Page::TOOLS);
  show(this->fav_.page, pg == Page::FAVORITES);
  show(this->dev_.page, pg == Page::DEVICES);
  show(this->scn_.page, pg == Page::SCENES);
  show(this->cam_.page, pg == Page::CAMERAS);
  if (!this->alarm_active_())
    set_bg(this->root_, C_BG);

  switch (pg) {
    case Page::SECURITY:
      this->refresh_security_();
      break;
    case Page::ZONES:
      this->refresh_zones_();
      break;
    case Page::CONSOLE:
      this->refresh_console_();
      break;
    case Page::MENU:
      this->refresh_menu_();
      break;
    case Page::EVENTS:
      this->refresh_events_();
      break;
    case Page::ALERTS:
      this->refresh_alerts_();
      break;
    case Page::PARTITIONS:
      this->refresh_partitions_();
      break;
    case Page::SETTINGS:
      this->refresh_settings_();
      break;
    case Page::TOOLS:
      this->refresh_tools_();
      break;
    case Page::FAVORITES:
      this->refresh_favorites_();
      break;
    case Page::DEVICES:
      this->refresh_devices_();
      break;
    case Page::SCENES:
      this->refresh_scenes_();
      break;
    case Page::CAMERAS:
      this->refresh_cameras_();
      break;
    default:
      break;
  }
  this->refresh_header_();
  this->refresh_footer_();
  this->refresh_connection_();
  this->refresh_entry_();
  this->refresh_emergency_();
  this->refresh_not_ready_();
  this->refresh_cancelled_();
  this->refresh_overlay_pad_();
  this->refresh_partition_menu_();
  this->refresh_saver_();
}

const Partition *VistaTsUi::active_partition_() const { return this->backend_->model().partition(this->partition_); }

const std::string &VistaTsUi::partition_name_(uint8_t number) const {
  static const std::string EMPTY;
  for (auto &p : this->partition_names_)
    if (p.first == number)
      return p.second;
  return EMPTY;
}

bool VistaTsUi::alarm_active_(uint8_t *partition) const {
  for (auto &p : this->backend_->model().partitions) {
    if (p.state == PartitionState::ALARM) {
      if (partition != nullptr)
        *partition = p.number;
      return true;
    }
  }
  return false;
}

std::vector<const Zone *> VistaTsUi::zones_in_partition_() const {
  std::vector<const Zone *> out;
  for (auto &z : this->backend_->model().zones)
    if (z.partition == this->partition_)
      out.push_back(&z);
  return out;
}

// ======================================================================================
// Scripting (simulator screenshots, tests)
// ======================================================================================

void VistaTsUi::show_page(const std::string &name) {
  this->saver_on_ = false;
  if (name == "favorites")
    this->go_(Page::FAVORITES);
  else if (name == "menu")
    this->go_(Page::MENU);
  else if (name == "alerts")
    this->go_(Page::ALERTS);
  else if (name == "partitions")
    this->go_(Page::PARTITIONS);
  else if (name == "scenes")
    this->go_(Page::SCENES);
  else if (name == "cameras")
    this->go_(Page::CAMERAS);
  else if (name == "events")
    this->open_protected_(Page::EVENTS);
  else if (name == "settings")
    this->open_protected_(Page::SETTINGS);
  else if (name == "tools")
    this->open_protected_(Page::TOOLS);
  else if (name == "zones")
    this->go_(Page::ZONES);
  else if (name == "console")
    this->go_(Page::CONSOLE);
  else if (name == "devices")
    this->go_(Page::DEVICES);
  else if (name == "emergency") {
    this->go_(Page::SECURITY);
    this->open_emergency_(true);
  } else
    this->go_(Page::SECURITY);
  this->refresh_();
}

void VistaTsUi::tap(int32_t x, int32_t y) {
  lv_display_trigger_activity(nullptr);  // as a real touch does: the screensaver times from it
  this->refresh_();
  lv_point_t pt{x, y};
  lv_obj_t *obj = lv_indev_search_obj(lv_screen_active(), &pt);
  if (obj == nullptr) {
    ESP_LOGW(TAG, "tap(%d, %d): nothing there", (int) x, (int) y);
    return;
  }
  lv_obj_send_event(obj, LV_EVENT_CLICKED, nullptr);
  this->refresh_();
}

void VistaTsUi::type_code(const char *digits) {
  // Press the keys on whichever pad is showing.
  if (this->opad_open_)
    this->overlay_pad_.type(digits);
  else if (this->entry_active_() && !this->alarm_active_())
    this->entry_pad_.type(digits);
  else
    (this->pad_action_ == PadAction::BYPASS_SELECTED ? this->zone_pad_ : this->sec_pad_).type(digits);
  this->refresh_();
}

// The backlight follows Settings: off while the screensaver shows nothing, the night level from
// 10 PM to 6 AM (once the clock is set), else the day level. Anything urgent (alarm, delays, the
// code pad) wakes it at the day level; a touch on the dark screen wakes it and is not passed on.
void VistaTsUi::backlight_loop_(bool urgent) {
  const auto &st = this->settings_;
  int level = st.brightness;
  if (this->saver_on_ && st.idle_show == 2) {
    level = 0;
  } else if (st.dim_at_night && !urgent) {
    const int h = this->backend_->model().hour;  // the header clock's: the panel's time when it's known
    if (h >= 0 && (h >= 22 || h < 6))
      level = std::min<int>(st.night_brightness, st.brightness);
  }
  if (level == this->backlight_set_)
    return;
  this->backlight_set_ = level;
  ESP_LOGD(TAG, "Backlight %d%%", level);
#ifdef USE_LIGHT
  if (this->backlight_ == nullptr)
    return;
  auto call = this->backlight_->make_call();
  call.set_state(level > 0);
  if (level > 0)
    call.set_brightness(level / 100.0f);
  call.perform();
#endif
}

// ---- Sounds -----------------------------------------------------------------------------

void VistaTsUi::play_test_(const std::string &name) {
  const uint32_t now = millis();
  if (name == "Key beep")
    this->ann_.test(Annunciator::Test::KEY, now);
  else if (name == "Chime")
    this->ann_.test(Annunciator::Test::CHIME, now);
  else if (name == "Entry delay")
    this->ann_.test(Annunciator::Test::ENTRY, now);
  else if (name == "Alarm (2 s)")
    this->ann_.test(Annunciator::Test::ALARM, now);
  else if (name == "Voice: armed")
    this->ann_.say(Annunciator::Phrase::ARMED_AWAY);
  else if (name == "Voice: fire")
    this->ann_.say(Annunciator::Phrase::FIRE);
  this->sound_playing_ = name;
  this->sound_until_ = now + 2000;
}

void VistaTsUi::audio_loop_(const AlarmModel &m, uint32_t now) {
  Annunciator::Prefs prefs;
  prefs.volume = this->settings_.volume;
  prefs.key_beeps = this->settings_.key_beeps;
  prefs.delay_beeps = this->settings_.delay_beeps;
  prefs.voice = this->settings_.voice;
  this->ann_.update(m, prefs, now);
  if (this->ann_.pattern() != this->ann_logged_) {
    this->ann_logged_ = this->ann_.pattern();
    ESP_LOGD(TAG, "Sound: %s", Annunciator::pattern_name(this->ann_logged_));
  }
  if (this->ann_.said_count() != this->said_logged_) {
    this->said_logged_ = this->ann_.said_count();
    ESP_LOGD(TAG, "Speaking: %s", Annunciator::phrase_name(this->ann_.last_said()));
  }
#ifdef USE_SPEAKER
  if (this->speaker_ == nullptr)
    return;
  // Hand the speaker short chunks, keeping about 400 ms queued (its own buffer holds 500): enough
  // to ride out a page rebuild after a tap (250 ms still ran dry about once per sound on the
  // board), little enough that a silenced alarm stops within half a second.
  // Between sounds, while the amplifier is on, the speaker gets silence, only 40 ms ahead so a
  // key click isn't held back: left to run dry it stops its output and starts it again for the
  // next sound, and a click that came as it did was lost (every other one, typing fast).
  static constexpr uint32_t AHEAD_MS = 400, IDLE_AHEAD_MS = 40, CHUNK_MS = 20, HOLD_MS = 5000;
  static constexpr size_t CHUNK = Annunciator::RATE * CHUNK_MS / 1000;
  const bool sounding = this->ann_.active();
  const bool holding = sounding || static_cast<int32_t>(this->audio_sound_until_ + HOLD_MS - now) > 0;
  bool amp_wait = false;  // the amplifier is still off: send silence, hold the sound back
#ifdef USE_SWITCH
  // The amplifier hums with nothing playing, so it goes off 5 s after the last sound: long enough
  // that typing never switches it (each switch-on could swallow a click; taps come ~0.5 s apart),
  // and with the speaker fed silence meanwhile, no hum was heard between keys.
  if (this->amplifier_ != nullptr) {
    // It pops if it comes on before the I2S signal is steady: start the speaker on silence, turn
    // the amplifier on 15 ms after the speaker first takes some, and only then play the sound.
    if (holding && !this->amplifier_->state) {
      if (this->amp_lead_since_ != 0 && static_cast<int32_t>(now - this->amp_lead_since_) >= 15) {
        this->amplifier_->turn_on();
        this->amp_lead_since_ = 0;
      }
    } else if (!holding) {
      this->amp_lead_since_ = 0;
      if (this->amplifier_->state)
        this->amplifier_->turn_off();
    }
    amp_wait = holding && !this->amplifier_->state;
  }
#endif
  if (this->audio_underruns_ != 0 && now - this->audio_underrun_logged_ > 5000) {
    ESP_LOGW(TAG, "Speaker ran dry %u times (gaps in the sound)", static_cast<unsigned>(this->audio_underruns_));
    this->audio_underruns_ = 0;
    this->audio_underrun_logged_ = now;
  }
  for (int guard = 0; guard < 16; guard++) {
    if (this->audio_pending_.empty()) {
      const bool sound_now = !amp_wait && this->ann_.active();
      if (!sound_now && !holding) {
        this->audio_was_active_ = false;
        return;
      }
      if (static_cast<int32_t>(now - this->audio_ahead_until_) > 0) {
        // Ran dry in the middle of a sound: a gap the listener hears.
        if (this->audio_was_active_ && sound_now)
          this->audio_underruns_++;
        this->audio_ahead_until_ = now;
      }
      if (this->audio_ahead_until_ - now >= (sound_now ? AHEAD_MS : IDLE_AHEAD_MS))
        return;
      // Both channels carry the same samples, as Elecrow's V1.1 audio driver sends them.
      int16_t mono[CHUNK];
      if (sound_now) {
        this->ann_.fill(mono, CHUNK);
      } else {
        std::fill(mono, mono + CHUNK, int16_t{0});
      }
      int16_t stereo[CHUNK * 2];
      for (size_t k = 0; k < CHUNK; k++)
        stereo[2 * k] = stereo[2 * k + 1] = mono[k];
      const auto *bytes = reinterpret_cast<const uint8_t *>(stereo);
      this->audio_pending_.assign(bytes, bytes + sizeof(stereo));
      this->audio_ahead_until_ += CHUNK_MS;
      if (sound_now)
        this->audio_sound_until_ = this->audio_ahead_until_;
      this->audio_was_active_ = sound_now;
    }
    if (this->speaker_->is_stopped())
      this->speaker_->start();
    const size_t n = this->speaker_->play(this->audio_pending_.data(), this->audio_pending_.size());
    if (n == 0) {
      // Its buffer is full, or it is still starting up: try again next loop.
      if (!this->speaker_->is_running())
        this->audio_starting_ = true;
      return;
    }
    if (amp_wait && this->amp_lead_since_ == 0)
      this->amp_lead_since_ = now | 1;
    if (this->audio_starting_) {
      // It took this first chunk only now, so its playing time counts from here. Counted from when
      // the chunk was made, the speaker's start-up time looked like a gap in the sound.
      this->audio_starting_ = false;
      this->audio_ahead_until_ = now + CHUNK_MS;
    }
    this->audio_pending_.erase(this->audio_pending_.begin(), this->audio_pending_.begin() + n);
  }
#endif
}

}  // namespace vista_ts_ui
}  // namespace esphome
