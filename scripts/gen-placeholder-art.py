#!/usr/bin/env python3
"""Generate final icon0.png/pic0.png artwork for resources/sce_sys/.

Stdlib-only and deterministic (no timestamp chunks), so the PNGs are
reproducible byte-for-byte. Motif: a download arrow over a tray, the
app's accent green on the same dark navy as the UI background.
"""
import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "resources" / "sce_sys"

BG_TOP = (13, 18, 30, 255)
BG_BOTTOM = (27, 38, 54, 255)
ACCENT = (46, 204, 113, 255)


def write_png(path: Path, width: int, height: int, rows) -> None:
    def chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)  # 8-bit RGBA
    raw = b"".join(b"\x00" + row for row in rows)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    path.write_bytes(png)
    print(f"{path.relative_to(ROOT)}: {width}x{height}, {len(png)} bytes")


def canvas(width: int, height: int, gradient: bool):
    rows = []
    for y in range(height):
        if gradient:
            t = y / max(1, height - 1)
            color = tuple(round(BG_TOP[i] + (BG_BOTTOM[i] - BG_TOP[i]) * t) for i in range(3)) + (255,)
        else:
            color = BG_TOP
        rows.append(bytearray(bytes(color) * width))
    return rows


def fill_rect(rows, x0, y0, x1, y1, rgba):
    pixel = bytes(rgba)
    for y in range(max(0, y0), min(len(rows), y1)):
        row = rows[y]
        for x in range(max(0, x0), min(len(row) // 4, x1)):
            row[x * 4: x * 4 + 4] = pixel


def fill_triangle(rows, cx, y_top, y_bottom, half_width, rgba):
    pixel = bytes(rgba)
    height = max(1, y_bottom - y_top)
    for y in range(max(0, y_top), min(len(rows), y_bottom)):
        t = (y - y_top) / height
        half = int(round(half_width * t))
        row = rows[y]
        for x in range(max(0, cx - half), min(len(row) // 4, cx + half + 1)):
            row[x * 4: x * 4 + 4] = pixel


def draw_arrow(rows, cx, shaft_half, shaft_top, shaft_bottom, head_bottom, head_half, tray_half, tray_y):
    fill_rect(rows, cx - shaft_half, shaft_top, cx + shaft_half, shaft_bottom, ACCENT)
    fill_triangle(rows, cx, shaft_bottom, head_bottom, head_half, ACCENT)
    fill_rect(rows, cx - tray_half, tray_y, cx + tray_half, tray_y + head_half // 6, ACCENT)


def make_icon() -> None:
    w = h = 512
    rows = canvas(w, h, gradient=False)
    # Accent frame.
    fill_rect(rows, 24, 24, 488, 36, ACCENT)
    fill_rect(rows, 24, 476, 488, 488, ACCENT)
    fill_rect(rows, 24, 24, 36, 488, ACCENT)
    fill_rect(rows, 476, 24, 488, 488, ACCENT)
    draw_arrow(rows, cx=256, shaft_half=30, shaft_top=110, shaft_bottom=264,
               head_bottom=414, head_half=104, tray_half=106, tray_y=432)
    write_png(OUT / "icon0.png", w, h, rows)


def make_pic() -> None:
    w, h = 1920, 1080
    rows = canvas(w, h, gradient=True)
    draw_arrow(rows, cx=960, shaft_half=60, shaft_top=280, shaft_bottom=540,
               head_bottom=740, head_half=190, tray_half=220, tray_y=790)
    fill_rect(rows, 160, 900, w - 160, 912, ACCENT)
    write_png(OUT / "pic0.png", w, h, rows)


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    make_icon()
    make_pic()
