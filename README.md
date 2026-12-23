# Guition ESPHome 产品示例

[English](README-EN.md)

本仓库由 Guition 公司维护，提供适用于 Guition 产品的 ESPHome 示例配置、板级驱动、界面资源和使用说明。**目前仅提供 JC4848F540 一款产品的配置**，后续会按型号陆续添加更多示例。请先核对设备型号，再选择对应目录中的配置。

| 产品型号 | 硬件 | 示例功能 | 配置与预览 |
| --- | --- | --- | --- |
| [JC4848F540](JC4848F540/) | ESP32-S31，480 × 480 触摸屏 | 三路开关、温湿度、离线语音、蓝牙音乐、Home Assistant 天气 | [主配置](JC4848F540/jc4848f540.yaml) · [中文预览](JC4848F540/JC4848F540-ZH.png) · [English preview](JC4848F540/JC4848F540-EN.png) |

ESPHome 可以把 YAML 配置和配套资源编译成设备固件。第一次使用建议安装 **ESPHome Device Builder 桌面版**，在浏览器中完成配置检查、编译、刷写和日志查看。使用面板的本地功能无需安装 Home Assistant（下文简称 HA）。

[下载安装](#1-下载仓库和安装-esphome) · [设置工作区](#2-设置-esphome-工作区) · [填写密钥](#3-填写本地密钥) · [首次刷写](#4-校验配置并通过-usb-首次刷写) · [配网与验证](#5-配网并验证面板) · [无线更新](#6-通过网络更新固件) · [命令行](#命令行方式) · [常见问题](#常见问题)

## 1. 下载仓库和安装 ESPHome

1. 在本仓库页面选择 **Code → Download ZIP**，解压后找到 [JC4848F540](JC4848F540/) 文件夹。也可以在 **Code** 中复制仓库的 HTTPS 地址，用 `git clone` 下载完整仓库。
2. 打开 [ESPHome 官方下载页](https://esphome.io/install/)，按下面的表格选择一种安装方式。桌面版和 HA 应用都自带 Python 环境。
3. 首次启动和编译需要联网下载依赖。若桌面版提示缺少 Git，请先[安装 Git](https://git-scm.com/downloads)，再重启 Device Builder。

| 使用环境 | 下载与启动 |
| --- | --- |
| Windows | 下载并运行 `.exe` 安装程序。安装完成后从开始菜单打开 **ESPHome Device Builder**。 |
| macOS | 按处理器选择 Apple Silicon 或 Intel，打开 `.dmg`，将应用拖入“应用程序”后启动。 |
| Linux | 根据发行版选择 `.deb`、`.rpm` 或其他对应软件包。使用 AppImage 时，先在文件属性中允许执行，再双击启动。 |
| Home Assistant OS | 在官方安装页选择 **Home Assistant OS**，打开 ESPHome Device Builder 应用，依次点击 **安装 → 启动 → 打开 Web 界面**。 |

桌面版首次启动会初始化环境并自动打开浏览器。若页面没有打开，从系统托盘或 macOS 菜单栏的 ESPHome 图标选择 **Open Dashboard**，也可访问默认地址 <http://localhost:6052>。

本示例的目标版本为 **ESPHome 2026.12.1、ESP-IDF 6.1.1**。若旧版无法识别 `esp32s31` 或 OTA 加密配置，可在桌面版菜单中选择 **Check for Updates**，或按[命令行方式](#命令行方式)安装指定版本。

## 2. 设置 ESPHome 工作区

工作区是 Device Builder 读取设备配置的文件夹。**主配置、`boards/` 和 `secrets.yaml` 要在同一层**。主配置通过相对路径加载驱动、字体、图片、语音代码和分区表，只下载一个 YAML 文件会导致校验失败。

### 找到当前工作区

- **桌面版**　点击 ESPHome 托盘或菜单栏图标，选择 **Open Config Folder**。默认目录为 Windows 的 `%USERPROFILE%\esphome` 或 macOS、Linux 的 `~/esphome/`。如果已改过路径，以实际打开的目录为准。
- **Home Assistant OS**　在 HA 配置目录中找到 `esphome/`（通常为 `/config/esphome/`），通过文件共享或文件管理工具将示例复制到这里。浏览器所在电脑上的文件不会自动同步到 HA 服务器。

### 放入示例

1. 工作区已有其他设备时，先备份同名文件，保留已有配置。若 `boards/` 中存在同名驱动，建议按下方说明设置独立工作区。
2. 从 `JC4848F540/` 内复制 [jc4848f540.yaml](JC4848F540/jc4848f540.yaml)、整个 [boards/](JC4848F540/boards/) 和 [secrets.yaml.example](JC4848F540/secrets.yaml.example) 到工作区。如果工作区已经指向该型号目录，跳过复制。
3. 刷新 Device Builder 页面，找到 `jc4848f540.yaml` 对应的设备。无需使用“新建设备”向导。首次刷写前显示离线是正常的。

<details>
<summary>桌面版可选设置：直接将解压后的 JC4848F540 目录用作独立工作区</summary>

1. 从托盘菜单退出 Device Builder。找到并备份对应系统的 `settings.json`。

   | 系统 | 设置文件 |
   | --- | --- |
   | Windows | `%APPDATA%\io.esphome.builder\settings.json` |
   | macOS | `~/Library/Application Support/io.esphome.builder/settings.json` |
   | Linux | `~/.local/share/io.esphome.builder/settings.json` |

2. 用文本编辑器打开该文件，将 `config_dir` 的值改为型号目录的绝对路径，保留其他设置。例如 Windows 下可写成 `"config_dir": "D:/Guition-ESPHome/JC4848F540"`。请按实际解压路径修改。
3. 保存并重新启动应用，用 **Open Config Folder** 确认路径。切换工作区后，原工作区的设备不会出现在当前列表中。要切回去，恢复原来的 `config_dir` 值并重启即可。参见[桌面版目录与设置说明](https://github.com/esphome/esphome-desktop#data-locations)。

</details>

完成第 3 节后，工作区应包含以下文件。注意区分两个同名的 YAML，操作时选择最外层的主配置。

```text
工作区/
├── jc4848f540.yaml          ← 校验、编译和刷写都选这个文件
├── secrets.yaml.example     ← 密钥模板
├── secrets.yaml             ← 本地填写
└── boards/
    ├── jc4848f540.yaml      ← 板级配置，由主配置引用
    ├── jc_ui/               ← 界面、字体、图片和配网
    ├── voice/               ← 语音、蓝牙和分区表
    └── …                    ← 其余驱动和头文件也要保留
```

## 3. 填写本地密钥

在工作区中将 `secrets.yaml.example` **复制一份**并命名为 `secrets.yaml`。如果已有 `secrets.yaml`，只合并缺少的字段。用纯文本编辑器将下面两项引号内的内容替换为自己的值，保存为 UTF-8。

```yaml
jc4848f540_ap_password: "替换为随机密码"
jc4848f540_ota_key: "替换为生成的完整 Base64 密钥"
```

- **配网热点**　`jc4848f540_ap_password` 建议使用 16 位以上的随机字母和数字。面板每次启动都会结合这个值生成临时热点密码。手机连接时使用屏幕显示的密码。家庭 Wi-Fi 名称和密码在刷写后输入。
- **无线更新（OTA）**　打开 [ESPHome 官方密钥生成器](https://esphome.io/components/api/#configuration-variables)，在加密配置说明处点击 **Copy**，将浏览器随机生成的完整密钥填入 `jc4848f540_ota_key`。也可以在已安装 OpenSSL 的终端运行 `openssl rand -base64 32`。保留结尾的 `=`。
- **HA 配对**　面板首次启动时会另外生成 API 密钥。保留主配置中 `api` 下的空 `encryption:` 项，不要把 OTA 密钥填入 API 配置。

请妥善备份 `secrets.yaml`，不要公开或提交到仓库。**更新已部署的设备时沿用原有两项值**，重新生成 OTA 密钥会导致现有固件拒绝无线更新。

## 4. 校验配置并通过 USB 首次刷写

1. 在 Device Builder 中打开 `jc4848f540.yaml`。按需修改文件开头的 `substitutions`，保存后在设备菜单中选择 **校验（Validate）**。看到“配置有效”后继续。
2. 用支持数据传输的 USB 线连接面板和电脑。首次测试先断开继电器负载，核对底板有效电平。第三路继电器与 RS485 TX 共用 GPIO46，使用第三路前请隔离 RS485 总线。
3. 选择 **安装（Install）**，根据 USB 线连接的位置选择下表中的方式，再选中插入面板后新增的串口。
4. 等待编译、上传和重启完成，期间保持供电。首次编译会下载 ESP-IDF 工具链和组件，耗时较长。安装成功后，打开 **日志（Logs）**，选择同一个 USB 串口查看启动信息。

| USB 线接在哪里 | 安装方式 |
| --- | --- |
| 运行桌面版的电脑 | 选择 **使用此计算机上的串行端口**，由本机 ESPHome 刷写。 |
| 打开网页的电脑，Device Builder 在另一台机器上 | 使用支持 Web Serial 的浏览器（如 Chrome 或 Edge），选择 **插入此电脑**，按提示授权串口。 |
| 运行 HA 的服务器 | 选择 **插入您的 Home Assistant 服务器**，选择服务器识别到的串口。 |

**首次安装、更换分区表或更新语音模型时，需要通过 USB 写入完整固件。** 若要手动下载，选择 **安装 → 下载固件二进制文件 → 出厂镜像（Factory image）**。普通 OTA 镜像只包含应用，无法安装分区表和语音模型。升级旧设备前备份配置及可用的 HA 密钥，保留 NVS，避免整片擦除。详见[面板首次安装说明](JC4848F540/JC4848F540.md#首次安装)。

主配置中常用的选项如下。

| 选项 | 默认值 | 何时修改 |
| --- | --- | --- |
| `relay_inverted` | `"false"` | 默认高电平吸合。若底板为低电平吸合，刷写前改为 `"true"`。 |
| `dashboard_timezone` | `Asia/Shanghai` | 面板所在时区不同。 |
| `weather_entity` | `weather.forecast_home` | 需要指定 HA 中的天气实体。 |

## 5. 配网并验证面板

首次启动后，面板提供两种配网方式，任选一种即可。

- **触屏配网**　点击“在屏幕上配网”，扫描并选择家庭 Wi-Fi，输入密码后连接。
- **手机配网**　扫描面板二维码加入临时热点，也可以手动输入屏幕上的热点名和密码。若手机提示网络无法上网，保持连接，打开 <http://192.168.4.1>，选择家庭 Wi-Fi 并提交密码。

连接成功后，面板进入主界面。左右滑动检查触摸和显示，在开关页点击顶部双滑杆图标进入设置，确认已显示局域网 IP 地址。USB 启动日志中可查找 `JC4848F540 ST7102 RGB ready`。需要更换网络时，在设置中打开“Wi-Fi 配网”。

### 接入 Home Assistant（可选）

1. 在面板设置中打开 **HA 密钥**，扫码复制或记录 API 密钥并安全保存。密钥页 60 秒后关闭，配对成功后入口会隐藏。
2. 在 HA 中打开 **设置 → 设备与服务**，选择自动发现的 ESPHome 设备。若没有发现，点击 **添加集成 → ESPHome**，输入面板设置页显示的 IP 或完整域名，例如 `jc4848f540-a1b2c3.local`。
3. 按提示填写面板显示的 API 密钥。配对后进入设备页，确认能看到开关和温湿度实体。使用天气预报、远程语音控制或动态字库时，在该设备的 ESPHome 集成选项中启用 **允许设备执行 Home Assistant 操作**。

## 6. 通过网络更新固件

分区表和语音模型保持不变时，可以通过局域网无线更新。

1. 先备份工作区。使用新版仓库时，同步更新主配置和 `boards/`，保留自己的 `secrets.yaml`，重新核对自定义选项。
2. 确认运行 Device Builder 的电脑或服务器可以访问面板。保存并校验配置，选择 **安装 → 通过网络**。
3. 自动发现失败时，展开 **高级选项**，在“设备 IP 或主机名”中填写面板设置页显示的当前 IP 或带 MAC 后缀的完整域名。等待上传完成，面板重启后检查界面和网络连接。

## 命令行方式

如果希望在仓库内直接编译，安装 [Python](https://www.python.org/downloads/) 3.12～3.15 和 Git，然后在**仓库根目录**打开终端。以下步骤独立于桌面版。按第 3 节在 `JC4848F540/` 内准备好 `secrets.yaml`。

**Windows（PowerShell）**

```powershell
py -m venv .venv
.\.venv\Scripts\Activate.ps1
python -m pip install "esphome==2026.12.1"
```

**macOS / Linux**

```bash
python3 -m venv .venv
source .venv/bin/activate
python -m pip install "esphome==2026.12.1"
```

每次重新打开终端，先在仓库根目录执行对应的激活命令。以下命令适用于两个平台。

```bash
esphome version
esphome config JC4848F540/jc4848f540.yaml
esphome compile JC4848F540/jc4848f540.yaml
```

`config` 校验配置，`compile` 只编译。编译成功后，将下方的 `COM5` 换成实际串口，例如 Linux 的 `/dev/ttyACM0` 或 macOS 的 `/dev/cu.usbmodem…`。上传完成后再查看日志，按 `Ctrl+C` 退出日志。

```bash
esphome upload JC4848F540/jc4848f540.yaml --device COM5
esphome logs JC4848F540/jc4848f540.yaml --device COM5
```

后续 OTA 可用 `run` 一次完成编译和上传。将示例 IP 替换为面板实际地址，`--no-logs` 表示上传后退出。

```bash
esphome run JC4848F540/jc4848f540.yaml --device 192.168.1.100 --no-logs
```

若要在这个虚拟环境中使用网页界面，可执行下面的命令，以 `JC4848F540/` 为工作区启动 Device Builder。先退出占用 6052 端口的桌面版，然后访问 <http://127.0.0.1:6052>。更多参数见 [ESPHome 命令行文档](https://esphome.io/guides/cli/)。

```bash
python -m pip install esphome-device-builder
esphome-device-builder --host 127.0.0.1 JC4848F540
```

## 常见问题

| 现象 | 检查方法 |
| --- | --- |
| 工作区内没有设备，或提示找不到 `!include` 文件 | 用 **Open Config Folder** 核对路径。确认工作区顶层直接包含主 YAML 和完整的 `boards/`，没有多套一层型号目录。 |
| 提示缺少 `!secret` 或密钥格式错误 | 确认文件名为 `secrets.yaml`，没有多余的 `.txt` 后缀。核对字段名，OTA 密钥应为 32 个随机字节的 Base64 编码。 |
| 找不到串口或串口被占用 | 换用 USB 数据线，关闭其他串口监视器，核对 USB 所接主机和安装方式。Linux 用户还需检查当前账户的串口访问权限。 |
| 手机连上热点但没有弹出配网页 | 保持连接面板热点，手动访问 `http://192.168.4.1`。设备重启后重新扫码，断网约 60 秒后热点会重新开放。 |
| OTA 找不到设备或认证失败 | 先改用面板当前 IP，确认网络可达。认证失败时核对初次刷写使用的 OTA 密钥。 |
| 面板能显示，但离线语音无法唤醒 | 核对构建日志中的 `wn9_hilexin`、`mn7_cn` 和 `fst`，确认已通过 USB 写入包含语音模型的完整固件。 |

## JC4848F540 配套资料

- [JC4848F540 面板使用指南](JC4848F540/JC4848F540.md) 介绍开关、背光、蓝牙音箱、离线命令和 [HA 语音命令词卡片](home_assistant/www/jc-voice-commands.js) 的安装方法。
- [动态字库说明](JC4848F540/JC4848F540-GLYPHS.md) 介绍如何为音乐页补充缺字。[HA 集成源码](home_assistant/custom_components/jc_glyphs/) 和[打包脚本](home_assistant/package_glyphs.py) 位于 `home_assistant/`。这些文件无需复制到 ESPHome 工作区。
