---
version: alpha
name: 86Switch 月色
description: "深蓝湖景上叠加 #20364A 圆角面板。文字以白色和 #C6D6E4 为主，杏色 #FFD598 标出开关、播放键和当前底栏。原稿的中文采用 Noto Sans SC，数字采用 Inter。"
colors:
  canvas: "#101E30"
  surface: "#20364A"
  primary: "#FFD598"
  on-primary: "#152333"
  ink: "#FFFFFF"
  ink-muted: "#C6D6E4"
typography:
  clock: {fontFamily: Inter, fontSize: 80px, fontWeight: 500, lineHeight: 1.15, letterSpacing: 0}
  temperature: {fontFamily: Inter, fontSize: 72px, fontWeight: 500, lineHeight: 1.15, letterSpacing: 0}
  reading: {fontFamily: Inter, fontSize: 56px, fontWeight: 500, lineHeight: 1.15, letterSpacing: 0}
  title: {fontFamily: Noto Sans SC, fontSize: 28px, fontWeight: 600, lineHeight: 1.15, letterSpacing: 0}
  date: {fontFamily: Noto Sans SC, fontSize: 24px, fontWeight: 400, lineHeight: 1.15, letterSpacing: 0}
  body: {fontFamily: Noto Sans SC, fontSize: 20px, fontWeight: 400, lineHeight: 1.15, letterSpacing: 0}
  state: {fontFamily: Noto Sans SC, fontSize: 18px, fontWeight: 400, lineHeight: 1.15, letterSpacing: 0}
  caption: {fontFamily: Inter, fontSize: 16px, fontWeight: 400, lineHeight: 1.15, letterSpacing: 0}
rounded: {small: 16px, large: 24px, full: 9999px}
spacing: {xs: 4px, sm: 8px, md: 12px, lg: 16px, xl: 20px, edge: 24px, wide: 32px, section: 40px}
components:
  switch-on: {backgroundColor: "{colors.primary}", textColor: "{colors.on-primary}", rounded: "{rounded.large}"}
  switch-off: {backgroundColor: "{colors.surface}", textColor: "{colors.ink}", rounded: "{rounded.large}"}
  play: {backgroundColor: "{colors.primary}", rounded: "{rounded.full}"}
---

## Overview
原型取自 Penpot Page 1 的 01–05 五个 480×480 画板。首页有三路、单路两种布局，底部四项导航固定。

## Colors
使用原稿 primitives、semantic 和 modes/dark 的颜色。开关和导航同时用文字及高亮区分状态。

## Typography
字号、字重与行高来自画板文本。固件中使用 Noto Sans CJK SC Medium 裁剪的 Moon Panel 子集，另用 Moon Panel Latin 补齐 Ÿ、ẞ。16、18、20 px 的本地字形使用 2 bpp，24、28 px 和大号数字使用 4 bpp。媒体标题和歌手优先使用本地字形，缺字由 HA 的 jc_glyphs.render 按原字号补齐，保存在专用 PSRAM 缓存中。配网列表使用 cn16 的离线子集。字体许可见 assets/OFL.txt。LVGL 提供的 Montserrat 字体及图标许可见 assets/Montserrat-OFL.txt 和 assets/FontAwesome5-LICENSE.txt。

## Layout
三路按键宽 136、高 160，间隔 12，两侧各 24。单路宽 432。底栏每项 108×84。室内页背景按原型放大 1.2 倍，避开湿度值。

## Elevation & Depth
固件将室内和音乐控制区设为 78% 不透明度，保留湖面纹理。

## Shapes
面板圆角 24，播放键为直径 80 的圆。

## Components
设计文件未定义共享组件。按画板形状提取开关、底栏、播放、温湿度和天气图形，另补断开、唤醒和设置图标。

## Do's and Don'ts
保持底栏触摸区固定。开关同时显示文字和状态色。避免背景月亮与室内读数重叠。

## Responsive Behavior
仅有固定尺寸画板。

## Iteration Guide
八种语言的固定文案集中在 `locales.tsv`，每行指定键、字号和可用像素宽度。语言编号按列顺序持久化，新语言只能追加。配网页和设置页的下拉列表需与 languages 行一致。旧偏好由 ui_english 迁移到 ui_language。

修改文案后，在安装了 fontTools、Noto Sans CJK Medium 2.004 和 Noto Sans Medium 2.015 的环境执行 `python3 -B prepare_locales.py`。脚本从本机字体生成两个重命名的 OFL 子集、`locales.h` 和 `assets.yaml`。保留 assets 内随附的版权声明和许可文件。远程构建后实测语言切换、重启恢复、触摸与音频并发。

## Known Gaps
设置、配网、密钥页、故障提示和多语言文案为固件扩展。预览使用模拟读数，无法验证 LCD 色差、触控、音频延迟和手机媒体兼容性。
