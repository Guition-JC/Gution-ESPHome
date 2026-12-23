#pragma once

#include <algorithm>
#include <cmath>
#include <esp_pm.h>
#include <esp_system.h>
#include "esphome/components/light/light_state.h"
#include "esphome/components/lvgl/lvgl_esphome.h"
#include "esphome/components/number/number.h"
#include "esphome/core/hal.h"
#include "jc4848f540_panel.h"

// 仅 ESPHome 主循环操作背光和 LVGL。未通过板级启动检查或温升测试时不接管。
namespace jc_power {
enum class Stage { BRIGHT, DIM, OFF };
inline Stage stage = Stage::OFF;
inline esphome::light::LightState *backlight = nullptr;
inline esphome::lvgl::LvglComponent *ui = nullptr;
inline float *normal = nullptr;
inline uint64_t last_activity;
inline bool writing, held, manual_off;

// ST7123 normally requests a coordinate read on each falling edge.
// Latch even a short pulse that carries no valid XY or release packet.
constexpr gpio_num_t TP_INT = GPIO_NUM_45;
inline gpio_isr_t touch_isr;
inline void *touch_arg;
inline std::atomic<uint32_t> irq_pending{0};
inline uint64_t ignore_until;
static void IRAM_ATTR tp_interrupt(void *) {
  irq_pending.store(1, std::memory_order_relaxed);
  touch_isr(touch_arg);
}

inline void apply(Stage next, float brightness) {
  if (stage == next && backlight->remote_values.get_brightness() == brightness)
    return;
  stage = next;
  const bool off = next == Stage::OFF;
  if (off && !ui->is_paused()) ui->set_paused(true, false);
  // 自动熄屏时也写回常亮值，HA 随后直接开灯即可恢复正常亮度。
  writing = true;
  backlight->make_call().set_state(!off).set_brightness(brightness).set_save(false).perform();
  writing = false;
}

inline void wake() {
  if (!backlight) return;
  last_activity = esphome::millis_64();
  manual_off = false;
  // 立即恢复背光，LVGL 单独等待唤醒手势释放。
  apply(Stage::BRIGHT, *normal);
}

inline void begin(esphome::light::LightState *light, esphome::lvgl::LvglComponent *display,
                  float &brightness, esphome::number::Number *slider) {
  backlight = light;
  ui = display;
  normal = &brightness;
  auto publish_percent = [slider]() {
    slider->publish_state(std::max(1.0f, std::round(*normal * 100.0f)));
  };
  publish_percent();
  backlight->add_remote_values_callback([publish_percent]() {
    if (writing) return;
    const auto &v = backlight->remote_values;
    manual_off = !v.is_on() || v.get_brightness() <= 0;
    if (!manual_off) {
      *normal = v.get_brightness();
      publish_percent();
      last_activity = esphome::millis_64();
    }
    stage = manual_off ? Stage::OFF : Stage::BRIGHT;
    if (manual_off && !ui->is_paused()) ui->set_paused(true, false);
  });
  wake();
}

inline void touch(bool pressed) {
  if (!jc_panel::touch_wake && (stage == Stage::OFF || !jc_panel::ready())) {
    held = false;
    return;
  }
  if (pressed && stage == Stage::OFF)
    ESP_LOGI("jc_power", "TP coordinate wake");
  held = pressed;
  wake();
}

inline void service(jc_panel::Touch *tp) {
  if (!backlight) return;
  const auto now = esphome::millis_64();
  const bool irq = irq_pending.exchange(false);
  if (jc_panel::touch_wake && tp && stage == Stage::OFF && (irq || gpio_get_level(TP_INT) == 0)) {
    ESP_LOGI("jc_power", "TP_INT GPIO45 wake, edge=%d", int(irq));
    ignore_until = now + 150;
    wake();
  }
  const bool off = stage == Stage::OFF;
  // 低亮时手动关灯也要恢复关灯状态下的亮度，避免下次从 HA 开灯记住低亮值。
  if (manual_off) apply(Stage::OFF, *normal);
  static bool masked = false;
  if (!jc_panel::touch_wake && off) {
    held = false;
    if (tp && touch_isr && !masked) masked = gpio_intr_disable(TP_INT) == ESP_OK;
  }
  if (!off && masked && jc_panel::ready() && gpio_intr_enable(TP_INT) == ESP_OK) {
    masked = false;
    // Drain any pending touch report. A pin already low has no new falling edge.
    touch_isr(touch_arg);
    ignore_until = now + 150;
  }
  if (!off && !held && now >= ignore_until && jc_panel::ready() && ui->is_paused()) {
    last_activity = now;
    ui->set_paused(false, false);
  }
}

inline void tick(uint32_t dim_s, uint32_t off_s, float dim_percent, bool keep_awake) {
  if (!backlight || manual_off || held || (stage != Stage::OFF && !jc_panel::ready())) return;
  const auto now = esphome::millis_64();
  if (keep_awake) last_activity = now;
  const auto idle = (now - last_activity) / 1000;
  // 两个时间均从最后一次交互算起。0 单独禁用该阶段，熄屏优先。
  if (off_s && idle >= off_s)
    apply(Stage::OFF, *normal);
  else if (dim_s && idle >= dim_s)
    apply(Stage::DIM, std::min(*normal, dim_percent / 100.0f));
  else
    apply(Stage::BRIGHT, *normal);
}
}  // namespace jc_power

// Share the existing ESPHome registration. A second gpio_isr_handler_add()
// for GPIO45 would replace the touchscreen driver and break normal touches.
extern "C" esp_err_t __real_gpio_isr_handler_add(gpio_num_t, gpio_isr_t, void *);
extern "C" esp_err_t __wrap_gpio_isr_handler_add(gpio_num_t pin, gpio_isr_t fn, void *arg) {
  if (pin != jc_power::TP_INT || !fn) return __real_gpio_isr_handler_add(pin, fn, arg);
  jc_power::touch_isr = fn;
  jc_power::touch_arg = arg;
  auto err = __real_gpio_isr_handler_add(pin, jc_power::tp_interrupt, nullptr);
  ESP_LOGI("jc_power", "TP_INT GPIO45 ISR: %s", esp_err_to_name(err));
  return err;
}
