#pragma once

#include <atomic>
#include <bitset>
#include <cstring>
#include <esp_heap_caps.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include "esphome/components/lvgl/lvgl_esphome.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

extern "C" esp_err_t __real_esp_lcd_new_rgb_panel(const esp_lcd_rgb_panel_config_t *, esp_lcd_panel_handle_t *);

// ESP32-S31, ESP-IDF 6.1.1. The RGB instance and GDMA are disposable.
// The PSRAM buffers live as long as ESPHome's MipiRgb::fb_ alias.
namespace jc_rgb {
constexpr int SIDE = 480;
constexpr size_t ROW_BYTES = SIDE * sizeof(uint16_t);
static esp_lcd_panel_handle_t panel;
static esp_lcd_rgb_panel_config_t config;
// ESPHome 2026.12.1 MipiRgb::common_setup_ passes &this->handle_.
static esp_lcd_panel_handle_t *owner;
static bool stopped;
static bool triple;
static bool frame_events;
static void *frames[3];
static std::bitset<SIDE> stale[3];
static unsigned latest = 0;  // Last submission, initially the IDF scan buffer.
static unsigned draw = 1;    // Neither scanning nor awaiting scanout.
static bool complete;
static uint32_t submitted_ms;
static bool warned;

// Only atomic counters/flags cross the ISR boundary. Frame bookkeeping and copying
// runs in ESPHome's loop task, including retries when LVGL has gone idle.
static std::atomic<uint32_t> switching{0};
static_assert(decltype(switching)::is_always_lock_free);
static bool IRAM_ATTR frame_complete(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_data_t *, void *) {
  switching.store(0, std::memory_order_release);
  return false;
}

// VSYNC continues even without a pending GDMA link switch.
static std::atomic<uint32_t> vsyncs{0};
static bool IRAM_ATTR vsync(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_data_t *, void *) {
  vsyncs.fetch_add(1, std::memory_order_relaxed);
  return false;
}

static esp_err_t bind_events(esp_lcd_panel_handle_t handle) {
  esp_lcd_rgb_panel_event_callbacks_t callbacks{};
  callbacks.on_frame_buf_complete = frame_complete;
  callbacks.on_vsync = vsync;
  return esp_lcd_rgb_panel_register_event_callbacks(handle, &callbacks, nullptr);
}

static uint8_t *row(unsigned frame, int y) {
  return static_cast<uint8_t *>(frames[frame]) + y * ROW_BYTES;
}

static void sync_row(int y) {
  if (stale[draw][y]) {
    std::memcpy(row(draw, y), row(latest, y), ROW_BYTES);
    stale[draw][y] = false;
  }
}

static void try_present() {
  if (stopped || !complete)
    return;
  if (switching.load(std::memory_order_acquire)) {
    if (!warned && esphome::millis() - submitted_ms >= 100) {
      ESP_LOGW("jc_rgb", "Waiting for RGB frame completion, keeping current buffers");
      warned = true;
    }
    return;
  }

  // Finish only the rows missed while this buffer was out of rotation.
  for (int y = 0; y < SIDE; ++y)
    sync_row(y);

  // S31 direct DMA signals a link switch only on submission. Arm first
  // so a fast completion cannot be lost between draw_bitmap and the store.
  switching.store(1, std::memory_order_release);
  esp_err_t err = esp_lcd_panel_draw_bitmap(panel, 0, 0, SIDE, SIDE, frames[draw]);
  if (err != ESP_OK) {
    switching.store(0);
    if (!warned)
      ESP_LOGE("jc_rgb", "RGB frame submission failed: %s", esp_err_to_name(err));
    warned = true;
    return;
  }
  submitted_ms = esphome::millis();
  warned = false;
  complete = false;
  latest = draw;
  draw = (draw + 1) % 3;
}

static void flush(lv_display_t *disp, const lv_area_t *area, uint8_t *pixels) {
  auto *ui = static_cast<esphome::lvgl::LvglComponent *>(lv_display_get_user_data(disp));
  if (area->x1 < 0 || area->y1 < 0 || area->x2 >= SIDE || area->y2 >= SIDE ||
      area->x2 < area->x1 || area->y2 < area->y1) {
    ESP_LOGE("jc_rgb", "LVGL flush outside 480x480 panel");
  } else if (!stopped && !ui->is_paused()) {
    const size_t stride = lv_display_get_buf_active(disp)->header.stride;
    const size_t bytes = lv_area_get_width(area) * sizeof(uint16_t);
    for (int y = area->y1; y <= area->y2; ++y) {
      // Multiple rectangles can share a row. Restore it once, before its
      // first partial write. Full-width blocks replace the row outright.
      if (bytes != ROW_BYTES)
        sync_row(y);
      std::memcpy(row(draw, y) + area->x1 * sizeof(uint16_t), pixels, bytes);
      pixels += stride;
      stale[draw][y] = false;
      stale[(draw + 1) % 3][y] = true;
      stale[(draw + 2) % 3][y] = true;
    }
    // If the previous swap is still pending, merge subsequent LVGL updates
    // into this same free frame until we can present it.
    complete = lv_display_flush_is_last(disp);
    if (complete)
      try_present();
  }
  lv_display_flush_ready(disp);
}

static void attach(esphome::lvgl::LvglComponent *ui) {
  auto *disp = ui->get_disp();
  if (!triple || !disp || ui->get_rotation() != esphome::display::DISPLAY_ROTATION_0_DEGREES ||
      lv_display_get_horizontal_resolution(disp) != SIDE ||
      lv_display_get_vertical_resolution(disp) != SIDE ||
      lv_display_get_color_format(disp) != LV_COLOR_FORMAT_RGB565 ||
      lv_display_get_render_mode(disp) != LV_DISPLAY_RENDER_MODE_PARTIAL ||
      esp_lcd_rgb_panel_get_frame_buffer(panel, 3, &frames[0], &frames[1], &frames[2]) != ESP_OK) {
    ESP_LOGW("jc_rgb", "TRIPLE_PARTIAL unavailable, keeping ESPHome flush");
    return;
  }
  esp_err_t err = bind_events(panel);
  if (err != ESP_OK) {
    ESP_LOGE("jc_rgb", "Keeping ESPHome flush, RGB callback failed: %s", esp_err_to_name(err));
    return;
  }
  frame_events = true;
  stale[1].set();
  stale[2].set();
  lv_display_set_flush_cb(disp, flush);
  ESP_LOGI("jc_rgb", "TRIPLE_PARTIAL enabled: RGB565, 3 PSRAM frames, direct GDMA");
}
// Call only with LVGL paused and the last submission drained.
static bool detach() {
  if (!owner || !panel) return false;
  stopped = true;
  const auto err = esp_lcd_panel_del(panel);
  if (err != ESP_OK) {
    ESP_LOGE("jc_rgb", "Panel deletion failed: %s", esp_err_to_name(err));
    stopped = false;
    return false;
  }
  panel = *owner = nullptr;
  // IDF starts every new RGB instance on frame 0.
  if (latest != 0) std::memcpy(frames[0], frames[latest], SIDE * ROW_BYTES);
  latest = 0;
  draw = 1;
  stale[0].reset();
  stale[1].set();
  stale[2].set();
  complete = warned = false;
  switching.store(0);
  return true;
}

static esp_err_t recreate() {
  esp_lcd_panel_handle_t fresh = nullptr;
  auto err = __real_esp_lcd_new_rgb_panel(&config, &fresh);
  if (err != ESP_OK) return err;
  vsyncs.store(0);
  if (frame_events) err = bind_events(fresh);
  if (err == ESP_OK) err = esp_lcd_panel_reset(fresh);
  if (err == ESP_OK) err = esp_lcd_panel_init(fresh);
  if (err != ESP_OK) {
    esp_lcd_panel_del(fresh);
    return err;
  }
  panel = *owner = fresh;
  return ESP_OK;
}

static esp_err_t create(const esp_lcd_rgb_panel_config_t &initial, esp_lcd_panel_handle_t *out, size_t count) {
  config = initial;
  config.num_fbs = count;
  if (count == 3) {
    // Match Espressif's S31 demo. Single-buffer ESPHome fallback uses CPU
    // writes without cache flush, so retain its original bounce path.
    config.bounce_buffer_size_px = 0;
    config.dma_burst_size = 128;
  }
  esp_err_t err = ESP_OK;
  for (size_t i = 0; i < count; ++i) {
    config.user_fbs[i] = heap_caps_aligned_calloc(128, SIDE, ROW_BYTES,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    if (!config.user_fbs[i]) {
      err = ESP_ERR_NO_MEM;
      break;
    }
  }
  if (err == ESP_OK) err = __real_esp_lcd_new_rgb_panel(&config, out);
  if (err != ESP_OK) {
    for (auto &fb : config.user_fbs) {
      heap_caps_free(fb);
      fb = nullptr;
    }
    return err;
  }
  owner = out;
  panel = *out;
  triple = count == 3;
  return ESP_OK;
}
}  // namespace jc_rgb

extern "C" esp_err_t __wrap_esp_lcd_new_rgb_panel(const esp_lcd_rgb_panel_config_t *config,
                                                  esp_lcd_panel_handle_t *out) {
  if (config->timings.h_res != jc_rgb::SIDE || config->timings.v_res != jc_rgb::SIDE ||
      config->data_width != 16 || config->num_fbs != 1 || !config->flags.fb_in_psram ||
      config->bounce_buffer_size_px != jc_rgb::SIDE * 10 || config->flags.refresh_on_demand)
    return __real_esp_lcd_new_rgb_panel(config, out);

  auto err = jc_rgb::create(*config, out, 3);
  if (err == ESP_ERR_NO_MEM) {
    ESP_LOGW("jc_rgb", "Insufficient memory for 3 frames, retrying single buffer");
    err = jc_rgb::create(*config, out, 1);
  }
  return err;
}
