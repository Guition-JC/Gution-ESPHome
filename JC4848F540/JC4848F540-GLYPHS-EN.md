# JC4848F540 Glyphs User Guide

[简体中文](JC4848F540-GLYPHS.md)

If some characters in a song title or artist name appear as boxes or blank spaces on the Bluetooth music page, install **JC4848F540 Glyphs** in Home Assistant (HA). When the panel encounters a character missing from its built-in fonts, it automatically requests the character’s shape, or glyph, from HA.

This integration is optional. The panel’s built-in fonts already cover menus, dates, and numbers in all eight interface languages. The current example uses the integration only for **song titles and artist names** on the Music page.

## Before you start

- Make sure the panel runs this repository’s [JC4848F540 configuration](jc4848f540.yaml) and is [connected to Home Assistant](JC4848F540-EN.md#connect-to-home-assistant). If you already use this configuration, you can install the integration without flashing the panel again.
- Make sure you can access the HA configuration directory. Both the integration and the full font file belong on the **HA server**. You can leave your ESPHome workspace unchanged.
- Install the integration once per HA server. Multiple panels can share it. Grant each panel permission to perform HA actions.

## 1. Prepare the integration and font

1. Download and extract this repository, then open [home_assistant/custom_components/jc_glyphs](../home_assistant/custom_components/jc_glyphs/). Keep the entire `jc_glyphs` folder, including its subfolders.
2. The source files in this repository do not include the full font. Open [NotoSansCJK-Medium.ttc in the official Noto repository](https://github.com/notofonts/noto-cjk/blob/main/Sans/OTC/NotoSansCJK-Medium.ttc) and click **Download raw file**.
3. Place `NotoSansCJK-Medium.ttc` in the `jc_glyphs` folder alongside `manifest.json`. Keep the exact filename and capitalization. The panel’s `moon.otf` contains only a subset of the characters and cannot replace the full font.

If you have the packaged `JC4848F540-HA-glyphs.zip`, extract it and open `custom_components/jc_glyphs/`. If the folder already contains `NotoSansCJK-Medium.ttc`, you can proceed directly to the next step.

## 2. Copy the files to Home Assistant

Find your [HA configuration directory](https://www.home-assistant.io/docs/configuration/#to-find-the-configuration-directory). It’s the folder that contains `configuration.yaml`.

| Installation | Where to find the configuration directory |
| --- | --- |
| Home Assistant OS | Open the configuration directory using a file share or file manager. HA usually shows it as `/config`. Some editors show it as `/homeassistant`. |
| Home Assistant Container (Docker or NAS) | In the container’s storage settings, find the host directory mounted at `/config`. If you use a named volume, open the configuration directory in that volume. |

Open the `custom_components` folder in the configuration directory, creating it if needed. Copy the **entire `jc_glyphs` folder** into it, leaving other integrations in place. The resulting directory structure should look like this.

```text
HA configuration directory/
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

Check that the manifest is at `/config/custom_components/jc_glyphs/manifest.json`. An extra `jc_glyphs` folder in the path will prevent HA from finding the integration. This installation method requires no changes to `configuration.yaml` and works without HACS.

## 3. Enable the integration and grant access

1. Restart Home Assistant after copying the files. If you use Docker, restart the HA container. You can keep the existing image.
2. Refresh the HA page and go to **Settings → Devices & services → Add integration**. Search for **JC4848F540 Glyphs**.
3. In the **Enable JC4848F540 Glyphs** dialog, click **Submit**. The integration uses the Simplified Chinese font in the collection. On first use, HA may need internet access to install Pillow and fonttools.
4. Go to **Settings → Devices & services → ESPHome**. Click the gear icon next to your panel, enable [Allow the device to perform Home Assistant actions](https://www.home-assistant.io/integrations/esphome/#options), and click **Submit**. Grant this permission only to devices you trust. Skip this step if you have already enabled it for weather forecasts or voice control on this panel.

## 4. Use the Music page

Follow the [Bluetooth music instructions](JC4848F540-EN.md#bluetooth-music) to connect your phone. Play a song that previously displayed missing characters, open **Music** on the panel, and keep the screen awake. New characters may take a moment to appear. The panel refreshes automatically, so you don’t need to import tracks or set up automations.

- **While offline**, the panel continues to display built-in and cached glyphs. It can fetch new glyphs once it reconnects to HA.
- **When the panel restarts**, it clears its temporary cache. The next time you open the Music page, the panel fetches any missing glyphs as needed.
- **When requesting glyphs**, the panel sends the missing characters’ Unicode code points, the font size, and a request number over the existing encrypted ESPHome connection. The code points may reveal parts of the song title or artist name. HA renders the glyphs locally without additional tokens or open ports.

## Update the integration

Back up `custom_components/jc_glyphs/` on the HA server. Copy the updated integration files into the same folder, keep the full `NotoSansCJK-Medium.ttc` file, and restart HA. If you replace the font file, restart the panel as well to clear its cache.

If you already use an older installation configured through `jc_glyphs:` in `configuration.yaml`, you can keep your existing font path. There’s no need to add the integration again in the web interface.

## Troubleshooting

| Symptom | What to do |
| --- | --- |
| JC4848F540 Glyphs doesn’t appear when adding an integration | Make sure you copied the files to the configuration directory of the HA instance you’re using. Check the path to `manifest.json`, restart HA, and refresh your browser. |
| HA reports “The font is missing” or cannot open the font | Check that `NotoSansCJK-Medium.ttc` is alongside `manifest.json`. If you saved a web page or the download was incomplete, click **Download raw file** to download the font again, then restart HA. |
| HA reports that the glyph service is already configured | Each HA instance needs only one copy. Check the existing integration or YAML configuration, then grant access to each panel that needs it. |
| The entire song title or artist name is missing | Check whether your phone’s music app sends track information over Bluetooth. The integration can fill in missing characters only in text the panel receives. |
| Many characters still appear as boxes | Make sure the panel is online in HA, the integration is active, and the panel has permission to perform HA actions. After restoring permission, wait about one minute. If characters are still missing, reload the panel’s ESPHome integration and reopen the Music page. |
| A few rare characters or emoji are missing | Font coverage is limited. Some rare characters, color emoji, and complex character combinations may not display correctly. |
| Characters are missing from Wi-Fi network names | The panel uses only built-in fonts while scanning for networks. Return to Wi-Fi setup and follow the [phone setup instructions](JC4848F540-EN.md#connect-to-wi-fi) to scan the QR code and choose a network. |
