#pragma once

#include "esphome/components/api/api_server.h"
#include "esphome/components/sha256/sha256.h"
#include "esphome/core/alloc_helpers.h"
#include "esphome/core/preferences.h"
#include <esp_random.h>
#include <esp_wifi.h>

#ifdef USE_API_NOISE_PSK_FROM_YAML
#error "Move the static encryption key from api to ota. See README.md."
#endif

namespace demo1_ha {

// 按钮默认隐藏。只有启动时读取配对状态后，才允许显示密钥。
inline bool paired = true;
inline esphome::ESPPreferenceObject paired_pref;

inline void mark_paired() {
  if (paired)
    return;
  paired = true;
  // 不等定时刷写，避免配对后立即断电又能看到密钥。
  if (!paired_pref.save(&paired) || !paired_pref.sync())
    ESP_LOGE("demo1_ha", "Could not persist HA pairing status");
}

// API setup 已加载本机保存的密钥。首次启动在接受客户端连接前同步写入并启用。
inline void ensure_key() {
  paired_pref = esphome::global_preferences->make_preference<bool>(esphome::fnv1_hash("demo1_ha_paired"), true);
  bool saved = false;
  paired = paired_pref.load(&saved) && saved;

  auto &server = *esphome::api::global_api_server;
  if (server.is_failed() || server.get_noise_ctx().has_psk())
    return;

  // 射频开启后 ESP32-S3 硬件 RNG 才有持续的熵源。
  uint8_t channel;
  wifi_second_chan_t secondary;
  if (esp_wifi_get_channel(&channel, &secondary) != ESP_OK) {
    server.mark_failed(LOG_STR("Wi-Fi unavailable for API key generation"));
    return;
  }

  esphome::noise::psk_t random{};
  esp_fill_random(random.data(), random.size());
  if (esphome::noise::NoiseContext::is_all_zeros(random)) {
    server.mark_failed(LOG_STR("API key generation failed"));
    return;
  }

  char mac[esphome::MAC_ADDRESS_BUFFER_SIZE];
  esphome::get_mac_address_into_buffer(mac);
  esphome::sha256::SHA256 hash;
  hash.init();
  hash.add(random.data(), random.size());
  hash.add(mac, sizeof(mac) - 1);
  hash.calculate();

  // set_noise_psk 只保存指针。禁用 save_noise_psk 的延迟切换，避免无密钥窗口。
  static esphome::noise::psk_t key;
  hash.get_bytes(key.data());
  if (esphome::noise::NoiseContext::is_all_zeros(key) || !server.save_noise_psk(key, false)) {
    server.mark_failed(LOG_STR("Could not persist API key"));
    return;
  }
  server.set_noise_psk(key.data());
}

inline std::string active_key() {
  auto &server = *esphome::api::global_api_server;
  if (paired || server.is_failed() || !server.get_noise_ctx().has_psk())
    return {};
  esphome::noise::psk_t key;
  server.get_noise_ctx().load_psk(key);
  return esphome::base64_encode(key.data(), key.size());
}

}  // namespace demo1_ha
