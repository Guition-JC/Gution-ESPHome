#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <driver/i2c_master.h>
#include <driver/i2s_tdm.h>
#include <esp_codec_dev.h>
#include <esp_codec_dev_defaults.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "esphome/components/output/binary_output.h"
#include "esphome/core/log.h"

#include "jc_rules.h"
#include "jc_sr.h"
#include "jc_bluetooth.h"

namespace jc_audio {

constexpr char TAG[] = "jc_audio";
constexpr int RATE = 16000;
constexpr int FRAMES = 160;  // 每个 DMA 块 10 ms
constexpr int DMA_BLOCKS = 6;
constexpr int MAX_BLOCKS = 5 * RATE / FRAMES;
constexpr gpio_num_t MCLK = GPIO_NUM_NC;  // -1，ES8389 从 BCLK 取时钟
constexpr uint16_t SLOT_MASK = 0x0f;

enum State { STARTING, EMPTY, READY, RECORD, PLAY, TONE, FAILED };
inline std::atomic<State> state{STARTING};
inline std::atomic<bool> cancelled{false};
inline std::atomic<bool> shutting_down{false};
inline bool thermal_test;
inline esphome::output::BinaryOutput *pa = nullptr;
inline int bus_port;
using MicPair = std::array<int16_t, 2>;
inline MicPair *samples = nullptr;
inline int active_mic = 0;
inline int blocks = 0;

inline const char *status() {
  switch (state.load()) {
    case STARTING: return "Starting";
    case EMPTY: return jc_bt::playing() ? "BT music" : "No recording";
    case READY: return jc_bt::playing() ? "BT music" : "Recording ready";
    case RECORD: return "Recording...";
    case PLAY: return "Playing...";
    case TONE: return "Test tone";
    default: return "Audio unavailable";
  }
}

// 只借用 ESPHome 已建立的 I2C 总线。一个 IN_OUT 设备保持收发时钟和帧宽一致。
struct Codec {
  i2s_chan_handle_t tx = nullptr, rx = nullptr;
  const audio_codec_ctrl_if_t *ctrl = nullptr;
  const audio_codec_data_if_t *data = nullptr;
  const audio_codec_if_t *chip = nullptr;
  esp_codec_dev_handle_t dev = nullptr;

  bool open() {
    i2c_master_bus_handle_t bus = nullptr;
    if (i2c_master_get_bus_handle(bus_port, &bus) != ESP_OK ||
        i2c_master_probe(bus, ES8389_CODEC_DEFAULT_ADDR >> 1, 50) != ESP_OK)
      return false;

    i2s_chan_config_t channels = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channels.dma_frame_num = FRAMES;
    channels.dma_desc_num = DMA_BLOCKS;
    channels.auto_clear_after_cb = true;
    i2s_tdm_config_t tdm{};
    tdm.clk_cfg = I2S_TDM_CLK_DEFAULT_CONFIG(RATE);
    tdm.slot_cfg = I2S_TDM_PHILIPS_SLOT_DEFAULT_CONFIG(
        I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, static_cast<i2s_tdm_slot_mask_t>(SLOT_MASK));
    tdm.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_16BIT;
    tdm.slot_cfg.total_slot = 4;
    tdm.slot_cfg.ws_width = 32;
    tdm.slot_cfg.left_align = true;
    tdm.gpio_cfg.mclk = MCLK;
    tdm.gpio_cfg.bclk = GPIO_NUM_54;
    tdm.gpio_cfg.ws = GPIO_NUM_47;
    tdm.gpio_cfg.dout = GPIO_NUM_56;
    tdm.gpio_cfg.din = GPIO_NUM_16;
    if (i2s_new_channel(&channels, &tx, &rx) != ESP_OK ||
        i2s_channel_init_tdm_mode(tx, &tdm) != ESP_OK ||
        i2s_channel_init_tdm_mode(rx, &tdm) != ESP_OK ||
        i2s_channel_enable(tx) != ESP_OK || i2s_channel_enable(rx) != ESP_OK)
      return false;

    audio_codec_i2c_cfg_t i2c{};
    i2c.bus_handle = bus;
    i2c.port = bus_port;
    i2c.addr = ES8389_CODEC_DEFAULT_ADDR;  // 驱动接收 8 位地址 0x20
    i2c.clock_speed_hz = 100000;
    ctrl = audio_codec_new_i2c_ctrl(&i2c);
    audio_codec_i2s_cfg_t i2s{};
    i2s.port = I2S_NUM_0;
    i2s.tx_handle = tx;
    i2s.rx_handle = rx;
    data = audio_codec_new_i2s_data(&i2s);
    if (!ctrl || !data) return false;

    es8389_codec_cfg_t config{};
    config.ctrl_if = ctrl;
    config.codec_mode = ESP_CODEC_DEV_WORK_MODE_BOTH;
    config.pa_pin = -1;  // GPIO42 由 audio_pa 独占，录音不开功放
    config.use_mclk = MCLK != GPIO_NUM_NC;
    config.no_dac_ref = false;  // 独立启用回采，4 × 16 bit，BCLK = 64fs
    config.hw_gain.pa_voltage = 5.0f;
    config.hw_gain.codec_dac_voltage = 3.3f;
    config.hw_gain.pa_gain = 6.0f;
    chip = es8389_codec_new(&config);
    if (!chip) return false;

    esp_codec_dev_cfg_t device{};
    device.dev_type = ESP_CODEC_DEV_TYPE_IN_OUT;
    device.codec_if = chip;
    device.data_if = data;
    dev = esp_codec_dev_new(&device);
    esp_codec_dev_sample_info_t fmt{};
    fmt.sample_rate = RATE;
    fmt.bits_per_sample = 16;
    fmt.channel = 4;
    fmt.channel_mask = SLOT_MASK;
    fmt.mclk_multiple = 256;
    if (!dev || esp_codec_dev_open(dev, &fmt) != ESP_CODEC_DEV_OK) return false;
    // 1.6.2 的 open 不转发全部 I2S 错误，确认两个方向都已启动。
    for (auto channel : {tx, rx}) {
      i2s_chan_info_t info{};
      if (i2s_channel_get_info(channel, &info) != ESP_OK || !info.is_enabled ||
          info.mode != I2S_COMM_MODE_TDM || info.bclk_hz != RATE * 64) {
        ESP_LOGE(TAG, "Invalid TDM clock or channel state");
        return false;
      }
    }
    // 1.6.2 的 set_in_gain 同时设置左右 PGA，模拟通道 0/1 对应 TDM 槽 0/2。
    if (esp_codec_dev_set_in_gain(dev, 30.0f) != ESP_CODEC_DEV_OK ||
        esp_codec_dev_set_out_vol(dev, 71) != ESP_CODEC_DEV_OK) return false;
    int adc, left, right;
    if (esp_codec_dev_read_reg(dev, 0x20, &adc) == ESP_CODEC_DEV_OK &&
        esp_codec_dev_read_reg(dev, 0x72, &left) == ESP_CODEC_DEV_OK &&
        esp_codec_dev_read_reg(dev, 0x73, &right) == ESP_CODEC_DEV_OK) {
      ESP_LOGI(TAG, "ES8389 ADC mute=%d, PGA codes M0=%d M1=%d", adc & 3, left & 15, right & 15);
    }
    return true;
  }

  void release() {
    if (dev) esp_codec_dev_delete(dev);
    if (chip) audio_codec_delete_codec_if(chip);
    if (data) audio_codec_delete_data_if(data);
    if (ctrl) audio_codec_delete_ctrl_if(ctrl);
    for (auto channel : {rx, tx}) {
      if (channel) {
        i2s_chan_info_t info{};
        if (i2s_channel_get_info(channel, &info) == ESP_OK && info.is_enabled) i2s_channel_disable(channel);
        i2s_del_channel(channel);
      }
    }
  }
};

struct Frame {
  int16_t m0, r0, m1, r1;  // RX 为 MRMR，R0/R1 仅作回采参考
};
static_assert(sizeof(Frame) == 8);

// 整段录音只选一次麦克风。去掉直流分量后比较能量，避免反相相加或逐帧跳变。
inline void prepare_recording(int count) {
  if (count == 0) return;
  int64_t sum[2]{};
  for (int i = 0; i < count; ++i) {
    sum[0] += samples[i][0];
    sum[1] += samples[i][1];
  }
  const int dc[] = {int(sum[0] / count), int(sum[1] / count)};
  int64_t energy[2]{};
  int peak[2]{};
  for (int i = 0; i < count; ++i) {
    for (int ch = 0; ch < 2; ++ch) {
      const int value = samples[i][ch] - dc[ch];
      energy[ch] += int64_t(value) * value;
      peak[ch] = std::max(peak[ch], std::abs(value));
    }
  }
  active_mic = energy[1] > energy[0] ? 1 : 0;
  const int level = peak[active_mic];
  // 仅补偿较弱的录音，最多 8 倍。静音和接近满幅的输入不提升。
  const int gain = level >= 32 ? std::clamp(16384 / level, 1, 8) : 1;
  for (int i = 0; i < count; ++i) {
    auto &sample = samples[i][active_mic];
    sample = static_cast<int16_t>(std::clamp((sample - dc[active_mic]) * gain, -32768, 32767));
  }
  ESP_LOGI(TAG, "MRMR %d ms, M0 RMS=%d peak=%d, M1 RMS=%d peak=%d, selected M%d gain=%dx",
           count * 1000 / RATE, int(std::sqrt(energy[0] / count)), peak[0],
           int(std::sqrt(energy[1] / count)), peak[1], active_mic, gain);
}

// 10 ms 一块。首块预开功放，末尾让 DMA 排空。每个短音有 10 ms 淡入、淡出。
struct Feedback {
  using Cue = jc_sr::Cue;
  struct Notes { int first, second; };
  static Notes notes(Cue code) {
    switch (code) {
      case Cue::WAKE: return {1000, 0};
      case Cue::SUCCESS: return {800, 1200};
      case Cue::FAILURE: return {700, 400};
      default: return {0, 0};
    }
  }

  static constexpr int LENGTH = 8, GAP = 3, FADE = FRAMES;
  // 所有音符都是 100 Hz 的整数倍。仅在启动时生成一个周期的波表。
  static constexpr int PERIOD = RATE / 100;
  int16_t wave[PERIOD];
  Feedback() {
    for (int i = 0; i < PERIOD; ++i)
      wave[i] = static_cast<int16_t>(8000 * std::sin(6.283185307f * i / PERIOD));
  }

  Notes pattern{};
  int block = 0, end = 0;
  bool active() const { return block < end + DMA_BLOCKS + 1 && pattern.first != 0; }

  void next_block() {
    if (active()) ++block;
    if (active()) return;
    const Cue code = jc_sr::pending_cue.exchange(Cue::NONE);
    if (code == Cue::NONE) return;
    pattern = notes(code);
    block = 0;
    end = 1 + LENGTH + (pattern.second ? GAP + LENGTH : 0);
  }

  int16_t mix(int16_t source, int i) const {
    if (block == 0 || block >= end) return source;
    // 双音中间保持同一背景增益。音乐最低为 75%，即使满幅叠加也不会削顶。
    const int pos = block - 1;
    const int duck = std::min({pos * FRAMES + i, (end - block) * FRAMES - 1 - i, FADE});
    const int music = source * (4 * FADE - duck) / (4 * FADE);
    if (pos >= LENGTH && pos < LENGTH + GAP) return static_cast<int16_t>(music);
    const int hz = pos < LENGTH ? pattern.first : pattern.second;
    const int t = (pos < LENGTH ? pos : pos - LENGTH - GAP) * FRAMES + i;
    const int fade = std::min({t, LENGTH * FRAMES - 1 - t, FADE});
    const int tone = wave[(t * (hz / 100)) % PERIOD] * fade / FADE;
    return static_cast<int16_t>(music + tone);
  }
};

// 唯一的 TDM 读写任务。RX 每次覆盖整个块，旧数据绝不用于输出。
EXT_RAM_NOINIT_ATTR static Frame buffer[FRAMES];
inline void stream(esp_codec_dev_handle_t dev) {
  constexpr int16_t tone[] = {0, 1567, 2896, 3784, 4096, 3784, 2896, 1567,
                             0, -1567, -2896, -3784, -4096, -3784, -2896, -1567};
  int n = 0, ref0 = 0, ref1 = 0;
  Feedback cue;
  bool amp = false;
  state.store(EMPTY);
  while (!shutting_down.load()) {
    if (esp_codec_dev_read(dev, buffer, sizeof(buffer)) != ESP_CODEC_DEV_OK) break;
    jc_sr::feed(reinterpret_cast<const int16_t *>(buffer), FRAMES);
    const State cmd = state.load();
    const bool local_play = cmd == TONE || cmd == PLAY;
    const bool recording = cmd == RECORD;
    const int total = cmd == TONE ? RATE / FRAMES : blocks;
    int16_t mono[FRAMES]{};
    // 录音、测试音和本地回放优先，仍消费蓝牙缓冲，结束后跟上实时进度。
    jc_bt::read(mono, FRAMES);
    cue.next_block();
    const bool music = !recording && jc_bt::playing();
    const bool enable = local_play || music || cue.active();
    if (enable != amp) {
      amp = enable;
      if (amp && !shutting_down.load()) pa->turn_on();
      else pa->turn_off();
    }
    for (int i = 0; i < FRAMES; ++i) {
      auto &frame = buffer[i];
      int16_t value = music ? mono[i] : 0;
      if (recording) samples[n * FRAMES + i] = {frame.m0, frame.m1};
      if (local_play) {
        ref0 = std::max(ref0, std::abs(int(frame.r0)));
        ref1 = std::max(ref1, std::abs(int(frame.r1)));
        value = n >= total ? 0 : cmd == TONE ? tone[i % 16] : samples[n * FRAMES + i][active_mic];
      }
      value = cue.mix(value, i);
      frame = {value, 0, value, 0};
    }
    if (esp_codec_dev_write(dev, buffer, sizeof(buffer)) != ESP_CODEC_DEV_OK) break;
    if (!recording && !local_play) continue;
    ++n;
    // 排空最后一批 DMA，再切回蓝牙或关闭功放。
    if (n < (recording ? MAX_BLOCKS : total + DMA_BLOCKS + 1) && !cancelled.load()) continue;
    if (recording) {
      blocks = n;
      prepare_recording(blocks * FRAMES);
    } else {
      ESP_LOGI(TAG, "DAC reference peak R0=%d R1=%d", ref0, ref1);
    }
    n = ref0 = ref1 = 0;
    state.store(blocks ? READY : EMPTY);
  }
  pa->turn_off();
}

inline void run(void *) {
  Codec codec;
  samples = static_cast<MicPair *>(heap_caps_malloc(MAX_BLOCKS * FRAMES * sizeof(MicPair),
                                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (samples && codec.open()) {
    ESP_LOGI(TAG, "ES8389 ready, TDM 16 kHz, BCLK 1.024 MHz, DAC reference enabled");
    if (!thermal_test) {
      jc_sr::begin();
      jc_bt::begin();
      ESP_LOGI(TAG, "Free internal=%u, largest=%u, PSRAM=%u",
               unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
               unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
               unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
    }
    stream(codec.dev);
  }
  state.store(FAILED);
  if (!shutting_down.load()) ESP_LOGE(TAG, "ES8389 initialization or I/O failed");
  codec.release();
  heap_caps_free(samples);
  vTaskDelete(nullptr);
}

inline void begin(int port, esphome::output::BinaryOutput *amplifier, bool test) {
  bus_port = port;
  thermal_test = test;
  pa = amplifier;
  pa->turn_off();
  if (xTaskCreate(run, "es8389", 12288, nullptr, 5, nullptr) != pdPASS)
    state.store(FAILED);
}

inline void request(State command) {
  const State current = state.load();
  if (current != EMPTY && current != READY) return;
  if (current == EMPTY && command == PLAY) {
    ESP_LOGW(TAG, "Record before playing");
    return;
  }
  cancelled.store(false);
  state.store(command);
}

inline void stop() {
  cancelled.store(true);
  if (jc_bt::playing()) jc_bt::command(1);
}

inline void shutdown() { shutting_down.store(true); }

}  // namespace jc_audio
