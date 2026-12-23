#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <string>
#include <string_view>
#include <esp_attr.h>
#include <esp_mn_speech_commands.h>
#include "esphome/core/log.h"
#include "esphome/core/preferences.h"

namespace jc_rules {
constexpr int COUNT = 200;
constexpr int LEGACY_COUNT = 12;
constexpr int RULES_PER_BLOCK = 10;
static_assert(COUNT % RULES_PER_BLOCK == 0);
struct Rule {
  char phrase[63];
  char action[72];
};
using Block = std::array<Rule, RULES_PER_BLOCK>;
struct Table {
  Block blocks[COUNT / RULES_PER_BLOCK];
  Rule &operator[](int i) { return blocks[i / RULES_PER_BLOCK][i % RULES_PER_BLOCK]; }
  const Rule &operator[](int i) const { return blocks[i / RULES_PER_BLOCK][i % RULES_PER_BLOCK]; }
};

constexpr std::array<Rule, LEGACY_COUNT> DEFAULTS{{
  {"da kai wo shi deng", "18_on"}, {"guan bi wo shi deng", "18_off"},
  {"kai deng", "all_on"}, {"guan deng", "all_off"},
  {"bo fang", "play"}, {"zan ting", "pause"},
  {"shang yi shou", "prev"}, {"xia yi shou", "next"},
}};

// 一次只提交一个快照。检测线程独占 MultiNet，ESPHome 线程独占实体和 Flash。
enum Phase { BOOT, IDLE, PENDING, ACCEPTED, REJECTED, ERROR_TABLE };
inline std::atomic<Phase> phase{BOOT};
inline std::atomic<int> hit{0};
EXT_RAM_BSS_ATTR static Table current, candidate;
inline esphome::ESPPreferenceObject prefs[COUNT / RULES_PER_BLOCK];
inline int changed = -1;
inline bool awaiting_response = false;
inline const char *error = nullptr;
inline const char *status = "Starting";

inline bool valid_action(std::string_view value) {
  for (const char *key : {"18_on", "18_off", "19_on", "19_off", "46_on", "46_off",
                          "all_on", "all_off", "play", "pause", "prev", "next"})
    if (value == key) return true;
  if (!value.starts_with("on:") && !value.starts_with("off:")) return false;
  value.remove_prefix(value.find(':') + 1);
  if (!value.starts_with("light.") && !value.starts_with("switch.")) return false;
  value.remove_prefix(value.find('.') + 1);
  return !value.empty() && value.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == value.npos;
}

inline bool parse(std::string_view text, Rule &rule) {
  if (text.empty() || text == "-") return true;
  auto split = text.find('=');
  if (split == text.npos) return false;
  auto p = text.substr(0, split), a = text.substr(split + 1);
  if (p.empty() || p.size() >= sizeof(rule.phrase) || p.front() == ' ' || p.back() == ' ' ||
      p.find(' ') == p.npos || p.find("  ") != p.npos ||
      p.find_first_not_of("abcdefghijklmnopqrstuvwxyz ") != p.npos ||
      a.size() >= sizeof(rule.action) || !valid_action(a)) return false;
  std::memcpy(rule.phrase, p.data(), p.size());
  std::memcpy(rule.action, a.data(), a.size());
  return true;
}

inline std::string value_at(int i) {
  const Rule &r = current[i];
  return r.phrase[0] ? std::string(r.phrase) + "=" + r.action : "";
}

inline void begin() {
  // v1 的 12 条作为底表。新版每次只写一组，空记录也会覆盖旧值和默认值。
  static_assert(sizeof(Table) == COUNT * sizeof(Rule));
  if (!esphome::global_preferences->load_from_key(esphome::fnv1_hash("jc_sr_rules_v1"),
          reinterpret_cast<uint8_t *>(&current), LEGACY_COUNT * sizeof(Rule))) {
    for (int i = 0; i < LEGACY_COUNT; ++i) current[i] = DEFAULTS[i];
  }
  for (int b = 0; b < COUNT / RULES_PER_BLOCK; ++b) {
    prefs[b] = esphome::global_preferences->make_preference<Block>(
        esphome::fnv1_hash("jc_sr_rules_v2") + b, true);
    prefs[b].load(&current.blocks[b]);
  }
  for (int i = 0; i < COUNT; ++i) {
    auto &r = current[i];
    r.phrase[sizeof(r.phrase)-1] = r.action[sizeof(r.action)-1] = 0;
  }
}

// slot 0 自动分配。修改和删除前核对原值，防止旧页面覆盖刚复用的槽位。
inline const char *submit(int slot, std::string_view previous, std::string_view text) {
  if (phase.load() != IDLE || awaiting_response) return "Busy or SR unavailable";
  Rule r{};
  if (!parse(text, r)) return "Invalid pinyin or action";
  if (slot < 0 || slot > COUNT) return "Command changed";
  int i = slot - 1;
  if (slot == 0) {
    if (!previous.empty() || !r.phrase[0]) return "Invalid pinyin or action";
    for (i = 0; i < COUNT && current[i].phrase[0]; ++i) {}
    if (i == COUNT) return "Command limit reached";
  } else if (previous.empty() || previous != value_at(i)) {
    return "Command changed";
  }
  for (int j = 0; j < COUNT; ++j) {
    if (i != j && r.phrase[0] && std::strcmp(r.phrase, current[j].phrase) == 0)
      return "Duplicate command";
  }
  candidate = current;
  candidate[i] = r;
  changed = i / RULES_PER_BLOCK;
  status = "Updating";
  phase.store(PENDING);
  return nullptr;
}

inline bool edit(int slot, std::string_view previous, std::string_view text, bool api) {
  error = submit(slot, previous, text);
  if (error) {
    if (!awaiting_response && phase.load() == IDLE) status = error;
    return false;
  }
  awaiting_response = api;
  return true;
}

// 0 表示清空，负数表示模型拒绝。不要将空链表交给 FST 构建函数。
inline int install(const Table &table) {
  if (esp_mn_commands_clear() != ESP_OK) return -1;
  int count = 0;
  for (int i = 0; i < COUNT; ++i) {
    const auto &r = table[i];
    if (!r.phrase[0]) continue;
    if (!valid_action(r.action) || esp_mn_commands_add(i + 1, r.phrase) != ESP_OK) {
      ESP_LOGE("jc_sr", "MultiNet rejected slot %d", i + 1);
      return -1;
    }
    ++count;
  }
  if (count && esp_mn_commands_update() != nullptr) {
    ESP_LOGE("jc_sr", "MultiNet command update failed");
    return -1;
  }
  ESP_LOGI("jc_sr", "MultiNet commands=%d", count);
  return count;
}

inline bool sync(const esp_mn_iface_t *mn, model_iface_data_t *model) {
  static int count = 0;
  const Phase state = phase.load();
  if (state == BOOT) {
    if (esp_mn_commands_alloc(mn, model) != ESP_OK) {
      phase.store(ERROR_TABLE);
      return false;
    }
    count = install(current);
    phase.store(count < 0 ? ERROR_TABLE : ACCEPTED);
  } else if (state == PENDING && hit.load() == 0) {
    count = install(candidate);
    if (count >= 0) phase.store(ACCEPTED);
    else {
      count = install(current);
      phase.store(count < 0 ? ERROR_TABLE : REJECTED);
    }
  }
  return count > 0;
}

inline bool detected(int command_id) {
  if (phase.load() != IDLE || command_id < 1 || command_id > COUNT ||
      !current[command_id - 1].phrase[0]) return false;
  int empty = 0;
  return hit.compare_exchange_strong(empty, command_id);
}

// ESPHome 主循环在分派前完成模型切换确认。旧命令未被取走时检测线程不替换表。
inline const Rule *poll() {
  const Phase state = phase.load();
  if (state == ACCEPTED) {
    status = "Ready";
    if (changed >= 0) {
      auto &block = current.blocks[changed];
      block = candidate.blocks[changed];
      if (!prefs[changed].save(&block) || !prefs[changed].sync()) status = "Active, flash save failed";
      changed = -1;
    }
    phase.store(IDLE);
  } else if (state == REJECTED) {
    status = "Rejected by MultiNet";
    changed = -1;
    phase.store(IDLE);
  } else if (state == ERROR_TABLE) {
    status = "Command table failed";
  }
  const int id = hit.exchange(0);
  if (id) ESP_LOGI("jc_sr", "Dispatch slot=%d action=%s", id, current[id - 1].action);
  return id ? &current[id - 1] : nullptr;
}
}  // namespace jc_rules
