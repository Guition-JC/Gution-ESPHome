"""Bundle the HA component, original TTC and OFL independently of ESPHome."""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parent
BOARD = ROOT.parent / "JC4848F540"
COMPONENT = Path("custom_components/jc_glyphs")
FONT = Path("/usr/share/fonts/noto-cjk/NotoSansCJK-Medium.ttc")


def package():
    with ZipFile(BOARD / "JC4848F540-HA-glyphs.zip", "w", ZIP_DEFLATED) as archive:
        for name in ("__init__.py", "config_flow.py", "renderer.py", "services.yaml", "manifest.json",
                     "strings.json", "translations/en.json", "translations/zh-Hans.json",
                     "brand/icon.png", "brand/icon@2x.png", "OFL.txt"):
            archive.write(ROOT / COMPONENT / name, COMPONENT / name)
        archive.write(FONT, COMPONENT / FONT.name)
        archive.write(BOARD / "JC4848F540-GLYPHS.md", COMPONENT / "README.md")


if __name__ == "__main__":
    package()
