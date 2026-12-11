#!/usr/bin/env python3
"""Generate placeholder icon0.png/pic0.png for resources/sce_sys/.

Stdlib-only and deterministic (no timestamp chunks), so the PNGs are
reproducible byte-for-byte. Replace with final artwork before Phase 10.
"""
import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "resources" / "sce_sys"


def write_png(path: Path, width: int, height: int, rows) -> None:
    def chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)  # 8-bit RGBA
    raw = b"".join(b"\x00" + row for row in rows)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    path.write_bytes(png)
    print(f"{path.relative_to(ROOT)}: {width}x{height}, {len(png)} bytes")


def fill_row(width: int, rgba):
    return bytes(rgba) * width


def set_px(row: bytearray, x: int, rgba) -> None:
    row[x * 4 : x * 4 + 4] = bytes(rgba)


def make_icon() -> None:
    w = h = 512
    bg = (17, 24, 39, 255)
    accent = (46, 204, 113, 255)
    fg = (236, 242, 245, 255)
    rows = []
    for y in range(h):
        row = bytearray(fill_row(w, bg))
        # border
        if 24 <= y < 36 or 476 <= y < 488:
            for x in range(24, 488):
                set_px(row, x, accent)
        else:
            for x in list(range(24, 36)) + list(range(476, 488)):
                set_px(row, x, accent)
        # letter "L": vertical bar + foot
        if 140 <= y < 372:
            for x in range(176, 216):
                set_px(row, x, fg)
        if 332 <= y < 372:
            for x in range(176, 336):
                set_px(row, x, fg)
        rows.append(bytes(row))
    write_png(OUT / "icon0.png", w, h, rows)


def make_pic() -> None:
    w, h = 1920, 1080
    top = (13, 18, 30)
    bottom = (27, 38, 54)
    accent = (46, 204, 113, 255)
    rows = []
    for y in range(h):
        t = y / (h - 1)
        color = tuple(round(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,)
        row = bytearray(fill_row(w, color))
        if 760 <= y < 772:
            for x in range(160, w - 160):
                set_px(row, x, accent)
        rows.append(bytes(row))
    write_png(OUT / "pic0.png", w, h, rows)


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    make_icon()
    make_pic()
