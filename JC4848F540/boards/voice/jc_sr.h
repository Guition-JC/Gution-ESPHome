#pragma once

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <esp_heap_caps.h>
#include <esp_partition.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>
#include <esp_afe_sr_iface.h>
#include <esp_afe_sr_models.h>
#include <esp_mn_models.h>
#include "esphome/core/log.h"

namespace jc_rules {
bool sync(const esp_mn_iface_t *mn, model_iface_data_t *model);
bool detected(int command_id);
}  // namespace jc_rules

namespace jc_sr {
constexpr char TAG[] = "jc_sr";
constexpr int WINDOW_MS = 6000;
constexpr int CHANNELS = 4;
// ESPHome 的 loopTask 优先级为 1。积压时 fetch 不会阻塞，不能让识别抢占整个窗口。
constexpr UBaseType_t DETECT_PRIORITY = 1;
inline std::atomic<const char *> message{"SR starting"};
inline const char *status() { return message.load(); }

inline srmodel_list_t *models = nullptr;
inline const esp_afe_sr_iface_t *afe = nullptr;
inline esp_afe_sr_data_t *frontend = nullptr;
inline const esp_mn_iface_t *mn = nullptr;
inline model_iface_data_t *model = nullptr;

// DMA、AFE 和 MultiNet 的块长分别由各自的驱动决定，跨块保留不足一帧的尾部。
struct Block {
  int16_t *pcm = nullptr;
  size_t size = 0, used = 0;

  bool allocate(size_t samples) {
    size = samples;
    pcm = static_cast<int16_t *>(heap_caps_aligned_alloc(16, size * sizeof(int16_t),
                                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    return pcm != nullptr;
  }

  bool fill(const int16_t *&src, size_t &remaining, size_t stride = 1, size_t channel = 0) {
    const size_t n = std::min(size - used, remaining);
    if (stride == 1) {
      std::memcpy(pcm + used, src, n * sizeof(int16_t));
    } else {
      for (size_t i = 0; i < n; ++i) pcm[used + i] = src[i * stride + channel];
    }
    src += n * stride;
    remaining -= n;
    used += n;
    if (used != size) return false;
    used = 0;
    return true;
  }
};
inline Block input, mono;
inline std::atomic<bool> ready{false};

// 仅由音频任务调用。MRMR 物理槽保持原顺序，AFE 以 MRMN 忽略最后一个回采。
inline void feed(const int16_t *pcm, size_t frames) {
  if (!ready.load()) return;
  size_t samples = frames * CHANNELS;
  while (input.fill(pcm, samples)) afe->feed(frontend, input.pcm);
}

// 单生产者（识别任务）、单消费者（TDM 任务），提示音不占用识别任务。
enum class Cue { NONE, WAKE, SUCCESS, FAILURE };
inline std::atomic<Cue> pending_cue{Cue::NONE};
// 由 ESPHome 主循环单独消费，不能抢走音频任务的提示音事件。
inline std::atomic<bool> screen_wake{false};

inline bool valid_frame(const afe_fetch_result_t *f) {
  return f && f->ret_value == ESP_OK && f->data && f->data_size > 0 &&
         f->data_size % sizeof(int16_t) == 0;
}

inline bool listen_for_command(int channel) {
  mn->clean(model);
  mono.used = 0;
  int chunks = 0, gaps = 0, peak = 0, speech = 0, rejected = 0, rerouted = 0;
  const TickType_t started = xTaskGetTickCount();
  const TickType_t window = pdMS_TO_TICKS(WINDOW_MS);
  while (true) {
    vTaskDelay(1);  // 即使 AFE 已有积压帧也留出调度时间，计入 6 秒窗口。
    const TickType_t elapsed = xTaskGetTickCount() - started;
    if (elapsed >= window) break;
    auto *frame = afe->fetch_with_delay(frontend, std::min<TickType_t>(window - elapsed, pdMS_TO_TICKS(200)));
    if (!valid_frame(frame)) {
      ++gaps;
      continue;
    }
    // 连续输入 AFE 输出，包括命令前后的静音。VAD 只用于统计，避免截断短命令。
    if (frame->vad_state == VAD_SPEECH) ++speech;
    // 2.4.4 的 raw_data 是经过 AFE 处理的交错输出，索引与物理 TDM 槽位不同。
    // 暂停 WakeNet 后默认输出切到最后一路，仍取本次唤醒验证过的通道。
    const bool select_channel = frame->trigger_channel_id != channel && frame->raw_data &&
                                channel >= 0 && channel < frame->raw_data_channels;
    if (select_channel) ++rerouted;
    const int16_t *src = select_channel ? frame->raw_data : frame->data;
    const size_t stride = select_channel ? frame->raw_data_channels : 1;
    size_t samples = frame->data_size / sizeof(int16_t);
    while (samples && mono.fill(src, samples, stride, select_channel ? channel : 0)) {
      ++chunks;
      for (size_t i = 0; i < mono.size; ++i)
        peak = std::max(peak, std::abs(int(mono.pcm[i])));
      const auto state = mn->detect(model, mono.pcm);
      if (state == ESP_MN_STATE_DETECTING) continue;
      if (state == ESP_MN_STATE_DETECTED) {
        const auto *result = mn->get_results(model);
        if (result && result->num > 0) {
          const int id = result->command_id[0];
          const bool accepted = jc_rules::detected(id);
          ESP_LOGI(TAG, "MN slot=%d prob=%.3f accepted=%d ch=%d chunks=%d peak=%d gaps=%d",
                   id, double(result->prob[0]), int(accepted), channel, chunks, peak, gaps);
          return accepted;
        }
        ++rejected;
      }
      // MN7 在一次解码结束时可能给出空结果。剩余窗口内允许再说一次。
      mn->clean(model);
    }
  }
  ESP_LOGW(TAG, "MN timeout %d ms ch=%d chunks=%d peak=%d speech=%d gaps=%d rejected=%d rerouted=%d",
           WINDOW_MS, channel, chunks, peak, speech, gaps, rejected, rerouted);
  return false;
}

inline void detect_task(void *) {
  for (;;) {
    vTaskDelay(1);
    // 词表只在两次识别间切换。一次唤醒最多执行一个动作。
    const bool enabled = jc_rules::sync(mn, model);
    message.store(enabled ? "Wake word" : "No commands");
    auto *frame = afe->fetch(frontend);
    if (!valid_frame(frame)) continue;
    const bool wake = frame->wakeup_state == WAKENET_CHANNEL_VERIFIED ||
                      (frame->raw_data_channels <= 1 && frame->wakeup_state == WAKENET_DETECTED);
    if (!wake) continue;
    screen_wake.store(true);
    if (!enabled) continue;  // 清空命令表后仍可用唤醒词亮屏。
    const int channel = frame->trigger_channel_id;
    message.store("Listening");
    pending_cue.store(Cue::WAKE);
    ESP_LOGI(TAG, "Hi Lexin, channel %d/%d, listening %d ms", channel, frame->raw_data_channels, WINDOW_MS);
    // 监听期间保留 AFE 和回声消除，只运行命令模型。所有退出路径都恢复唤醒。
    afe->disable_wakenet(frontend);
    const bool accepted = listen_for_command(channel);
    afe->enable_wakenet(frontend);
    pending_cue.store(accepted ? Cue::SUCCESS : Cue::FAILURE);
  }
}

inline bool fail(const char *reason) {
  message.store("SR unavailable");
  ESP_LOGE(TAG, "%s", reason);
  heap_caps_free(input.pcm);
  heap_caps_free(mono.pcm);
  if (model) mn->destroy(model);
  if (frontend) afe->destroy(frontend);
  if (models) esp_srmodel_deinit(models);
  return false;
}

// 音频设备开启后仅初始化一次，失败时让蓝牙和本地录放音继续工作。
inline bool begin() {
  // ESP-SR 2.4.4 的加载器直接按首字分配数组。避免把未烧录的 0xffffffff 传给它。
  const auto *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "model");
  uint32_t count = 0;
  if (!part || esp_partition_read(part, 0, &count, sizeof(count)) != ESP_OK || count != 3)
    return fail("Flash srmodels.bin (wn9_hilexin, mn7_cn, fst) to the model partition");
  models = esp_srmodel_init("model");
  char *wake = esp_srmodel_filter(models, "wn9_hilexin", nullptr);
  char *command = esp_srmodel_filter(models, "mn7_cn", nullptr);
  if (!wake || !command || !esp_srmodel_filter(models, "fst", nullptr))
    return fail("Missing WakeNet, MultiNet or FST");

  auto *cfg = afe_config_init("MRMN", models, AFE_TYPE_SR, AFE_MODE_LOW_COST);
  if (!cfg) return fail("AFE config failed");
  cfg->aec_init = true;
  cfg->se_init = true;
  cfg->wakenet_init = true;
  cfg->fixed_first_channel = false;
  cfg->fixed_output_channel = false;
  cfg->vad_enable_channel_trigger = false;
  cfg->wakenet_model_name = wake;
  cfg->memory_alloc_mode = AFE_MEMORY_ALLOC_MORE_PSRAM;
  cfg->output_playback_channel = false;
  afe = esp_afe_handle_from_config(cfg);
  if (afe) frontend = afe->create_from_config(cfg);
  afe_config_free(cfg);
  if (!frontend || afe->get_feed_channel_num(frontend) != CHANNELS || afe->get_samp_rate(frontend) != 16000)
    return fail("AFE requires 4 slots at 16 kHz");
  afe->print_pipeline(frontend);
  mn = esp_mn_handle_from_name(command);
  if (mn) model = mn->create(command, WINDOW_MS);
  if (!model || mn->get_samp_rate(model) != 16000) return fail("MultiNet init failed");
  const int frames = afe->get_feed_chunksize(frontend);
  const int samples = mn->get_samp_chunksize(model);
  if (frames <= 0 || samples <= 0 || !input.allocate(frames * CHANNELS) || !mono.allocate(samples))
    return fail("SR buffers unavailable");

#ifdef CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM
  const auto created = xTaskCreateWithCaps(detect_task, "jc_sr", 12288, nullptr, DETECT_PRIORITY, nullptr,
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  const auto created = xTaskCreate(detect_task, "jc_sr", 12288, nullptr, DETECT_PRIORITY, nullptr);
#endif
  if (created != pdPASS) return fail("Cannot create SR task");
  ready.store(true);
  ESP_LOGI(TAG, "MRMN, AEC, %s + %s, feed=%d, MN=%d", wake, command, frames, samples);
  return true;
}
}  // namespace jc_sr
