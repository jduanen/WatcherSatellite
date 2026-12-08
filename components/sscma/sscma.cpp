#include "sscma.h"

#include <algorithm>
#include <cstring>

#include <esp_heap_caps.h>
#include <rom/tjpgd.h>

#ifdef USE_LVGL
#include <src/misc/cache/instance/lv_image_cache.h>
#endif

#include "esphome/components/json/json_util.h"
#include "esphome/core/alloc_helpers.h"
#include "esphome/core/log.h"

namespace esphome::sscma {

static const char *const TAG = "sscma";

// SPI transport (as in Seeed's sscma_client_io_spi.c): every request is a
// 256-byte packet = 4-byte header + up to 250 bytes payload + 0xFF 0xFF.
static constexpr uint8_t FEATURE_TRANSPORT = 0x10;
static constexpr uint8_t CMD_READ = 0x01;
static constexpr uint8_t CMD_WRITE = 0x02;
static constexpr uint8_t CMD_AVAILABLE = 0x03;
static constexpr size_t PACKET_SIZE = 256;
static constexpr size_t MAX_PAYLOAD = 250;
static constexpr uint16_t MAX_READ = 4095;
// Gap before each transfer: the Himax needs >= 4 ms to re-arm its SPI
// receiver (xiaozhi-esp32 uses 10 ms; Seeed's 2 ms is not enough here)
static constexpr uint32_t WAIT_MS = 10;
// After a command, also poll without sync this often, for this long
static constexpr uint32_t POLL_MS = 200;
static constexpr uint32_t REPLY_WINDOW_MS = 10000;
static constexpr uint32_t CAPTURE_TIMEOUT_MS = 10000;
// The first frame of a sample request is the one the chip buffered after the
// previous request (the previous scene): take one more and keep the last
static constexpr int STALE_FRAMES = 1;
static constexpr size_t MAX_RX = 512 * 1024;

void SSCMACamera::setup() {
  this->spi_setup();
  this->chunk_ = static_cast<uint8_t *>(heap_caps_malloc(MAX_READ + 1, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  if (this->chunk_ == nullptr) {
    this->mark_failed();
    return;
  }
  this->rx_.reserve(MAX_RX);
  this->sync_pin_->setup();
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
  LOG_PIN("  Sync pin: ", this->sync_pin_);
  LOG_PIN("  Reset pin: ", this->reset_pin_);
  LOG_PIN("  Power pin: ", this->power_pin_);
  ESP_LOGCONFIG(TAG, "  Sensor option: %d", this->sensor_option_);
  ESP_LOGCONFIG(TAG, "  Chip ID: %s", this->chip_id_.empty() ? "(no reply)" : this->chip_id_.c_str());
  ESP_LOGCONFIG(TAG, "  Firmware: %s", this->chip_version_.empty() ? "(no reply)" : this->chip_version_.c_str());
}

void SSCMACamera::send_(const std::string &cmd) {
  ESP_LOGD(TAG, "-> %s", cmd.c_str());
  std::string data = cmd + "\r\n";
  uint8_t buf[PACKET_SIZE];
  for (size_t pos = 0; pos < data.size(); pos += MAX_PAYLOAD) {
    const size_t n = std::min(MAX_PAYLOAD, data.size() - pos);
    memset(buf, 0, sizeof(buf));
    buf[0] = FEATURE_TRANSPORT;
    buf[1] = CMD_WRITE;
    buf[2] = n >> 8;
    buf[3] = n & 0xFF;
    memcpy(buf + 4, data.data() + pos, n);
    buf[4 + n] = 0xFF;
    buf[5 + n] = 0xFF;
    delay(WAIT_MS);
    this->enable();
    this->write_array(buf, PACKET_SIZE);
    this->disable();
  }
  this->reply_until_ = millis() + REPLY_WINDOW_MS;
}

uint16_t SSCMACamera::available_() {
  uint8_t buf[PACKET_SIZE] = {FEATURE_TRANSPORT, CMD_AVAILABLE, 0x00, 0x00, 0xFF, 0xFF};
  delay(WAIT_MS);
  this->enable();
  this->write_array(buf, PACKET_SIZE);
  this->disable();
  delay(WAIT_MS);
  uint8_t len[2] = {0, 0};
  this->enable();
  this->read_array(len, 2);
  this->disable();
  const uint16_t n = (len[0] << 8) | len[1];
  return n == 0xFFFF ? 0 : n;
}

void SSCMACamera::read_(uint8_t *dst, uint16_t len) {
  uint8_t buf[PACKET_SIZE] = {FEATURE_TRANSPORT, CMD_READ, static_cast<uint8_t>(len >> 8),
                              static_cast<uint8_t>(len & 0xFF), 0xFF, 0xFF};
  delay(WAIT_MS);
  this->enable();
  this->write_array(buf, PACKET_SIZE);
  this->disable();
  delay(WAIT_MS);
  this->enable();
  this->read_array(dst, len);
  this->disable();
}

// Read when the chip raises sync; for a while after a command, also poll
// every POLL_MS in case sync isn't seen
void SSCMACamera::loop() {
  if (!this->ready_)
    return;
  const uint32_t now = millis();
  bool poll = this->sync_pin_->digital_read();
  if (!poll && static_cast<int32_t>(this->reply_until_ - now) > 0 && now - this->last_poll_ >= POLL_MS)
    poll = true;
  if (!poll)
    return;
  this->last_poll_ = now;
  uint16_t n = this->available_();
  while (n > 0) {
    const uint16_t chunk = std::min(n, MAX_READ);
    this->read_(this->chunk_, chunk);
    if (this->rx_.size() + chunk > MAX_RX) {
      ESP_LOGW(TAG, "Receive buffer overflow, dropping %u bytes", (unsigned) this->rx_.size());
      this->rx_.clear();
    }
    this->rx_.insert(this->rx_.end(), this->chunk_, this->chunk_ + chunk);
    n -= chunk;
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
    const size_t n = start - rx.begin();
    ESP_LOGD(TAG, "Skipping %u bytes outside a reply: %s", (unsigned) n,
             format_hex_pretty(reinterpret_cast<const uint8_t *>(rx.data()), std::min<size_t>(n, 16)).c_str());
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
    if (this->skip_frames_ > 0) {
      this->skip_frames_--;
      ESP_LOGD(TAG, "Dropping buffered frame (%u base64 bytes)", (unsigned) b64_len);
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

void SSCMACamera::set_resolution(int opt) {
  if (opt == this->sensor_option_)
    return;
  this->sensor_option_ = opt;
  if (this->ready_)
    this->send_(str_sprintf("AT+SENSOR=1,1,%d", opt));
}

bool SSCMACamera::capture() {
  if (!this->ready_ || this->capturing_)
    return false;
  this->capturing_ = true;
  this->skip_frames_ = STALE_FRAMES;
  this->send_(str_sprintf("AT+SAMPLE=%d", STALE_FRAMES + 1));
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

#ifdef USE_LVGL
// ROM TJpgDec (JD_FORMAT 0: RGB888 output), converted to RGB565 and
// cropped/resized (nearest pixel) to box x box while decoding, so LVGL draws
// it 1:1 (its RGB565 scaling needs RGB565A8 support, which isn't compiled in)
namespace {
struct DecodeCtx {
  const uint8_t *src;
  size_t len, pos;
  uint16_t *out;
  int box;         // output size (square)
  int side;        // source square: the picture's shorter side
  int x0, y0;      // its top-left corner in the picture (centred crop)
};

UINT jpeg_in(JDEC *jd, BYTE *buf, UINT n) {
  auto *c = static_cast<DecodeCtx *>(jd->device);
  n = std::min<size_t>(n, c->len - c->pos);
  if (buf != nullptr)
    memcpy(buf, c->src + c->pos, n);
  c->pos += n;
  return n;
}

UINT jpeg_out(JDEC *jd, void *bitmap, JRECT *r) {
  auto *c = static_cast<DecodeCtx *>(jd->device);
  const uint8_t *p = static_cast<const uint8_t *>(bitmap);
  for (int y = r->top; y <= r->bottom; y++) {
    const int dy = (y - c->y0) * c->box / c->side;
    for (int x = r->left; x <= r->right; x++, p += 3) {
      const int dx = (x - c->x0) * c->box / c->side;
      if (y >= c->y0 && x >= c->x0 && dy < c->box && dx < c->box)
        c->out[dy * c->box + dx] = ((p[0] & 0xF8) << 8) | ((p[1] & 0xFC) << 3) | (p[2] >> 3);
    }
  }
  return 1;
}
}  // namespace

bool SSCMACamera::draw_last(lv_obj_t *parent, int box) {
  if (!this->last_)
    return false;
  static constexpr size_t WORK_SIZE = 4096;  // TJpgDec needs ~3.1 kB
  auto *work = static_cast<uint8_t *>(heap_caps_malloc(WORK_SIZE, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  if (work == nullptr)
    return false;
  DecodeCtx ctx{this->last_->data.data(), this->last_->data.size(), 0, nullptr, box, 0, 0, 0};
  JDEC jd;
  bool ok = jd_prepare(&jd, jpeg_in, work, WORK_SIZE, &ctx) == JDR_OK;
  if (ok) {
    if (this->image_ != nullptr)
      lv_image_cache_drop(&this->dsc_);  // LVGL may cache the old pixels
    this->pixels_.assign(static_cast<size_t>(box) * box, 0);
    ctx.out = this->pixels_.data();
    ctx.side = std::min<int>(jd.width, jd.height);
    ctx.x0 = (jd.width - ctx.side) / 2;
    ctx.y0 = (jd.height - ctx.side) / 2;
    ok = jd_decomp(&jd, jpeg_out, 0) == JDR_OK;
  }
  heap_caps_free(work);
  if (!ok) {
    ESP_LOGW(TAG, "JPEG decode failed");
    return false;
  }

  this->dsc_.header.magic = LV_IMAGE_HEADER_MAGIC;
  this->dsc_.header.cf = LV_COLOR_FORMAT_RGB565;
  this->dsc_.header.w = box;
  this->dsc_.header.h = box;
  this->dsc_.header.stride = box * 2;
  this->dsc_.data_size = this->pixels_.size() * 2;
  this->dsc_.data = reinterpret_cast<const uint8_t *>(this->pixels_.data());

  if (this->frame_ == nullptr || lv_obj_get_parent(this->frame_) != parent) {
    // Round frame that clips the picture; behind the page's other widgets
    this->frame_ = lv_obj_create(parent);
    lv_obj_set_style_radius(this->frame_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(this->frame_, true, 0);
    lv_obj_set_style_border_width(this->frame_, 0, 0);
    lv_obj_set_style_pad_all(this->frame_, 0, 0);
    lv_obj_set_style_bg_opa(this->frame_, LV_OPA_TRANSP, 0);
    lv_obj_set_scrollable(this->frame_, false);
    lv_obj_set_clickable(this->frame_, false);
    lv_obj_move_to_index(this->frame_, 0);
    this->image_ = lv_image_create(this->frame_);
  }
  lv_obj_set_size(this->frame_, box, box);
  lv_obj_center(this->frame_);
  lv_image_set_src(this->image_, &this->dsc_);
  lv_obj_center(this->image_);
  lv_obj_invalidate(this->frame_);
  return true;
}
#endif

}  // namespace esphome::sscma
