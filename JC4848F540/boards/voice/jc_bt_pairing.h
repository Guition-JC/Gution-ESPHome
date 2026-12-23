#pragma once

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <esp_gap_bt_api.h>
#include <esp_timer.h>
#include <nvs.h>
#include "esphome/core/log.h"

namespace jc_bt {
inline std::atomic<bool> pairing{false};
inline std::mutex pair_lock;

// The stack's bond list can include pre-upgrade Just Works bonds. Only
// remember addresses verified on this display. Link keys stay in Bluedroid.
struct Trusted {
  esp_bd_addr_t devices[16]{};
  int count{};

  int index(const uint8_t *addr) const {
    for (int i = 0; i < count; ++i)
      if (std::memcmp(devices[i], addr, ESP_BD_ADDR_LEN) == 0) return i;
    return -1;
  }
};
inline Trusted trusted;

// Called before opening the radio for connections. Intersect with the
// actual keys after every restart, maintaining most-recently-used order.
inline esp_err_t load_trusted() {
  Trusted bonds, saved;
  bonds.count = 16;
  auto err = esp_bt_gap_get_bond_device_list(&bonds.count, bonds.devices);
  if (err != ESP_OK) return err;
  nvs_handle_t handle;
  err = nvs_open("jc_bt", NVS_READONLY, &handle);
  if (err == ESP_OK) {
    size_t size = sizeof(saved);
    err = nvs_get_blob(handle, "verified", &saved, &size);
    nvs_close(handle);
    if (size != sizeof(saved) || saved.count < 0 || saved.count > 16) saved = {};
  }
  if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) return err;
  std::lock_guard<std::mutex> lock(pair_lock);
  trusted = {};
  for (int i = 0; i < saved.count; ++i)
    if (bonds.index(saved.devices[i]) >= 0)
      std::memcpy(trusted.devices[trusted.count++], saved.devices[i], ESP_BD_ADDR_LEN);
  return ESP_OK;
}

inline bool known(const uint8_t *addr) {
  std::lock_guard<std::mutex> lock(pair_lock);
  return trusted.index(addr) >= 0;
}

inline bool last_phone(esp_bd_addr_t addr) {
  std::lock_guard<std::mutex> lock(pair_lock);
  if (!trusted.count) return false;
  std::memcpy(addr, trusted.devices[0], ESP_BD_ADDR_LEN);
  return true;
}

// Only the BTC task changes the list during an active session.
enum class BondEvent { VERIFIED, CONNECTED, UNVERIFIED };
inline void update_bond(const uint8_t *addr, BondEvent event) {
  Trusted snapshot;
  {
    std::lock_guard<std::mutex> lock(pair_lock);
    int pos = trusted.index(addr);
    if (event == BondEvent::UNVERIFIED) {
      // A replacement key invalidates prior approval for the same address.
      if (pos < 0) return;
      --trusted.count;
      std::memmove(trusted.devices + pos, trusted.devices + pos + 1, (trusted.count - pos) * ESP_BD_ADDR_LEN);
      std::memset(trusted.devices[trusted.count], 0, ESP_BD_ADDR_LEN);
    } else {
      if (pos == 0 || (pos < 0 && event != BondEvent::VERIFIED)) return;
      if (pos < 0) {
        if (trusted.count < 16) ++trusted.count;
        pos = trusted.count - 1;
      }
      std::memmove(trusted.devices + 1, trusted.devices, pos * ESP_BD_ADDR_LEN);
      std::memcpy(trusted.devices[0], addr, ESP_BD_ADDR_LEN);
    }
    snapshot = trusted;
  }
  nvs_handle_t handle;
  auto err = nvs_open("jc_bt", NVS_READWRITE, &handle);
  if (err == ESP_OK) {
    err = nvs_set_blob(handle, "verified", &snapshot, sizeof(snapshot));
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
  }
  if (err != ESP_OK) ESP_LOGW("jc_bt", "Cannot save verified phone: %s", esp_err_to_name(err));
}

struct Comparison {
  esp_bd_addr_t addr{};
  uint32_t token{};
  int64_t expires{};
  bool approved{}, sent{};
  bool valid() const { return pairing && esp_timer_get_time() < expires; }
  bool matches(const uint8_t *peer) const { return std::memcmp(addr, peer, ESP_BD_ADDR_LEN) == 0; }
};
inline Comparison prompt;
inline int64_t window_end;

inline uint32_t pair_prompt() {
  std::lock_guard<std::mutex> lock(pair_lock);
  return prompt.valid() && !prompt.approved ? prompt.token : 0;
}

inline void answer_pair(uint32_t token, bool accept) {
  esp_bd_addr_t addr;
  {
    std::lock_guard<std::mutex> lock(pair_lock);
    if (!token || token != prompt.token || prompt.approved) return;
    std::memcpy(addr, prompt.addr, sizeof(addr));
    accept = accept && prompt.valid();
    if (accept) prompt.approved = true;
    else prompt = {};
  }
  if (esp_bt_gap_ssp_confirm_reply(addr, accept) != ESP_OK) {
    std::lock_guard<std::mutex> lock(pair_lock);
    if (token == prompt.token) prompt = {};
  }
}

// Called from the main loop. Reject expired requests even if LVGL is paused.
inline bool expire_pairing() {
  uint32_t expired = 0;
  bool close = false;
  {
    std::lock_guard<std::mutex> lock(pair_lock);
    if (pairing && esp_timer_get_time() >= window_end) {
      pairing = false;
      close = true;
    }
    if (prompt.token && !prompt.valid()) {
      if (prompt.approved) prompt = {};
      else expired = prompt.token;
    }
  }
  if (expired) answer_pair(expired, false);
  return close;
}

inline void gap_event(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *p) {
  if (event == ESP_BT_GAP_CFM_REQ_EVT) {
    static uint32_t sequence;
    const auto now = esp_timer_get_time();
    {
      std::lock_guard<std::mutex> lock(pair_lock);
      if (pairing && now < window_end && !prompt.token && p->cfm_req.num_val < 1000000) {
        sequence = sequence % 4000 + 1;
        prompt.token = sequence * 1000000 + p->cfm_req.num_val;
        prompt.expires = std::min<int64_t>(window_end, now + 25000000);
        std::memcpy(prompt.addr, p->cfm_req.bda, sizeof(prompt.addr));
        return;
      }
    }
    esp_bt_gap_ssp_confirm_reply(p->cfm_req.bda, false);
  } else if (event == ESP_BT_GAP_AUTH_CMPL_EVT) {
    const auto &auth = p->auth_cmpl;
    bool verified = false;
    {
      std::lock_guard<std::mutex> lock(pair_lock);
      if (prompt.matches(auth.bda)) {
        verified = prompt.valid() && prompt.sent &&
                   (auth.lk_type == ESP_BT_LINK_KEY_AUTHED_COMB_P192 ||
                    auth.lk_type == ESP_BT_LINK_KEY_AUTHED_COMB_P256);
        prompt = {};
      }
    }
    if (auth.stat != ESP_BT_STATUS_SUCCESS) return;
    update_bond(auth.bda, verified ? BondEvent::VERIFIED : BondEvent::UNVERIFIED);
    if (!verified) esp_bt_gap_remove_bond_device(p->auth_cmpl.bda);
  } else if (event == ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT) {
    std::lock_guard<std::mutex> lock(pair_lock);
    if (prompt.matches(p->acl_disconn_cmpl_stat.bda)) prompt = {};
  } else if (event == ESP_BT_GAP_PIN_REQ_EVT) {
    esp_bt_gap_pin_reply(p->pin_req.bda, false, 0, nullptr);
  } else if (event == ESP_BT_GAP_KEY_REQ_EVT) {
    esp_bt_gap_ssp_passkey_reply(p->key_req.bda, false, 0);
  }
}
}  // namespace jc_bt

// IDF 6.1.1 btc_dm_sp_cfm_req_evt auto-accepts Just Works without a GAP
// prompt. Gate both that path and the queued GAP reply at their common call.
extern "C" void __real_BTA_DmConfirm(uint8_t *peer, bool accept);
extern "C" void __wrap_BTA_DmConfirm(uint8_t *peer, bool accept) {
  if (accept) {
    std::lock_guard<std::mutex> lock(jc_bt::pair_lock);
    auto &p = jc_bt::prompt;
    accept = p.approved && !p.sent && p.valid() && p.matches(peer);
    if (accept) p.sent = true;
  }
  __real_BTA_DmConfirm(peer, accept);
}
