#pragma once

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <esp_avrc_api.h>
#include <esp_timer.h>

namespace jc_bt {

extern std::atomic<bool> connected, remote, failed;

// BTC 回调只缓存数据，UI 主循环按需发起请求。锁内不调用蓝牙或 LVGL。
struct Track {
  char title[128]{}, artist[128]{};
  int position_ms{-1}, duration_ms{-1};
};

struct TrackCache {
  Track shown, incoming;
  uint64_t uid{};
  int64_t next_info{}, next_status{}, last_info{};
  int64_t switch_until{}, settle_until{};
  bool cover_requested{};

  void publish(int64_t now) {
    // 同一条响应的标题和歌手分两次回调，留出很短的合并窗口。
    if (now < settle_until) return;
    if (switch_until && !incoming.title[0] && now < switch_until) return;
    // 已确认的新曲不能沿用旧曲缺失的字段。其余情况只合并有效值，
    // 不因暂停、漏包或长时间未打开音乐页而把已有内容变回占位符。
    // 歌词模式下同一首歌的标题也会频繁变化，标题本身不作为换曲依据。
    if (switch_until) {
      shown = {};
      switch_until = 0;
    }
    if (incoming.title[0]) std::memcpy(shown.title, incoming.title, sizeof(shown.title));
    if (incoming.artist[0]) std::memcpy(shown.artist, incoming.artist, sizeof(shown.artist));
    if (incoming.duration_ms > 0) shown.duration_ms = incoming.duration_ms;
    if (incoming.position_ms >= 0) shown.position_ms = incoming.position_ms;
    incoming = {};
  }
};

inline std::mutex track_mutex;
inline TrackCache track_cache;

// 只有断开连接或重建会话才立即清空快照。
inline void clear_track() {
  std::lock_guard<std::mutex> lock(track_mutex);
  track_cache = {};
}

inline void request_track() {
  std::lock_guard<std::mutex> lock(track_mutex);
  track_cache.next_info = track_cache.next_status = 0;
}

// 返回值仅表示曲目 UID 发生了可信的变化。协议中的一次性通知仍需重新注册。
inline bool track_notice(const uint8_t (&uid)[8]) {
  uint64_t value;
  std::memcpy(&value, uid, sizeof(value));
  std::lock_guard<std::mutex> lock(track_mutex);
  auto &c = track_cache;
  if (value == 0 || value == UINT64_MAX || value == c.uid) {
    // 非浏览型播放器可以一直发全零，全 FF 则可能只是一瞬间未选中曲目。
    // 尽早复查文字并限制频率，不据此丢弃已显示的信息。
    if (c.next_info > c.last_info + 750000) c.next_info = c.last_info + 750000;
    return false;
  }
  // 首次收到的有效 UID 可能只是当前曲目的补报，先建立基线。
  if (!c.uid && c.shown.title[0]) {
    c.uid = value;
    c.next_info = c.next_status = 0;
    return false;
  }
  c.uid = value;
  c.incoming = {};
  c.next_info = c.next_status = c.settle_until = 0;
  c.switch_until = esp_timer_get_time() + 4000000;
  return true;
}

// attr_text 只在回调期间有效，不保证 NUL 结尾。只接受完整的 UTF-8，
// 在字符边界截断过长内容，忽略空白和损坏的回包。
inline bool track_text(char (&dest)[128], const uint8_t *src, int length) {
  int i = 0;
  while (src && i < length && i < 127 && src[i]) {
    const uint8_t c = src[i];
    if (c < 0x80) {
      dest[i++] = c < 32 || c == 127 ? ' ' : char(c);
      continue;
    }
    if (c < 0xC2 || c > 0xF4) return false;
    const int n = c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    if (i + n > 127) break;
    if (i + n > length) return false;
    const uint8_t second = src[i + 1];
    if ((c == 0xE0 && second < 0xA0) || (c == 0xED && second >= 0xA0) ||
        (c == 0xF0 && second < 0x90) || (c == 0xF4 && second >= 0x90)) return false;
    for (int j = 1; j < n; ++j)
      if ((src[i + j] & 0xC0) != 0x80) return false;
    std::memcpy(dest + i, src + i, n);
    i += n;
  }
  while (i && dest[i - 1] == ' ') --i;
  dest[i] = 0;
  return i != 0;
}

inline void track_metadata(const esp_avrc_ct_cb_param_t *p) {
  const auto &attr = p->meta_rsp;
  if (attr.attr_id != ESP_AVRC_MD_ATTR_TITLE && attr.attr_id != ESP_AVRC_MD_ATTR_ARTIST) return;
  char text[128]{};
  if (!track_text(text, attr.attr_text, attr.attr_length)) return;
  std::lock_guard<std::mutex> lock(track_mutex);
  auto &c = track_cache;
  std::memcpy(attr.attr_id == ESP_AVRC_MD_ATTR_TITLE ? c.incoming.title : c.incoming.artist,
              text, sizeof(text));
  c.settle_until = esp_timer_get_time() + 50000;
}

inline void track_play_status(const esp_avrc_ct_cb_param_t *p) {
  const auto &rsp = p->play_status_rsp;
  std::lock_guard<std::mutex> lock(track_mutex);
  auto &next = track_cache.incoming;
  const bool duration_ok = rsp.song_length && rsp.song_length <= INT32_MAX;
  if (duration_ok) next.duration_ms = int(rsp.song_length);
  // 0/0 和 0xFFFFFFFF 不是有效进度。长度有效时允许进度回到起点。
  if (rsp.song_position <= INT32_MAX && (rsp.song_position || duration_ok))
    next.position_ms = int(rsp.song_position);
}

inline Track track(bool request_cover = false) {
  if (!connected || failed) return {};
  static unsigned info_label{}, status_label{};
  const int64_t now = esp_timer_get_time();
  bool info_due, status_due;
  Track result;
  {
    std::lock_guard<std::mutex> lock(track_mutex);
    auto &c = track_cache;
    // AVRCP 可能短暂重连，A2DP 仍在播放时保留最后一次快照。
    if (!remote) return c.shown;
    c.publish(now);
    result = c.shown;
    info_due = now >= c.next_info || (request_cover && !c.cover_requested);
    c.cover_requested = request_cover;
    status_due = now >= c.next_status;
    if (info_due) {
      c.last_info = now;
      c.next_info = now + (c.switch_until || !result.title[0] ? 1000000 : 5000000);
    }
    if (status_due) c.next_status = now + 1000000;
  }
  if (info_due) {
    uint8_t mask = ESP_AVRC_MD_ATTR_TITLE | ESP_AVRC_MD_ATTR_ARTIST;
    if (request_cover) mask |= ESP_AVRC_MD_ATTR_COVER_ART;
    esp_avrc_ct_send_metadata_cmd(12 + (info_label++ & 1), mask);
  }
  if (status_due) esp_avrc_ct_send_get_play_status_cmd(8 + (status_label++ & 3));
  return result;
}

}  // namespace jc_bt
