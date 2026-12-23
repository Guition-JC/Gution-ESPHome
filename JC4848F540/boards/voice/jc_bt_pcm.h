#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace jc_bt {

// SBC 解码输出为 16 位小端 PCM。保留分数相位，跨回调连续处理 44.1 kHz 输入。
class Downmix {
 public:
  void reset(unsigned rate) {
    rate_ = rate;
    phase_ = index_ = 0;
    std::memset(history_, 0, sizeof(history_));
  }

  bool convert(int sample, int16_t &out) {
    if (rate_ == 16000) {
      out = sample;
      return true;
    }
    history_[index_++ & 63] = sample;
    phase_ += 16000;
    if (phase_ < rate_) return false;
    phase_ -= rate_;
    // 仅对需要的输出点做低通。非整数抽取时在相邻滤波结果间插值。
    const auto *taps = rate_ == 32000 ? FIR32 : rate_ == 44100 ? FIR44 : FIR48;
    const int current = filter(index_ - 1, taps);
    const int value = phase_ ? current + (filter(index_ - 2, taps) - current) * int(phase_) / 16000 : current;
    out = value < -32768 ? -32768 : value > 32767 ? 32767 : value;
    return true;
  }

 private:
  // 49 点对称 Hamming 窗 sinc，截止 6.6 kHz，Q14 单位直流增益。
  static constexpr int16_t FIR32[] = {-5,-19,-5,25,26,-24,-61,-3,96,70,-102,-175,37,
                                      283,132,-326,-407,212,751,184,-1092,-1140,1343,5007,6770};
  static constexpr int16_t FIR44[] = {-9,7,22,22,-2,-40,-58,-22,62,126,88,-64,-225,
                                      -226,7,340,474,180,-449,-943,-710,528,2442,4192,4900};
  static constexpr int16_t FIR48[] = {17,16,4,-19,-37,-31,10,68,96,48,-71,-187,-190,
                                      -22,243,413,295,-142,-669,-871,-377,875,2531,3944,4496};
  int filter(unsigned end, const int16_t *taps) const {
    int sum = taps[24] * history_[(end - 24) & 63];
    for (unsigned k = 0; k < 24; ++k)
      sum += taps[k] * (history_[(end - k) & 63] + history_[(end - 48 + k) & 63]);
    return sum >> 14;
  }
  int16_t history_[64]{};
  unsigned rate_{}, phase_{}, index_{};
};

// 单生产者（SBC 回调）和单消费者（I2S 任务）。控制回调只发布配置，
// 不改读写位置。每次暂停、重连、格式切换都使已排队和处理中的旧包失效。
class Pcm {
 public:
  struct Sample {
    int16_t value;
    uint16_t epoch;
  };
  static constexpr unsigned CAPACITY = 4096;
  static constexpr unsigned PREBUFFER = 1600;  // 16 kHz 下 100 ms，复用原有 FIFO
  static_assert(PREBUFFER < CAPACITY);
  unsigned underruns() const { return underruns_.load(); }

  void configure(unsigned rate, bool stereo) {
    const unsigned epoch = (format_.load() >> 17) + 1;
    format_.store((epoch << 17) | (unsigned(stereo) << 16) | rate);
  }
  bool active() const { return (format_.load() & 0xffff) != 0; }

  void push(Sample *fifo, const uint8_t *data, size_t bytes) {
    const unsigned format = format_.load();
    const unsigned rate = format & 0xffff;
    if (!rate) return;
    if (format != last_) {
      mix_.reset(rate);
      last_ = format;
    }
    const unsigned stride = format & 0x10000 ? 4 : 2;
    const unsigned limit = tail_.load() + CAPACITY;
    unsigned head = head_.load();
    while (bytes >= stride && head != limit) {
      int16_t frame[2], value;
      std::memcpy(frame, data, stride);
      const int mono = stride == 4 ? (frame[0] + frame[1]) / 2 : frame[0];
      if (mix_.convert(mono, value))
        fifo[head++ % CAPACITY] = {value, uint16_t(format >> 17)};
      data += stride;
      bytes -= stride;
    }
    head_.store(head);
  }

  size_t read(const Sample *fifo, int16_t *output, size_t count) {
    const unsigned format = format_.load();
    unsigned pos = tail_.load();
    const unsigned end = head_.load();
    if (format != reading_) {
      reading_ = format;
      buffered_ = false;
    }
    while (pos != end && fifo[pos % CAPACITY].epoch != (format >> 17)) ++pos;
    size_t used = 0;
    if ((format & 0xffff) && (buffered_ || end - pos >= PREBUFFER)) {
      while (pos != end && used < count && fifo[pos % CAPACITY].epoch == (format >> 17))
        output[used++] = fifo[pos++ % CAPACITY].value;
      if (buffered_ && used < count) ++underruns_;
      buffered_ = used == count;
    }
    tail_.store(pos);
    return used;
  }

 private:
  std::atomic<unsigned> format_{0}, head_{0}, tail_{0};
  std::atomic<unsigned> underruns_{0};
  Downmix mix_;
  unsigned last_{}, reading_{};
  bool buffered_{};
};

}  // namespace jc_bt
