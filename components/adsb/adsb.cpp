#include "adsb.h"

#include <algorithm>
#include <cmath>

#include "esphome/components/json/json_util.h"
#include "esphome/core/alloc_helpers.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome::adsb {

static const char *const TAG = "adsb";

static constexpr size_t MAX_DRAWN = 40;     // blips on screen
static constexpr size_t MAX_LABELS = 6;     // callsigns shown (nearest + selected)
static constexpr float MAX_POS_AGE = 60.0f;  // s since last position
static constexpr int LINE_LEN = 30;          // px, track line at high speed

static float deg2rad(float d) { return d * static_cast<float>(M_PI) / 180.0f; }

void ADSB::set_home(float lat, float lon) {
  if (std::isnan(lat) || std::isnan(lon))
    return;
  this->home_lat_ = lat;
  this->home_lon_ = lon;
  this->home_set_ = true;
}

bool ADSB::update(const std::string &body) {
  if (!this->home_set_) {
    ESP_LOGW(TAG, "No home location yet (zone.home)");
    return false;
  }
  JsonDocument doc = json::parse_json(body);
  JsonArray arr = doc["aircraft"].as<JsonArray>();
  if (arr.isNull()) {
    ESP_LOGW(TAG, "Response is not an aircraft.json");
    return false;
  }
  const float lat1 = deg2rad(this->home_lat_), lon1 = deg2rad(this->home_lon_);
  std::vector<Aircraft> list;
  list.reserve(arr.size());
  for (JsonObject a : arr) {
    if (!a["lat"].is<float>() || !a["lon"].is<float>())
      continue;
    if ((a["seen_pos"] | 999.0f) > MAX_POS_AGE)
      continue;
    Aircraft ac;
    ac.hex = a["hex"] | "";
    ac.flight = a["flight"] | "";
    ac.flight.erase(ac.flight.find_last_not_of(' ') + 1);
    ac.category = a["category"] | "";
    ac.squawk = a["squawk"] | "";
    ac.lat = a["lat"];
    ac.lon = a["lon"];
    if (a["alt_baro"].is<int>()) {
      ac.alt = a["alt_baro"];
      ac.has_alt = true;
    } else if (a["alt_baro"].is<const char *>()) {  // "ground"
      ac.ground = true;
    } else if (a["alt_geom"].is<int>()) {
      ac.alt = a["alt_geom"];
      ac.has_alt = true;
    }
    ac.gs = a["gs"] | NAN;
    ac.track = a["track"] | NAN;
    ac.vrate = a["baro_rate"] | (a["geom_rate"] | 0);
    // Great-circle distance (miles) and initial bearing from home
    const float lat2 = deg2rad(ac.lat), dlon = deg2rad(ac.lon) - lon1;
    const float dlat = lat2 - lat1;
    const float h = sinf(dlat / 2) * sinf(dlat / 2) + cosf(lat1) * cosf(lat2) * sinf(dlon / 2) * sinf(dlon / 2);
    ac.dist = 2.0f * 3958.8f * asinf(std::min(1.0f, sqrtf(h)));
    float brg = atan2f(sinf(dlon) * cosf(lat2), cosf(lat1) * sinf(lat2) - sinf(lat1) * cosf(lat2) * cosf(dlon));
    ac.bearing = fmodf(brg * 180.0f / static_cast<float>(M_PI) + 360.0f, 360.0f);
    list.push_back(std::move(ac));
  }
  std::sort(list.begin(), list.end(), [](const Aircraft &x, const Aircraft &y) { return x.dist < y.dist; });
  this->aircraft_ = std::move(list);
  this->ok_ = true;
  if (!this->aircraft_.empty()) {
    const auto &n = this->aircraft_.front();
    ESP_LOGD(TAG, "%u aircraft; nearest %s (%s) %.1f mi at %.0f deg", (unsigned) this->aircraft_.size(),
             n.flight.c_str(), n.hex.c_str(), n.dist, n.bearing);
  } else {
    ESP_LOGD(TAG, "No aircraft");
  }
  return true;
}

int ADSB::count_within(float range_mi) const {
  int n = 0;
  for (const auto &a : this->aircraft_)
    if (a.dist <= range_mi)
      n++;
  return n;
}

int ADSB::selected_index() const {
  if (this->selected_hex_.empty())
    return -1;
  for (size_t i = 0; i < this->aircraft_.size(); i++)
    if (this->aircraft_[i].hex == this->selected_hex_)
      return i;
  return -1;
}

const Aircraft *ADSB::selected() const {
  int i = this->selected_index();
  return i < 0 ? nullptr : &this->aircraft_[i];
}

void ADSB::select_step(int dir, float range_mi) {
  const int n = std::min<int>(this->count_within(range_mi), MAX_DRAWN);
  if (n == 0) {
    this->selected_hex_.clear();
    return;
  }
  int i = this->selected_index();
  if (i < 0 || i >= n)
    i = 0;  // start at the nearest
  else
    i = std::clamp(i + dir, 0, n - 1);
  this->selected_hex_ = this->aircraft_[i].hex;
}

bool ADSB::needs_info() const {
  const Aircraft *a = this->selected();
  return a != nullptr && a->hex != this->info_hex_;
}

std::string ADSB::info_url() const {
  const Aircraft *a = this->selected();
  if (a == nullptr)
    return "";
  std::string url = "https://api.adsbdb.com/v0/aircraft/" + a->hex;
  if (!a->flight.empty() && a->hex != this->no_route_hex_)
    url += "?callsign=" + a->flight;
  return url;
}

void ADSB::set_info(const std::string &hex, int status, const std::string &body) {
  // An unknown callsign fails the whole request: retry without it
  if (status == 404 && body.find("unknown callsign") != std::string::npos && hex != this->no_route_hex_) {
    this->no_route_hex_ = hex;
    return;  // still needs_info()
  }
  this->info_hex_ = hex;
  this->info_type_.clear();
  this->info_reg_.clear();
  this->info_owner_.clear();
  this->info_route_.clear();
  this->info_cities_.clear();
  if (status != 200) {
    ESP_LOGD(TAG, "adsbdb: %s not found (HTTP %d)", hex.c_str(), status);
    return;
  }
  JsonDocument doc = json::parse_json(body);
  JsonObject ac = doc["response"]["aircraft"];
  if (!ac.isNull()) {
    std::string mfr = ac["manufacturer"] | "";
    std::string type = ac["type"] | "";
    this->info_type_ = mfr.empty() ? type : mfr + " " + type;
    this->info_reg_ = ac["registration"] | "";
    this->info_owner_ = ac["registered_owner"] | "";
  }
  JsonObject fr = doc["response"]["flightroute"];
  if (!fr.isNull()) {
    std::string airline = fr["airline"]["name"] | "";
    if (!airline.empty())
      this->info_owner_ = airline;
    std::string o = fr["origin"]["iata_code"] | "", d = fr["destination"]["iata_code"] | "";
    if (!o.empty() && !d.empty())
      this->info_route_ = o + " " LV_SYMBOL_RIGHT " " + d;
    std::string oc = fr["origin"]["municipality"] | "", dc = fr["destination"]["municipality"] | "";
    if (!oc.empty() && !dc.empty())
      this->info_cities_ = oc + " to " + dc;
  }
  ESP_LOGD(TAG, "adsbdb: %s = %s, %s, %s", hex.c_str(), this->info_type_.c_str(), this->info_reg_.c_str(),
           this->info_route_.c_str());
}

static std::string thousands(int v) {
  std::string s = std::to_string(std::abs(v));
  for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3)
    s.insert(i, ",");
  return v < 0 ? "-" + s : s;
}

std::string ADSB::detail_title() const {
  const Aircraft *a = this->selected();
  if (a == nullptr)
    return "Lost contact";
  return a->flight.empty() ? a->hex : a->flight;
}

std::string ADSB::detail_text() const {
  const Aircraft *a = this->selected();
  if (a == nullptr)
    return "";
  static const char *const POINTS[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  const bool have_info = a->hex == this->info_hex_;
  std::string t;
  auto line = [&t](const std::string &l) {
    if (!l.empty())
      t += (t.empty() ? "" : "\n") + l;
  };
  if (!have_info) {
    line("Looking up...");
  } else {
    line(this->info_type_.empty() ? std::string("Type unknown") : this->info_type_);
    line(this->info_reg_.empty() ? this->info_owner_
                                 : (this->info_owner_.empty() ? this->info_reg_
                                                              : this->info_reg_ + " • " + this->info_owner_));
    line(this->info_route_);
    line(this->info_cities_);
  }
  if (a->ground) {
    line("On the ground");
  } else if (a->has_alt) {
    std::string alt = thousands(a->alt) + " ft";
    if (a->vrate >= 300)
      alt += "  " LV_SYMBOL_UP " " + thousands(a->vrate) + " ft/min";
    else if (a->vrate <= -300)
      alt += "  " LV_SYMBOL_DOWN " " + thousands(-a->vrate) + " ft/min";
    line(alt);
  }
  std::string spd;
  if (!std::isnan(a->gs))
    spd = str_sprintf("%.0f kt", a->gs);
  if (!std::isnan(a->track))
    spd += (spd.empty() ? "" : " • ") + str_sprintf("track %.0f°", a->track);
  line(spd);
  line(str_sprintf("%.1f mi %s", a->dist, POINTS[static_cast<int>((a->bearing + 22.5f) / 45.0f) % 8]) +
       (a->squawk.empty() ? "" : " • squawk " + a->squawk));
  return t;
}

// Dot colour by altitude band
static lv_color_t alt_color(const Aircraft &a) {
  if (a.ground)
    return lv_color_hex(0x9E9E9E);
  if (!a.has_alt)
    return lv_color_hex(0xFFFFFF);
  if (a.alt < 3000)
    return lv_color_hex(0xFF7043);  // orange
  if (a.alt < 10000)
    return lv_color_hex(0xFFEB3B);  // yellow
  if (a.alt < 20000)
    return lv_color_hex(0x66BB6A);  // green
  if (a.alt < 30000)
    return lv_color_hex(0x29B6F6);  // light blue
  return lv_color_hex(0xCE93D8);    // violet
}

ADSB::Blip &ADSB::blip_(size_t i, lv_obj_t *parent) {
  while (this->blips_.size() <= i) {
    Blip b;
    b.line = lv_line_create(parent);
    lv_obj_set_style_line_width(b.line, 2, 0);
    lv_obj_set_style_line_rounded(b.line, true, 0);
    b.dot = lv_obj_create(parent);
    lv_obj_set_style_border_width(b.dot, 0, 0);
    lv_obj_set_style_pad_all(b.dot, 0, 0);
    lv_obj_set_scrollbar_mode(b.dot, LV_SCROLLBAR_MODE_OFF);
    b.label = lv_label_create(parent);
    lv_obj_set_style_text_font(b.label, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(b.label, lv_color_hex(0xDDDDDD), 0);
    for (lv_obj_t *o : {b.line, b.dot, b.label}) {
      lv_obj_set_clickable(o, false);
      lv_obj_set_scrollable(o, false);
    }
    this->blips_.push_back(b);
  }
  // blips_ is reserved to MAX_DRAWN in draw(), so pts never move once a
  // line points at them
  return this->blips_[i];
}

void ADSB::draw(lv_obj_t *parent, float range_mi, int radius_px) {
  if (parent != this->parent_) {
    // Blips belong to one page; (re)create them there
    for (auto &b : this->blips_) {
      lv_obj_delete(b.line);
      lv_obj_delete(b.dot);
      lv_obj_delete(b.label);
    }
    this->blips_.clear();
    this->blips_.reserve(MAX_DRAWN);
    if (this->ring_ != nullptr)
      lv_obj_delete(this->ring_);
    this->ring_ = lv_obj_create(parent);
    lv_obj_set_size(this->ring_, 26, 26);
    lv_obj_set_style_radius(this->ring_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(this->ring_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(this->ring_, 3, 0);
    lv_obj_set_style_border_color(this->ring_, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_clickable(this->ring_, false);
    lv_obj_set_scrollable(this->ring_, false);
    this->parent_ = parent;
  }
  const int cx = lv_obj_get_width(parent) / 2, cy = lv_obj_get_height(parent) / 2;
  const int sel = this->selected_index();
  lv_obj_set_hidden(this->ring_, true);
  size_t drawn = 0;
  for (size_t i = 0; i < this->aircraft_.size() && drawn < MAX_DRAWN; i++) {
    const Aircraft &a = this->aircraft_[i];
    if (a.dist > range_mi)
      break;  // sorted by distance
    Blip &b = this->blip_(drawn, parent);
    const float r = a.dist / range_mi * radius_px;
    const int x = cx + lroundf(r * sinf(deg2rad(a.bearing)));
    const int y = cy - lroundf(r * cosf(deg2rad(a.bearing)));
    const lv_color_t col = alt_color(a);

    // Dot: size by emitter category, square for rotorcraft
    int size = 8;
    if (a.category == "A3")
      size = 10;
    else if (a.category == "A4" || a.category == "A5" || a.category == "A6")
      size = 12;
    else if (a.category == "A7")
      size = 10;
    lv_obj_set_size(b.dot, size, size);
    lv_obj_set_style_radius(b.dot, a.category == "A7" ? 2 : LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b.dot, col, 0);
    lv_obj_set_pos(b.dot, x - size / 2, y - size / 2);
    lv_obj_set_hidden(b.dot, false);

    // Track line from the dot, longer when faster
    if (!std::isnan(a.track) && !a.ground) {
      const float spd = std::isnan(a.gs) ? 0 : std::min(a.gs, 600.0f);
      const float len = 8 + spd / 600.0f * (LINE_LEN - 8);
      b.pts[0] = {LINE_LEN, LINE_LEN};
      b.pts[1] = {static_cast<lv_value_precise_t>(lroundf(LINE_LEN + len * sinf(deg2rad(a.track)))),
                  static_cast<lv_value_precise_t>(lroundf(LINE_LEN - len * cosf(deg2rad(a.track))))};
      lv_line_set_points(b.line, b.pts, 2);
      lv_obj_set_size(b.line, 2 * LINE_LEN + 2, 2 * LINE_LEN + 2);
      lv_obj_set_pos(b.line, x - LINE_LEN, y - LINE_LEN);
      lv_obj_set_style_line_color(b.line, col, 0);
      lv_obj_set_hidden(b.line, false);
    } else {
      lv_obj_set_hidden(b.line, true);
    }

    // Callsign for the nearest few and the selected one
    if ((drawn < MAX_LABELS || static_cast<int>(i) == sel) && !a.flight.empty()) {
      lv_label_set_text(b.label, a.flight.c_str());
      lv_obj_set_pos(b.label, x + 8, y + 4);
      lv_obj_set_hidden(b.label, false);
    } else {
      lv_obj_set_hidden(b.label, true);
    }

    if (static_cast<int>(i) == sel) {
      lv_obj_set_pos(this->ring_, x - 13, y - 13);
      lv_obj_set_hidden(this->ring_, false);
      lv_obj_move_foreground(this->ring_);
    }
    drawn++;
  }
  for (size_t i = drawn; i < this->blips_.size(); i++) {
    lv_obj_set_hidden(this->blips_[i].dot, true);
    lv_obj_set_hidden(this->blips_[i].line, true);
    lv_obj_set_hidden(this->blips_[i].label, true);
  }
}

}  // namespace esphome::adsb
