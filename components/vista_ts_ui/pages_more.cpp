// The pages behind Menu (Partitions, Events, Alerts, Settings, Tools), the code gate that guards
// some of them, and the screen-wide layers: entry delay, panel connection, screensaver and
// clean-screen. Security, Zones, Console and the emergency sheet are in vista_ts_ui.cpp.

#include <cstdio>

#include "vista_ts_ui.h"
#include "ui_common.h"

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/version.h"

#ifdef USE_WIFI
#include "esphome/components/wifi/wifi_component.h"
#endif

namespace esphome {
namespace vista_ts_ui {

static constexpr uint32_t C_AMBER_BG = 0x221a0e;
static constexpr uint32_t PAD_RIGHT_W = 400;  // width of the overlay code pad's card

// ======================================================================================
// Small builders used across these pages
// ======================================================================================

static lv_obj_t *button(VistaTsUi *ui, lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                        const std::string &label, uint32_t bg = C_CTRL, uint32_t fg = C_TEXT) {
  lv_obj_t *b = ui->box(parent, x, y, w, h, bg, h / 2);
  lv_obj_set_style_bg_color(b, lv_color_hex(0x3a3f4a), LV_STATE_PRESSED);
  center_in(ui->text(b, FontRole::R16M, fg, label));
  return b;
}

static lv_obj_t *badge(VistaTsUi *ui, lv_obj_t *parent, int32_t x, int32_t y, int32_t size, uint32_t color,
                       uint32_t icon_cp, FontRole role) {
  lv_obj_t *b = ui->box(parent, x, y, size, size, color, size / 2);
  lv_obj_set_style_bg_opa(b, LV_OPA_20, 0);
  center_in(ui->icon(b, role, color, icon_cp));
  return b;
}

static lv_obj_t *wrap_text(VistaTsUi *ui, lv_obj_t *parent, FontRole role, uint32_t color, const std::string &str,
                           int32_t x, int32_t y, int32_t w) {
  lv_obj_t *l = ui->text(parent, role, color, str);
  lv_obj_set_width(l, w);
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_pos(l, x, y);
  return l;
}

static lv_obj_t *scroll_box(VistaTsUi *ui, lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h) {
  lv_obj_t *b = ui->box(parent, x, y, w, h, C_BG);
  lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
  lv_obj_set_scrollable(b, true);
  lv_obj_set_clickable(b, true);
  lv_obj_set_scroll_dir(b, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(b, LV_SCROLLBAR_MODE_ACTIVE);
  return b;
}

lv_obj_t *VistaTsUi::line_label_(lv_obj_t *parent, FontRole role, uint32_t color, int32_t x, int32_t y, int32_t w) {
  lv_obj_t *l = this->text(parent, role, color, "");
  // One line: a dots label only cuts the text short when its height is fixed.
  lv_obj_set_size(l, w, lv_font_get_line_height(lv_obj_get_style_text_font(l, LV_PART_MAIN)));
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_pos(l, x, y);
  return l;
}

// ======================================================================================
// Shared state helpers
// ======================================================================================

bool VistaTsUi::panel_lost_() const { return this->ever_connected_ && !this->backend_->model().panel_connected; }

bool VistaTsUi::entry_active_(uint8_t *partition) const {
  if (this->panel_lost_())
    return false;
  const auto &m = this->backend_->model();
  for (auto &pn : this->partition_names_) {
    const Partition *p = m.partition(pn.first);
    if (p != nullptr && p->state == PartitionState::ENTRY_DELAY) {
      if (partition != nullptr)
        *partition = pn.first;
      return true;
    }
  }
  return false;
}

Page VistaTsUi::back_target_() const {
  switch (this->page_) {
    case Page::CONSOLE:
    case Page::EVENTS:
      return Page::SECURITY;
    case Page::ALERTS:
      return this->previous_page_ == Page::ALERTS ? Page::SECURITY : this->previous_page_;
    default:
      return Page::MENU;
  }
}

std::string VistaTsUi::clock_text_() const {
  const std::string &c = this->backend_->model().clock;  // "5:47 PM"
  if (!this->settings_.clock_24h)
    return c;
  int h = 0, mi = 0;
  char ampm[3] = {0};
  if (sscanf(c.c_str(), "%d:%d %2s", &h, &mi, ampm) != 3)
    return c;
  h %= 12;
  if (ampm[0] == 'P')
    h += 12;
  char buf[8];
  snprintf(buf, sizeof(buf), "%02d:%02d", h, mi);
  return buf;
}

static std::string event_time(const Event &e, bool h24) {
  static const char *const MON[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  char buf[32];
  const char *mon = MON[(e.month + 11) % 12];
  if (h24) {
    snprintf(buf, sizeof(buf), "%s %u · %02u:%02u", mon, e.day, e.hour, e.minute);
  } else {
    int h = e.hour % 12 == 0 ? 12 : e.hour % 12;
    snprintf(buf, sizeof(buf), "%s %u · %d:%02u %s", mon, e.day, h, e.minute, e.hour < 12 ? "AM" : "PM");
  }
  return buf;
}

// ======================================================================================
// Code gate and the overlay code pad
// ======================================================================================

void VistaTsUi::build_overlay_pad_() {
  auto &o = this->opad_;
  o.layer = this->box(this->root_, 0, HEAD_H, W, H - HEAD_H, 0x000000);
  lv_obj_set_style_bg_opa(o.layer, LV_OPA_70, 0);
  lv_obj_set_clickable(o.layer, true);  // swallow taps on what's underneath
  int32_t card_h = 404;
  o.card = this->box(o.layer, (W - PAD_RIGHT_W) / 2, (H - HEAD_H - card_h) / 2, PAD_RIGHT_W, card_h, C_CARD, 18);
  lv_obj_set_style_border_width(o.card, 1, 0);
  lv_obj_set_style_border_color(o.card, lv_color_hex(C_BORDER), 0);
  o.sub = wrap_text(this, o.card, FontRole::R14, C_MUTED, "", 24, 16, PAD_RIGHT_W - 48);
  lv_obj_set_style_text_align(o.sub, LV_TEXT_ALIGN_CENTER, 0);
  this->overlay_pad_.build(this, o.card, PAD_RIGHT_W, 58, 52);
  this->overlay_pad_.on_complete = [this](const char *code) {
    auto done = std::move(this->opad_done_);
    this->close_overlay_pad_();
    if (done)
      done(code);
  };
  this->overlay_pad_.on_cancel = [this]() { this->close_overlay_pad_(); };
  show(o.layer, false);
}

void VistaTsUi::ask_code_(const std::string &title, const std::string &sub, std::function<void(const char *)> done) {
  this->opad_done_ = std::move(done);
  this->opad_open_ = true;
  this->opad_refusal_base_ = this->backend_->model().code_refusals;
  this->overlay_pad_.begin(title, true);
  set_text(this->opad_.sub, sub);
  this->saver_on_ = false;
  this->dirty_();
}

void VistaTsUi::close_overlay_pad_() {
  if (!this->opad_open_)
    return;
  this->opad_open_ = false;
  this->opad_done_ = nullptr;
  this->dirty_();
}

void VistaTsUi::refresh_overlay_pad_() {
  show(this->opad_.layer, this->opad_open_);
  if (this->opad_open_)
    lv_obj_move_foreground(this->opad_.layer);
}

bool VistaTsUi::page_unlocked_(Page page, bool master) const {
  if (page == Page::EVENTS)
    return !this->settings_.events_need_code || this->unlocked_any_;
  if (page == Page::SETTINGS || page == Page::TOOLS)
    return !this->settings_.settings_need_code || (master ? this->unlocked_master_ : this->unlocked_any_);
  return true;
}

// The panel decides whether a code is good and whose it is; this screen only remembers the answer
// (master or user) for 5 minutes, never the code. Tools and Settings > Security need the master code.
void VistaTsUi::open_protected_(Page page, bool master) {
  if (this->page_unlocked_(page, master)) {
    if (page == Page::SETTINGS)
      this->rebuild_settings_pane_();  // its Security section depends on whose code it was
    this->go_(page);
    return;
  }
  const char *what = page == Page::EVENTS     ? "Events"
                     : page == Page::TOOLS ? "Tools"
                     : master              ? "Security settings"
                                           : "Settings";
  uint32_t now = millis();
  if (static_cast<int32_t>(this->gate_locked_until_ - now) > 0) {
    uint32_t secs = (this->gate_locked_until_ - now + 999) / 1000;
    this->ask_code_("Locked", "Three codes were refused. Try again in " + std::to_string(secs) + " s.",
                    [this, page, master](const char *) { this->open_protected_(page, master); });
    return;
  }
  if (!this->backend_->can_check_codes()) {
    // No pad: a code typed here would go nowhere.
    set_text(this->locked_.title, std::string(what) + " aren't available yet");
    set_text(this->locked_.body, "They open with a code the panel checks, and this touchscreen can't ask the "
                                 "panel to check a code yet.");
    this->refused_open_ = false;
    show(this->locked_.layer, true);
    lv_obj_move_foreground(this->locked_.layer);
    return;
  }
  std::string sub = master ? std::string(what) + " need the master code. The panel checks it."
                           : std::string(what) + " need a user code. The panel checks it.";
  this->ask_code_(std::string("Enter code for ") + what, sub, [this, page, master](const char *code) {
    this->backend_->check_code(this->partition_, code, [this, page, master](CodeCheck r) {
      switch (r) {
        case CodeCheck::MASTER:
        case CodeCheck::USER:
          if (master && r == CodeCheck::USER) {
            this->open_protected_(page, master);
            set_text(this->opad_.sub, "That's a user code. This needs the master code.");
            return;
          }
          this->unlocked_any_ = true;
          this->unlocked_master_ |= r == CodeCheck::MASTER;
          this->unlocked_at_ = millis();
          this->gate_refusals_ = 0;
          this->open_protected_(page, master);
          return;
        case CodeCheck::REFUSED:
          if (++this->gate_refusals_ >= 3) {
            this->gate_refusals_ = 0;
            this->gate_locked_until_ = millis() + 60000;
          }
          this->open_protected_(page, master);
          set_text(this->opad_.sub, static_cast<int32_t>(this->gate_locked_until_ - millis()) > 0
                                        ? "Three codes were refused. Try again in 60 s."
                                        : "The panel didn't accept that code. " +
                                              std::to_string(3 - this->gate_refusals_) + " tries left.");
          return;
        case CodeCheck::NO_ANSWER:
        default:
          this->open_protected_(page, master);
          set_text(this->opad_.sub, "The panel didn't answer. Check the Panel light at the top, then try again.");
          return;
      }
    });
  });
}

// ======================================================================================
// Menu
// ======================================================================================

namespace {
struct MenuTile {
  Page page;
  uint32_t icon;
  const char *name;
  uint32_t color;
};
const MenuTile MENU_TILES[] = {
    {Page::PARTITIONS, I_DOMAIN, "Partitions", C_BLUE}, {Page::EVENTS, I_HISTORY, "Events", C_BLUE},
    {Page::ALERTS, I_BELL, "Alerts", C_ORANGE},         {Page::CONSOLE, I_KEYBOARD, "Console", C_SOFT},
    {Page::SCENES, I_SPARKLES, "Scenes", C_PURPLE},     {Page::CAMERAS, I_CCTV, "Cameras", C_PURPLE},
    {Page::SETTINGS, I_COG, "Settings", C_SOFT},        {Page::TOOLS, I_WRENCH, "Tools", C_SOFT},
};
}  // namespace

void VistaTsUi::build_menu_() {
  auto &mn = this->menu_;
  mn.page = this->box(this->root_, 0, 0, W, H, C_BG);
  lv_obj_set_style_bg_opa(mn.page, LV_OPA_TRANSP, 0);
  int32_t tw = (W - 2 * PAD_X - 3 * GAP) / 4, th = (BODY_H - GAP) / 2;
  for (size_t i = 0; i < sizeof(MENU_TILES) / sizeof(MENU_TILES[0]); i++) {
    const auto &mt = MENU_TILES[i];
    lv_obj_t *t = this->box(mn.page, PAD_X + (i % 4) * (tw + GAP), TOP + (i / 4) * (th + GAP), tw, th, C_CARD, 16);
    lv_obj_set_style_bg_color(t, lv_color_hex(0x252932), LV_STATE_PRESSED);
    badge(this, t, 22, 22, 72, mt.color, mt.icon, FontRole::ICON40);
    lv_obj_set_pos(this->text(t, FontRole::R22M, C_TEXT, mt.name), 22, 116);
    mn.tile_subs.push_back(wrap_text(this, t, FontRole::R14, C_MUTED, "", 22, 150, tw - 44));
    lv_obj_t *lock = this->icon(t, FontRole::ICON20, C_MUTED, I_LOCK);
    lv_obj_align(lock, LV_ALIGN_TOP_RIGHT, -18, 18);
    Page pg = mt.page;
    this->on_click(t, [this, pg]() {
      if (pg == Page::EVENTS || pg == Page::SETTINGS || pg == Page::TOOLS)
        this->open_protected_(pg);
      else
        this->go_(pg);
    });
    mn.tiles.push_back(t);
    mn.tile_pages.push_back(pg);
  }
}

void VistaTsUi::refresh_menu_() {
  const auto &m = this->backend_->model();
  auto &mn = this->menu_;
  size_t troubles = (m.ac_power ? 0 : 1) + (m.comm_failure ? 1 : 0) + (m.low_battery ? 1 : 0);
  for (auto &z : m.zones)
    troubles += z.state == ZoneState::TROUBLE;
  size_t armed = 0;
  for (auto &pn : this->partition_names_) {
    const Partition *p = m.partition(pn.first);
    armed += p != nullptr && p->state != PartitionState::DISARMED;
  }
  for (size_t i = 0; i < mn.tiles.size(); i++) {
    Page pg = mn.tile_pages[i];
    std::string sub;
    switch (pg) {
      case Page::PARTITIONS:
        sub = std::to_string(this->partition_names_.size()) +
              (this->partition_names_.size() == 1 ? " partition" : " partitions") + " · " + std::to_string(armed) +
              " armed. Arm or disarm each one.";
        break;
      case Page::EVENTS:
        sub = m.events.empty() ? "The panel's event log."
                               : "Last: " + m.events.front().title + ", " +
                                     event_time(m.events.front(), this->settings_.clock_24h) + ".";
        break;
      case Page::ALERTS:
        sub = troubles == 0 ? "No troubles."
                            : std::to_string(troubles) + (troubles == 1 ? " trouble" : " troubles") + " to look at.";
        break;
      case Page::CONSOLE:
        sub = "The panel's keypad display and keys, for programming.";
        break;
      case Page::SCENES:
      case Page::CAMERAS: {
        size_t n = 0;
        if (this->ha_ != nullptr && pg == Page::SCENES) {
          for (auto &e : this->ha_->entities())
            n += e.kind == HaKind::SCENE;
        } else if (this->ha_ != nullptr) {
          n = this->ha_->cameras().size();
        }
        std::string what = pg == Page::SCENES ? (n == 1 ? " scene" : " scenes") : (n == 1 ? " camera" : " cameras");
        sub = std::to_string(n) + what +
              (this->ha_up_() ? " from Home Assistant." : " · Home Assistant isn't connected.");
        break;
      }
      case Page::SETTINGS:
        sub = "Screen, sounds, security and connections.";
        break;
      case Page::TOOLS:
        sub = "Bus diagnostics, tests, restart.";
        break;
      default:
        break;
    }
    set_text(mn.tile_subs[i], sub);
    show(lv_obj_get_child(mn.tiles[i], 3), !this->page_unlocked_(pg, pg == Page::TOOLS));
    if (pg == Page::ALERTS)
      set_fg(mn.tile_subs[i], troubles == 0 ? C_MUTED : C_ORANGE_FG);
  }
}

// ======================================================================================
// Events
// ======================================================================================

namespace {
const char *const EVENT_FILTERS[] = {"All", "Alarms", "Troubles", "Bypasses", "Open/close", "System"};
uint32_t event_color(EventKind k) {
  switch (k) {
    case EventKind::ALARM:
      return C_RED;
    case EventKind::TROUBLE:
      return C_YELLOW;
    case EventKind::BYPASS:
      return C_PURPLE;
    case EventKind::OPEN_CLOSE:
      return C_BLUE;
    default:
      return C_SOFT;
  }
}
uint32_t event_icon(const Event &e) {
  switch (e.kind) {
    case EventKind::ALARM:
      return I_SHIELD_ALERT;
    case EventKind::TROUBLE:
      return I_ALERT_TRI;
    case EventKind::BYPASS:
      return I_SHIELD;
    case EventKind::OPEN_CLOSE:
      return e.title.rfind("Armed", 0) == 0 ? I_LOCK : I_UNLOCK;
    default:
      return I_INFO;
  }
}
const char *event_kind_name(EventKind k) {
  static const char *const NAMES[] = {"Alarm", "Trouble", "Bypass", "Open/close", "System"};
  return NAMES[static_cast<int>(k)];
}
}  // namespace

void VistaTsUi::build_events_() {
  auto &ev = this->evt_;
  ev.page = this->box(this->root_, 0, 0, W, H, C_BG);
  lv_obj_set_style_bg_opa(ev.page, LV_OPA_TRANSP, 0);
  int32_t x = PAD_X;
  for (int i = 0; i < 6; i++) {
    int32_t w = i == 0 ? 72 : i == 4 ? 124 : 108;
    lv_obj_t *c = this->box(ev.page, x, TOP, w, 40, C_CTRL, 20);
    center_in(this->text(c, FontRole::R14M, C_SOFT, EVENT_FILTERS[i]));
    this->on_click(c, [this, i]() {
      this->event_filter_ = i;
      this->event_sel_ = 0;
      this->dirty_();
    });
    ev.chips[i] = c;
    x += w + 8;
  }
  ev.summary = this->text(ev.page, FontRole::R14, C_MUTED, "");
  int32_t list_w = 600;
  ev.list = scroll_box(this, ev.page, PAD_X, TOP + 54, list_w, BODY_H - 54);

  int32_t dx = PAD_X + list_w + GAP, dw = W - PAD_X - dx;
  lv_obj_t *d = this->box(ev.page, dx, TOP + 54, dw, BODY_H - 54, C_CARD, 16);
  ev.d_badge = this->box(d, 20, 20, 56, 56, C_BLUE, 28);
  lv_obj_set_style_bg_opa(ev.d_badge, LV_OPA_20, 0);
  ev.d_icon = this->icon(ev.d_badge, FontRole::ICON26, C_BLUE, I_INFO);
  center_in(ev.d_icon);
  ev.d_title = this->line_label_(d, FontRole::R22M, C_TEXT, 92, 20, dw - 112);
  ev.d_when = this->line_label_(d, FontRole::R14, C_MUTED, 92, 52, dw - 112);
  static const char *const KEYS[] = {"Partition", "Who / where", "Kind", "Report"};
  for (int i = 0; i < 4; i++) {
    int32_t y = 104 + i * 50;
    this->box(d, 20, y - 10, dw - 40, 1, C_LINE);
    lv_obj_set_pos(this->text(d, FontRole::R14, C_MUTED, KEYS[i]), 20, y + 2);
    ev.d_key[i] = nullptr;
    ev.d_val[i] = this->line_label_(d, FontRole::R16, C_TEXT, 130, y, dw - 150);
  }
  ev.d_note = wrap_text(this, d, FontRole::R12, C_MUTED,
                        "From the panel's own event log, read over the keypad bus. The panel keeps no year.", 20,
                        BODY_H - 54 - 56, dw - 40);
}

void VistaTsUi::refresh_events_() {
  auto &ev = this->evt_;
  const auto &m = this->backend_->model();
  for (int i = 0; i < 6; i++) {
    bool on = this->event_filter_ == i;
    set_bg(ev.chips[i], on ? C_SEL_BG : C_CTRL);
    set_fg(lv_obj_get_child(ev.chips[i], 0), on ? C_SEL_FG : C_SOFT);
  }
  std::vector<const Event *> shown;
  for (auto &e : m.events) {
    if (e.partition != 0 && e.partition != this->partition_)
      continue;
    if (this->event_filter_ != 0 && static_cast<int>(e.kind) + 1 != this->event_filter_)
      continue;
    shown.push_back(&e);
  }
  if (this->event_sel_ >= shown.size())
    this->event_sel_ = 0;
  set_text(ev.summary, std::to_string(shown.size()) + (shown.size() == 1 ? " event" : " events") + " · newest first");
  lv_obj_align(ev.summary, LV_ALIGN_TOP_RIGHT, -PAD_X, TOP + 11);

  std::string key = std::to_string(m.events.size()) + "/" + std::to_string(this->event_filter_) + "/" +
                    std::to_string(this->event_sel_) + "/" + std::to_string(this->partition_) + "/" +
                    std::to_string(this->settings_.clock_24h);
  if (key != this->event_key_) {
    this->event_key_ = key;
    int32_t sy = lv_obj_get_scroll_y(ev.list);
    lv_obj_clean(ev.list);
    int32_t lw = 600;
    for (size_t i = 0; i < shown.size(); i++) {
      const Event &e = *shown[i];
      bool sel = i == this->event_sel_;
      lv_obj_t *r = this->box(ev.list, 0, i * 66, lw - 8, 60, sel ? C_SEL_BG : C_CARD, 12);
      uint32_t col = event_color(e.kind);
      badge(this, r, 12, 10, 40, col, event_icon(e), FontRole::ICON20);
      lv_obj_t *t = this->line_label_(r, FontRole::R16M, sel ? C_SEL_FG : C_TEXT, 66, 8, 300);
      set_text(t, e.title);
      lv_obj_t *s = this->line_label_(r, FontRole::R14, C_MUTED, 66, 32, 300);
      set_text(s, e.sub);
      lv_obj_t *w = this->text(r, FontRole::R14, C_MUTED, event_time(e, this->settings_.clock_24h));
      lv_obj_align(w, LV_ALIGN_RIGHT_MID, -16, 0);
      this->on_click(r, [this, i]() {
        this->event_sel_ = i;
        this->dirty_();
      });
    }
    if (shown.empty()) {
      lv_obj_t *l = this->text(ev.list, FontRole::R16, C_MUTED, "No events of this kind.");
      lv_obj_set_pos(l, 16, 16);
    }
    lv_obj_update_layout(ev.list);
    lv_obj_scroll_to_y(ev.list, sy, LV_ANIM_OFF);
  }

  bool any = !shown.empty();
  lv_obj_t *card = lv_obj_get_parent(ev.d_title);
  show(card, any);
  if (!any)
    return;
  const Event &e = *shown[this->event_sel_];
  uint32_t col = event_color(e.kind);
  set_bg(ev.d_badge, col);
  set_fg(ev.d_icon, col);
  set_icon(ev.d_icon, event_icon(e));
  set_text(ev.d_title, e.title);
  set_text(ev.d_when, event_time(e, this->settings_.clock_24h));
  std::string part = e.partition == 0 ? std::string("System") : "Partition " + std::to_string(e.partition);
  if (e.partition != 0 && !this->partition_name_(e.partition).empty())
    part += " · " + this->partition_name_(e.partition);
  set_text(ev.d_val[0], part);
  set_text(ev.d_val[1], e.sub);
  set_text(ev.d_val[2], event_kind_name(e.kind));
  set_text(ev.d_val[3], e.code.empty() ? "—" : e.code);
}

// ======================================================================================
// Alerts
// ======================================================================================

namespace {
struct AlertItem {
  std::string key;
  uint32_t icon, color;
  std::string title, sub, what, todo;
  bool clear;  // cleared with code + Off
};
}  // namespace

static std::vector<AlertItem> collect_alerts(const AlarmModel &m, const Partition *p,
                                             const std::vector<const Zone *> &zones,
                                             const std::function<std::string(uint16_t)> &zone_name) {
  std::vector<AlertItem> out;
  if (p != nullptr && p->memory_zone != 0)
    out.push_back({"mem", I_SHIELD_ALERT, C_RED, "Alarm memory", zone_name(p->memory_zone),
                   "An alarm went off on this zone while the system was armed. It was silenced when the system was "
                   "disarmed. The central station was told when it happened.",
                   "Check the zone, then clear the memory with your code.", true});
  if (!m.ac_power)
    out.push_back({"ac", I_PLUG_OFF, C_ORANGE, "AC power lost", "The panel is running on its battery",
                   "The panel has no mains power and is running on its standby battery, which usually lasts several "
                   "hours. This touchscreen has its own supply.",
                   "Check the panel's plug-in transformer, its outlet and the breaker. This clears itself when power "
                   "returns.",
                   false});
  if (m.comm_failure)
    out.push_back({"comm", I_PHONE, C_ORANGE, "Communication failure", "The central station couldn't be reached",
                   "The panel tried to send a report to the central station and couldn't get through.",
                   "Check the panel's phone line or communicator. Clear the message with your code; it comes back if "
                   "the next report fails too.",
                   true});
  if (m.low_battery)
    out.push_back({"batt", I_BATTERY_EMPTY, C_ORANGE, "Panel battery low", "The standby battery needs attention",
                   "The panel's standby battery is weak, so the system would not last long in a power cut.",
                   "Have the battery replaced; panel batteries usually last 3 to 5 years.", false});
  for (auto *z : zones) {
    if (z->state != ZoneState::TROUBLE)
      continue;
    bool batt = z->trouble == "Low battery";
    out.push_back({"z" + std::to_string(z->number), zone_icon(z->type), C_YELLOW,
                   z->trouble.empty() ? "Zone trouble" : z->trouble, z->name + " · zone " + std::to_string(z->number),
                   batt ? "This wireless sensor's battery is running down. It still works for now."
                        : "The panel reports a fault on this zone, such as a cut wire or a sensor that stopped "
                          "reporting.",
                   batt ? "Replace the sensor's battery. The trouble clears at the sensor's next check-in."
                        : "Check the sensor and its wiring. If it stays, call your installer.",
                   false});
  }
  return out;
}

void VistaTsUi::build_alerts_() {
  auto &a = this->alr_;
  a.page = this->box(this->root_, 0, 0, W, H, C_BG);
  lv_obj_set_style_bg_opa(a.page, LV_OPA_TRANSP, 0);
  a.list = scroll_box(this, a.page, PAD_X, TOP, 440, BODY_H);
  int32_t dx = PAD_X + 440 + GAP, dw = W - PAD_X - dx;
  a.detail = this->box(a.page, dx, TOP, dw, BODY_H, C_CARD, 16);
  a.d_badge = this->box(a.detail, 24, 24, 64, 64, C_ORANGE, 32);
  lv_obj_set_style_bg_opa(a.d_badge, LV_OPA_20, 0);
  a.d_icon = this->icon(a.d_badge, FontRole::ICON40, C_ORANGE, I_ALERT);
  center_in(a.d_icon);
  a.d_title = this->line_label_(a.detail, FontRole::R26M, C_TEXT, 106, 24, dw - 130);
  a.d_sub = this->line_label_(a.detail, FontRole::R16, C_MUTED, 106, 62, dw - 130);
  lv_obj_set_pos(this->text(a.detail, FontRole::R14M, C_MUTED, "WHAT IT MEANS"), 24, 116);
  a.d_what = wrap_text(this, a.detail, FontRole::R16, C_SOFT, "", 24, 140, dw - 48);
  lv_obj_set_pos(this->text(a.detail, FontRole::R14M, C_MUTED, "WHAT TO DO"), 24, 250);
  a.d_todo = wrap_text(this, a.detail, FontRole::R16, C_SOFT, "", 24, 274, dw - 48);
  a.d_clear = button(this, a.detail, 24, BODY_H - 24 - 48, 220, 48, "Clear with code", C_SEL_BG, C_SEL_FG);
  this->on_click(a.d_clear, [this]() {
    uint8_t part = this->partition_;
    const Partition *p = this->active_partition_();
    if (p == nullptr || p->state != PartitionState::DISARMED)
      return;
    this->ask_code_("Clear alerts",
                    "Sends your code + Off, as the keypad does. The system is disarmed, so "
                    "this only clears messages.",
                    [this, part](const char *code) { this->backend_->disarm(part, code); });
  });
  // Last child of the card: why Clear isn't offered.
  wrap_text(this, a.detail, FontRole::R14, C_MUTED, "", 24, BODY_H - 24 - 44, dw - 48);

  a.empty = this->box(a.page, PAD_X, TOP, W - 2 * PAD_X, BODY_H, C_CARD, 16);
  lv_obj_t *ok = badge(this, a.empty, (W - 2 * PAD_X - 96) / 2, 110, 96, C_GREEN, I_CHECK_CIRCLE, FontRole::ICON52);
  (void) ok;
  lv_obj_t *t = this->text(a.empty, FontRole::R26M, C_TEXT, "No alerts");
  lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 230);
  lv_obj_t *s = this->text(a.empty, FontRole::R16, C_MUTED,
                           "The panel reports no troubles. Anything that needs attention shows up here.");
  lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 274);
}

void VistaTsUi::refresh_alerts_() {
  auto &a = this->alr_;
  const auto &m = this->backend_->model();
  const Partition *p = this->active_partition_();
  auto zones = this->zones_in_partition_();
  auto items = collect_alerts(m, p, zones, [&m](uint16_t n) {
    for (auto &z : m.zones)
      if (z.number == n)
        return z.name + " · zone " + std::to_string(n);
    return "Zone " + std::to_string(n);
  });
  show(a.empty, items.empty());
  show(a.list, !items.empty());
  show(a.detail, !items.empty());
  if (items.empty())
    return;
  size_t sel = 0;
  for (size_t i = 0; i < items.size(); i++)
    if (items[i].key == this->alert_sel_)
      sel = i;
  this->alert_sel_ = items[sel].key;

  std::string key;
  for (auto &it : items)
    key += it.key + ",";
  key += "|" + this->alert_sel_;
  if (key != this->alert_key_) {
    this->alert_key_ = key;
    lv_obj_clean(a.list);
    for (size_t i = 0; i < items.size(); i++) {
      const auto &it = items[i];
      bool on = i == sel;
      lv_obj_t *r = this->box(a.list, 0, i * 84, 432, 76, on ? C_SEL_BG : C_CARD, 14);
      badge(this, r, 14, 14, 48, it.color, it.icon, FontRole::ICON26);
      set_text(this->line_label_(r, FontRole::R18M, on ? C_SEL_FG : C_TEXT, 76, 12, 310), it.title);
      set_text(this->line_label_(r, FontRole::R14, C_MUTED, 76, 42, 310), it.sub);
      lv_obj_align(this->icon(r, FontRole::ICON26, C_MUTED, I_RIGHT), LV_ALIGN_RIGHT_MID, -12, 0);
      std::string k = it.key;
      this->on_click(r, [this, k]() {
        this->alert_sel_ = k;
        this->dirty_();
      });
    }
  }
  const auto &it = items[sel];
  set_bg(a.d_badge, it.color);
  set_fg(a.d_icon, it.color);
  set_icon(a.d_icon, it.icon);
  set_text(a.d_title, it.title);
  set_text(a.d_sub, it.sub);
  set_text(a.d_what, it.what);
  set_text(a.d_todo, it.todo);
  lv_obj_t *note = lv_obj_get_child(a.detail, -1);
  bool disarmed = p != nullptr && p->state == PartitionState::DISARMED;
  show(a.d_clear, it.clear && disarmed);
  show(note, it.clear && !disarmed);
  set_text(note, "Disarm first: while armed, code + Off would disarm the system.");
}

// ======================================================================================
// Partitions
// ======================================================================================

void VistaTsUi::build_partitions_() {
  this->prt_.page = this->box(this->root_, 0, 0, W, H, C_BG);
  lv_obj_set_style_bg_opa(this->prt_.page, LV_OPA_TRANSP, 0);
}

void VistaTsUi::refresh_partitions_() {
  auto &pr = this->prt_;
  const auto &m = this->backend_->model();
  std::string key;
  for (auto &pn : this->partition_names_) {
    const Partition *p = m.partition(pn.first);
    if (p == nullptr) {
      key += "?";
      continue;
    }
    key += std::to_string(static_cast<int>(p->state)) + std::to_string(static_cast<int>(p->mode)) +
           std::to_string(p->ready) + std::to_string(p->exit_remaining) + (pn.first == this->partition_ ? "*" : "") +
           ",";
  }
  for (auto &z : m.zones)
    key += std::to_string(static_cast<int>(z.state));
  if (key == this->partitions_key_)
    return;
  this->partitions_key_ = key;
  lv_obj_clean(pr.page);

  int32_t n = this->partition_names_.size();
  int32_t cols = n < 4 ? n : 4, rows = (n + 3) / 4;
  int32_t cw = (W - 2 * PAD_X - (cols - 1) * GAP) / cols;
  int32_t ch = rows == 1 ? 330 : (BODY_H - GAP) / 2;
  for (int32_t i = 0; i < n; i++) {
    uint8_t num = this->partition_names_[i].first;
    const std::string &name = this->partition_names_[i].second;
    const Partition *p = m.partition(num);
    lv_obj_t *c = this->box(pr.page, PAD_X + (i % 4) * (cw + GAP), TOP + (i / 4) * (ch + GAP), cw, ch, C_CARD, 16);
    lv_obj_set_style_border_width(c, 2, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(num == this->partition_ ? 0x1f5f80 : C_CARD), 0);
    uint32_t col = C_DIM, ic = I_SHIELD;
    std::string status = "Unknown", detail;
    size_t total = 0, open = 0, byp = 0;
    for (auto &z : m.zones) {
      if (z.partition != num)
        continue;
      total++;
      open += z.state == ZoneState::OPEN;
      byp += z.state == ZoneState::BYPASSED;
    }
    if (p != nullptr && !this->panel_lost_()) {
      switch (p->state) {
        case PartitionState::ALARM:
          col = C_RED, ic = I_SHIELD_ALERT, status = "Alarm";
          detail = p->alarm_text;
          break;
        case PartitionState::ENTRY_DELAY:
          col = C_ORANGE, ic = I_SHIELD_ALERT, status = "Entry delay";
          detail = std::to_string(p->entry_remaining) + " s to disarm";
          break;
        case PartitionState::EXIT_DELAY:
          col = C_ORANGE, ic = I_EXIT, status = std::string("Arming ") + arm_mode_name(p->mode);
          detail = std::to_string(p->exit_remaining) + " s exit delay left";
          break;
        case PartitionState::ARMED:
          col = C_RED, ic = I_SHIELD_LOCK, status = std::string("Armed ") + arm_mode_name(p->mode);
          detail = p->instant ? "Instant · no entry delay" : "Entry delay on";
          break;
        default:
          col = p->ready ? C_GREEN : C_ORANGE, ic = p->ready ? I_SHIELD_CHECK : I_SHIELD_ALERT;
          status = p->ready ? "Ready to arm" : "Not ready";
          detail = open == 0 ? "All zones closed" : std::to_string(open) + (open == 1 ? " zone open" : " zones open");
      }
    }
    badge(this, c, 22, 22, 64, col, ic, FontRole::ICON40);
    set_text(this->line_label_(c, FontRole::R22M, C_TEXT, 102, 24, cw - 124), name.empty() ? "Partition" : name);
    set_text(this->line_label_(c, FontRole::R14, C_MUTED, 102, 56, cw - 124),
             "Partition " + std::to_string(num) + " · " + std::to_string(total) + " zones");
    lv_obj_t *st = this->line_label_(c, FontRole::R26M, col == C_DIM ? C_MUTED : col, 22, 110, cw - 44);
    set_text(st, status);
    set_text(this->line_label_(c, FontRole::R16, C_SOFT, 22, 150, cw - 44), detail);
    if (byp > 0)
      set_text(this->line_label_(c, FontRole::R14, 0xd1c4e9, 22, 178, cw - 44),
               std::to_string(byp) + (byp == 1 ? " zone bypassed" : " zones bypassed"));

    // Buttons along the bottom; each asks for a code first.
    int32_t by = ch - 22 - 52, bx = 22, bw_total = cw - 44;
    std::vector<std::pair<std::string, std::function<void()>>> btns;
    std::string label = name.empty() ? "Partition " + std::to_string(num) : name;
    if (p != nullptr && !this->panel_lost_()) {
      if (p->state == PartitionState::DISARMED) {
        for (int mode = 0; mode < 3; mode++) {
          if ((this->arm_modes_ & (1 << mode)) == 0)
            continue;
          ArmMode am = static_cast<ArmMode>(mode);
          btns.push_back({std::string("Arm ") + arm_mode_name(am), [this, num, am, label]() {
                            if (this->settings_.arm_without_code) {
                              this->backend_->arm(num, am, false, nullptr);
                              return;
                            }
                            this->ask_code_(
                                std::string("Arm ") + arm_mode_name(am) + " · " + label, "Enter your code.",
                                [this, num, am](const char *code) { this->backend_->arm(num, am, false, code); });
                          }});
        }
      } else {
        btns.push_back({"Disarm", [this, num, label]() {
                          this->ask_code_("Disarm · " + label, "Enter your code.",
                                          [this, num](const char *code) { this->backend_->disarm(num, code); });
                        }});
      }
    }
    btns.push_back({"Open", [this, num]() {
                      this->select_partition_(num);
                      this->go_(Page::SECURITY);
                    }});
    int32_t nb = btns.size();
    int32_t bw = (bw_total - (nb - 1) * 10) / nb;
    bool not_ready = p != nullptr && p->state == PartitionState::DISARMED && !p->ready;
    for (int32_t b = 0; b < nb; b++) {
      bool is_open = b == nb - 1;
      bool dim = not_ready && !is_open;
      lv_obj_t *bt = button(this, c, bx + b * (bw + 10), by, bw, 52, btns[b].first,
                            is_open ? C_CTRL : (dim ? C_CTRL : C_SEL_BG), dim ? C_DIM : (is_open ? C_TEXT : C_SEL_FG));
      if (!dim)
        this->on_click(bt, btns[b].second);
    }
    if (not_ready)
      set_text(this->line_label_(c, FontRole::R14, C_ORANGE_FG, 22, by - 30, cw - 44),
               "Close the open zones or bypass them on the Security page to arm.");
  }
  lv_obj_t *note = this->text(pr.page, FontRole::R14, C_MUTED,
                              "Your code works only on the partitions it's set up for. The panel decides.");
  lv_obj_set_pos(note, PAD_X, TOP + (rows == 1 ? ch + 18 : BODY_H + 4));
}

// ======================================================================================
// Settings
// ======================================================================================

namespace {
const char *const SETTINGS_SECTIONS[] = {"Display", "Sounds", "Security", "Home Assistant", "Network", "Time", "About"};
const uint32_t SETTINGS_ICONS[] = {I_MONITOR, I_VOLUME, I_SHIELD_LOCK, I_HOME, I_WIFI, I_CLOCK, I_INFO};
const char *const TOOLS_SECTIONS[] = {"Bus diagnostics", "System test",   "Touch test", "Sound test",
                                      "Clean screen",    "Panel address", "Restart"};
const uint32_t TOOLS_ICONS[] = {I_PULSE, I_TEST, I_TAP, I_VOLUME, I_BROOM, I_KEYBOARD, I_RESTART};
constexpr int32_t NAV_W = 240, ROW_H = 74;
}  // namespace

// A left-hand list of sections and a pane on the right; Settings and Tools share the layout.
static lv_obj_t *build_nav_page(VistaTsUi *ui, lv_obj_t *root, const char *const *names, const uint32_t *icons, int n,
                                std::vector<lv_obj_t *> &nav, lv_obj_t *&pane, const std::function<void(int)> &pick) {
  lv_obj_t *page = ui->box(root, 0, 0, W, H, C_BG);
  lv_obj_set_style_bg_opa(page, LV_OPA_TRANSP, 0);
  lv_obj_t *list = ui->box(page, PAD_X, TOP, NAV_W, BODY_H, C_CARD, 16);
  for (int i = 0; i < n; i++) {
    lv_obj_t *it = ui->box(list, 8, 8 + i * 56, NAV_W - 16, 52, C_CARD, 12);
    lv_obj_align(ui->icon(it, FontRole::ICON20, C_MUTED, icons[i]), LV_ALIGN_LEFT_MID, 14, 0);
    lv_obj_align(ui->text(it, FontRole::R16M, C_SOFT, names[i]), LV_ALIGN_LEFT_MID, 48, 0);
    ui->on_click(it, [pick, i]() { pick(i); });
    nav.push_back(it);
  }
  int32_t px = PAD_X + NAV_W + GAP;
  pane = scroll_box(ui, page, px, TOP, W - PAD_X - px, BODY_H);
  set_bg(pane, C_CARD);
  lv_obj_set_style_bg_opa(pane, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(pane, 16, 0);
  return page;
}

static void highlight_nav(std::vector<lv_obj_t *> &nav, int sel) {
  for (size_t i = 0; i < nav.size(); i++) {
    bool on = static_cast<int>(i) == sel;
    set_bg(nav[i], on ? C_SEL_BG : C_CARD);
    set_fg(lv_obj_get_child(nav[i], 0), on ? C_SEL_FG : C_MUTED);
    set_fg(lv_obj_get_child(nav[i], 1), on ? C_SEL_FG : C_SOFT);
  }
}

void VistaTsUi::build_settings_() {
  this->set_.page = build_nav_page(this, this->root_, SETTINGS_SECTIONS, SETTINGS_ICONS, 7, this->set_.nav,
                                   this->set_.pane, [this](int i) {
                                     this->settings_section_ = i;
                                     this->rebuild_settings_pane_();
                                     this->dirty_();
                                   });
  this->rebuild_settings_pane_();
}

void VistaTsUi::refresh_settings_() { highlight_nav(this->set_.nav, this->settings_section_); }

void VistaTsUi::rebuild_settings_pane_() {
  lv_obj_t *pane = this->set_.pane;
  lv_obj_clean(pane);
  lv_obj_scroll_to_y(pane, 0, LV_ANIM_OFF);
  int32_t pw = W - PAD_X - (PAD_X + NAV_W + GAP);
  auto &st = this->settings_;
  int32_t y = 0;
  auto again = [this]() {
    this->rebuild_settings_pane_();
    this->dirty_();
  };
  // One row: a title, an optional second line, and a control on the right.
  auto row = [&](const std::string &title, const std::string &sub) {
    lv_obj_t *r = this->box(pane, 0, y, pw, ROW_H, C_CARD);
    if (y > 0)
      this->box(r, 20, 0, pw - 40, 1, C_LINE);
    set_text(this->line_label_(r, FontRole::R16M, C_TEXT, 22, sub.empty() ? 26 : 14, pw - 380), title);
    if (!sub.empty())
      set_text(this->line_label_(r, FontRole::R14, C_MUTED, 22, 40, pw - 380), sub);
    y += ROW_H;
    return r;
  };
  auto seg = [&](lv_obj_t *r, std::vector<std::string> opts, int sel, std::function<void(int)> pick) {
    int32_t sw = opts.size() > 3 ? 78 : 96;
    int32_t x = pw - 22 - sw * opts.size();
    lv_obj_t *g = this->box(r, x, 15, sw * opts.size(), 44, C_CTRL, 22);
    for (size_t i = 0; i < opts.size(); i++) {
      bool on = static_cast<int>(i) == sel;
      lv_obj_t *s = this->box(g, i * sw + 3, 3, sw - 6, 38, on ? C_SEL_BG : C_CTRL, 19);
      center_in(this->text(s, FontRole::R14M, on ? C_SEL_FG : C_SOFT, opts[i]));
      this->on_click(s, [pick, i, again]() {
        pick(i);
        again();
      });
    }
  };
  auto toggle = [&](lv_obj_t *r, bool on, std::function<void()> flip) {
    lv_obj_t *t = this->box(r, pw - 22 - 60, 20, 60, 34, on ? 0x1f6f9a : C_CTRL, 17);
    this->box(t, on ? 30 : 4, 4, 26, 26, on ? C_TEXT : C_MUTED, 13);
    this->on_click(t, [flip, again]() {
      flip();
      again();
    });
  };
  auto stepper = [&](lv_obj_t *r, const std::string &val, std::function<void(int)> step) {
    lv_obj_t *minus = this->box(r, pw - 22 - 200, 15, 52, 44, C_CTRL, 22);
    center_in(this->icon(minus, FontRole::ICON20, C_TEXT, I_MINUS));
    lv_obj_t *v = this->text(r, FontRole::R18M, C_TEXT, val);
    lv_obj_align(v, LV_ALIGN_RIGHT_MID, -22 - 52 - 24, 0);
    lv_obj_t *plus = this->box(r, pw - 22 - 52, 15, 52, 44, C_CTRL, 22);
    center_in(this->icon(plus, FontRole::ICON20, C_TEXT, I_PLUS));
    this->on_click(minus, [step, again]() {
      step(-1);
      again();
    });
    this->on_click(plus, [step, again]() {
      step(1);
      again();
    });
  };
  auto value = [&](lv_obj_t *r, const std::string &val, uint32_t color = C_SOFT) {
    lv_obj_align(this->text(r, FontRole::R16, color, val), LV_ALIGN_RIGHT_MID, -22, 0);
  };
  auto action = [&](lv_obj_t *r, const std::string &label, std::function<void()> fn) {
    lv_obj_t *b = button(this, r, pw - 22 - 150, 15, 150, 44, label);
    this->on_click(b, fn);
  };
  auto pct = [](uint8_t v) { return std::to_string(v) + "%"; };
  auto clamp_step = [](uint8_t &v, int d, int lo, int hi) {
    int n = v + d * 10;
    v = n < lo ? lo : n > hi ? hi : n;
  };
  const auto &m = this->backend_->model();
  switch (this->settings_section_) {
    case 0: {
      stepper(row("Brightness", "During the day"), pct(st.brightness),
              [&st, clamp_step](int d) { clamp_step(st.brightness, d, 10, 100); });
      toggle(row("Dim at night", "10 PM to 6 AM"), st.dim_at_night, [&st]() { st.dim_at_night = !st.dim_at_night; });
      stepper(row("Night brightness", ""), pct(st.night_brightness),
              [&st, clamp_step](int d) { clamp_step(st.night_brightness, d, 10, 60); });
      static const uint8_t SLEEP[] = {1, 5, 10, 0};
      int ss = 3;
      for (int i = 0; i < 4; i++)
        if (SLEEP[i] == st.sleep_minutes)
          ss = i;
      seg(row("Screensaver after", "An alarm or a delay always wakes the screen"),
          {"1 min", "5 min", "10 min", "Never"}, ss, [&st](int i) { st.sleep_minutes = SLEEP[i]; });
      seg(row("Screensaver shows", ""), {"Clock", "Security", "Screen off"}, st.idle_show,
          [&st](int i) { st.idle_show = i; });
      action(row("Clean the screen", "Ignores touches for 30 seconds"), "Start", [this]() {
        this->clean_until_ = millis() + 30000;
        this->dirty_();
      });
      break;
    }
    case 1:
      seg(row("Volume", "Key beeps, chimes and spoken announcements"), {"Low", "Medium", "High"}, st.volume,
          [&st](int i) { st.volume = i; });
      toggle(row("Key beeps", ""), st.key_beeps, [&st]() { st.key_beeps = !st.key_beeps; });
      toggle(row("Spoken announcements", "Arming, disarming and alarms"), st.voice, [&st]() { st.voice = !st.voice; });
      toggle(row("Entry and exit delay beeps", "The panel's own keypads beep regardless"), st.delay_beeps,
             [&st]() { st.delay_beeps = !st.delay_beeps; });
      {
        const Partition *p = this->active_partition_();
        bool on = p != nullptr && p->chime;
        lv_obj_t *r = row("Door chime", on ? "On · the panel chimes when a door opens" : "Off · code + Chime");
        action(r, on ? "Turn off" : "Turn on", [this]() {
          uint8_t part = this->partition_;
          this->ask_code_("Door chime", "Sends your code + Chime to the panel.", [this, part](const char *code) {
            this->backend_->chime(part, code);
            this->rebuild_settings_pane_();
          });
        });
      }
      action(row("Test the sound", ""), "Play", [this]() { this->play_test_("Chime"); });
      break;
    case 2: {
      auto lock_row = [&]() {
        action(row("Lock now", "Otherwise locks 5 minutes after the code"), "Lock", [this]() {
          this->unlocked_any_ = this->unlocked_master_ = false;
          this->go_(Page::MENU);
        });
      };
      if (!this->page_unlocked_(Page::SETTINGS, true)) {
        action(row("Security settings need the master code", "The panel checks it"), "Enter code",
               [this]() { this->open_protected_(Page::SETTINGS, true); });
        lock_row();
        break;
      }
      static const uint8_t HOME[] = {1, 2, 5};
      int hs = 1;
      for (int i = 0; i < 3; i++)
        if (HOME[i] == st.return_home_minutes)
          hs = i;
      seg(row("Back to the Security page", "Home partition, after this long untouched"), {"1 min", "2 min", "5 min"}, hs,
          [&st](int i) { st.return_home_minutes = HOME[i]; });
      toggle(row("Instant on by default", "Instant arming has no entry delay; off is safer"), st.instant_default,
             [&st]() { st.instant_default = !st.instant_default; });
      toggle(row("Arm without a code", "Uses the panel's quick arm; disarming still needs one"), st.arm_without_code,
             [&st]() { st.arm_without_code = !st.arm_without_code; });
      toggle(row("Events need a code", "Any user code the panel accepts"), st.events_need_code,
             [&st]() { st.events_need_code = !st.events_need_code; });
      toggle(row("Settings and Tools need a code", "Master code for Tools and this section"), st.settings_need_code,
             [&st]() { st.settings_need_code = !st.settings_need_code; });
      lock_row();
      break;
    }
    case 3:
      value(row("Connection", ""), this->ha_up_() ? "Connected" : "Not connected",
            this->ha_up_() ? C_GREEN : C_ORANGE_FG);
      row("The alarm never depends on Home Assistant", "");
      wrap_text(this, pane, FontRole::R14, C_MUTED,
                "Arming, disarming, zones, the console and the emergency keys talk to the panel directly over the "
                "keypad bus. Home Assistant only adds the Favorites, Devices, Scenes and Cameras pages.",
                22, y - 26, pw - 44);
      y += 40;
      value(row("Devices shown", "Only those listed under home_assistant: in the YAML"),
            std::to_string(this->ha_ != nullptr ? this->ha_->entities().size() : 0) + " devices · " +
                std::to_string(this->ha_ != nullptr ? this->ha_->cameras().size() : 0) + " cameras");
      break;
    case 4: {
      // Read when the pane opens. Signal: ESPHome's bands for its own Wi-Fi bars.
      std::string ssid = "Not connected", ip = "—", signal;
#ifdef USE_WIFI
      if (wifi::global_wifi_component != nullptr && wifi::global_wifi_component->is_connected()) {
        std::array<char, wifi::SSID_BUFFER_SIZE> buf{};
        ssid = wifi::global_wifi_component->wifi_ssid_to(buf);
        for (auto &a : wifi::global_wifi_component->get_ip_addresses()) {
          if (a.is_ip4()) {
            char ipbuf[network::IP_ADDRESS_BUFFER_SIZE];
            ip = a.str_to(ipbuf);
            break;
          }
        }
        const int rssi = wifi::global_wifi_component->wifi_rssi();
        signal = std::string(rssi >= -60   ? "Strong"
                             : rssi >= -70 ? "Good"
                             : rssi >= -80 ? "Fair"
                                           : "Weak") +
                 " signal, " + std::to_string(rssi) + " dBm";
      }
#else
      ssid = "None (simulator)";
#endif
      value(row("Wi-Fi", signal), ssid);
      value(row("IP address", ""), ip);
      value(row("Home Assistant API", "Encrypted"), this->ha_up_() ? "Connected" : "Waiting", C_SOFT);
#ifdef USE_VISTA_TS_WEATHER
      value(row("Weather", "Weather data by Open-Meteo.com"),
            this->weather_known_ ? "Updated " + std::to_string((millis() - this->weather_at_) / 60000) + " min ago"
                                 : "None yet",
            C_SOFT);
#endif
      break;
    }
    case 5:
      seg(row("Clock", ""), {"12-hour", "24-hour"}, st.clock_24h ? 1 : 0, [&st](int i) { st.clock_24h = i == 1; });
      value(row("Time comes from", "The panel sends it to its keypads"), "The panel");
      value(row("Now", m.date), this->clock_text_());
      break;
    default:
      value(row("Device", ""), App.get_name());
      value(row("Firmware", "ESPHome " ESPHOME_VERSION), "vistaTS");
      value(row("Panel", "Keypad bus"), m.panel_connected ? "Talking" : "Silent",
            m.panel_connected ? C_GREEN : C_ORANGE_FG);
      if (this->backend_->aui_address() != 0)
        value(row("Panel address", "Change it in Tools"), std::to_string(this->backend_->aui_address()));
      value(row("Fonts and icons", "Roboto, VT323, Material Design Icons"), "Open licences");
      break;
  }
}

// ======================================================================================
// Tools
// ======================================================================================

void VistaTsUi::build_tools_() {
  this->tls_.page =
      build_nav_page(this, this->root_, TOOLS_SECTIONS, TOOLS_ICONS, 7, this->tls_.nav, this->tls_.pane, [this](int i) {
        this->tools_section_ = i;
        this->restart_armed_ = false;
        this->address_choice_ = 0;
        this->tools_key_.clear();
        this->rebuild_tools_pane_();
        this->dirty_();
      });
  this->rebuild_tools_pane_();
}

void VistaTsUi::rebuild_tools_pane_() {
  auto &t = this->tls_;
  lv_obj_t *pane = t.pane;
  lv_obj_clean(pane);
  lv_obj_scroll_to_y(pane, 0, LV_ANIM_OFF);
  for (auto &b : t.bus_stats)
    b = nullptr;
  t.bus_log = t.test_list = t.touch_area = t.sound_note = nullptr;
  int32_t pw = W - PAD_X - (PAD_X + NAV_W + GAP);
  const auto &m = this->backend_->model();
  const Partition *p = this->active_partition_();
  auto heading = [&](const std::string &title, const std::string &text) {
    lv_obj_set_pos(this->text(pane, FontRole::R22M, C_TEXT, title), 24, 20);
    return wrap_text(this, pane, FontRole::R14, C_MUTED, text, 24, 54, pw - 48);
  };
  switch (this->tools_section_) {
    case 0: {
      static const char *const LABELS[] = {"Frames", "Errors", "Keypad polls", "Panel"};
      int32_t sw = (pw - 48 - 3 * 10) / 4;
      for (int i = 0; i < 4; i++) {
        lv_obj_t *s = this->box(pane, 24 + i * (sw + 10), 20, sw, 84, C_CTRL, 12);
        t.bus_stats[i] = this->text(s, FontRole::R26M, C_TEXT, "");
        lv_obj_set_pos(t.bus_stats[i], 16, 12);
        lv_obj_set_pos(this->text(s, FontRole::R14, C_MUTED, LABELS[i]), 16, 52);
      }
      lv_obj_t *logbox = this->box(pane, 24, 118, pw - 48, 290, C_BG, 12);
      t.bus_log = wrap_text(this, logbox, FontRole::R14, C_SOFT, "", 14, 10, pw - 76);
      lv_obj_set_style_text_line_space(t.bus_log, 4, 0);
      wrap_text(this, pane, FontRole::R12, C_MUTED,
                "Newest first. Key digits sent to the panel are always shown as •, never as numbers.", 24, 416,
                pw - 48);
      break;
    }
    case 1: {
      bool on = p != nullptr && p->test_mode;
      heading("System test", on ? "Test mode is on. Open and close each door and window and walk past each motion "
                                  "sensor; each zone gets a tick as the panel sees it. The siren gives a short "
                                  "beep. Nothing is sent to the central station."
                                : "Starts the panel's walk test with your code + Test. Call the central station "
                                  "first if you also want to test the reports they receive.");
      lv_obj_t *b = button(this, pane, 24, 128, 200, 48, on ? "End test" : "Start test", on ? C_CTRL : C_SEL_BG,
                           on ? C_TEXT : C_SEL_FG);
      this->on_click(b, [this, on]() {
        uint8_t part = this->partition_;
        if (on) {
          this->ask_code_("End test mode", "Sends your code + Off.", [this, part](const char *code) {
            this->backend_->disarm(part, code);
            this->test_seen_.clear();
          });
        } else {
          this->ask_code_("Start test mode", "Sends your code + Test (5).", [this, part](const char *code) {
            this->test_seen_.clear();
            this->backend_->test_mode(part, code);
          });
        }
      });
      t.test_list = this->box(pane, 24, 196, pw - 48, 300, C_CARD);
      break;
    }
    case 2: {
      heading("Touch test", "Draw across the box. Every touch leaves a dot, so a gap shows a spot the screen "
                            "doesn't feel.");
      t.touch_area = this->box(pane, 24, 100, pw - 48, 300, C_BG, 12);
      lv_obj_set_style_border_width(t.touch_area, 1, 0);
      lv_obj_set_style_border_color(t.touch_area, lv_color_hex(C_BORDER), 0);
      lv_obj_set_clickable(t.touch_area, true);
      lv_obj_add_event_cb(
          t.touch_area,
          [](lv_event_t *e) {
            auto *area = static_cast<lv_obj_t *>(lv_event_get_target(e));
            auto *ui = static_cast<VistaTsUi *>(lv_event_get_user_data(e));
            lv_point_t pt;
            lv_indev_get_point(lv_indev_active(), &pt);
            lv_area_t a;
            lv_obj_get_coords(area, &a);
            if (lv_obj_get_child_count(area) > 400)
              lv_obj_delete(lv_obj_get_child(area, 0));
            ui->box(area, pt.x - a.x1 - 5, pt.y - a.y1 - 5, 10, 10, C_SEL_FG, 5);
          },
          LV_EVENT_PRESSING, this);
      lv_obj_t *clr = button(this, pane, pw - 24 - 120, 20, 120, 44, "Clear");
      this->on_click(clr, [this]() { lv_obj_clean(this->tls_.touch_area); });
      break;
    }
    case 3: {
      heading("Sound test", "Plays each of this screen's sounds once. The panel's own keypads and siren are "
                            "not used.");
      static const char *const SOUNDS[] = {"Key beep",    "Chime",        "Entry delay",
                                           "Alarm (2 s)", "Voice: armed", "Voice: fire"};
      for (int i = 0; i < 6; i++) {
        lv_obj_t *b = button(this, pane, 24 + (i % 2) * 230, 110 + (i / 2) * 64, 216, 52, SOUNDS[i]);
        std::string name = SOUNDS[i];
        this->on_click(b, [this, name]() {
          this->play_test_(name);
          this->dirty_();
        });
      }
      t.sound_note = wrap_text(this, pane, FontRole::R16, C_SOFT, "", 24, 324, pw - 48);
      break;
    }
    case 4: {
      heading("Clean the screen", "Turns the screen dark and ignores touches for 30 seconds so you can wipe it. "
                                  "An alarm or entry delay still shows at once.");
      lv_obj_t *b = button(this, pane, 24, 120, 200, 52, "Start", C_SEL_BG, C_SEL_FG);
      this->on_click(b, [this]() {
        this->clean_until_ = millis() + 30000;
        this->dirty_();
      });
      break;
    }
    case 5: {
      // The 6270 keeps its address in its own setup; this screen starts from the YAML's and a
      // change here is saved over it. Only the four addresses the panel gives touchscreens.
      const uint8_t now_at = this->backend_->aui_address(), yaml = this->backend_->yaml_aui_address();
      if (now_at == 0) {
        heading("Panel address", "This screen isn't on a keypad bus, so it has no address.");
        break;
      }
      heading("Panel address", "The address this screen answers at on the keypad bus. Turn it on in the "
                               "panel's programming (*189) first, and never give it the address of a keypad "
                               "or another touchscreen: two devices on one address garble each other.");
      static const uint8_t ADDRS[] = {1, 2, 5, 6};
      const uint8_t shown = this->address_choice_ != 0 ? this->address_choice_ : now_at;
      for (int i = 0; i < 4; i++) {
        const uint8_t a = ADDRS[i];
        const bool sel = a == shown;
        lv_obj_t *b = button(this, pane, 24 + i * 112, 140, 100, 56, std::to_string(a), sel ? C_SEL_BG : C_CTRL,
                             sel ? C_SEL_FG : C_TEXT);
        this->on_click(b, [this, a, now_at]() {
          this->address_choice_ = a == now_at ? 0 : a;
          this->rebuild_tools_pane_();
        });
      }
      std::string note = "Now at address " + std::to_string(now_at) +
                         (now_at == yaml ? ", from the YAML." : ". The YAML says " + std::to_string(yaml) + ".");
      if (this->address_choice_ != 0) {
        const uint8_t a = this->address_choice_;
        lv_obj_t *mv =
            button(this, pane, 24, 222, 300, 52, "Move to address " + std::to_string(a), A_CARD, C_RED_TITLE);
        this->on_click(mv, [this, a]() {
          this->backend_->set_aui_address(a);
          this->address_choice_ = 0;
          this->rebuild_tools_pane_();
        });
        note = "Is address " + std::to_string(a) +
               " turned on in *189 and free? The screen moves as soon as nothing is on its way to the panel, "
               "and keeps it after a restart.";
      }
      wrap_text(this, pane, FontRole::R16, C_SOFT, note, 24, this->address_choice_ != 0 ? 292 : 222, pw - 48);
      break;
    }
    default: {
      heading("Restart the touchscreen", "Restarts this screen only. The alarm panel keeps running and stays "
                                         "armed or disarmed as it is; its own keypads keep working. Back in about "
                                         "10 seconds.");
      bool armed = this->restart_armed_;
      lv_obj_t *b = button(this, pane, 24, 130, 260, 52, armed ? "Tap again to restart" : "Restart",
                           armed ? A_CARD : C_CTRL, armed ? C_RED_TITLE : C_TEXT);
      this->on_click(b, [this]() {
        if (this->restart_armed_) {
          App.safe_reboot();
          return;
        }
        this->restart_armed_ = true;
        this->rebuild_tools_pane_();
      });
      break;
    }
  }
  (void) m;
}

void VistaTsUi::refresh_tools_() {
  auto &t = this->tls_;
  highlight_nav(t.nav, this->tools_section_);
  const auto &m = this->backend_->model();
  const Partition *p = this->active_partition_();
  if (t.bus_stats[0] != nullptr) {
    set_text(t.bus_stats[0], std::to_string(m.bus.frames));
    set_text(t.bus_stats[1], std::to_string(m.bus.errors));
    set_text(t.bus_stats[2], std::to_string(m.bus.polls));
    set_text(t.bus_stats[3], m.panel_connected ? "Talking" : "Silent");
    set_fg(t.bus_stats[3], m.panel_connected ? C_GREEN : C_ORANGE_FG);
    std::string log;
    for (size_t i = 0; i < m.bus.recent.size() && i < 13; i++)
      log += (i ? "\n" : "") + m.bus.recent[i];
    set_text(t.bus_log, log.empty() ? "Nothing heard yet." : log);
  }
  if (this->tools_section_ == 1) {
    bool on = p != nullptr && p->test_mode;
    std::string key = std::to_string(on);
    if (on) {
      for (auto *z : this->zones_in_partition_())
        if (z->state == ZoneState::OPEN)
          this->test_seen_.insert(z->number);
    }
    key += "/" + std::to_string(this->test_seen_.size());
    if (key != this->tools_key_) {
      bool mode_changed = this->tools_key_.empty() || this->tools_key_[0] != key[0];
      this->tools_key_ = key;
      if (mode_changed) {
        this->rebuild_tools_pane_();
        this->tools_key_ = key;
      }
      if (t.test_list != nullptr) {
        lv_obj_clean(t.test_list);
        auto zones = this->zones_in_partition_();
        int32_t pw = W - PAD_X - (PAD_X + NAV_W + GAP) - 48;
        int32_t cw = (pw - 2 * 8) / 3;
        for (size_t i = 0; i < zones.size(); i++) {
          bool seen = this->test_seen_.count(zones[i]->number) != 0;
          lv_obj_t *c = this->box(t.test_list, (i % 3) * (cw + 8), (i / 3) * 44, cw, 38, seen ? 0x1b3a1f : C_CTRL, 10);
          lv_obj_align(this->icon(c, FontRole::ICON20, seen ? C_GREEN : C_DIM, seen ? I_CHECK : I_MINUS),
                       LV_ALIGN_LEFT_MID, 10, 0);
          lv_obj_t *l = this->line_label_(c, FontRole::R14, seen ? C_GREEN_FG : C_SOFT, 38, 10, cw - 48);
          set_text(l, std::to_string(zones[i]->number) + " · " + zones[i]->name);
        }
        lv_obj_set_height(t.test_list, ((zones.size() + 2) / 3) * 44);
      }
    }
  }
  if (t.sound_note != nullptr)
    set_text(t.sound_note, this->sound_playing_.empty()
                               ? "The board's speaker plays these on the device. The simulator has no sound."
                               : "Playing: " + this->sound_playing_);
}

// ======================================================================================
// Entry delay takeover
// ======================================================================================

// Someone opened an entry door while the system was armed: everything else gives way to a code pad
// and the countdown until the alarm sounds.
void VistaTsUi::build_entry_() {
  auto &e = this->ent_;
  int32_t lh = H - HEAD_H - FOOT_H;
  e.layer = this->box(this->root_, 0, HEAD_H, W, lh, C_AMBER_BG);
  lv_obj_set_clickable(e.layer, true);
  e.who = wrap_text(this, e.layer, FontRole::R22M, C_ORANGE_FG, "", 48, 40, 460);
  e.digits = this->text(e.layer, FontRole::DIGITS, C_TEXT, "30");
  lv_obj_set_pos(e.digits, 44, 96);
  lv_obj_set_pos(this->text(e.layer, FontRole::R18M, C_SOFT, "seconds to disarm"), 52, 240);
  lv_obj_t *track = this->box(e.layer, 52, 282, 440, 10, 0x3a2f1c, 5);
  e.bar = this->box(track, 0, 0, 440, 10, C_ORANGE, 5);
  e.msg = wrap_text(this, e.layer, FontRole::R16, C_SOFT, "", 52, 312, 440);

  lv_obj_t *card = this->box(e.layer, 560, 14, 420, lh - 28, 0x2a2114, 18);
  this->entry_pad_.build(this, card, 420, 44, 66);
  this->entry_pad_.set_colors(0x3b2f1d);
  this->entry_pad_.on_complete = [this](const char *code) {
    uint8_t part = 0;
    if (this->entry_active_(&part))
      this->backend_->disarm(part, code);
  };
  show(e.layer, false);
}

void VistaTsUi::refresh_entry_() {
  auto &e = this->ent_;
  uint8_t part = 0;
  bool on = !this->alarm_active_() && this->entry_active_(&part);
  show(e.layer, on);
  if (!on) {
    this->entry_shown_ = false;
    return;
  }
  const auto &m = this->backend_->model();
  const Partition *p = m.partition(part);
  if (!this->entry_shown_) {
    this->entry_shown_ = true;
    this->entry_refusal_base_ = m.code_refusals;
    this->entry_pad_.begin("Enter your code", false);
    this->emergency_open_ = false;
    this->partition_menu_open_ = false;
    this->close_overlay_pad_();
  }
  std::string who = "Entry door opened";
  for (auto &z : m.zones)
    if (z.number == p->entry_zone)
      who = z.name + " opened · zone " + std::to_string(z.number);
  set_text(e.who, who);
  set_text(e.digits, std::to_string(p->entry_remaining));
  // The panel doesn't say how long the delay is; 30 s is the usual entry delay 1.
  uint32_t total = p->entry_remaining > 30 ? p->entry_remaining : 30;
  lv_obj_set_width(e.bar, 440 * p->entry_remaining / total);
  set_bg(e.bar, p->entry_remaining <= 10 ? C_RED : C_ORANGE);
  bool refused = m.code_refusals != this->entry_refusal_base_;
  set_text(e.msg, refused ? "The panel didn't accept that code. Try again."
                          : "When this reaches zero the alarm sounds and the central station is called.");
  set_fg(e.msg, refused ? C_RED_FG : C_SOFT);
  lv_obj_move_foreground(e.layer);
}

// ======================================================================================
// Panel connection: start-up and lost contact
// ======================================================================================

void VistaTsUi::build_connection_() {
  auto &c = this->conn_;
  c.boot = this->box(this->root_, 0, 0, W, H, C_BG);
  lv_obj_set_clickable(c.boot, true);
  lv_obj_t *b = badge(this, c.boot, (W - 104) / 2, 90, 104, C_BLUE, I_SHIELD, FontRole::ICON52);
  (void) b;
  lv_obj_t *t = this->text(c.boot, FontRole::R34M, C_TEXT, "Starting up");
  lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 218);
  static const char *const STEPS[] = {"Screen ready", "Listening on the keypad bus", "Waiting for the panel"};
  for (int i = 0; i < 3; i++) {
    lv_obj_t *r = this->box(c.boot, (W - 380) / 2, 290 + i * 46, 380, 40, C_BG);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
    lv_obj_align(this->icon(r, FontRole::ICON26,
                            i == 0   ? C_GREEN
                            : i == 1 ? C_BLUE
                                     : C_DIM,
                            i == 0   ? I_CHECK
                            : i == 1 ? I_SYNC
                                     : I_MINUS),
                 LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_align(this->text(r, FontRole::R18M, i == 2 ? C_MUTED : C_SOFT, STEPS[i]), LV_ALIGN_LEFT_MID, 44, 0);
    c.boot_steps[i] = r;
  }
  lv_obj_t *n = this->text(c.boot, FontRole::R14, C_MUTED,
                           "The alarm system runs on its own; its keypads work while this screen starts.");
  lv_obj_align(n, LV_ALIGN_BOTTOM_MID, 0, -40);

  // Covers the steps when nothing has come from the panel since start-up.
  c.silent = this->box(c.boot, 0, 0, W, H, C_BG);
  lv_obj_t *sc = this->box(c.silent, (W - 680) / 2, 120, 680, 360, C_CARD, 18);
  badge(this, sc, 32, 32, 72, C_ORANGE, I_LINK_OFF, FontRole::ICON40);
  lv_obj_set_pos(this->text(sc, FontRole::R26M, C_TEXT, "No data from the panel"), 124, 36);
  lv_obj_set_pos(this->text(sc, FontRole::R16, C_ORANGE_FG, "Nothing heard since this screen started · still listening"),
                 124, 76);
  wrap_text(this, sc, FontRole::R16, C_SOFT,
            "Check the yellow (data) and black (ground) wires, from the panel's keypad terminals through the "
            "interface board to this screen. Also check that the panel has power and its own keypads show text.",
            32, 136, 616);
  wrap_text(this, sc, FontRole::R16, C_SOFT,
            "This screen can't show the alarm's status or send it commands until data arrives. It opens by itself "
            "when it does.",
            32, 214, 616);
  wrap_text(this, sc, FontRole::R14, C_MUTED,
            "The alarm system runs on its own; if its keypads show text, use them meanwhile.", 32, 360 - 32 - 20, 616);
  show(c.silent, false);

  int32_t lh = H - HEAD_H - FOOT_H;
  c.lost = this->box(this->root_, 0, HEAD_H, W, lh, C_BG);
  lv_obj_set_clickable(c.lost, true);
  lv_obj_t *card = this->box(c.lost, (W - 680) / 2, 50, 680, 350, C_CARD, 18);
  badge(this, card, 32, 32, 72, C_ORANGE, I_LINK_OFF, FontRole::ICON40);
  c.lost_title = this->text(card, FontRole::R26M, C_TEXT, "No contact with the panel");
  lv_obj_set_pos(c.lost_title, 124, 36);
  c.lost_card_sub = this->line_label_(card, FontRole::R16, C_ORANGE_FG, 124, 76, 520);
  c.lost_text = wrap_text(this, card, FontRole::R16, C_SOFT,
                          "The alarm system keeps working on its own, and its keypads still work. This screen "
                          "can't show its status or send it commands until contact comes back. The emergency "
                          "button is hidden for the same reason.",
                          32, 136, 616);
  // No way into Tools from here: it needs the master code, and only the panel can check it.
  wrap_text(this, card, FontRole::R14, C_MUTED,
            "If it doesn't come back within a minute, check the four wires to the panel's keypad terminals and "
            "that the panel's own keypads still show text.",
            32, 350 - 32 - 40, 616);
  show(c.boot, false);
  show(c.lost, false);
}

void VistaTsUi::refresh_connection_() {
  auto &c = this->conn_;
  const auto &m = this->backend_->model();
  show(c.boot, !this->ever_connected_ && !m.panel_connected);
  if (!this->ever_connected_ && !m.panel_connected)
    lv_obj_move_foreground(c.boot);
  show(c.silent, this->start_silent_);
  bool lost = this->panel_lost_();
  if (!lost)
    this->lost_clock_.clear();
  else if (this->lost_clock_.empty())
    this->lost_clock_ = this->clock_text_();
  Page pg = this->page_;
  bool alarm_page = pg == Page::SECURITY || pg == Page::ZONES || pg == Page::CONSOLE || pg == Page::PARTITIONS ||
                    pg == Page::ALERTS || pg == Page::EVENTS;
  show(c.lost, lost && alarm_page);
  if (lost && alarm_page) {
    set_text(c.lost_card_sub, "Silent since " + this->lost_clock_ + " · listening for it");
    lv_obj_move_foreground(c.lost);
  }
}

// ======================================================================================
// Screensaver and clean screen
// ======================================================================================

static constexpr int32_t SAVER_CARD_W = 420, SAVER_CARD_H = 280;

void VistaTsUi::build_saver_() {
  auto &s = this->saver_;
  s.layer = this->box(this->root_, 0, 0, W, H, 0x000000);
  // A touch only wakes the screen, silently; it never reaches the page underneath.
  this->on_click(
      s.layer,
      [this]() {
        this->saver_on_ = false;
        this->dirty_();
      },
      false);
  s.block = this->box(s.layer, 0, 0, 640, 330, 0x000000);
  s.clock = this->text(s.block, FontRole::DIGITS, 0xb8bcc4, "");
  s.ampm = this->text(s.block, FontRole::R26M, C_MUTED, "");
  s.date = this->text(s.block, FontRole::R22M, C_MUTED, "");
  s.pill = this->box(s.block, 0, 236, 300, 48, 0x15171c, 24);
  s.pill_icon = this->icon(s.pill, FontRole::ICON26, C_GREEN, I_SHIELD_CHECK);
  lv_obj_align(s.pill_icon, LV_ALIGN_LEFT_MID, 16, 0);
  s.pill_text = this->text(s.pill, FontRole::R18M, C_SOFT, "");
  lv_obj_align(s.pill_text, LV_ALIGN_LEFT_MID, 54, 0);
  s.trouble = this->text(s.block, FontRole::R16, C_ORANGE_FG, "");
  // The weather card, left of the clock: now on top, the day below.
  s.card = this->box(s.layer, 0, 0, SAVER_CARD_W, SAVER_CARD_H, 0x161c28, 24);
  s.art = lv_image_create(s.card);
  lv_obj_set_pos(s.art, 30, 30);
  s.temp = this->text(s.card, FontRole::R72, C_TEXT, "");
  lv_obj_set_pos(s.temp, 182, 34);
  s.now = this->text(s.card, FontRole::R22M, C_SOFT, "");
  lv_obj_set_pos(s.now, 184, 122);
  this->box(s.card, 30, 180, SAVER_CARD_W - 60, 1, C_BORDER);
  for (int i = 0; i < 3; i++) {
    const int32_t x = 30 + i * 124;
    s.day_label[i] = this->text(s.card, FontRole::R16, C_MUTED, i == 0 ? "High" : i == 1 ? "Low" : "Rain");
    lv_obj_set_pos(s.day_label[i], x, 198);
    s.day_value[i] = this->text(s.card, FontRole::R26M, C_TEXT, "");
    lv_obj_set_pos(s.day_value[i], x, 222);
  }
  s.emergency = this->box(s.layer, 20, H - 20 - 44, 148, 44, 0x1a0e0e, 22);
  lv_obj_set_style_border_width(s.emergency, 1, 0);
  lv_obj_set_style_border_color(s.emergency, lv_color_hex(0x3d1f1f), 0);
  lv_obj_align(this->icon(s.emergency, FontRole::ICON20, 0xb06a6a, I_ALERT), LV_ALIGN_LEFT_MID, 14, 0);
  lv_obj_align(this->text(s.emergency, FontRole::R14M, 0xb06a6a, "Emergency"), LV_ALIGN_LEFT_MID, 44, 0);
  this->on_click(s.emergency, [this]() {
    this->saver_on_ = false;
    this->open_emergency_(true);
  });
  show(s.layer, false);

  auto &cl = this->clean_;
  cl.layer = this->box(this->root_, 0, 0, W, H, 0x000000);
  lv_obj_set_clickable(cl.layer, true);  // swallow every touch while cleaning
  cl.count = this->text(cl.layer, FontRole::DIGITS, 0x5a5f68, "30");
  lv_obj_align(cl.count, LV_ALIGN_CENTER, 0, -30);
  lv_obj_t *n = this->text(cl.layer, FontRole::R18M, 0x5a5f68, "Cleaning · touches are ignored");
  lv_obj_align(n, LV_ALIGN_CENTER, 0, 70);
  show(cl.layer, false);
}

void VistaTsUi::show_screensaver() {
  this->saver_on_ = true;
  this->saver_shift_at_ = millis();
  this->dirty_();
}

void VistaTsUi::refresh_saver_() {
  auto &s = this->saver_;
  bool clean = this->clean_until_ != 0;
  show(this->clean_.layer, clean);
  if (clean)
    lv_obj_move_foreground(this->clean_.layer);

  bool on = this->saver_on_ && !clean && this->settings_.idle_show != 1;
  show(s.layer, on);
  if (!on)
    return;
  lv_obj_move_foreground(s.layer);
  bool blank = this->settings_.idle_show == 2;
  show(s.block, !blank);
  show(s.emergency, !this->panel_lost_());
  if (blank)
    return;

  const auto &m = this->backend_->model();
  std::string c = this->clock_text_(), ampm;
  size_t sp = c.find(' ');
  if (sp != std::string::npos) {
    ampm = c.substr(sp + 1);
    c = c.substr(0, sp);
  }
  set_text(s.clock, c);
  set_text(s.ampm, ampm);
  lv_obj_update_layout(s.clock);
  int32_t cw = lv_obj_get_width(s.clock);
  // With weather, the card takes the left and the clock's block the right; else the clock is centered.
  const bool weather = this->weather_known_;
  const int32_t bw = weather ? 460 : 640;
  lv_obj_set_width(s.block, bw);
  lv_obj_set_pos(s.clock, (bw - cw) / 2 - (ampm.empty() ? 0 : 30), 0);
  lv_obj_set_pos(s.ampm, (bw - cw) / 2 - 30 + cw + 12, 78);
  set_text(s.date, m.date);
  lv_obj_align(s.date, LV_ALIGN_TOP_MID, 0, 160);
  show(s.card, weather);
  if (weather) {
    const Weather &w = this->weather_;
    lv_image_set_src(s.art, &this->weather_art_[static_cast<size_t>(weather_art(w.code_now, w.is_day))]);
    set_text(s.temp, std::to_string(w.now) + "°");
    set_text(s.now, weather_name(w.code_now, w.is_day));
    set_text(s.day_value[0], std::to_string(w.high) + "°");
    set_text(s.day_value[1], std::to_string(w.low) + "°");
    set_text(s.day_label[2], precip_name(w.code_today));
    set_text(s.day_value[2], w.precip < 0 ? "—" : std::to_string(w.precip) + "%");
  }

  const Partition *p = m.partition(this->partition_names_.front().first);
  uint32_t col = C_DIM, ic = I_SHIELD;
  std::string st = "Status unknown";
  if (p != nullptr && !this->panel_lost_()) {
    if (p->state == PartitionState::ARMED || p->state == PartitionState::EXIT_DELAY) {
      col = C_RED, ic = I_SHIELD_LOCK, st = std::string("Armed ") + arm_mode_name(p->mode);
    } else {
      col = p->ready ? C_GREEN : C_ORANGE, ic = p->ready ? I_SHIELD_CHECK : I_SHIELD_ALERT;
      st = p->ready ? "Disarmed · Ready" : "Disarmed · Not ready";
    }
  }
  set_fg(s.pill_icon, col);
  set_icon(s.pill_icon, ic);
  set_text(s.pill_text, st);
  lv_obj_update_layout(s.pill_text);
  lv_obj_set_width(s.pill, 54 + lv_obj_get_width(s.pill_text) + 22);
  lv_obj_align(s.pill, LV_ALIGN_TOP_MID, 0, 214);
  size_t troubles = (m.ac_power ? 0 : 1) + (m.comm_failure ? 1 : 0) + (m.low_battery ? 1 : 0);
  for (auto &z : m.zones)
    troubles += z.state == ZoneState::TROUBLE;
  set_text(s.trouble, troubles == 0 ? "" : std::to_string(troubles) + (troubles == 1 ? " trouble" : " troubles"));
  lv_obj_align(s.trouble, LV_ALIGN_TOP_MID, 0, 284);

  // Drift by a few pixels each minute so no edge stays on the same pixels for hours. An IPS screen
  // doesn't burn in, so a few are enough.
  static const int16_t DX[] = {0, -8, 6, 8, -5, 3}, DY[] = {0, -5, 3, -2, 5, -6};
  const int32_t dx = DX[this->saver_step_], dy = DY[this->saver_step_];
  lv_obj_set_pos(s.card, 56 + dx, (H - SAVER_CARD_H) / 2 - 20 + dy);
  lv_obj_set_pos(s.block, (weather ? 512 : (W - 640) / 2) + dx, (H - 330) / 2 - 10 + dy);
}

// ======================================================================================
// Alarm silencing and "Alarm cancelled"
// ======================================================================================

// The pad's title during an alarm. On a Vista, code + Off silences a burglary alarm and disarms in
// one go. A fire or CO alarm is silenced first (code + Off, or the Silence button) and then cleared
// with the code; after the Silence button this panel took code + Off twice (Dec 2026 capture), so
// the title doesn't say how many.
std::string VistaTsUi::silence_title_(const Partition &p) {
  if (p.alarm_kind == AlarmKind::FIRE || p.alarm_kind == AlarmKind::CO)
    return p.silenced ? "Enter code to clear" : "Enter code to silence";
  return "Enter code to silence and disarm";
}

void VistaTsUi::build_cancelled_() {
  auto &c = this->cancel_;
  c.layer = this->box(this->root_, 0, HEAD_H, W, H - HEAD_H, 0x000000);
  lv_obj_set_style_bg_opa(c.layer, LV_OPA_70, 0);
  lv_obj_set_clickable(c.layer, true);
  const int32_t cw = 560, ch = 330;
  lv_obj_t *card = this->box(c.layer, (W - cw) / 2, (H - HEAD_H - ch) / 2, cw, ch, C_CARD, 18);
  lv_obj_set_style_border_width(card, 1, 0);
  lv_obj_set_style_border_color(card, lv_color_hex(C_BORDER), 0);
  lv_obj_t *badge = this->box(card, (cw - 72) / 2, 28, 72, 72, 0x293b32, 36);
  center_in(this->icon(badge, FontRole::ICON40, C_GREEN_FG, I_CHECK_CIRCLE));
  lv_obj_t *title = this->text(card, FontRole::R22M, C_TEXT, "Alarm cancelled");
  lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 116);
  c.body = this->text(card, FontRole::R16, C_SOFT, "");
  lv_obj_set_width(c.body, cw - 64);
  lv_label_set_long_mode(c.body, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_style_text_align(c.body, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(c.body, LV_ALIGN_TOP_MID, 0, 156);
  lv_obj_t *ok = this->box(card, (cw - 200) / 2, ch - 28 - 52, 200, 52, C_SEL_BG, 26);
  lv_obj_set_style_bg_color(ok, lv_color_hex(C_CTRL), LV_STATE_PRESSED);
  center_in(this->text(ok, FontRole::R18M, C_SEL_FG, "OK"));
  this->on_click(ok, [this]() {
    this->cancel_open_ = false;
    this->dirty_();
  });
  show(c.layer, false);
}

// A pop-up: shown instead of the code pad while the backend can't have the panel check a code, and when
// the panel refuses one.
void VistaTsUi::build_locked_() {
  auto &l = this->locked_;
  l.layer = this->box(this->root_, 0, HEAD_H, W, H - HEAD_H, 0x000000);
  lv_obj_set_style_bg_opa(l.layer, LV_OPA_70, 0);
  lv_obj_set_clickable(l.layer, true);
  const int32_t cw = 560, ch = 330;
  lv_obj_t *card = this->box(l.layer, (W - cw) / 2, (H - HEAD_H - ch) / 2, cw, ch, C_CARD, 18);
  lv_obj_set_style_border_width(card, 1, 0);
  lv_obj_set_style_border_color(card, lv_color_hex(C_BORDER), 0);
  lv_obj_t *badge = this->box(card, (cw - 72) / 2, 28, 72, 72, C_CTRL, 36);
  center_in(this->icon(badge, FontRole::ICON40, C_SOFT, I_LOCK));
  l.title = this->text(card, FontRole::R22M, C_TEXT, "");
  lv_obj_align(l.title, LV_ALIGN_TOP_MID, 0, 116);
  lv_obj_t *body = l.body = this->text(card, FontRole::R16, C_SOFT, "");
  lv_obj_set_width(body, cw - 64);
  lv_label_set_long_mode(body, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_style_text_align(body, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(body, LV_ALIGN_TOP_MID, 0, 156);
  lv_obj_t *ok = this->box(card, (cw - 200) / 2, ch - 28 - 52, 200, 52, C_SEL_BG, 26);
  lv_obj_set_style_bg_color(ok, lv_color_hex(C_CTRL), LV_STATE_PRESSED);
  center_in(this->text(ok, FontRole::R18M, C_SEL_FG, "OK"));
  this->on_click(ok, [this]() {
    this->refused_open_ = false;
    show(this->locked_.layer, false);
  });
  show(l.layer, false);
}

void VistaTsUi::refresh_cancelled_() {
  const auto &m = this->backend_->model();
  uint32_t total = 0;
  for (auto &p : m.partitions)
    total += p.cancels;
  if (!this->cancels_primed_) {
    // Only a new cancel opens it: not the count the screen finds at start-up.
    this->cancels_primed_ = true;
    this->cancels_seen_ = total;
  }
  if (total != this->cancels_seen_) {
    if (total > this->cancels_seen_) {
      this->cancel_open_ = true;
      this->cancel_shown_ms_ = millis();
      set_text(this->cancel_.body,
               "The system is disarmed. The panel reported the alarm as cancelled; your monitoring company "
               "may still call to check everyone is safe.");
    }
    this->cancels_seen_ = total;
  }
  // Gone after a minute, and never over an alarm.
  if (this->cancel_open_ && (millis() - this->cancel_shown_ms_ > 60000 || this->alarm_active_()))
    this->cancel_open_ = false;
  show(this->cancel_.layer, this->cancel_open_);
  if (this->cancel_open_)
    lv_obj_move_foreground(this->cancel_.layer);
}

}  // namespace vista_ts_ui
}  // namespace esphome
