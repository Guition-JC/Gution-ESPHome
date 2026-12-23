#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string_view>
#include "esphome/components/image/image.h"
#include "esphome/core/time.h"
#include "weather.h"
#include "locales.h"

namespace moon {
// Sunday is 1 in ESPTime. Use explicit weekdays instead of the C library locale.
inline void format_date(char *buf, size_t capacity, esphome::ESPTime &now) {
  static constexpr const lang::Text *week[] = {
      &lang::weekday_sun, &lang::weekday_mon, &lang::weekday_tue, &lang::weekday_wed,
      &lang::weekday_thu, &lang::weekday_fri, &lang::weekday_sat};
  const auto day = (*week[(now.day_of_week + 6) % 7])();
  const int m = now.month, d = now.day_of_month;
  switch (lang::current) {
    case lang::ZH: snprintf(buf, capacity, "%d月%d日   星期%s", m, d, day); break;
    case lang::EN: now.strftime(buf, capacity, "%a, %b %d"); break;
    case lang::KO: snprintf(buf, capacity, "%d월 %d일 %s요일", m, d, day); break;
    case lang::JA: snprintf(buf, capacity, "%d月%d日 %s曜日", m, d, day); break;
    case lang::DE:
      snprintf(buf, capacity, "%s, %02d.%02d.", day, d, m); break;
    case lang::RU: snprintf(buf, capacity, "%s, %02d.%02d", day, d, m); break;
    default: snprintf(buf, capacity, "%s %02d/%02d", day, d, m); break;
  }
}

// 本地化仅作用于屏幕。HA 继续收到原始状态。
inline const char *voice_status(std::string_view state) {
  if (state == "Listening") return lang::listening();
  if (state == "Wake word") return lang::wake_word();
  if (state == "No commands") return lang::no_commands();
  if (state == "SR starting") return lang::voice_start();
  return lang::voice_off();
}

inline const char *bt_status(std::string_view state) {
  if (state == "Playing") return lang::bt_playing();
  if (state == "Connected") return lang::bt_connected();
  if (state == "Pairing") return lang::bt_pairing();
  if (state == "Idle") return lang::bt_offline();
  if (state == "Starting") return lang::bt_start();
  return lang::bt_unavailable();
}

inline const char *audio_status(std::string_view state) {
  if (state == "Starting") return lang::audio_start();
  if (state == "BT music") return lang::bt_music();
  if (state == "No recording") return lang::no_recording();
  if (state == "Recording ready") return lang::recording_ready();
  if (state == "Recording...") return lang::recording();
  if (state == "Playing...") return lang::playing_recording();
  if (state == "Test tone") return lang::test_tone();
  return lang::audio_off();
}

using Image = esphome::image::Image;
constexpr uint32_t ACCENT = 0xFFD598, MUTED = 0xC6D6E4, INK = 0x152333, WHITE = 0xFFFFFF;

inline void text(lv_obj_t *obj, const char *s) {
  if (strcmp(lv_label_get_text(obj), s)) lv_label_set_text(obj, s);
}

inline void picture(lv_obj_t *obj, Image *src) {
  auto *dsc = src->get_lv_image_dsc();
  if (lv_image_get_src(obj) != dsc) lv_image_set_src(obj, dsc);
}

inline void tint(lv_obj_t *obj, uint32_t color) {
  lv_obj_set_style_image_recolor(obj, lv_color_hex(color), 0);
  lv_obj_set_style_image_recolor_opa(obj, LV_OPA_COVER, 0);
}

inline void relay(lv_obj_t *button, lv_obj_t *icon, lv_obj_t *title, lv_obj_t *state, bool on) {
  lv_obj_set_state(button, LV_STATE_CHECKED, on);
  tint(icon, on ? INK : WHITE);
  lv_obj_set_style_text_color(title, lv_color_hex(on ? INK : WHITE), 0);
  lv_obj_set_style_text_color(state, lv_color_hex(on ? INK : MUTED), 0);
  text(state, on ? lang::relay_on() : lang::relay_off());
}

inline void reading(lv_obj_t *obj, float v, const char *fmt) {
  char buf[32] = "--";
  if (std::isfinite(v)) snprintf(buf, sizeof(buf), fmt, v);
  if (lang::current >= lang::PT_BR) {
    if (char *decimal = strchr(buf, '.')) *decimal = ',';
  }
  text(obj, buf);
}

// 每分钟保存一个样本。横坐标固定六小时，重启后从右侧积累，不写 Flash。
struct History {
  static constexpr int N = 361;
  float samples[N];
  lv_point_precise_t plot[N]{};
  int cursor = 0;
  bool dirty = true;

  History() { std::fill_n(samples, N, NAN); }

  void push(float temperature) {
    samples[cursor] = temperature;
    cursor = (cursor + 1) % N;
    dirty = true;
  }

  void draw(lv_obj_t *line, lv_obj_t *dot, lv_obj_t *top, lv_obj_t *bottom, lv_obj_t *hint) {
    if (!dirty) return;
    dirty = false;
    float lo = INFINITY, hi = -INFINITY;
    for (float t : samples) if (std::isfinite(t)) {
      lo = std::min(lo, t);
      hi = std::max(hi, t);
    }
    // 不跨传感器故障连线，只显示最近一段连续数据。
    int first = N;
    while (first > 0 && std::isfinite(samples[(cursor + first - 1) % N])) --first;
    lv_obj_set_hidden(line, first >= N - 1);
    lv_obj_set_hidden(dot, first == N);
    lv_obj_set_hidden(hint, first < N - 1);
    reading(top, hi, "%.1f°");
    reading(bottom, lo, "%.1f°");
    if (first == N) return;
    for (int i = first; i < N; ++i) {
      float t = samples[(cursor + i) % N];
      plot[i].x = i * 312 / (N - 1);
      plot[i].y = hi > lo ? int(4 + 36 * (hi - t) / (hi - lo)) : 22;
    }
    if (first < N - 1) {
      lv_line_set_points(line, plot + first, N - first);
      lv_obj_invalidate(line);
    }
    lv_obj_set_y(dot, 58 + int(plot[N - 1].y));
  }
};
inline History history;

struct WeatherIcons {
  Image *sun, *night, *partly, *daycloud, *cloud, *rain, *storm, *snow, *mist, *wind;
  struct Symbol { const char *name; Image *src; };
  Symbol lookup(std::string_view condition, int hour) const {
    if (condition == "sunny") return {lang::sunny(), sun};
    if (condition == "clear-night") return {lang::clear_night(), night};
    if (condition == "partlycloudy") return {lang::partly_cloudy(), hour >= 18 || (hour >= 0 && hour < 6) ? partly : daycloud};
    if (condition == "cloudy") return {lang::cloudy(), cloud};
    if (condition == "fog") return {lang::fog(), mist};
    if (condition == "windy" || condition == "windy-variant") return {lang::wind(), wind};
    if (condition == "rainy") return {lang::rain(), rain};
    if (condition == "pouring") return {lang::heavy_rain(), rain};
    if (condition == "hail") return {lang::hail(), snow};
    if (condition == "snowy") return {lang::snow(), snow};
    if (condition == "snowy-rainy") return {lang::sleet(), snow};
    if (condition == "lightning" || condition == "lightning-rainy") return {lang::storm(), storm};
    if (condition == "exceptional") return {lang::alert(), nullptr};
    return {lang::no_data(), nullptr};
  }
  const char *show(lv_obj_t *obj, const jc_weather::Day &day, int hour) const {
    auto symbol = lookup(day.condition, hour);
    lv_obj_set_hidden(obj, !symbol.src);
    if (symbol.src) picture(obj, symbol.src);
    return symbol.name;
  }
};

inline void weather(const WeatherIcons &icons, bool online, int hour, std::string_view fallback_unit,
                    lv_obj_t *temp, lv_obj_t *desc, lv_obj_t *detail, lv_obj_t *symbol,
                    lv_obj_t *hint, const std::array<lv_obj_t *, 4> &times,
                    const std::array<lv_obj_t *, 4> &images, const std::array<lv_obj_t *, 4> &values) {
  const jc_weather::Day empty;
  const auto &now = online ? jc_weather::current() : empty;
  const char *name = icons.show(symbol, now, hour);
  text(desc, online ? name : lang::offline());
  reading(temp, now.temperature, "%.0f°");
  char buf[80];
  if (std::isfinite(now.high) && std::isfinite(now.low))
    snprintf(buf, sizeof(buf), lang::high_low(), now.high, now.low);
  else if (std::isfinite(now.humidity))
    snprintf(buf, sizeof(buf), lang::humidity_detail(), now.humidity);
  else snprintf(buf, sizeof(buf), "%s", online ? "Home Assistant" : lang::wait_weather());
  bool fahrenheit = now.unit == "°F" || (now.unit != "°C" && fallback_unit == "°F");
  if (fahrenheit && std::isfinite(now.temperature)) {
    size_t end = strlen(buf);
    snprintf(buf + end, sizeof(buf) - end, "   °F");
  }
  text(detail, buf);
  bool available = online && !jc_weather::days[0].date.empty();
  lv_obj_set_hidden(hint, available);
  text(hint, online ? lang::no_forecast() : lang::connect_forecast());
  for (int i = 0; i < 4; ++i) {
    const auto &day = jc_weather::days[i];
    bool visible = available && day.date.size() == 10;
    lv_obj_set_hidden(times[i], !visible);
    lv_obj_set_hidden(values[i], !visible);
    if (!visible) { lv_obj_set_hidden(images[i], true); continue; }
    if (day.hour >= 0) snprintf(buf, sizeof(buf), "%02d:00", day.hour);
    else {
      const char *month = day.date.c_str() + 5, *date = day.date.c_str() + 8;
      if (lang::current == lang::DE || lang::current == lang::RU)
        snprintf(buf, sizeof(buf), "%.2s.%.2s", date, month);
      else if (lang::current == lang::FR || lang::current == lang::PT_BR)
        snprintf(buf, sizeof(buf), "%.2s/%.2s", date, month);
      else
        snprintf(buf, sizeof(buf), "%.2s/%.2s", month, date);
    }
    text(times[i], buf);
    icons.show(images[i], day, day.hour);
    reading(values[i], day.temperature, "%.0f°");
  }
}
}  // namespace moon
