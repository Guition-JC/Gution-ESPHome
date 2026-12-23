#pragma once

#include <array>
#include <cstring>
#include <mutex>
#include <esp_attr.h>
#include <esp_avrc_api.h>
#include <esp_timer.h>
#include "esphome/core/log.h"
#include "jc_cover_jpeg.h"

namespace jc_cover {

using Handle = std::array<uint8_t, ESP_AVRC_CA_IMAGE_HANDLE_LEN>;
constexpr size_t MAX_BYTES = 96 * 1024;
constexpr char TAG[] = "jc_cover";
EXT_RAM_NOINIT_ATTR static uint16_t pixels[120 * 120];

enum class Link { DOWN, OPENING, UP, CLOSING };
struct Session {
  bool supported{}, complete{}, bad{};
  Link link{Link::DOWN};
  Handle wanted{}, pending{}, displayed{};
  unsigned attempts{};
  int64_t deadline{}, retry_at{};
  size_t used{};
};
inline Session state;
inline std::mutex mutex;
inline uint32_t session_id{};
inline uint8_t *buffer = nullptr;

// 句柄只在同一 OBEX 会话内有效。连接关闭后不能复用旧句柄。
inline void reset() {
  std::lock_guard<std::mutex> lock(mutex);
  state = {};
  ++session_id;
}

inline void features(bool supported) {
  std::lock_guard<std::mutex> lock(mutex);
  state.supported = supported;
}

inline void link_changed(bool up) {
  std::lock_guard<std::mutex> lock(mutex);
  bool supported = state.supported;
  state = {};
  state.supported = supported;
  state.link = up ? Link::UP : Link::DOWN;
  if (!up) state.retry_at = esp_timer_get_time() + 15000000;
  ++session_id;
}

inline void new_track() {
  std::lock_guard<std::mutex> lock(mutex);
  state.wanted = {};
  state.attempts = 0;
  // 旧传输仍需接收至 final。数据回调没有句柄，不能并发请求下一张。
}

inline void metadata(const uint8_t *data, int length) {
  if (!data || length != ESP_AVRC_CA_IMAGE_HANDLE_LEN) return;
  Handle handle;
  for (size_t i = 0; i < handle.size(); ++i) {
    if (data[i] < '0' || data[i] > '9') return;
    handle[i] = data[i];
  }
  std::lock_guard<std::mutex> lock(mutex);
  if (state.link != Link::UP || state.wanted == handle) return;
  state.wanted = handle;
  state.attempts = 0;
  state.retry_at = 0;
}

// BTC 任务只复制本次回调有效的分片，不分配内存、不解码、不访问 LVGL。
inline void receive(const esp_avrc_ct_cb_param_t *event) {
  const auto &part = event->cover_art_data;
  std::lock_guard<std::mutex> lock(mutex);
  if (state.link != Link::UP || !state.pending[0] || state.complete) return;
  if (part.status != ESP_BT_STATUS_SUCCESS || part.data_len > MAX_BYTES - state.used ||
      (part.data_len && !part.p_data)) state.bad = true;
  if (!state.bad && part.data_len) {
    std::memcpy(buffer + state.used, part.p_data, part.data_len);
    state.used += part.data_len;
  }
  state.complete = part.final;
}

struct Result {
  bool linked, visible, changed;
};

// 仅由音乐页的主循环调用。独占一块有界的 PSRAM 接收区，完整帧到达后
// 停止写入，解码结束才允许下一次 GET。串口诊断不记录曲名或图像内容。
inline Result poll(bool active) {
  if (!active) return {};
  std::unique_lock<std::mutex> lock(mutex);
  auto &s = state;
  const auto now = esp_timer_get_time();
  const auto session = session_id;
  if (!s.supported) return {};
  if (s.link == Link::DOWN && now >= s.retry_at) {
    s.link = Link::OPENING;
    s.deadline = now + 12000000;
    lock.unlock();
    const auto error = esp_avrc_ct_cover_art_connect(ESP_AVRC_CA_MTU_MAX);
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "OBEX open: %s", esp_err_to_name(error));
      lock.lock();
      if (session == session_id) {
        s.link = Link::DOWN;
        s.retry_at = now + 30000000;
      }
    }
    return {};
  }
  if ((s.link == Link::OPENING || (s.pending[0] && !s.complete && s.link == Link::UP))
      && now >= s.deadline) {
    s.link = Link::CLOSING;
    s.deadline = now + 10000000;
    lock.unlock();
    ESP_LOGW(TAG, "Cover transfer timeout");
    esp_avrc_ct_cover_art_disconnect();
    return {};
  }
  if (s.link == Link::CLOSING && now >= s.deadline) {
    // 未收到关闭确认时，禁止把迟到分片交给新请求，等待 AVRCP 重连。
    s.supported = false;
  }
  if (s.link != Link::UP) return {};

  bool changed = false;
  if (s.complete) {
    const auto received = s.pending;
    if (received == s.wanted) {
      const size_t bytes = s.used;
      const bool valid = !s.bad && bytes != 0;
      lock.unlock();
      bool ok = valid && decode(buffer, bytes, pixels);
      lock.lock();
      if (session_id != session) return {};
      if (ok) {
        s.displayed = received;
        changed = true;
        ESP_LOGI(TAG, "Cover ready: %u bytes", unsigned(bytes));
      } else {
        ESP_LOGW(TAG, "Invalid or incomplete cover (%u bytes)", unsigned(bytes));
        s.retry_at = now + 1500000;
      }
    }
    s.pending = {};
    s.complete = false;
  }
  const bool visible = s.wanted[0] && s.wanted == s.displayed;
  if (!s.wanted[0] || visible || s.pending[0] || now < s.retry_at || s.attempts >= 2)
    return {true, visible, changed};

  if (!buffer) {
    jpeg_decode_memory_alloc_cfg_t cfg{};
    cfg.buffer_direction = JPEG_DEC_ALLOC_INPUT_BUFFER;
    size_t allocated{};
    lock.unlock();
    auto *memory = static_cast<uint8_t *>(jpeg_alloc_decoder_mem(MAX_BYTES, &cfg, &allocated));
    lock.lock();
    buffer = memory;
    if (session != session_id || !s.wanted[0]) return {};
    if (!buffer) {
      s.retry_at = now + 30000000;
      return {true, false, false};
    }
  }
  auto handle = s.wanted;
  s.pending = handle;
  s.used = 0;
  s.bad = false;
  s.deadline = now + 12000000;
  bool thumbnail = ++s.attempts == 1;
  lock.unlock();
  // 优先 BIP 缩略图。仅当失败时尝试指定尺寸的 JPEG，避免下载原始大图。
  static uint8_t descriptor[] =
      "<image-descriptor version=\"1.0\"><image encoding=\"JPEG\" pixel=\"200*200\"/></image-descriptor>";
  auto err = thumbnail ? esp_avrc_ct_cover_art_get_linked_thumbnail(handle.data()) :
                         esp_avrc_ct_cover_art_get_image(handle.data(), descriptor, sizeof(descriptor)-1);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Cover request: %s", esp_err_to_name(err));
    lock.lock();
    if (session == session_id) {
      s.pending = {};
      s.retry_at = now + 1500000;
    }
  }
  return {true, false, false};
}

}  // namespace jc_cover
