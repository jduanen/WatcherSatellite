#include "sscma.h"

#include <algorithm>
#include <cstring>

#include "esphome/components/json/json_util.h"
#include "esphome/core/alloc_helpers.h"
#include "esphome/core/log.h"

namespace esphome::sscma {

static const char *const TAG = "sscma";

static constexpr uint32_t CAPTURE_TIMEOUT_MS = 8000;
static constexpr size_t MAX_RX = 512 * 1024;

void SSCMACamera::setup() {
  this->rx_.reserve(MAX_RX);
  this->reset_pin_->setup();
  if (this->power_pin_ != nullptr) {
    this->power_pin_->setup();
    this->power_pin_->digital_write(true);
  }
  // Reset pulse (Seeed: low 100 ms, then 200 ms to boot); allow extra boot time
  this->reset_pin_->digital_write(false);
  this->set_timeout(100, [this]() {
    this->reset_pin_->digital_write(true);
    this->set_timeout(1500, [this]() {
      this->ready_ = true;
      this->send_("AT+ID?");
      this->set_timeout(200, [this]() { this->send_("AT+VER?"); });
      this->set_timeout(400, [this]() { this->send_("AT+SENSORS?"); });
      this->set_timeout(600, [this]() { this->send_(str_sprintf("AT+SENSOR=1,1,%d", this->sensor_option_)); });
    });
  });
}

void SSCMACamera::dump_config() {
  ESP_LOGCONFIG(TAG, "SSCMA (Himax) camera:");
  LOG_PIN("  Reset pin: ", this->reset_pin_);
  LOG_PIN("  Power pin: ", this->power_pin_);
  ESP_LOGCONFIG(TAG, "  Sensor option: %d", this->sensor_option_);
  ESP_LOGCONFIG(TAG, "  Chip ID: %s", this->chip_id_.empty() ? "(no reply)" : this->chip_id_.c_str());
  ESP_LOGCONFIG(TAG, "  Firmware: %s", this->chip_version_.empty() ? "(no reply)" : this->chip_version_.c_str());
}

void SSCMACamera::send_(const std::string &cmd) {
  ESP_LOGD(TAG, "-> %s", cmd.c_str());
  this->write_str((cmd + "\r\n").c_str());
}

void SSCMACamera::loop() {
  size_t n = this->available();
  if (n == 0)
    return;
  uint8_t buf[256];
  while (n > 0) {
    const size_t chunk = std::min(n, sizeof(buf));
    if (!this->read_array(buf, chunk))
      break;
    if (this->rx_.size() + chunk > MAX_RX) {
      ESP_LOGW(TAG, "Receive buffer overflow, dropping %u bytes", (unsigned) this->rx_.size());
      this->rx_.clear();
    }
    this->rx_.insert(this->rx_.end(), buf, buf + chunk);
    n = this->available();
  }
  this->process_rx_();
}

// Replies are "\r{...}\n": take each "}\n" and the last "\r{" before it.
// Text outside a reply (the chip's boot messages) is dropped.
void SSCMACamera::process_rx_() {
  static const char SUFFIX[] = "}\n", PREFIX[] = "\r{";
  auto &rx = this->rx_;
  for (;;) {
    auto suffix = std::search(rx.begin(), rx.end(), SUFFIX, SUFFIX + 2);
    if (suffix == rx.end())
      break;
    // Last "\r{" before the suffix
    auto prefix = std::find_end(rx.begin(), suffix, PREFIX, PREFIX + 2);
    if (prefix != suffix)
      this->handle_reply_(&*prefix + 1, suffix - prefix);
    rx.erase(rx.begin(), suffix + 2);
  }
  // Keep only an unfinished reply (from the first "\r{"), or a trailing "\r"
  auto start = std::search(rx.begin(), rx.end(), PREFIX, PREFIX + 2);
  if (start == rx.end() && !rx.empty() && rx.back() == '\r')
    start = rx.end() - 1;
  if (start != rx.begin()) {
    ESP_LOGV(TAG, "Skipping %u bytes outside a reply", (unsigned) (start - rx.begin()));
    rx.erase(rx.begin(), start);
  }
}

void SSCMACamera::handle_reply_(const char *frame, size_t len) {
  JsonDocument doc = json::parse_json(reinterpret_cast<const uint8_t *>(frame), len);
  if (doc.isNull()) {
    ESP_LOGW(TAG, "Unparsable reply (%u bytes)", (unsigned) len);
    return;
  }
  const int type = doc["type"] | -1;
  const std::string name = doc["name"] | "";
  const int code = doc["code"] | -1;

  if (type == 1 && name == "SAMPLE") {
    const char *b64 = doc["data"]["image"] | "";
    const size_t b64_len = strlen(b64);
    if (!this->capturing_ || b64_len == 0) {
      if (this->capturing_)
        this->fail_capture_("no image in reply");
      return;
    }
    auto jpeg = std::make_shared<Jpeg>();
    jpeg->data.resize(b64_len * 3 / 4 + 3);
    const size_t n = base64_decode(reinterpret_cast<const uint8_t *>(b64), b64_len, jpeg->data.data(), jpeg->data.size());
    jpeg->data.resize(n);
    if (n < 4 || jpeg->data[0] != 0xFF || jpeg->data[1] != 0xD8) {
      this->fail_capture_("not a JPEG");
      return;
    }
    ESP_LOGI(TAG, "Picture: %u bytes JPEG", (unsigned) n);
    this->cancel_timeout("capture");
    this->capturing_ = false;
    this->last_ = std::move(jpeg);
    this->publish_((1 << camera::IDLE) | this->pending_requesters_);
    this->pending_requesters_ = 0;
    this->image_callback_.call();
    return;
  }

  // Everything else: log it (shortened)
  std::string data;
  serializeJson(doc["data"], data);
  if (type == 0 && code == 0 && name == "ID?")
    this->chip_id_ = doc["data"] | "";
  if (type == 0 && code == 0 && name == "VER?")
    this->chip_version_ = doc["data"]["software"] | "";
  if (data.size() > 300)
    data = data.substr(0, 300) + "...";
  ESP_LOGD(TAG, "<- type %d %s code %d: %s", type, name.c_str(), code, data.c_str());
  if (name == "SAMPLE" && type == 0 && code != 0 && this->capturing_)
    this->fail_capture_("SAMPLE refused");
}

bool SSCMACamera::capture() {
  if (!this->ready_ || this->capturing_)
    return false;
  this->capturing_ = true;
  this->send_("AT+SAMPLE=1");
  this->set_timeout("capture", CAPTURE_TIMEOUT_MS, [this]() { this->fail_capture_("timeout"); });
  return true;
}

void SSCMACamera::fail_capture_(const char *why) {
  ESP_LOGW(TAG, "Capture failed: %s", why);
  this->cancel_timeout("capture");
  this->capturing_ = false;
  this->pending_requesters_ = 0;
  this->error_callback_.call();
}

void SSCMACamera::publish_(uint8_t requesters) {
  if (!this->last_)
    return;
  auto image = std::make_shared<SSCMAImage>(this->last_, requesters);
  for (auto *l : this->listeners_)
    l->on_camera_image(image);
}

// HA asks for a picture: give it the last one taken on the device (that is
// the one being described); take one if there is none yet.
void SSCMACamera::request_image(camera::CameraRequester requester) {
  if (this->last_) {
    this->publish_(1 << requester);
    return;
  }
  this->pending_requesters_ |= 1 << requester;
  this->capture();
}

}  // namespace esphome::sscma
