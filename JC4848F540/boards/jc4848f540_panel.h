#pragma once

#include <driver/gpio.h>
#include <esp_rom_sys.h>
#include "esphome/components/i2c/i2c.h"
#include "esphome/components/output/float_output.h"
#include "jc4848f540_rgb.h"

// JC4848F540 V0.2, ESP32-S31, IDF 6.1.1. Only the main loop touches
// the panel, the shared I2C bus or LVGL. TP_RESET and LCD_RESET are separate.
namespace jc_panel {
constexpr gpio_num_t CS = GPIO_NUM_36, SCK = GPIO_NUM_5, SDA = GPIO_NUM_0;
enum class Phase { RUNNING, DISPLAY_OFF, ARM_TOUCH, TP_DOWN, CHECK_TP, SLEEP, DSTB, RESET_LOW, INIT, CREATE, SETTLE };
inline Phase phase = Phase::RUNNING;
inline uint64_t deadline;
inline float requested, actual;
inline const uint8_t *sequence;
inline size_t length, pos;
inline bool touch_wake = false;
inline bool tp_restore_pending, misc_changed;
inline uint8_t tp_control, tp_misc, restore_attempts;
using Touch = esphome::i2c::I2CDevice;

inline void set_init_sequence(const uint8_t *data, size_t size) {
  sequence = data;
  length = size;
}

inline bool ready() { return phase == Phase::RUNNING; }
inline void after(Phase next, uint32_t ms) {
  phase = next;
  deadline = esphome::millis_64() + ms;
}

inline void write(esphome::output::FloatOutput *led, float level) {
  requested = level;
  actual = ready() ? level : 0.0f;
  led->set_level(actual);
}

// MODE0, 9 bits MSB first. Match MipiRgbSpi: assert CS separately for
// each command (D/C=0) and data byte (D/C=1).
inline void send(uint16_t word) {
  gpio_set_level(CS, 0);
  for (int bit = 8; bit >= 0; --bit) {
    gpio_set_level(SDA, (word >> bit) & 1);
    esp_rom_delay_us(4);
    gpio_set_level(SCK, 1);
    esp_rom_delay_us(4);
    gpio_set_level(SCK, 0);
  }
  esp_rom_delay_us(4);
  gpio_set_level(CS, 1);
  gpio_set_level(SDA, 0);
}

inline void park_pins() {
  // IDF releases all RGB pins on deletion. Keep the panel inputs at known
  // idle levels while borrowing D1/D2. New panel creation restores routing.
  gpio_set_level(CS, 1);
  const auto &cfg = jc_rgb::config;
  for (size_t i = 0; i < cfg.data_width; i++) {
    gpio_set_level(cfg.data_gpio_nums[i], 0);
    gpio_output_enable(cfg.data_gpio_nums[i]);
  }
  for (auto pin : {cfg.hsync_gpio_num, cfg.vsync_gpio_num, cfg.pclk_gpio_num, cfg.de_gpio_num}) {
    gpio_set_level(pin, pin == cfg.hsync_gpio_num || pin == cfg.vsync_gpio_num);
    gpio_output_enable(pin);
  }
}

// ST7102 TDDI 6.3, 6.8 and 6.9. With wake disabled, request ordinary
// Power Down even on firmware without the optional Smart Wake feature.
inline bool arm_touch(Touch *tp) {
  uint8_t flags, check;
  if (!tp->read_byte_reg16(0x0002, &tp_control) || (tp_control & 3) ||
      !tp->read_byte_reg16(0x00F0, &flags)) return false;
  misc_changed = false;
  if (!(flags & 0x80)) return !touch_wake;
  if (!tp->read_byte_reg16(0x00F1, &tp_misc)) return false;
  const uint8_t target = touch_wake ? tp_misc | 0x80 : tp_misc & ~0x80;
  if (target == tp_misc) return true;
  if (!tp->write_byte_reg16(0x00F1, target) ||
      !tp->read_byte_reg16(0x00F1, &check) || bool(check & 0x80) != touch_wake) {
    tp->write_byte_reg16(0x00F1, tp_misc);
    return false;
  }
  misc_changed = true;
  return true;
}

inline void restore_touch(Touch *tp) {
  if (!tp_restore_pending || !tp) return;
  if (tp->write_byte_reg16(0x0002, tp_control) &&
      (!misc_changed || tp->write_byte_reg16(0x00F1, tp_misc)))
    tp_restore_pending = false;
  else
    ESP_LOGW("jc_panel", "I2C error restoring TP");
}

// Reuse the exact boot command table including its delays and pixel format.
// Limit each main loop pass to one register (at most 48 data bytes).
inline void init_step() {
  if (pos == length) {
    after(Phase::CREATE, 10);
    return;
  }
  const uint8_t cmd = sequence[pos++];
  const uint8_t count = sequence[pos++];
  if (count == 0xFF) {
    after(Phase::INIT, cmd + 1);
    return;
  }
  send(cmd);
  for (int i = 0; i < (count & 0x7F); ++i) send(0x100 | sequence[pos++]);
}

inline void service(bool sleep, bool deep_standby, esphome::output::FloatOutput *led,
                    esphome::output::BinaryOutput *reset, Touch *tp) {
  if (!jc_rgb::owner || !sequence || (ready() && !sleep) ||
      (sleep && (phase == Phase::SLEEP || phase == Phase::DSTB)) || esphome::millis_64() < deadline) return;
  switch (phase) {
    case Phase::RUNNING:
      if (actual > 0 || jc_rgb::complete || jc_rgb::switching.load()) return;
      if (!jc_rgb::detach()) {
        after(Phase::RUNNING, 1000);
        return;
      }
      park_pins();
      send(0x28);
      after(Phase::DISPLAY_OFF, 200);
      break;
    case Phase::DISPLAY_OFF:
      send(0x10);
      after(Phase::ARM_TOUCH, 25);
      break;
    case Phase::ARM_TOUCH:
      tp_restore_pending = sleep && tp && arm_touch(tp);
      restore_attempts = 0;
      if (sleep && tp && !tp_restore_pending) ESP_LOGW("jc_panel", "TP sleep setup failed");
      after(Phase::TP_DOWN, 25);
      break;
    case Phase::TP_DOWN:
      if (tp_restore_pending && (!sleep || !tp || !tp->write_byte_reg16(0x0002, tp_control | 0x02)))
        restore_touch(tp);
      after(Phase::CHECK_TP, 80);  // >= 125 ms after SLPIN before any reset
      break;
    case Phase::CHECK_TP: {
      uint8_t status = 0xFF;
      const bool ok = tp && tp->read_byte_reg16(0x0001, &status);
      const uint8_t mode = status & 0x0F;
      if (touch_wake && tp_restore_pending && (!ok || (status & 0xF0) || (mode != 3 && mode != 6)))
        restore_touch(tp);
      // Keep the saved control byte even if a sleeping TP no longer ACKs.
      if (!tp) {
        ESP_LOGI("jc_panel", "RGB released, SLPIN sent, TP unavailable, skipping I2C");
      } else {
        ESP_LOGI("jc_panel", "RGB released, SLPIN sent, TP status=0x%02X Smart Wake=%d",
                 unsigned(status), int(touch_wake && tp_restore_pending));
        if (sleep && !touch_wake && (!ok || status != 0x05))
          ESP_LOGW("jc_panel", "TP Power Down not confirmed");
      }
      // ST7102 V0.22 Fig. 75: >100 ms after SLPIN (25 + 25 + 80 ms above).
      // Skip DSTB if an early wake arrived or TP gestures are required.
      if (sleep && deep_standby && !touch_wake) {
        send(0x4F);
        send(0x100 | 0x01);  // D/C=1 for the 9-bit SPI data word
        ESP_LOGI("jc_panel", "ST7102 DSTB sent: 0x4F 0x01");
        after(Phase::DSTB, 125);
      } else {
        if (sleep) ESP_LOGI("jc_panel", "ST7102 Sleep In only");
        after(Phase::SLEEP, 0);
      }
      break;
    }
    case Phase::SLEEP:
      restore_touch(tp);
      if (tp_restore_pending && ++restore_attempts < 3) {
        after(Phase::SLEEP, 50);
        return;
      }
      [[fallthrough]];
    case Phase::DSTB:
      // Exit DSTB via RESX first. Defer TP I2C until after initialization.
      reset->turn_off();
      after(Phase::RESET_LOW, 12);
      break;
    case Phase::RESET_LOW:
      reset->turn_on();
      pos = 0;
      after(Phase::INIT, 125);
      break;
    case Phase::INIT:
      init_step();
      break;
    case Phase::CREATE: {
      auto err = jc_rgb::recreate();
      if (err != ESP_OK) {
        ESP_LOGE("jc_panel", "RGB recreation failed: %s", esp_err_to_name(err));
        after(Phase::CREATE, 1000);
        return;
      }
      after(Phase::SETTLE, 60);
      break;
    }
    case Phase::SETTLE:
      if (jc_rgb::frame_events && jc_rgb::vsyncs.load() < 2) {
        if (esphome::millis_64() < deadline + 200) return;
        ESP_LOGW("jc_panel", "Missing VSYNC after wake, retrying");
        if (jc_rgb::detach()) after(Phase::CREATE, 500);
        return;
      }
      restore_touch(tp);
      if (tp_restore_pending && ++restore_attempts < 3) {
        after(Phase::SETTLE, 50);
        return;
      }
      jc_rgb::stopped = false;
      phase = Phase::RUNNING;
      write(led, requested);
      ESP_LOGI("jc_panel", "ST7102 initialized, RGB restarted, VSYNC=%u",
               unsigned(jc_rgb::vsyncs.load()));
      break;
  }
}
}  // namespace jc_panel
