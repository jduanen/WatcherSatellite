#pragma once

#include <cmath>
#include <string>
#include <vector>

#include "esphome/core/component.h"
#include "esphome/components/lvgl/lvgl_proxy.h"

namespace esphome::adsb {

struct Aircraft {
  std::string hex;
  std::string flight;    // callsign, trimmed; may be empty
  std::string category;  // e.g. "A3"; may be empty
  std::string squawk;
  float lat{0}, lon{0};
  bool ground{false};
  bool has_alt{false};
  int alt{0};             // ft (barometric, else geometric)
  float gs{NAN};          // kt
  float track{NAN};       // degrees true
  int vrate{0};           // ft/min
  float dist{0};          // statute miles from home
  float bearing{0};       // degrees true from home
};

class ADSB : public Component {
 public:
  void set_home(float lat, float lon);
  bool has_home() const { return this->home_set_; }

  // Parses an aircraft.json body; false if it isn't one. Keeps aircraft with
  // a recent position, sorted by distance from home.
  bool update(const std::string &body);
  void set_failed() { this->ok_ = false; }
  bool ok() const { return this->ok_; }

  const std::vector<Aircraft> &aircraft() const { return this->aircraft_; }
  int count_within(float range_mi) const;

  // Draws the aircraft within range_mi on parent (a full-screen page),
  // radius_px = screen radius of range_mi.
  void draw(lv_obj_t *parent, float range_mi, int radius_px);

  // Selection (by hex, so it survives refreshes); -1 = none
  int selected_index() const;
  const Aircraft *selected() const;
  void select_step(int dir, float range_mi);  // +1 = next farther, -1 = nearer
  void clear_selection() { this->selected_hex_.clear(); }

  // Details of the selected aircraft. Type, registration and route come from
  // adsbdb (https://www.adsbdb.com), looked up once per aircraft.
  bool needs_info() const;          // selected aircraft not looked up yet
  std::string info_url() const;     // adsbdb URL for the selected aircraft
  void set_info(const std::string &hex, int status, const std::string &body);
  std::string detail_title() const;
  std::string detail_text() const;

 protected:
  struct Blip {
    lv_obj_t *dot{nullptr};
    lv_obj_t *line{nullptr};
    lv_obj_t *label{nullptr};
    lv_point_precise_t pts[2];
  };
  Blip &blip_(size_t i, lv_obj_t *parent);

  std::vector<Aircraft> aircraft_;
  std::vector<Blip> blips_;
  lv_obj_t *parent_{nullptr};
  lv_obj_t *ring_{nullptr};
  std::string selected_hex_;
  // adsbdb result for info_hex_
  std::string info_hex_;
  std::string no_route_hex_;  // adsbdb didn't know its callsign: look up without
  std::string info_type_, info_reg_, info_owner_, info_route_, info_cities_;
  float home_lat_{0}, home_lon_{0};
  bool home_set_{false};
  bool ok_{false};
};

}  // namespace esphome::adsb
