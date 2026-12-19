// The Home Assistant pages: Favorites, Devices, Scenes and Cameras, in Home Assistant's tile style.
// Only the entities and cameras listed under `home_assistant:` in the YAML appear. Nothing on these
// pages is needed for the alarm; with Home Assistant away the tiles say "Unavailable" and the
// Security tile, the header and the Emergency button work as usual.

#include <algorithm>

#include "vista_ts_ui.h"
#include "ui_common.h"

#include "esphome/core/hal.h"

namespace esphome {
namespace vista_ts_ui {

static constexpr int32_t GRID_W = W - 2 * PAD_X;           // 992
static constexpr int32_t TILE_W = (GRID_W - 3 * GAP) / 4;  // 239
static constexpr int32_t TALL_H = 128, SHORT_H = 76;
static constexpr uint32_t C_OFF = 0x5f646d, C_STAR = 0xffca28;

static lv_obj_t *ha_button(VistaTsUi *ui, lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                           const std::string &label, uint32_t bg = C_CTRL, uint32_t fg = C_TEXT) {
  lv_obj_t *b = ui->box(parent, x, y, w, h, bg, h / 2);
  lv_obj_set_style_bg_color(b, lv_color_hex(0x3a3f4a), LV_STATE_PRESSED);
  center_in(ui->text(b, FontRole::R14M, fg, label));
  return b;
}

static lv_obj_t *ha_scroll(VistaTsUi *ui, lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h) {
  lv_obj_t *b = ui->box(parent, x, y, w, h, C_BG);
  lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
  lv_obj_set_scrollable(b, true);
  lv_obj_set_clickable(b, true);
  lv_obj_set_scroll_dir(b, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(b, LV_SCROLLBAR_MODE_ACTIVE);
  return b;
}

static lv_obj_t *dots_label(VistaTsUi *ui, lv_obj_t *parent, FontRole role, uint32_t color, const std::string &str,
                            int32_t x, int32_t y, int32_t w) {
  lv_obj_t *l = ui->text(parent, role, color, str);
  lv_obj_set_size(l, w, lv_font_get_line_height(lv_obj_get_style_text_font(l, LV_PART_MAIN)));
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_pos(l, x, y);
  return l;
}

static bool is_tall(const HaEntity &e) {
  return (e.kind == HaKind::LIGHT && e.dimmable) || e.kind == HaKind::LOCK || e.kind == HaKind::COVER || e.kind == HaKind::CLIMATE;
}

// ======================================================================================
// From the YAML
// ======================================================================================

void VistaTsUi::add_ha_entity(const std::string &id, const std::string &name, const std::string &area, uint8_t kind,
                              uint32_t icon, const std::string &note, int8_t arm) {
  HaEntity e;
  e.id = id;
  e.name = name;
  e.area = area;
  e.kind = static_cast<HaKind>(kind);
  e.icon = icon;
  e.note = note;
  e.arm = arm;
  this->ha_entities_.push_back(e);
}

void VistaTsUi::add_ha_camera(const std::string &id, const std::string &name, const std::string &tag,
                              const std::string &about) {
  HaCamera c;
  c.id = id;
  c.name = name;
  c.tag = tag;
  c.about = about;
  this->ha_cameras_.push_back(c);
}

void VistaTsUi::add_ha_camera_control(const std::string &camera, const std::string &entity) {
  for (auto &c : this->ha_cameras_)
    if (c.id == camera)
      c.controls.push_back(entity);
}

bool VistaTsUi::ha_up_() const {
  return this->ha_ != nullptr ? this->ha_->ha_connected() : this->backend_->model().ha_connected;
}

bool VistaTsUi::is_favorite_(const std::string &id) const {
  for (auto &f : this->favorites_)
    if (f == id)
      return true;
  return false;
}

void VistaTsUi::toggle_favorite_(const std::string &id) {
  for (auto it = this->favorites_.begin(); it != this->favorites_.end(); ++it) {
    if (*it == id) {
      this->favorites_.erase(it);
      this->dirty_();
      return;
    }
  }
  this->favorites_.push_back(id);
  this->dirty_();
}

// ======================================================================================
// Tiles
// ======================================================================================

namespace {
struct Look {
  uint32_t color, icon;
  bool tinted;
  std::string state;
};

Look look_of(const HaEntity &e, bool up) {
  Look l{C_MUTED, e.icon, false, ""};
  switch (e.kind) {
    case HaKind::LIGHT:
      l.tinted = e.on;
      l.color = e.on ? C_AMBER : C_MUTED;
      l.icon = e.icon ? e.icon : I_BULB;
      l.state = !e.on ? "Off" : e.dimmable ? "On · " + std::to_string(e.level) + " %" : "On";
      break;
    case HaKind::SWITCH:
    case HaKind::FAN:
      l.tinted = e.on;
      l.color = e.on ? C_AMBER : C_MUTED;
      l.icon = e.icon ? e.icon : (e.kind == HaKind::FAN ? I_FAN : I_SOCKET);
      l.state = e.on ? "On" : "Off";
      break;
    case HaKind::LOCK:
      l.tinted = true;
      l.color = e.on ? C_LOCKED : C_HEAT;
      l.icon = e.on ? I_LOCK : I_UNLOCK;
      l.state = e.on ? "Locked" : "Unlocked";
      break;
    case HaKind::COVER: {
      bool open = e.level > 0;
      bool blinds = e.icon == I_BLINDS;
      l.tinted = open;
      l.color = open ? (blinds ? C_BLUE : C_HEAT) : C_MUTED;
      l.icon = blinds ? (open ? I_BLINDS_OPEN : I_BLINDS) : (open ? I_GARAGE_OPEN : (e.icon ? e.icon : I_GARAGE));
      l.state = !open ? "Closed" : e.level >= 100 ? "Open" : "Open · " + std::to_string(e.level) + " %";
      break;
    }
    case HaKind::CLIMATE: {
      std::string indoor = "indoor " + std::to_string(e.current) + "°";
      l.tinted = e.hvac != HaHvac::OFF;
      l.color = e.hvac == HaHvac::HEAT ? C_HEAT : e.hvac == HaHvac::COOL ? C_BLUE : C_MUTED;
      l.icon = e.hvac == HaHvac::HEAT ? I_FIRE : e.hvac == HaHvac::COOL ? I_SNOW : I_THERMOSTAT;
      l.state = e.hvac == HaHvac::OFF ? "Off · " + indoor
                                      : std::string(e.hvac == HaHvac::HEAT ? "Heat to " : "Cool to ") +
                                            std::to_string(e.target) + "° · " + indoor;
      break;
    }
    case HaKind::SENSOR:
      l.tinted = true;
      l.color = C_BLUE;
      l.icon = e.icon ? e.icon : I_THERMO;
      l.state = e.text.empty() ? "—" : e.text;
      break;
    case HaKind::SCENE:
      l.tinted = true;
      l.color = C_PURPLE;
      l.icon = e.icon ? e.icon : I_SPARKLES;
      l.state = e.last_run.empty() ? e.note : "Ran at " + e.last_run;
      break;
  }
  if (e.no_response)
    l.state = "No response";
  if (!up) {
    l.color = C_OFF;
    l.tinted = false;
    l.state = "Unavailable";
  }
  return l;
}

// Drag state for a light's brightness bar.
struct Slider {
  VistaTsUi *ui;
  HaBackend *ha;
  std::string id;
  lv_obj_t *fill, *state;
  int32_t width;
  int pct;
};
}  // namespace

lv_obj_t *VistaTsUi::ha_tile_(lv_obj_t *parent, const HaEntity &e, int32_t x, int32_t y, int32_t w, int32_t h,
                              int mode) {
  bool up = this->ha_up_() && e.available;
  Look lk = look_of(e, up);
  lv_obj_t *t = this->box(parent, x, y, w, h, C_CARD, 16);
  lv_obj_set_style_border_width(t, 2, 0);
  bool fav = this->is_favorite_(e.id);
  uint32_t edge = mode == 1 && fav ? 0x8a6d1c : mode == 2 ? 0x30343d : C_CARD;
  lv_obj_set_style_border_color(t, lv_color_hex(edge), 0);
  if (!up)
    lv_obj_set_style_opa(t, LV_OPA_60, 0);

  bool tall = h >= TALL_H;
  int32_t bs = tall ? 44 : 40;
  int32_t by = tall ? 14 : (h - bs) / 2;
  lv_obj_t *badge = this->box(t, 14, by, bs, bs, lk.tinted ? lk.color : (up ? C_CTRL : 0x22252c), bs / 2);
  if (lk.tinted)
    lv_obj_set_style_bg_opa(badge, LV_OPA_20, 0);
  center_in(this->icon(badge, FontRole::ICON26, lk.color, lk.icon));
  int32_t tx = 14 + bs + 12, tw = w - tx - 14 - (mode != 0 ? 40 : 0);
  int32_t ty = tall ? 16 : (h - 44) / 2;
  dots_label(this, t, FontRole::R16M, up ? C_TEXT : C_MUTED, e.name, tx, ty, tw);
  lv_obj_t *state =
      dots_label(this, t, FontRole::R14,
                 up && e.no_response ? C_RED_FG
                 : up && lk.tinted && e.kind != HaKind::SENSOR && e.kind != HaKind::SCENE ? lk.color : C_MUTED, lk.state,
                 tx, ty + 24, tw);

  std::string id = e.id;
  if (mode == 1) {
    // Choosing favorites: a star on each tile and nothing else reacts.
    lv_obj_t *star = this->box(t, w - 14 - 34, 12, 34, 34, fav ? 0x3a3214 : C_CTRL, 17);
    center_in(this->icon(star, FontRole::ICON20, fav ? C_STAR : C_MUTED, fav ? I_STAR : I_STAR_OUTLINE));
    this->on_click(star, [this, id]() { this->toggle_favorite_(id); });
    return t;
  }
  if (mode == 2) {
    lv_obj_t *x_btn = this->box(t, w - 14 - 34, 12, 34, 34, C_CTRL, 17);
    center_in(this->icon(x_btn, FontRole::ICON20, C_SOFT, I_CLOSE));
    this->on_click(x_btn, [this, id]() { this->toggle_favorite_(id); });
    return t;
  }
  if (!up)
    return t;

  HaBackend *ha = this->ha_;
  int32_t cy = h - 14 - 36;  // controls row
  switch (e.kind) {
    case HaKind::LIGHT: {
      if (!e.dimmable) {
        // On and off only: the whole tile is the switch.
        lv_obj_set_style_bg_color(t, lv_color_hex(0x252932), LV_STATE_PRESSED);
        this->on_click(t, [ha, id]() { ha->command(id, HaCommand::TOGGLE); });
        break;
      }
      this->on_click(badge, [ha, id]() { ha->command(id, HaCommand::TOGGLE); });
      int32_t sw = w - 28;
      lv_obj_t *track = this->box(t, 14, h - 14 - 30, sw, 30, 0x3a3f4a, 15);
      lv_obj_t *fill = this->box(track, 0, 0, e.on ? sw * e.level / 100 : 0, 30, C_AMBER, 15);
      lv_obj_set_style_bg_opa(fill, LV_OPA_60, 0);
      lv_obj_set_clickable(track, true);
      auto *ctx = new Slider{this, ha, id, fill, state, sw, e.level};
      auto cb = [](lv_event_t *ev) {
        auto *c = static_cast<Slider *>(lv_event_get_user_data(ev));
        lv_event_code_t code = lv_event_get_code(ev);
        if (code == LV_EVENT_DELETE) {
          delete c;
          return;
        }
        if (code == LV_EVENT_RELEASED) {
          c->ha->command(c->id, HaCommand::SET_LEVEL, c->pct);
          return;
        }
        lv_point_t pt;
        lv_indev_get_point(lv_indev_active(), &pt);
        lv_area_t a;
        lv_obj_get_coords(static_cast<lv_obj_t *>(lv_event_get_target(ev)), &a);
        int pct = (pt.x - a.x1) * 100 / c->width;
        pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
        c->pct = pct;
        lv_obj_set_width(c->fill, c->width * pct / 100);
        lv_label_set_text(c->state, pct == 0 ? "Off" : ("On · " + std::to_string(pct) + " %").c_str());
      };
      lv_obj_add_event_cb(track, cb, LV_EVENT_PRESSING, ctx);
      lv_obj_add_event_cb(track, cb, LV_EVENT_RELEASED, ctx);
      lv_obj_add_event_cb(track, cb, LV_EVENT_DELETE, ctx);
      break;
    }
    case HaKind::SWITCH:
    case HaKind::FAN:
      lv_obj_set_style_bg_color(t, lv_color_hex(0x252932), LV_STATE_PRESSED);
      this->on_click(t, [ha, id]() { ha->command(id, HaCommand::TOGGLE); });
      break;
    case HaKind::SCENE:
      lv_obj_set_style_bg_color(t, lv_color_hex(0x262139), LV_STATE_PRESSED);
      this->on_click(t, [this, id]() { this->run_scene_(id); });
      break;
    case HaKind::LOCK: {
      // Unlocking takes a second tap; locking doesn't.
      bool confirm = e.on && this->unlock_confirm_ == id;
      lv_obj_t *b = ha_button(this, t, 14, cy, w - 28, 36,
                              !e.on     ? "Lock"
                              : confirm ? "Tap again to unlock"
                                        : "Unlock",
                              confirm ? 0x3a2418 : C_CTRL, confirm ? C_HEAT : C_TEXT);
      bool locked = e.on;
      this->on_click(b, [this, ha, id, locked]() {
        if (!locked) {
          ha->command(id, HaCommand::LOCK);
        } else if (this->unlock_confirm_ == id) {
          this->unlock_confirm_.clear();
          ha->command(id, HaCommand::UNLOCK);
        } else {
          this->unlock_confirm_ = id;
        }
        this->dirty_();
      });
      break;
    }
    case HaKind::COVER: {
      int32_t bw = (w - 28 - 8) / 2;
      lv_obj_t *o = ha_button(this, t, 14, cy, bw, 36, "Open");
      lv_obj_t *c = ha_button(this, t, 14 + bw + 8, cy, bw, 36, "Close");
      this->on_click(o, [ha, id]() { ha->command(id, HaCommand::OPEN); });
      this->on_click(c, [ha, id]() { ha->command(id, HaCommand::CLOSE); });
      break;
    }
    case HaKind::CLIMATE: {
      static const char *const MODES[] = {"Off", "Heat", "Cool"};
      static const HaHvac ORDER[] = {HaHvac::HEAT, HaHvac::COOL, HaHvac::OFF};
      for (int i = 0; i < 3; i++) {
        HaHvac md = ORDER[i];
        bool on = md == e.hvac;
        lv_obj_t *chip = ha_button(this, t, 14 + i * 80, cy, 72, 36, MODES[static_cast<int>(md)],
                                   on ? 0x3a2a24 : C_CTRL, on ? lk.color : C_SOFT);
        this->on_click(chip, [ha, id, md]() { ha->command(id, HaCommand::SET_MODE, static_cast<int>(md)); });
      }
      if (e.hvac != HaHvac::OFF) {
        int16_t target = e.target;
        lv_obj_t *minus = this->box(t, w - 14 - 152, cy, 44, 36, C_CTRL, 18);
        center_in(this->icon(minus, FontRole::ICON20, C_TEXT, I_MINUS));
        lv_obj_t *val = this->text(t, FontRole::R18M, C_TEXT, std::to_string(target) + "°");
        lv_obj_align(val, LV_ALIGN_TOP_RIGHT, -14 - 54, cy + 6);
        lv_obj_t *plus = this->box(t, w - 14 - 44, cy, 44, 36, C_CTRL, 18);
        center_in(this->icon(plus, FontRole::ICON20, C_TEXT, I_PLUS));
        this->on_click(minus, [ha, id, target]() { ha->command(id, HaCommand::SET_TARGET, target - 1); });
        this->on_click(plus, [ha, id, target]() { ha->command(id, HaCommand::SET_TARGET, target + 1); });
      }
      break;
    }
    default:
      break;
  }
  return t;
}

int32_t VistaTsUi::ha_grid_(lv_obj_t *parent, const std::vector<const HaEntity *> &list, int32_t y, int mode,
                            int start_col) {
  int col = start_col;
  int32_t row_h = start_col > 0 ? TALL_H : 0;
  for (auto *e : list) {
    int span = e->kind == HaKind::CLIMATE ? 2 : 1;
    int32_t h = is_tall(*e) ? TALL_H : SHORT_H;
    if (col + span > 4) {
      y += row_h + GAP;
      col = 0;
      row_h = 0;
    }
    this->ha_tile_(parent, *e, col * (TILE_W + GAP), y, span * TILE_W + (span - 1) * GAP, h, mode);
    col += span;
    row_h = h > row_h ? h : row_h;
  }
  if (col > 0)
    y += row_h + GAP;
  return y;
}

// Tall tiles first, then the short ones, so rows line up.
static std::vector<const HaEntity *> tall_first(std::vector<const HaEntity *> list) {
  std::stable_sort(list.begin(), list.end(),
                   [](const HaEntity *a, const HaEntity *b) { return is_tall(*a) && !is_tall(*b); });
  return list;
}

// ======================================================================================
// Devices
// ======================================================================================

void VistaTsUi::build_devices_() {
  auto &d = this->dev_;
  d.page = this->box(this->root_, 0, 0, W, H, C_BG);
  lv_obj_set_style_bg_opa(d.page, LV_OPA_TRANSP, 0);
  d.chips = this->box(d.page, PAD_X, TOP, GRID_W - 190, 44, C_BG);
  lv_obj_set_style_bg_opa(d.chips, LV_OPA_TRANSP, 0);
  lv_obj_set_scrollable(d.chips, true);
  lv_obj_set_clickable(d.chips, true);
  lv_obj_set_scroll_dir(d.chips, LV_DIR_HOR);
  lv_obj_set_scrollbar_mode(d.chips, LV_SCROLLBAR_MODE_OFF);
  // Area chips, in the order the YAML first names each area.
  std::vector<std::string> areas{"All"};
  for (auto &e : this->ha_entities_) {
    if (e.kind == HaKind::SCENE && e.arm >= 0)
      continue;  // arming scenes live on the Scenes page only
    bool seen = false;
    for (auto &a : areas)
      seen |= a == e.area;
    if (!seen)
      areas.push_back(e.area);
  }
  int32_t x = 0;
  for (auto &a : areas) {
    lv_obj_t *l = this->text(d.chips, FontRole::R14M, C_SOFT, a);
    lv_obj_update_layout(l);
    int32_t cw = lv_obj_get_width(l) + 36;
    lv_obj_t *c = this->box(d.chips, x, 2, cw, 40, C_BG, 20);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_parent(l, c);
    center_in(l);
    std::string area = a;
    this->on_click(c, [this, area]() {
      this->area_ = area;
      this->dirty_();
    });
    x += cw + 8;
  }
  d.pick = ha_button(this, d.page, W - PAD_X - 178, TOP + 2, 178, 40, "Choose favorites");
  this->on_click(d.pick, [this]() {
    this->picking_ = !this->picking_;
    this->dirty_();
  });
  d.grid = ha_scroll(this, d.page, PAD_X, TOP + 56, GRID_W, BODY_H - 56);
}

void VistaTsUi::refresh_devices_() {
  auto &d = this->dev_;
  for (uint32_t i = 0; i < lv_obj_get_child_count(d.chips); i++) {
    lv_obj_t *c = lv_obj_get_child(d.chips, i);
    lv_obj_t *l = lv_obj_get_child(c, 0);
    bool on = this->area_ == lv_label_get_text(l);
    set_bg(c, on ? C_SEL_BG : C_BG);
    lv_obj_set_style_bg_opa(c, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(on ? C_SEL_BG : C_BORDER), 0);
    set_fg(l, on ? C_SEL_FG : C_SOFT);
  }
  set_text(lv_obj_get_child(d.pick, 0), this->picking_ ? "Done" : "Choose favorites");
  set_bg(d.pick, this->picking_ ? C_SEL_BG : C_CTRL);
  set_fg(lv_obj_get_child(d.pick, 0), this->picking_ ? C_SEL_FG : C_TEXT);
  show(d.pick, this->ha_ != nullptr && !this->ha_entities_.empty());

  std::string key = std::to_string(this->ha_ ? this->ha_->ha_version() : 0) + this->area_ + "/" +
                    std::to_string(this->picking_) + std::to_string(this->ha_up_()) + this->unlock_confirm_ + "/";
  for (auto &f : this->favorites_)
    key += f + ",";
  if (key == this->dev_key_)
    return;
  this->dev_key_ = key;
  int32_t sy = lv_obj_get_scroll_y(d.grid);
  lv_obj_clean(d.grid);
  int32_t y = 0;
  auto note = [&](const std::string &str, uint32_t color) {
    lv_obj_t *l = this->text(d.grid, FontRole::R14, color, str);
    lv_obj_set_width(l, GRID_W - 20);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(l, 2, y);
    lv_obj_update_layout(l);
    y += lv_obj_get_height(l) + 12;
  };
  if (this->ha_ == nullptr || this->ha_->entities().empty()) {
    note("No devices are listed. Add the ones you want under home_assistant: in the YAML; nothing else from Home "
         "Assistant appears here.",
         C_MUTED);
    return;
  }
  if (!this->ha_up_())
    note("Home Assistant isn't reachable, so these can't be switched. The alarm works as usual.", C_ORANGE_FG);
  else if (this->picking_)
    note("Tap a star to add a device to Favorites or take it off. They're kept on this screen.", C_SEL_FG);
  std::vector<std::string> areas;
  for (auto &e : this->ha_->entities()) {
    if (e.kind == HaKind::SCENE && e.arm >= 0)
      continue;
    bool seen = false;
    for (auto &a : areas)
      seen |= a == e.area;
    if (!seen && (this->area_ == "All" || this->area_ == e.area))
      areas.push_back(e.area);
  }
  int mode = this->picking_ ? 1 : 0;
  for (auto &a : areas) {
    std::vector<const HaEntity *> list;
    for (auto &e : this->ha_->entities())
      if (e.area == a && !(e.kind == HaKind::SCENE && e.arm >= 0))
        list.push_back(&e);
    lv_obj_set_pos(this->text(d.grid, FontRole::R14M, C_MUTED, a + " · " + std::to_string(list.size())), 2, y);
    y += 26;
    y = this->ha_grid_(d.grid, tall_first(list), y, mode) + 6;
  }
  lv_obj_update_layout(d.grid);
  lv_obj_scroll_to_y(d.grid, sy, LV_ANIM_OFF);
}

// ======================================================================================
// Favorites
// ======================================================================================

void VistaTsUi::build_favorites_() {
  auto &f = this->fav_;
  f.page = this->box(this->root_, 0, 0, W, H, C_BG);
  lv_obj_set_style_bg_opa(f.page, LV_OPA_TRANSP, 0);
  f.note = dots_label(this, f.page, FontRole::R14, C_MUTED, "", PAD_X + 2, TOP + 13, GRID_W - 330);
  f.edit = ha_button(this, f.page, W - PAD_X - 110, TOP + 2, 110, 40, "Edit");
  this->on_click(f.edit, [this]() {
    this->fav_edit_ = !this->fav_edit_;
    this->dirty_();
  });
  f.add = ha_button(this, f.page, W - PAD_X - 110 - 10 - 178, TOP + 2, 178, 40, "+ Add favorite");
  this->on_click(f.add, [this]() {
    this->go_(Page::DEVICES);
    this->picking_ = true;
    this->area_ = "All";
  });
  f.grid = ha_scroll(this, f.page, PAD_X, TOP + 56, GRID_W, BODY_H - 56);
}

void VistaTsUi::security_shortcut_(int mode) {
  this->select_partition_(this->partition_names_.front().first);
  this->go_(Page::SECURITY);
  const Partition *p = this->active_partition_();
  if (mode >= 0) {
    this->pad_mode_ = static_cast<ArmMode>(mode);
    this->start_pad_(PadAction::ARM);
  } else {
    this->start_pad_(p != nullptr && p->state == PartitionState::EXIT_DELAY ? PadAction::CANCEL_ARMING
                                                                            : PadAction::DISARM);
  }
}

void VistaTsUi::refresh_favorites_() {
  auto &f = this->fav_;
  const auto &m = this->backend_->model();
  uint8_t home = this->partition_names_.front().first;
  const Partition *p = m.partition(home);
  bool up = this->ha_up_();
  set_text(f.note, this->fav_edit_ ? "Tap × to take a tile off Favorites. Devices stay on the Devices page."
                   : up            ? "Tap a tile's circle to switch it. The Security tile works without Home Assistant."
                                   : "Home Assistant isn't reachable. The Security tile still works.");
  set_fg(f.note, up || this->fav_edit_ ? C_MUTED : C_ORANGE_FG);
  set_text(lv_obj_get_child(f.edit, 0), this->fav_edit_ ? "Done" : "Edit");
  set_bg(f.edit, this->fav_edit_ ? C_SEL_BG : C_CTRL);
  show(f.add, this->ha_ != nullptr && !this->fav_edit_);
  show(f.edit, this->ha_ != nullptr);

  std::string key = std::to_string(this->ha_ ? this->ha_->ha_version() : 0) + "/" + std::to_string(up) +
                    std::to_string(this->fav_edit_) + this->unlock_confirm_ + "/";
  for (auto &id : this->favorites_)
    key += id + ",";
  if (p != nullptr)
    key += std::to_string(static_cast<int>(p->state)) + std::to_string(static_cast<int>(p->mode)) +
           std::to_string(p->ready) + std::to_string(this->panel_lost_());
  if (key == this->fav_key_)
    return;
  this->fav_key_ = key;
  lv_obj_clean(f.grid);

  // The Security tile: always first, never removed, talks only to the panel.
  int32_t sw = 2 * TILE_W + GAP;
  lv_obj_t *s = this->box(f.grid, 0, 0, sw, TALL_H, C_CARD, 16);
  uint32_t col = C_DIM, ic = I_SHIELD;
  std::string st = "Status unknown";
  if (p != nullptr && !this->panel_lost_()) {
    switch (p->state) {
      case PartitionState::ALARM:
        col = C_RED, ic = I_SHIELD_ALERT, st = "Alarm";
        break;
      case PartitionState::ARMED:
        col = C_RED, ic = I_SHIELD_LOCK, st = std::string("Armed ") + arm_mode_name(p->mode);
        break;
      case PartitionState::EXIT_DELAY:
        col = C_ORANGE, ic = I_EXIT, st = std::string("Arming ") + arm_mode_name(p->mode);
        break;
      case PartitionState::ENTRY_DELAY:
        col = C_ORANGE, ic = I_SHIELD_ALERT, st = "Entry delay";
        break;
      default:
        col = p->ready ? C_GREEN : C_ORANGE, ic = p->ready ? I_SHIELD_CHECK : I_SHIELD_ALERT;
        st = p->ready ? "Disarmed · ready to arm" : "Disarmed · not ready";
    }
  }
  lv_obj_t *b = this->box(s, 14, 14, 44, 44, col, 22);
  lv_obj_set_style_bg_opa(b, LV_OPA_20, 0);
  center_in(this->icon(b, FontRole::ICON26, col, ic));
  std::string name = this->partition_name_(home);
  lv_obj_set_pos(this->text(s, FontRole::R16M, C_TEXT, "Security" + (name.empty() ? "" : " · " + name)), 70, 16);
  lv_obj_set_pos(this->text(s, FontRole::R14, col == C_DIM ? C_MUTED : col, st), 70, 40);
  lv_obj_t *tag = this->box(s, sw - 14 - 150, 14, 150, 26, C_CTRL, 13);
  center_in(this->text(tag, FontRole::R12, C_MUTED, "Works without HA"));
  if (p != nullptr && !this->panel_lost_() && !this->fav_edit_) {
    std::vector<std::pair<std::string, int>> btns;
    if (p->state == PartitionState::DISARMED) {
      for (int md = 0; md < 3; md++)
        if (this->arm_modes_ & (1 << md))
          btns.push_back({std::string("Arm ") + arm_mode_name(static_cast<ArmMode>(md)), md});
    } else if (p->state != PartitionState::ENTRY_DELAY) {
      btns.push_back({p->state == PartitionState::EXIT_DELAY ? "Cancel arming" : "Disarm", -1});
    }
    int32_t n = btns.size();
    for (int32_t i = 0; i < n; i++) {
      int32_t bw = (sw - 28 - (n - 1) * 8) / n;
      lv_obj_t *bt = ha_button(this, s, 14 + i * (bw + 8), TALL_H - 14 - 36, bw, 36, btns[i].first, C_SEL_BG, C_SEL_FG);
      int md = btns[i].second;
      this->on_click(bt, [this, md]() { this->security_shortcut_(md); });
    }
  }

  std::vector<const HaEntity *> list;
  if (this->ha_ != nullptr)
    for (auto &id : this->favorites_)
      if (const HaEntity *e = this->ha_->entity(id))
        list.push_back(e);
  int32_t y = this->ha_grid_(f.grid, list, 0, this->fav_edit_ ? 2 : 0, 2);
  if (list.empty() && this->ha_ != nullptr) {
    lv_obj_t *l = this->text(f.grid, FontRole::R14, C_MUTED, "No favorites yet. Use + Add favorite to pick some.");
    lv_obj_set_pos(l, sw + GAP + 6, 52);
  }
  (void) y;
}

// ======================================================================================
// Scenes
// ======================================================================================

void VistaTsUi::build_scenes_() {
  auto &s = this->scn_;
  s.page = this->box(this->root_, 0, 0, W, H, C_BG);
  lv_obj_set_style_bg_opa(s.page, LV_OPA_TRANSP, 0);
  s.grid = ha_scroll(this, s.page, PAD_X, TOP, GRID_W, BODY_H);
}

void VistaTsUi::refresh_scenes_() {
  auto &s = this->scn_;
  bool up = this->ha_up_();
  std::string key = std::to_string(this->ha_ ? this->ha_->ha_version() : 0) + "/" + std::to_string(up) +
                    this->scene_pending_ + "/" + this->scene_msg_;
  if (key == this->scn_key_)
    return;
  this->scn_key_ = key;
  int32_t sy = lv_obj_get_scroll_y(s.grid);
  lv_obj_clean(s.grid);
  int32_t y = 0;
  std::string note = !this->scene_msg_.empty() ? this->scene_msg_
                     : !up ? "Home Assistant isn't reachable, so scenes can't run. Arming and disarming still work "
                             "from Security."
                           : "";
  if (!note.empty()) {
    lv_obj_t *l = this->text(s.grid, FontRole::R16, up ? C_PURPLE : C_ORANGE_FG, note);
    lv_obj_set_width(l, GRID_W - 20);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(l, 2, 0);
    lv_obj_update_layout(l);
    y = lv_obj_get_height(l) + 14;
  }
  std::vector<std::string> areas;
  if (this->ha_ != nullptr)
    for (auto &e : this->ha_->entities()) {
      if (e.kind != HaKind::SCENE)
        continue;
      bool seen = false;
      for (auto &a : areas)
        seen |= a == e.area;
      if (!seen)
        areas.push_back(e.area);
    }
  if (areas.empty()) {
    lv_obj_set_pos(
        this->text(s.grid, FontRole::R14, C_MUTED, "No scenes are listed. Add them under home_assistant: in the YAML."),
        2, y);
    return;
  }
  for (auto &a : areas) {
    std::vector<const HaEntity *> list;
    for (auto &e : this->ha_->entities())
      if (e.kind == HaKind::SCENE && e.area == a)
        list.push_back(&e);
    lv_obj_set_pos(this->text(s.grid, FontRole::R14M, C_MUTED, a + " · " + std::to_string(list.size())), 2, y);
    y += 26;
    for (size_t i = 0; i < list.size(); i++) {
      const HaEntity &e = *list[i];
      if (i > 0 && i % 4 == 0)
        y += TALL_H + GAP;
      bool ok = up && e.available;
      bool running = this->scene_pending_ == e.id;
      lv_obj_t *t = this->box(s.grid, (i % 4) * (TILE_W + GAP), y, TILE_W, TALL_H, running ? 0x262139 : C_CARD, 16);
      lv_obj_set_style_border_width(t, 2, 0);
      lv_obj_set_style_border_color(t, lv_color_hex(running ? 0x5e4f8c : C_CARD), 0);
      if (!ok)
        lv_obj_set_style_opa(t, LV_OPA_60, 0);
      uint32_t col = ok ? C_PURPLE : C_OFF;
      lv_obj_t *b = this->box(t, 16, 16, 52, 52, ok ? 0x2b2540 : 0x22252c, 26);
      center_in(this->icon(b, FontRole::ICON26, col, e.icon ? e.icon : I_SPARKLES));
      if (e.arm >= 0) {
        lv_obj_t *tag = this->box(t, TILE_W - 16 - 96, 16, 96, 26, 0x3a1d1d, 13);
        center_in(this->text(tag, FontRole::R12M, C_RED_FG,
                             std::string("Arms ") + arm_mode_name(static_cast<ArmMode>(e.arm))));
      }
      dots_label(this, t, FontRole::R18M, ok ? C_TEXT : C_MUTED, e.name, 16, 78, TILE_W - 32);
      std::string sub = !ok                   ? (e.arm >= 0 ? "Unavailable · arm from Security" : "Unavailable")
                        : running             ? "Waiting for the panel to arm…"
                        : !e.last_run.empty() ? "Last run " + e.last_run
                                              : e.note;
      dots_label(this, t, FontRole::R14, running || !e.last_run.empty() ? C_PURPLE : C_MUTED, sub, 16, 102,
                 TILE_W - 32);
      if (ok) {
        lv_obj_set_style_bg_color(t, lv_color_hex(0x262139), LV_STATE_PRESSED);
        std::string id = e.id;
        this->on_click(t, [this, id]() { this->run_scene_(id); });
      }
    }
    y += TALL_H + GAP + 6;
  }
  lv_obj_update_layout(s.grid);
  lv_obj_scroll_to_y(s.grid, sy, LV_ANIM_OFF);
}

// A scene that arms: the touchscreen arms the panel itself with the code typed here (the code never
// goes to Home Assistant), and the scene runs only once the panel has armed.
void VistaTsUi::run_scene_(const std::string &id) {
  const HaEntity *e = this->ha_ != nullptr ? this->ha_->entity(id) : nullptr;
  if (e == nullptr || !this->ha_up_() || !e->available)
    return;
  if (e->arm < 0) {
    this->ha_->command(id, HaCommand::RUN);
    this->scene_msg_.clear();
    return;
  }
  if (!this->scene_pending_.empty())
    return;
  const Partition *p = this->backend_->model().partition(this->partition_names_.front().first);
  if (p == nullptr || this->panel_lost_()) {
    this->scene_msg_ = e->name + ": no contact with the panel, so nothing ran.";
  } else if (p->state != PartitionState::DISARMED) {
    this->ha_->command(id, HaCommand::RUN);
    this->scene_msg_ = e->name + " ran. Security was already armed or arming, so it was left as it is.";
  } else if (!p->ready) {
    this->nr_scene_ = id;
  } else {
    ArmMode am = static_cast<ArmMode>(e->arm);
    this->ask_code_(e->name + ": enter code to arm " + arm_mode_name(am),
                    "The panel arms first and the scene runs once it has. Your code goes only to the panel.",
                    [this, id](const char *code) { this->scene_arm_(id, code, false); });
  }
  this->dirty_();
}

void VistaTsUi::scene_arm_(const std::string &id, const char *code, bool bypass) {
  const HaEntity *e = this->ha_ != nullptr ? this->ha_->entity(id) : nullptr;
  if (e == nullptr || e->arm < 0)
    return;
  uint8_t part = this->partition_names_.front().first;
  const auto &m = this->backend_->model();
  this->scene_refusal_base_ = m.code_refusals;
  this->scene_bypassed_ = 0;
  if (bypass) {
    std::vector<uint16_t> zones;
    for (auto &z : m.zones)
      if (z.partition == part && z.state == ZoneState::OPEN && z.bypassable())
        zones.push_back(z.number);
    this->scene_bypassed_ = zones.size();
    this->backend_->bypass(part, zones, code);
  }
  this->backend_->arm(part, static_cast<ArmMode>(e->arm), false, code);
  this->scene_pending_ = id;
  this->scene_part_ = part;
  this->scene_deadline_ = millis() + 10000;
  this->scene_msg_.clear();
  this->dirty_();
}

void VistaTsUi::scene_loop_() {
  if (this->scene_pending_.empty())
    return;
  const auto &m = this->backend_->model();
  const Partition *p = m.partition(this->scene_part_);
  const HaEntity *e = this->ha_ != nullptr ? this->ha_->entity(this->scene_pending_) : nullptr;
  std::string name = e != nullptr ? e->name : "Scene";
  if (p != nullptr && (p->state == PartitionState::EXIT_DELAY || p->state == PartitionState::ARMED)) {
    if (this->ha_ != nullptr)
      this->ha_->command(this->scene_pending_, HaCommand::RUN);
    this->scene_msg_ = name + ": armed " + arm_mode_name(p->mode) +
                       (this->scene_bypassed_ ? ", " + std::to_string(this->scene_bypassed_) + " bypassed" : "") +
                       ". The scene is running.";
  } else if (m.code_refusals != this->scene_refusal_base_) {
    this->scene_msg_ = name + ": the panel didn't accept the code. Nothing ran.";
  } else if (static_cast<int32_t>(millis() - this->scene_deadline_) >= 0) {
    this->scene_msg_ = name + ": the panel didn't arm. Nothing ran.";
  } else {
    return;
  }
  this->scene_pending_.clear();
  this->dirty_();
}

// ======================================================================================
// Not ready: Bypass & arm, for a scene that arms
// ======================================================================================

void VistaTsUi::build_not_ready_() {
  auto &n = this->nr_;
  n.layer = this->box(this->root_, 0, HEAD_H, W, H - HEAD_H, 0x000000);
  lv_obj_set_style_bg_opa(n.layer, LV_OPA_70, 0);
  lv_obj_set_clickable(n.layer, true);
  int32_t cw = 600, ch = 420;
  n.card = this->box(n.layer, (W - cw) / 2, (H - HEAD_H - ch) / 2, cw, ch, C_CARD, 18);
  lv_obj_set_style_border_width(n.card, 1, 0);
  lv_obj_set_style_border_color(n.card, lv_color_hex(C_BORDER), 0);
  n.title = dots_label(this, n.card, FontRole::R22M, C_TEXT, "", 28, 24, cw - 56);
  n.sub = dots_label(this, n.card, FontRole::R16, C_MUTED, "", 28, 60, cw - 56);
  n.list = this->box(n.card, 28, 100, cw - 56, 160, C_CARD);
  n.note = this->text(n.card, FontRole::R14, C_MUTED, "");
  lv_obj_set_width(n.note, cw - 56);
  lv_label_set_long_mode(n.note, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_pos(n.note, 28, 270);
  lv_obj_t *cancel = ha_button(this, n.card, 28, ch - 28 - 48, 180, 48, "Cancel");
  this->on_click(cancel, [this]() {
    this->nr_scene_.clear();
    this->dirty_();
  });
  n.bypass = ha_button(this, n.card, cw - 28 - 220, ch - 28 - 48, 220, 48, "Bypass & arm", C_SEL_BG, C_SEL_FG);
  this->on_click(n.bypass, [this]() {
    std::string id = this->nr_scene_;
    this->nr_scene_.clear();
    const HaEntity *e = this->ha_ != nullptr ? this->ha_->entity(id) : nullptr;
    if (e == nullptr)
      return;
    this->ask_code_(e->name + ": enter code to bypass and arm",
                    "Bypasses the open zones, arms, then runs the scene. Your code goes only to the panel.",
                    [this, id](const char *code) { this->scene_arm_(id, code, true); });
  });
  show(n.layer, false);
}

void VistaTsUi::refresh_not_ready_() {
  auto &n = this->nr_;
  const HaEntity *e = this->ha_ != nullptr && !this->nr_scene_.empty() ? this->ha_->entity(this->nr_scene_) : nullptr;
  show(n.layer, e != nullptr);
  if (e == nullptr)
    return;
  lv_obj_move_foreground(n.layer);
  const auto &m = this->backend_->model();
  uint8_t part = this->partition_names_.front().first;
  std::vector<const Zone *> open;
  bool blocked = false;
  for (auto &z : m.zones) {
    if (z.partition != part || z.state != ZoneState::OPEN)
      continue;
    open.push_back(&z);
    blocked |= !z.bypassable();
  }
  set_text(n.title, e->name + ": not ready to arm " + arm_mode_name(static_cast<ArmMode>(e->arm)));
  set_text(n.sub, std::to_string(open.size()) + (open.size() == 1 ? " zone is open." : " zones are open.") +
                      " Nothing has run yet.");
  lv_obj_clean(n.list);
  for (size_t i = 0; i < open.size() && i < 4; i++) {
    lv_obj_t *r = this->box(n.list, 0, i * 40, 544, 36, C_CTRL, 10);
    this->box(r, 14, 13, 10, 10, C_ORANGE, 5);
    lv_obj_align(this->text(r, FontRole::R16, C_TEXT, open[i]->name + " · zone " + std::to_string(open[i]->number)),
                 LV_ALIGN_LEFT_MID, 36, 0);
    lv_obj_align(this->text(r, FontRole::R14M, C_ORANGE_FG, open[i]->bypassable() ? "Open" : "Open · can't bypass"),
                 LV_ALIGN_RIGHT_MID, -14, 0);
  }
  if (open.size() > 4)
    lv_obj_set_pos(this->text(n.list, FontRole::R14, C_MUTED, "And " + std::to_string(open.size() - 4) + " more"), 14,
                   4 * 40);
  set_text(n.note, blocked ? "A fire or CO zone is open. Those are never bypassed, so this scene can't arm until it "
                             "closes."
                           : "Bypassed zones are not protected until you disarm. Fire and CO zones are never "
                             "bypassed.");
  show(n.bypass, !blocked && !open.empty());
}

// ======================================================================================
// Cameras
// ======================================================================================

namespace {
// Stand-in pictures until Phase 7 fetches real snapshots: simple shapes, clearly not footage.
struct Shape {
  uint8_t x, y, w, h;  // on a 160 × 80 grid
  bool lit;
};
const uint32_t SKY[] = {0x1d2733, 0x18212b, 0x1c1e22, 0x141c26};
const uint32_t GROUND[] = {0x2b2a26, 0x26282b, 0x24262a, 0x1d2620};
const uint32_t LINE[] = {0x9fb3c8, 0x8b9cae, 0xa3a8b0, 0x7f9a86};
const Shape SHAPES[4][5] = {
    {{20, 20, 50, 50, false}, {30, 32, 16, 38, true}, {56, 34, 10, 12, false}, {118, 36, 3, 34, false}, {0}},
    {{10, 22, 28, 18, false}, {120, 24, 30, 16, false}, {60, 52, 28, 10, true}, {0}, {0}},
    {{10, 10, 140, 52, false}, {20, 24, 60, 38, false}, {100, 30, 36, 20, true}, {0}, {0}},
    {{60, 44, 40, 28, false}, {60, 50, 40, 4, true}, {18, 26, 4, 18, false}, {128, 20, 4, 24, false}, {0}},
};
}  // namespace

static void draw_picture(VistaTsUi *ui, lv_obj_t *parent, int idx, int32_t w, int32_t h, bool dim) {
  idx %= 4;
  lv_obj_t *pic = ui->box(parent, 0, 0, w, h, SKY[idx], 14);
  lv_obj_set_style_clip_corner(pic, true, 0);
  ui->box(pic, 0, h * 55 / 100, w, h - h * 55 / 100, GROUND[idx]);
  for (auto &s : SHAPES[idx]) {
    if (s.w == 0)
      continue;
    lv_obj_t *o = ui->box(pic, s.x * w / 160, s.y * h / 80, s.w * w / 160, s.h * h / 80, LINE[idx], 2);
    if (s.lit) {
      set_bg(o, 0xffd68c);
      lv_obj_set_style_bg_opa(o, LV_OPA_40, 0);
    } else {
      lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_width(o, 2, 0);
      lv_obj_set_style_border_color(o, lv_color_hex(LINE[idx]), 0);
    }
  }
  if (dim)
    lv_obj_set_style_opa(pic, LV_OPA_20, 0);
}

static lv_obj_t *pill(VistaTsUi *ui, lv_obj_t *parent, const std::string &str, uint32_t bg, uint32_t fg) {
  lv_obj_t *l = ui->text(parent, FontRole::R12M, fg, str);
  lv_obj_update_layout(l);
  lv_obj_t *p = ui->box(parent, 0, 0, lv_obj_get_width(l) + 20, 24, bg, 12);
  lv_obj_set_style_bg_opa(p, LV_OPA_80, 0);
  lv_obj_set_parent(l, p);
  center_in(l);
  return p;
}

void VistaTsUi::build_cameras_() {
  auto &c = this->cam_;
  c.page = this->box(this->root_, 0, 0, W, H, C_BG);
  lv_obj_set_style_bg_opa(c.page, LV_OPA_TRANSP, 0);
  c.grid = ha_scroll(this, c.page, PAD_X, TOP, GRID_W, BODY_H);
  c.detail = this->box(c.page, PAD_X, TOP, GRID_W, BODY_H, C_BG);
  lv_obj_set_style_bg_opa(c.detail, LV_OPA_TRANSP, 0);
}

void VistaTsUi::refresh_cameras_() {
  auto &c = this->cam_;
  bool up = this->ha_up_();
  const std::vector<HaCamera> *cams = this->ha_ != nullptr ? &this->ha_->cameras() : nullptr;
  int n = cams != nullptr ? cams->size() : 0;
  if (!up || this->cam_open_ >= n)
    this->cam_open_ = -1;
  bool grid = this->cam_open_ < 0;
  show(c.grid, grid);
  show(c.detail, !grid);

  std::string key = std::to_string(up) + "/" + std::to_string(this->cam_open_) + "/" +
                    std::to_string(this->ha_ ? this->ha_->ha_version() : 0) + this->unlock_confirm_;
  if (cams != nullptr)
    for (auto &cam : *cams)
      key += cam.motion + (cam.updated.empty() ? "-," : "+,");
  if (key != this->cam_key_) {
    this->cam_key_ = key;
    lv_obj_clean(c.grid);
    lv_obj_clean(c.detail);
    c.updated.clear();
    if (n == 0) {
      lv_obj_set_pos(this->text(c.grid, FontRole::R14, C_MUTED,
                                "No cameras are listed. Add them under home_assistant: cameras: in the YAML."),
                     2, 0);
    } else if (grid) {
      int32_t cw = (GRID_W - GAP) / 2, ch = (BODY_H - GAP) / 2;
      for (int i = 0; i < n; i++) {
        const HaCamera &cam = (*cams)[i];
        lv_obj_t *card = this->box(c.grid, (i % 2) * (cw + GAP), (i / 2) * (ch + GAP), cw, ch, C_CARD, 14);
        // No time yet means no picture has arrived: say so rather than draw the stand-in.
        if (!cam.updated.empty())
          draw_picture(this, card, i, cw, ch, !up);
        lv_obj_t *strip = this->box(card, 0, ch - 58, cw, 58, 0x000000, 0);
        lv_obj_set_style_bg_opa(strip, LV_OPA_50, 0);
        lv_obj_set_pos(this->text(strip, FontRole::R18M, C_TEXT, cam.name), 16, 6);
        lv_obj_t *u = this->text(strip, FontRole::R14, C_SOFT, "");
        lv_obj_set_pos(u, 16, 32);
        c.updated.push_back(u);
        lv_obj_t *tg = pill(this, card, cam.tag, 0x000000, C_SOFT);
        lv_obj_set_pos(tg, 12, 12);
        if (up && !cam.motion.empty()) {
          lv_obj_t *mo = pill(this, card, cam.motion, 0x3a2414, C_ORANGE_FG);
          lv_obj_align(mo, LV_ALIGN_TOP_RIGHT, -12, 12);
        }
        if (!up || cam.updated.empty()) {
          lv_obj_t *l = this->text(card, FontRole::R14M, C_SOFT,
                                   !up ? "No picture · Home Assistant is not reachable" : "No picture yet");
          lv_obj_align(l, LV_ALIGN_CENTER, 0, -20);
        }
        if (up) {
          this->on_click(card, [this, i]() {
            this->cam_open_ = i;
            this->dirty_();
          });
        }
      }
    } else {
      int i = this->cam_open_;
      const HaCamera &cam = (*cams)[i];
      int32_t pw = 660;
      lv_obj_t *frame = this->box(c.detail, 0, 0, pw, BODY_H, C_CARD, 14);
      if (!cam.updated.empty()) {
        draw_picture(this, frame, i, pw, BODY_H, false);
      } else {
        lv_obj_t *l = this->text(frame, FontRole::R14M, C_SOFT, "No picture yet");
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
      }
      lv_obj_t *tg = pill(this, frame, cam.updated.empty() ? cam.tag : cam.tag + " · every 2 s", 0x000000, C_SOFT);
      lv_obj_set_pos(tg, 14, 14);
      if (!cam.motion.empty()) {
        lv_obj_t *mo = pill(this, frame, cam.motion, 0x3a2414, C_ORANGE_FG);
        lv_obj_align(mo, LV_ALIGN_TOP_RIGHT, -14, 14);
      }
      lv_obj_t *u = this->text(frame, FontRole::R14, C_SOFT, "");
      lv_obj_align(u, LV_ALIGN_BOTTOM_LEFT, 16, -14);
      c.updated.push_back(u);
      for (int dir = -1; dir <= 1; dir += 2) {
        lv_obj_t *arrow = this->box(frame, dir < 0 ? 14 : pw - 14 - 52, (BODY_H - 52) / 2, 52, 52, 0x000000, 26);
        lv_obj_set_style_bg_opa(arrow, LV_OPA_50, 0);
        center_in(this->icon(arrow, FontRole::ICON26, C_TEXT, dir < 0 ? I_LEFT : I_RIGHT));
        this->on_click(arrow, [this, dir, n]() {
          this->cam_open_ = (this->cam_open_ + n + dir) % n;
          this->dirty_();
        });
      }
      int32_t rx = pw + GAP, rw = GRID_W - rx;
      dots_label(this, c.detail, FontRole::R26M, C_TEXT, cam.name, rx, 0, rw);
      lv_obj_t *about =
          this->text(c.detail, FontRole::R14, C_MUTED,
                     cam.about.empty() ? "The picture updates every 2 seconds while this page is open." : cam.about);
      lv_obj_set_width(about, rw);
      lv_label_set_long_mode(about, LV_LABEL_LONG_MODE_WRAP);
      lv_obj_set_pos(about, rx, 40);
      int32_t y = 120;
      for (auto &cid : cam.controls) {
        const HaEntity *e = this->ha_->entity(cid);
        if (e == nullptr)
          continue;
        bool ok = e->available;
        Look lk = look_of(*e, ok);
        lv_obj_t *t = this->box(c.detail, rx, y, rw, 76, C_CARD, 14);
        lv_obj_t *b = this->box(t, 12, 18, 40, 40, lk.tinted ? lk.color : C_CTRL, 20);
        if (lk.tinted)
          lv_obj_set_style_bg_opa(b, LV_OPA_20, 0);
        center_in(this->icon(b, FontRole::ICON26, lk.color, lk.icon));
        dots_label(this, t, FontRole::R16M, C_TEXT, e->name, 64, 14, rw - 64 - 120);
        dots_label(this, t, FontRole::R14, C_MUTED, lk.state, 64, 40, rw - 64 - 120);
        std::string label;
        HaCommand cmd = HaCommand::TOGGLE;
        bool confirm = false;
        switch (e->kind) {
          case HaKind::LOCK:
            confirm = e->on && this->unlock_confirm_ == e->id;
            label = !e->on ? "Lock" : confirm ? "Again" : "Unlock";
            cmd = e->on ? HaCommand::UNLOCK : HaCommand::LOCK;
            break;
          case HaKind::COVER:
            label = e->level > 0 ? "Close" : "Open";
            cmd = e->level > 0 ? HaCommand::CLOSE : HaCommand::OPEN;
            break;
          case HaKind::LIGHT:
          case HaKind::SWITCH:
          case HaKind::FAN:
            label = e->on ? "Turn off" : "Turn on";
            break;
          default:
            break;
        }
        if (ok && !label.empty()) {
          lv_obj_t *bt = ha_button(this, t, rw - 12 - 104, 20, 104, 36, label, confirm ? 0x3a2418 : C_CTRL,
                                   confirm ? C_HEAT : C_TEXT);
          std::string id = e->id;
          bool needs_confirm = cmd == HaCommand::UNLOCK;
          this->on_click(bt, [this, id, cmd, needs_confirm]() {
            if (needs_confirm && this->unlock_confirm_ != id) {
              this->unlock_confirm_ = id;  // unlocking takes a second tap
            } else {
              this->unlock_confirm_.clear();
              this->ha_->command(id, cmd);
            }
            this->dirty_();
          });
        }
        y += 76 + 10;
      }
    }
  }
  // Picture times change every couple of seconds; only the labels are touched for that.
  for (size_t i = 0; i < c.updated.size(); i++) {
    int idx = grid ? static_cast<int>(i) : this->cam_open_;
    if (cams == nullptr || idx >= n)
      continue;
    const HaCamera &cam = (*cams)[idx];
    set_text(c.updated[i], cam.updated.empty() ? "" : (up ? "Updated " : "Last picture ") + cam.updated);
  }
}

}  // namespace vista_ts_ui
}  // namespace esphome
