#pragma once

#include <memory>
#include <string>
#include <vector>

#include "esphome/components/camera/camera.h"
#include "esphome/components/spi/spi.h"
#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"

#ifdef USE_LVGL
#include <lvgl.h>
#endif

namespace esphome::sscma {

/// One JPEG picture, shared between the camera listeners (API) and the UI.
struct Jpeg {
  std::vector<uint8_t, RAMAllocator<uint8_t>> data;
};

class SSCMAImage : public camera::CameraImage {
 public:
  SSCMAImage(std::shared_ptr<Jpeg> jpeg, uint8_t requesters) : jpeg_(std::move(jpeg)), requesters_(requesters) {}
  uint8_t *get_data_buffer() override { return this->jpeg_->data.data(); }
  size_t get_data_length() override { return this->jpeg_->data.size(); }
  bool was_requested_by(camera::CameraRequester requester) const override {
    return (this->requesters_ & (1 << requester)) != 0;
  }

 protected:
  std::shared_ptr<Jpeg> jpeg_;
  uint8_t requesters_;
};

class SSCMAImageReader : public camera::CameraImageReader {
 public:
  void set_image(std::shared_ptr<camera::CameraImage> image) override {
    this->image_ = std::move(image);
    this->offset_ = 0;
  }
  size_t available() const override { return this->image_ ? this->image_->get_data_length() - this->offset_ : 0; }
  uint8_t *peek_data_buffer() override { return this->image_->get_data_buffer() + this->offset_; }
  void consume_data(size_t consumed) override { this->offset_ += consumed; }
  void return_image() override { this->image_.reset(); }

 protected:
  std::shared_ptr<camera::CameraImage> image_;
  size_t offset_{0};
};

class SSCMACamera : public camera::Camera,
                    public spi::SPIDevice<spi::BIT_ORDER_MSB_FIRST, spi::CLOCK_POLARITY_LOW, spi::CLOCK_PHASE_LEADING,
                                          spi::DATA_RATE_10MHZ> {
 public:
  void set_sync_pin(GPIOPin *pin) { this->sync_pin_ = pin; }
  void set_reset_pin(GPIOPin *pin) { this->reset_pin_ = pin; }
  void set_power_pin(GPIOPin *pin) { this->power_pin_ = pin; }
  void set_sensor_option(int opt) { this->sensor_option_ = opt; }
  /// Change the AT+SENSOR option (resolution) now, or at start-up if not ready yet.
  void set_resolution(int opt);

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  /// Take one picture; false if the chip isn't ready or a capture is running.
  bool capture();
  bool is_ready() const { return this->ready_; }
  bool is_capturing() const { return this->capturing_; }
  /// The last picture (JPEG), or nullptr.
  std::shared_ptr<Jpeg> last_image() const { return this->last_; }
#ifdef USE_LVGL
  /// Show the last picture on parent, centred and cropped to a circle of
  /// diameter box px (decoded with the ESP32-S3's ROM JPEG decoder).
  bool draw_last(lv_obj_t *parent, int box);
#endif

  void add_on_image_callback(std::function<void()> &&cb) { this->image_callback_.add(std::move(cb)); }
  void add_on_capture_error_callback(std::function<void()> &&cb) { this->error_callback_.add(std::move(cb)); }

  // camera::Camera
  void add_listener(camera::CameraListener *listener) override { this->listeners_.push_back(listener); }
  camera::CameraImageReader *create_image_reader() override { return new SSCMAImageReader(); }
  void request_image(camera::CameraRequester requester) override;
  void start_stream(camera::CameraRequester requester) override { this->request_image(requester); }
  void stop_stream(camera::CameraRequester requester) override {}

 protected:
  void send_(const std::string &cmd);
  uint16_t available_();
  void read_(uint8_t *dst, uint16_t len);
  void process_rx_();
  void handle_reply_(const char *frame, size_t len);
  void publish_(uint8_t requesters);
  void fail_capture_(const char *why);

  GPIOPin *sync_pin_{nullptr};
  GPIOPin *reset_pin_{nullptr};
  GPIOPin *power_pin_{nullptr};
  int sensor_option_{1};

  bool ready_{false};
  bool capturing_{false};
  uint8_t skip_frames_{0};  // stale frames still to drop in this capture
  uint8_t pending_requesters_{0};
  std::vector<char, RAMAllocator<char>> rx_;  // in PSRAM: a picture reply is tens of kB
  uint8_t *chunk_{nullptr};  // DMA-capable receive buffer
  uint32_t reply_until_{0};  // poll without sync until then
  uint32_t last_poll_{0};
  std::string chip_id_, chip_version_;
#ifdef USE_LVGL
  // Decoded picture shown by draw_last (RGB565, PSRAM)
  std::vector<uint16_t, RAMAllocator<uint16_t>> pixels_;
  lv_image_dsc_t dsc_{};
  lv_obj_t *frame_{nullptr};
  lv_obj_t *image_{nullptr};
#endif  // from AT+ID? / AT+VER?, for dump_config
  std::shared_ptr<Jpeg> last_;
  std::vector<camera::CameraListener *> listeners_;
  CallbackManager<void()> image_callback_;
  CallbackManager<void()> error_callback_;
};

class ImageTrigger : public Trigger<> {
 public:
  explicit ImageTrigger(SSCMACamera *parent) {
    parent->add_on_image_callback([this]() { this->trigger(); });
  }
};

class CaptureErrorTrigger : public Trigger<> {
 public:
  explicit CaptureErrorTrigger(SSCMACamera *parent) {
    parent->add_on_capture_error_callback([this]() { this->trigger(); });
  }
};

}  // namespace esphome::sscma
