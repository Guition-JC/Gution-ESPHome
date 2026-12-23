#pragma once

#include <cstdint>
#include <cstring>
#include <new>
#include <string>
#include <esp_heap_caps.h>
#include "esphome/components/font/font.h"
#include "esphome/components/json/json_util.h"
#include "esphome/components/unicode/unicode.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace jc_glyphs {
// All accesses run on the ESPHome/LVGL main loop. No network or allocation in draw callbacks.
constexpr size_t ARENA_BYTES = 512 * 1024;
constexpr size_t SLOTS = 960, BATCH = 6, BITMAP_BYTES = 32 * 32 / 2;

struct Metrics {
  uint32_t key, used;
  uint8_t w, h, advance;  // advance == 0 caches a negative cmap lookup
  int8_t x, y;
};

struct Arena {
  // Bucket links use slot + 1 so zero is the end of a chain.
  uint16_t head[256], next[SLOTS];
  Metrics entries[SLOTS];
  uint8_t pixels[SLOTS][BITMAP_BYTES];
  Metrics incoming[BATCH];
  uint8_t scratch[BATCH][BITMAP_BYTES];
  uint32_t clock;
  size_t count;

  static uint8_t bucket(uint32_t key) { return (key * 2654435761U) >> 24; }

  int lookup(uint32_t key) {
    for (uint16_t link = head[bucket(key)]; link; link = next[link - 1]) {
      const size_t i = link - 1;
      if (entries[i].key == key) {
        entries[i].used = ++clock;
        return int(i);
      }
    }
    return -1;
  }

  void insert(size_t index) {
    size_t slot = 0;
    if (count < SLOTS) {
      slot = count++;
    } else {
      for (size_t i = 1; i < SLOTS; ++i)
        if (clock - entries[i].used > clock - entries[slot].used) slot = i;
      auto *link = &head[bucket(entries[slot].key)];
      while (*link != slot + 1) link = &next[*link - 1];
      *link = next[slot];
    }
    auto &m = entries[slot];
    m = incoming[index];
    auto &first = head[bucket(m.key)];
    next[slot] = first;
    first = slot + 1;
    m.used = ++clock;
    memcpy(pixels[slot], scratch[index], (m.w * m.h + 1) / 2);
  }
};
static_assert(sizeof(Arena) <= ARENA_BYTES);
inline Arena *arena = nullptr;

inline void init() {
  void *mem = heap_caps_malloc(ARENA_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!mem) {
    ESP_LOGW("jc_glyphs", "PSRAM unavailable, keeping local fonts");
    return;
  }
  arena = new (mem) Arena{};
  ESP_LOGI("jc_glyphs", "512 KiB PSRAM, %u glyph slots", unsigned(SLOTS));
}

// Keep the original UTF-8 string: LV_LABEL_LONG_DOT can modify the label's own buffer.
struct Label {
  lv_obj_t *obj{};
  const esphome::font::Font *local{};
  lv_font_t primary{}, dynamic{};
  std::string value;
  uint8_t size{};
  mutable bool dirty{};

  uint32_t key(uint32_t cp) const { return (uint32_t(size) << 21) | cp; }

  static bool describe(const lv_font_t *font, lv_font_glyph_dsc_t *d, uint32_t cp, uint32_t) {
    auto *label = static_cast<const Label *>(font->dsc);
    const int slot = arena->lookup(label->key(cp));
    if (slot < 0) {
      label->dirty = true;  // Also covers eviction while this string is unchanged.
      return false;
    }
    const auto &m = arena->entries[slot];
    if (!m.advance) return false;
    d->adv_w = m.advance;
    d->box_w = m.w;
    d->box_h = m.h;
    d->ofs_x = m.x;
    d->ofs_y = m.y;
    d->format = LV_FONT_GLYPH_FORMAT_A4;
    d->gid.index = slot;
    d->is_placeholder = 0;
    return true;
  }

  static const void *bitmap(lv_font_glyph_dsc_t *d, lv_draw_buf_t *buf) {
    if (!buf || d->gid.index >= arena->count) return nullptr;
    const auto *src = arena->pixels[d->gid.index];
    const auto stride = buf->header.stride;
    if (stride < d->box_w || stride * d->box_h > buf->data_size) return nullptr;
    size_t n = 0;
    for (unsigned row = 0; row < d->box_h; ++row) {
      auto *out = buf->data + row * stride;
      for (unsigned col = 0; col < d->box_w; ++col, ++n) {
        const uint8_t pair = src[n / 2];
        out[col] = ((n & 1) ? (pair & 15) : (pair >> 4)) * 17;
      }
    }
    return buf;
  }

  void bind(lv_obj_t *widget, const esphome::font::Font *font, uint8_t px) {
    obj = widget;
    local = font;
    size = px;
    primary = *local->get_lv_font();
    if (arena) {
      dynamic.line_height = primary.line_height;
      dynamic.base_line = primary.base_line;
      dynamic.dsc = this;
      dynamic.get_glyph_dsc = describe;
      dynamic.get_glyph_bitmap = bitmap;
      primary.fallback = &dynamic;
    }
    lv_obj_set_style_text_font(obj, &primary, 0);
  }

  void set(const char *text) {
    if (!obj || value == text) return;
    value = text;
    dirty = true;
    lv_label_set_text(obj, value.c_str());
  }
};
inline Label title, artist;

struct Request {
  Label *pending{};
  uint32_t ticket{}, codes[BATCH]{}, sent_at{}, failed_at{};
  size_t count{};
  bool delayed{}, warned{}, artist_first{};

  bool collect(Label &label) {
    if (!label.dirty) return false;
    count = 0;
    for (const char *p = label.value.c_str(); *p && count < BATCH;) {
      size_t len;
      const uint32_t cp = esphome::unicode::extract_unicode_codepoint(p, &len);
      if (!len) break;
      p += len;
      if (cp < 32 || label.local->find_glyph(cp) || arena->lookup(label.key(cp)) >= 0) continue;
      size_t i = 0;
      while (i < count && codes[i] != cp) ++i;
      if (i == count) codes[count++] = cp;
    }
    if (!count) {
      label.dirty = false;
      return false;
    }
    pending = &label;
    ++ticket;
    sent_at = esphome::millis();
    warned = false;
    artist_first = &label == &title;
    return true;
  }

  bool prepare() {
    if (!arena) return false;
    const uint32_t now = esphome::millis();
    if (pending) {
      // ESPHome owns the response callback until a reply or disconnect. Never stack retries.
      if (!warned && now - sent_at >= 10000) {
        warned = true;
        ESP_LOGW("jc_glyphs", "No response, check HA action permissions and reconnect");
      }
      return false;
    }
    if (delayed && now - failed_at < 60000) return false;
    delayed = false;
    return artist_first ? collect(artist) || collect(title) : collect(title) || collect(artist);
  }

  std::string code_list() const {
    std::string result;
    for (size_t i = 0; i < count; ++i) {
      if (i) result += ',';
      result += std::to_string(codes[i]);
    }
    return result;
  }

  void error(const char *reason) {
    if (!pending) return;
    pending = nullptr;
    delayed = true;
    failed_at = esphome::millis();
    ESP_LOGW("jc_glyphs", "%s, retry in 60 s", reason);
  }

  bool decode(JsonObjectConst row, size_t i) {
    if (!row["cp"].is<uint32_t>() || row["cp"].as<uint32_t>() != codes[i]) return false;
    auto &m = arena->incoming[i];
    m = {};
    m.key = pending->key(codes[i]);
    if (row.size() == 1) return true;
    for (auto field : {"adv", "w", "h", "x", "y"})
      if (!row[field].is<int>()) return false;
    const int w = row["w"], h = row["h"], adv = row["adv"], x = row["x"], y = row["y"];
    if (w < 1 || w > 32 || h < 1 || h > 32 || adv < 1 || adv > 40 ||
        x < -32 || x > 32 || y < -32 || y > 32) return false;
    auto hex = row["data"].as<JsonString>();
    if (!hex.c_str() || hex.size() != size_t((w * h + 1) / 2 * 2)) return false;
    for (size_t n = 0; n < hex.size(); ++n) {
      char c = hex.c_str()[n];
      if (c >= '0' && c <= '9') c -= '0';
      else if (c >= 'a' && c <= 'f') c = c - 'a' + 10;
      else return false;
      auto &byte = arena->scratch[i][n / 2];
      if (n & 1) byte |= c;
      else byte = c << 4;
    }
    m.w = w;
    m.h = h;
    m.x = x;
    m.y = y;
    m.advance = adv;
    return true;
  }

  void accept(JsonObjectConst reply) {
    if (!pending) return;
    const auto rows = reply["glyphs"].as<JsonArrayConst>();
    if (!reply["ticket"].is<uint32_t>() || reply["ticket"].as<uint32_t>() != ticket || rows.size() != count)
      return error("Invalid response");
    for (size_t i = 0; i < count; ++i)
      if (!decode(rows[i].as<JsonObjectConst>(), i)) return error("Invalid glyph");
    for (size_t i = 0; i < count; ++i) arena->insert(i);
    ESP_LOGD("jc_glyphs", "Received %u glyph results at %u px", unsigned(count), unsigned(pending->size));
    // A song may have changed in flight. Remeasure the current string, never restore old metadata.
    lv_label_set_text(pending->obj, pending->value.c_str());
    pending = nullptr;
  }
};
inline Request request;
}  // namespace jc_glyphs
