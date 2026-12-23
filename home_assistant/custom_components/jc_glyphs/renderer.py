"""Rasterize Unicode scalars for the JC4848F540 LVGL font callback."""

import re

from fontTools.ttLib import TTFont
from PIL import ImageFont

SIZES = (16, 18, 20, 24, 28)


def parse_request(size: str, codes: str, ticket: str) -> tuple[int, list[int], int]:
    """Bound all fields before allocating masks or queuing executor work."""
    if size not in {str(px) for px in SIZES}:
        raise ValueError("Unsupported font size")
    if not re.fullmatch(r"[0-9]{1,10}", ticket) or int(ticket) > 0xFFFFFFFF:
        raise ValueError("Invalid request ticket")
    if not re.fullmatch(r"[0-9]{1,7}(,[0-9]{1,7}){0,5}", codes):
        raise ValueError("Expected one to six decimal Unicode code points")
    points = [int(code) for code in codes.split(",")]
    if any(cp > 0x10FFFF or 0xD800 <= cp <= 0xDFFF for cp in points):
        raise ValueError("Invalid Unicode scalar")
    return int(size), points, int(ticket)


def pack_a4(pixels: bytes) -> str:
    """Pack across rows, adding a zero low nibble only at the very end."""
    if len(pixels) % 2:
        pixels += b"\x00"
    return bytes((a & 0xF0) | (b >> 4) for a, b in zip(pixels[::2], pixels[1::2])).hex()


class Renderer:
    """Use the font cmap to distinguish a missing glyph from a real box."""

    def __init__(self, path: str, index: int):
        with TTFont(path, fontNumber=index, lazy=True) as font:
            self.coverage = set(font.getBestCmap() or ())
        if not self.coverage:
            raise ValueError("The configured font has no Unicode cmap")
        self.fonts = {
            size: ImageFont.truetype(path, size, index=index, layout_engine=ImageFont.Layout.BASIC)
            for size in SIZES
        }

    def render(self, size: int, codes: list[int]) -> list[dict]:
        return [self._glyph(self.fonts[size], cp) for cp in codes]

    def _glyph(self, font: ImageFont.FreeTypeFont, cp: int) -> dict:
        if cp not in self.coverage:
            return {"cp": cp}
        char = chr(cp)
        advance = round(font.getlength(char))
        mask, (left, top) = font.getmask2(char, mode="L", anchor="ls")
        box = mask.getbbox()
        if not 1 <= advance <= 40:
            return {"cp": cp}
        if not box:
            # Keep spaces (including U+3000) at their native advance.
            return {"cp": cp, "adv": advance, "x": 0, "y": 0, "w": 1, "h": 1, "data": "00"}

        # Pillow measures down from the baseline, LVGL up to the ink's bottom.
        x0, y0, x1, y1 = box
        x, y = left + x0, -(top + y1)
        w, h = x1 - x0, y1 - y0
        if w > 32 or h > 32 or abs(x) > 32 or abs(y) > 32:
            return {"cp": cp}
        stride = mask.size[0]
        raw = bytes(mask)
        pixels = b"".join(raw[i * stride + x0 : i * stride + x1] for i in range(y0, y1))
        return {"cp": cp, "adv": advance, "x": x, "y": y, "w": w, "h": h, "data": pack_a4(pixels)}
