#pragma once

#include <esp_a2dp_api.h>
#include <esp_attr.h>
#include <esp_avrc_api.h>
#include <esp_bt.h>
#include <esp_bt_main.h>
#include <esp_gap_bt_api.h>
#include <esp_timer.h>
#include "jc_track.h"
#include "jc_cover.h"
#include "esphome/core/log.h"
#include "jc_bt_pcm.h"
#include "jc_bt_pairing.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace jc_bt {

inline constexpr char TAG[] = "jc_bt";
inline Pcm pcm;
EXT_RAM_BSS_ATTR static Pcm::Sample fifo[Pcm::CAPACITY];
inline std::atomic<bool> ready{false}, failed{false}, connected{false}, remote{false};
inline std::atomic<bool> streaming{false}, linking{false}, idle_requested{false}, suspended{false};
inline std::atomic<bool> avrc_up{false}, sink_up{false};
inline std::atomic<TaskHandle_t> worker{nullptr};

inline bool playing() { return pcm.active(); }
// A2DP START can arrive before the codec configuration and the first PCM.
inline bool busy() { return pairing || streaming || playing(); }

// 只衰减蓝牙 PCM。100 保持原始增益，不改变 DAC、提示音或录音回放。
inline std::atomic<int> music_volume{100};
inline int volume() { return music_volume.load(); }
inline void set_volume(int value) { music_volume = value < 0 ? 0 : value > 100 ? 100 : value; }

inline size_t read(int16_t *mono, size_t count) {
  const size_t used = pcm.read(fifo, mono, count);
  const int gain = volume();
  if (gain < 100)
    for (size_t i = 0; i < used; ++i) mono[i] = int(mono[i]) * gain / 100;
  return used;
}

inline const char *status() {
  if (failed) return "Unavailable";
  if (suspended) return "Off";
  if (!ready) return "Starting";
  if (playing()) return "Playing";
  if (connected) return "Connected";
  return pairing ? "Pairing" : "Idle";
}

inline bool scan() {
  esp_bd_addr_t addr;
  const bool discover = pairing && !connected;
  const bool accept = discover || (!connected && last_phone(addr));
  return esp_bt_gap_set_scan_mode(accept ? ESP_BT_CONNECTABLE : ESP_BT_NON_CONNECTABLE,
                                  discover ? ESP_BT_GENERAL_DISCOVERABLE : ESP_BT_NON_DISCOVERABLE) == ESP_OK;
}

inline bool pair() {
  if (failed || connected || pairing || !worker.load()) return false;
  {
    std::lock_guard<std::mutex> lock(pair_lock);
    prompt = {};
    window_end = esp_timer_get_time() + 120000000;
    pairing = true;
  }
  // HA may request pairing while the controller is stopped or stopping.
  idle_requested = false;
  xTaskNotifyGive(worker.load());
  if (!ready || scan()) return true;
  pairing = false;
  return false;
}

inline void audio_event(esp_a2d_cb_event_t event, esp_a2d_cb_param_t *p) {
  static unsigned rate = 0;
  static bool stereo = false;
  switch (event) {
    case ESP_A2D_PROF_STATE_EVT:
      sink_up = p->a2d_prof_stat.init_state == ESP_A2D_INIT_SUCCESS;
      if (!sink_up) {
        streaming = false;
        rate = 0;
        pcm.configure(0, false);
      }
      return;

    case ESP_A2D_CONNECTION_STATE_EVT:
      if (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
        if (!ready || !known(p->conn_stat.remote_bda)) {
          ESP_LOGW(TAG, "A2DP not authorized, disconnecting");
          esp_a2d_sink_disconnect(p->conn_stat.remote_bda);
          return;
        }
        update_bond(p->conn_stat.remote_bda, BondEvent::CONNECTED);
        connected = true;
        linking = false;
        pairing = false;
        scan();
      } else if (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
        streaming = false;
        linking = false;
        rate = 0;
        connected = false;
        clear_track();
        jc_cover::new_track();
        if (ready) scan();
      } else {
        linking = p->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTING;
        return;
      }
      break;

    case ESP_A2D_AUDIO_CFG_EVT: {
      const auto &codec = p->audio_cfg.mcc;
      const auto &sbc = codec.cie.sbc_info;
      rate = 0;
      if (codec.type == ESP_A2D_MCT_SBC) {
        switch (sbc.samp_freq) {
          case ESP_A2D_SBC_CIE_SF_16K: rate = 16000; break;
          case ESP_A2D_SBC_CIE_SF_32K: rate = 32000; break;
          case ESP_A2D_SBC_CIE_SF_44K: rate = 44100; break;
          case ESP_A2D_SBC_CIE_SF_48K: rate = 48000; break;
        }
        stereo = sbc.ch_mode != ESP_A2D_SBC_CIE_CH_MODE_MONO;
      }
      ESP_LOGI(TAG, "A2DP SBC %u Hz, %d ch", rate, stereo ? 2 : 1);
      break;
    }

    case ESP_A2D_AUDIO_STATE_EVT:
      streaming = connected && p->audio_stat.state == ESP_A2D_AUDIO_STATE_STARTED;
      break;

    default:
      return;
  }
  const unsigned stream_rate = connected && streaming ? rate : 0;
  if (playing() && !stream_rate)
    ESP_LOGI(TAG, "A2DP stopped, PCM underruns since boot=%u", pcm.underruns());
  pcm.configure(stream_rate, stereo);
}

inline void remote_event(esp_avrc_ct_cb_event_t event, esp_avrc_ct_cb_param_t *p) {
  if (event == ESP_AVRC_CT_PROF_STATE_EVT) {
    const auto state = p->avrc_ct_init_stat.state;
    avrc_up = state == ESP_AVRC_INIT_SUCCESS || state == ESP_AVRC_INIT_ALREADY;
    if (state == ESP_AVRC_INIT_FAIL || state == ESP_AVRC_DEINIT_FAIL) failed = true;
  } else if (event == ESP_AVRC_CT_CONNECTION_STATE_EVT) {
    remote = ready && p->conn_stat.connected && known(p->conn_stat.remote_bda);
    jc_cover::reset();
    // 控制通道可能独立重连。音频通道未断开时保留现有曲目信息。
    if (remote) {
      request_track();
      esp_avrc_ct_send_get_rn_capabilities_cmd(14);
    }
  } else if (event == ESP_AVRC_CT_REMOTE_FEATURES_EVT && remote) {
    bool supported = p->rmt_feats.tg_feat_flag & ESP_AVRC_FEAT_FLAG_TG_COVER_ART;
    jc_cover::features(supported);
    ESP_LOGI("jc_cover", "Phone advertises Cover Art: %s", supported ? "yes" : "no");
  } else if (event == ESP_AVRC_CT_COVER_ART_STATE_EVT && remote) {
    bool up = p->cover_art_state.state == ESP_AVRC_COVER_ART_CONNECTED;
    jc_cover::link_changed(up);
    if (up) request_track();
    ESP_LOGI("jc_cover", "OBEX %s, reason=%d", up ? "connected" : "disconnected",
             static_cast<int>(p->cover_art_state.reason));
  } else if (event == ESP_AVRC_CT_COVER_ART_DATA_EVT) {
    jc_cover::receive(p);
  } else if (event == ESP_AVRC_CT_GET_RN_CAPABILITIES_RSP_EVT && remote) {
    if (esp_avrc_rn_evt_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_TEST, &p->get_rn_caps_rsp.evt_set,
                                           ESP_AVRC_RN_TRACK_CHANGE))
      esp_avrc_ct_send_register_notification_cmd(15, ESP_AVRC_RN_TRACK_CHANGE, 0);
  } else if (event == ESP_AVRC_CT_CHANGE_NOTIFY_EVT && remote && p->change_ntf.event_id == ESP_AVRC_RN_TRACK_CHANGE) {
    if (track_notice(p->change_ntf.event_parameter.elm_id)) jc_cover::new_track();
    // 每次通知只生效一次。
    esp_avrc_ct_send_register_notification_cmd(15, ESP_AVRC_RN_TRACK_CHANGE, 0);
  } else if (event == ESP_AVRC_CT_METADATA_RSP_EVT && connected && remote) {
    if (p->meta_rsp.attr_id == ESP_AVRC_MD_ATTR_COVER_ART)
      jc_cover::metadata(p->meta_rsp.attr_text, p->meta_rsp.attr_length);
    else
      track_metadata(p);
  } else if (event == ESP_AVRC_CT_PLAY_STATUS_RSP_EVT && connected && remote) {
    track_play_status(p);
  } else if (event == ESP_AVRC_CT_PASSTHROUGH_RSP_EVT && p->psth_rsp.rsp_code != ESP_AVRC_RSP_ACCEPT) {
    ESP_LOGW(TAG, "Player rejected AVRCP key %u", unsigned(p->psth_rsp.key_code));
  }
}

// 主循环提交按下和释放，实际执行由手机的播放器决定。
inline bool command(int op) {
  constexpr uint8_t keys[] = {ESP_AVRC_PT_CMD_PLAY, ESP_AVRC_PT_CMD_PAUSE,
                              ESP_AVRC_PT_CMD_BACKWARD, ESP_AVRC_PT_CMD_FORWARD};
  if (!ready || !connected || !remote || op < 0 || op > 3) return false;
  static uint8_t label = 0;
  return esp_avrc_ct_send_passthrough_cmd(label++ & 7, keys[op], ESP_AVRC_PT_CMD_STATE_PRESSED) == ESP_OK &&
         esp_avrc_ct_send_passthrough_cmd(label++ & 7, keys[op], ESP_AVRC_PT_CMD_STATE_RELEASED) == ESP_OK;
}

// All synchronous stack operations and waits run on the radio task, never on
// ESPHome, the I2S stream, or BTC (which delivers the completion callbacks).
inline bool ok(esp_err_t err, const char *step) {
  if (err == ESP_OK) return true;
  ESP_LOGE(TAG, "%s failed: %s", step, esp_err_to_name(err));
  return false;
}

inline bool wait_for(const std::atomic<bool> &flag, bool expected, const char *step) {
  const auto deadline = esp_timer_get_time() + 5000000;
  while (flag.load() != expected && !failed && esp_timer_get_time() < deadline)
    vTaskDelay(pdMS_TO_TICKS(20));
  return ok(!failed && flag.load() == expected ? ESP_OK : ESP_ERR_TIMEOUT, step);
}

inline bool start_radio(bool reconnect) {
  esp_bluedroid_config_t host = BT_BLUEDROID_INIT_CONFIG_DEFAULT();
  esp_bt_io_cap_t io = ESP_BT_IO_CAP_IO;  // DisplayYesNo, SSP numeric comparison
  if (!ok(esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT), "BR/EDR") ||
      !ok(esp_bluedroid_init_with_cfg(&host), "Bluedroid init") ||
      !ok(esp_bluedroid_enable(), "Bluedroid enable") ||
      !ok(load_trusted(), "Bonds") ||
      !ok(esp_bt_gap_register_callback(gap_event), "GAP") ||
      !ok(esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &io, sizeof(io)), "SSP") ||
      !ok(esp_bt_gap_set_device_name("JC4848F540"), "Device name") ||
      !ok(esp_avrc_ct_register_callback(remote_event), "AVRCP callback") ||
      !ok(esp_avrc_ct_init(), "AVRCP controller") ||
      !ok(esp_a2d_register_callback(audio_event), "A2DP callback") ||
      !ok(esp_a2d_sink_register_data_callback([](const uint8_t *data, uint32_t bytes) {
        pcm.push(fifo, data, bytes);
      }), "SBC callback") ||
      !ok(esp_a2d_sink_init(), "A2DP sink") ||
      !wait_for(avrc_up, true, "AVRCP init") || !wait_for(sink_up, true, "A2DP init"))
    return false;
  suspended = false;
  ready = true;
  if (!scan()) return false;
  ESP_LOGI(TAG, "Bluetooth ready");
  esp_bd_addr_t addr;
  if (reconnect && !idle_requested && !pairing && !connected && !linking && last_phone(addr)) {
    auto err = esp_a2d_sink_connect(addr);
    ESP_LOGI(TAG, "A2DP reconnect request: %s", esp_err_to_name(err));
  }
  return true;
}

inline bool stop_radio() {
  ready = false;
  if (busy() || !idle_requested) {
    ready = true;
    return scan();
  }
  if (!ok(esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE), "Stop scan"))
    return false;
  esp_bd_addr_t addr;
  if (connected && last_phone(addr)) {
    // Recheck after closing the scan window. A START event, pairing request
    // or touch may have raced with the idle timer.
    if (busy() || !idle_requested) {
      ready = true;
      return scan();
    }
    if ((!ok(esp_a2d_sink_disconnect(addr), "A2DP disconnect") && connected) ||
        !wait_for(connected, false, "A2DP disconnect")) {
      // Profiles are still intact. Stay usable and retry at most once per
      // 10 seconds, or handle a wake immediately.
      ready = true;
      if (!scan()) return false;
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10000));
      return true;
    }
  }
  // IDF requires AVRCP to be deinitialized before A2DP. Both are async.
  if (!ok(esp_avrc_ct_deinit(), "AVRCP stop") || !wait_for(avrc_up, false, "AVRCP stop") ||
      !ok(esp_a2d_sink_deinit(), "A2DP stop") || !wait_for(sink_up, false, "A2DP stop") ||
      !ok(esp_bluedroid_disable(), "Bluedroid disable") ||
      !ok(esp_bluedroid_deinit(), "Bluedroid deinit") ||
      !ok(esp_bt_controller_disable(), "Controller disable")) return false;
  remote = false;
  linking = false;
  jc_cover::reset();
  suspended = true;
  ESP_LOGI(TAG, "Bluetooth controller off");
  return true;
}

inline void radio_task(void *) {
  // The S31 controller is initialized once. Never release its memory on idle.
  esp_bt_controller_config_t controller = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
  worker = xTaskGetCurrentTaskHandle();
  bool healthy = ok(esp_bt_controller_init(&controller), "Controller init") && start_radio(false);
  while (healthy) {
    if (idle_requested && !busy() && !suspended) {
      healthy = stop_radio();
    } else if (!idle_requested && suspended) {
      healthy = start_radio(true);
    } else {
      ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
  }
  ready = false;
  failed = true;
  pairing = false;
  ESP_LOGE(TAG, "Bluetooth unavailable until restart");
  vTaskSuspend(nullptr);
}

inline bool begin() {
  if (xTaskCreate(radio_task, "jc_bt_power", 8192, nullptr, 4, nullptr) == pdPASS) return true;
  failed = true;
  return false;
}

inline void power_tick(bool idle) {
  if (failed) return;
  if (pairing && expire_pairing() && ready) scan();
  const bool desired = idle && !busy();
  if (idle_requested.exchange(desired) != desired) {
    if (auto task = worker.load()) xTaskNotifyGive(task);
  }
}

}  // namespace jc_bt
