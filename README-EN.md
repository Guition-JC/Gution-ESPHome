# Guition ESPHome Examples

[简体中文](README.md)

Guition maintains this repository of ESPHome configurations, board drivers, interface assets, and user guides for Guition products. **The JC4848F540 is currently the only model with an example configuration.** We plan to add more models over time. Check the model number on your device before choosing a configuration.

| Model | Hardware | Example features | Configuration and previews |
| --- | --- | --- | --- |
| [JC4848F540](JC4848F540/) | ESP32-S31, 480 × 480 touchscreen | Three relay switches, temperature and humidity, offline Mandarin voice control, Bluetooth music, and Home Assistant weather | [Main configuration](JC4848F540/jc4848f540.yaml) · [English preview](JC4848F540/JC4848F540-EN.png) · [Chinese preview](JC4848F540/JC4848F540-ZH.png) |

ESPHome builds firmware from a YAML configuration and its supporting files. If you're new to ESPHome, we recommend the **ESPHome Device Builder desktop app**. It lets you validate the configuration, build and install firmware, and view logs in your browser. The panel's local features work without Home Assistant (HA).

[Download and install](#1-download-the-repository-and-install-esphome) · [Workspace](#2-set-up-your-esphome-workspace) · [Secrets](#3-configure-local-secrets) · [USB installation](#4-validate-and-flash-over-usb) · [Wi-Fi setup](#5-connect-to-wi-fi-and-check-the-panel) · [Wireless updates](#6-update-over-the-network) · [Command line](#command-line-setup) · [Troubleshooting](#troubleshooting)

## 1. Download the repository and install ESPHome

1. On the repository page, select **Code → Download ZIP**. Extract the archive and locate the [JC4848F540](JC4848F540/) folder. You can also copy the HTTPS URL from **Code** and use `git clone` to download the entire repository.
2. Open the [ESPHome download page](https://esphome.io/install/) and choose one of the installation methods below. Both the desktop app and the HA app include Python.
3. Keep your computer online during the first launch and build so ESPHome can download dependencies. If the desktop app reports that Git is missing, [install Git](https://git-scm.com/downloads) and restart Device Builder.

| Platform | How to install and launch |
| --- | --- |
| Windows | Download and run the `.exe` installer. Open **ESPHome Device Builder** from the Start menu. |
| macOS | Choose Apple Silicon or Intel to match your Mac. Open the `.dmg`, drag the app into Applications, and launch it. |
| Linux | Choose a `.deb`, `.rpm`, or another package for your distribution. For an AppImage, allow the file to run as a program in its properties, then double-click it. |
| Home Assistant OS | On the ESPHome installation page, select **Home Assistant OS**. Open the ESPHome Device Builder app and select **Install → Start → Open Web UI**. |

On first launch, the desktop app sets up its environment and opens your browser. If the page doesn't open, select **Open Dashboard** from the ESPHome icon in the system tray or macOS menu bar, or visit <http://localhost:6052>.

This example targets **ESPHome 2026.12.1 and ESP-IDF 6.1.1**. If an older version doesn't recognize `esp32s31` or the over-the-air (OTA) encryption settings, select **Check for Updates** in the desktop app menu or use the [command line](#command-line-setup) to install the specified version.

## 2. Set up your ESPHome workspace

The workspace is the folder where Device Builder looks for device configurations. **Keep the main YAML file, `boards/`, and `secrets.yaml` together at the top level.** The main file uses relative paths to load drivers, fonts, images, voice control code, and the partition table. Downloading just the YAML file will cause validation to fail.

### Find your current workspace

- **Desktop app** — Select **Open Config Folder** from the ESPHome tray or menu bar icon. The default location is `%USERPROFILE%\esphome` on Windows and `~/esphome/` on macOS and Linux. If you changed the location, use the folder that opens.
- **Home Assistant OS** — Find `esphome/` in the HA configuration directory, usually `/config/esphome/`. Use a file share or file manager to copy the example there. Files on the computer running your browser won't automatically sync to the HA server.

### Add the example

1. If you already have devices in this workspace, back up any files with matching names before copying. If drivers in `boards/` share the same names, consider using a separate workspace as described below.
2. From `JC4848F540/`, copy [jc4848f540.yaml](JC4848F540/jc4848f540.yaml), the entire [boards/](JC4848F540/boards/) folder, and [secrets.yaml.example](JC4848F540/secrets.yaml.example) into your workspace. Skip this step if the workspace already points to the model folder.
3. Refresh Device Builder and find the device for `jc4848f540.yaml`. You can skip the new device wizard. The device normally appears offline until you flash it for the first time.

<details>
<summary>Optional desktop setup — Use the extracted JC4848F540 folder as a separate workspace</summary>

1. Quit Device Builder from the tray menu. Locate and back up your system's `settings.json` file.

   | System | Settings file |
   | --- | --- |
   | Windows | `%APPDATA%\io.esphome.builder\settings.json` |
   | macOS | `~/Library/Application Support/io.esphome.builder/settings.json` |
   | Linux | `~/.local/share/io.esphome.builder/settings.json` |

2. Open the file in a text editor. Set `config_dir` to the absolute path of the extracted model folder and leave the other settings unchanged. For example, on Windows you might use `"config_dir": "D:/Guition-ESPHome/JC4848F540"`. Replace the path with your own.
3. Save the file, restart the app, and select **Open Config Folder** to confirm the path. Devices in the previous workspace will no longer appear in the current list. To switch back, restore the original `config_dir` value and restart the app. See the [desktop app's data locations and settings](https://github.com/esphome/esphome-desktop#data-locations).

</details>

After step 3, your workspace should look like this. Two files share the same name. Always select the top-level YAML file when working in Device Builder.

```text
workspace/
├── jc4848f540.yaml          ← Select this file to validate, build, and flash
├── secrets.yaml.example     ← Template for local secrets
├── secrets.yaml             ← Your local values
└── boards/
    ├── jc4848f540.yaml      ← Board configuration loaded by the main file
    ├── jc_ui/               ← Interface, fonts, images, and Wi-Fi setup
    ├── voice/               ← Voice control, Bluetooth, and partition table
    └── …                    ← Keep all other drivers and header files too
```

## 3. Configure local secrets

In your workspace, **make a copy** of `secrets.yaml.example` and name it `secrets.yaml`. If you already have a `secrets.yaml` file, add only the missing entries. Use a plain text editor to replace the text inside the quotes with your own values, then save the file as UTF-8.

```yaml
jc4848f540_ap_password: "Replace with a random password"
jc4848f540_ota_key: "Replace with the full Base64 key you generated"
```

- **Setup hotspot** — For `jc4848f540_ap_password`, use a random combination of at least 16 letters and digits. Each time the panel boots, it uses this value to generate a temporary hotspot password. When connecting your phone, enter the password shown on the screen. You'll enter your home Wi-Fi name and password after flashing.
- **OTA updates** — Open the [ESPHome key generator](https://esphome.io/components/api/#configuration-variables). In the encryption section, select **Copy** and paste the entire key generated by your browser into `jc4848f540_ota_key`. If you have OpenSSL, you can also run `openssl rand -base64 32` in a terminal. Keep the trailing `=`.
- **HA pairing** — The panel generates a separate API key on first boot. Leave the `encryption:` entry under `api` empty in the main configuration. Keep the OTA key out of the API settings.

Back up `secrets.yaml` securely. Never publish it or commit it to the repository. **Keep both original values when updating an existing device.** If you generate a new OTA key, the installed firmware will reject wireless updates that use it.

## 4. Validate and flash over USB

1. Open `jc4848f540.yaml` in Device Builder. Adjust the `substitutions` at the top of the file as needed, save, and select **Validate** from the device menu. Continue once the configuration passes validation.
2. Connect the panel to your computer or server with a USB data cable. For the first test, disconnect the relay loads and check the active level of the relay board. Relay 3 shares GPIO46 with RS485 TX. Isolate the RS485 bus before using relay 3.
3. Select **Install** and choose the option below that matches where you connected the USB cable. Select the serial port that appeared when you plugged in the panel.
4. Keep the panel powered until the build, upload, and restart finish. The first build can take longer because ESPHome downloads the ESP-IDF toolchain and components. After installation, open **Logs** and select the same USB serial port to view startup messages.

| USB connection | Installation option |
| --- | --- |
| Computer running the desktop app | Select **Use a serial port on this computer** to flash from the local ESPHome installation. |
| Computer running the browser, with Device Builder on another machine | In a browser with Web Serial support, such as Chrome or Edge, select **Plug into this computer** and grant access to the serial port. |
| Home Assistant server | Select **Plug into your Home Assistant server** and choose the serial port detected by the server. |

**Use USB to flash the full firmware on first installation and whenever the partition table or voice models change.** For a manual download, select **Install → Download firmware binary → Factory image**. A standard OTA image contains only the application and cannot install the partition table or voice models. Before upgrading an existing device, back up the configuration and any available HA key. Preserve nonvolatile storage (NVS) by avoiding a full flash erase. See [Initial installation](JC4848F540/JC4848F540-EN.md#initial-installation).

The following options are in the main configuration.

| Option | Default | When to change it |
| --- | --- | --- |
| `relay_inverted` | `"false"` | The default is active high. If your relay board is active low, set this to `"true"` before flashing. |
| `dashboard_timezone` | `Asia/Shanghai` | Set this to the panel's local time zone if different. |
| `weather_entity` | `weather.forecast_home` | Set this to the ID of the HA weather entity you want to use. |

## 5. Connect to Wi-Fi and check the panel

On first boot, choose either method to connect the panel to your home network.

- **Touchscreen** — Tap **Set up on screen**, scan for your home Wi-Fi network, select it, enter the password, and tap **Connect**.
- **Phone** — Scan the QR code on the panel to join its temporary hotspot, or enter the hotspot name and password shown on the screen. Stay connected if your phone reports no internet access. Open <http://192.168.4.1>, select your home Wi-Fi network, and submit its password.

Once connected, the panel opens the home screen. Swipe left and right to check the touchscreen and display. On the **Lights** page, tap the two-slider icon at the top to open **Settings** and confirm that a local IP address appears. You can also look for `JC4848F540 ST7102 RGB ready` in the USB startup logs. To change networks later, open **Wi-Fi setup** in **Settings**.

### Connect to Home Assistant (optional)

1. Open **HA key** in the panel's settings. Scan the QR code or copy the API key manually and store it securely. The page closes after 60 seconds. The menu entry disappears after successful pairing.
2. In HA, go to **Settings → Devices & services** and select the discovered ESPHome device. If it doesn't appear, select **Add integration → ESPHome** and enter the IP address or full hostname shown in the panel's settings, such as `jc4848f540-a1b2c3.local`.
3. When prompted, enter the API key shown on the panel. After pairing, open the device page and check that the switches, temperature, and humidity entities appear. For weather forecasts, voice control of other HA devices, or on-demand glyphs, enable **Allow the device to perform Home Assistant actions** in the panel's ESPHome integration options.

## 6. Update over the network

You can update firmware over your local network when the partition table and voice models stay the same.

1. Back up the workspace. When moving to a newer version of the repository, update the main configuration and `boards/` together. Keep your own `secrets.yaml` and review your custom settings.
2. Make sure the computer or server running Device Builder can reach the panel. Save and validate the configuration, then select **Install → On the network**.
3. If automatic discovery fails, expand **Advanced options**. In **Device IP or hostname**, enter the current IP address or the full hostname with the MAC address suffix shown in the panel's settings. Wait for the upload to finish. After the panel restarts, check the interface and network connection.

## Command line setup

To build directly from the repository, install [Python](https://www.python.org/downloads/) 3.12–3.15 and Git, then open a terminal in the **repository root**. This method works independently of the desktop app. Follow [step 3](#3-configure-local-secrets) to create `secrets.yaml` in `JC4848F540/`.

**Windows (PowerShell)**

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

Each time you open a new terminal, run the activation command for your platform from the repository root. The following commands work on all three platforms.

```bash
esphome version
esphome config JC4848F540/jc4848f540.yaml
esphome compile JC4848F540/jc4848f540.yaml
```

The `config` command validates the configuration. The `compile` command builds the firmware without uploading it. Once the build succeeds, replace `COM5` below with your serial port, such as `/dev/ttyACM0` on Linux or `/dev/cu.usbmodem…` on macOS. After the upload finishes, start the log viewer. Press `Ctrl+C` to exit.

```bash
esphome upload JC4848F540/jc4848f540.yaml --device COM5
esphome logs JC4848F540/jc4848f540.yaml --device COM5
```

For later OTA updates, use `run` to build and upload in one step. Replace the example IP address with the panel's current address. The `--no-logs` option exits after the upload.

```bash
esphome run JC4848F540/jc4848f540.yaml --device 192.168.1.100 --no-logs
```

To use the web interface in this virtual environment, quit the desktop app first to free port 6052. Run the commands below to start Device Builder with `JC4848F540/` as its workspace, then open <http://127.0.0.1:6052>. See the [ESPHome CLI documentation](https://esphome.io/guides/cli/) for more options.

```bash
python -m pip install esphome-device-builder
esphome-device-builder --host 127.0.0.1 JC4848F540
```

## Troubleshooting

| Problem | What to check |
| --- | --- |
| No device appears in the workspace, or an `!include` file is missing | Use **Open Config Folder** to check the path. The main YAML file and the complete `boards/` folder must be at the top level of the workspace. Check for an extra model folder around them. |
| Missing `!secret` or invalid key format | Check that the file is named `secrets.yaml` without an extra `.txt` extension. Check the field names. The OTA key must be 32 random bytes encoded in Base64. |
| Serial port missing or busy | Try another USB data cable, close other serial monitors, and check that the installation option matches the machine the panel is plugged into. On Linux, check your account's serial port permissions. |
| The phone joins the hotspot but the setup page doesn't appear | Stay connected to the panel's hotspot and open `http://192.168.4.1` manually. Scan the QR code again after a restart. The hotspot reopens after about 60 seconds offline. |
| OTA can't find the device or authentication fails | Try the panel's current IP address and check network connectivity. If authentication fails, check the OTA key used when you first flashed the panel. |
| The display works but the voice assistant doesn't wake up | Look for `wn9_hilexin`, `mn7_cn`, and `fst` in the build logs. Make sure you flashed the full image with the voice models over USB. |

## JC4848F540 resources

- The [JC4848F540 Panel User Guide](JC4848F540/JC4848F540-EN.md) covers the switches, backlight, Bluetooth speaker, offline commands, and installation of the [HA voice command card](home_assistant/www/jc-voice-commands.js).
- The [on-demand glyph guide](JC4848F540/JC4848F540-GLYPHS-EN.md) explains how to display missing characters on the Music page. The [HA integration source](home_assistant/custom_components/jc_glyphs/) and [packaging script](home_assistant/package_glyphs.py) are in `home_assistant/`. You can leave these files out of the ESPHome workspace.
