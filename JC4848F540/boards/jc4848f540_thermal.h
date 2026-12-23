#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include "esphome/core/preferences.h"

namespace jc_thermal {

struct Profile {
  float base, light, tau_base, tau_light, bias;

  constexpr Profile() : base(0), light(0), tau_base(0), tau_light(0), bias(0) {}
  constexpr Profile(double b, double l, double tb, double tl, double offset = 0)
      : base(b), light(l), tau_base(tb), tau_light(tl), bias(offset) {}

  bool empty() const { return base == 0 && light == 0 && tau_base == 0 && tau_light == 0 && bias == 0; }
  bool valid() const {
    return std::abs(bias) <= 10 && base >= 0 && light >= 0 && base + light <= 30 &&
           tau_base >= 10 && tau_base <= 1800 && tau_light >= 10 && tau_light <= 1800;
  }
};

struct Reading {
  uint32_t ms;
  float pwm, raw, raw_rh, temp, rh;
};

inline Profile profile{};
inline Reading reading{};
inline esphome::ESPPreferenceObject storage;

// 两个独立的一阶热响应。基础项包含持续刷新的 RGB/LCD，背光项跟随 PWM。
inline float approach(float value, float target, float seconds, float tau) {
  return target + (value - target) * std::exp(-seconds / tau);
}

// WMO No. 8, Annex 4.B: 在水汽分压不变时将局部 RH 折算到环境温度。
inline float humidity(float rh, float raw, float ambient) {
  auto exponent = [](float t) { return 17.62f * t / (243.12f + t); };
  return std::clamp(rh * std::exp(exponent(raw) - exponent(ambient)), 0.0f, 100.0f);
}

inline void begin(Profile preset, bool test, float *heat) {
  storage = esphome::global_preferences->make_preference<Profile>(
      esphome::fnv1_hash("jc4848f540_thermal_v2"), true);
  profile = preset;
  if (!test && profile.empty()) {
    Profile stored{};
    if (storage.load(&stored)) {
      if (stored.valid()) profile = stored;
    } else {
      // 旧版 NVS 只有四个 float，沿用原参数并将冷机偏差视为零。
      struct Legacy { float base, light, tb, tl; } old{};
      auto legacy = esphome::global_preferences->make_preference<Legacy>(
          esphome::fnv1_hash("jc4848f540_thermal_v1"), true);
      if (legacy.load(&old)) {
        Profile previous{old.base, old.light, old.tb, old.tl};
        if (previous.valid()) profile = previous;
      }
    }
  }
  if (test || !profile.valid() || !(heat[0] >= 0 && heat[0] <= profile.base &&
                                     heat[1] >= 0 && heat[1] <= profile.light))
    heat[0] = heat[1] = 0;
  if (profile.valid())
    ESP_LOGI("thermal", "base=%.3f light=%.3f tau_base=%.1f tau_light=%.1f bias=%.3f",
             profile.base, profile.light, profile.tau_base, profile.tau_light, profile.bias);
  else if (!test)
    ESP_LOGW("thermal", "No valid profile, using raw SHT4x readings");
}

inline const Reading &sample(uint32_t ms, float pwm, float t, float rh, float *heat) {
  const float dt = (ms - reading.ms) * 0.001f;  // 无符号差值允许 millis() 回绕
  reading = {ms, pwm, t, rh, t, rh};
  if (profile.valid()) {
    heat[0] = approach(heat[0], profile.base, dt, profile.tau_base);
    heat[1] = approach(heat[1], profile.light * pwm, dt, profile.tau_light);
    // 冷机读数偏差单独扣除。只有实际升温才参与相对湿度换算。
    const float local = t - profile.bias;
    reading.temp = local - heat[0] - heat[1];
    reading.rh = humidity(rh, local, reading.temp);
  }
  return reading;
}

}  // namespace jc_thermal
