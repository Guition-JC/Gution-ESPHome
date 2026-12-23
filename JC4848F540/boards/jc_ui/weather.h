#pragma once

#include "esphome/components/json/json_util.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace jc_weather {
struct Day {
  std::string condition, unit, date;
  float temperature{NAN}, humidity{NAN}, high{NAN}, low{NAN};
  int hour{-1};  // 日预报无小时
};

// 指定实体由 HA 实时推送，其他实体随主动请求更新。两种方式都不需要 HA 令牌。
inline Day live, snapshot;
inline std::array<Day, 4> days{};
inline bool pending = false;
inline bool use_live = true;
inline bool daily_only = false;
// Home Assistant WeatherEntityFeature 位掩码。
constexpr int FORECAST_DAILY = 1;
constexpr int FORECAST_HOURLY = 2;

inline const Day &current() { return use_live ? live : snapshot; }

inline void clear_forecast() {
  snapshot = {};
  live.high = live.low = NAN;
  days = {};
  use_live = true;
}

inline void disconnect() {
  live = {};
  clear_forecast();
  pending = daily_only = false;
}

inline float number(JsonVariantConst value) {
  return value.is<float>() ? value.as<float>() : NAN;
}

// 小时预报优先。日预报补上今日最高/最低温，缺少小时数据时填未来四天。
inline bool accept(JsonObjectConst data, bool daily, const char *preferred) {
  pending = false;
  if (data.isNull()) return !daily;

  use_live = std::string(data["entity"] | "") == preferred;
  snapshot.unit = data["unit"] | "";
  snapshot.condition = data["condition"] | "";
  snapshot.temperature = number(data["temperature"]);
  snapshot.humidity = number(data["humidity"]);
  if (use_live && std::isfinite(snapshot.temperature))
    live = snapshot;
  const int features = data["features"] | 0;
  daily_only = (features & FORECAST_DAILY) && !(features & FORECAST_HOURLY);
  const bool keep_hours = daily && days.front().hour >= 0;
  const std::string today = data["today"] | "";
  const auto now = data["now"].as<int64_t>();
  size_t count = 0;
  for (JsonObjectConst row : data["rows"].as<JsonArrayConst>()) {
    Day item;
    item.date = row["date"] | "";
    item.temperature = number(row["temperature"]);
    if (item.date.empty() || !std::isfinite(item.temperature)) continue;
    if (daily) {
      item.high = item.temperature;
      item.low = number(row["low"]);
      if (item.date == today) {
        snapshot.high = item.high;
        snapshot.low = item.low;
        if (use_live) {
          live.high = item.high;
          live.low = item.low;
        }
      }
      if (keep_hours || item.date <= today) continue;
    } else {
      if (row["stamp"].as<int64_t>() <= now) continue;
      item.hour = row["hour"] | -1;
      if (item.hour < 0 || item.hour > 23) continue;
    }
    item.condition = row["condition"] | "";
    item.unit = snapshot.unit;
    days[count++] = std::move(item);
    if (count == days.size()) break;
  }
  return !daily && (features & FORECAST_DAILY);
}
}  // namespace jc_weather
