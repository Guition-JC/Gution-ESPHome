#pragma once

#include <cstddef>
#include <cstdint>
#include <driver/jpeg_decode.h>
#include <esp_heap_caps.h>

namespace jc_cover {

// 在主循环中调用。输入为蓝牙接收完成后移交的只读缓冲，输出为 120×120 个像素。
// 失败时不修改输出，避免 LVGL 读到残缺图像。仅在取到新封面时占用硬解及中间缓冲。
inline bool decode(const uint8_t *jpeg, size_t size, uint16_t *rgb565) {
  if (!jpeg || !rgb565 || size < 4 || size > 256 * 1024 ||
      jpeg[0] != 0xFF || jpeg[1] != 0xD8 || jpeg[size - 2] != 0xFF || jpeg[size - 1] != 0xD9)
    return false;

  jpeg_decode_picture_info_t info{};
  if (jpeg_decoder_get_info(jpeg, size, &info) != ESP_OK ||
      !info.width || !info.height || info.width > 512 || info.height > 512 ||
      (info.width * info.height) % 8 != 0)
    return false;

  // S31 按 MCU 对齐。200×200 的 4:2:0 缩略图实际输出为 208×208，不能按 200 跨行。
  const bool gray = info.sample_method == JPEG_DOWN_SAMPLING_GRAY;
  const bool y420 = info.sample_method == JPEG_DOWN_SAMPLING_YUV420;
  const bool y422 = info.sample_method == JPEG_DOWN_SAMPLING_YUV422;
  const unsigned block_w = (y420 || y422) ? 16 : 8;
  const unsigned block_h = y420 ? 16 : 8;
  const unsigned stride = (info.width + block_w - 1) / block_w * block_w;
  const unsigned rows = (info.height + block_h - 1) / block_h * block_h;
  const unsigned expected = stride * rows * (gray ? 1 : 2);
  jpeg_decode_memory_alloc_cfg_t memory{};
  memory.buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER;
  size_t capacity = 0;
  auto *pixels = static_cast<uint8_t *>(jpeg_alloc_decoder_mem(expected, &memory, &capacity));
  if (!pixels) return false;

  jpeg_decode_engine_cfg_t engine_cfg{};
  engine_cfg.timeout_ms = 30;
  jpeg_decoder_handle_t engine = nullptr;
  uint32_t written = 0;
  esp_err_t err = jpeg_new_decoder_engine(&engine_cfg, &engine);
  if (err == ESP_OK) {
    jpeg_decode_cfg_t format{};
    format.output_format = gray ? JPEG_DECODE_OUT_FORMAT_GRAY : JPEG_DECODE_OUT_FORMAT_RGB565;
    format.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR;  // IDF 的 RGB565 小端输出
    format.conv_std = JPEG_YUV_RGB_CONV_STD_BT601;
    err = jpeg_decoder_process(engine, &format, jpeg, size, pixels, capacity, &written);
    jpeg_del_decoder_engine(engine);
  }
  if (err != ESP_OK || written != expected) {
    heap_caps_free(pixels);
    return false;
  }

  // 对可见区域居中裁方，从目标像素中心映射到源图，跳过 MCU 补边。
  constexpr unsigned side = 120;
  const unsigned crop = info.width < info.height ? info.width : info.height;
  const unsigned left = (info.width - crop) / 2, top = (info.height - crop) / 2;
  for (unsigned y = 0; y < side; ++y) {
    const unsigned row = top + (2 * y + 1) * crop / (2 * side);
    for (unsigned x = 0; x < side; ++x) {
      const unsigned col = left + (2 * x + 1) * crop / (2 * side);
      const unsigned offset = row * stride + col;
      if (gray) {
        const unsigned v = pixels[offset];
        *rgb565++ = uint16_t(((v & 0xF8) << 8) | ((v & 0xFC) << 3) | (v >> 3));
      } else {
        *rgb565++ = reinterpret_cast<const uint16_t *>(pixels)[offset];
      }
    }
  }
  heap_caps_free(pixels);
  return true;
}

}  // namespace jc_cover
