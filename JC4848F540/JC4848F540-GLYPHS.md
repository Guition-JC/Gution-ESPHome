# JC4848F540 动态字库使用指南

[English](JC4848F540-GLYPHS-EN.md)

如果蓝牙音乐页能显示曲名和歌手，但有些字显示成方框或空白，可以在 Home Assistant（简称 HA）中安装 **JC4848F540 Glyphs**。面板遇到内置字体缺少的字符时，会自动向 HA 获取对应的字形。

动态字库是可选功能。面板自带八种语言的菜单、日期和数字，日常操作无需安装字库。当前示例仅为音乐页的**曲名和歌手**补字。

## 安装前准备

- 面板已使用本仓库的 [JC4848F540 配置](jc4848f540.yaml)，并已[接入 Home Assistant](JC4848F540.md#接入-home-assistant)。如果已经使用这份配置，安装字库无需重新刷写面板。
- 可以访问 HA 的配置目录。组件和完整字体都放在 **HA 服务器**上，无需复制到 ESPHome 工作区。
- 每台 HA 服务器只需安装一次字库。多块面板可以共用，分别为每块面板开启操作权限即可。

## 1. 准备组件和字体

1. 下载并解压本仓库，打开 [home_assistant/custom_components/jc_glyphs](../home_assistant/custom_components/jc_glyphs/) 文件夹。请保留整个 `jc_glyphs` 文件夹及其子目录。
2. 仓库中的组件源码未包含完整字体。打开 [Noto 官方字体仓库中的 NotoSansCJK-Medium.ttc](https://github.com/notofonts/noto-cjk/blob/main/Sans/OTC/NotoSansCJK-Medium.ttc)，点击 **Download raw file** 下载字体。
3. 将下载的 `NotoSansCJK-Medium.ttc` 放入 `jc_glyphs` 文件夹，与 `manifest.json` 放在同一层。请保留文件名和大小写。面板资源中的 `moon.otf` 只包含部分字符，不能代替完整字体。

如果你拿到的是已打包的 `JC4848F540-HA-glyphs.zip`，解压后打开 `custom_components/jc_glyphs/`。确认其中已有上述字体后，可直接进行下一步。

## 2. 复制到 Home Assistant

找到 HA 中存放 `configuration.yaml` 的文件夹，这就是 [HA 配置目录](https://www.home-assistant.io/docs/configuration/#to-find-the-configuration-directory)。

| 安装方式 | 在哪里放置组件 |
| --- | --- |
| Home Assistant OS | 通过文件共享或文件管理工具打开配置目录。HA 中通常为 `/config`，部分编辑器显示为 `/homeassistant`。 |
| Home Assistant Container（Docker / NAS） | 在容器的存储挂载设置中找到映射到 `/config` 的宿主机目录。使用命名卷时，打开对应卷中的配置目录。 |

在配置目录中打开 `custom_components`，没有就新建。把准备好的 **整个 `jc_glyphs` 文件夹**复制进去，保留已有的其他集成。复制后目录结构如下。

```text
HA 配置目录/
├── configuration.yaml
└── custom_components/
    └── jc_glyphs/
        ├── __init__.py
        ├── config_flow.py
        ├── manifest.json
        ├── renderer.py
        ├── services.yaml
        ├── strings.json
        ├── NotoSansCJK-Medium.ttc
        ├── OFL.txt
        ├── brand/
        └── translations/
```

确认文件路径为 `/config/custom_components/jc_glyphs/manifest.json`，避免多套一层 `jc_glyphs`。按此方式安装无需修改 `configuration.yaml`，也无需安装 HACS。

## 3. 启用字库并为面板授权

1. 复制完成后重启 Home Assistant。使用 Docker 时，重启 HA 容器即可，无需重建镜像。
2. 刷新 HA 网页，进入 **设置 → 设备与服务 → 添加集成**，搜索 **JC4848F540 Glyphs**。
3. 打开“启用 JC4848F540 动态字库”，点击 **提交**。集成会使用字体中的简体中文字形。首次加载时，HA 可能需要联网安装 Pillow 和 fonttools。
4. 返回 **设置 → 设备与服务 → ESPHome**，点击这块面板旁的齿轮图标，启用 [允许设备执行 Home Assistant 操作](https://www.home-assistant.io/integrations/esphome/#options)，点击 **提交** 保存。请只为信任的设备授权。如果已为该面板的天气预报或语音控制开启权限，可跳过这一步。

## 4. 在音乐页使用

按[蓝牙音乐使用说明](JC4848F540.md#蓝牙音乐)连接手机，播放一首之前显示缺字的歌曲，打开面板的 **音乐** 页并保持亮屏。首次遇到缺字时，文字可能稍后才显示完整。面板会自动刷新，无需手动导入曲目或设置自动化。

- **断网时**，内置字体和已缓存的字形仍可显示。新的缺字需要等面板重新连接 HA 后才能补齐。
- **重启面板后**，临时缓存会清空。再次打开音乐页时，面板会按需重新获取字形。
- **补字时**，面板通过已有的 ESPHome 加密连接发送缺失字符的编号、字号和请求序号。字符编号可能透露部分曲目信息。字形由 HA 本地生成，无需额外令牌或开放端口。

## 更新字库

更新前备份 HA 中的 `custom_components/jc_glyphs/`。将新版组件文件复制到原目录，保留完整的 `NotoSansCJK-Medium.ttc`，然后重启 HA。若更换了字体文件，也请重启面板以清除旧缓存。

如果旧版已通过 `configuration.yaml` 中的 `jc_glyphs:` 配置运行，可继续使用原来的字体路径，无需在网页中重复添加集成。

## 常见问题

| 遇到的情况 | 处理方法 |
| --- | --- |
| 添加集成时搜不到 JC4848F540 Glyphs | 确认复制到了当前 HA 实例的配置目录，检查 `manifest.json` 所在层级。重启 HA 后刷新浏览器。 |
| 提示“缺少字体”或无法打开字体 | 检查 `NotoSansCJK-Medium.ttc` 是否与 `manifest.json` 同级。若下载成了网页或文件不完整，请通过 **Download raw file** 重新下载并重启 HA。 |
| 提示已配置动态字库 | 同一台 HA 只需启用一次。检查已有集成或 YAML 配置，直接为需要补字的面板授权。 |
| 曲名或歌手整行都没有显示 | 先确认手机播放器能通过蓝牙发送曲目信息。字库只能补齐已收到的文字，无法获取播放器未提供的曲名或歌手。 |
| 仍有大量文字显示为方框 | 确认面板在 HA 中在线、字库已启用，并已允许该面板执行 HA 操作。恢复权限后等待约 1 分钟，若仍未恢复，重新加载该面板的 ESPHome 集成并打开音乐页。 |
| 只有个别生僻字或表情无法显示 | 字体覆盖范围有限，部分生僻字、彩色表情和复杂组合字符可能无法显示。 |
| Wi-Fi 列表中的网络名称仍有缺字 | 扫描网络时面板只使用内置字体。可以返回配网页，按[手机配网说明](JC4848F540.md#连接-wi-fi)扫码选择网络。 |
