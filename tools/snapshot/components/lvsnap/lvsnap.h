#pragma once
#include <lvgl.h>
#include <vector>
#include "esphome/core/alloc_helpers.h"
#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace lvsnap {
// Snapshot as RGB565 (bpp 2) or ARGB8888 (bpp 4); RLE records [u16 count LE]
// [pixel LE]; numbered base64 lines "D <n> <b64>"
inline void dump(lv_obj_t *obj, const char *name, int bpp = 2) {
  lv_obj_update_layout(obj);
  lv_draw_buf_t *b = lv_snapshot_take(obj, bpp == 2 ? LV_COLOR_FORMAT_RGB565 : LV_COLOR_FORMAT_ARGB8888);
  if (b == nullptr) {
    ESP_LOGE("snap", "FAIL %s", name);
    return;
  }
  const uint32_t w = b->header.w, h = b->header.h, stride = b->header.stride;
  ESP_LOGI("snap", "BEGIN %s %u %u %d", name, (unsigned) w, (unsigned) h, bpp);
  std::vector<uint8_t> out;
  int lines = 0;
  auto flush = [&](bool all) {
    while (out.size() >= 240 || (all && !out.empty())) {
      size_t n = std::min<size_t>(240, out.size());
      std::string s = esphome::base64_encode(out.data(), n);
      ESP_LOGI("snap", "D %d %s", lines++, s.c_str());
      out.erase(out.begin(), out.begin() + n);
      esphome::App.feed_wdt();
      esphome::delay(2);
    }
  };
  uint32_t run_px = 0, run_n = 0;
  auto emit = [&]() {
    uint8_t r[6] = {(uint8_t) run_n, (uint8_t) (run_n >> 8), (uint8_t) run_px, (uint8_t) (run_px >> 8),
                    (uint8_t) (run_px >> 16), (uint8_t) (run_px >> 24)};
    out.insert(out.end(), r, r + 2 + bpp);
    flush(false);
  };
  for (uint32_t y = 0; y < h; y++) {
    const uint8_t *row = b->data + y * stride;
    for (uint32_t x = 0; x < w; x++) {
      const uint32_t px = bpp == 2 ? reinterpret_cast<const uint16_t *>(row)[x]
                                   : reinterpret_cast<const uint32_t *>(row)[x];
      if (run_n > 0 && px == run_px && run_n < 65535) {
        run_n++;
      } else {
        if (run_n > 0)
          emit();
        run_px = px;
        run_n = 1;
      }
    }
  }
  emit();
  flush(true);
  ESP_LOGI("snap", "END %s", name);
  lv_draw_buf_destroy(b);
}

inline void page(lv_obj_t *screen, const char *name) {
  dump(screen, name);
  std::string top = std::string(name) + "@top";
  dump(lv_layer_top(), top.c_str(), 4);
}
}  // namespace lvsnap
