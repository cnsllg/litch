#!/usr/bin/env python3
"""Generate the package artwork (icon0.png 512x512, pic0.png 1920x1080)
from the master artwork docs/Litch.png (square 2000x2000).

icon0 is the full square artwork scaled down. pic0 is a center crop to
16:9 (which keeps both the cat motif and the wordmark), scaled to
1920x1080. Requires Pillow. Run from the repo root:

    python scripts/gen-artwork.py
"""

import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / "docs" / "Litch.png"
OUT_DIR = ROOT / "resources" / "sce_sys"


def main() -> int:
    if not SOURCE.exists():
        print(f"missing source artwork: {SOURCE}", file=sys.stderr)
        return 1
    img = Image.open(SOURCE).convert("RGBA")
    w, h = img.size
    if w != h:
        print(f"warning: source is not square ({w}x{h}); icon uses a center square crop",
              file=sys.stderr)
        side = min(w, h)
        img = img.crop(((w - side) // 2, (h - side) // 2,
                        (w - side) // 2 + side, (h - side) // 2 + side))
        w = h = side

    icon = img.resize((512, 512), Image.LANCZOS)
    icon.save(OUT_DIR / "icon0.png", optimize=True)
    print(f"wrote {OUT_DIR / 'icon0.png'} (512x512)")

    crop_h = w * 9 // 16
    top = (h - crop_h) // 2
    pic = img.crop((0, top, w, top + crop_h)).resize((1920, 1080), Image.LANCZOS)
    pic.save(OUT_DIR / "pic0.png", optimize=True)
    print(f"wrote {OUT_DIR / 'pic0.png'} (1920x1080)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
